// 层：功能
// workflow/aichattoolrunner_synthetic.cpp — L1 三工具（inputs / compute / read）的 runner 精确分派实现。
#include "aichattoolrunner.h"
#include "../catalog/datacatalog.h"
#include "ai/chat/domaintools.h"
#include "ai/chat/synthetictools.h"
#include "capabilitygateway.h"
#include "capabilityhost.h"
#include "capabilityrecovery.h"
#include "../catalog/datacatalog_api.h"
#include "io/areamodel.h"
#include "services/synthetictracecontract.h"
#include "services/synthetictraceinputs.h"
#include "services/synthetictraceresult.h"
#include "synthetictraceoperation.h"

#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QPointer>
#include <QTimer>

#include <memory>

namespace
{

constexpr int kReadPageBytes = 24 * 1024;
constexpr int kMaxQcPages = 4;

bool linkLike( const QFileInfo &info )
{
#ifdef Q_OS_WIN
  return info.isSymLink() || info.isJunction();
#else
  return info.isSymLink();
#endif
}

bool samePath( const QString &left, const QString &right )
{
#ifdef Q_OS_WIN
  return left.compare( right, Qt::CaseInsensitive ) == 0;
#else
  return left == right;
#endif
}

QString canonicalModelRoot( const QString &projectDir )
{
  const QString project = QFileInfo( projectDir ).canonicalFilePath();
  if( project.isEmpty() )
    return {};
  const QString expected = paleo::area_model::directory( project );
  const QFileInfo dir( expected );
  const QString root = dir.canonicalFilePath();
  const QFileInfo db( root + QStringLiteral( "/data.sqlite" ) );
  // expected 是工程内字面路径、root 是解析链接后的真实路径：中间级 symlink/junction
  // 逃逸时二者不等（旧写法比较 canonical 自身恒真）。root 还须落在工程目录之下。
  const QString projectPrefix = project.endsWith( QLatin1Char( '/' ) ) ? project
                                                                       : project + QLatin1Char( '/' );
#ifdef Q_OS_WIN
  const Qt::CaseSensitivity pathCase = Qt::CaseInsensitive;
#else
  const Qt::CaseSensitivity pathCase = Qt::CaseSensitive;
#endif
  if( root.isEmpty() || linkLike( dir ) || !dir.isDir() || !samePath( root, expected ) ||
      !root.startsWith( projectPrefix, pathCase ) ||
      linkLike( db ) || !db.isFile() || !samePath( db.canonicalFilePath(), root + QStringLiteral( "/data.sqlite" ) ) )
    return {};
  return root;
}

QString modelHeadToken( const paleo::document::WellRef &well )
{
  return QString::fromUtf8( QJsonDocument( QJsonObject{
                                               { QStringLiteral( "store" ), well.modelStoreIdentity },
                                               { QStringLiteral( "gen" ), well.modelGeneration },
                                               { QStringLiteral( "seq" ), QString::number( well.queryHead ) } } )
                                .toJson( QJsonDocument::Compact ) );
}

QString encodeInputsCursor( const QString &documentId, quint64 epoch, qint64 revision,
                            const QString &wellEntityId, const QString &headToken, const QString &lastScopeKey )
{
  const QJsonObject obj{ { QStringLiteral( "schema" ), QString::fromLatin1( paleo::synthetic_atom::kInputsCursorSchema ) },
                         { QStringLiteral( "doc" ), documentId },
                         { QStringLiteral( "epoch" ), QString::number( epoch ) },
                         { QStringLiteral( "rev" ), double( revision ) },
                         { QStringLiteral( "well" ), wellEntityId },
                         { QStringLiteral( "head" ), headToken },
                         { QStringLiteral( "after" ), lastScopeKey } };
  return QString::fromLatin1(
      QJsonDocument( obj ).toJson( QJsonDocument::Compact ).toBase64( QByteArray::Base64UrlEncoding ) );
}

bool decodeInputsCursor( const QString &cursor, const QString &documentId, quint64 epoch, qint64 revision,
                         const QString &wellEntityId, const QString &headToken, QString *afterOut, QString *code )
{
  const auto fail = [code]( const QString &c ) {
    if( code )
      *code = c;
    return false;
  };
  const QByteArray raw = QByteArray::fromBase64( cursor.toLatin1(), QByteArray::Base64UrlEncoding );
  const QJsonDocument doc = QJsonDocument::fromJson( raw );
  if( !doc.isObject() )
    return fail( QStringLiteral( "invalid_cursor" ) );
  const QJsonObject obj = doc.object();
  if( obj.value( QStringLiteral( "schema" ) ).toString() != QLatin1String( paleo::synthetic_atom::kInputsCursorSchema ) ||
      obj.value( QStringLiteral( "doc" ) ).toString() != documentId ||
      obj.value( QStringLiteral( "well" ) ).toString() != wellEntityId )
    return fail( QStringLiteral( "cursor_scope_mismatch" ) );
  bool epochOk = false;
  const quint64 cEpoch = obj.value( QStringLiteral( "epoch" ) ).toString().toULongLong( &epochOk );
  if( !epochOk || cEpoch != epoch || obj.value( QStringLiteral( "rev" ) ).toInteger( -1 ) != revision ||
      obj.value( QStringLiteral( "head" ) ).toString() != headToken )
    return fail( QStringLiteral( "stale_cursor" ) );
  const QString after = obj.value( QStringLiteral( "after" ) ).toString();
  if( after.isEmpty() || after.size() > 256 )
    return fail( QStringLiteral( "invalid_cursor" ) );
  *afterOut = after;
  return true;
}

QJsonObject candidateJson( const paleo::synthetic_atom::TdDiscoveryOutput &item )
{
  QJsonObject obj{ { QStringLiteral( "binding_id" ), item.bindingId },
                   { QStringLiteral( "selection_code" ), item.selectionCode },
                   { QStringLiteral( "use" ), paleo::document::relationUseSpecJson( item.use ) },
                   { QStringLiteral( "object_ref" ), paleo::document::modelObjectRefJson( item.objectRef ) },
                   { QStringLiteral( "source_version_id" ), item.sourceVersionId },
                   { QStringLiteral( "object_name" ), item.objectName },
                   { QStringLiteral( "executable" ), item.executable },
                   { QStringLiteral( "reason" ), item.reason } };
  if( !item.wellboreKey.isEmpty() )
    obj.insert( QStringLiteral( "wellbore_key" ), item.wellboreKey );
  if( item.executable )
  {
    const paleo::synthetic_atom::TdSelectionRef tdRef{
        paleo::synthetic_atom::kContractVersion, item.bindingId, item.use, item.objectRef };
    obj.insert( QStringLiteral( "td_ref" ), paleo::synthetic_atom::tdSelectionRefJson( tdRef ) );
  }
  return obj;
}

} // namespace

void AiChatToolRunner::runSyntheticInputs( const QJsonObject &args )
{
  using namespace paleo::synthetic_atom;
  const auto reject = [this]( const QString &code ) {
    finishActive( false, QJsonObject{ { QStringLiteral( "ok" ), false }, { QStringLiteral( "code" ), code } } );
  };
  const QPointer<AiChatToolRunner> guard( this );
  const QPointer<paleo::capability::CapabilityHost> host( m_context.capabilityHost );
  if( !host )
    return reject( QStringLiteral( "host_unavailable" ) );
  const auto expectedCtx = host->context();
  const QString readDenied = paleo::host::checkContext( expectedCtx, expectedCtx, paleo::host::Read );
  if( !readDenied.isEmpty() )
    return reject( readDenied );
  if( !m_context.catalog || !m_context.catalog->isOpen() )
    return reject( QStringLiteral( "catalog_unavailable" ) );
  if( !m_taskService )
    return reject( QStringLiteral( "task_service_unavailable" ) );
  if( !m_context.syntheticTdCandidates )
    return reject( QStringLiteral( "td_provider_unavailable" ) );

  SyntheticInputsRequest req;
  QString code = decodeSyntheticInputsRequest( args, &req );
  if( !code.isEmpty() )
    return reject( code );
  if( req.well.documentId != m_context.documentId )
    return reject( QStringLiteral( "well_ref_scope_mismatch" ) );

  const CatalogEntity wellEntity = m_context.catalog->storedEntityById( req.well.catalogEntityId );
  bool wellMapped = false;
  const qlonglong mappedWellId = wellEntity.extra.value( QStringLiteral( "areaModelWellId" ) ).toLongLong( &wellMapped );
  if( wellEntity.id != req.well.catalogEntityId || wellEntity.entityType != QLatin1String( "well" ) ||
      !wellMapped || mappedWellId != req.well.modelWellId )
    return reject( QStringLiteral( "well_model_mapping_mismatch" ) );

  const QString root = canonicalModelRoot( m_context.projectDir );
  if( root.isEmpty() )
    return reject( QStringLiteral( "model_unavailable" ) );

  const qint64 capturedRev = m_context.catalog->catalogRevision();
  const quint64 capturedEpoch = m_context.documentEpoch;
  const QString headToken = modelHeadToken( req.well );
  QString afterScopeKey;
  if( !req.cursor.isEmpty() &&
      !decodeInputsCursor( req.cursor, m_context.documentId, capturedEpoch, capturedRev,
                           req.well.catalogEntityId, headToken, &afterScopeKey, &code ) )
    return reject( code );

  const paleo::document::TimeDepthCandidatePage candPage = m_context.syntheticTdCandidates(
      req.well.catalogEntityId, req.well.modelWellId, afterScopeKey, req.pageSize,
      kInputsSlotScanCap, kInputsBindingScanCap );
  if( !candPage.ok )
    return reject( candPage.code.isEmpty() ? QStringLiteral( "td_provider_unavailable" ) : candPage.code );
  if( candPage.documentEpoch != capturedEpoch || candPage.catalogRevision != quint64( capturedRev ) )
    return reject( QStringLiteral( "stale_revision" ) );

  TdDiscoveryWorkerRequest workerReq;
  workerReq.modelDirectory = root;
  workerReq.well = req.well;
  workerReq.candidates.reserve( candPage.items.size() );
  for( const paleo::document::TimeDepthCandidate &item : candPage.items )
    workerReq.candidates.append(
        TdDiscoveryInput{ item.bindingId, item.use, item.objectRef, item.source, item.selectionCode } );

  auto resultPtr = std::make_shared<TdDiscoveryWorkerResult>();
  const int generation = m_generation;
  const QString callId = m_activeCall.id;

  PaleoTask *task = m_taskService->start(
      QStringLiteral( "Discover confirmed time-depth selections" ),
      [workerReq, resultPtr]( PaleoTask *t ) {
        *resultPtr = verifyTdDiscoveryCandidates( workerReq, [t] { return t && t->cancelRequested(); } );
        return resultPtr->ok ? QString() : resultPtr->code;
      } );
  if( !guard )
  {
    if( task )
      task->requestInterruption();
    return;
  }
  if( generation != m_generation )
  {
    if( task )
      task->requestInterruption();
    return;
  }
  if( !task )
    return reject( QStringLiteral( "task_service_unavailable" ) );

  m_activeTask = task;
  if( !activeContextIsCurrent() )
    task->requestInterruption();

  QObject::connect(
      task, &PaleoTask::finished, this,
      [this, guard, generation, callId, expectedCtx, capturedRev, capturedEpoch, headToken, req, candPage,
       resultPtr]() {
        if( !guard || generation != m_generation || !m_active || m_activeCall.id != callId )
          return;
        const auto fail = [this]( const QString &c ) {
          finishActive( false, QJsonObject{ { QStringLiteral( "ok" ), false }, { QStringLiteral( "code" ), c } } );
        };
        if( !activeContextIsCurrent() )
          return fail( QStringLiteral( "stale_session" ) );
        const auto *h = m_context.capabilityHost.data();
        if( !h )
          return fail( QStringLiteral( "host_unavailable" ) );
        const QString ctxErr = paleo::host::checkContext( h->context(), expectedCtx, paleo::host::Read );
        if( !ctxErr.isEmpty() )
          return fail( ctxErr );
        if( !m_context.catalog || !m_context.catalog->isOpen() ||
            m_context.catalog->catalogRevision() != capturedRev ||
            m_context.documentEpoch != capturedEpoch )
          return fail( QStringLiteral( "stale_revision" ) );
        if( !resultPtr->ok )
          return fail( resultPtr->code );

        QJsonArray candidates;
        for( const TdDiscoveryOutput &item : resultPtr->candidates )
          candidates.append( candidateJson( item ) );
        QJsonObject page{ { QStringLiteral( "returned_count" ), candidates.size() },
                          { QStringLiteral( "slots_scanned" ), candPage.slotsScanned },
                          { QStringLiteral( "bindings_scanned" ), candPage.bindingsScanned },
                          { QStringLiteral( "has_more" ), candPage.hasMore } };
        if( candPage.hasMore && !candPage.lastScopeKey.isEmpty() )
          page.insert( QStringLiteral( "next_cursor" ),
                       encodeInputsCursor( m_context.documentId, capturedEpoch, capturedRev,
                                           req.well.catalogEntityId, headToken, candPage.lastScopeKey ) );

        QJsonObject payload{ { QStringLiteral( "ok" ), true },
                             { QStringLiteral( "code" ), QStringLiteral( "ok" ) },
                             { QStringLiteral( "contract" ), QString::fromLatin1( kInputsContract ) },
                             { QStringLiteral( "well_ref" ), paleo::document::wellRefJson( req.well ) },
                             { QStringLiteral( "catalog_revision" ), capturedRev },
                             { QStringLiteral( "model_generation" ), resultPtr->modelGeneration },
                             { QStringLiteral( "candidates" ), candidates },
                             { QStringLiteral( "page" ), page } };
        if( candidates.isEmpty() && !candPage.hasMore )
        {
          payload.insert( QStringLiteral( "missing_selection" ), true );
          payload.insert( QStringLiteral( "guidance" ),
                          QStringLiteral( "No confirmed unique TimeDepth binding exists for this well; "
                                          "confirm a TimeDepth relation via document relation selection first." ) );
        }
        finishActive( true, payload );
      },
      Qt::SingleShotConnection );
}

void AiChatToolRunner::runSyntheticTrace( const QJsonObject &args )
{
  using namespace paleo::capability;
  const auto reject = [this]( const QJsonObject &payload ) { finishActive( false, payload ); };
  const QPointer<AiChatToolRunner> guard( this );
  const QPointer<CapabilityHost> host( m_context.capabilityHost );
  if( !host )
    return reject( QJsonObject{ { QStringLiteral( "code" ), QStringLiteral( "host_unavailable" ) } } );
  if( m_context.projectDir.isEmpty() || m_context.documentId.isEmpty() )
    return reject( QJsonObject{ { QStringLiteral( "code" ), QStringLiteral( "document_unavailable" ) } } );

  const QString operationDir = m_context.projectDir + QStringLiteral( "/.paleo/capability-ops" );
  ExecuteRequest request;
  const QJsonObject rejected = prepareHostedChatToolRequest(
      request, QString::fromLatin1( paleo::synthetic_tools::kComputeTool ), args );
  if( !rejected.isEmpty() )
    return reject( rejected );

  const int generation = m_generation;
  const QString callId = m_activeCall.id;
  const QString scope = host->callerScope( paleo::host::Caller::Agent, m_resultSession );
  const QString documentId = m_context.documentId;
  const QString projectDir = m_context.projectDir;

  if( request.publishIntent == QLatin1String( "publish" ) )
  {
    const paleo::synthetic_atom::SyntheticTracePriorPublication prior =
        paleo::synthetic_atom::priorSyntheticTracePublication(
            operationDir, projectDir, documentId, scope,
            request.inputs.value( QStringLiteral( "source_operation_id" ) ).toString(),
            request.clientRequestId );
    if( prior.found )
    {
      return finishActive( false, QJsonObject{ { QStringLiteral( "ok" ), false },
                                               { QStringLiteral( "code" ),
                                                 QStringLiteral( "synthetic_trace_already_published" ) },
                                               { QStringLiteral( "operationId" ), prior.record.operationId },
                                               { QStringLiteral( "execution" ), prior.record.execution },
                                               { QStringLiteral( "commitState" ), prior.record.commitState } } );
    }
  }

  const auto finished = [this, generation, callId, operationDir, projectDir, documentId, scope]( ExecuteResult result ) {
    if( generation != m_generation || !m_active || m_activeCall.id != callId )
      return;
    finishActive( result.ok,
                  paleo::synthetic_atom::syntheticTraceToolResponse(
                      chatToolResponse( result ), result, operationDir, projectDir, documentId, scope ) );
  };

  // Host prepare 处理只读模式下的同键重放（saved.effects=Read）以及真实效果门控。
  const HostPrepared prepared = host->prepare( request, paleo::host::Caller::Agent, {}, {}, {}, m_resultSession );
  if( !guard )
    return;
  if( !prepared.ok )
    return reject( QJsonObject{ { QStringLiteral( "code" ), prepared.code } } );

  QString rejectionCode;
  PaleoTask *task = host->start(
      prepared.handle, request, this,
      aiToolSpec( QString::fromLatin1( paleo::synthetic_tools::kComputeTool ) ).title, finished, &rejectionCode );
  if( !guard )
  {
    if( task )
      task->requestInterruption();
    return;
  }
  if( generation != m_generation )
  {
    if( task )
    {
      if( m_explicitCancelGeneration > generation )
        task->requestCancel();
      else
        task->requestInterruption();
    }
    return;
  }
  m_activeTask = task;
  if( task && !activeContextIsCurrent() )
    task->requestInterruption();
  if( !task )
    reject( QJsonObject{ { QStringLiteral( "code" ), rejectionCode } } );
}

void AiChatToolRunner::runSyntheticTraceRead( const QJsonObject &args )
{
  using namespace paleo::synthetic_atom;
  const auto fail = [this]( const QString &code ) {
    finishActive( false, QJsonObject{ { QStringLiteral( "ok" ), false }, { QStringLiteral( "code" ), code } } );
  };
  const QPointer<AiChatToolRunner> guard( this );
  const QPointer<paleo::capability::CapabilityHost> host( m_context.capabilityHost );
  if( !host || !host->recovery() )
    return fail( QStringLiteral( "host_unavailable" ) );
  const auto ctx = host->context();
  const QString readErr = paleo::host::checkContext( ctx, ctx, paleo::host::Read );
  if( !readErr.isEmpty() )
    return fail( readErr );

  SyntheticReadRequest req;
  QString code = decodeSyntheticReadRequest( args, &req );
  if( !code.isEmpty() )
    return fail( code );

  const QString scope = host->callerScope( paleo::host::Caller::Agent, m_resultSession );
  const QString operationDir = m_context.projectDir + QStringLiteral( "/.paleo/capability-ops" );
  // 纯只读记录定位：不经过 get()/results() 的 reconcile 写入路径。
  const SyntheticTraceRecordAccess access =
      lookupSyntheticTraceRecord( operationDir, m_context.projectDir, m_context.documentId, scope, req.operationId );
  if( !access.ok )
    return fail( access.code );

  const paleo::capability::OperationLog::Record &record = access.record;
  if( record.artifactManifest.isEmpty() ||
      ( record.execution != QLatin1String( "succeeded" ) && record.commitState != QLatin1String( "committed" ) ) )
  {
    return finishActive( false, QJsonObject{ { QStringLiteral( "ok" ), false },
                                             { QStringLiteral( "code" ), QStringLiteral( "synthetic_result_unavailable" ) },
                                             { QStringLiteral( "execution" ), record.execution },
                                             { QStringLiteral( "commitState" ), record.commitState } } );
  }

  SyntheticTracePlan plan;
  if( !SyntheticTracePlan::fromJson( record.frozenRequest.value( QStringLiteral( "plan" ) ).toObject(), &plan, &code ) )
    return fail( QStringLiteral( "synthetic_result_mismatch" ) );

  QString computedBy = req.operationId;
  if( record.frozenRequest.value( QStringLiteral( "phase" ) ).toString() == QLatin1String( "publish" ) )
  {
    computedBy = record.frozenRequest.value( QStringLiteral( "sourceOperationId" ) ).toString();
    if( !isOpaqueId( computedBy ) )
      return fail( QStringLiteral( "synthetic_result_mismatch" ) );
  }

  ManifestPortDigest timeMan, ampMan, qcMan;
  for( const QJsonValue &val : record.artifactManifest.value( QStringLiteral( "ports" ) ).toArray() )
  {
    const QJsonObject port = val.toObject();
    const QString portId = port.value( QStringLiteral( "portId" ) ).toString();
    bool sizeOk = false;
    const qint64 size = port.value( QStringLiteral( "byteSize" ) ).toString().toLongLong( &sizeOk );
    const QString sha = port.value( QStringLiteral( "sha256" ) ).toString();
    if( !sizeOk || size <= 0 || sha.size() != 64 )
      return fail( QStringLiteral( "synthetic_result_unavailable" ) );
    if( portId == QLatin1String( kTimePort ) )
    {
      if( size > kMaxTimePortBytes )
        return fail( QStringLiteral( "synthetic_result_invalid" ) );
      timeMan = { size, sha };
    }
    else if( portId == QLatin1String( kAmplitudePort ) )
    {
      if( size > kMaxAmplitudePortBytes )
        return fail( QStringLiteral( "synthetic_result_invalid" ) );
      ampMan = { size, sha };
    }
    else if( portId == QLatin1String( kQcPort ) )
    {
      if( size > kMaxQcJsonBytes )
        return fail( QStringLiteral( "synthetic_result_invalid" ) );
      qcMan = { size, sha };
    }
  }
  if( timeMan.sha256.isEmpty() || ampMan.sha256.isEmpty() || qcMan.sha256.isEmpty() )
    return fail( QStringLiteral( "synthetic_result_unavailable" ) );
  if( ( timeMan.byteSize % 8 ) != 0 )
    return fail( QStringLiteral( "synthetic_result_invalid" ) );
  const qint64 totalSamples64 = timeMan.byteSize / 8;
  if( totalSamples64 <= 4 || totalSamples64 > kMaxOutputSamples ||
      ampMan.byteSize != totalSamples64 * 4 ||
      std::abs( int( totalSamples64 ) - plan.expectedOutputSamples ) > 1 )
    return fail( QStringLiteral( "synthetic_result_invalid" ) );

  const QString scopeHash = paleo::capability::operationDigest(
      QJsonObject{ { QStringLiteral( "doc" ), m_context.documentId }, { QStringLiteral( "scope" ), scope } } );
  int firstSample = req.firstSample;
  int sampleCount = req.sampleCount;
  if( !req.cursor.isEmpty() )
  {
    ReadCursorState cState;
    if( !decodeReadCursor( req.cursor, req.operationId, scopeHash, timeMan.sha256, ampMan.sha256, qcMan.sha256,
                           &cState, &code ) )
      return fail( code );
    firstSample = cState.nextSample;
    if( !req.hasSampleCount )
      sampleCount = cState.sampleCount;
  }
  const int totalSamples = int( totalSamples64 );
  if( firstSample < 0 || firstSample >= totalSamples )
    return fail( QStringLiteral( "synthetic_window_out_of_range" ) );
  const int actualCount = qMin( sampleCount, totalSamples - firstSample );

  const QJsonObject summaryObj = QJsonDocument::fromJson( record.summaryJson ).object();
  QJsonObject operationJson{ { QStringLiteral( "execution" ), record.execution },
                             { QStringLiteral( "commitState" ), record.commitState },
                             { QStringLiteral( "computeCount" ), record.computeCount } };
  if( summaryObj.contains( QStringLiteral( "receipt" ) ) )
    operationJson.insert( QStringLiteral( "receipt" ), summaryObj.value( QStringLiteral( "receipt" ) ) );

  const QJsonObject currentnessJson = assessSyntheticTdCurrentness( m_context.catalog, plan );

  struct State
  {
    SyntheticTracePlan plan;
    QString operationId, computedBy, scope, scopeHash;
    QJsonObject operationJson, currentnessJson;
    ManifestPortDigest time, amp, qc;
    int firstSample = 0;
    int count = 0;
    int maxEnvelopeBytes = 0;
    QByteArray qcBytes;
    ParsedSyntheticQc parsedQc;
    QByteArray timeSlice;
    QByteArray ampSlice;
  };
  auto state = std::make_shared<State>();
  state->plan = plan;
  state->operationId = req.operationId;
  state->computedBy = computedBy;
  state->scope = scope;
  state->scopeHash = scopeHash;
  state->operationJson = operationJson;
  state->currentnessJson = currentnessJson;
  state->time = timeMan;
  state->amp = ampMan;
  state->qc = qcMan;
  state->firstSample = firstSample;
  state->count = actualCount;
  state->maxEnvelopeBytes = m_activeQuotaBytes;

  struct Page
  {
    std::function<void( int stage, qint64 offset, QByteArray acc, int pages )> step;
  };
  const auto page = std::make_shared<Page>();
  const auto release = [page] {
    QTimer::singleShot( 0, [page] { page->step = nullptr; } );
  };
  const int generation = m_generation;
  const QString callId = m_activeCall.id;

  // stage 0 = QC.json 分页；stage 1 = TIME.f64le 对齐切片；stage 2 = AMPLITUDE.f32le 对齐切片。
  page->step = [this, generation, callId, state, page, release]( int stage, qint64 offset, QByteArray acc,
                                                                 int pages ) mutable {
    const QPointer<AiChatToolRunner> guard( this );
    const QPointer<paleo::capability::CapabilityHost> host( m_context.capabilityHost );
    const auto finish = [this, &release]( const QJsonObject &payload ) {
      release();
      finishActive( payload.value( QStringLiteral( "ok" ) ).toBool(), payload );
    };
    const auto failRead = [&finish]( const QString &c ) {
      finish( QJsonObject{ { QStringLiteral( "ok" ), false }, { QStringLiteral( "code" ), c } } );
    };
    if( !guard || generation != m_generation || !m_active || m_activeCall.id != callId )
      return release();
    if( !host || !host->recovery() )
      return failRead( QStringLiteral( "host_unavailable" ) );

    const QString portId = stage == 0 ? QString::fromLatin1( kQcPort )
                                      : ( stage == 1 ? QString::fromLatin1( kTimePort )
                                                     : QString::fromLatin1( kAmplitudePort ) );
    const QString expectedSha = stage == 0 ? state->qc.sha256
                                           : ( stage == 1 ? state->time.sha256 : state->amp.sha256 );
    const int maxBytes = stage == 0 ? kReadPageBytes : ( stage == 1 ? state->count * 8 : state->count * 4 );
    if( stage == 0 && pages >= kMaxQcPages )
      return failRead( QStringLiteral( "synthetic_result_invalid" ) );

    QString err;
    PaleoTask *task = host->recovery()->read(
        state->scope, state->operationId, portId, offset, maxBytes, this,
        [this, generation, callId, state, stage, offset, acc = std::move( acc ), pages, page, release, portId,
         expectedSha]( QJsonObject result ) mutable {
          const QPointer<AiChatToolRunner> guard( this );
          const auto finish = [this, &release]( const QJsonObject &payload ) {
            release();
            finishActive( payload.value( QStringLiteral( "ok" ) ).toBool(), payload );
          };
          const auto failStep = [&finish]( const QString &c ) {
            finish( QJsonObject{ { QStringLiteral( "ok" ), false }, { QStringLiteral( "code" ), c } } );
          };
          if( !guard || generation != m_generation || !m_active || m_activeCall.id != callId )
            return release();
          if( !result.value( QStringLiteral( "ok" ) ).toBool() )
            return failStep( result.value( QStringLiteral( "code" ) ).toString() );
          if( result.value( QStringLiteral( "portId" ) ).toString() != portId ||
              result.value( QStringLiteral( "integrity" ) )
                      .toObject()
                      .value( QStringLiteral( "artifactSha256" ) )
                      .toString() != expectedSha )
            return failStep( QStringLiteral( "result_changed" ) );

          const QByteArray chunk =
              QByteArray::fromBase64( result.value( QStringLiteral( "data" ) ).toString().toLatin1() );
          acc.append( chunk );

          if( stage == 0 )
          {
            if( acc.size() > kMaxQcJsonBytes )
              return failStep( QStringLiteral( "synthetic_result_invalid" ) );
            if( result.value( QStringLiteral( "hasMore" ) ).toBool() )
            {
              bool ok = false;
              const qint64 nextOffset = result.value( QStringLiteral( "nextOffset" ) ).toString().toLongLong( &ok );
              if( !ok || nextOffset != offset + chunk.size() || chunk.isEmpty() )
                return failStep( QStringLiteral( "result_changed" ) );
              page->step( 0, nextOffset, std::move( acc ), pages + 1 );
              return;
            }
            if( acc.size() != state->qc.byteSize )
              return failStep( QStringLiteral( "result_changed" ) );
            state->qcBytes = acc;
            QString qcErr = parseSyntheticTraceQc( state->qcBytes, state->operationId, state->computedBy, state->plan,
                                                   state->time, state->amp, &state->parsedQc );
            if( !qcErr.isEmpty() )
              return failStep( qcErr );
            page->step( 1, qint64( state->firstSample ) * 8, {}, 0 );
            return;
          }
          if( stage == 1 )
          {
            if( acc.size() != state->count * 8 )
              return failStep( QStringLiteral( "result_changed" ) );
            state->timeSlice = std::move( acc );
            page->step( 2, qint64( state->firstSample ) * 4, {}, 0 );
            return;
          }
          if( acc.size() != state->count * 4 )
            return failStep( QStringLiteral( "result_changed" ) );
          state->ampSlice = std::move( acc );
          QString pageErr;
          QJsonObject payload = buildSyntheticTraceReadPage(
              state->parsedQc, state->timeSlice, state->ampSlice, state->firstSample, state->count,
              state->operationId, state->scopeHash, state->qc.sha256, state->operationJson,
              state->currentnessJson, state->maxEnvelopeBytes, &pageErr );
          if( payload.isEmpty() )
            return failStep( pageErr );
          finish( payload );
        },
        &err );
    if( !guard )
    {
      if( task )
        task->requestInterruption();
      return release();
    }
    if( generation != m_generation )
    {
      if( task )
      {
        if( m_explicitCancelGeneration > generation )
          task->requestCancel();
        else
          task->requestInterruption();
      }
      return release();
    }
    m_activeTask = task;
    if( task && !activeContextIsCurrent() )
      task->requestInterruption();
    if( !task )
      failRead( err );
  };
  page->step( 0, 0, {}, 0 );
}

// 层：功能
// workflow/aichattoolrunner_traceinversion.cpp — K1 三工具（inputs / compute / read）的 runner 精确分派实现。
#include "aichattoolrunner.h"
#include "../catalog/datacatalog.h"
#include "ai/chat/domaintools.h"
#include "ai/chat/traceinversiontools.h"
#include "capabilitygateway.h"
#include "capabilityhost.h"
#include "capabilityrecovery.h"
#include "../catalog/datacatalog_api.h"
#include "io/areamodel.h"
#include "services/traceinversioncontract.h"
#include "services/traceinversioninputs.h"
#include "services/traceinversionresult.h"
#include "traceinversionoperation.h"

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
constexpr int kMaxQcPages = 8;
constexpr char kInputsCursorSchema[] = "paleo.trace-inversion-inputs-cursor.v1";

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
  const QFileInfo dir( paleo::area_model::directory( project ) );
  const QString root = dir.canonicalFilePath();
  const QFileInfo db( root + QStringLiteral( "/data.sqlite" ) );
  if( root.isEmpty() || linkLike( dir ) || !dir.isDir() || !samePath( root, dir.canonicalFilePath() ) ||
      linkLike( db ) || !db.isFile() || !samePath( db.canonicalFilePath(), root + QStringLiteral( "/data.sqlite" ) ) )
    return {};
  return root;
}

QString encodeInputsCursor( const QString &assetId, const QString &versionId, qint64 revision,
                            const QString &generation, const QString &lastRowKey )
{
  const QJsonObject obj{ { QStringLiteral( "schema" ), QLatin1String( kInputsCursorSchema ) },
                         { QStringLiteral( "asset_id" ), assetId },
                         { QStringLiteral( "version_id" ), versionId },
                         { QStringLiteral( "rev" ), double( revision ) },
                         { QStringLiteral( "gen" ), generation },
                         { QStringLiteral( "after" ), lastRowKey } };
  return QString::fromLatin1(
      QJsonDocument( obj ).toJson( QJsonDocument::Compact ).toBase64( QByteArray::Base64UrlEncoding ) );
}

bool decodeInputsCursor( const QString &cursor, const QString &assetId, const QString &versionId,
                         qint64 currentRevision, const QString &currentGeneration, QString *afterOut,
                         QString *code )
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
  if( obj.value( QStringLiteral( "schema" ) ).toString() != QLatin1String( kInputsCursorSchema ) ||
      obj.value( QStringLiteral( "asset_id" ) ).toString() != assetId ||
      obj.value( QStringLiteral( "version_id" ) ).toString() != versionId )
    return fail( QStringLiteral( "invalid_cursor" ) );
  if( obj.value( QStringLiteral( "rev" ) ).toInteger( -1 ) != currentRevision ||
      obj.value( QStringLiteral( "gen" ) ).toString() != currentGeneration )
    return fail( QStringLiteral( "stale_cursor" ) );
  const QString after = obj.value( QStringLiteral( "after" ) ).toString();
  if( after.size() != 20 )
    return fail( QStringLiteral( "invalid_cursor" ) );
  *afterOut = after;
  return true;
}

QJsonObject candidateJson( const paleo::trace_inversion_atom::DiscoveryCandidateOutput &item )
{
  QJsonObject obj{ { QStringLiteral( "survey_entity_id" ), item.surveyEntityId },
                   { QStringLiteral( "survey_name" ), item.surveyName },
                   { QStringLiteral( "volume_id" ), QString::number( item.volumeId ) },
                   { QStringLiteral( "link_role" ), item.linkRole },
                   { QStringLiteral( "link_primary" ), item.linkPrimary },
                   { QStringLiteral( "supported" ), item.supported },
                   { QStringLiteral( "reason" ), item.reason },
                   { QStringLiteral( "amplitude_unit" ), item.amplitudeUnit } };
  if( item.supported )
  {
    obj.insert( QStringLiteral( "input_ref" ), paleo::trace_inversion_atom::seismicInputRefJson( item.inputRef ) );
    obj.insert( QStringLiteral( "trace_count" ), QString::number( item.inputRef.traceCount ) );
    obj.insert( QStringLiteral( "sampling" ), obj.value( QStringLiteral( "input_ref" ) ).toObject().value( QStringLiteral( "sampling" ) ) );
  }
  return obj;
}

} // namespace

void AiChatToolRunner::runTraceInversionInputs( const QJsonObject &args )
{
  using namespace paleo::trace_inversion_atom;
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
  if( !m_context.versionSourceResolver )
    return reject( QStringLiteral( "source_resolver_unavailable" ) );

  InputsRequest req;
  QString code = decodeInputsRequest( args, &req );
  if( !code.isEmpty() )
    return reject( code );

  const QString root = canonicalModelRoot( m_context.projectDir );
  if( root.isEmpty() )
    return reject( QStringLiteral( "model_unavailable" ) );

  const CatalogAsset asset = m_context.catalog->assetById( req.assetId );
  if( asset.id != req.assetId )
    return reject( QStringLiteral( "asset_not_found" ) );
  const CatalogVersion version = m_context.catalog->versionById( req.versionId );
  if( version.id != req.versionId || version.assetId != req.assetId )
    return reject( QStringLiteral( "version_not_found" ) );

  const paleo::document::SourceRecord source = m_context.versionSourceResolver( req.versionId );
  const QString versionFp = paleo::document::SourceFingerprint::fromStored( version.sha256 ).stored();
  if( !source.ref.valid() || source.versionId != req.versionId ||
      source.ref.documentId != m_context.documentId ||
      source.fingerprint.stored() != versionFp ||
      !samePath( QFileInfo( source.modelDirectory ).canonicalFilePath(), root ) )
    return reject( QStringLiteral( "source_mapping_unavailable" ) );

  const qint64 capturedRev = m_context.catalog->catalogRevision();
  const QString versionGen = version.extra.value( QStringLiteral( "areaModelGeneration" ) ).toString();
  QString afterKey;
  if( !req.cursor.isEmpty() &&
      !decodeInputsCursor( req.cursor, req.assetId, req.versionId, capturedRev, versionGen, &afterKey, &code ) )
    return reject( code );

  bool cursorValid = false;
  const CatalogPage<EntityAssetLink> linkPage = m_context.catalog->assetLinkPage(
      req.assetId, QStringLiteral( "seismic_volume" ), afterKey, req.pageSize, kInputsLinkScanCap, &cursorValid );
  if( !cursorValid )
    return reject( QStringLiteral( "invalid_cursor" ) );

  DiscoveryWorkerRequest workerReq;
  workerReq.modelDirectory = root;
  workerReq.documentId = m_context.documentId;
  workerReq.assetId = req.assetId;
  workerReq.versionId = req.versionId;
  workerReq.versionGeneration = versionGen;
  workerReq.source = source;
  workerReq.candidates.reserve( linkPage.items.size() );
  for( const EntityAssetLink &link : linkPage.items )
  {
    DiscoveryCandidateInput cand;
    cand.linkEntityId = link.entityId;
    cand.linkEntityType = link.entityType;
    cand.linkRole = link.role;
    cand.linkUnresolved = link.unresolved;
    cand.linkPrimary = link.isPrimary;
    cand.linkOrdinal = link.ordinal;
    const CatalogEntity entity = m_context.catalog->storedEntityById( link.entityId );
    if( entity.id == link.entityId )
    {
      cand.surveyName = entity.name;
      cand.surveyGeneration = entity.extra.value( QStringLiteral( "areaModelGeneration" ) ).toString();
      cand.areaModelVolumeId = entity.extra.value( QStringLiteral( "areaModelVolumeId" ) ).toLongLong();
    }
    workerReq.candidates.append( cand );
  }

  auto resultPtr = std::make_shared<DiscoveryWorkerResult>();
  const int generation = m_generation;
  const QString callId = m_activeCall.id;
  const auto hasMoreLinks = linkPage.hasMore;
  const auto totalLinks = linkPage.totalCount;
  const auto rowsVisited = linkPage.rowsVisited;
  const QString lastKey = linkPage.lastKey;

  PaleoTask *task = m_taskService->start(
      QStringLiteral( "Discover seismic trace inversion inputs" ),
      [workerReq, resultPtr]( PaleoTask *t ) {
        *resultPtr = verifySeismicInversionInputs( workerReq, [t] { return t && t->cancelRequested(); } );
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
      [this, guard, generation, callId, expectedCtx, capturedRev, req, source, versionGen, hasMoreLinks,
       totalLinks, rowsVisited, lastKey, resultPtr]() {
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
            m_context.catalog->catalogRevision() != capturedRev )
          return fail( QStringLiteral( "stale_revision" ) );
        if( !m_context.versionSourceResolver )
          return fail( QStringLiteral( "source_resolver_unavailable" ) );
        const auto currentSource = m_context.versionSourceResolver( req.versionId );
        if( currentSource.ref != source.ref || currentSource.fingerprint != source.fingerprint ||
            currentSource.modelDirectory != source.modelDirectory )
          return fail( QStringLiteral( "source_revision_changed" ) );
        if( !resultPtr->ok )
          return fail( resultPtr->code );

        QJsonArray candidates;
        for( const DiscoveryCandidateOutput &item : resultPtr->candidates )
          candidates.append( candidateJson( item ) );
        QJsonObject page{ { QStringLiteral( "returned_count" ), candidates.size() },
                          { QStringLiteral( "rows_visited" ), rowsVisited },
                          { QStringLiteral( "total_links" ), totalLinks },
                          { QStringLiteral( "has_more" ), hasMoreLinks } };
        if( hasMoreLinks && !lastKey.isEmpty() )
          page.insert( QStringLiteral( "next_cursor" ),
                       encodeInputsCursor( req.assetId, req.versionId, capturedRev, versionGen, lastKey ) );

        finishActive( true,
                      QJsonObject{ { QStringLiteral( "ok" ), true },
                                   { QStringLiteral( "code" ), QStringLiteral( "ok" ) },
                                   { QStringLiteral( "contract" ), QString::fromLatin1( kInputsContract ) },
                                   { QStringLiteral( "asset_id" ), req.assetId },
                                   { QStringLiteral( "version_id" ), req.versionId },
                                   { QStringLiteral( "catalog_revision" ), capturedRev },
                                   { QStringLiteral( "model_generation" ), resultPtr->modelGeneration },
                                   { QStringLiteral( "candidates" ), candidates },
                                   { QStringLiteral( "page" ), page } } );
      },
      Qt::SingleShotConnection );
}

void AiChatToolRunner::runTraceRelativeInversion( const QJsonObject &args )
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
      request, QString::fromLatin1( paleo::trace_inversion_tools::kComputeTool ), args );
  if( !rejected.isEmpty() )
    return reject( rejected );
  if( m_context.catalog && m_context.catalog->refusesWrites() )
    return reject( QJsonObject{ { QStringLiteral( "code" ), QStringLiteral( "project_read_only" ) } } );

  const int generation = m_generation;
  const QString callId = m_activeCall.id;
  const QString scope = host->callerScope( paleo::host::Caller::Agent, m_resultSession );
  const QString documentId = m_context.documentId;
  const QString projectDir = m_context.projectDir;

  if( request.publishIntent == QLatin1String( "publish" ) )
  {
    const paleo::trace_inversion_atom::TraceInversionPriorPublication prior =
        paleo::trace_inversion_atom::priorTraceInversionPublication(
            operationDir, projectDir, documentId, scope,
            request.inputs.value( QStringLiteral( "source_operation_id" ) ).toString(),
            request.clientRequestId );
    if( prior.found )
    {
      return finishActive( false, QJsonObject{ { QStringLiteral( "ok" ), false },
                                               { QStringLiteral( "code" ),
                                                 QStringLiteral( "trace_inversion_already_published" ) },
                                               { QStringLiteral( "operationId" ), prior.record.operationId },
                                               { QStringLiteral( "execution" ), prior.record.execution },
                                               { QStringLiteral( "commitState" ), prior.record.commitState } } );
    }
  }

  const auto finished = [this, generation, callId, operationDir, projectDir, documentId, scope]( ExecuteResult result ) {
    if( generation != m_generation || !m_active || m_activeCall.id != callId )
      return;
    finishActive( result.ok,
                  paleo::trace_inversion_atom::traceInversionToolResponse(
                      chatToolResponse( result ), result, operationDir, projectDir, documentId, scope ) );
  };

  const HostPrepared prepared = host->prepare( request, paleo::host::Caller::Agent, {}, {}, {}, m_resultSession );
  if( !guard )
    return;
  if( !prepared.ok )
    return reject( QJsonObject{ { QStringLiteral( "code" ), prepared.code } } );

  QString rejectionCode;
  PaleoTask *task = host->start(
      prepared.handle, request, this,
      aiToolSpec( QString::fromLatin1( paleo::trace_inversion_tools::kComputeTool ) ).title, finished,
      &rejectionCode );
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

void AiChatToolRunner::runTraceInversionRead( const QJsonObject &args )
{
  using namespace paleo::trace_inversion_atom;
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

  ReadRequest req;
  QString code = decodeReadRequest( args, &req );
  if( !code.isEmpty() )
    return fail( code );

  const QString scope = host->callerScope( paleo::host::Caller::Agent, m_resultSession );
  const QString operationDir = m_context.projectDir + QStringLiteral( "/.paleo/capability-ops" );
  const TraceInversionRecordAccess access =
      lookupTraceInversionRecord( operationDir, m_context.projectDir, m_context.documentId, scope, req.operationId );
  if( !access.ok )
    return fail( access.code );

  const paleo::capability::OperationLog::Record &record = access.record;
  if( record.artifactManifest.isEmpty() ||
      ( record.execution != QLatin1String( "succeeded" ) && record.commitState != QLatin1String( "committed" ) ) )
  {
    return finishActive( false, QJsonObject{ { QStringLiteral( "ok" ), false },
                                             { QStringLiteral( "code" ), QStringLiteral( "trace_inversion_result_unavailable" ) },
                                             { QStringLiteral( "execution" ), record.execution },
                                             { QStringLiteral( "commitState" ), record.commitState } } );
  }

  TraceInversionPlan plan;
  if( !TraceInversionPlan::fromJson( record.frozenRequest.value( QStringLiteral( "plan" ) ).toObject(), &plan, &code ) )
    return fail( QStringLiteral( "trace_inversion_result_mismatch" ) );

  QString computedBy = req.operationId;
  if( record.frozenRequest.value( QStringLiteral( "phase" ) ).toString() == QLatin1String( "publish" ) )
  {
    computedBy = record.frozenRequest.value( QStringLiteral( "sourceOperationId" ) ).toString();
    if( !isOpaqueId( computedBy ) )
      return fail( QStringLiteral( "trace_inversion_result_mismatch" ) );
  }

  ManifestPortDigest reflMan, relMan, wavMan, qcMan;
  const QJsonObject described = host->recovery()->results( scope, req.operationId );
  for( const QJsonValue &val : described.value( QStringLiteral( "ports" ) ).toArray() )
  {
    const QJsonObject port = val.toObject();
    const QString portId = port.value( QStringLiteral( "portId" ) ).toString();
    bool sizeOk = false;
    const qint64 size = port.value( QStringLiteral( "byteSize" ) ).toString().toLongLong( &sizeOk );
    const QString sha = port.value( QStringLiteral( "sha256" ) ).toString();
    if( !sizeOk || size <= 0 || sha.size() != 64 )
      return fail( QStringLiteral( "trace_inversion_result_unavailable" ) );
    if( portId == QLatin1String( kReflectivityPort ) )
    {
      if( size > kMaxPortF32Bytes )
        return fail( QStringLiteral( "trace_inversion_result_invalid" ) );
      reflMan = { size, sha };
    }
    else if( portId == QLatin1String( kRelativePort ) )
    {
      if( size > kMaxPortF32Bytes )
        return fail( QStringLiteral( "trace_inversion_result_invalid" ) );
      relMan = { size, sha };
    }
    else if( portId == QLatin1String( kWaveletPort ) )
    {
      if( size > kMaxWaveletJsonBytes )
        return fail( QStringLiteral( "trace_inversion_result_invalid" ) );
      wavMan = { size, sha };
    }
    else if( portId == QLatin1String( kQcPort ) )
    {
      if( size > kMaxQcJsonBytes )
        return fail( QStringLiteral( "trace_inversion_result_invalid" ) );
      qcMan = { size, sha };
    }
  }
  if( reflMan.sha256.isEmpty() || relMan.sha256.isEmpty() || wavMan.sha256.isEmpty() || qcMan.sha256.isEmpty() )
    return fail( QStringLiteral( "trace_inversion_result_unavailable" ) );
  if( reflMan.byteSize != relMan.byteSize || ( reflMan.byteSize % 4 ) != 0 ||
      reflMan.byteSize != qint64( plan.inputRef.sampling.sampleCount ) * 4 )
    return fail( QStringLiteral( "trace_inversion_result_invalid" ) );

  const QString scopeHash = paleo::capability::operationDigest(
      QJsonObject{ { QStringLiteral( "doc" ), m_context.documentId }, { QStringLiteral( "scope" ), scope } } );
  int firstSample = req.firstSample;
  int sampleCount = req.sampleCount;
  if( !req.cursor.isEmpty() )
  {
    ReadCursorState cState;
    if( !decodeReadCursor( req.cursor, req.operationId, scopeHash, reflMan.sha256, relMan.sha256, qcMan.sha256,
                           &cState, &code ) )
      return fail( code );
    firstSample = cState.nextSample;
    if( !req.hasSampleCount )
      sampleCount = cState.sampleCount;
  }
  const int totalSamples = plan.inputRef.sampling.sampleCount;
  if( firstSample < 0 || firstSample >= totalSamples )
    return fail( QStringLiteral( "trace_window_out_of_range" ) );
  const int actualCount = qMin( sampleCount, totalSamples - firstSample );

  struct State
  {
    TraceInversionPlan plan;
    QString operationId, computedBy, scope, scopeHash, execution, commitState;
    int computeCount = 0;
    ManifestPortDigest refl, rel, wav, qc;
    int firstSample = 0;
    int count = 0;
    QByteArray qcBytes;
    ParsedTraceQc parsedQc;
    QByteArray reflSlice;
    QByteArray relSlice;
  };
  auto state = std::make_shared<State>();
  state->plan = plan;
  state->operationId = req.operationId;
  state->computedBy = computedBy;
  state->scope = scope;
  state->scopeHash = scopeHash;
  state->execution = record.execution;
  state->commitState = record.commitState;
  state->computeCount = record.computeCount;
  state->refl = reflMan;
  state->rel = relMan;
  state->wav = wavMan;
  state->qc = qcMan;
  state->firstSample = firstSample;
  state->count = actualCount;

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

  // stage 0 = QC.json 分页读取；stage 1 = REFLECTIVITY 精确字节窗；stage 2 = RELATIVE 精确字节窗。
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
                                      : ( stage == 1 ? QString::fromLatin1( kReflectivityPort )
                                                     : QString::fromLatin1( kRelativePort ) );
    const QString expectedSha = stage == 0 ? state->qc.sha256
                                           : ( stage == 1 ? state->refl.sha256 : state->rel.sha256 );
    const int maxBytes = stage == 0 ? kReadPageBytes : state->count * 4;
    if( stage == 0 && pages >= kMaxQcPages )
      return failRead( QStringLiteral( "trace_inversion_result_invalid" ) );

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
              return failStep( QStringLiteral( "trace_inversion_result_invalid" ) );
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
            QString qcErr = parseTraceInversionQc( state->qcBytes, state->operationId, state->computedBy, state->plan,
                                                   state->refl, state->rel, state->wav, &state->parsedQc );
            if( !qcErr.isEmpty() )
              return failStep( qcErr );
            page->step( 1, qint64( state->firstSample ) * 4, {}, 0 );
            return;
          }
          if( acc.size() != state->count * 4 )
            return failStep( QStringLiteral( "result_changed" ) );
          if( stage == 1 )
          {
            state->reflSlice = std::move( acc );
            page->step( 2, qint64( state->firstSample ) * 4, {}, 0 );
            return;
          }
          state->relSlice = std::move( acc );
          QString pageErr;
          QJsonObject payload = buildTraceInversionReadPage(
              state->parsedQc, state->reflSlice, state->relSlice, state->firstSample, state->count,
              state->operationId, state->scopeHash, state->qc.sha256, &pageErr );
          if( payload.isEmpty() )
            return failStep( pageErr );
          payload.insert( QStringLiteral( "operation" ),
                          QJsonObject{ { QStringLiteral( "execution" ), state->execution },
                                       { QStringLiteral( "commitState" ), state->commitState },
                                       { QStringLiteral( "computeCount" ), state->computeCount } } );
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

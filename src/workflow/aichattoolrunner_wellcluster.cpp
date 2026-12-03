// 层：功能
// workflow/aichattoolrunner_wellcluster.cpp — M1 两工具（compute 三阶段 / typed read）的 runner 精确分派实现。
#include "aichattoolrunner.h"
#include "ai/chat/domaintools.h"
#include "ai/chat/wellclustertools.h"
#include "capabilitygateway.h"
#include "capabilityhost.h"
#include "capabilityrecovery.h"
#include "catalog/datacatalog.h"
#include "services/wellclustercontract.h"
#include "services/wellclustermodel.h"
#include "services/wellclusterresult.h"
#include "wellclusteroperation.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QPointer>
#include <QTimer>

#include <memory>

namespace
{

QJsonObject operationJsonOf( const paleo::capability::OperationLog::Record &record )
{
  const QJsonObject summaryObj = QJsonDocument::fromJson( record.summaryJson ).object();
  QJsonObject out{ { QStringLiteral( "execution" ), record.execution },
                   { QStringLiteral( "commitState" ), record.commitState },
                   { QStringLiteral( "computeCount" ), record.computeCount } };
  if( summaryObj.contains( QStringLiteral( "receipt" ) ) )
    out.insert( QStringLiteral( "receipt" ), summaryObj.value( QStringLiteral( "receipt" ) ) );
  return out;
}

} // namespace

void AiChatToolRunner::runWellCluster( const QJsonObject &args )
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
  const QJsonObject rejected =
      prepareHostedChatToolRequest( request, QString::fromLatin1( paleo::well_cluster_tools::kComputeTool ), args );
  if( !rejected.isEmpty() )
    return reject( rejected );

  const int generation = m_generation;
  const QString callId = m_activeCall.id;
  const QString scope = host->callerScope( paleo::host::Caller::Agent, m_resultSession );
  const QString documentId = m_context.documentId;
  const QString projectDir = m_context.projectDir;

  if( request.publishIntent == QLatin1String( "publish" ) )
  {
    const paleo::well_cluster::WellClusterPriorPublication prior = paleo::well_cluster::priorWellClusterPublication(
        operationDir, projectDir, documentId, scope, request.inputs.value( QStringLiteral( "source_operation_id" ) ).toString(),
        request.clientRequestId );
    if( prior.found )
    {
      return finishActive( false, QJsonObject{ { QStringLiteral( "ok" ), false },
                                               { QStringLiteral( "code" ), QStringLiteral( "cluster_already_published" ) },
                                               { QStringLiteral( "operationId" ), prior.record.operationId },
                                               { QStringLiteral( "execution" ), prior.record.execution },
                                               { QStringLiteral( "commitState" ), prior.record.commitState } } );
    }
  }

  const auto finished = [this, generation, callId, operationDir, projectDir, documentId, scope]( ExecuteResult result ) {
    if( generation != m_generation || !m_active || m_activeCall.id != callId )
      return;
    finishActive( result.ok, paleo::well_cluster::wellClusterToolResponse( chatToolResponse( result ), result, operationDir,
                                                                            projectDir, documentId, scope ) );
  };

  // Host prepare 处理只读模式下的同键重放（saved.effects=Read）以及真实效果门控。
  const HostPrepared prepared = host->prepare( request, paleo::host::Caller::Agent, {}, {}, {}, m_resultSession );
  if( !guard )
    return;
  if( !prepared.ok )
    return reject( QJsonObject{ { QStringLiteral( "code" ), prepared.code } } );

  QString rejectionCode;
  PaleoTask *task = host->start( prepared.handle, request, this,
                                 aiToolSpec( QString::fromLatin1( paleo::well_cluster_tools::kComputeTool ) ).title, finished,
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

void AiChatToolRunner::runWellClusterRead( const QJsonObject &args )
{
  using namespace paleo::well_cluster;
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

  WellClusterReadRequest req;
  QString code = decodeWellClusterReadRequest( args, &req );
  if( !code.isEmpty() )
    return fail( code );

  const QString scope = host->callerScope( paleo::host::Caller::Agent, m_resultSession );
  const QString operationDir = m_context.projectDir + QStringLiteral( "/.paleo/capability-ops" );
  // 纯只读记录定位：不经过 get()/results() 的 reconcile 写入路径，不要求训练/应用源 provider 在线。
  const WellClusterRecordAccess access =
      lookupWellClusterRecord( operationDir, m_context.projectDir, m_context.documentId, scope, req.operationId );
  if( !access.ok )
    return fail( access.code );

  const paleo::capability::OperationLog::Record &record = access.record;
  if( record.artifactManifest.isEmpty() ||
      ( record.execution != QLatin1String( "succeeded" ) && record.commitState != QLatin1String( "committed" ) ) )
  {
    return finishActive( false, QJsonObject{ { QStringLiteral( "ok" ), false },
                                             { QStringLiteral( "code" ), QStringLiteral( "cluster_result_unavailable" ) },
                                             { QStringLiteral( "execution" ), record.execution },
                                             { QStringLiteral( "commitState" ), record.commitState } } );
  }

  WellClusterPlan plan;
  if( !WellClusterPlan::fromJson( record.frozenRequest.value( QStringLiteral( "plan" ) ).toObject(), &plan, &code ) )
    return fail( QStringLiteral( "cluster_result_mismatch" ) );

  QString computedBy = req.operationId;
  if( record.frozenRequest.value( QStringLiteral( "phase" ) ).toString() == QLatin1String( "publish" ) )
  {
    computedBy = record.frozenRequest.value( QStringLiteral( "sourceOperationId" ) ).toString();
    if( !isOpaqueId( computedBy ) )
      return fail( QStringLiteral( "cluster_result_mismatch" ) );
  }

  ManifestPortDigest modelMan, labelsMan, rowsMan, qcMan;
  for( const QJsonValue &val : record.artifactManifest.value( QStringLiteral( "ports" ) ).toArray() )
  {
    const QJsonObject port = val.toObject();
    const QString portId = port.value( QStringLiteral( "portId" ) ).toString();
    bool sizeOk = false;
    const qint64 size = port.value( QStringLiteral( "byteSize" ) ).toString().toLongLong( &sizeOk );
    const QString sha = port.value( QStringLiteral( "sha256" ) ).toString();
    if( !sizeOk || size <= 0 || sha.size() != 64 )
      return fail( QStringLiteral( "cluster_result_unavailable" ) );
    if( portId == QLatin1String( kModelPort ) )
    {
      if( size > kMaxModelBytes )
        return fail( QStringLiteral( "cluster_result_invalid" ) );
      modelMan = { size, sha };
    }
    else if( portId == QLatin1String( kLabelsPort ) )
      labelsMan = { size, sha };
    else if( portId == QLatin1String( kRowsPort ) )
    {
      if( size > kMaxRowsPortBytes || size % kRowRecordBytes != 0 )
        return fail( QStringLiteral( "cluster_result_invalid" ) );
      rowsMan = { size, sha };
    }
    else if( portId == QLatin1String( kQcPort ) )
    {
      if( size > kMaxQcJsonBytes )
        return fail( QStringLiteral( "cluster_result_invalid" ) );
      qcMan = { size, sha };
    }
  }
  if( modelMan.sha256.isEmpty() || labelsMan.sha256.isEmpty() || rowsMan.sha256.isEmpty() || qcMan.sha256.isEmpty() )
    return fail( QStringLiteral( "cluster_result_unavailable" ) );

  const QString scopeHash = paleo::capability::operationDigest(
      QJsonObject{ { QStringLiteral( "doc" ), m_context.documentId }, { QStringLiteral( "scope" ), scope } } );
  const QString viewName = readViewName( req.view );
  const qint64 totalRows = rowsMan.byteSize / kRowRecordBytes;
  int firstIndex = req.firstIndex;
  int count = req.hasCount ? req.count : ( req.view == ReadView::Model ? kDefaultReadCenters : kDefaultReadRows );
  if( !req.cursor.isEmpty() )
  {
    WellClusterReadCursor cState;
    const QString artifactSha = req.view == ReadView::Model ? modelMan.sha256 : rowsMan.sha256;
    if( !decodeWellClusterCursor( req.cursor, req.operationId, scopeHash, artifactSha, viewName, &cState, &code ) )
      return fail( code );
    firstIndex = cState.nextIndex;
    if( !req.hasCount )
      count = cState.count;
  }

  // 本页要读取的认证字节窗：summary/model 整件（分段），samples 为自 first_index 起的连续行切片。
  qint64 startOffset = 0;
  qint64 wantedBytes = 0;
  if( req.view == ReadView::Summary )
    wantedBytes = qcMan.byteSize;
  else if( req.view == ReadView::Model )
  {
    if( firstIndex >= kMaxK )
      return fail( QStringLiteral( "cluster_read_out_of_range" ) );
    wantedBytes = modelMan.byteSize;
  }
  else
  {
    if( firstIndex < 0 || qint64( firstIndex ) >= totalRows )
      return fail( QStringLiteral( "cluster_read_out_of_range" ) );
    const qint64 rowsInPage = qMin<qint64>( count, totalRows - firstIndex );
    count = int( rowsInPage );
    startOffset = qint64( firstIndex ) * kRowRecordBytes;
    wantedBytes = rowsInPage * kRowRecordBytes;
  }
  if( wantedBytes < 1 || wantedBytes > qint64( kReadPageBytes ) * ( req.view == ReadView::Samples ? 1 : kMaxQcReadPages ) )
    return fail( QStringLiteral( "cluster_read_out_of_range" ) );

  // model_ref 只指向 FIT 产物：FIT 记录取自身 MODEL manifest；APPLY 记录取 prepare 时宿主核验过的 FIT 引用。
  QJsonObject modelRef;
  if( plan.mode == QLatin1String( kModeFit ) )
    modelRef = modelRefFromManifest( computedBy, modelMan );
  else
    modelRef = modelRefJson( plan.modelRef );

  struct State
  {
    WellClusterPlan plan;
    QJsonObject summaryJson, operationJson, modelRef;
    QString operationId, computedBy, scope, scopeHash;
    ManifestPortDigest model, rows, qc, labels;
    int firstIndex = 0;
    int count = 0;
    int maxEnvelopeBytes = 0;
    int totalRows = 0;
    qint64 startOffset = 0;
    qint64 wantedBytes = 0;
  };
  auto state = std::make_shared<State>();
  state->plan = plan;
  // publish 记录自身无计算摘要：模式/confidence 语义取自实际计算记录（computedBy）的冻结摘要。
  if( computedBy == req.operationId )
    state->summaryJson = QJsonDocument::fromJson( record.summaryJson ).object();
  else
  {
    const WellClusterRecordAccess computed = lookupWellClusterRecord( operationDir, m_context.projectDir, m_context.documentId, scope, computedBy );
    // publish 记录的来源 compute 记录不可解析（隔离/丢失）时明确拒绝，不返回缺来源的降级页。
    if( !computed.ok )
      return fail( QStringLiteral( "cluster_result_unavailable" ) );
    state->summaryJson = QJsonDocument::fromJson( computed.record.summaryJson ).object();
  }
  state->operationJson = operationJsonOf( record );
  state->modelRef = modelRef;
  state->operationId = req.operationId;
  state->computedBy = computedBy;
  state->scope = scope;
  state->scopeHash = scopeHash;
  state->model = modelMan;
  state->rows = rowsMan;
  state->qc = qcMan;
  state->labels = labelsMan;
  state->firstIndex = firstIndex;
  state->count = count;
  state->maxEnvelopeBytes = m_activeQuotaBytes;
  state->totalRows = int( totalRows );
  state->startOffset = startOffset;
  state->wantedBytes = wantedBytes;

  struct Page
  {
    std::function<void( qint64 offset, QByteArray acc, int pages )> step;
  };
  const auto page = std::make_shared<Page>();
  const auto release = [page] {
    QTimer::singleShot( 0, [page] { page->step = nullptr; } );
  };
  const int generation = m_generation;
  const QString callId = m_activeCall.id;

  const ReadView view = req.view;
  const QString portId = view == ReadView::Summary   ? QString::fromLatin1( kQcPort )
                        : view == ReadView::Model     ? QString::fromLatin1( kModelPort )
                                                     : QString::fromLatin1( kRowsPort );
  const QString expectedSha = view == ReadView::Summary ? qcMan.sha256 : view == ReadView::Model ? modelMan.sha256 : rowsMan.sha256;
  const int maxPages = view == ReadView::Samples ? 1 : ( view == ReadView::Model ? kMaxModelReadPages : kMaxQcReadPages );

  page->step = [this, generation, callId, state, page, release, view, portId, expectedSha, maxPages](
                   qint64 offset, QByteArray acc, int pages ) mutable {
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
    if( pages >= maxPages )
      return failRead( QStringLiteral( "cluster_result_invalid" ) );

    QString err;
    PaleoTask *task = host->recovery()->read(
        state->scope, state->operationId, portId, offset,
        int( qMin<qint64>( kReadPageBytes, state->startOffset + state->wantedBytes - offset ) ), this,
        [this, generation, callId, state, page, release, view, portId, expectedSha, offset, acc = std::move( acc ), pages](
            QJsonObject result ) mutable {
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
              result.value( QStringLiteral( "integrity" ) ).toObject().value( QStringLiteral( "artifactSha256" ) ).toString() != expectedSha )
            return failStep( QStringLiteral( "result_changed" ) );

          const QByteArray chunk = QByteArray::fromBase64( result.value( QStringLiteral( "data" ) ).toString().toLatin1() );
          bool nextOk = false;
          const qint64 next = result.value( QStringLiteral( "nextOffset" ) ).toString().toLongLong( &nextOk );
          if( !nextOk || chunk.isEmpty() || next != offset + chunk.size() )
            return failStep( QStringLiteral( "result_changed" ) );
          acc.append( chunk );
          const qint64 end = state->startOffset + state->wantedBytes;
          if( acc.size() > state->wantedBytes || next > end )
            return failStep( QStringLiteral( "result_changed" ) );
          if( acc.size() < state->wantedBytes )
          {
            page->step( next, std::move( acc ), pages + 1 );
            return;
          }
          QString pageErr;
          QJsonObject payload;
          if( view == ReadView::Samples )
          {
            payload = buildWellClusterSamplesPage( state->summaryJson, acc, state->totalRows, state->firstIndex, state->count,
                                                   state->operationId, state->computedBy, state->scopeHash, state->rows.sha256,
                                                   state->operationJson, state->maxEnvelopeBytes, &pageErr );
          }
          else if( view == ReadView::Model )
          {
            ClusterModel model;
            QString decodeCode;
            if( !decodeClusterModel( acc, &model, &decodeCode ) )
              return failStep( decodeCode.isEmpty() ? QStringLiteral( "cluster_result_invalid" ) : decodeCode );
            // 认证模型自述的训练 FIT 身份须等于记录冻结的 FIT 身份（FIT 记录 = 自身；APPLY 记录 = sourceModel.fitOperationId）。
            const QString expectedFit = state->plan.mode == QLatin1String( kModeFit ) ? state->computedBy
                                                                                       : state->plan.sourceModel.fitOperationId;
            if( model.trainingOperationId != expectedFit )
              return failStep( QStringLiteral( "cluster_result_mismatch" ) );
            payload = buildWellClusterModelPage( model, state->firstIndex, state->count, state->operationId, state->scopeHash,
                                                 state->model.sha256, state->operationJson, state->modelRef, state->maxEnvelopeBytes,
                                                 &pageErr );
          }
          else
          {
            ParsedWellClusterQc parsed;
            const QString qcErr = parseWellClusterQc( acc, state->operationId, state->computedBy, state->plan, state->model,
                                                      state->labels, state->rows, &parsed );
            if( !qcErr.isEmpty() )
              return failStep( qcErr );
            payload = buildWellClusterSummaryPage( parsed, state->operationId, state->computedBy, state->operationJson, state->modelRef,
                                                   state->maxEnvelopeBytes, &pageErr );
          }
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
  page->step( startOffset, {}, 0 );
}

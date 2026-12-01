// 层：功能
// workflow/aichattoolrunner_curveexpression.cpp — M4 精确名分支（compute + typed 读取）。
#include "aichattoolrunner.h"
#include "ai/chat/curveexpressiontools.h"
#include "ai/chat/domaintools.h"
#include "capabilitygateway.h"
#include "capabilityhost.h"
#include "capabilityrecovery.h"
#include "curveexpressionoperation.h"
#include "services/curveexpressioncontract.h"
#include "services/curveexpressionresult.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QPointer>
#include <QTimer>

#include <memory>

namespace
{

constexpr int kReadPageBytes = 24 * 1024;
constexpr int kMaxQcPages = 8;

} // namespace

void AiChatToolRunner::runCurveExpressionTool( const QJsonObject &args )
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
      request, QString::fromLatin1( paleo::curve_expr_tools::kComputeTool ), args );
  if( !rejected.isEmpty() )
    return reject( rejected );

  const int generation = m_generation;
  const QString callId = m_activeCall.id;
  const QString scope = host->callerScope( paleo::host::Caller::Agent, m_resultSession );
  const QString documentId = m_context.documentId;
  const QString projectDir = m_context.projectDir;

  if( request.publishIntent == QLatin1String( "publish" ) )
  {
    const paleo::curve_expr_atom::CurveExpressionPriorPublication prior =
        paleo::curve_expr_atom::priorCurveExpressionPublication(
            operationDir, projectDir, documentId, scope,
            request.inputs.value( QStringLiteral( "source_operation_id" ) ).toString(),
            request.clientRequestId );
    if( prior.found )
    {
      return finishActive( false, QJsonObject{
                                      { QStringLiteral( "ok" ), false },
                                      { QStringLiteral( "code" ), QStringLiteral( "curve_expression_already_published" ) },
                                      { QStringLiteral( "operationId" ), prior.record.operationId },
                                      { QStringLiteral( "execution" ), prior.record.execution },
                                      { QStringLiteral( "commitState" ), prior.record.commitState } } );
    }
  }

  const auto finished = [this, generation, callId, operationDir, projectDir, documentId,
                         scope]( ExecuteResult result ) {
    if( generation != m_generation || !m_active || m_activeCall.id != callId )
      return;
    finishActive( result.ok,
                  paleo::curve_expr_atom::curveExpressionToolResponse(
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
      aiToolSpec( QString::fromLatin1( paleo::curve_expr_tools::kComputeTool ) ).title,
      finished, &rejectionCode );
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

void AiChatToolRunner::runCurveExpressionRead( const QJsonObject &args )
{
  using namespace paleo::curve_expr_atom;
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

  CurveExpressionReadRequest req;
  QString field;
  QString code = decodeCurveExpressionReadRequest( args, &req, &field );
  if( !code.isEmpty() )
    return fail( code );

  const QString scope = host->callerScope( paleo::host::Caller::Agent, m_resultSession );
  const QString operationDir = m_context.projectDir + QStringLiteral( "/.paleo/capability-ops" );
  const CurveExpressionRecordAccess access =
      lookupCurveExpressionRecord( operationDir, m_context.projectDir, m_context.documentId, scope, req.operationId );
  if( !access.ok )
    return fail( access.code );

  const paleo::capability::OperationLog::Record &record = access.record;
  if( record.artifactManifest.isEmpty() ||
      ( record.execution != QLatin1String( "succeeded" ) && record.commitState != QLatin1String( "committed" ) ) )
  {
    return finishActive( false, QJsonObject{
                                    { QStringLiteral( "ok" ), false },
                                    { QStringLiteral( "code" ), QStringLiteral( "curve_expression_result_unavailable" ) },
                                    { QStringLiteral( "execution" ), record.execution },
                                    { QStringLiteral( "commitState" ), record.commitState } } );
  }

  CurveExpressionPlan plan;
  if( !CurveExpressionPlan::fromJson( record.frozenRequest.value( QStringLiteral( "plan" ) ).toObject(), &plan,
                                      &code ) )
    return fail( QStringLiteral( "curve_expression_result_mismatch" ) );

  QString computedBy = req.operationId;
  if( record.frozenRequest.value( QStringLiteral( "phase" ) ).toString() == QLatin1String( "publish" ) )
  {
    computedBy = record.frozenRequest.value( QStringLiteral( "sourceOperationId" ) ).toString();
    if( !paleo::petrophys_atom::isOpaqueId( computedBy ) )
      return fail( QStringLiteral( "curve_expression_result_mismatch" ) );
  }

  ManifestPortDigest outMan, rowsMan, qcMan;
  for( const QJsonValue &val : record.artifactManifest.value( QStringLiteral( "ports" ) ).toArray() )
  {
    const QJsonObject port = val.toObject();
    const QString portId = port.value( QStringLiteral( "portId" ) ).toString();
    bool sizeOk = false;
    const qint64 size = port.value( QStringLiteral( "byteSize" ) ).toString().toLongLong( &sizeOk );
    const QString sha = port.value( QStringLiteral( "sha256" ) ).toString();
    if( !sizeOk || size <= 0 || sha.size() != 64 )
      return fail( QStringLiteral( "curve_expression_result_unavailable" ) );
    if( portId == QLatin1String( kOutputPort ) )
    {
      if( size > kMaxCombinedOutputBytes )
        return fail( QStringLiteral( "curve_expression_result_invalid" ) );
      outMan = { size, sha };
    }
    else if( portId == QLatin1String( kRowsPort ) )
    {
      if( size > kMaxCombinedOutputBytes )
        return fail( QStringLiteral( "curve_expression_result_invalid" ) );
      rowsMan = { size, sha };
    }
    else if( portId == QLatin1String( kQcPort ) )
    {
      if( size > kMaxQcBytes )
        return fail( QStringLiteral( "curve_expression_result_invalid" ) );
      qcMan = { size, sha };
    }
  }
  if( outMan.sha256.isEmpty() || rowsMan.sha256.isEmpty() || qcMan.sha256.isEmpty() )
    return fail( QStringLiteral( "curve_expression_result_unavailable" ) );
  if( outMan.byteSize + rowsMan.byteSize + qcMan.byteSize > kMaxCombinedOutputBytes )
    return fail( QStringLiteral( "curve_expression_result_invalid" ) );
  if( rowsMan.byteSize != kRowsHeaderBytes + qint64( plan.sampleCount ) * kRowsRecordBytes )
    return fail( QStringLiteral( "curve_expression_result_invalid" ) );

  const QString scopeHash = paleo::capability::operationDigest(
      QJsonObject{ { QStringLiteral( "doc" ), m_context.documentId }, { QStringLiteral( "scope" ), scope } } );

  int startIndex = req.view == QLatin1String( "samples" ) ? req.firstRow : 0;
  int rowCount = req.hasRowCount ? req.rowCount : kDefaultReadRows;
  if( !req.cursor.isEmpty() )
  {
    ReadCursorState cState;
    if( !decodeCurveExpressionReadCursor( req.cursor, req.operationId, scopeHash, req.view,
                                          outMan.sha256, rowsMan.sha256, qcMan.sha256, &cState, &code ) )
      return fail( code );
    startIndex = cState.nextIndex;
    if( !req.hasRowCount )
      rowCount = cState.rowCount;
  }

  int actualRowCount = 0;
  if( req.view == QLatin1String( "samples" ) )
  {
    if( startIndex < 0 || startIndex >= plan.sampleCount )
      return fail( QStringLiteral( "curve_expression_window_out_of_range" ) );
    actualRowCount = qMin( rowCount, plan.sampleCount - startIndex );
  }
  else if( req.view == QLatin1String( "recipe" ) )
  {
    if( startIndex < 0 || ( plan.variables.size() > 0 && startIndex >= plan.variables.size() ) ||
        ( plan.variables.isEmpty() && startIndex != 0 ) )
      return fail( QStringLiteral( "curve_expression_window_out_of_range" ) );
  }

  const QJsonObject summaryObj = QJsonDocument::fromJson( record.summaryJson ).object();
  QJsonObject operationJson{ { QStringLiteral( "execution" ), record.execution },
                             { QStringLiteral( "commitState" ), record.commitState },
                             { QStringLiteral( "computeCount" ), record.computeCount } };
  if( summaryObj.contains( QStringLiteral( "receipt" ) ) )
    operationJson.insert( QStringLiteral( "receipt" ), summaryObj.value( QStringLiteral( "receipt" ) ) );

  struct State
  {
    CurveExpressionPlan plan;
    QString operationId, computedBy, view, scope, scopeHash;
    QJsonObject operationJson;
    ManifestPortDigest output, rows, qc;
    int startIndex = 0;
    int actualRowCount = 0;
    int maxEnvelopeBytes = 0;
    QByteArray qcBytes;
    ParsedExpressionQc parsedQc;
  };
  auto state = std::make_shared<State>();
  state->plan = plan;
  state->operationId = req.operationId;
  state->computedBy = computedBy;
  state->view = req.view;
  state->scope = scope;
  state->scopeHash = scopeHash;
  state->operationJson = operationJson;
  state->output = outMan;
  state->rows = rowsMan;
  state->qc = qcMan;
  state->startIndex = startIndex;
  state->actualRowCount = actualRowCount;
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

  // stage 0: QC 分页；stage 1: ROWS 32B header；stage 2: ROWS 对应行字节切片。
  page->step = [this, generation, callId, state, page, release]( int stage, qint64 offset,
                                                                 QByteArray acc, int pages ) mutable {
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

    const QString portId =
        stage == 0 ? QString::fromLatin1( kQcPort ) : QString::fromLatin1( kRowsPort );
    const QString expectedSha = stage == 0 ? state->qc.sha256 : state->rows.sha256;
    const int maxBytes =
        stage == 0 ? kReadPageBytes
                   : ( stage == 1 ? int( kRowsHeaderBytes )
                                  : state->actualRowCount * int( kRowsRecordBytes ) );
    if( stage == 0 && pages >= kMaxQcPages )
      return failRead( QStringLiteral( "curve_expression_result_invalid" ) );

    QString err;
    PaleoTask *task = host->recovery()->read(
        state->scope, state->operationId, portId, offset, maxBytes, this,
        [this, generation, callId, state, stage, offset, acc = std::move( acc ), pages, page, release,
         portId, expectedSha]( QJsonObject result ) mutable {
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
            if( acc.size() > kMaxQcBytes )
              return failStep( QStringLiteral( "curve_expression_result_invalid" ) );
            if( result.value( QStringLiteral( "hasMore" ) ).toBool() )
            {
              bool ok = false;
              const qint64 nextOffset =
                  result.value( QStringLiteral( "nextOffset" ) ).toString().toLongLong( &ok );
              if( !ok || nextOffset != offset + chunk.size() || chunk.isEmpty() )
                return failStep( QStringLiteral( "result_changed" ) );
              page->step( 0, nextOffset, std::move( acc ), pages + 1 );
              return;
            }
            if( acc.size() != state->qc.byteSize )
              return failStep( QStringLiteral( "result_changed" ) );
            state->qcBytes = std::move( acc );
            const QString qcErr = parseCurveExpressionQc( state->qcBytes, state->operationId,
                                                          state->computedBy, state->plan,
                                                          state->output, state->rows, &state->parsedQc );
            if( !qcErr.isEmpty() )
              return failStep( qcErr );

            if( state->view == QLatin1String( "summary" ) )
            {
              QString pageErr;
              QJsonObject payload = buildCurveExpressionSummaryPage(
                  state->plan, state->parsedQc, state->operationId, state->qc.sha256,
                  state->operationJson, state->maxEnvelopeBytes, &pageErr );
              if( payload.isEmpty() )
                return failStep( pageErr );
              finish( payload );
              return;
            }
            if( state->view == QLatin1String( "recipe" ) )
            {
              QString pageErr;
              QJsonObject payload = buildCurveExpressionRecipePage(
                  state->plan, state->parsedQc, state->startIndex, state->operationId, state->scopeHash,
                  state->qc.sha256, state->operationJson, state->maxEnvelopeBytes, &pageErr );
              if( payload.isEmpty() )
                return failStep( pageErr );
              finish( payload );
              return;
            }
            page->step( 1, 0, {}, 0 );
            return;
          }

          if( stage == 1 )
          {
            const QString hdrErr = parseCurveExpressionRowsHeader(
                acc, state->plan.sampleCount, state->plan.variables.size(), state->rows.byteSize );
            if( !hdrErr.isEmpty() )
              return failStep( hdrErr );
            const qint64 sliceOffset = kRowsHeaderBytes + qint64( state->startIndex ) * kRowsRecordBytes;
            page->step( 2, sliceOffset, {}, 0 );
            return;
          }

          if( acc.size() != state->actualRowCount * kRowsRecordBytes )
            return failStep( QStringLiteral( "result_changed" ) );
          QString pageErr;
          QJsonObject payload = buildCurveExpressionSamplesPage(
              state->plan, state->parsedQc, acc, state->startIndex, state->actualRowCount,
              state->operationId, state->scopeHash, state->qc.sha256, state->operationJson,
              state->maxEnvelopeBytes, &pageErr );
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
      finish( QJsonObject{ { QStringLiteral( "ok" ), false }, { QStringLiteral( "code" ), err } } );
  };
  page->step( 0, 0, {}, 0 );
}

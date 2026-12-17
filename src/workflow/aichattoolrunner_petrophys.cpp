// 层：功能
// workflow/aichattoolrunner_petrophys.cpp — J1：paleo.petrophysics_curve（compute）与
// paleo.petrophysics_curve_read（只读 typed 读取）的 runner 分支。
//
// 精确名称分派（见 startNext），不用前缀吞并 I3/I4/I5 或 operation_* 工具族。宿主
// 效果门、严格外部实参档与 readiness 在 startNext 统一复核；本文件只编排：
//   · compute：与 runCapability 同一条生产链（Host prepare → start），回包追加有界
//     冻结事实；本能力只有宿主路径，没有全局恢复回调可借的旧适配器；
//   · read：记录准入（同文档/同调用方作用域的本能力记录）→ 端口字节/摘要来自持久
//     manifest → 链式复用 Recovery::read 的授权/完整性链分页取回 QC 与 OUTPUT →
//     纯内存有界解析成行页。不 get/reconcile，不保存裸路径，不触发计算/发布/显示。
#include "aichattoolrunner.h"
#include "../catalog/datacatalog.h"
#include "ai/chat/domaintools.h"
#include "ai/chat/petrophystools.h"
#include "../catalog/datacatalog_api.h"
#include "capabilitygateway.h"
#include "capabilityhost.h"
#include "capabilityrecovery.h"
#include "petrophysatomoperation.h"
#include "services/petrophysatomcontract.h"
#include "services/petrophysatomresult.h"

#include <QJsonDocument>
#include <QPointer>
#include <QTimer>

#include <cmath>
#include <memory>

namespace
{

// Recovery::read 的单页上限；每次 typed 读取每端口最多取多少页（硬上限，防异常大文件）。
constexpr int kReadPageBytes = 24 * 1024;
constexpr int kMaxPagesPerPort = 64;

}

void AiChatToolRunner::runPetrophysCurveTool( const QJsonObject &args )
{
  using namespace paleo::capability;
  const auto reject = [this]( const QJsonObject &payload ) { finishActive( false, payload ); };
  const QPointer<AiChatToolRunner> guard( this );
  const QPointer<CapabilityHost> host( m_context.capabilityHost );
  // 本能力只有宿主路径：没有 per-capability 执行适配器的旧网关不认识它。
  if( !host )
    return reject( QJsonObject{ { QStringLiteral( "code" ), QStringLiteral( "host_unavailable" ) } } );
  if( m_context.projectDir.isEmpty() || m_context.documentId.isEmpty() )
    return reject( QJsonObject{ { QStringLiteral( "code" ), QStringLiteral( "document_unavailable" ) } } );
  const QString operationDir = m_context.projectDir + QStringLiteral( "/.paleo/capability-ops");
  ExecuteRequest request;
  const QJsonObject rejected = prepareHostedChatToolRequest(
      request, QString::fromLatin1( paleo::petrophys_tools::kCurveTool ), args );
  if( !rejected.isEmpty() )
    return reject( rejected );
  // 只读工程：三阶段都会立项（重放也会经宿主恢复层按阶段效果复核并被拒），与宿主同口径。
  if( m_context.catalog && m_context.catalog->refusesWrites() )
    return reject( QJsonObject{ { QStringLiteral( "code" ), QStringLiteral( "project_read_only" ) } } );
  const int generation = m_generation;
  const QString callId = m_activeCall.id;
  // 作用域/文档在宿主存活时取值；回调不再解引用宿主。
  const QString scope = host->callerScope( paleo::host::Caller::Agent, m_resultSession );
  const QString documentId = m_context.documentId;
  const QString projectDir = m_context.projectDir;
  if( request.publishIntent == QLatin1String( "publish" ) )
  {
    // 同一成果不二次发布：直接指回已有的那次发布记录（同文档/同调用方作用域）。
    const paleo::petrophys_atom::PetrophysPriorPublication prior = paleo::petrophys_atom::priorPetrophysPublication(
        operationDir, projectDir, documentId, scope, request.inputs.value( QStringLiteral( "source_operation_id" ) ).toString(),
        request.clientRequestId );
    if( prior.found )
      return finishActive( false, QJsonObject{ { QStringLiteral( "ok" ), false },
                                               { QStringLiteral( "code" ), QStringLiteral( "petrophysics_already_published" ) },
                                               { QStringLiteral( "operationId" ), prior.record.operationId },
                                               { QStringLiteral( "execution" ), prior.record.execution },
                                               { QStringLiteral( "commitState" ), prior.record.commitState } } );
  }
  const auto finished = [this, generation, callId, operationDir, projectDir, documentId,
                         scope]( ExecuteResult result ) {
    if( generation != m_generation || !m_active || m_activeCall.id != callId )
      return;
    finishActive( result.ok, paleo::petrophys_atom::petrophysCurveToolResponse(
                                 chatToolResponse( result ), result, operationDir, projectDir, documentId, scope ) );
  };
  const HostPrepared prepared = host->prepare( request, paleo::host::Caller::Agent, {}, {}, {}, m_resultSession );
  if( !guard )
    return;
  if( !prepared.ok )
    return reject( QJsonObject{ { QStringLiteral( "code" ), prepared.code } } );
  QString rejectionCode;
  PaleoTask *task = host->start( prepared.handle, request, this,
                                 aiToolSpec( QString::fromLatin1( paleo::petrophys_tools::kCurveTool ) ).title,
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

void AiChatToolRunner::runPetrophysCurveRead( const QJsonObject &args )
{
  using namespace paleo::petrophys_atom;
  const auto fail = [this]( const QString &code ) {
    finishActive( false, QJsonObject{ { QStringLiteral( "ok" ), false }, { QStringLiteral( "code" ), code } } );
  };
  const QPointer<AiChatToolRunner> guard( this );
  const QPointer<paleo::capability::CapabilityHost> host( m_context.capabilityHost );
  if( !host || !host->recovery() )
    return fail( QStringLiteral( "host_unavailable" ) );
  paleo::petrophys_tools::ReadArguments read;
  QString code = paleo::petrophys_tools::decodeReadArguments( args, &read );
  if( !code.isEmpty() )
    return fail( code );
  const QString scope = host->callerScope( paleo::host::Caller::Agent, m_resultSession );
  const QString operationDir = m_context.projectDir + QStringLiteral( "/.paleo/capability-ops");
  // 只有安全 operationId 形态不是许可：记录须属于同文档/同调用方作用域的本能力。
  const PetrophysRecordAccess access =
      lookupPetrophysRecord( operationDir, m_context.projectDir, m_context.documentId, scope, read.operationId );
  if( !access.ok )
    return fail( access.code );
  const paleo::capability::OperationLog::Record &record = access.record;
  if( record.artifactManifest.isEmpty() ||
      ( record.execution != QLatin1String( "succeeded" ) && record.commitState != QLatin1String( "committed" ) ) )
  {
    finishActive( false, QJsonObject{ { QStringLiteral( "ok" ), false },
                                      { QStringLiteral( "code" ), QStringLiteral( "petrophysics_result_unavailable" ) },
                                      { QStringLiteral( "execution" ), record.execution },
                                      { QStringLiteral( "commitState" ), record.commitState } } );
    return;
  }
  struct State
  {
    PetrophysCurvePlan plan;
    QString operationId, computedBy, scope, outputSha, qcSha, execution, commitState;
    int computeCount = 0;
    qint64 outputSize = 0, qcSize = 0;
    QByteArray qc;
    ReadSelection selection;
  };
  auto state = std::make_shared<State>();
  if( !PetrophysCurvePlan::fromJson( record.frozenRequest.value( QStringLiteral( "plan" ) ).toObject(), &state->plan,
                                     &code ) )
    return fail( QStringLiteral( "petrophysics_result_mismatch" ) );
  // QC.json 记的是实际执行计算的记录；publish 记录的成果来自它的 sourceOperationId。
  QString computedBy = read.operationId;
  if( record.frozenRequest.value( QStringLiteral( "phase" ) ).toString() == QLatin1String( "publish" ) )
  {
    computedBy = record.frozenRequest.value( QStringLiteral( "sourceOperationId" ) ).toString();
    if( !paleo::petrophys_atom::isOpaqueId( computedBy ) )
      return fail( QStringLiteral( "petrophysics_result_mismatch" ) );
  }
  state->operationId = read.operationId;
  state->scope = scope;
  state->computedBy = computedBy;
  // operation 的真实计算/发布状态来自持久记录（不是文件存在与否）。
  state->execution = record.execution;
  state->commitState = record.commitState;
  state->computeCount = record.computeCount;
  state->selection.firstRow = read.firstRow;
  state->selection.rowCount = read.rowCount > 0 ? read.rowCount : kDefaultReadRows;
  // 端口字节与摘要只取持久 manifest 的描述（不凭文件存在或早先返回的路径放行）。
  const QJsonObject described = host->recovery()->results( scope, read.operationId );
  for( const QJsonValue value : described.value( QStringLiteral( "ports" ) ).toArray() )
  {
    const QJsonObject port = value.toObject();
    const bool output = port.value( QStringLiteral( "portId" ) ).toString() == QLatin1String( kOutputPort );
    const bool qc = port.value( QStringLiteral( "portId" ) ).toString() == QLatin1String( kQcPort );
    if( !output && !qc )
      continue;
    bool sizeOk = false;
    const qint64 size = port.value( QStringLiteral( "byteSize" ) ).toString().toLongLong( &sizeOk );
    const QString sha = port.value( QStringLiteral( "sha256" ) ).toString();
    if( !sizeOk || size <= 0 || sha.size() != 64 )
      return fail( QStringLiteral( "petrophysics_result_unavailable" ) );
    // 先证明成果符合本原子的硬输出上限，再去读字节。
    if( ( output && size > kMaxOutputBytes ) || ( qc && size > kMaxQcBytes ) )
      return fail( QStringLiteral( "petrophysics_result_invalid" ) );
    if( output )
    {
      state->outputSize = size;
      state->outputSha = sha;
    }
    else
    {
      state->qcSize = size;
      state->qcSha = sha;
    }
  }
  if( state->outputSha.isEmpty() || state->qcSha.isEmpty() )
    return fail( QStringLiteral( "petrophysics_result_unavailable" ) );
  const int generation = m_generation;
  const QString callId = m_activeCall.id;
  // 递归分页：每页都经 Recovery::read 的当前授权、manifest/managed-target 复核与
  // AuthenticatedArtifactReader 的返回范围认证；作废（取消/换工程/换回合）后不再续页。
  // 递归体经 shared_ptr 自持（回调异步投递，不能引用本函数栈上的 std::function）；
  // 每个出口都 release()：延后清空 step，打断 step ↔ 闭包互引，读取状态不随会话累积。
  struct Page
  {
    std::function<void( const QString &port, qint64 offset, QByteArray, int )> step;
  };
  const auto page = std::make_shared<Page>();
  const auto release = [page] {
    QTimer::singleShot( 0, [page] { page->step = nullptr; } );
  };
  const auto reply = []( bool ok, const QString &code ) {
    return QJsonObject{ { QStringLiteral( "ok" ), ok }, { QStringLiteral( "code" ), code } };
  };
  page->step = [this, generation, callId, state, page, release, reply]( const QString &port, qint64 offset,
                                                                      QByteArray accumulated, int pages ) mutable {
    const QPointer<AiChatToolRunner> guard( this );
    const QPointer<paleo::capability::CapabilityHost> host( m_context.capabilityHost );
    // 终态出口统一经 finish：先登记延后自毁，再回包。
    const auto finish = [this, &release]( const QJsonObject &payload ) {
      release();
      finishActive( payload.value( QStringLiteral( "ok" ) ).toBool(), payload );
    };
    if( !guard || generation != m_generation || !m_active || m_activeCall.id != callId )
      return release();
    if( !host || !host->recovery() )
      return finish( reply( false, QStringLiteral( "host_unavailable" ) ) );
    if( pages >= kMaxPagesPerPort )
      return finish( reply( false, QStringLiteral( "petrophysics_result_invalid" ) ) );
    QString error;
    PaleoTask *task = host->recovery()->read(
        state->scope, state->operationId, port, offset, kReadPageBytes, this,
        [this, generation, callId, state, port, offset, accumulated = std::move( accumulated ), pages, page,
         release]( QJsonObject result ) mutable {
          const QPointer<AiChatToolRunner> guard( this );
          const auto finish = [this, &release]( const QJsonObject &payload ) {
            release();
            finishActive( payload.value( QStringLiteral( "ok" ) ).toBool(), payload );
          };
          const auto fail = [&finish]( const QString &code ) {
            finish( QJsonObject{ { QStringLiteral( "ok" ), false }, { QStringLiteral( "code" ), code } } );
          };
          if( !guard || generation != m_generation || !m_active || m_activeCall.id != callId )
            return release();
          if( !result.value( QStringLiteral( "ok" ) ).toBool() )
            return fail( result.value( QStringLiteral( "code" ) ).toString() );
          const bool output = port == QLatin1String( kOutputPort );
          // 返回范围认证绑定同一完整工件摘要；不属于本页声称的工件即视为已变化。
          if( result.value( QStringLiteral( "portId" ) ).toString() != port ||
              result.value( QStringLiteral( "integrity" ) ).toObject().value( QStringLiteral( "artifactSha256" ) ).toString() !=
                  ( output ? state->outputSha : state->qcSha ) )
            return fail( QStringLiteral( "result_changed" ) );
          const QByteArray chunk = QByteArray::fromBase64( result.value( QStringLiteral( "data" ) ).toString().toLatin1() );
          accumulated.append( chunk );
          if( accumulated.size() > ( output ? kMaxOutputBytes : kMaxQcBytes ) )
            return fail( QStringLiteral( "petrophysics_result_invalid" ) );
          if( result.value( QStringLiteral( "hasMore" ) ).toBool() )
          {
            bool ok = false;
            const qint64 nextOffset = result.value( QStringLiteral( "nextOffset" ) ).toString().toLongLong( &ok );
            if( !ok || nextOffset != offset + chunk.size() || chunk.isEmpty() )
              return fail( QStringLiteral( "result_changed" ) );
            page->step( port, nextOffset, std::move( accumulated ), pages + 1 );
            return;
          }
          if( !output )
          {
            state->qc = accumulated;
            page->step( QLatin1String( kOutputPort ), 0, {}, 0 );
            return;
          }
          if( accumulated.size() != state->outputSize )
            return fail( QStringLiteral( "result_changed" ) );
          QString code;
          QJsonObject payload = buildCurveReadPage( state->plan, accumulated, state->qc, state->selection,
                                                   state->operationId, &code, state->computedBy );
          if( payload.isEmpty() )
            return fail( code );
          payload.insert( QStringLiteral( "operation" ),
                         QJsonObject{ { QStringLiteral( "execution" ), state->execution },
                                      { QStringLiteral( "commitState" ), state->commitState },
                                      { QStringLiteral( "computeCount" ), state->computeCount } } );
          finish( payload );
        },
        &error );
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
      finish( reply( false, error ) );
  };
  page->step( QLatin1String( kQcPort ), 0, {}, 0 );
}

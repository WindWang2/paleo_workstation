// 层：功能
// workflow/petrophysatomoperation.cpp — 见 petrophysatomoperation.h。
#include "petrophysatomoperation.h"
#include "../catalog/datacatalog.h"

#include "capabilitysourcepublication.h"
#include "../catalog/datacatalog_api.h"
#include "io/areamodel.h"
#include "services/algorithmspec.h"
#include "services/petrophysatom_internal.h"

#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>

namespace paleo::petrophys_atom
{

using paleo::capability::CapabilityExecutionAdapter;
using paleo::capability::CapabilityPreparation;
using paleo::capability::ExecuteRequest;
using paleo::capability::ExecuteResult;
using paleo::capability::FrozenOperation;
using paleo::capability::OperationInputValidator;
using paleo::capability::OperationLog;
using paleo::capability::OperationWorkContext;
using paleo::capability::OperationWorkResult;
using paleo::capability::OperationWorker;

namespace
{

constexpr char kPhasePrepare[] = "prepare";
constexpr char kPhaseCompute[] = "compute-only";
constexpr char kPhasePublish[] = "publish";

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

QStringList outputPorts()
{
  return { QString::fromLatin1( kOutputPort ), QString::fromLatin1( kQcPort ) };
}

AlgorithmSpec outputSpec()
{
  return AlgorithmSpecRegistry::specAtVersion( QLatin1String( kAlgorithmId ), kAlgorithmContractVersion );
}

// 父版本只含实际用到的角色来源：去重且不遗漏跨源输入；源码路径不是权威身份。
QStringList parentVersionIds( const PetrophysCurvePlan &plan )
{
  QStringList parents;
  for( const RolePlan &role : plan.roles )
    if( !parents.contains( role.ref.sourceVersionId ) )
      parents.append( role.ref.sourceVersionId );
  return parents;
}

QString displayName( const PetrophysCurvePlan &plan, bool qc )
{
  const QString well = plan.wellName.simplified().left( 64 );
  QString name = QStringLiteral( "petrophysics " ) + formulaId( plan.formula ) + QLatin1Char( ' ' ) +
                 plan.outputMnemonic + QStringLiteral( " (" ) + well + QLatin1Char( ')' );
  // 窗口是资产身份的一部分：同井同公式不同 MD 窗口是两个成果，不是同一成果的两个版本。
  if( plan.axisResolved )
    name += QStringLiteral( " %1-%2 %3" )
                .arg( QString::number( plan.mdFirst, 'g', 10 ), QString::number( plan.mdLast, 'g', 10 ),
                      plan.depthUnit == QLatin1String( "FT" ) ? QStringLiteral( "ft" ) : QStringLiteral( "m" ) );
  if( qc )
    name += QStringLiteral( " QC" );
  return name;
}

QJsonObject requestArguments( const ExecuteRequest &request )
{
  QJsonObject out{ { QStringLiteral( "publish_intent" ), request.publishIntent },
                   { QStringLiteral( "inputs" ), QJsonObject::fromVariantMap( request.inputs ) },
                   { QStringLiteral( "contract_version" ), double( request.contractVersion ) } };
  if( !request.bindingMode.isEmpty() )
    out.insert( QStringLiteral( "binding_mode" ), request.bindingMode );
  if( !request.parameters.isEmpty() )
    out.insert( QStringLiteral( "parameters" ), QJsonObject::fromVariantMap( request.parameters ) );
  return out;
}

QString planFromJson( const QJsonObject &json, PetrophysCurvePlan *plan )
{
  *plan = PetrophysCurvePlan{};
  QString code;
  if( !PetrophysCurvePlan::fromJson( json, plan, &code ) )
    return code.isEmpty() ? QStringLiteral( "petrophysics_invalid_plan" ) : code;
  return validateCurvePlan( *plan, true );
}

// 记录里的持久计划 → 计划值；并核对端口/实现版本/父版本一致性。
QString planFromRecord( const OperationLog::Record &record, PetrophysCurvePlan *plan )
{
  const QString code = planFromJson( record.frozenRequest.value( QStringLiteral( "plan" ) ).toObject(), plan );
  if( !code.isEmpty() )
    return code;
  const AlgorithmSpec spec = outputSpec();
  QStringList parents, ports;
  for( const auto &parent : record.stagePlan.value( QStringLiteral( "parents" ) ).toArray() )
    parents.append( parent.toString() );
  for( const auto &target : record.stagePlan.value( QStringLiteral( "targets" ) ).toArray() )
    ports.append( target.toObject().value( QStringLiteral( "portId" ) ).toString() );
  QStringList expected = outputPorts();
  ports.sort();
  expected.sort();
  if( record.contractVersion != kContractVersion || !spec.complete ||
      spec.implementationVersion != record.implementationVersion || parents != parentVersionIds( *plan ) ||
      ports != expected )
    return QStringLiteral( "petrophysics_invalid_plan" );
  return {};
}

// 数值 worker：只消费冻结计划与私有快照（worker 线程有界读回），写 attempt 私有目录。
OperationWorker kernelWorker()
{
  return []( const OperationWorkContext &context ) {
    OperationWorkResult out;
    const bool cancelled = context.cancelled && context.cancelled();
    const auto fail = [&out]( const QString &code, bool stop ) {
      out.ok = false;
      out.code = stop ? QStringLiteral( "cancelled" ) : code;
      out.outputs = {};
      return out;
    };
    PetrophysCurvePlan plan;
    QString code = planFromJson( context.frozenPlan, &plan );
    if( !code.isEmpty() )
      return fail( code, cancelled );
    FrozenSnapshot snapshot;
    code = readPetrophysSnapshot( context.projectDir, plan, &snapshot );
    if( !code.isEmpty() )
      return fail( code, context.cancelled && context.cancelled() );
    ComputeResult result;
    code = computePetrophysCurve( plan, snapshot, context.privateDir, context.operationId, context.cancelled,
                                  &result );
    if( !code.isEmpty() )
      return fail( code, context.cancelled && context.cancelled() );
    AlgorithmOutputArtifact las;
    las.portId = QString::fromLatin1( kOutputPort );
    las.absolutePath = QDir( context.privateDir ).filePath( QStringLiteral( "OUTPUT.las" ) );
    las.extra = petrophysOutputExtra( plan, result );
    AlgorithmOutputArtifact qc;
    qc.portId = QString::fromLatin1( kQcPort );
    qc.absolutePath = QDir( context.privateDir ).filePath( QStringLiteral( "QC.json" ) );
    qc.extra = petrophysQcExtra( plan, result );
    // 端口契约：恰为固定端口集且每个成员是已落盘的常规文件。
    for( const AlgorithmOutputArtifact *artifact : { &las, &qc } )
    {
      const QFileInfo file( artifact->absolutePath );
      if( !file.isFile() || linkLike( file ) || file.size() <= 0 )
        return fail( QStringLiteral( "petrophysics_output_incomplete" ), false );
    }
    out.outputs.ok = true;
    out.outputs.artifacts = { las, qc };
    out.summary = QJsonObject::fromVariantMap( result.summary );
    out.ok = true;
    out.code = QStringLiteral( "ok" );
    return out;
  };
}

OperationInputValidator snapshotValidator()
{
  return []( const OperationWorkContext &context ) {
    PetrophysCurvePlan plan;
    const QString code = planFromJson( context.frozenPlan, &plan );
    if( !code.isEmpty() )
      return code;
    return verifyPetrophysSnapshot( context.projectDir, plan );
  };
}

// 父版本必须实际存在且身份仍成立（compute 与 publish 同口径；数值 provider 离线
// 不等于父版本被删除，反之父版本缺失也不能借「离线可读」放行）。
QString checkParents( DataCatalog *catalog, const PetrophysCurvePlan &plan )
{
  for( const RolePlan &role : plan.roles )
  {
    const CatalogVersion version = catalog->versionById( role.ref.sourceVersionId );
    if( version.id != role.ref.sourceVersionId )
      return QStringLiteral( "input_version_missing" );
    if( document::SourceFingerprint::fromStored( version.sha256 ).stored() != role.ref.source.fileRevisionId )
      return QStringLiteral( "petrophysics_source_changed" );
  }
  return {};
}

// 工程内模型目录的可信解析：目录与 data.sqlite 都不是符号链接/目录联接，规范路径不变。
QString modelRoot( const QString &projectDir )
{
  const QString project = QFileInfo( projectDir ).canonicalFilePath();
  if( project.isEmpty() )
    return {};
  const QFileInfo directory( paleo::area_model::directory( project ) );
  const QString root = directory.canonicalFilePath();
  const QFileInfo database( root + QStringLiteral( "/data.sqlite" ) );
  if( root.isEmpty() || linkLike( directory ) || !directory.isDir() ||
      !samePath( root, directory.canonicalFilePath() ) || linkLike( database ) || !database.isFile() ||
      !samePath( database.canonicalFilePath(), root + QStringLiteral( "/data.sqlite" ) ) )
    return {};
  return root;
}

// owner 线程：把 input_ref 解析到当前文档的实际对象与精确版本（不凭 JSON shape 授权）。
QString resolveSources( const CurveRequest &request, DataCatalog *catalog, const PetrophysAtomProviders &providers,
                        QString *modelDirectory, QString *wellName )
{
  const auto fail = []( const QString &code ) { return code; };
  const CatalogEntity entity = catalog->storedEntityById( request.well.catalogEntityId );
  const QString mapping = entity.extra.value( QStringLiteral( "areaModelWellId" ) ).toString();
  bool mapped = false;
  const qlonglong mappedId = mapping.toLongLong( &mapped );
  if( entity.id != request.well.catalogEntityId || entity.entityType != QLatin1String( "well" ) || !mapped ||
      QString::number( mappedId ) != mapping || mappedId != request.well.modelWellId )
    return fail( QStringLiteral( "well_model_mapping_mismatch" ) );
  const QString root = modelRoot( catalog->projectDir() );
  if( root.isEmpty() )
    return fail( QStringLiteral( "petrophysics_model_unavailable" ) );
  if( !providers.sourceResolver )
    return fail( QStringLiteral( "petrophysics_source_resolver_unavailable" ) );
  for( const InputRef &ref : request.roles )
  {
    document::SourceRecord source;
    try
    {
      source = providers.sourceResolver( ref.source );
    }
    catch( ... )
    {
      return fail( QStringLiteral( "petrophysics_source_unavailable" ) );
    }
    const CatalogVersion version = catalog->versionById( source.versionId );
    const QString fingerprint = document::SourceFingerprint::fromStored( version.sha256 ).stored();
    if( source.ref != ref.source || source.fingerprint.stored() != ref.source.fileRevisionId ||
        !isBoundedText( source.versionId, 256 ) || version.id != source.versionId ||
        ( !source.assetId.isEmpty() && version.assetId != source.assetId ) ||
        fingerprint != ref.source.fileRevisionId || source.versionId != ref.sourceVersionId ||
        !samePath( QFileInfo( source.modelDirectory ).canonicalFilePath(), root ) )
      return fail( QStringLiteral( "curve_source_mapping_unavailable" ) );
  }
  *modelDirectory = root;
  *wellName = entity.name;
  return {};
}

// compute-only：只从持久 prepare 记录继承冻结计划；立项前在工作线程核对私有快照。
CapabilityPreparation inheritPrepared( const PetrophysAtomProviders &providers, const ExecuteRequest &request,
                                       const QJsonObject &intent, const QString &sourceId, QString *error )
{
  const auto fail = [error]( const QString &code ) {
    if( error )
      *error = code;
    return CapabilityPreparation{};
  };
  OperationLog log( request.operationDir, request.projectDir, {} );
  const OperationLog::RecordLookup found = log.lookupRecordById( sourceId );
  if( found.code == QLatin1String( "operation_log_unavailable" ) ||
      found.code == QLatin1String( "operation_record_quarantined" ) )
    return fail( found.code );
  if( found.code != QLatin1String( "found" ) )
    return fail( QStringLiteral( "untrusted_result_ref" ) );
  const OperationLog::Record &source = found.record;
  if( source.schemaVersion != 2 || source.documentId != request.documentId ||
      source.callerScope != request.callerScope || source.capabilityId != QLatin1String( kCapabilityId ) ||
      source.frozenRequest.value( QStringLiteral( "phase" ) ).toString() != QLatin1String( kPhasePrepare ) )
    return fail( QStringLiteral( "source_operation_mismatch" ) );
  if( source.execution != QLatin1String( "prepared" ) || !source.preparedManifest.isEmpty() ||
      source.cancelRequested )
    return fail( QStringLiteral( "source_result_unavailable" ) );
  PetrophysCurvePlan plan;
  QString code = planFromRecord( source, &plan );
  if( !code.isEmpty() )
    return fail( code );
  FrozenOperation op;
  op.capabilityId = QLatin1String( kCapabilityId );
  op.contractVersion = kContractVersion;
  op.implementationVersion = source.implementationVersion;
  op.callerScope = request.callerScope;
  op.clientRequestId = request.clientRequestId;
  op.intent = intent;
  op.phase = QLatin1String( kPhaseCompute );
  op.sourceOperationId = source.operationId;
  op.outputSpec = outputSpec();
  if( !op.outputSpec.complete )
    return fail( QStringLiteral( "algorithm_not_available" ) );
  op.outputPorts = outputPorts();
  // 冻结计划、父版本与输出来源由 Recovery::accept 从持久 prepare 记录复制并核对。
  op.worker = kernelWorker();
  op.inputValidator = snapshotValidator();
  CapabilityPreparation preparation;
  preparation.worker = [op, projectDir = request.projectDir, plan](
                           const std::function<bool()> &cancelled, QString *workerError ) -> FrozenOperation {
    const auto fail = [workerError]( const QString &value ) {
      if( workerError )
        *workerError = value;
      return FrozenOperation{};
    };
    if( cancelled && cancelled() )
      return fail( QStringLiteral( "cancelled" ) );
    // 立项前在工作线程核对私有快照：缺失/被改 → 明确不可恢复，不建持久 compute 操作。
    const QString value = verifyPetrophysSnapshot( projectDir, plan );
    if( !value.isEmpty() )
      return fail( value );
    if( workerError )
      workerError->clear();
    return op;
  };
  // owner 复核：绑定代次仍有效，且源记录仍属于同一文档/作用域的未运行 prepare。
  preparation.validate = [providers, sourceId, documentId = request.documentId, scope = request.callerScope,
                          operationDir = request.operationDir, projectDir = request.projectDir]() {
    if( !providers.alive || !providers.alive() )
      return QStringLiteral( "stale_session" );
    OperationLog log( operationDir, projectDir, {} );
    const auto found = log.lookupRecordById( sourceId );
    if( found.code != QLatin1String( "found" ) || found.record.documentId != documentId ||
        found.record.callerScope != scope || found.record.execution != QLatin1String( "prepared" ) ||
        found.record.cancelRequested )
      return QStringLiteral( "source_operation_mismatch" );
    return QString();
  };
  if( error )
    error->clear();
  return preparation;
}

CapabilityPreparation capture( const PetrophysAtomProviders &providers, const ExecuteRequest &request,
                               const QJsonObject &intent, QString *error )
{
  const auto fail = [error]( const QString &code ) {
    if( error )
      *error = code;
    return CapabilityPreparation{};
  };
  if( request.capabilityId != QLatin1String( kCapabilityId ) || request.contractVersion != kContractVersion )
    return fail( QStringLiteral( "execution_adapter_unavailable" ) );
  if( request.documentId.isEmpty() || request.callerScope.isEmpty() || request.clientRequestId.isEmpty() ||
      request.projectDir.isEmpty() )
    return fail( QStringLiteral( "petrophysics_scope_required" ) );
  CurveRequest decoded;
  QString code = decodeCurveRequest( requestArguments( request ), &decoded );
  if( !code.isEmpty() )
    return fail( code );
  if( decoded.phase == QLatin1String( kPhaseCompute ) )
    return inheritPrepared( providers, request, intent, decoded.sourceOperationId, error );
  // 受信解析（owner）：井实体映射 + 每个角色的来源/版本/指纹/模型目录。
  if( !providers.alive || !providers.alive() )
    return fail( QStringLiteral( "stale_session" ) );
  DataCatalog *catalog = providers.catalog ? providers.catalog() : nullptr;
  if( !catalog || !catalog->isOpen() )
    return fail( QStringLiteral( "document_unavailable" ) );
  if( decoded.well.documentId != request.documentId )
    return fail( QStringLiteral( "well_ref_scope_mismatch" ) );
  QString modelDirectory, wellName;
  code = resolveSources( decoded, catalog, providers, &modelDirectory, &wellName );
  if( !code.isEmpty() )
    return fail( code );
  PetrophysCurvePlan plan;
  code = finalizeCurvePlan( decoded, &plan );
  if( !code.isEmpty() )
    return fail( code );
  plan.wellName = wellName;
  code = validateCurvePlan( plan, false );
  if( !code.isEmpty() )
    return fail( code );

  // worker 闭包只携带纯值（冻结计划 + 宿主解析出的模型目录 + 身份）：不把
  // ExecuteRequest 里的 catalog 指针/写锁 claim 带进 TaskService 线程。
  CapabilityPreparation preparation;
  preparation.worker = [plan, modelDirectory, projectDir = request.projectDir, intent, scope = request.callerScope,
                        requestId = request.clientRequestId]( const std::function<bool()> &cancelled,
                                                              QString *workerError ) mutable -> FrozenOperation {
    const auto fail = [workerError]( const QString &value ) {
      if( workerError )
        *workerError = value;
      return FrozenOperation{};
    };
    // 唯一物化编排点（与测试同一函数）：读窗 → 对齐 → 基线 → 快照 → 物化后校验。
    const QString value = materializePetrophysPlan( modelDirectory, projectDir, &plan, cancelled );
    if( !value.isEmpty() )
      return fail( value );
    FrozenOperation op;
    op.capabilityId = QLatin1String( kCapabilityId );
    op.contractVersion = kContractVersion;
    op.implementationVersion = outputSpec().implementationVersion;
    op.callerScope = scope;
    op.clientRequestId = requestId;
    op.intent = intent;
    op.frozenPlan = plan.toJson();
    op.phase = QLatin1String( kPhasePrepare );
    op.outputSpec = outputSpec();
    if( !op.outputSpec.complete )
      return fail( QStringLiteral( "algorithm_not_available" ) );
    op.outputPorts = outputPorts();
    op.parentVersionIds = parentVersionIds( plan );
    op.targetNames.insert( QString::fromLatin1( kOutputPort ), displayName( plan, false ) );
    op.targetNames.insert( QString::fromLatin1( kQcPort ), displayName( plan, true ) );
    if( workerError )
      workerError->clear();
    return op;
  };
  // owner 复核：物化期间绑定代次未失效、父版本与井映射仍是冻结时的身份。
  preparation.validate = [providers, parents = parentVersionIds( plan ), entity = decoded.well.catalogEntityId,
                          mappedId = decoded.well.modelWellId]() {
    if( !providers.alive || !providers.alive() )
      return QStringLiteral( "stale_session" );
    DataCatalog *catalog = providers.catalog ? providers.catalog() : nullptr;
    if( !catalog || !catalog->isOpen() )
      return QStringLiteral( "document_unavailable" );
    for( const QString &id : parents )
      if( catalog->versionById( id ).id != id )
        return QStringLiteral( "input_version_missing" );
    const CatalogEntity live = catalog->storedEntityById( entity );
    if( live.id != entity || live.extra.value( QStringLiteral( "areaModelWellId" ) ).toLongLong() != mappedId )
      return QStringLiteral( "well_mapping_changed" );
    return QString();
  };
  if( error )
    error->clear();
  return preparation;
}

} // namespace

paleo::capability::CapabilityExecutionAdapter petrophysCurveExecutionAdapter(
    const PetrophysAtomProviders &providers )
{
  CapabilityExecutionAdapter adapter;
  adapter.intent = []( const ExecuteRequest &request ) {
    // 规范意图（幂等键的来源）：v1 只支持 pinned-value，省略与显式写出是同一业务意图。
    QJsonObject intent = paleo::capability::capabilityIntent( request );
    if( intent.value( QStringLiteral( "bindingMode" ) ).toString().isEmpty() )
      intent.insert( QStringLiteral( "bindingMode" ), QStringLiteral( "pinned-value" ) );
    return intent;
  };
  adapter.capture = [providers]( const ExecuteRequest &request, const QJsonObject &intent, QString *error ) {
    return capture( providers, request, intent, error );
  };
  adapter.validateFrozen = [providers]( const OperationLog::Record &record ) {
    if( record.capabilityId != QLatin1String( kCapabilityId ) )
      return QString();
    PetrophysCurvePlan plan;
    QString code = planFromRecord( record, &plan );
    if( !code.isEmpty() )
      return code;
    if( !providers.alive || !providers.alive() )
      return QStringLiteral( "stale_session" );
    DataCatalog *catalog = providers.catalog ? providers.catalog() : nullptr;
    if( catalog && catalog->isOpen() )
      return checkParents( catalog, plan );
    return QString();
  };
  adapter.restoreWorker = []( const OperationLog::Record &record, QString *error ) -> OperationWorker {
    if( record.capabilityId != QLatin1String( kCapabilityId ) )
    {
      if( error )
        error->clear();
      return {};
    }
    // publish 走 copySource 路径（消费源操作工件，不重跑公式）；其余非 compute 阶段无恢复 worker。
    if( record.frozenRequest.value( QStringLiteral( "phase" ) ).toString() != QLatin1String( kPhaseCompute ) )
    {
      if( error )
        *error = QStringLiteral( "petrophysics_operation_phase_unsupported" );
      return {};
    }
    PetrophysCurvePlan plan;
    const QString code = planFromRecord( record, &plan );
    if( !code.isEmpty() )
    {
      if( error )
        *error = code;
      return {};
    }
    if( error )
      error->clear();
    // 快照在 worker 线程有界读回；缺失即如实失败，不回落当前曲线。
    return kernelWorker();
  };
  adapter.restoreInputValidator = []( const OperationLog::Record &record, QString *error ) -> OperationInputValidator {
    if( record.capabilityId != QLatin1String( kCapabilityId ) )
    {
      if( error )
        error->clear();
      return {};
    }
    PetrophysCurvePlan plan;
    const QString code = planFromRecord( record, &plan );
    if( !code.isEmpty() )
    {
      if( error )
        *error = code;
      return {};
    }
    if( error )
      error->clear();
    // 发布只搬运已计算产物（outputsFromManifest 逐成员校验摘要），不依赖快照。
    if( record.frozenRequest.value( QStringLiteral( "phase" ) ).toString() == QLatin1String( kPhasePublish ) )
      return []( const OperationWorkContext & ) { return QString(); };
    return snapshotValidator();
  };
  return adapter;
}

PetrophysRecordAccess lookupPetrophysRecord( const QString &operationDir, const QString &projectDir,
                                             const QString &documentId, const QString &callerScope,
                                             const QString &operationId )
{
  PetrophysRecordAccess out;
  const auto fail = [&out]( const QString &code ) {
    out.ok = false;
    out.code = code;
    out.record = {};
    return out;
  };
  // 只有安全 operationId 形态不是许可：必须落到同文档、同调用方作用域的本能力记录。
  if( operationDir.isEmpty() || projectDir.isEmpty() || documentId.isEmpty() || callerScope.isEmpty() ||
      !isOpaqueId( operationId ) )
    return fail( QStringLiteral( "operation_not_found" ) );
  OperationLog log( operationDir, projectDir, {} );
  const OperationLog::RecordLookup found = log.lookupRecordById( operationId );
  if( found.code != QLatin1String( "found" ) )
    return fail( QStringLiteral( "operation_not_found" ) );
  const OperationLog::Record &record = found.record;
  if( record.schemaVersion != 2 || record.documentId != documentId || record.callerScope != callerScope ||
      record.capabilityId != QLatin1String( kCapabilityId ) || record.contractVersion != kContractVersion )
    return fail( QStringLiteral( "operation_not_found" ) );
  out.ok = true;
  out.code = QStringLiteral( "ok" );
  out.record = record;
  return out;
}

PetrophysPriorPublication priorPetrophysPublication( const QString &operationDir, const QString &projectDir,
                                                     const QString &documentId, const QString &callerScope,
                                                     const QString &sourceOperationId,
                                                     const QString &clientRequestId )
{
  PetrophysPriorPublication out;
  if( operationDir.isEmpty() || projectDir.isEmpty() || documentId.isEmpty() || callerScope.isEmpty() ||
      clientRequestId.isEmpty() || !isOpaqueId( sourceOperationId ) )
    return out;
  OperationLog log( operationDir, projectDir, {} );
  const OperationLog::RecordLookup source = log.lookupRecordById( sourceOperationId );
  if( source.code != QLatin1String( "found" ) || source.record.documentId != documentId ||
      source.record.callerScope != callerScope )
    return out;
  // 发布目标在 compute 立项时预留；已提交的发布记录其 manifest 端口即落在这些路径上。
  for( const auto &entry : source.record.stagePlan.value( QStringLiteral( "targets" ) ).toArray() )
  {
    const QString path = entry.toObject().value( QStringLiteral( "staging" ) ).toObject().value( QStringLiteral( "path" ) ).toString();
    if( path.isEmpty() )
      continue;
    const OperationLog::Record owner = log.artifactOwner( documentId, callerScope, path );
    if( owner.operationId.isEmpty() || owner.operationId == sourceOperationId ||
        owner.clientRequestId == clientRequestId )
      continue;
    if( owner.frozenRequest.value( QStringLiteral( "phase" ) ).toString() == QLatin1String( kPhasePublish ) &&
        owner.frozenRequest.value( QStringLiteral( "sourceOperationId" ) ).toString() == sourceOperationId )
    {
      out.found = true;
      out.record = owner;
      return out;
    }
  }
  return out;
}

QJsonObject petrophysCurveToolResponse( QJsonObject payload, const ExecuteResult &result,
                                        const QString &operationDir, const QString &projectDir,
                                        const QString &documentId, const QString &callerScope )
{
  if( result.operationId.isEmpty() || projectDir.isEmpty() || operationDir.isEmpty() || documentId.isEmpty() ||
      callerScope.isEmpty() )
    return payload;
  const PetrophysRecordAccess access =
      lookupPetrophysRecord( operationDir, projectDir, documentId, callerScope, result.operationId );
  if( !access.ok )
    return payload;
  PetrophysCurvePlan plan;
  QString code;
  if( !PetrophysCurvePlan::fromJson( access.record.frozenRequest.value( QStringLiteral( "plan" ) ).toObject(), &plan,
                                     &code ) )
    return payload;
  payload.insert( QStringLiteral( "frozen" ), curvePlanFacts( plan ) );
  return QJsonDocument::fromJson( paleo::capability::boundToolResponse( payload ) ).object();
}

} // namespace paleo::petrophys_atom

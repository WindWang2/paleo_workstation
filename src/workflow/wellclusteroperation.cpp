// 层：功能
// workflow/wellclusteroperation.cpp — 见 wellclusteroperation.h。
#include "wellclusteroperation.h"
#include "../catalog/datacatalog.h"

#include "capabilitypublication_internal.h"
#include "capabilityrecovery_internal.h"
#include "capabilitysourcepublication.h"
#include "../catalog/datacatalog_api.h"
#include "io/areamodel.h"
#include "services/algorithmspec.h"
#include "services/querywellprojection.h"
#include "services/wellcluster_internal.h"
#include "services/wellclusterresult.h"

#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>

namespace paleo::well_cluster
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
  return { QString::fromLatin1( kModelPort ), QString::fromLatin1( kLabelsPort ), QString::fromLatin1( kRowsPort ),
           QString::fromLatin1( kQcPort ) };
}

AlgorithmSpec outputSpec()
{
  return AlgorithmSpecRegistry::specAtVersion( QLatin1String( kAlgorithmId ), kAlgorithmContractVersion );
}

BudgetCallbacks ledgerCallbacks()
{
  BudgetCallbacks cb;
  cb.limit = []() { return paleo::capability::ProcessBudgetLedger::instance().limit(); };
  cb.tryReserve = []( qint64 bytes ) { return paleo::capability::ProcessBudgetLedger::instance().tryReserve( bytes ); };
  cb.release = []( qint64 bytes ) { paleo::capability::ProcessBudgetLedger::instance().release( bytes ); };
  return cb;
}

QString displayName( const WellClusterPlan &plan, const QString &wellName, const QString &portId )
{
  QString w = wellName.simplified();
  if( w.isEmpty() )
    w = plan.well.catalogEntityId;
  w = w.left( 32 );
  return QStringLiteral( "well cluster %1 %2 %3" ).arg( plan.mode, w, portId );
}

QJsonObject requestArguments( const ExecuteRequest &request )
{
  QJsonObject out{ { QStringLiteral( "client_request_id" ), request.clientRequestId },
                   { QStringLiteral( "publish_intent" ), request.publishIntent },
                   { QStringLiteral( "inputs" ), QJsonObject::fromVariantMap( request.inputs ) },
                   { QStringLiteral( "contract_version" ), double( request.contractVersion ) } };
  if( !request.bindingMode.isEmpty() )
    out.insert( QStringLiteral( "binding_mode" ), request.bindingMode );
  if( !request.parameters.isEmpty() )
    out.insert( QStringLiteral( "parameters" ), QJsonObject::fromVariantMap( request.parameters ) );
  return out;
}

QString planFromJson( const QJsonObject &json, WellClusterPlan *plan )
{
  *plan = WellClusterPlan{};
  QString code;
  if( !WellClusterPlan::fromJson( json, plan, &code ) )
    return code.isEmpty() ? QStringLiteral( "cluster_invalid_plan" ) : code;
  return validateWellClusterPlan( *plan, true );
}

QString planFromRecord( const OperationLog::Record &record, WellClusterPlan *plan )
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
  parents.sort();
  QStringList expectedParents = plan->parentVersionIds();
  expectedParents.sort();
  QStringList expectedPorts = outputPorts();
  ports.sort();
  expectedPorts.sort();
  if( record.contractVersion != kContractVersion || !spec.complete || spec.implementationVersion != record.implementationVersion ||
      parents != expectedParents || ports != expectedPorts )
    return QStringLiteral( "cluster_invalid_plan" );
  return {};
}

QString modelRoot( const QString &projectDir )
{
  const QString project = QFileInfo( projectDir ).canonicalFilePath();
  if( project.isEmpty() )
    return {};
  const QFileInfo directory( paleo::area_model::directory( project ) );
  const QString root = directory.canonicalFilePath();
  const QFileInfo database( root + QStringLiteral( "/data.sqlite" ) );
  if( root.isEmpty() || linkLike( directory ) || !directory.isDir() || !samePath( root, directory.canonicalFilePath() ) ||
      linkLike( database ) || !database.isFile() || !samePath( database.canonicalFilePath(), root + QStringLiteral( "/data.sqlite" ) ) )
    return {};
  return root;
}

QString checkCatalogSourceVersion( DataCatalog *catalog, const QString &versionId, const QString &expectedSha256 )
{
  const CatalogVersion version = catalog->versionById( versionId );
  if( version.id != versionId )
    return QStringLiteral( "input_version_missing" );
  if( !expectedSha256.isEmpty() && document::SourceFingerprint::fromStored( version.sha256 ).stored() != expectedSha256 )
    return QStringLiteral( "source_revision_changed" );
  return {};
}

QString checkParentVersions( DataCatalog *catalog, const WellClusterPlan &plan )
{
  for( const FeaturePlan &feature : plan.features )
    if( const QString err = checkCatalogSourceVersion( catalog, feature.window.ref.sourceVersionId, feature.window.ref.source.fileRevisionId );
          !err.isEmpty() )
      return err;
  // 已发布 FIT 的 MODEL 版本作为 APPLY 血缘父版本：只核对版本存在，摘要已在 prepare 时验证并冻结。
  if( plan.mode == QLatin1String( kModeApply ) && !plan.sourceModel.publishedModelVersionId.isEmpty() )
    if( const QString err = checkCatalogSourceVersion( catalog, plan.sourceModel.publishedModelVersionId, plan.sourceModel.sha256 );
          !err.isEmpty() )
      return err;
  return {};
}

QString resolveCurveSource( const CurveInputRef &ref, const document::WellRef &well, const QString &documentId, const QString &root,
                            DataCatalog *catalog, const WellClusterProviders &providers, document::SourceRecord *resolvedSource )
{
  if( ref.source.documentId != documentId )
    return QStringLiteral( "document_mismatch" );
  const CatalogVersion version = catalog->versionById( ref.sourceVersionId );
  if( version.id != ref.sourceVersionId )
    return QStringLiteral( "input_version_missing" );
  if( document::SourceFingerprint::fromStored( version.sha256 ).stored() != ref.source.fileRevisionId )
    return QStringLiteral( "source_revision_changed" );
  if( !providers.sourceResolver )
    return QStringLiteral( "source_resolver_unavailable" );
  document::SourceRecord src;
  try
  {
    src = providers.sourceResolver( ref.source );
  }
  catch( ... )
  {
    return QStringLiteral( "source_unavailable" );
  }
  if( src.ref != ref.source || src.fingerprint.stored() != ref.source.fileRevisionId || src.versionId != ref.sourceVersionId ||
      ( !src.assetId.isEmpty() && src.assetId != version.assetId ) ||
      !samePath( QFileInfo( src.modelDirectory ).canonicalFilePath(), root ) )
    return QStringLiteral( "source_revision_changed" );
  if( !ref.wellboreKey.isEmpty() )
  {
    if( !paleo::query::currentWellboreMapping( *catalog, well ) )
      return QStringLiteral( "wellbore_mapping_unconfirmed" );
    if( !paleo::query::currentWellboreLas( *catalog, well, version, ref.source.sourceId ) )
      return QStringLiteral( "wellbore_source_unconfirmed" );
  }
  *resolvedSource = src;
  return {};
}

OperationWorker kernelWorker()
{
  return []( const OperationWorkContext &context ) {
    OperationWorkResult out;
    const auto fail = [&out]( const QString &code ) {
      out.ok = false;
      out.code = code;
      out.outputs = {};
      return out;
    };
    const bool cancelled = context.cancelled && context.cancelled();
    if( cancelled )
      return fail( QStringLiteral( "cancelled" ) );

    WellClusterPlan plan;
    QString code = planFromJson( context.frozenPlan, &plan );
    if( !code.isEmpty() )
      return fail( code );

    FrozenClusterSnapshot snapshot;
    code = readWellClusterSnapshot( context.projectDir, plan, &snapshot );
    if( !code.isEmpty() )
      return fail( context.cancelled && context.cancelled() ? QStringLiteral( "cancelled" ) : code );

    ClusterComputeResult result;
    code = computeWellClusterOutputs( plan, snapshot, context.privateDir, context.operationId, ledgerCallbacks(), context.cancelled,
                                      &result );
    if( !code.isEmpty() )
      return fail( code == QLatin1String( "cancelled" ) || ( context.cancelled && context.cancelled() )
                       ? QStringLiteral( "cancelled" )
                       : code );

    AlgorithmOutputArtifact modelArt{ QString::fromLatin1( kModelPort ), result.modelPath, QString(), QString(),
                                      wellClusterPortExtra( plan, result, QString::fromLatin1( kModelPort ) ) };
    AlgorithmOutputArtifact labelsArt{ QString::fromLatin1( kLabelsPort ), result.labelsPath, QString(), QString(),
                                       wellClusterPortExtra( plan, result, QString::fromLatin1( kLabelsPort ) ) };
    AlgorithmOutputArtifact rowsArt{ QString::fromLatin1( kRowsPort ), result.rowsPath, QString(), QString(),
                                     wellClusterPortExtra( plan, result, QString::fromLatin1( kRowsPort ) ) };
    AlgorithmOutputArtifact qcArt{ QString::fromLatin1( kQcPort ), result.qcPath, QString(), QString(),
                                   wellClusterPortExtra( plan, result, QString::fromLatin1( kQcPort ) ) };
    for( const AlgorithmOutputArtifact *a : { &modelArt, &labelsArt, &rowsArt, &qcArt } )
    {
      const QFileInfo fi( a->absolutePath );
      if( !fi.isFile() || linkLike( fi ) || fi.size() <= 0 )
        return fail( QStringLiteral( "cluster_output_incomplete" ) );
    }
    out.outputs.ok = true;
    out.outputs.artifacts = { modelArt, labelsArt, rowsArt, qcArt };
    out.summary = QJsonObject::fromVariantMap( result.summary );
    out.ok = true;
    out.code = QStringLiteral( "ok" );
    return out;
  };
}

OperationInputValidator snapshotValidator()
{
  return []( const OperationWorkContext &context ) {
    WellClusterPlan plan;
    const QString code = planFromJson( context.frozenPlan, &plan );
    if( !code.isEmpty() )
      return code;
    return verifyWellClusterSnapshot( context.projectDir, plan );
  };
}

CapabilityPreparation inheritPrepared( const WellClusterProviders &providers, const ExecuteRequest &request, const QJsonObject &intent,
                                       const QString &sourceId, QString *error )
{
  const auto fail = [error]( const QString &code ) {
    if( error )
      *error = code;
    return CapabilityPreparation{};
  };
  OperationLog log( request.operationDir, request.projectDir, {} );
  const OperationLog::RecordLookup found = log.lookupRecordById( sourceId );
  if( found.code == QLatin1String( "operation_log_unavailable" ) || found.code == QLatin1String( "operation_record_quarantined" ) )
    return fail( found.code );
  if( found.code != QLatin1String( "found" ) )
    return fail( QStringLiteral( "untrusted_result_ref" ) );
  const OperationLog::Record &source = found.record;
  if( source.schemaVersion != 2 || source.documentId != request.documentId || source.callerScope != request.callerScope ||
      source.capabilityId != QLatin1String( kCapabilityId ) || source.contractVersion != kContractVersion ||
      source.frozenRequest.value( QStringLiteral( "phase" ) ).toString() != QLatin1String( kPhasePrepare ) )
    return fail( QStringLiteral( "source_operation_mismatch" ) );
  if( source.execution != QLatin1String( "prepared" ) || !source.preparedManifest.isEmpty() || source.cancelRequested )
    return fail( QStringLiteral( "source_result_unavailable" ) );

  WellClusterPlan plan;
  const QString code = planFromRecord( source, &plan );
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
  op.worker = kernelWorker();
  op.inputValidator = snapshotValidator();

  CapabilityPreparation preparation;
  preparation.worker = [op, projectDir = request.projectDir, plan]( const std::function<bool()> &cancelled,
                                                                    QString *workerError ) -> FrozenOperation {
    const auto failWorker = [workerError]( const QString &val ) {
      if( workerError )
        *workerError = val;
      return FrozenOperation{};
    };
    if( cancelled && cancelled() )
      return failWorker( QStringLiteral( "cancelled" ) );
    const QString snapError = verifyWellClusterSnapshot( projectDir, plan );
    if( !snapError.isEmpty() )
      return failWorker( snapError );
    if( workerError )
      workerError->clear();
    return op;
  };
  preparation.validate = [providers, sourceId, documentId = request.documentId, scope = request.callerScope,
                          operationDir = request.operationDir, projectDir = request.projectDir]() {
    if( !providers.alive || !providers.alive() )
      return QStringLiteral( "stale_session" );
    OperationLog opLog( operationDir, projectDir, {} );
    const auto check = opLog.lookupRecordById( sourceId );
    if( check.code != QLatin1String( "found" ) || check.record.documentId != documentId || check.record.callerScope != scope ||
        check.record.execution != QLatin1String( "prepared" ) || check.record.cancelRequested )
      return QStringLiteral( "source_operation_mismatch" );
    return QString();
  };
  if( error )
    error->clear();
  return preparation;
}

CapabilityPreparation capture( const WellClusterProviders &providers, const ExecuteRequest &request, const QJsonObject &intent,
                               QString *error )
{
  const auto fail = [error]( const QString &code ) {
    if( error )
      *error = code;
    return CapabilityPreparation{};
  };
  if( request.capabilityId != QLatin1String( kCapabilityId ) || request.contractVersion != kContractVersion )
    return fail( QStringLiteral( "execution_adapter_unavailable" ) );
  if( request.documentId.isEmpty() || request.callerScope.isEmpty() || request.clientRequestId.isEmpty() || request.projectDir.isEmpty() )
    return fail( QStringLiteral( "cluster_scope_required" ) );

  WellClusterRequest decoded;
  QString code = decodeWellClusterRequest( requestArguments( request ), &decoded );
  if( !code.isEmpty() )
    return fail( code );
  if( decoded.phase == QLatin1String( kPhaseCompute ) && !decoded.hasPrepareInputs )
    return inheritPrepared( providers, request, intent, decoded.sourceOperationId, error );
  if( decoded.phase == QLatin1String( kPhasePublish ) )
    return fail( QStringLiteral( "source_operation_mismatch" ) );

  if( !providers.alive || !providers.alive() )
    return fail( QStringLiteral( "stale_session" ) );
  DataCatalog *catalog = providers.catalog ? providers.catalog() : nullptr;
  if( !catalog || !catalog->isOpen() )
    return fail( QStringLiteral( "document_unavailable" ) );
  document::DocumentSession *document = providers.document ? providers.document() : nullptr;
  if( !document || !document->isOpen() || document->documentId() != request.documentId )
    return fail( QStringLiteral( "document_unavailable" ) );

  if( decoded.well.documentId != request.documentId )
    return fail( QStringLiteral( "document_mismatch" ) );
  const CatalogEntity wellEntity = catalog->storedEntityById( decoded.well.catalogEntityId );
  bool wellIdOk = false;
  const qlonglong mappedWellId = wellEntity.extra.value( QStringLiteral( "areaModelWellId" ) ).toLongLong( &wellIdOk );
  if( wellEntity.id != decoded.well.catalogEntityId || wellEntity.entityType != QLatin1String( "well" ) || !wellIdOk ||
      mappedWellId <= 0 || mappedWellId != decoded.well.modelWellId )
    return fail( QStringLiteral( "well_model_mapping_mismatch" ) );

  const QString root = modelRoot( catalog->projectDir() );
  if( root.isEmpty() )
    return fail( QStringLiteral( "model_unavailable" ) );

  QVector<document::SourceRecord> sources;
  sources.reserve( decoded.features.size() );
  for( const FeatureSelection &feature : decoded.features )
  {
    document::SourceRecord source;
    code = resolveCurveSource( feature.window.ref, decoded.well, request.documentId, root, catalog, providers, &source );
    if( !code.isEmpty() )
      return fail( code );
    sources.append( source );
  }

  WellClusterPlan plan;
  code = finalizeWellClusterPlan( decoded, &plan );
  if( !code.isEmpty() )
    return fail( code );

  // APPLY：owner 线程按 model_ref 解析本族 FIT MODEL 的认证身份（仅 FIT 产物；不接受 APPLY 冒充）。
  ModelArtifactIdentity modelIdentity;
  if( decoded.mode == QLatin1String( kModeApply ) )
  {
    const ResolvedFitModel resolved = resolveFitModelArtifact( request.operationDir, request.projectDir, request.documentId,
                                                               request.callerScope, decoded.modelRef, catalog );
    if( !resolved.ok )
      return fail( resolved.code );
    plan.sourceModel.fitOperationId = resolved.fitOperationId;
    plan.sourceModel.recordOperationId = resolved.recordOperationId;
    plan.sourceModel.publishedModelVersionId = resolved.publishedModelVersionId;
    modelIdentity = resolved.identity;
    const QString validErr = validateWellClusterPlan( plan, false );
    if( !validErr.isEmpty() )
      return fail( validErr );
  }

  const quint64 capturedEpoch = document->epoch();
  const qint64 capturedRevision = catalog->catalogRevision();
  const QString wellName = wellEntity.name;
  const QString capturedModelRecord = plan.sourceModel.recordOperationId;
  const QJsonObject capturedModelManifest = capturedModelRecord.isEmpty()
                                                ? QJsonObject{}
                                                : OperationLog( request.operationDir, request.projectDir, {} )
                                                      .lookupRecordById( capturedModelRecord )
                                                      .record.artifactManifest;

  CapabilityPreparation preparation;
  preparation.worker = [plan, modelIdentity, modelDirectory = root, projectDir = request.projectDir, sources, wellName, intent,
                        scope = request.callerScope, requestId = request.clientRequestId](
                           const std::function<bool()> &cancelled, QString *workerError ) mutable -> FrozenOperation {
    const auto failWorker = [workerError]( const QString &val ) {
      if( workerError )
        *workerError = val;
      return FrozenOperation{};
    };
    const QString matErr =
        materializeWellClusterPlan( modelDirectory, projectDir, sources, modelIdentity, &plan, ledgerCallbacks(), cancelled );
    if( !matErr.isEmpty() )
      return failWorker( matErr );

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
      return failWorker( QStringLiteral( "algorithm_not_available" ) );
    op.outputPorts = outputPorts();
    op.parentVersionIds = plan.parentVersionIds();
    for( const QString &portId : op.outputPorts )
      op.targetNames.insert( portId, displayName( plan, wellName, portId ) );
    if( workerError )
      workerError->clear();
    return op;
  };

  preparation.validate = [providers, plan, capturedEpoch, capturedRevision, capturedModelRecord, capturedModelManifest,
                          operationDir = request.operationDir, projectDir = request.projectDir]() {
    if( !providers.alive || !providers.alive() )
      return QStringLiteral( "stale_session" );
    DataCatalog *cat = providers.catalog ? providers.catalog() : nullptr;
    document::DocumentSession *doc = providers.document ? providers.document() : nullptr;
    if( !cat || !cat->isOpen() || !doc || !doc->isOpen() )
      return QStringLiteral( "document_unavailable" );
    if( doc->epoch() != capturedEpoch || cat->catalogRevision() != capturedRevision )
      return QStringLiteral( "stale_revision" );
    if( const QString err = checkParentVersions( cat, plan ); !err.isEmpty() )
      return err;
    if( !capturedModelRecord.isEmpty() )
    {
      // 回程复核：源 FIT 记录仍存在且其 manifest 未变（每次身份复核覆盖当前宿主代次）。
      OperationLog opLog( operationDir, projectDir, {} );
      const auto check = opLog.lookupRecordById( capturedModelRecord );
      if( check.code != QLatin1String( "found" ) || check.record.artifactManifest != capturedModelManifest )
        return QStringLiteral( "result_changed" );
    }
    return QString();
  };
  if( error )
    error->clear();
  return preparation;
}

} // namespace

capability::CapabilityExecutionAdapter wellClusterExecutionAdapter( const WellClusterProviders &providers )
{
  CapabilityExecutionAdapter adapter;
  adapter.intent = []( const ExecuteRequest &request ) {
    return normalizedWellClusterIntent( paleo::capability::capabilityIntent( request ), request.inputs, request.parameters,
                                        request.bindingMode );
  };
  adapter.capture = [providers]( const ExecuteRequest &request, const QJsonObject &intent, QString *error ) {
    return capture( providers, request, intent, error );
  };
  adapter.validateFrozen = [providers]( const OperationLog::Record &record ) {
    if( record.capabilityId != QLatin1String( kCapabilityId ) )
      return QString();
    WellClusterPlan plan;
    const QString code = planFromRecord( record, &plan );
    if( !code.isEmpty() )
      return code;
    if( !providers.alive || !providers.alive() )
      return QStringLiteral( "stale_session" );
    DataCatalog *catalog = providers.catalog ? providers.catalog() : nullptr;
    if( !catalog || !catalog->isOpen() )
      return QStringLiteral( "document_unavailable" );
    // 冻结 compute 沿用快照与历史身份，不要求源井文件/原 FIT provider 在线；Catalog 父版本门按原合同执行。
    return checkParentVersions( catalog, plan );
  };
  adapter.restoreWorker = []( const OperationLog::Record &record, QString *error ) -> OperationWorker {
    if( record.capabilityId != QLatin1String( kCapabilityId ) )
    {
      if( error )
        error->clear();
      return {};
    }
    if( record.frozenRequest.value( QStringLiteral( "phase" ) ).toString() != QLatin1String( kPhaseCompute ) )
    {
      if( error )
        *error = QStringLiteral( "cluster_operation_phase_unsupported" );
      return {};
    }
    WellClusterPlan plan;
    const QString code = planFromRecord( record, &plan );
    if( !code.isEmpty() )
    {
      if( error )
        *error = code;
      return {};
    }
    if( error )
      error->clear();
    return kernelWorker();
  };
  adapter.restoreInputValidator = []( const OperationLog::Record &record, QString *error ) -> OperationInputValidator {
    if( record.capabilityId != QLatin1String( kCapabilityId ) )
    {
      if( error )
        error->clear();
      return {};
    }
    WellClusterPlan plan;
    const QString code = planFromRecord( record, &plan );
    if( !code.isEmpty() )
    {
      if( error )
        *error = code;
      return {};
    }
    if( error )
      error->clear();
    if( record.frozenRequest.value( QStringLiteral( "phase" ) ).toString() == QLatin1String( kPhasePublish ) )
      return []( const OperationWorkContext & ) { return QString(); };
    return snapshotValidator();
  };
  return adapter;
}

WellClusterRecordAccess lookupWellClusterRecord( const QString &operationDir, const QString &projectDir, const QString &documentId,
                                                 const QString &callerScope, const QString &operationId )
{
  WellClusterRecordAccess out;
  const auto fail = [&out]( const QString &code ) {
    out.ok = false;
    out.code = code;
    out.record = {};
    return out;
  };
  if( operationDir.isEmpty() || projectDir.isEmpty() || documentId.isEmpty() || callerScope.isEmpty() || !isOpaqueId( operationId ) )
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

WellClusterPriorPublication priorWellClusterPublication( const QString &operationDir, const QString &projectDir,
                                                         const QString &documentId, const QString &callerScope,
                                                         const QString &sourceOperationId, const QString &clientRequestId )
{
  WellClusterPriorPublication out;
  if( operationDir.isEmpty() || projectDir.isEmpty() || documentId.isEmpty() || callerScope.isEmpty() || clientRequestId.isEmpty() ||
      !isOpaqueId( sourceOperationId ) )
    return out;
  OperationLog log( operationDir, projectDir, {} );
  const OperationLog::RecordLookup source = log.lookupRecordById( sourceOperationId );
  if( source.code != QLatin1String( "found" ) || source.record.documentId != documentId || source.record.callerScope != callerScope )
    return out;
  for( const auto &entry : source.record.stagePlan.value( QStringLiteral( "targets" ) ).toArray() )
  {
    const QString path = entry.toObject().value( QStringLiteral( "staging" ) ).toObject().value( QStringLiteral( "path" ) ).toString();
    if( path.isEmpty() )
      continue;
    const OperationLog::Record owner = log.artifactOwner( documentId, callerScope, path );
    if( owner.operationId.isEmpty() || owner.operationId == sourceOperationId || owner.clientRequestId == clientRequestId )
      continue;
    if( owner.capabilityId == QLatin1String( kCapabilityId ) &&
        owner.frozenRequest.value( QStringLiteral( "phase" ) ).toString() == QLatin1String( kPhasePublish ) &&
        owner.frozenRequest.value( QStringLiteral( "sourceOperationId" ) ).toString() == sourceOperationId &&
        ( owner.commitState == QLatin1String( "committed" ) || owner.commitState == QLatin1String( "publishing" ) ) )
    {
      out.found = true;
      out.record = owner;
      return out;
    }
  }
  return out;
}

ResolvedFitModel resolveFitModelArtifact( const QString &operationDir, const QString &projectDir, const QString &documentId,
                                          const QString &callerScope, const ModelRef &modelRef, DataCatalog *catalog )
{
  ResolvedFitModel out;
  const auto fail = [&out]( const QString &code ) {
    out.ok = false;
    out.code = code;
    return out;
  };
  if( operationDir.isEmpty() || projectDir.isEmpty() || documentId.isEmpty() || callerScope.isEmpty() || !catalog )
    return fail( QStringLiteral( "cluster_model_unavailable" ) );
  OperationLog log( operationDir, projectDir, {} );
  const OperationLog::RecordLookup found = log.lookupRecordById( modelRef.operationId );
  if( found.code == QLatin1String( "operation_log_unavailable" ) || found.code == QLatin1String( "operation_record_quarantined" ) )
    return fail( found.code );
  if( found.code != QLatin1String( "found" ) )
    return fail( QStringLiteral( "untrusted_result_ref" ) );
  const OperationLog::Record &record = found.record;
  if( record.schemaVersion != 2 || record.documentId != documentId || record.callerScope != callerScope ||
      record.capabilityId != QLatin1String( kCapabilityId ) || record.contractVersion != kContractVersion )
    return fail( QStringLiteral( "untrusted_result_ref" ) );
  const QString phase = record.frozenRequest.value( QStringLiteral( "phase" ) ).toString();
  const bool computed = phase == QLatin1String( kPhaseCompute ) && record.execution == QLatin1String( "succeeded" ) &&
                        record.commitState == QLatin1String( "not_requested" );
  const bool published = phase == QLatin1String( kPhasePublish ) && record.commitState == QLatin1String( "committed" );
  if( !( computed || published ) || record.artifactManifest.isEmpty() || record.artifactManifest.value( QStringLiteral( "diagnosticsOnly" ) ).toBool() )
    return fail( QStringLiteral( "source_result_unavailable" ) );

  WellClusterPlan plan;
  QString code = planFromRecord( record, &plan );
  if( !code.isEmpty() )
    return fail( code );
  // 只有 FIT 的 MODEL 才是新 APPLY 的模型来源；APPLY 自身的 MODEL 不得签成 FIT model_ref。
  if( plan.mode != QLatin1String( kModeFit ) )
    return fail( QStringLiteral( "cluster_model_mismatch" ) );

  QJsonArray selected;
  QString stagingPath;
  QString stagingVersionId;
  for( const auto &entry : record.artifactManifest.value( QStringLiteral( "ports" ) ).toArray() )
  {
    const QJsonObject port = entry.toObject();
    if( port.value( QStringLiteral( "portId" ) ).toString() != QLatin1String( kModelPort ) )
      continue;
    bool sizeOk = false;
    const qint64 size = port.value( QStringLiteral( "byteSize" ) ).toString().toLongLong( &sizeOk );
    if( !sizeOk || size != modelRef.byteSize || port.value( QStringLiteral( "sha256" ) ).toString() != modelRef.sha256 )
      return fail( QStringLiteral( "cluster_model_mismatch" ) );
    selected.append( entry );
  }
  for( const auto &entry : record.stagePlan.value( QStringLiteral( "targets" ) ).toArray() )
  {
    const QJsonObject target = entry.toObject();
    if( target.value( QStringLiteral( "portId" ) ).toString() == QLatin1String( kModelPort ) )
    {
      stagingPath = target.value( QStringLiteral( "staging" ) ).toObject().value( QStringLiteral( "path" ) ).toString();
      stagingVersionId = target.value( QStringLiteral( "staging" ) ).toObject().value( QStringLiteral( "versionId" ) ).toString();
    }
  }
  if( selected.size() != 1 )
    return fail( QStringLiteral( "cluster_model_mismatch" ) );
  QJsonObject manifest = record.artifactManifest;
  manifest.insert( QStringLiteral( "ports" ), selected );
  AlgorithmRunResult outputs;
  // 授权、包含关系与受管目标校验与 Recovery::read 同源（outputsFromManifest）。
  if( !paleo::capability::publication_detail::outputsFromManifest( projectDir, record.operationId, manifest, outputs, &code, {}, false,
                                                                   paleo::capability::recovery_detail::managedTargets( record, projectDir ) ) ||
      outputs.artifacts.size() != 1 )
    return fail( code.isEmpty() ? QStringLiteral( "cluster_model_unavailable" ) : code );

  const QString fitOperationId = phase == QLatin1String( kPhasePublish ) ? record.frozenRequest.value( QStringLiteral( "sourceOperationId" ) ).toString()
                                                                          : record.operationId;
  if( !isOpaqueId( fitOperationId ) )
    return fail( QStringLiteral( "cluster_model_mismatch" ) );

  // 已发布 FIT：找到持有同一 staging 路径的 publish 记录，并验证其 MODEL 目录版本摘要与引用一致。
  QString publishedVersionId;
  if( phase == QLatin1String( kPhasePublish ) )
    publishedVersionId = stagingVersionId;
  else if( !stagingPath.isEmpty() )
  {
    const OperationLog::Record owner = log.artifactOwner( documentId, callerScope, stagingPath );
    if( !owner.operationId.isEmpty() && owner.operationId != record.operationId && owner.capabilityId == QLatin1String( kCapabilityId ) &&
        owner.frozenRequest.value( QStringLiteral( "phase" ) ).toString() == QLatin1String( kPhasePublish ) &&
        owner.frozenRequest.value( QStringLiteral( "sourceOperationId" ) ).toString() == record.operationId &&
        owner.commitState == QLatin1String( "committed" ) )
      publishedVersionId = stagingVersionId;
  }
  if( !publishedVersionId.isEmpty() )
  {
    const CatalogVersion version = catalog->versionById( publishedVersionId );
    if( version.id != publishedVersionId || version.sha256 != modelRef.sha256 || version.stage != QLatin1String( "DERIVED" ) )
      publishedVersionId.clear();
  }

  const QString project = QFileInfo( projectDir ).canonicalFilePath();
  out.ok = true;
  out.code = QStringLiteral( "ok" );
  out.fitOperationId = fitOperationId;
  out.recordOperationId = record.operationId;
  out.sha256 = modelRef.sha256;
  out.byteSize = modelRef.byteSize;
  out.publishedModelVersionId = publishedVersionId;
  out.identity.scopeKey = paleo::capability::operationDigest( QJsonObject{ { QStringLiteral( "project" ), project },
                                                                           { QStringLiteral( "document" ), documentId },
                                                                           { QStringLiteral( "caller" ), callerScope },
                                                                           { QStringLiteral( "operation" ), record.operationId },
                                                                           { QStringLiteral( "port" ), QString::fromLatin1( kModelPort ) } } );
  out.identity.absolutePath = outputs.artifacts.first().absolutePath;
  out.identity.sha256 = modelRef.sha256;
  out.identity.byteSize = modelRef.byteSize;
  return out;
}

QJsonObject wellClusterToolResponse( QJsonObject payload, const capability::ExecuteResult &result, const QString &operationDir,
                                     const QString &projectDir, const QString &documentId, const QString &callerScope )
{
  if( result.operationId.isEmpty() || projectDir.isEmpty() || operationDir.isEmpty() || documentId.isEmpty() || callerScope.isEmpty() )
    return payload;
  const WellClusterRecordAccess access = lookupWellClusterRecord( operationDir, projectDir, documentId, callerScope, result.operationId );
  if( !access.ok )
    return payload;
  WellClusterPlan plan;
  QString code;
  if( !WellClusterPlan::fromJson( access.record.frozenRequest.value( QStringLiteral( "plan" ) ).toObject(), &plan, &code ) )
    return payload;
  payload.insert( QStringLiteral( "frozen" ), wellClusterPlanFacts( plan ) );
  // 模型引用只来自记录的 artifactManifest（FIT 产物），不信调用方回传字段。
  if( plan.mode == QLatin1String( kModeFit ) && !access.record.artifactManifest.isEmpty() )
  {
    for( const QJsonValue &val : access.record.artifactManifest.value( QStringLiteral( "ports" ) ).toArray() )
    {
      const QJsonObject port = val.toObject();
      bool sizeOk = false;
      const qint64 size = port.value( QStringLiteral( "byteSize" ) ).toString().toLongLong( &sizeOk );
      if( port.value( QStringLiteral( "portId" ) ).toString() == QLatin1String( kModelPort ) && sizeOk && size > 0 &&
          paleo::well_cluster::detail::isHex64( port.value( QStringLiteral( "sha256" ) ).toString() ) )
      {
        const QString fitOperationId = access.record.frozenRequest.value( QStringLiteral( "phase" ) ).toString() == QLatin1String( kPhasePublish )
                                           ? access.record.frozenRequest.value( QStringLiteral( "sourceOperationId" ) ).toString()
                                           : access.record.operationId;
        payload.insert( QStringLiteral( "model_ref" ), modelRefFromManifest( fitOperationId, ManifestPortDigest{ size, port.value( QStringLiteral( "sha256" ) ).toString() } ) );
      }
    }
  }
  return QJsonDocument::fromJson( paleo::capability::boundToolResponse( payload ) ).object();
}

} // namespace paleo::well_cluster

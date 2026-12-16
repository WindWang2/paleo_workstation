// 层：功能
// workflow/synthetictraceoperation.cpp — 见 synthetictraceoperation.h。
#include "synthetictraceoperation.h"
#include "../catalog/datacatalog.h"

#include "capabilitysourcepublication.h"
#include "../catalog/datacatalog_api.h"
#include "io/areamodel.h"
#include "services/algorithmspec.h"
#include "services/querywellprojection.h"
#include "services/synthetictraceinputs.h"
#include "services/synthetictraceresult.h"
#include "services/timedepthdependencies.h"

#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>

namespace paleo::synthetic_atom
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
  return { QString::fromLatin1( kTimePort ), QString::fromLatin1( kAmplitudePort ),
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
  cb.tryReserve = []( qint64 bytes ) {
    return paleo::capability::ProcessBudgetLedger::instance().tryReserve( bytes );
  };
  cb.release = []( qint64 bytes ) {
    paleo::capability::ProcessBudgetLedger::instance().release( bytes );
  };
  return cb;
}

QStringList parentVersionIds( const SyntheticTracePlan &plan )
{
  QStringList ids{ plan.ac.ref.sourceVersionId, plan.den.ref.sourceVersionId, plan.tdVersionId };
  if( !plan.targetVolumeVersionId.isEmpty() )
    ids.append( plan.targetVolumeVersionId );
  ids.removeAll( QString() );
  ids.sort();
  ids.removeDuplicates();
  return ids;
}

QString displayName( const SyntheticTracePlan &plan, const QString &wellName, const QString &portId )
{
  QString w = wellName.simplified();
  if( w.isEmpty() )
    w = plan.well.catalogEntityId;
  w = w.left( 48 );
  return QStringLiteral( "synthetic trace %1 %2Hz %3" )
      .arg( w, QString::number( plan.rickerHz, 'g', 6 ), portId );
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

QString planFromJson( const QJsonObject &json, SyntheticTracePlan *plan )
{
  *plan = SyntheticTracePlan{};
  QString code;
  if( !SyntheticTracePlan::fromJson( json, plan, &code ) )
    return code.isEmpty() ? QStringLiteral( "synthetic_invalid_plan" ) : code;
  return validateSyntheticPlan( *plan, true );
}

QString planFromRecord( const OperationLog::Record &record, SyntheticTracePlan *plan )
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
  QStringList expectedParents = parentVersionIds( *plan );
  expectedParents.sort();
  QStringList expectedPorts = outputPorts();
  ports.sort();
  expectedPorts.sort();
  if( record.contractVersion != kContractVersion || !spec.complete ||
      spec.implementationVersion != record.implementationVersion || parents != expectedParents ||
      ports != expectedPorts )
    return QStringLiteral( "synthetic_invalid_plan" );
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
  if( root.isEmpty() || linkLike( directory ) || !directory.isDir() ||
      !samePath( root, directory.canonicalFilePath() ) || linkLike( database ) || !database.isFile() ||
      !samePath( database.canonicalFilePath(), root + QStringLiteral( "/data.sqlite" ) ) )
    return {};
  return root;
}

QString checkCatalogSourceVersion( DataCatalog *catalog, const QString &versionId, const QString &expectedAssetId,
                                   const QString &expectedSha256 )
{
  const CatalogVersion version = catalog->versionById( versionId );
  if( version.id != versionId || ( !expectedAssetId.isEmpty() && version.assetId != expectedAssetId ) )
    return QStringLiteral( "input_version_missing" );
  if( document::SourceFingerprint::fromStored( version.sha256 ).stored() != expectedSha256 )
    return QStringLiteral( "source_revision_changed" );
  return {};
}

QString checkParentVersions( DataCatalog *catalog, const SyntheticTracePlan &plan )
{
  if( const QString err =
          checkCatalogSourceVersion( catalog, plan.ac.ref.sourceVersionId, {}, plan.ac.ref.source.fileRevisionId );
      !err.isEmpty() )
    return err;
  if( const QString err =
          checkCatalogSourceVersion( catalog, plan.den.ref.sourceVersionId, {}, plan.den.ref.source.fileRevisionId );
      !err.isEmpty() )
    return err;
  if( const QString err = checkCatalogSourceVersion( catalog, plan.tdVersionId, plan.tdAssetId,
                                                     plan.tdRef.objectRef.source.fileRevisionId );
      !err.isEmpty() )
    return err;
  if( plan.tdRef.use.context.targetVolume )
  {
    if( const QString err = checkCatalogSourceVersion(
            catalog, plan.targetVolumeVersionId, {}, plan.tdRef.use.context.targetVolume->source.fileRevisionId );
        !err.isEmpty() )
      return err;
  }
  return {};
}

QString resolveCurveSource( const CurveInputRef &ref, const document::WellRef &well, const QString &documentId,
                            const QString &root, DataCatalog *catalog, const SyntheticTraceProviders &providers,
                            document::SourceRecord *resolvedSource )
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
  if( src.ref != ref.source || src.fingerprint.stored() != ref.source.fileRevisionId ||
      src.versionId != ref.sourceVersionId || ( !src.assetId.isEmpty() && src.assetId != version.assetId ) ||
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
    const bool cancelled = context.cancelled && context.cancelled();
    const auto fail = [&out]( const QString &code, bool stop ) {
      out.ok = false;
      out.code = stop ? QStringLiteral( "cancelled" ) : code;
      out.outputs = {};
      return out;
    };
    if( cancelled )
      return fail( QStringLiteral( "cancelled" ), true );

    SyntheticTracePlan plan;
    QString code = planFromJson( context.frozenPlan, &plan );
    if( !code.isEmpty() )
      return fail( code, false );

    FrozenSyntheticSnapshot snapshot;
    code = readSyntheticSnapshot( context.projectDir, plan, &snapshot );
    if( !code.isEmpty() )
      return fail( code, context.cancelled && context.cancelled() );

    SyntheticComputeResult result;
    code = computeSyntheticTraceOutputs( plan, snapshot, context.privateDir, context.operationId,
                                         ledgerCallbacks(), context.cancelled, &result );
    if( !code.isEmpty() )
      return fail( code, code == QLatin1String( "cancelled" ) || ( context.cancelled && context.cancelled() ) );

    AlgorithmOutputArtifact timeArt{ QString::fromLatin1( kTimePort ), result.timePath, QString(), QString(),
                                     syntheticPortExtra( plan, result, QString::fromLatin1( kTimePort ) ) };
    AlgorithmOutputArtifact ampArt{ QString::fromLatin1( kAmplitudePort ), result.amplitudePath, QString(), QString(),
                                    syntheticPortExtra( plan, result, QString::fromLatin1( kAmplitudePort ) ) };
    AlgorithmOutputArtifact qcArt{ QString::fromLatin1( kQcPort ), result.qcPath, QString(), QString(),
                                   syntheticPortExtra( plan, result, QString::fromLatin1( kQcPort ) ) };

    for( const AlgorithmOutputArtifact *a : { &timeArt, &ampArt, &qcArt } )
    {
      const QFileInfo fi( a->absolutePath );
      if( !fi.isFile() || linkLike( fi ) || fi.size() <= 0 )
        return fail( QStringLiteral( "synthetic_output_incomplete" ), false );
    }

    out.outputs.ok = true;
    out.outputs.artifacts = { timeArt, ampArt, qcArt };
    out.summary = QJsonObject::fromVariantMap( result.summary );
    out.ok = true;
    out.code = QStringLiteral( "ok" );
    return out;
  };
}

OperationInputValidator snapshotValidator()
{
  return []( const OperationWorkContext &context ) {
    SyntheticTracePlan plan;
    const QString code = planFromJson( context.frozenPlan, &plan );
    if( !code.isEmpty() )
      return code;
    return verifySyntheticSnapshot( context.projectDir, plan );
  };
}

CapabilityPreparation inheritPrepared( const SyntheticTraceProviders &providers, const ExecuteRequest &request,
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
      source.contractVersion != kContractVersion ||
      source.frozenRequest.value( QStringLiteral( "phase" ) ).toString() != QLatin1String( kPhasePrepare ) )
    return fail( QStringLiteral( "source_operation_mismatch" ) );
  if( source.execution != QLatin1String( "prepared" ) || !source.preparedManifest.isEmpty() ||
      source.cancelRequested )
    return fail( QStringLiteral( "source_result_unavailable" ) );

  SyntheticTracePlan plan;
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
  preparation.worker = [op, projectDir = request.projectDir, plan](
                           const std::function<bool()> &cancelled, QString *workerError ) -> FrozenOperation {
    const auto failWorker = [workerError]( const QString &val ) {
      if( workerError )
        *workerError = val;
      return FrozenOperation{};
    };
    if( cancelled && cancelled() )
      return failWorker( QStringLiteral( "cancelled" ) );
    const QString snapError = verifySyntheticSnapshot( projectDir, plan );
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
    if( check.code != QLatin1String( "found" ) || check.record.documentId != documentId ||
        check.record.callerScope != scope || check.record.execution != QLatin1String( "prepared" ) ||
        check.record.cancelRequested )
      return QStringLiteral( "source_operation_mismatch" );
    return QString();
  };
  if( error )
    error->clear();
  return preparation;
}

CapabilityPreparation capture( const SyntheticTraceProviders &providers, const ExecuteRequest &request,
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
    return fail( QStringLiteral( "synthetic_scope_required" ) );

  SyntheticTraceRequest decoded;
  QString code = decodeSyntheticTraceRequest( requestArguments( request ), &decoded );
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
  if( wellEntity.id != decoded.well.catalogEntityId || wellEntity.entityType != QLatin1String( "well" ) ||
      !wellIdOk || mappedWellId <= 0 || mappedWellId != decoded.well.modelWellId )
    return fail( QStringLiteral( "well_model_mapping_mismatch" ) );

  const QString root = modelRoot( catalog->projectDir() );
  if( root.isEmpty() )
    return fail( QStringLiteral( "model_unavailable" ) );

  document::SourceRecord acSource, denSource;
  code = resolveCurveSource( decoded.ac.ref, decoded.well, request.documentId, root, catalog, providers, &acSource );
  if( !code.isEmpty() )
    return fail( code );
  code = resolveCurveSource( decoded.den.ref, decoded.well, request.documentId, root, catalog, providers, &denSource );
  if( !code.isEmpty() )
    return fail( code );

  // 在 owner 线程捕获已持久化且唯一的 Confirmed+primary TD 选择与 Catalog 修订
  const document::RelationChoiceView tdView = document->relationView( decoded.tdRef.use );
  if( !tdView.selected )
    return fail( tdView.code.isEmpty() ? QStringLiteral( "relation_selection_missing" ) : tdView.code );
  if( tdView.selectedBindingId != decoded.tdRef.bindingId || tdView.selectedObject != decoded.tdRef.objectRef )
    return fail( QStringLiteral( "relation_selection_changed" ) );

  QString tdErr;
  const document::RelationResolveRequest tdRequest = document->relationRequest( decoded.tdRef.use, &tdErr );
  if( !tdRequest.object.valid() || tdRequest.selectedBindingId != decoded.tdRef.bindingId ||
      tdRequest.object != decoded.tdRef.objectRef )
    return fail( QStringLiteral( "relation_request_invalid" ) );
  if( !samePath( QFileInfo( tdRequest.selected.modelDirectory ).canonicalFilePath(), root ) )
    return fail( QStringLiteral( "model_unavailable" ) );

  if( const QString err = checkCatalogSourceVersion( catalog, tdRequest.selected.versionId,
                                                     tdRequest.selected.assetId,
                                                     tdRequest.object.source.fileRevisionId );
      !err.isEmpty() )
    return fail( err );
  if( tdRequest.use.context.targetVolume )
  {
    if( const QString err = checkCatalogSourceVersion(
            catalog, tdRequest.targetVolume.versionId, tdRequest.targetVolume.assetId,
            tdRequest.use.context.targetVolume->source.fileRevisionId );
        !err.isEmpty() )
      return fail( err );
  }

  SyntheticTracePlan plan;
  code = finalizeSyntheticPlan( decoded, &plan );
  if( !code.isEmpty() )
    return fail( code );

  const quint64 capturedEpoch = document->epoch();
  const qint64 capturedRevision = catalog->catalogRevision();
  const QString wellName = wellEntity.name;
  const QString capturedTdVersionId = tdRequest.selected.versionId;
  const QString capturedTdAssetId = tdRequest.selected.assetId;
  const QString capturedTargetVolVersionId = tdRequest.targetVolume.versionId;
  const QString capturedTargetVolAssetId = tdRequest.targetVolume.assetId;

  CapabilityPreparation preparation;
  preparation.worker = [plan, modelDirectory = root, projectDir = request.projectDir, acSource, denSource,
                        tdSource = tdRequest.selected, targetVolumeSource = tdRequest.targetVolume,
                        tdRequest, wellName, intent, scope = request.callerScope,
                        requestId = request.clientRequestId]( const std::function<bool()> &cancelled,
                                                               QString *workerError ) mutable -> FrozenOperation {
    const auto failWorker = [workerError]( const QString &val ) {
      if( workerError )
        *workerError = val;
      return FrozenOperation{};
    };
    const QString matErr = materializeSyntheticTracePlan(
        modelDirectory, projectDir, acSource, denSource, tdSource, targetVolumeSource, tdRequest, &plan,
        ledgerCallbacks(), cancelled );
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
    op.parentVersionIds = parentVersionIds( plan );
    for( const QString &portId : op.outputPorts )
      op.targetNames.insert( portId, displayName( plan, wellName, portId ) );
    if( workerError )
      workerError->clear();
    return op;
  };

  preparation.validate = [providers, plan, capturedEpoch, capturedRevision, capturedTdVersionId,
                          capturedTdAssetId, capturedTargetVolVersionId, capturedTargetVolAssetId]() {
    if( !providers.alive || !providers.alive() )
      return QStringLiteral( "stale_session" );
    DataCatalog *cat = providers.catalog ? providers.catalog() : nullptr;
    document::DocumentSession *doc = providers.document ? providers.document() : nullptr;
    if( !cat || !cat->isOpen() || !doc || !doc->isOpen() )
      return QStringLiteral( "document_unavailable" );
    if( doc->epoch() != capturedEpoch || cat->catalogRevision() != capturedRevision )
      return QStringLiteral( "stale_revision" );
    const document::RelationChoiceView liveView = doc->relationView( plan.tdRef.use );
    if( !liveView.selected || liveView.selectedBindingId != plan.tdRef.bindingId ||
        liveView.selectedObject != plan.tdRef.objectRef )
      return QStringLiteral( "relation_selection_changed" );
    if( const QString err = checkCatalogSourceVersion( cat, plan.ac.ref.sourceVersionId, {},
                                                       plan.ac.ref.source.fileRevisionId );
        !err.isEmpty() )
      return err;
    if( const QString err = checkCatalogSourceVersion( cat, plan.den.ref.sourceVersionId, {},
                                                       plan.den.ref.source.fileRevisionId );
        !err.isEmpty() )
      return err;
    if( const QString err = checkCatalogSourceVersion( cat, capturedTdVersionId, capturedTdAssetId,
                                                       plan.tdRef.objectRef.source.fileRevisionId );
        !err.isEmpty() )
      return err;
    if( plan.tdRef.use.context.targetVolume )
    {
      if( const QString err = checkCatalogSourceVersion(
              cat, capturedTargetVolVersionId, capturedTargetVolAssetId,
              plan.tdRef.use.context.targetVolume->source.fileRevisionId );
          !err.isEmpty() )
        return err;
    }
    return QString();
  };
  if( error )
    error->clear();
  return preparation;
}

} // namespace

CapabilityExecutionAdapter syntheticTraceExecutionAdapter( const SyntheticTraceProviders &providers )
{
  CapabilityExecutionAdapter adapter;
  adapter.intent = []( const ExecuteRequest &request ) {
    return normalizedSyntheticIntent( paleo::capability::capabilityIntent( request ), request.inputs,
                                      request.parameters, request.bindingMode );
  };
  adapter.capture = [providers]( const ExecuteRequest &request, const QJsonObject &intent, QString *error ) {
    return capture( providers, request, intent, error );
  };
  adapter.validateFrozen = [providers]( const OperationLog::Record &record ) {
    if( record.capabilityId != QLatin1String( kCapabilityId ) )
      return QString();
    SyntheticTracePlan plan;
    const QString code = planFromRecord( record, &plan );
    if( !code.isEmpty() )
      return code;
    if( !providers.alive || !providers.alive() )
      return QStringLiteral( "stale_session" );
    DataCatalog *catalog = providers.catalog ? providers.catalog() : nullptr;
    if( !catalog || !catalog->isOpen() )
      return QStringLiteral( "document_unavailable" );
    if( const QString parentErr = checkParentVersions( catalog, plan ); !parentErr.isEmpty() )
      return parentErr;
    // publish 阶段必须经过已有 TD 依赖提交门；compute-only 沿用冻结快照与历史身份。
    if( record.frozenRequest.value( QStringLiteral( "phase" ) ).toString() == QLatin1String( kPhasePublish ) )
    {
      const QVariantMap dep = plan.tdDependencyVariant();
      if( dep.isEmpty() )
        return QStringLiteral( "synthetic_invalid_plan" );
      QString depErr;
      if( !paleo::document::validateTimeDepthDependencies( *catalog, QVariantList{ dep }, &depErr ) )
      {
        if( depErr == QStringLiteral( "时深关系选择或对象修订已变化，请重新计算" ) )
          return QStringLiteral( "time_depth_dependency_changed" );
        return QStringLiteral( "time_depth_dependency_unavailable" );
      }
    }
    return QString();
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
        *error = QStringLiteral( "synthetic_operation_phase_unsupported" );
      return {};
    }
    SyntheticTracePlan plan;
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
    SyntheticTracePlan plan;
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

SyntheticTraceRecordAccess lookupSyntheticTraceRecord( const QString &operationDir, const QString &projectDir,
                                                       const QString &documentId, const QString &callerScope,
                                                       const QString &operationId )
{
  SyntheticTraceRecordAccess out;
  const auto fail = [&out]( const QString &code ) {
    out.ok = false;
    out.code = code;
    out.record = {};
    return out;
  };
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

SyntheticTracePriorPublication priorSyntheticTracePublication( const QString &operationDir, const QString &projectDir,
                                                               const QString &documentId, const QString &callerScope,
                                                               const QString &sourceOperationId,
                                                               const QString &clientRequestId )
{
  SyntheticTracePriorPublication out;
  if( operationDir.isEmpty() || projectDir.isEmpty() || documentId.isEmpty() || callerScope.isEmpty() ||
      clientRequestId.isEmpty() || !isOpaqueId( sourceOperationId ) )
    return out;
  OperationLog log( operationDir, projectDir, {} );
  const OperationLog::RecordLookup source = log.lookupRecordById( sourceOperationId );
  if( source.code != QLatin1String( "found" ) || source.record.documentId != documentId ||
      source.record.callerScope != callerScope )
    return out;
  for( const auto &entry : source.record.stagePlan.value( QStringLiteral( "targets" ) ).toArray() )
  {
    const QString path =
        entry.toObject().value( QStringLiteral( "staging" ) ).toObject().value( QStringLiteral( "path" ) ).toString();
    if( path.isEmpty() )
      continue;
    const OperationLog::Record owner = log.artifactOwner( documentId, callerScope, path );
    if( owner.operationId.isEmpty() || owner.operationId == sourceOperationId ||
        owner.clientRequestId == clientRequestId )
      continue;
    if( owner.frozenRequest.value( QStringLiteral( "phase" ) ).toString() == QLatin1String( kPhasePublish ) &&
        owner.frozenRequest.value( QStringLiteral( "sourceOperationId" ) ).toString() == sourceOperationId &&
        ( owner.commitState == QLatin1String( "committed" ) ||
          owner.commitState == QLatin1String( "publishing" ) ) )
    {
      out.found = true;
      out.record = owner;
      return out;
    }
  }
  return out;
}

QJsonObject syntheticTraceToolResponse( QJsonObject payload, const ExecuteResult &result,
                                        const QString &operationDir, const QString &projectDir,
                                        const QString &documentId, const QString &callerScope )
{
  if( result.operationId.isEmpty() || projectDir.isEmpty() || operationDir.isEmpty() || documentId.isEmpty() ||
      callerScope.isEmpty() )
    return payload;
  const SyntheticTraceRecordAccess access =
      lookupSyntheticTraceRecord( operationDir, projectDir, documentId, callerScope, result.operationId );
  if( !access.ok )
    return payload;
  SyntheticTracePlan plan;
  QString code;
  if( !SyntheticTracePlan::fromJson( access.record.frozenRequest.value( QStringLiteral( "plan" ) ).toObject(),
                                     &plan, &code ) )
    return payload;
  payload.insert( QStringLiteral( "frozen" ), syntheticPlanFacts( plan ) );
  return QJsonDocument::fromJson( paleo::capability::boundToolResponse( payload ) ).object();
}

QJsonObject assessSyntheticTdCurrentness( const DataCatalog *catalog, const SyntheticTracePlan &plan )
{
  if( !catalog || !catalog->isOpen() )
    return { { QStringLiteral( "state" ), QStringLiteral( "unknown" ) },
             { QStringLiteral( "reason" ), QStringLiteral( "catalog_unavailable" ) } };
  const QVariantMap dep = plan.tdDependencyVariant();
  if( dep.isEmpty() )
    return { { QStringLiteral( "state" ), QStringLiteral( "unknown" ) },
             { QStringLiteral( "reason" ), QStringLiteral( "dependency_missing" ) } };
  QString err;
  if( paleo::document::validateTimeDepthDependencies( *catalog, QVariantList{ dep }, &err ) )
    return { { QStringLiteral( "state" ), QStringLiteral( "current" ) },
             { QStringLiteral( "reason" ), QStringLiteral( "ok" ) } };
  if( err == QStringLiteral( "时深关系选择或对象修订已变化，请重新计算" ) )
    return { { QStringLiteral( "state" ), QStringLiteral( "changed" ) },
             { QStringLiteral( "reason" ), QStringLiteral( "selection_or_revision_changed" ) } };
  return { { QStringLiteral( "state" ), QStringLiteral( "unknown" ) },
           { QStringLiteral( "reason" ), QStringLiteral( "model_or_metadata_unavailable" ) } };
}

} // namespace paleo::synthetic_atom

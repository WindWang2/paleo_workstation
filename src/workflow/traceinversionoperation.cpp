// 层：功能
// workflow/traceinversionoperation.cpp — 见 traceinversionoperation.h。
#include "traceinversionoperation.h"
#include "../catalog/datacatalog.h"

#include "capabilitysourcepublication.h"
#include "../catalog/datacatalog_api.h"
#include "io/areamodel.h"
#include "services/algorithmspec.h"

#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>

namespace paleo::trace_inversion_atom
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
  return { QString::fromLatin1( kReflectivityPort ), QString::fromLatin1( kRelativePort ),
           QString::fromLatin1( kWaveletPort ), QString::fromLatin1( kQcPort ) };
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

QStringList parentVersionIds( const TraceInversionPlan &plan )
{
  return { plan.inputRef.versionId };
}

QString displayName( const TraceInversionPlan &plan, const QString &portId )
{
  QString survey = plan.inputRef.surveyName.simplified();
  if( survey.isEmpty() )
    survey = plan.inputRef.surveyEntityId;
  survey = survey.left( 48 );
  return QStringLiteral( "trace inversion %1 %2 trace#%3 %4" )
      .arg( methodId( plan.method ), survey, QString::number( plan.traceIndex ), portId );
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

QString planFromJson( const QJsonObject &json, TraceInversionPlan *plan )
{
  *plan = TraceInversionPlan{};
  QString code;
  if( !TraceInversionPlan::fromJson( json, plan, &code ) )
    return code.isEmpty() ? QStringLiteral( "trace_inversion_invalid_plan" ) : code;
  return validateInversionPlan( *plan, true );
}

QString planFromRecord( const OperationLog::Record &record, TraceInversionPlan *plan )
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
    return QStringLiteral( "trace_inversion_invalid_plan" );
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

QString checkParentVersion( DataCatalog *catalog, const TraceInversionPlan &plan )
{
  const CatalogVersion version = catalog->versionById( plan.inputRef.versionId );
  if( version.id != plan.inputRef.versionId || version.assetId != plan.inputRef.assetId )
    return QStringLiteral( "input_version_missing" );
  if( document::SourceFingerprint::fromStored( version.sha256 ).stored() !=
      plan.inputRef.volume.source.fileRevisionId )
    return QStringLiteral( "trace_inversion_source_changed" );
  return {};
}

QString resolveSeismicSource( const InversionRequest &request, const QString &documentId, DataCatalog *catalog,
                              const TraceInversionProviders &providers, document::SourceRecord *resolvedSource,
                              QString *modelDirectory, QString *surveyName )
{
  const auto fail = []( const QString &code ) { return code; };
  const SeismicInputRef &ref = request.inputRef;
  if( ref.volume.source.documentId != documentId )
    return fail( QStringLiteral( "document_mismatch" ) );

  const CatalogAsset asset = catalog->assetById( ref.assetId );
  const CatalogVersion version = catalog->versionById( ref.versionId );
  if( asset.id != ref.assetId || version.id != ref.versionId || version.assetId != ref.assetId )
    return fail( QStringLiteral( "input_version_missing" ) );

  const CatalogEntity survey = catalog->storedEntityById( ref.surveyEntityId );
  if( survey.id != ref.surveyEntityId || survey.entityType != QLatin1String( "seismic_survey" ) ||
      survey.extra.value( QStringLiteral( "areaModelVolumeId" ) ).toLongLong() != ref.volume.id )
    return fail( QStringLiteral( "survey_model_mapping_mismatch" ) );
  if( version.extra.value( QStringLiteral( "areaModelGeneration" ) ).toString() != ref.modelGeneration ||
      survey.extra.value( QStringLiteral( "areaModelGeneration" ) ).toString() != ref.modelGeneration )
    return fail( QStringLiteral( "model_generation_mismatch" ) );

  bool linked = false;
  QString after;
  for( ;; )
  {
    bool cursorValid = false;
    const CatalogPage<EntityAssetLink> page =
        catalog->assetLinkPage( ref.assetId, QStringLiteral( "seismic_volume" ), after, 64, 256, &cursorValid );
    if( !cursorValid )
      break;
    for( const EntityAssetLink &l : page.items )
    {
      if( l.entityId == ref.surveyEntityId && l.entityType == QLatin1String( "seismic_survey" ) &&
          l.role == QLatin1String( "seismic_volume" ) && !l.unresolved )
      {
        linked = true;
        break;
      }
    }
    if( linked || !page.hasMore || page.lastKey.isEmpty() || page.lastKey == after )
      break;
    after = page.lastKey;
  }
  if( !linked )
    return fail( QStringLiteral( "survey_model_mapping_mismatch" ) );

  const QString root = modelRoot( catalog->projectDir() );
  if( root.isEmpty() )
    return fail( QStringLiteral( "model_unavailable" ) );
  if( !providers.sourceResolver )
    return fail( QStringLiteral( "source_resolver_unavailable" ) );

  document::SourceRecord source;
  try
  {
    source = providers.sourceResolver( ref.volume.source );
  }
  catch( ... )
  {
    return fail( QStringLiteral( "source_unavailable" ) );
  }
  const QString versionFp = document::SourceFingerprint::fromStored( version.sha256 ).stored();
  if( source.ref != ref.volume.source || source.fingerprint.stored() != ref.volume.source.fileRevisionId ||
      source.versionId != ref.versionId || ( !source.assetId.isEmpty() && source.assetId != ref.assetId ) ||
      versionFp != ref.volume.source.fileRevisionId ||
      !samePath( QFileInfo( source.modelDirectory ).canonicalFilePath(), root ) )
    return fail( QStringLiteral( "source_revision_changed" ) );
  if( source.fingerprint.kind != document::FingerprintKind::SegyQuickV1 )
    return fail( QStringLiteral( "source_verification_budget_exceeded" ) );

  *resolvedSource = source;
  *modelDirectory = root;
  *surveyName = survey.name;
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
    TraceInversionPlan plan;
    QString code = planFromJson( context.frozenPlan, &plan );
    if( !code.isEmpty() )
      return fail( code, cancelled );

    FrozenTraceSnapshot snapshot;
    code = readTraceInversionSnapshot( context.projectDir, plan, &snapshot );
    if( !code.isEmpty() )
      return fail( code, context.cancelled && context.cancelled() );

    ComputeResult result;
    code = computeTraceRelativeInversion( plan, snapshot, context.privateDir, context.operationId,
                                          ledgerCallbacks(), context.cancelled, &result );
    if( !code.isEmpty() )
      return fail( code, code == QLatin1String( "cancelled" ) || ( context.cancelled && context.cancelled() ) );

    const QDir dir( context.privateDir );
    AlgorithmOutputArtifact refl{ QString::fromLatin1( kReflectivityPort ),
                                  dir.filePath( QStringLiteral( "REFLECTIVITY.f32" ) ), QString(), QString(),
                                  traceInversionPortExtra( plan, result, QString::fromLatin1( kReflectivityPort ) ) };
    AlgorithmOutputArtifact rel{ QString::fromLatin1( kRelativePort ),
                                 dir.filePath( QStringLiteral( "RELATIVE.f32" ) ), QString(), QString(),
                                 traceInversionPortExtra( plan, result, QString::fromLatin1( kRelativePort ) ) };
    AlgorithmOutputArtifact wav{ QString::fromLatin1( kWaveletPort ),
                                 dir.filePath( QStringLiteral( "WAVELET.json" ) ), QString(), QString(),
                                 traceInversionPortExtra( plan, result, QString::fromLatin1( kWaveletPort ) ) };
    AlgorithmOutputArtifact qc{ QString::fromLatin1( kQcPort ),
                                dir.filePath( QStringLiteral( "QC.json" ) ), QString(), QString(),
                                traceInversionPortExtra( plan, result, QString::fromLatin1( kQcPort ) ) };

    for( const AlgorithmOutputArtifact *a : { &refl, &rel, &wav, &qc } )
    {
      const QFileInfo fi( a->absolutePath );
      if( !fi.isFile() || linkLike( fi ) || fi.size() <= 0 )
        return fail( QStringLiteral( "trace_inversion_output_incomplete" ), false );
    }

    out.outputs.ok = true;
    out.outputs.artifacts = { refl, rel, wav, qc };
    out.summary = QJsonObject::fromVariantMap( result.summary );
    out.ok = true;
    out.code = QStringLiteral( "ok" );
    return out;
  };
}

OperationInputValidator snapshotValidator()
{
  return []( const OperationWorkContext &context ) {
    TraceInversionPlan plan;
    const QString code = planFromJson( context.frozenPlan, &plan );
    if( !code.isEmpty() )
      return code;
    return verifyTraceInversionSnapshot( context.projectDir, plan );
  };
}

CapabilityPreparation inheritPrepared( const TraceInversionProviders &providers, const ExecuteRequest &request,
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

  TraceInversionPlan plan;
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
    const QString snapError = verifyTraceInversionSnapshot( projectDir, plan );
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

CapabilityPreparation capture( const TraceInversionProviders &providers, const ExecuteRequest &request,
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
    return fail( QStringLiteral( "trace_inversion_scope_required" ) );

  InversionRequest decoded;
  QString code = decodeInversionRequest( requestArguments( request ), &decoded );
  if( !code.isEmpty() )
    return fail( code );
  if( decoded.phase == QLatin1String( kPhaseCompute ) && !decoded.hasInputRef )
    return inheritPrepared( providers, request, intent, decoded.sourceOperationId, error );
  if( decoded.phase == QLatin1String( kPhasePublish ) )
    return fail( QStringLiteral( "source_operation_mismatch" ) );

  if( !providers.alive || !providers.alive() )
    return fail( QStringLiteral( "stale_session" ) );
  DataCatalog *catalog = providers.catalog ? providers.catalog() : nullptr;
  if( !catalog || !catalog->isOpen() )
    return fail( QStringLiteral( "document_unavailable" ) );

  document::SourceRecord source;
  QString modelDirectory, surveyName;
  code = resolveSeismicSource( decoded, request.documentId, catalog, providers, &source, &modelDirectory,
                               &surveyName );
  if( !code.isEmpty() )
    return fail( code );

  TraceInversionPlan plan;
  code = finalizeInversionPlan( decoded, &plan );
  if( !code.isEmpty() )
    return fail( code );
  if( !surveyName.isEmpty() )
    plan.inputRef.surveyName = surveyName;

  CapabilityPreparation preparation;
  preparation.worker = [plan, modelDirectory, projectDir = request.projectDir, source, intent,
                        scope = request.callerScope, requestId = request.clientRequestId,
                        phase = decoded.phase]( const std::function<bool()> &cancelled,
                                                QString *workerError ) mutable -> FrozenOperation {
    const auto failWorker = [workerError]( const QString &val ) {
      if( workerError )
        *workerError = val;
      return FrozenOperation{};
    };
    const QString matError =
        materializeTraceInversionPlan( modelDirectory, projectDir, source, &plan, ledgerCallbacks(), cancelled );
    if( !matError.isEmpty() )
      return failWorker( matError );

    FrozenOperation op;
    op.capabilityId = QLatin1String( kCapabilityId );
    op.contractVersion = kContractVersion;
    op.implementationVersion = outputSpec().implementationVersion;
    op.callerScope = scope;
    op.clientRequestId = requestId;
    op.intent = intent;
    op.frozenPlan = plan.toJson();
    op.phase = phase;
    op.outputSpec = outputSpec();
    if( !op.outputSpec.complete )
      return failWorker( QStringLiteral( "algorithm_not_available" ) );
    op.outputPorts = outputPorts();
    op.parentVersionIds = parentVersionIds( plan );
    for( const QString &portId : op.outputPorts )
      op.targetNames.insert( portId, displayName( plan, portId ) );
    if( phase == QLatin1String( kPhaseCompute ) )
    {
      op.worker = kernelWorker();
      op.inputValidator = snapshotValidator();
    }
    if( workerError )
      workerError->clear();
    return op;
  };
  preparation.validate = [providers, plan]() {
    if( !providers.alive || !providers.alive() )
      return QStringLiteral( "stale_session" );
    DataCatalog *cat = providers.catalog ? providers.catalog() : nullptr;
    if( !cat || !cat->isOpen() )
      return QStringLiteral( "document_unavailable" );
    const QString parentErr = checkParentVersion( cat, plan );
    if( !parentErr.isEmpty() )
      return parentErr;
    const CatalogEntity survey = cat->storedEntityById( plan.inputRef.surveyEntityId );
    if( survey.id != plan.inputRef.surveyEntityId ||
        survey.extra.value( QStringLiteral( "areaModelVolumeId" ) ).toLongLong() != plan.inputRef.volume.id ||
        survey.extra.value( QStringLiteral( "areaModelGeneration" ) ).toString() != plan.inputRef.modelGeneration )
      return QStringLiteral( "survey_model_mapping_mismatch" );
    return QString();
  };
  if( error )
    error->clear();
  return preparation;
}

} // namespace

CapabilityExecutionAdapter traceRelativeInversionExecutionAdapter( const TraceInversionProviders &providers )
{
  CapabilityExecutionAdapter adapter;
  adapter.intent = []( const ExecuteRequest &request ) {
    return normalizedInversionIntent( paleo::capability::capabilityIntent( request ), request.inputs,
                                      request.parameters, request.bindingMode );
  };
  adapter.capture = [providers]( const ExecuteRequest &request, const QJsonObject &intent, QString *error ) {
    return capture( providers, request, intent, error );
  };
  adapter.validateFrozen = [providers]( const OperationLog::Record &record ) {
    if( record.capabilityId != QLatin1String( kCapabilityId ) )
      return QString();
    TraceInversionPlan plan;
    const QString code = planFromRecord( record, &plan );
    if( !code.isEmpty() )
      return code;
    if( !providers.alive || !providers.alive() )
      return QStringLiteral( "stale_session" );
    DataCatalog *catalog = providers.catalog ? providers.catalog() : nullptr;
    if( catalog && catalog->isOpen() )
      return checkParentVersion( catalog, plan );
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
        *error = QStringLiteral( "trace_inversion_operation_phase_unsupported" );
      return {};
    }
    TraceInversionPlan plan;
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
    TraceInversionPlan plan;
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

TraceInversionRecordAccess lookupTraceInversionRecord( const QString &operationDir, const QString &projectDir,
                                                      const QString &documentId, const QString &callerScope,
                                                      const QString &operationId )
{
  TraceInversionRecordAccess out;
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

TraceInversionPriorPublication priorTraceInversionPublication( const QString &operationDir, const QString &projectDir,
                                                              const QString &documentId, const QString &callerScope,
                                                              const QString &sourceOperationId,
                                                              const QString &clientRequestId )
{
  TraceInversionPriorPublication out;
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

QJsonObject traceInversionToolResponse( QJsonObject payload, const ExecuteResult &result,
                                        const QString &operationDir, const QString &projectDir,
                                        const QString &documentId, const QString &callerScope )
{
  if( result.operationId.isEmpty() || projectDir.isEmpty() || operationDir.isEmpty() || documentId.isEmpty() ||
      callerScope.isEmpty() )
    return payload;
  const TraceInversionRecordAccess access =
      lookupTraceInversionRecord( operationDir, projectDir, documentId, callerScope, result.operationId );
  if( !access.ok )
    return payload;
  TraceInversionPlan plan;
  QString code;
  if( !TraceInversionPlan::fromJson( access.record.frozenRequest.value( QStringLiteral( "plan" ) ).toObject(),
                                     &plan, &code ) )
    return payload;
  payload.insert( QStringLiteral( "frozen" ), traceInversionPlanFacts( plan ) );
  return QJsonDocument::fromJson( paleo::capability::boundToolResponse( payload ) ).object();
}

} // namespace paleo::trace_inversion_atom

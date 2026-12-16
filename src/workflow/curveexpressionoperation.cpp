// 层：功能
// workflow/curveexpressionoperation.cpp — 见 curveexpressionoperation.h。
#include "curveexpressionoperation.h"
#include "../catalog/datacatalog.h"

#include "capabilitysourcepublication.h"
#include "../catalog/datacatalog_api.h"
#include "io/areamodel.h"
#include "services/algorithmspec.h"
#include "services/querywellprojection.h"

#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>

namespace paleo::curve_expr_atom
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
  return { QString::fromLatin1( kOutputPort ), QString::fromLatin1( kRowsPort ),
           QString::fromLatin1( kQcPort ) };
}

AlgorithmSpec outputSpec()
{
  return AlgorithmSpecRegistry::specAtVersion( QLatin1String( kAlgorithmId ),
                                               kAlgorithmContractVersion );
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

// 真实父版本：只含轴与实际使用的变量来源，按身份去重排序。
QStringList parentVersionIds( const CurveExpressionPlan &plan )
{
  QStringList parents{ plan.axis.window.ref.sourceVersionId };
  for( const FrozenVariablePlan &v : plan.variables )
    parents.append( v.window.ref.sourceVersionId );
  parents.removeAll( QString() );
  parents.sort();
  parents.removeDuplicates();
  return parents;
}

QString displayName( const CurveExpressionPlan &plan, const QString &portId )
{
  const QString well = plan.wellName.simplified().left( 48 );
  QString name = QStringLiteral( "curve_expression %1 (%2)" ).arg( plan.outputMnemonic, well );
  if( plan.axis.axisResolved )
    name += QStringLiteral( " %1-%2 m" )
                .arg( QString::number( plan.axis.mdFirstM, 'g', 10 ),
                      QString::number( plan.axis.mdLastM, 'g', 10 ) );
  if( portId != QLatin1String( kOutputPort ) )
    name += QLatin1Char( ' ' ) + portId;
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

QString planFromJson( const QJsonObject &json, CurveExpressionPlan *plan )
{
  *plan = CurveExpressionPlan{};
  QString code;
  if( !CurveExpressionPlan::fromJson( json, plan, &code ) )
    return code.isEmpty() ? QStringLiteral( "curve_expression_invalid_plan" ) : code;
  return validateCurveExpressionPlan( *plan, true );
}

QString planFromRecord( const OperationLog::Record &record, CurveExpressionPlan *plan )
{
  const QString code = planFromJson( record.frozenRequest.value( QStringLiteral( "plan" ) ).toObject(), plan );
  if( !code.isEmpty() )
    return code;
  const AlgorithmSpec spec = outputSpec();
  QStringList parents, ports;
  for( const auto &p : record.stagePlan.value( QStringLiteral( "parents" ) ).toArray() )
    parents.append( p.toString() );
  for( const auto &t : record.stagePlan.value( QStringLiteral( "targets" ) ).toArray() )
    ports.append( t.toObject().value( QStringLiteral( "portId" ) ).toString() );
  parents.sort();
  QStringList expectedParents = parentVersionIds( *plan );
  expectedParents.sort();
  QStringList expectedPorts = outputPorts();
  ports.sort();
  expectedPorts.sort();
  if( record.contractVersion != kContractVersion || !spec.complete ||
      spec.implementationVersion != record.implementationVersion || parents != expectedParents ||
      ports != expectedPorts )
    return QStringLiteral( "curve_expression_invalid_plan" );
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

QString checkSourceRef( const paleo::petrophys_atom::InputRef &ref, const document::WellRef &well,
                        const QString &documentId, const QString &root, DataCatalog *catalog,
                        const CurveExpressionProviders &providers )
{
  if( ref.source.documentId != documentId )
    return QStringLiteral( "well_ref_scope_mismatch" );
  const CatalogVersion version = catalog->versionById( ref.sourceVersionId );
  if( version.id != ref.sourceVersionId )
    return QStringLiteral( "input_version_missing" );
  const QString fingerprint = document::SourceFingerprint::fromStored( version.sha256 ).stored();
  if( fingerprint != ref.source.fileRevisionId )
    return QStringLiteral( "curve_expression_source_changed" );
  if( !providers.sourceResolver )
    return QStringLiteral( "curve_expression_source_resolver_unavailable" );
  document::SourceRecord src;
  try
  {
    src = providers.sourceResolver( ref.source );
  }
  catch( ... )
  {
    return QStringLiteral( "curve_expression_source_unavailable" );
  }
  if( src.ref != ref.source || src.fingerprint.stored() != ref.source.fileRevisionId ||
      src.versionId != ref.sourceVersionId || ( !src.assetId.isEmpty() && src.assetId != version.assetId ) ||
      !samePath( QFileInfo( src.modelDirectory ).canonicalFilePath(), root ) )
    return QStringLiteral( "curve_expression_source_mapping_unavailable" );
  if( !ref.wellboreKey.isEmpty() )
  {
    if( !paleo::query::currentWellboreMapping( *catalog, well ) )
      return QStringLiteral( "wellbore_mapping_unconfirmed" );
    if( !paleo::query::currentWellboreLas( *catalog, well, version, ref.source.sourceId ) )
      return QStringLiteral( "wellbore_source_unconfirmed" );
  }
  return {};
}

QString resolveSources( const CurveExpressionRequest &request, DataCatalog *catalog,
                        const CurveExpressionProviders &providers, QString *modelDirectory,
                        QString *wellName )
{
  const CatalogEntity entity = catalog->storedEntityById( request.well.catalogEntityId );
  const QString mapping = entity.extra.value( QStringLiteral( "areaModelWellId" ) ).toString();
  bool mapped = false;
  const qlonglong mappedId = mapping.toLongLong( &mapped );
  if( entity.id != request.well.catalogEntityId || entity.entityType != QLatin1String( "well" ) ||
      !mapped || QString::number( mappedId ) != mapping || mappedId != request.well.modelWellId )
    return QStringLiteral( "well_model_mapping_mismatch" );

  const QString root = modelRoot( catalog->projectDir() );
  if( root.isEmpty() )
    return QStringLiteral( "curve_expression_model_unavailable" );

  const QString axisErr = checkSourceRef( request.axis.ref, request.well, request.well.documentId,
                                          root, catalog, providers );
  if( !axisErr.isEmpty() )
    return axisErr;

  for( const VariableBindingSpec &var : request.variables )
  {
    const QString varErr = checkSourceRef( var.window.ref, request.well, request.well.documentId,
                                           root, catalog, providers );
    if( !varErr.isEmpty() )
      return varErr;
  }

  *modelDirectory = root;
  *wellName = entity.name;
  return {};
}

QString checkParents( DataCatalog *catalog, const CurveExpressionPlan &plan )
{
  auto checkRef = [catalog]( const paleo::petrophys_atom::InputRef &ref ) -> QString {
    const CatalogVersion version = catalog->versionById( ref.sourceVersionId );
    if( version.id != ref.sourceVersionId )
      return QStringLiteral( "input_version_missing" );
    if( document::SourceFingerprint::fromStored( version.sha256 ).stored() != ref.source.fileRevisionId )
      return QStringLiteral( "curve_expression_source_changed" );
    return {};
  };
  if( const QString err = checkRef( plan.axis.window.ref ); !err.isEmpty() )
    return err;
  for( const FrozenVariablePlan &v : plan.variables )
    if( const QString err = checkRef( v.window.ref ); !err.isEmpty() )
      return err;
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
    CurveExpressionPlan plan;
    QString code = planFromJson( context.frozenPlan, &plan );
    if( !code.isEmpty() )
      return fail( code, cancelled );
    FrozenExpressionSnapshot snapshot;
    code = readCurveExpressionSnapshot( context.projectDir, plan, &snapshot );
    if( !code.isEmpty() )
      return fail( code, context.cancelled && context.cancelled() );
    ComputeResult result;
    code = computeCurveExpression( plan, snapshot, context.privateDir, context.operationId,
                                   ledgerCallbacks(), context.cancelled, &result );
    if( !code.isEmpty() )
      return fail( code, context.cancelled && context.cancelled() );

    AlgorithmOutputArtifact las;
    las.portId = QString::fromLatin1( kOutputPort );
    las.absolutePath = result.lasPath;
    las.extra = curveExpressionPortExtra( plan, result, las.portId );

    AlgorithmOutputArtifact rows;
    rows.portId = QString::fromLatin1( kRowsPort );
    rows.absolutePath = result.rowsPath;
    rows.extra = curveExpressionPortExtra( plan, result, rows.portId );

    AlgorithmOutputArtifact qc;
    qc.portId = QString::fromLatin1( kQcPort );
    qc.absolutePath = result.qcPath;
    qc.extra = curveExpressionPortExtra( plan, result, qc.portId );

    for( const AlgorithmOutputArtifact *artifact : { &las, &rows, &qc } )
    {
      const QFileInfo file( artifact->absolutePath );
      if( !file.isFile() || linkLike( file ) || file.size() <= 0 )
        return fail( QStringLiteral( "curve_expression_output_incomplete" ), false );
    }
    out.outputs.ok = true;
    out.outputs.artifacts = { las, rows, qc };
    out.summary = QJsonObject::fromVariantMap( result.summary );
    out.ok = true;
    out.code = QStringLiteral( "ok" );
    return out;
  };
}

OperationInputValidator snapshotValidator()
{
  return []( const OperationWorkContext &context ) {
    CurveExpressionPlan plan;
    const QString code = planFromJson( context.frozenPlan, &plan );
    if( !code.isEmpty() )
      return code;
    return verifyCurveExpressionSnapshot( context.projectDir, plan );
  };
}

CapabilityPreparation inheritPrepared( const CurveExpressionProviders &providers,
                                       const ExecuteRequest &request, const QJsonObject &intent,
                                       const QString &sourceId, QString *error )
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
  CurveExpressionPlan plan;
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
    const auto failW = [workerError]( const QString &c ) {
      if( workerError )
        *workerError = c;
      return FrozenOperation{};
    };
    if( cancelled && cancelled() )
      return failW( QStringLiteral( "cancelled" ) );
    const QString err = verifyCurveExpressionSnapshot( projectDir, plan );
    if( !err.isEmpty() )
      return failW( err );
    if( workerError )
      workerError->clear();
    return op;
  };
  preparation.validate = [providers, sourceId, documentId = request.documentId,
                          scope = request.callerScope, operationDir = request.operationDir,
                          projectDir = request.projectDir]() {
    if( !providers.alive || !providers.alive() )
      return QStringLiteral( "stale_session" );
    OperationLog l( operationDir, projectDir, {} );
    const auto f = l.lookupRecordById( sourceId );
    if( f.code != QLatin1String( "found" ) || f.record.documentId != documentId ||
        f.record.callerScope != scope || f.record.execution != QLatin1String( "prepared" ) ||
        f.record.cancelRequested )
      return QStringLiteral( "source_operation_mismatch" );
    return QString();
  };
  if( error )
    error->clear();
  return preparation;
}

CapabilityPreparation capture( const CurveExpressionProviders &providers,
                               const ExecuteRequest &request, const QJsonObject &intent,
                               QString *error )
{
  const auto fail = [error]( const QString &code ) {
    if( error )
      *error = code;
    return CapabilityPreparation{};
  };
  if( request.capabilityId != QLatin1String( kCapabilityId ) ||
      request.contractVersion != kContractVersion )
    return fail( QStringLiteral( "execution_adapter_unavailable" ) );
  if( request.documentId.isEmpty() || request.callerScope.isEmpty() ||
      request.clientRequestId.isEmpty() || request.projectDir.isEmpty() )
    return fail( QStringLiteral( "curve_expression_scope_required" ) );

  CurveExpressionRequest decoded;
  CompileFailure diag;
  QString code = decodeCurveExpressionRequest( requestArguments( request ), &decoded, &diag );
  if( !code.isEmpty() )
    return fail( code );

  if( decoded.phase == QLatin1String( kPhaseCompute ) )
    return inheritPrepared( providers, request, intent, decoded.sourceOperationId, error );
  if( decoded.phase == QLatin1String( kPhasePublish ) )
    return fail( QStringLiteral( "source_operation_mismatch" ) );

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

  CurveExpressionPlan plan;
  code = finalizeCurveExpressionPlan( decoded, &plan, &diag );
  if( !code.isEmpty() )
    return fail( code );
  plan.wellName = wellName;
  code = validateCurveExpressionPlan( plan, false );
  if( !code.isEmpty() )
    return fail( code );

  CapabilityPreparation preparation;
  preparation.worker = [plan, modelDirectory, projectDir = request.projectDir, intent,
                        scope = request.callerScope, requestId = request.clientRequestId](
                           const std::function<bool()> &cancelled,
                           QString *workerError ) mutable -> FrozenOperation {
    const auto failW = [workerError]( const QString &c ) {
      if( workerError )
        *workerError = c;
      return FrozenOperation{};
    };
    const QString err =
        materializeCurveExpressionPlan( modelDirectory, projectDir, &plan, ledgerCallbacks(), cancelled );
    if( !err.isEmpty() )
      return failW( err );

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
      return failW( QStringLiteral( "algorithm_not_available" ) );
    op.outputPorts = outputPorts();
    op.parentVersionIds = parentVersionIds( plan );
    for( const QString &portId : op.outputPorts )
      op.targetNames.insert( portId, displayName( plan, portId ) );
    if( workerError )
      workerError->clear();
    return op;
  };
  preparation.validate = [providers, parents = parentVersionIds( plan ),
                          entity = decoded.well.catalogEntityId,
                          mappedId = decoded.well.modelWellId]() {
    if( !providers.alive || !providers.alive() )
      return QStringLiteral( "stale_session" );
    DataCatalog *cat = providers.catalog ? providers.catalog() : nullptr;
    if( !cat || !cat->isOpen() )
      return QStringLiteral( "document_unavailable" );
    for( const QString &id : parents )
      if( cat->versionById( id ).id != id )
        return QStringLiteral( "input_version_missing" );
    const CatalogEntity live = cat->storedEntityById( entity );
    if( live.id != entity || live.extra.value( QStringLiteral( "areaModelWellId" ) ).toLongLong() != mappedId )
      return QStringLiteral( "well_mapping_changed" );
    return QString();
  };
  if( error )
    error->clear();
  return preparation;
}

} // namespace

CapabilityExecutionAdapter curveExpressionExecutionAdapter( const CurveExpressionProviders &providers )
{
  CapabilityExecutionAdapter adapter;
  adapter.intent = []( const ExecuteRequest &request ) {
    QJsonObject intent = paleo::capability::capabilityIntent( request );
    if( intent.value( QStringLiteral( "bindingMode" ) ).toString().isEmpty() )
      intent.insert( QStringLiteral( "bindingMode" ), QStringLiteral( "pinned-value" ) );
    if( request.publishIntent == QLatin1String( kPhasePrepare ) )
    {
      QJsonObject inputs = intent.value( QStringLiteral( "inputs" ) ).toObject();
      if( !inputs.contains( QStringLiteral( "variables" ) ) )
      {
        inputs.insert( QStringLiteral( "variables" ), QJsonArray{} );
        intent.insert( QStringLiteral( "inputs" ), inputs );
      }
    }
    return intent;
  };
  adapter.capture = [providers]( const ExecuteRequest &request, const QJsonObject &intent,
                                 QString *error ) {
    return capture( providers, request, intent, error );
  };
  adapter.validateFrozen = [providers]( const OperationLog::Record &record ) {
    if( record.capabilityId != QLatin1String( kCapabilityId ) )
      return QString();
    CurveExpressionPlan plan;
    const QString code = planFromRecord( record, &plan );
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
    if( record.frozenRequest.value( QStringLiteral( "phase" ) ).toString() != QLatin1String( kPhaseCompute ) )
    {
      if( error )
        *error = QStringLiteral( "curve_expression_operation_phase_unsupported" );
      return {};
    }
    CurveExpressionPlan plan;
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
  adapter.restoreInputValidator = []( const OperationLog::Record &record,
                                      QString *error ) -> OperationInputValidator {
    if( record.capabilityId != QLatin1String( kCapabilityId ) )
    {
      if( error )
        error->clear();
      return {};
    }
    CurveExpressionPlan plan;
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

CurveExpressionRecordAccess lookupCurveExpressionRecord( const QString &operationDir,
                                                         const QString &projectDir,
                                                         const QString &documentId,
                                                         const QString &callerScope,
                                                         const QString &operationId )
{
  CurveExpressionRecordAccess out;
  const auto fail = [&out]( const QString &code ) {
    out.ok = false;
    out.code = code;
    out.record = {};
    return out;
  };
  if( operationDir.isEmpty() || projectDir.isEmpty() || documentId.isEmpty() ||
      callerScope.isEmpty() || !paleo::petrophys_atom::isOpaqueId( operationId ) )
    return fail( QStringLiteral( "operation_not_found" ) );
  OperationLog log( operationDir, projectDir, {} );
  const OperationLog::RecordLookup found = log.lookupRecordById( operationId );
  if( found.code != QLatin1String( "found" ) )
    return fail( QStringLiteral( "operation_not_found" ) );
  const OperationLog::Record &record = found.record;
  if( record.schemaVersion != 2 || record.documentId != documentId ||
      record.callerScope != callerScope || record.capabilityId != QLatin1String( kCapabilityId ) ||
      record.contractVersion != kContractVersion )
    return fail( QStringLiteral( "operation_not_found" ) );
  out.ok = true;
  out.code = QStringLiteral( "ok" );
  out.record = record;
  return out;
}

CurveExpressionPriorPublication priorCurveExpressionPublication( const QString &operationDir,
                                                                 const QString &projectDir,
                                                                 const QString &documentId,
                                                                 const QString &callerScope,
                                                                 const QString &sourceOperationId,
                                                                 const QString &clientRequestId )
{
  CurveExpressionPriorPublication out;
  if( operationDir.isEmpty() || projectDir.isEmpty() || documentId.isEmpty() ||
      callerScope.isEmpty() || clientRequestId.isEmpty() ||
      !paleo::petrophys_atom::isOpaqueId( sourceOperationId ) )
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

QJsonObject curveExpressionToolResponse( QJsonObject payload, const ExecuteResult &result,
                                         const QString &operationDir, const QString &projectDir,
                                         const QString &documentId, const QString &callerScope )
{
  if( result.operationId.isEmpty() || projectDir.isEmpty() || operationDir.isEmpty() ||
      documentId.isEmpty() || callerScope.isEmpty() )
    return payload;
  const CurveExpressionRecordAccess access =
      lookupCurveExpressionRecord( operationDir, projectDir, documentId, callerScope, result.operationId );
  if( !access.ok )
    return payload;
  CurveExpressionPlan plan;
  QString code;
  if( !CurveExpressionPlan::fromJson( access.record.frozenRequest.value( QStringLiteral( "plan" ) ).toObject(),
                                      &plan, &code ) )
    return payload;
  payload.insert( QStringLiteral( "frozen" ), curveExpressionPlanFacts( plan ) );
  return QJsonDocument::fromJson( paleo::capability::boundToolResponse( payload ) ).object();
}

} // namespace paleo::curve_expr_atom

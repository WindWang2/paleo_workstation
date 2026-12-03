// 层：数据
// services/wellclustercontract.cpp — M1 引用解析、两工具严格请求解码与预算守卫。
#include "wellclustercontract.h"
#include "algorithmcontract.h"
#include "domain/wellnumeric.h"
#include "wellcluster_internal.h"

#include <QJsonArray>
#include <QSet>

#include <cmath>
#include <limits>
#include <optional>

namespace paleo::well_cluster
{
namespace
{

const QSet<QString> &forbiddenAuthorityKeys()
{
  static const QSet<QString> keys{
      QStringLiteral( "approved" ),         QStringLiteral( "actor" ),
      QStringLiteral( "scope" ),            QStringLiteral( "caller" ),
      QStringLiteral( "caller_scope" ),     QStringLiteral( "path" ),
      QStringLiteral( "file_path" ),        QStringLiteral( "filePath" ),
      QStringLiteral( "output_path" ),      QStringLiteral( "snapshot_path" ),
      QStringLiteral( "model_path" ),       QStringLiteral( "model_json" ),
      QStringLiteral( "centers" ),          QStringLiteral( "mean" ),
      QStringLiteral( "sd" ),               QStringLiteral( "variances" ),
      QStringLiteral( "weights" ),          QStringLiteral( "host" ),
      QStringLiteral( "sql" ),              QStringLiteral( "handler" ),
      QStringLiteral( "provider" ),         QStringLiteral( "epoch" ),
      QStringLiteral( "document_id" ),      QStringLiteral( "parent_version_ids" ),
      QStringLiteral( "drop_output_port" ), QStringLiteral( "grid_wkt" ),
      QStringLiteral( "frozen_head" ) };
  return keys;
}

bool hasForbiddenAuthorityKey( const QJsonObject &object )
{
  for( auto it = object.constBegin(); it != object.constEnd(); ++it )
    if( forbiddenAuthorityKeys().contains( it.key() ) )
      return true;
  return false;
}

bool unknownWord( const QString &text )
{
  static const QSet<QString> words{ QStringLiteral( "unknown" ), QStringLiteral( "unspecified" ),
                                    QStringLiteral( "undefined" ), QStringLiteral( "?" ),
                                    QStringLiteral( "n/a" ), QStringLiteral( "na" ) };
  const QString trimmed = text.trimmed().toCaseFolded();
  return trimmed.isEmpty() || words.contains( trimmed );
}

bool exactKeys( const QJsonObject &object, const QSet<QString> &allowed, const QSet<QString> &optional = {} )
{
  for( auto it = object.constBegin(); it != object.constEnd(); ++it )
    if( !allowed.contains( it.key() ) && !optional.contains( it.key() ) )
      return false;
  for( const QString &required : allowed )
    if( !object.contains( required ) )
      return false;
  return true;
}

QString decodeFitParameters( const QJsonValue &paramsValue, FitParameters *fit )
{
  FitParameters out;
  if( !paramsValue.isUndefined() )
  {
    if( !paramsValue.isObject() )
      return QStringLiteral( "invalid_request_shape" );
    const QJsonObject raw = paramsValue.toObject();
    if( hasForbiddenAuthorityKey( raw ) )
      return QStringLiteral( "untrusted_authority" );
    static const QSet<QString> allowed{ QString::fromLatin1( key::kMethod ), QString::fromLatin1( key::kK ),
                                        QString::fromLatin1( key::kSeed ),
                                        QString::fromLatin1( key::kMaxIterations ) };
    for( auto it = raw.constBegin(); it != raw.constEnd(); ++it )
    {
      if( !allowed.contains( it.key() ) )
        return QStringLiteral( "cluster_param_unknown" );
      if( it.key() == QLatin1String( key::kMethod ) )
      {
        const QString method = it.value().toString();
        if( method != QLatin1String( kMethodKMeans ) && method != QLatin1String( kMethodDiagGmm ) )
          return QStringLiteral( "cluster_method_unsupported" );
        out.method = method;
      }
      else if( it.key() == QLatin1String( key::kSeed ) )
      {
        if( !it.value().isString() || !detail::parseUint64Decimal( it.value().toString(), &out.seed ) )
          return QStringLiteral( "cluster_seed_invalid" );
      }
      else if( !detail::strictInt( it.value(), std::numeric_limits<int>::min(), std::numeric_limits<int>::max(), nullptr ) )
        return QStringLiteral( "cluster_param_invalid" );
    }
    // 非整数 → cluster_param_invalid；整数但越界 → 明确的范围码。
    int k = kDefaultK, iterations = kDefaultIterations;
    if( raw.contains( QLatin1String( key::kK ) ) &&
        !detail::strictInt( raw.value( QLatin1String( key::kK ) ), std::numeric_limits<int>::min(),
                            std::numeric_limits<int>::max(), &k ) )
      return QStringLiteral( "cluster_param_invalid" );
    if( raw.contains( QLatin1String( key::kMaxIterations ) ) &&
        !detail::strictInt( raw.value( QLatin1String( key::kMaxIterations ) ), std::numeric_limits<int>::min(),
                            std::numeric_limits<int>::max(), &iterations ) )
      return QStringLiteral( "cluster_param_invalid" );
    if( k < kMinK || k > kMaxK )
      return QStringLiteral( "cluster_k_out_of_range" );
    if( iterations < kMinIterations || iterations > kMaxIterations )
      return QStringLiteral( "cluster_iterations_out_of_range" );
    out.kRequested = k;
    out.maxIterations = iterations;
  }
  // 有效默认值由 AlgorithmSpec 单一真源填充（缺省即冻结的原核默认）。
  QVariantMap user{ { QString::fromLatin1( key::kMethod ), out.method },
                    { QString::fromLatin1( key::kK ), out.kRequested },
                    { QString::fromLatin1( key::kSeed ), detail::uint64Decimal( out.seed ) },
                    { QString::fromLatin1( key::kMaxIterations ), out.maxIterations } };
  const ValidatedParams validated = validateAndFillParams( QLatin1String( kAlgorithmId ), kAlgorithmContractVersion, user );
  if( !validated.ok || validated.effective.isEmpty() )
    return QStringLiteral( "cluster_param_invalid" );
  out.effective = validated.effective;
  *fit = out;
  return {};
}

QString decodeFeatures( const QJsonValue &value, const document::WellRef &well, QVector<FeatureSelection> *features )
{
  if( !value.isArray() )
    return QStringLiteral( "invalid_request_shape" );
  const QJsonArray array = value.toArray();
  if( array.size() < kMinFeatures || array.size() > kMaxFeatures )
    return QStringLiteral( "cluster_feature_count_out_of_range" );
  QVector<FeatureSelection> out;
  QSet<qlonglong> curveIds;
  QSet<QString> names;
  for( int index = 0; index < array.size(); ++index )
  {
    if( !array.at( index ).isObject() )
      return QStringLiteral( "invalid_request_shape" );
    const QJsonObject obj = array.at( index ).toObject();
    if( hasForbiddenAuthorityKey( obj ) )
      return QStringLiteral( "untrusted_authority" );
    static const QSet<QString> keys{ QStringLiteral( "slot" ), QStringLiteral( "curve_name" ),
                                     QStringLiteral( "window" ) };
    if( !exactKeys( obj, keys ) )
      return QStringLiteral( "invalid_request_shape" );
    FeatureSelection feature;
    if( !detail::strictInt( obj.value( QStringLiteral( "slot" ) ), 0, kMaxFeatures - 1, &feature.slot ) ||
        feature.slot != index )
      return QStringLiteral( "cluster_slot_invalid" );
    feature.curveName = obj.value( QStringLiteral( "curve_name" ) ).toString();
    if( !isBoundedText( feature.curveName, 64 ) || feature.curveName != feature.curveName.trimmed() ||
        feature.curveName.contains( QChar( 0x20 ) ) )
      return QStringLiteral( "cluster_curve_name_invalid" );
    const QJsonValue windowValue = obj.value( QStringLiteral( "window" ) );
    if( !windowValue.isObject() )
      return QStringLiteral( "invalid_request_shape" );
    const QJsonObject window = windowValue.toObject();
    if( hasForbiddenAuthorityKey( window ) )
      return QStringLiteral( "untrusted_authority" );
    static const QSet<QString> windowKeys{ QStringLiteral( "input_ref" ), QStringLiteral( "first_sample" ),
                                           QStringLiteral( "sample_count" ) };
    if( !exactKeys( window, windowKeys ) )
      return QStringLiteral( "invalid_request_shape" );
    if( !window.value( QStringLiteral( "input_ref" ) ).isObject() )
      return QStringLiteral( "invalid_curve_input" );
    QString code;
    if( !parseCurveInputRef( window.value( QStringLiteral( "input_ref" ) ).toObject(), &feature.window.ref, &code ) )
      return code;
    if( !detail::strictInt( window.value( QStringLiteral( "first_sample" ) ), 0, std::numeric_limits<int>::max(),
                            &feature.window.firstSample ) ||
        !detail::strictInt( window.value( QStringLiteral( "sample_count" ) ), kMinWindowRows, kMaxWindowRows,
                            &feature.window.sampleCount ) )
      return QStringLiteral( "cluster_window_out_of_range" );
    if( qint64( feature.window.firstSample ) > feature.window.ref.totalSamples - qint64( feature.window.sampleCount ) )
      return QStringLiteral( "cluster_window_out_of_range" );
    if( feature.window.ref.source.documentId != well.documentId || feature.window.ref.wellId != well.modelWellId )
      return QStringLiteral( "cluster_well_mismatch" );
    if( curveIds.contains( feature.window.ref.curveId ) || names.contains( feature.curveName ) )
      return QStringLiteral( "cluster_duplicate_curve" );
    curveIds.insert( feature.window.ref.curveId );
    names.insert( feature.curveName );
    out.append( feature );
  }
  *features = out;
  return {};
}

} // namespace

bool BudgetGuard::reserve( qint64 bytes, qint64 hardCeiling )
{
  releaseNow();
  if( bytes <= 0 || hardCeiling <= 0 || bytes > hardCeiling )
    return false;
  if( callbacks.limit && callbacks.limit() < bytes )
    return false;
  if( callbacks.tryReserve && !callbacks.tryReserve( bytes ) )
    return false;
  reservedBytes = bytes;
  active = true;
  return true;
}

void BudgetGuard::releaseNow()
{
  if( !active )
    return;
  if( callbacks.release && reservedBytes > 0 )
    callbacks.release( reservedBytes );
  reservedBytes = 0;
  active = false;
}

bool isBoundedText( const QString &text, int maximum )
{
  const QString trimmed = text.trimmed();
  return !trimmed.isEmpty() && trimmed.size() <= maximum && !text.contains( QChar( 0 ) );
}

bool isDecimalId( const QString &text, qlonglong *value, bool allowZero )
{
  if( text.isEmpty() || text.size() > 24 )
    return false;
  for( const QChar c : text )
    if( c < QLatin1Char( '0' ) || c > QLatin1Char( '9' ) )
      return false;
  if( text.size() > 1 && text.startsWith( QLatin1Char( '0' ) ) )
    return false;
  bool ok = false;
  const qlonglong parsed = text.toLongLong( &ok );
  if( !ok || ( allowZero ? parsed < 0 : parsed <= 0 ) )
    return false;
  if( value )
    *value = parsed;
  return true;
}

bool isOpaqueId( const QString &text )
{
  if( text.isEmpty() || text.size() > 128 )
    return false;
  for( const QChar c : text )
  {
    const bool ok = ( c >= QLatin1Char( 'a' ) && c <= QLatin1Char( 'z' ) ) ||
                    ( c >= QLatin1Char( 'A' ) && c <= QLatin1Char( 'Z' ) ) ||
                    ( c >= QLatin1Char( '0' ) && c <= QLatin1Char( '9' ) ) || c == QLatin1Char( '-' ) ||
                    c == QLatin1Char( '_' ) || c == QLatin1Char( ':' ) || c == QLatin1Char( '.' );
    if( !ok )
      return false;
  }
  return true;
}

bool parseCurveInputRef( const QJsonObject &json, CurveInputRef *out, QString *code )
{
  const auto fail = [code]( const QString &c ) {
    if( code )
      *code = c;
    return false;
  };
  if( hasForbiddenAuthorityKey( json ) )
    return fail( QStringLiteral( "untrusted_authority" ) );
  // 嵌套 source_ref 同样严格：精确四键且不含越权键（document::sourceRefFromJson 本身忽略未知键）。
  if( !json.value( QStringLiteral( "source_ref" ) ).isObject() )
    return fail( QStringLiteral( "invalid_curve_input" ) );
  const QJsonObject sourceRefJson = json.value( QStringLiteral( "source_ref" ) ).toObject();
  static const QSet<QString> sourceRefKeys{ QStringLiteral( "documentId" ), QStringLiteral( "modelStoreId" ),
                                            QStringLiteral( "sourceId" ), QStringLiteral( "fileRevisionId" ) };
  if( hasForbiddenAuthorityKey( sourceRefJson ) )
    return fail( QStringLiteral( "untrusted_authority" ) );
  if( sourceRefJson.size() != sourceRefKeys.size() )
    return fail( QStringLiteral( "invalid_curve_input" ) );
  for( auto it = sourceRefJson.constBegin(); it != sourceRefJson.constEnd(); ++it )
    if( !sourceRefKeys.contains( it.key() ) )
      return fail( QStringLiteral( "invalid_curve_input" ) );
  static const QSet<QString> requiredKeys{
      QStringLiteral( "source_ref" ),   QStringLiteral( "source_version_id" ),
      QStringLiteral( "well_id" ),      QStringLiteral( "log_set_id" ),
      QStringLiteral( "curve_id" ),     QStringLiteral( "unit" ),
      QStringLiteral( "depth_type" ),   QStringLiteral( "depth_unit" ),
      QStringLiteral( "depth_reference" ), QStringLiteral( "total_samples" ) };
  for( const QString &k : requiredKeys )
    if( !json.contains( k ) )
      return fail( QStringLiteral( "invalid_curve_input" ) );
  for( auto it = json.constBegin(); it != json.constEnd(); ++it )
    if( !requiredKeys.contains( it.key() ) && it.key() != QLatin1String( "wellbore_key" ) )
      return fail( QStringLiteral( "invalid_curve_input" ) );

  CurveInputRef ref;
  if( !document::sourceRefFromJson( sourceRefJson, ref.source ) || ref.source.modelStoreId != QLatin1String( "area-model" ) )
    return fail( QStringLiteral( "invalid_curve_input" ) );
  ref.sourceVersionId = json.value( QStringLiteral( "source_version_id" ) ).toString();
  if( !isOpaqueId( ref.sourceVersionId ) )
    return fail( QStringLiteral( "invalid_curve_input" ) );
  if( !isDecimalId( json.value( QStringLiteral( "well_id" ) ).toString(), &ref.wellId ) ||
      !isDecimalId( json.value( QStringLiteral( "log_set_id" ) ).toString(), &ref.logSetId ) ||
      !isDecimalId( json.value( QStringLiteral( "curve_id" ) ).toString(), &ref.curveId ) ||
      !isDecimalId( json.value( QStringLiteral( "total_samples" ) ).toString(), &ref.totalSamples, true ) )
    return fail( QStringLiteral( "invalid_curve_input" ) );

  ref.unit = json.value( QStringLiteral( "unit" ) ).toString();
  ref.depthType = json.value( QStringLiteral( "depth_type" ) ).toString();
  ref.depthUnit = json.value( QStringLiteral( "depth_unit" ) ).toString();
  ref.depthReference = json.value( QStringLiteral( "depth_reference" ) ).toString();
  if( !isBoundedText( ref.unit, 32 ) || !isBoundedText( ref.depthType, 16 ) ||
      !isBoundedText( ref.depthUnit, 32 ) || !isBoundedText( ref.depthReference, kMaxTextLength ) )
    return fail( QStringLiteral( "cluster_semantics_required" ) );
  if( ref.depthType != QLatin1String( "MD" ) )
    return fail( QStringLiteral( "cluster_depth_unsupported" ) );
  if( unknownWord( ref.depthReference ) )
    return fail( QStringLiteral( "cluster_depth_reference_required" ) );
  if( unknownWord( ref.unit ) )
    return fail( QStringLiteral( "cluster_unit_required" ) );
  const std::optional<double> scale = wellnumeric::depthScaleToMetres( ref.depthUnit );
  if( !scale || !std::isfinite( *scale ) || !( *scale > 0.0 ) )
    return fail( QStringLiteral( "cluster_depth_unit_unsupported" ) );

  if( json.contains( QStringLiteral( "wellbore_key" ) ) )
  {
    const QJsonValue boreVal = json.value( QStringLiteral( "wellbore_key" ) );
    if( !boreVal.isString() || !document::validWellboreKey( boreVal.toString() ) )
      return fail( QStringLiteral( "invalid_wellbore_key" ) );
    ref.wellboreKey = boreVal.toString();
  }
  *out = ref;
  return true;
}

QJsonObject curveInputRefJson( const CurveInputRef &ref )
{
  QJsonObject out{ { QStringLiteral( "source_ref" ), document::sourceRefJson( ref.source ) },
                   { QStringLiteral( "source_version_id" ), ref.sourceVersionId },
                   { QStringLiteral( "well_id" ), QString::number( ref.wellId ) },
                   { QStringLiteral( "log_set_id" ), QString::number( ref.logSetId ) },
                   { QStringLiteral( "curve_id" ), QString::number( ref.curveId ) },
                   { QStringLiteral( "unit" ), ref.unit },
                   { QStringLiteral( "depth_type" ), ref.depthType },
                   { QStringLiteral( "depth_unit" ), ref.depthUnit },
                   { QStringLiteral( "depth_reference" ), ref.depthReference },
                   { QStringLiteral( "total_samples" ), QString::number( ref.totalSamples ) } };
  if( !ref.wellboreKey.isEmpty() )
    out.insert( QStringLiteral( "wellbore_key" ), ref.wellboreKey );
  return out;
}

bool parseModelRef( const QJsonObject &json, ModelRef *out, QString *code )
{
  const auto fail = [code]( const QString &c ) {
    if( code )
      *code = c;
    return false;
  };
  if( hasForbiddenAuthorityKey( json ) )
    return fail( QStringLiteral( "untrusted_authority" ) );
  static const QSet<QString> keys{ QStringLiteral( "contract_version" ), QStringLiteral( "implementation_version" ),
                                   QStringLiteral( "operation_id" ),    QStringLiteral( "port_id" ),
                                   QStringLiteral( "sha256" ),          QStringLiteral( "byte_size" ) };
  if( !exactKeys( json, keys ) )
    return fail( QStringLiteral( "invalid_model_ref" ) );
  ModelRef ref;
  if( !detail::strictInt( json.value( QStringLiteral( "contract_version" ) ), kContractVersion, kContractVersion,
                          &ref.contractVersion ) )
    return fail( QStringLiteral( "unsupported_version" ) );
  ref.implementationVersion = json.value( QStringLiteral( "implementation_version" ) ).toString();
  if( ref.implementationVersion != QLatin1String( kImplementationVersion ) )
    return fail( QStringLiteral( "unsupported_version" ) );
  ref.operationId = json.value( QStringLiteral( "operation_id" ) ).toString();
  if( !isOpaqueId( ref.operationId ) )
    return fail( QStringLiteral( "invalid_model_ref" ) );
  ref.portId = json.value( QStringLiteral( "port_id" ) ).toString();
  if( ref.portId != QLatin1String( kModelPort ) )
    return fail( QStringLiteral( "invalid_model_ref" ) );
  ref.sha256 = json.value( QStringLiteral( "sha256" ) ).toString();
  if( !json.value( QStringLiteral( "sha256" ) ).isString() || !detail::isHex64( ref.sha256 ) )
    return fail( QStringLiteral( "invalid_model_ref" ) );
  if( !isDecimalId( json.value( QStringLiteral( "byte_size" ) ).toString(), &ref.byteSize ) ||
      ref.byteSize > kMaxModelBytes )
    return fail( QStringLiteral( "invalid_model_ref" ) );
  *out = ref;
  return true;
}

QJsonObject modelRefJson( const ModelRef &ref )
{
  return { { QStringLiteral( "contract_version" ), ref.contractVersion },
           { QStringLiteral( "implementation_version" ), ref.implementationVersion },
           { QStringLiteral( "operation_id" ), ref.operationId },
           { QStringLiteral( "port_id" ), ref.portId },
           { QStringLiteral( "sha256" ), ref.sha256 },
           { QStringLiteral( "byte_size" ), QString::number( ref.byteSize ) } };
}

QString decodeWellClusterRequest( const QJsonObject &arguments, WellClusterRequest *request )
{
  if( hasForbiddenAuthorityKey( arguments ) )
    return QStringLiteral( "untrusted_authority" );
  static const QSet<QString> allowed{
      QStringLiteral( "client_request_id" ), QStringLiteral( "publish_intent" ),
      QStringLiteral( "inputs" ),            QStringLiteral( "parameters" ),
      QStringLiteral( "contract_version" ),  QStringLiteral( "binding_mode" ) };
  for( auto it = arguments.constBegin(); it != arguments.constEnd(); ++it )
    if( !allowed.contains( it.key() ) )
      return QStringLiteral( "invalid_request_shape" );

  if( arguments.contains( QStringLiteral( "contract_version" ) ) )
  {
    int cv = 0;
    if( !detail::strictInt( arguments.value( QStringLiteral( "contract_version" ) ), kContractVersion, kContractVersion, &cv ) )
      return QStringLiteral( "unsupported_version" );
  }
  if( arguments.contains( QStringLiteral( "binding_mode" ) ) )
  {
    if( arguments.value( QStringLiteral( "binding_mode" ) ).toString() != QLatin1String( "pinned-value" ) )
      return QStringLiteral( "unsupported_binding_mode" );
  }
  const QString reqId = arguments.value( QStringLiteral( "client_request_id" ) ).toString();
  if( !isBoundedText( reqId, 128 ) )
    return QStringLiteral( "client_request_id_required" );

  const QString phase = arguments.value( QStringLiteral( "publish_intent" ) ).toString();
  if( phase != QLatin1String( "prepare" ) && phase != QLatin1String( "compute-only" ) &&
      phase != QLatin1String( "publish" ) )
    return QStringLiteral( "unsupported_intent" );

  if( !arguments.value( QStringLiteral( "inputs" ) ).isObject() )
    return QStringLiteral( "invalid_request_shape" );
  const QJsonObject inputs = arguments.value( QStringLiteral( "inputs" ) ).toObject();
  if( hasForbiddenAuthorityKey( inputs ) )
    return QStringLiteral( "untrusted_authority" );

  WellClusterRequest out;
  out.phase = phase;

  if( phase == QLatin1String( "compute-only" ) || phase == QLatin1String( "publish" ) )
  {
    if( inputs.size() != 1 || !inputs.contains( QStringLiteral( "source_operation_id" ) ) )
      return QStringLiteral( "mixed_source_operation_inputs" );
    const QJsonValue srcVal = inputs.value( QStringLiteral( "source_operation_id" ) );
    if( !srcVal.isString() || !isOpaqueId( srcVal.toString() ) )
      return QStringLiteral( "source_operation_mismatch" );
    if( arguments.contains( QStringLiteral( "parameters" ) ) )
    {
      if( !arguments.value( QStringLiteral( "parameters" ) ).isObject() ||
          !arguments.value( QStringLiteral( "parameters" ) ).toObject().isEmpty() )
        return QStringLiteral( "mixed_source_operation_inputs" );
    }
    out.sourceOperationId = srcVal.toString();
    *request = out;
    return {};
  }

  // phase == "prepare"
  static const QSet<QString> prepareKeys{ QStringLiteral( "mode" ),      QStringLiteral( "well_ref" ),
                                          QStringLiteral( "features" ), QStringLiteral( "processed" ) };
  if( inputs.contains( QStringLiteral( "source_operation_id" ) ) )
    return QStringLiteral( "mixed_source_operation_inputs" );
  for( auto it = inputs.constBegin(); it != inputs.constEnd(); ++it )
    if( !prepareKeys.contains( it.key() ) && it.key() != QLatin1String( "model_ref" ) )
      return QStringLiteral( "invalid_request_shape" );
  for( const QString &k : prepareKeys )
    if( !inputs.contains( k ) )
      return QStringLiteral( "invalid_request_shape" );

  out.mode = inputs.value( QStringLiteral( "mode" ) ).toString();
  if( out.mode != QLatin1String( kModeFit ) && out.mode != QLatin1String( kModeApply ) )
    return QStringLiteral( "unsupported_mode" );
  if( !inputs.value( QStringLiteral( "well_ref" ) ).isObject() ||
      !document::wellRefFromJson( inputs.value( QStringLiteral( "well_ref" ) ).toObject(), out.well ) ||
      document::wellRefJson( out.well ) != inputs.value( QStringLiteral( "well_ref" ) ).toObject() )
    return QStringLiteral( "invalid_well_ref" );
  if( !out.well.modelAvailable )
    return QStringLiteral( "well_model_unavailable" );
  if( !inputs.value( QStringLiteral( "processed" ) ).isBool() )
    return QStringLiteral( "invalid_request_shape" );
  out.processed = inputs.value( QStringLiteral( "processed" ) ).toBool();

  QString code = decodeFeatures( inputs.value( QStringLiteral( "features" ) ), out.well, &out.features );
  if( !code.isEmpty() )
    return code;

  const CurveWindowSelection &first = out.features.first().window;
  for( const FeatureSelection &feature : out.features )
  {
    const CurveWindowSelection &window = feature.window;
    if( window.firstSample != first.firstSample || window.sampleCount != first.sampleCount )
      return QStringLiteral( "cluster_window_mismatch" );
    if( window.ref.depthReference != first.ref.depthReference )
      return QStringLiteral( "cluster_depth_reference_mismatch" );
    if( window.ref.wellboreKey != first.ref.wellboreKey )
      return QStringLiteral( "cluster_wellbore_mismatch" );
  }

  const bool hasModelRef = inputs.contains( QStringLiteral( "model_ref" ) );
  if( out.mode == QLatin1String( kModeFit ) )
  {
    if( hasModelRef )
      return QStringLiteral( "cluster_model_ref_unexpected" );
    code = decodeFitParameters( arguments.value( QStringLiteral( "parameters" ) ), &out.fit );
    if( !code.isEmpty() )
      return code;
  }
  else
  {
    if( arguments.contains( QStringLiteral( "parameters" ) ) &&
        ( !arguments.value( QStringLiteral( "parameters" ) ).isObject() ||
          !arguments.value( QStringLiteral( "parameters" ) ).toObject().isEmpty() ) )
      return QStringLiteral( "cluster_fit_params_not_allowed" );
    if( !hasModelRef )
      return QStringLiteral( "cluster_model_ref_required" );
    if( !inputs.value( QStringLiteral( "model_ref" ) ).isObject() )
      return QStringLiteral( "invalid_model_ref" );
    code.clear();
    if( !parseModelRef( inputs.value( QStringLiteral( "model_ref" ) ).toObject(), &out.modelRef, &code ) )
      return code.isEmpty() ? QStringLiteral( "invalid_model_ref" ) : code;
  }
  out.hasPrepareInputs = true;
  *request = out;
  return {};
}

QString readViewName( ReadView view )
{
  switch( view )
  {
  case ReadView::Summary:
    return QStringLiteral( "summary" );
  case ReadView::Model:
    return QStringLiteral( "model" );
  case ReadView::Samples:
    return QStringLiteral( "samples" );
  }
  return {};
}

QString decodeWellClusterReadRequest( const QJsonObject &arguments, WellClusterReadRequest *request )
{
  if( hasForbiddenAuthorityKey( arguments ) )
    return QStringLiteral( "untrusted_authority" );
  static const QSet<QString> allowed{ QStringLiteral( "operation_id" ), QStringLiteral( "view" ),
                                      QStringLiteral( "first_index" ), QStringLiteral( "count" ),
                                      QStringLiteral( "cursor" ) };
  for( auto it = arguments.constBegin(); it != arguments.constEnd(); ++it )
    if( !allowed.contains( it.key() ) )
      return QStringLiteral( "invalid_request_shape" );

  const QJsonValue opVal = arguments.value( QStringLiteral( "operation_id" ) );
  if( !opVal.isString() || !isOpaqueId( opVal.toString() ) )
    return QStringLiteral( "operation_not_found" );

  WellClusterReadRequest out;
  out.operationId = opVal.toString();
  if( arguments.contains( QStringLiteral( "view" ) ) && !arguments.value( QStringLiteral( "view" ) ).isString() )
    return QStringLiteral( "invalid_request_shape" );
  const QString view = arguments.value( QStringLiteral( "view" ) ).toString( QStringLiteral( "summary" ) );
  if( view == QLatin1String( "summary" ) )
    out.view = ReadView::Summary;
  else if( view == QLatin1String( "model" ) )
    out.view = ReadView::Model;
  else if( view == QLatin1String( "samples" ) )
    out.view = ReadView::Samples;
  else
    return QStringLiteral( "invalid_view" );

  out.hasFirstIndex = arguments.contains( QStringLiteral( "first_index" ) );
  out.hasCount = arguments.contains( QStringLiteral( "count" ) );
  if( out.view == ReadView::Summary && ( out.hasFirstIndex || out.hasCount ) )
    return QStringLiteral( "invalid_request_shape" );
  if( arguments.contains( QStringLiteral( "cursor" ) ) )
  {
    if( out.hasFirstIndex )
      return QStringLiteral( "cursor_conflicts_with_first_index" );
    const QJsonValue c = arguments.value( QStringLiteral( "cursor" ) );
    if( !c.isString() || !detail::plainText( c.toString(), 4096 ) )
      return QStringLiteral( "invalid_cursor" );
    out.cursor = c.toString();
  }
  const int indexMax = out.view == ReadView::Model ? kMaxK - 1 : kMaxWindowRows - 1;
  const int countMax = out.view == ReadView::Model ? kMaxReadCenters : kMaxReadRows;
  if( out.hasFirstIndex &&
      !detail::strictInt( arguments.value( QStringLiteral( "first_index" ) ), 0, indexMax, &out.firstIndex ) )
    return QStringLiteral( "cluster_read_out_of_range" );
  if( out.hasCount &&
      !detail::strictInt( arguments.value( QStringLiteral( "count" ) ), 1, countMax, &out.count ) )
    return QStringLiteral( "invalid_page_budget" );

  *request = out;
  return {};
}

} // namespace paleo::well_cluster

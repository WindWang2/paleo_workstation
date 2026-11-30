// 层：数据
// services/traceinversioncontract.cpp — K1 输入引用解码、严格请求解码与预算守卫。
#include "traceinversioncontract.h"
#include "algorithmcontract.h"
#include "traceinversion_internal.h"

#include <QJsonArray>
#include <QSet>

#include <cmath>
#include <limits>

namespace paleo::trace_inversion_atom
{
namespace
{

using detail::key;

const QSet<QString> &forbiddenAuthorityKeys()
{
  static const QSet<QString> keys{
      QStringLiteral( "approved" ),          QStringLiteral( "actor" ),
      QStringLiteral( "scope" ),             QStringLiteral( "caller" ),
      QStringLiteral( "caller_scope" ),      QStringLiteral( "path" ),
      QStringLiteral( "file_path" ),         QStringLiteral( "output_path" ),
      QStringLiteral( "sql" ),               QStringLiteral( "handler" ),
      QStringLiteral( "provider" ),          QStringLiteral( "epoch" ),
      QStringLiteral( "document_id" ),       QStringLiteral( "parent_version_ids" ),
      QStringLiteral( "drop_output_port" ),  QStringLiteral( "grid_wkt" ),
      QStringLiteral( "binding_id" ),        QStringLiteral( "frozen_head" ) };
  return keys;
}

bool hasForbiddenAuthorityKey( const QJsonObject &object )
{
  for( auto it = object.constBegin(); it != object.constEnd(); ++it )
    if( forbiddenAuthorityKeys().contains( it.key() ) )
      return true;
  return false;
}

bool finiteNumber( const QJsonValue &value, double *number )
{
  if( !value.isDouble() || !std::isfinite( value.toDouble() ) )
    return false;
  if( number )
    *number = value.toDouble();
  return true;
}

bool strictInt( const QJsonValue &value, int minimum, int maximum, int *out )
{
  if( !value.isDouble() )
    return false;
  const double d = value.toDouble();
  if( !std::isfinite( d ) || d != std::floor( d ) || d < double( minimum ) || d > double( maximum ) )
    return false;
  if( out )
    *out = int( d );
  return true;
}

bool losslessNonNegativeCount( const QJsonValue &value, qlonglong minimum, qlonglong maximum, qlonglong *out )
{
  if( value.isString() )
  {
    qlonglong parsed = -1;
    if( !isDecimalId( value.toString(), &parsed, minimum == 0 ) || parsed < minimum || parsed > maximum )
      return false;
    if( out )
      *out = parsed;
    return true;
  }
  if( value.isDouble() )
  {
    const double d = value.toDouble();
    constexpr double kMaxExact = 9007199254740991.0; // 2^53 - 1
    if( !std::isfinite( d ) || d != std::floor( d ) || d < double( minimum ) || d > kMaxExact ||
        d > double( maximum ) )
      return false;
    if( out )
      *out = qlonglong( d );
    return true;
  }
  return false;
}

bool parseSamplingDecl( const QJsonObject &json, SeismicSamplingDecl *out, QString *code )
{
  const auto fail = [code]( const QString &reason ) {
    if( code )
      *code = reason;
    return false;
  };
  static const QStringList requiredKeys{
      QStringLiteral( "sample_count" ),   QStringLiteral( "first_time" ),
      QStringLiteral( "sample_interval" ), QStringLiteral( "time_unit" ),
      QStringLiteral( "time_type" ),      QStringLiteral( "time_reference" ) };
  if( json.size() != requiredKeys.size() )
    return fail( QStringLiteral( "invalid_seismic_input" ) );
  for( const QString &k : requiredKeys )
    if( !json.contains( k ) )
      return fail( QStringLiteral( "invalid_seismic_input" ) );

  SeismicSamplingDecl decl;
  if( !strictInt( json.value( QStringLiteral( "sample_count" ) ), kMinTraceSamples, kMaxTraceSamples,
                  &decl.sampleCount ) )
    return fail( QStringLiteral( "trace_sample_count_out_of_range" ) );
  if( !finiteNumber( json.value( QStringLiteral( "first_time" ) ), &decl.firstTime ) ||
      !finiteNumber( json.value( QStringLiteral( "sample_interval" ) ), &decl.sampleInterval ) ||
      !( decl.sampleInterval > 0.0 ) )
    return fail( QStringLiteral( "seismic_sampling_unavailable" ) );
  const QString unit = json.value( QStringLiteral( "time_unit" ) ).toString();
  const QString type = json.value( QStringLiteral( "time_type" ) ).toString();
  const QString ref = json.value( QStringLiteral( "time_reference" ) ).toString();
  if( !isBoundedText( unit, 32 ) || !isBoundedText( type, 32 ) || !isBoundedText( ref, kMaxTextLength ) )
    return fail( QStringLiteral( "seismic_sampling_unavailable" ) );
  if( type == QLatin1String( "OWT" ) )
    return fail( QStringLiteral( "owt_unsupported" ) );
  if( type != QLatin1String( "TWT" ) )
    return fail( QStringLiteral( "time_type_unknown" ) );
  if( unit == QLatin1String( "ms" ) )
    decl.timeScaleToMs = 1.0;
  else if( unit == QLatin1String( "s" ) )
    decl.timeScaleToMs = 1000.0;
  else
    return fail( QStringLiteral( "time_unit_unsupported" ) );

  decl.timeUnit = unit;
  decl.timeType = type;
  decl.timeReference = ref;
  decl.firstTimeMs = decl.firstTime * decl.timeScaleToMs;
  decl.sampleIntervalMs = decl.sampleInterval * decl.timeScaleToMs;
  if( !std::isfinite( decl.firstTimeMs ) || !std::isfinite( decl.sampleIntervalMs ) ||
      !( decl.sampleIntervalMs > 0.0 ) )
    return fail( QStringLiteral( "seismic_sampling_unavailable" ) );
  *out = decl;
  return true;
}

QString decodeParameters( const QJsonValue &paramsValue, InversionRequest *request )
{
  if( !paramsValue.isObject() )
    return QStringLiteral( "invalid_request_shape" );
  const QJsonObject raw = paramsValue.toObject();
  if( hasForbiddenAuthorityKey( raw ) )
    return QStringLiteral( "untrusted_authority" );

  const QJsonValue methodVal = raw.value( key( key::kMethod ) );
  Method method = Method::Bandlimited;
  if( !methodVal.isString() || !methodFromId( methodVal.toString(), &method ) )
    return QStringLiteral( "trace_inversion_method_invalid" );
  request->method = method;

  const QStringList allowed = applicableParams( method );
  for( auto it = raw.constBegin(); it != raw.constEnd(); ++it )
  {
    if( !allowed.contains( it.key() ) )
      return QStringLiteral( "trace_inversion_param_unknown" );
    if( it.value().isNull() || it.value().isUndefined() || it.value().isObject() || it.value().isArray() )
      return QStringLiteral( "trace_inversion_param_invalid" );
    if( it.value().isDouble() && !std::isfinite( it.value().toDouble() ) )
      return QStringLiteral( "trace_inversion_param_invalid" );
    if( it.value().isString() && !detail::plainText( it.value().toString(), kMaxTextLength ) )
      return QStringLiteral( "trace_inversion_param_invalid" );
  }

  const QString lambdaMode = raw.value( key( key::kLambdaMode ) ).toString();
  bool modeOk = true;
  const QStringList required = requiredParams( method, lambdaMode, &modeOk );
  if( method == Method::SparseSpike && !raw.contains( key( key::kLambdaMode ) ) )
    return QStringLiteral( "trace_inversion_param_missing" );
  if( !modeOk )
    return QStringLiteral( "trace_inversion_param_invalid" );
  for( const QString &reqKey : required )
    if( !raw.contains( reqKey ) )
      return QStringLiteral( "trace_inversion_param_missing" );
  if( method == Method::SparseSpike && lambdaMode == QLatin1String( kLambdaModeAutoExisting ) &&
      raw.contains( key( key::kLambda ) ) )
    return QStringLiteral( "trace_inversion_param_conflict" );

  QVariantMap variantParams = raw.toVariantMap();
  const ValidatedParams validated =
      validateAndFillParams( QLatin1String( kAlgorithmId ), kAlgorithmContractVersion, variantParams );
  if( !validated.ok )
    return validated.code.isEmpty() ? QStringLiteral( "trace_inversion_param_invalid" ) : validated.code;

  // 校验严格正值（AlgorithmSpec 只有含端点下界，此处守住严格 > 0）与整数表示。
  for( const char *posKey : { key::kWaveletFreqHz, key::kWaveletLengthMs, key::kAmplitudeScale } )
  {
    double v = 0.0;
    if( !finiteNumber( raw.value( key( posKey ) ), &v ) || !( v > 0.0 ) )
      return QStringLiteral( "trace_inversion_param_invalid" );
  }
  if( raw.contains( key( key::kWaveletPhaseDeg ) ) )
  {
    double phase = 0.0;
    if( !finiteNumber( raw.value( key( key::kWaveletPhaseDeg ) ), &phase ) || phase < -180.0 || phase > 180.0 )
      return QStringLiteral( "trace_inversion_param_invalid" );
  }
  if( raw.contains( key( key::kMaxClampedFraction ) ) )
  {
    double frac = 0.0;
    if( !finiteNumber( raw.value( key( key::kMaxClampedFraction ) ), &frac ) || frac < 0.0 || frac > 1.0 )
      return QStringLiteral( "trace_inversion_param_invalid" );
  }
  if( raw.contains( key( key::kAmplitudeScaleBasis ) ) &&
      ( !raw.value( key( key::kAmplitudeScaleBasis ) ).isString() ||
        !isBoundedText( raw.value( key( key::kAmplitudeScaleBasis ) ).toString(), kMaxTextLength ) ) )
    return QStringLiteral( "trace_inversion_param_invalid" );
  if( method == Method::SparseSpike )
  {
    if( lambdaMode == QLatin1String( kLambdaModeFixed ) )
    {
      double lam = 0.0;
      if( !finiteNumber( raw.value( key( key::kLambda ) ), &lam ) || !( lam > 0.0 ) )
        return QStringLiteral( "trace_inversion_param_invalid" );
    }
    if( raw.contains( key( key::kMaxIterations ) ) &&
        !strictInt( raw.value( key( key::kMaxIterations ) ), kMinSparseIterations, kMaxSparseIterations, nullptr ) )
      return QStringLiteral( "trace_inversion_param_invalid" );
    if( raw.contains( key( key::kRelativeTolerance ) ) )
    {
      double tol = 0.0;
      if( !finiteNumber( raw.value( key( key::kRelativeTolerance ) ), &tol ) || tol < 1e-9 || tol > 1e-1 )
        return QStringLiteral( "trace_inversion_param_invalid" );
    }
  }
  request->parameters = validated.effective;
  // 算法注册表是所有方法参数的全集；从有效参数里剔除不适用本方法的默认键，防止混入无关字段。
  for( auto it = request->parameters.begin(); it != request->parameters.end(); )
  {
    if( !allowed.contains( it.key() ) ||
        ( method == Method::SparseSpike && lambdaMode == QLatin1String( kLambdaModeAutoExisting ) &&
          it.key() == QLatin1String( key::kLambda ) ) )
      it = request->parameters.erase( it );
    else
      ++it;
  }
  return {};
}

} // namespace

bool BudgetGuard::reserve( qint64 bytes, qint64 hardCeiling )
{
  if( bytes <= 0 || bytes > hardCeiling )
    return false;
  if( callbacks.limit )
  {
    const qint64 ledgerLimit = callbacks.limit();
    if( ledgerLimit <= 0 || bytes > ledgerLimit )
      return false;
  }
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
  return detail::plainText( text, maximum );
}

bool isDecimalId( const QString &text, qlonglong *value, bool allowZero )
{
  if( text.isEmpty() || text.size() > 20 )
    return false;
  if( text.size() > 1 && text.startsWith( QLatin1Char( '0' ) ) )
    return false;
  for( const QChar c : text )
    if( c < QLatin1Char( '0' ) || c > QLatin1Char( '9' ) )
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
  if( text.isEmpty() || text.size() > 256 )
    return false;
  for( const QChar c : text )
  {
    const bool ok = ( c >= 'A' && c <= 'Z' ) || ( c >= 'a' && c <= 'z' ) || ( c >= '0' && c <= '9' ) ||
                    c == '-' || c == '_';
    if( !ok )
      return false;
  }
  return true;
}

bool parseSeismicInputRef( const QJsonObject &json, SeismicInputRef *ref, QString *code )
{
  const auto fail = [code]( const QString &reason ) {
    if( code )
      *code = reason;
    return false;
  };
  if( hasForbiddenAuthorityKey( json ) )
    return fail( QStringLiteral( "untrusted_authority" ) );
  static const QStringList requiredKeys{ QStringLiteral( "contract_version" ),
                                         QStringLiteral( "asset_id" ),
                                         QStringLiteral( "version_id" ),
                                         QStringLiteral( "survey_entity_id" ),
                                         QStringLiteral( "model_generation" ),
                                         QStringLiteral( "volume" ),
                                         QStringLiteral( "sampling" ),
                                         QStringLiteral( "trace_count" ),
                                         QStringLiteral( "amplitude_unit" ) };
  if( json.size() != requiredKeys.size() )
    return fail( QStringLiteral( "invalid_seismic_input" ) );
  for( const QString &k : requiredKeys )
    if( !json.contains( k ) )
      return fail( QStringLiteral( "invalid_seismic_input" ) );

  SeismicInputRef parsed;
  if( !strictInt( json.value( QStringLiteral( "contract_version" ) ), kContractVersion, kContractVersion,
                  &parsed.contractVersion ) )
    return fail( QStringLiteral( "contract_version_invalid" ) );
  parsed.assetId = json.value( QStringLiteral( "asset_id" ) ).toString();
  parsed.versionId = json.value( QStringLiteral( "version_id" ) ).toString();
  parsed.surveyEntityId = json.value( QStringLiteral( "survey_entity_id" ) ).toString();
  parsed.modelGeneration = json.value( QStringLiteral( "model_generation" ) ).toString();
  parsed.amplitudeUnit = json.value( QStringLiteral( "amplitude_unit" ) ).toString();
  if( !isOpaqueId( parsed.assetId ) || !isOpaqueId( parsed.versionId ) || !isOpaqueId( parsed.surveyEntityId ) ||
      !isBoundedText( parsed.modelGeneration, 128 ) || !isBoundedText( parsed.amplitudeUnit, 64 ) )
    return fail( QStringLiteral( "invalid_seismic_input" ) );

  const QJsonValue volVal = json.value( QStringLiteral( "volume" ) );
  QString refError;
  if( !volVal.isObject() || !document::modelObjectRefFromJson( volVal.toObject(), parsed.volume, &refError ) ||
      !parsed.volume.valid() || parsed.volume.kind != document::ObjectKind::SeismicVolume ||
      parsed.volume.source.modelStoreId != QLatin1String( "area-model" ) ||
      parsed.volume.revision.isEmpty() )
    return fail( QStringLiteral( "invalid_seismic_input" ) );

  if( !json.value( QStringLiteral( "sampling" ) ).isObject() ||
      !parseSamplingDecl( json.value( QStringLiteral( "sampling" ) ).toObject(), &parsed.sampling, code ) )
    return false;

  if( !losslessNonNegativeCount( json.value( QStringLiteral( "trace_count" ) ), 1,
                                 std::numeric_limits<qlonglong>::max(), &parsed.traceCount ) )
    return fail( QStringLiteral( "trace_count_unknown" ) );

  *ref = parsed;
  return true;
}

QJsonObject seismicInputRefJson( const SeismicInputRef &ref )
{
  return { { QStringLiteral( "contract_version" ), ref.contractVersion },
           { QStringLiteral( "asset_id" ), ref.assetId },
           { QStringLiteral( "version_id" ), ref.versionId },
           { QStringLiteral( "survey_entity_id" ), ref.surveyEntityId },
           { QStringLiteral( "model_generation" ), ref.modelGeneration },
           { QStringLiteral( "volume" ), document::modelObjectRefJson( ref.volume ) },
           { QStringLiteral( "sampling" ),
             QJsonObject{ { QStringLiteral( "sample_count" ), ref.sampling.sampleCount },
                          { QStringLiteral( "first_time" ), ref.sampling.firstTime },
                          { QStringLiteral( "sample_interval" ), ref.sampling.sampleInterval },
                          { QStringLiteral( "time_unit" ), ref.sampling.timeUnit },
                          { QStringLiteral( "time_type" ), ref.sampling.timeType },
                          { QStringLiteral( "time_reference" ), ref.sampling.timeReference } } },
           { QStringLiteral( "trace_count" ), QString::number( ref.traceCount ) },
           { QStringLiteral( "amplitude_unit" ), ref.amplitudeUnit } };
}

QString decodeInputsRequest( const QJsonObject &arguments, InputsRequest *request )
{
  if( hasForbiddenAuthorityKey( arguments ) )
    return QStringLiteral( "untrusted_authority" );
  static const QSet<QString> allowed{ QStringLiteral( "asset_id" ), QStringLiteral( "version_id" ),
                                      QStringLiteral( "page_size" ), QStringLiteral( "cursor" ) };
  for( auto it = arguments.constBegin(); it != arguments.constEnd(); ++it )
    if( !allowed.contains( it.key() ) )
      return QStringLiteral( "invalid_request_shape" );

  InputsRequest out;
  if( !arguments.value( QStringLiteral( "asset_id" ) ).isString() ||
      !arguments.value( QStringLiteral( "version_id" ) ).isString() )
    return QStringLiteral( "missing_required_field" );
  out.assetId = arguments.value( QStringLiteral( "asset_id" ) ).toString();
  out.versionId = arguments.value( QStringLiteral( "version_id" ) ).toString();
  if( !isOpaqueId( out.assetId ) || !isOpaqueId( out.versionId ) )
    return QStringLiteral( "invalid_asset_version_ref" );
  if( arguments.contains( QStringLiteral( "page_size" ) ) )
  {
    if( !strictInt( arguments.value( QStringLiteral( "page_size" ) ), 1, kMaxInputsPageSize, &out.pageSize ) )
      return QStringLiteral( "argument_out_of_range" );
  }
  if( arguments.contains( QStringLiteral( "cursor" ) ) )
  {
    if( !arguments.value( QStringLiteral( "cursor" ) ).isString() )
      return QStringLiteral( "invalid_cursor" );
    out.cursor = arguments.value( QStringLiteral( "cursor" ) ).toString();
    if( !isBoundedText( out.cursor, 1024 ) )
      return QStringLiteral( "invalid_cursor" );
  }
  *request = out;
  return {};
}

QString decodeInversionRequest( const QJsonObject &arguments, InversionRequest *request )
{
  if( hasForbiddenAuthorityKey( arguments ) )
    return QStringLiteral( "untrusted_authority" );
  static const QSet<QString> allowedEnvelope{
      QStringLiteral( "client_request_id" ), QStringLiteral( "publish_intent" ),
      QStringLiteral( "inputs" ),            QStringLiteral( "parameters" ),
      QStringLiteral( "contract_version" ),  QStringLiteral( "binding_mode" ) };
  for( auto it = arguments.constBegin(); it != arguments.constEnd(); ++it )
    if( !allowedEnvelope.contains( it.key() ) )
      return QStringLiteral( "invalid_request_shape" );

  if( arguments.contains( QStringLiteral( "contract_version" ) ) &&
      !strictInt( arguments.value( QStringLiteral( "contract_version" ) ), kContractVersion, kContractVersion,
                  nullptr ) )
    return QStringLiteral( "contract_version_invalid" );
  if( arguments.contains( QStringLiteral( "binding_mode" ) ) &&
      arguments.value( QStringLiteral( "binding_mode" ) ).toString() != QLatin1String( "pinned-value" ) )
    return QStringLiteral( "unsupported_binding_mode" );

  const QString reqId = arguments.value( QStringLiteral( "client_request_id" ) ).toString();
  if( !arguments.value( QStringLiteral( "client_request_id" ) ).isString() || !isBoundedText( reqId, 256 ) )
    return QStringLiteral( "missing_required_field" );

  const QString phase = arguments.value( QStringLiteral( "publish_intent" ) ).toString();
  if( phase != QLatin1String( "prepare" ) && phase != QLatin1String( "compute-only" ) &&
      phase != QLatin1String( "publish" ) )
    return QStringLiteral( "invalid_publish_intent" );

  const QJsonValue inputsVal = arguments.value( QStringLiteral( "inputs" ) );
  if( !inputsVal.isObject() )
    return QStringLiteral( "invalid_request_shape" );
  const QJsonObject inputs = inputsVal.toObject();
  if( hasForbiddenAuthorityKey( inputs ) )
    return QStringLiteral( "untrusted_authority" );

  InversionRequest out;
  out.phase = phase;
  const bool hasSourceOp = inputs.contains( QStringLiteral( "source_operation_id" ) );
  const bool hasInputRef = inputs.contains( QStringLiteral( "input_ref" ) );
  const bool hasTraceIdx = inputs.contains( QStringLiteral( "trace_index" ) );
  const bool hasParams = arguments.contains( QStringLiteral( "parameters" ) );

  if( phase == QLatin1String( "prepare" ) )
  {
    if( hasSourceOp || !hasInputRef || !hasTraceIdx || !hasParams || inputs.size() != 2 )
      return QStringLiteral( "invalid_request_shape" );
  }
  else if( phase == QLatin1String( "publish" ) )
  {
    if( !hasSourceOp || hasInputRef || hasTraceIdx || hasParams || inputs.size() != 1 )
      return QStringLiteral( "invalid_request_shape" );
  }
  else
  {
    // compute-only：继承 prepare（source_operation_id 唯一）或直接携带完整 input_ref+trace_index+parameters；互斥。
    if( hasSourceOp && ( hasInputRef || hasTraceIdx || hasParams || inputs.size() != 1 ) )
      return QStringLiteral( "mixed_source_operation_inputs" );
    if( !hasSourceOp && ( !hasInputRef || !hasTraceIdx || !hasParams || inputs.size() != 2 ) )
      return QStringLiteral( "invalid_request_shape" );
  }

  if( hasSourceOp )
  {
    const QJsonValue opVal = inputs.value( QStringLiteral( "source_operation_id" ) );
    if( !opVal.isString() || !isOpaqueId( opVal.toString() ) )
      return QStringLiteral( "untrusted_result_ref" );
    out.sourceOperationId = opVal.toString();
    *request = out;
    return {};
  }

  if( !inputs.value( QStringLiteral( "input_ref" ) ).isObject() )
    return QStringLiteral( "invalid_seismic_input" );
  QString refCode;
  if( !parseSeismicInputRef( inputs.value( QStringLiteral( "input_ref" ) ).toObject(), &out.inputRef, &refCode ) )
    return refCode;
  if( !losslessNonNegativeCount( inputs.value( QStringLiteral( "trace_index" ) ), 0,
                                 std::numeric_limits<qlonglong>::max(), &out.traceIndex ) )
    return QStringLiteral( "seismic_trace_out_of_range" );
  if( out.traceIndex >= out.inputRef.traceCount )
    return QStringLiteral( "seismic_trace_out_of_range" );
  out.hasInputRef = true;

  const QString paramError = decodeParameters( arguments.value( QStringLiteral( "parameters" ) ), &out );
  if( !paramError.isEmpty() )
    return paramError;

  TraceInversionPlan probe;
  const QString planError = finalizeInversionPlan( out, &probe );
  if( !planError.isEmpty() )
    return planError;

  *request = out;
  return {};
}

QString decodeReadRequest( const QJsonObject &arguments, ReadRequest *request )
{
  if( hasForbiddenAuthorityKey( arguments ) )
    return QStringLiteral( "untrusted_authority" );
  static const QSet<QString> allowed{ QStringLiteral( "operation_id" ), QStringLiteral( "first_sample" ),
                                      QStringLiteral( "sample_count" ), QStringLiteral( "cursor" ) };
  for( auto it = arguments.constBegin(); it != arguments.constEnd(); ++it )
    if( !allowed.contains( it.key() ) )
      return QStringLiteral( "invalid_request_shape" );

  if( !arguments.value( QStringLiteral( "operation_id" ) ).isString() )
    return QStringLiteral( "missing_required_field" );
  ReadRequest out;
  out.operationId = arguments.value( QStringLiteral( "operation_id" ) ).toString();
  if( !isOpaqueId( out.operationId ) )
    return QStringLiteral( "untrusted_result_ref" );

  if( arguments.contains( QStringLiteral( "cursor" ) ) )
  {
    if( arguments.contains( QStringLiteral( "first_sample" ) ) )
      return QStringLiteral( "invalid_request_shape" );
    if( !arguments.value( QStringLiteral( "cursor" ) ).isString() )
      return QStringLiteral( "invalid_cursor" );
    out.cursor = arguments.value( QStringLiteral( "cursor" ) ).toString();
    if( !isBoundedText( out.cursor, 1024 ) )
      return QStringLiteral( "invalid_cursor" );
  }
  if( arguments.contains( QStringLiteral( "first_sample" ) ) )
  {
    if( !strictInt( arguments.value( QStringLiteral( "first_sample" ) ), 0, kMaxTraceSamples - 1,
                    &out.firstSample ) )
      return QStringLiteral( "argument_out_of_range" );
    out.hasFirstSample = true;
  }
  if( arguments.contains( QStringLiteral( "sample_count" ) ) )
  {
    if( !strictInt( arguments.value( QStringLiteral( "sample_count" ) ), 1, kMaxReadSamples, &out.sampleCount ) )
      return QStringLiteral( "argument_out_of_range" );
    out.hasSampleCount = true;
  }
  *request = out;
  return {};
}

} // namespace paleo::trace_inversion_atom

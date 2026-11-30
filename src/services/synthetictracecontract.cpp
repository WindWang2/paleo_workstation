// 层：数据
// services/synthetictracecontract.cpp — L1 单位词表、引用解析与三工具严格请求解码。
#include "synthetictracecontract.h"
#include "algorithmcontract.h"
#include "domain/wellnumeric.h"
#include "synthetictrace_internal.h"

#include <QJsonArray>
#include <QSet>

#include <cmath>
#include <limits>

namespace paleo::synthetic_atom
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
      QStringLiteral( "host" ),             QStringLiteral( "sql" ),              QStringLiteral( "handler" ),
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

bool finiteNumber( const QJsonValue &value, double *out )
{
  if( !value.isDouble() || !std::isfinite( value.toDouble() ) )
    return false;
  if( out )
    *out = value.toDouble();
  return true;
}

QString normalizeUnitToken( const QString &unit )
{
  QString key = unit.trimmed();
  key.replace( QChar( 0x00B5 ), QLatin1Char( 'U' ) ); // micro sign µ
  key.replace( QChar( 0x03BC ), QLatin1Char( 'U' ) ); // Greek small letter mu μ
  key.replace( QChar( 0x00B3 ), QLatin1Char( '3' ) ); // superscript 3 ³
  key = key.toUpper();
  while( key.endsWith( QLatin1Char( '.' ) ) )
    key.chop( 1 );
  return key.trimmed();
}

bool parseCurveWindow( const QJsonValue &val, CurveWindowSelection *out, QString *code )
{
  const auto fail = [code]( const QString &c ) {
    if( code )
      *code = c;
    return false;
  };
  if( !val.isObject() )
    return fail( QStringLiteral( "invalid_request_shape" ) );
  const QJsonObject obj = val.toObject();
  if( hasForbiddenAuthorityKey( obj ) )
    return fail( QStringLiteral( "untrusted_authority" ) );
  static const QSet<QString> allowed{ QStringLiteral( "input_ref" ), QStringLiteral( "first_sample" ),
                                      QStringLiteral( "sample_count" ) };
  if( obj.size() != allowed.size() )
    return fail( QStringLiteral( "invalid_request_shape" ) );
  for( auto it = obj.constBegin(); it != obj.constEnd(); ++it )
    if( !allowed.contains( it.key() ) )
      return fail( QStringLiteral( "invalid_request_shape" ) );

  if( !obj.value( QStringLiteral( "input_ref" ) ).isObject() )
    return fail( QStringLiteral( "invalid_curve_input" ) );
  CurveWindowSelection sel;
  if( !parseCurveInputRef( obj.value( QStringLiteral( "input_ref" ) ).toObject(), &sel.ref, code ) )
    return false;
  if( !strictInt( obj.value( QStringLiteral( "first_sample" ) ), 0, std::numeric_limits<int>::max(),
                  &sel.firstSample ) )
    return fail( QStringLiteral( "synthetic_window_out_of_range" ) );
  if( !strictInt( obj.value( QStringLiteral( "sample_count" ) ), kMinCurveSamples, kMaxCurveSamples,
                  &sel.sampleCount ) )
    return fail( QStringLiteral( "synthetic_window_out_of_range" ) );
  if( qint64( sel.firstSample ) > sel.ref.totalSamples - qint64( sel.sampleCount ) )
    return fail( QStringLiteral( "synthetic_window_out_of_range" ) );
  *out = sel;
  return true;
}

QString decodeParameters( const QJsonValue &paramsValue, double *rickerHzOut, QVariantMap *effectiveOut )
{
  double hz = kDefaultRickerHz;
  if( !paramsValue.isUndefined() )
  {
    if( !paramsValue.isObject() )
      return QStringLiteral( "invalid_request_shape" );
    const QJsonObject raw = paramsValue.toObject();
    if( hasForbiddenAuthorityKey( raw ) )
      return QStringLiteral( "untrusted_authority" );
    for( auto it = raw.constBegin(); it != raw.constEnd(); ++it )
    {
      if( it.key() != QLatin1String( key::kRickerHz ) )
        return QStringLiteral( "synthetic_param_unknown" );
      if( !finiteNumber( it.value(), &hz ) )
        return QStringLiteral( "synthetic_param_invalid" );
    }
  }
  if( !std::isfinite( hz ) || !( hz > kMinExclusiveRickerHz ) || !( hz < kMaxExclusiveRickerHz ) )
    return QStringLiteral( "synthetic_frequency_out_of_range" );
  const double piSq = std::acos( -1.0 ) * std::acos( -1.0 );
  const double f2 = hz * hz;
  if( !std::isfinite( f2 ) || !( f2 > 0.0 ) || !std::isfinite( piSq * f2 ) || !( piSq * f2 > 0.0 ) )
    return QStringLiteral( "synthetic_frequency_out_of_range" );

  const ValidatedParams validated =
      validateAndFillParams( QLatin1String( kAlgorithmId ), kAlgorithmContractVersion,
                             QVariantMap{ { QString::fromLatin1( key::kRickerHz ), hz } } );
  if( !validated.ok )
    return QStringLiteral( "synthetic_param_invalid" );
  *rickerHzOut = hz;
  *effectiveOut = validated.effective;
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

UnitScale resolveAcUnit( const QString &unit )
{
  if( unknownWord( unit ) || unit.size() > 32 )
    return {};
  const QString key = normalizeUnitToken( unit );
  if( key == QLatin1String( "US/M" ) || key == QLatin1String( "USEC/M" ) ||
      key == QLatin1String( "MICROSEC/M" ) || key == QLatin1String( "US/METER" ) )
    return { true, unit, QString::fromLatin1( kCanonicalAcUnit ), 1.0 };
  if( key == QLatin1String( "US/FT" ) || key == QLatin1String( "USEC/FT" ) ||
      key == QLatin1String( "MICROSEC/FT" ) || key == QLatin1String( "US/FOOT" ) )
    return { true, unit, QString::fromLatin1( kCanonicalAcUnit ), 1.0 / 0.3048 };
  return {};
}

UnitScale resolveDenUnit( const QString &unit )
{
  if( unknownWord( unit ) || unit.size() > 32 )
    return {};
  const QString key = normalizeUnitToken( unit );
  if( key == QLatin1String( "G/CC" ) || key == QLatin1String( "G/CM3" ) ||
      key == QLatin1String( "G/C3" ) || key == QLatin1String( "GCM3" ) ||
      key == QLatin1String( "G/CC3" ) || key == QLatin1String( "GM/CC" ) ||
      key == QLatin1String( "GM/C3" ) )
    return { true, unit, QString::fromLatin1( kCanonicalDenUnit ), 1.0 };
  if( key == QLatin1String( "KG/M3" ) || key == QLatin1String( "KG/M^3" ) ||
      key == QLatin1String( "KGM3" ) )
    return { true, unit, QString::fromLatin1( kCanonicalDenUnit ), 0.001 };
  return {};
}

UnitScale resolveMdUnit( const QString &unit )
{
  if( unknownWord( unit ) || unit.size() > 32 )
    return {};
  const std::optional<double> scale = wellnumeric::depthScaleToMetres( unit );
  if( !scale || !std::isfinite( *scale ) || !( *scale > 0.0 ) )
    return {};
  return { true, unit, QString::fromLatin1( kCanonicalMdUnit ), *scale };
}

UnitScale resolveTdTimeUnits( const QString &timeUnit, const QString &timeType, const QString &timeSign )
{
  if( !timeSign.isEmpty() && timeSign != QLatin1String( "negated" ) )
    return {};
  double unitScale = 0.0;
  if( timeUnit == QLatin1String( "ms" ) )
    unitScale = 1.0;
  else if( timeUnit == QLatin1String( "s" ) )
    unitScale = 1000.0;
  else
    return {};

  double typeScale = 0.0;
  if( timeType == QLatin1String( "TWT" ) )
    typeScale = 1.0;
  else if( timeType == QLatin1String( "OWT" ) )
    typeScale = 2.0;
  else
    return {};

  return { true, timeUnit + QLatin1Char( '/' ) + timeType, QStringLiteral( "ms/TWT" ), unitScale * typeScale };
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
  static const QStringList requiredKeys{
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
  if( !json.value( QStringLiteral( "source_ref" ) ).isObject() ||
      !document::sourceRefFromJson( json.value( QStringLiteral( "source_ref" ) ).toObject(), ref.source ) ||
      ref.source.modelStoreId != QLatin1String( "area-model" ) )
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
    return fail( QStringLiteral( "synthetic_semantics_required" ) );
  if( ref.depthType != QLatin1String( "MD" ) )
    return fail( QStringLiteral( "synthetic_depth_unsupported" ) );
  if( unknownWord( ref.depthReference ) )
    return fail( QStringLiteral( "synthetic_depth_reference_required" ) );
  if( !resolveMdUnit( ref.depthUnit ).ok )
    return fail( QStringLiteral( "synthetic_depth_unit_unsupported" ) );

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

bool parseTdSelectionRef( const QJsonObject &json, TdSelectionRef *out, QString *code )
{
  const auto fail = [code]( const QString &c ) {
    if( code )
      *code = c;
    return false;
  };
  if( hasForbiddenAuthorityKey( json ) )
    return fail( QStringLiteral( "untrusted_authority" ) );
  static const QStringList requiredKeys{ QStringLiteral( "contract_version" ), QStringLiteral( "binding_id" ),
                                         QStringLiteral( "use" ), QStringLiteral( "object_ref" ) };
  if( json.size() != requiredKeys.size() )
    return fail( QStringLiteral( "invalid_td_ref" ) );
  for( const QString &k : requiredKeys )
    if( !json.contains( k ) )
      return fail( QStringLiteral( "invalid_td_ref" ) );

  int cv = 0;
  if( !strictInt( json.value( QStringLiteral( "contract_version" ) ), kContractVersion, kContractVersion, &cv ) )
    return fail( QStringLiteral( "unsupported_version" ) );

  TdSelectionRef ref;
  ref.contractVersion = cv;
  ref.bindingId = json.value( QStringLiteral( "binding_id" ) ).toString();
  if( !isOpaqueId( ref.bindingId ) )
    return fail( QStringLiteral( "invalid_td_ref" ) );
  if( !json.value( QStringLiteral( "use" ) ).isObject() ||
      !document::relationUseSpecFromJson( json.value( QStringLiteral( "use" ) ).toObject(), ref.use ) )
    return fail( QStringLiteral( "invalid_td_ref" ) );
  if( !json.value( QStringLiteral( "object_ref" ) ).isObject() ||
      !document::modelObjectRefFromJson( json.value( QStringLiteral( "object_ref" ) ).toObject(), ref.objectRef ) )
    return fail( QStringLiteral( "invalid_td_ref" ) );

  if( ref.use.relation != document::RelationKind::TimeDepth ||
      ref.objectRef.kind != document::ObjectKind::TimeDepth ||
      ref.use.context.modelStoreId != QLatin1String( "area-model" ) ||
      ref.objectRef.source.modelStoreId != QLatin1String( "area-model" ) ||
      ref.use.context.documentId != ref.objectRef.source.documentId )
    return fail( QStringLiteral( "invalid_td_ref" ) );

  *out = ref;
  return true;
}

QJsonObject tdSelectionRefJson( const TdSelectionRef &ref )
{
  return { { QStringLiteral( "contract_version" ), ref.contractVersion },
           { QStringLiteral( "binding_id" ), ref.bindingId },
           { QStringLiteral( "use" ), document::relationUseSpecJson( ref.use ) },
           { QStringLiteral( "object_ref" ), document::modelObjectRefJson( ref.objectRef ) } };
}

QString decodeSyntheticInputsRequest( const QJsonObject &arguments, SyntheticInputsRequest *request )
{
  if( hasForbiddenAuthorityKey( arguments ) )
    return QStringLiteral( "untrusted_authority" );
  static const QSet<QString> allowed{ QStringLiteral( "well_ref" ), QStringLiteral( "page_size" ),
                                      QStringLiteral( "cursor" ) };
  for( auto it = arguments.constBegin(); it != arguments.constEnd(); ++it )
    if( !allowed.contains( it.key() ) )
      return QStringLiteral( "invalid_request_shape" );

  SyntheticInputsRequest out;
  if( !arguments.value( QStringLiteral( "well_ref" ) ).isObject() ||
      !document::wellRefFromJson( arguments.value( QStringLiteral( "well_ref" ) ).toObject(), out.well ) ||
      document::wellRefJson( out.well ) != arguments.value( QStringLiteral( "well_ref" ) ).toObject() )
    return QStringLiteral( "invalid_well_ref" );
  if( !out.well.modelAvailable )
    return QStringLiteral( "well_model_unavailable" );

  if( arguments.contains( QStringLiteral( "page_size" ) ) )
  {
    if( !strictInt( arguments.value( QStringLiteral( "page_size" ) ), 1, kMaxInputsPageSize, &out.pageSize ) )
      return QStringLiteral( "invalid_page_budget" );
  }
  if( arguments.contains( QStringLiteral( "cursor" ) ) )
  {
    const QJsonValue val = arguments.value( QStringLiteral( "cursor" ) );
    if( !val.isString() || !detail::plainText( val.toString(), 4096 ) )
      return QStringLiteral( "invalid_cursor" );
    out.cursor = val.toString();
  }
  *request = out;
  return {};
}

QString decodeSyntheticTraceRequest( const QJsonObject &arguments, SyntheticTraceRequest *request )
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
    if( !strictInt( arguments.value( QStringLiteral( "contract_version" ) ), kContractVersion, kContractVersion, &cv ) )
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

  SyntheticTraceRequest out;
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
  static const QSet<QString> prepareInputKeys{ QStringLiteral( "well_ref" ), QStringLiteral( "ac" ),
                                               QStringLiteral( "den" ),      QStringLiteral( "td_ref" ),
                                               QStringLiteral( "processed" ) };
  if( inputs.contains( QStringLiteral( "source_operation_id" ) ) )
    return QStringLiteral( "mixed_source_operation_inputs" );
  if( inputs.size() != prepareInputKeys.size() )
    return QStringLiteral( "invalid_request_shape" );
  for( auto it = inputs.constBegin(); it != inputs.constEnd(); ++it )
    if( !prepareInputKeys.contains( it.key() ) )
      return QStringLiteral( "invalid_request_shape" );

  if( !inputs.value( QStringLiteral( "well_ref" ) ).isObject() ||
      !document::wellRefFromJson( inputs.value( QStringLiteral( "well_ref" ) ).toObject(), out.well ) ||
      document::wellRefJson( out.well ) != inputs.value( QStringLiteral( "well_ref" ) ).toObject() )
    return QStringLiteral( "invalid_well_ref" );
  if( !out.well.modelAvailable )
    return QStringLiteral( "well_model_unavailable" );
  if( !inputs.value( QStringLiteral( "processed" ) ).isBool() )
    return QStringLiteral( "invalid_request_shape" );
  out.processed = inputs.value( QStringLiteral( "processed" ) ).toBool();

  QString code;
  if( !parseCurveWindow( inputs.value( QStringLiteral( "ac" ) ), &out.ac, &code ) ||
      !parseCurveWindow( inputs.value( QStringLiteral( "den" ) ), &out.den, &code ) )
    return code;
  if( !inputs.value( QStringLiteral( "td_ref" ) ).isObject() ||
      !parseTdSelectionRef( inputs.value( QStringLiteral( "td_ref" ) ).toObject(), &out.tdRef, &code ) )
    return code.isEmpty() ? QStringLiteral( "invalid_td_ref" ) : code;

  // 角色引用与井引用基本一致（不靠井名或第一个候选猜测）
  if( out.ac.ref.source.documentId != out.well.documentId ||
      out.den.ref.source.documentId != out.well.documentId ||
      out.tdRef.use.context.documentId != out.well.documentId )
    return QStringLiteral( "document_mismatch" );
  if( out.ac.ref.wellId != out.well.modelWellId || out.den.ref.wellId != out.well.modelWellId ||
      out.tdRef.use.wellEntityId != out.well.catalogEntityId ||
      out.tdRef.use.modelWellId != out.well.modelWellId )
    return QStringLiteral( "synthetic_well_mismatch" );
  if( out.ac.ref.curveId == out.den.ref.curveId )
    return QStringLiteral( "synthetic_duplicate_curve" );

  // 单位白名单预校验（prepare/inputs 均使用同一单位合同）
  if( !resolveAcUnit( out.ac.ref.unit ).ok || !resolveDenUnit( out.den.ref.unit ).ok )
    return QStringLiteral( "synthetic_unit_unsupported" );
  if( out.ac.ref.depthReference != out.den.ref.depthReference )
    return QStringLiteral( "synthetic_depth_reference_mismatch" );
  if( out.ac.sampleCount != out.den.sampleCount )
    return QStringLiteral( "synthetic_axis_mismatch" );
  if( out.ac.ref.wellboreKey != out.den.ref.wellboreKey )
    return QStringLiteral( "synthetic_wellbore_mismatch" );

  const QString paramErr =
      decodeParameters( arguments.value( QStringLiteral( "parameters" ) ), &out.rickerHz, &out.parameters );
  if( !paramErr.isEmpty() )
    return paramErr;

  out.hasPrepareInputs = true;
  *request = out;
  return {};
}

QString decodeSyntheticReadRequest( const QJsonObject &arguments, SyntheticReadRequest *request )
{
  if( hasForbiddenAuthorityKey( arguments ) )
    return QStringLiteral( "untrusted_authority" );
  static const QSet<QString> allowed{ QStringLiteral( "operation_id" ), QStringLiteral( "first_sample" ),
                                      QStringLiteral( "sample_count" ), QStringLiteral( "cursor" ) };
  for( auto it = arguments.constBegin(); it != arguments.constEnd(); ++it )
    if( !allowed.contains( it.key() ) )
      return QStringLiteral( "invalid_request_shape" );

  const QJsonValue opVal = arguments.value( QStringLiteral( "operation_id" ) );
  if( !opVal.isString() || !isOpaqueId( opVal.toString() ) )
    return QStringLiteral( "operation_not_found" );

  SyntheticReadRequest out;
  out.operationId = opVal.toString();
  out.hasFirstSample = arguments.contains( QStringLiteral( "first_sample" ) );
  out.hasSampleCount = arguments.contains( QStringLiteral( "sample_count" ) );
  if( arguments.contains( QStringLiteral( "cursor" ) ) )
  {
    if( out.hasFirstSample )
      return QStringLiteral( "cursor_conflicts_with_first_sample" );
    const QJsonValue c = arguments.value( QStringLiteral( "cursor" ) );
    if( !c.isString() || !detail::plainText( c.toString(), 4096 ) )
      return QStringLiteral( "invalid_cursor" );
    out.cursor = c.toString();
  }
  if( out.hasFirstSample &&
      !strictInt( arguments.value( QStringLiteral( "first_sample" ) ), 0, kMaxOutputSamples - 1, &out.firstSample ) )
    return QStringLiteral( "synthetic_window_out_of_range" );
  if( out.hasSampleCount &&
      !strictInt( arguments.value( QStringLiteral( "sample_count" ) ), 1, kMaxReadSamples, &out.sampleCount ) )
    return QStringLiteral( "invalid_page_budget" );

  *request = out;
  return {};
}

} // namespace paleo::synthetic_atom

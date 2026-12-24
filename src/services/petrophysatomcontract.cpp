// 层：数据
// services/petrophysatomcontract.cpp — 单位词表、input_ref、请求解码与冻结计划建立
//（计划 JSON 往返/校验/事实/估算见 petrophysatomplan.cpp）。
#include "petrophysatomcontract.h"
#include "algorithmcontract.h"
#include "domain/wellnumeric.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QSet>

#include <cmath>
#include <limits>

namespace paleo::petrophys_atom
{

namespace
{

constexpr int kMaxUnitLength = 32;
constexpr int kMaxParamText = 64;

QString key( const char *name )
{
  return QString::fromLatin1( name );
}

bool unknownWord( const QString &text )
{
  static const QSet<QString> words{ QStringLiteral( "unknown" ), QStringLiteral( "unspecified" ),
                                    QStringLiteral( "undefined" ), QStringLiteral( "?" ),
                                    QStringLiteral( "n/a" ), QStringLiteral( "na" ) };
  return text.isEmpty() || words.contains( text.toCaseFolded() );
}

bool finiteNumber( const QJsonValue &value, double *number )
{
  if( !value.isDouble() || !std::isfinite( value.toDouble() ) )
    return false;
  if( number )
    *number = value.toDouble();
  return true;
}

bool trimmedString( const QJsonValue &value, int maximum )
{
  return value.isString() && isBoundedText( value.toString(), maximum );
}

// 单个角色的声明单位解析（v1 闭合词表；空/未知 → Unknown）。
UnitResolution roleUnit( Role role, const QString &unit )
{
  switch( role )
  {
  case Role::GR:
    return resolveResponseUnit( unit );
  case Role::RHOB:
    return resolveDensityUnit( unit );
  case Role::NPHI:
  case Role::PHI:
    return resolvePorosityUnit( unit );
  case Role::DT:
    return resolveAcousticUnit( unit );
  case Role::RT:
    return resolveResistivityUnit( unit );
  }
  return {};
}

// 规范常数与核前提（曲线与常数换算到同一核单位之后再比较）。空串 = 通过。
QString resolveCanonical( const CurveRequest &request, const QVector<UnitResolution> &units,
                          QVariantMap *canonical )
{
  const auto fail = []( const QString &code ) { return code; };
  const QVariantMap &params = request.parameters;
  const auto number = [&]( const char *name, double *out ) {
    return finiteNumber( QJsonValue::fromVariant( params.value( key( name ) ) ), out );
  };
  const auto text = [&]( const char *name ) { return params.value( key( name ) ).toString(); };
  QVariantMap out;
  const Formula formula = request.formula;
  if( isVshFormula( formula ) )
  {
    out.insert( key( key::kGrBaselineMode ), text( key::kGrBaselineMode ) );
    out.insert( QStringLiteral( "GR_UNIT" ), units.first().canonicalUnit );
    if( text( key::kGrBaselineMode ) == QLatin1String( kBaselineFixed ) )
    {
      double grMin = 0.0, grMax = 0.0;
      if( !number( key::kGrMin, &grMin ) || !number( key::kGrMax, &grMax ) || !( grMax > grMin ) )
        return fail( QStringLiteral( "petrophysics_param_invalid" ) );
      out.insert( QStringLiteral( "GR_MIN" ), grMin );
      out.insert( QStringLiteral( "GR_MAX" ), grMax );
    }
  }
  if( formula == Formula::PhiDensity || ( formula == Formula::SwArchie && request.archieInlineDensity ) )
  {
    const UnitResolution fluid = resolveDensityUnit( text( key::kDensityUnit ) );
    double rhoMa = 0.0, rhoFluid = 0.0;
    if( fluid.family == UnitFamily::Unknown || !number( key::kRhoMa, &rhoMa ) ||
        !number( key::kRhoFluid, &rhoFluid ) )
      return fail( QStringLiteral( "petrophysics_param_invalid" ) );
    const double ma = rhoMa * fluid.scale, fl = rhoFluid * fluid.scale;
    if( !std::isfinite( ma ) || !std::isfinite( fl ) || !( ma > fl ) ) // 核前提 ρma > ρf
      return fail( QStringLiteral( "petrophysics_param_invalid" ) );
    out.insert( QStringLiteral( "RHO_MA" ), ma );
    out.insert( QStringLiteral( "RHO_FLUID" ), fl );
    out.insert( QStringLiteral( "DENSITY_UNIT_CANONICAL" ), QStringLiteral( "g/cc" ) );
  }
  if( formula == Formula::PhiNeutron )
    out.insert( QStringLiteral( "NEUTRON_INPUT_PERCENT" ), units.first().family == UnitFamily::Percent );
  if( formula == Formula::PhiSonicWyllie )
  {
    const UnitResolution sonic = resolveAcousticUnit( text( key::kSonicUnit ) );
    double dtMa = 0.0, dtFluid = 0.0, cp = 0.0;
    if( sonic.family == UnitFamily::Unknown || !number( key::kDtMa, &dtMa ) ||
        !number( key::kDtFluid, &dtFluid ) || !number( key::kCp, &cp ) )
      return fail( QStringLiteral( "petrophysics_param_invalid" ) );
    const double ma = dtMa * sonic.scale, fluid = dtFluid * sonic.scale;
    // 核前提 Δtf > Δtma 且 Cp ≥ 1（与 phiSonicWyllie 同强度）
    if( !std::isfinite( ma ) || !std::isfinite( fluid ) || !( fluid > ma ) || !( cp >= 1.0 ) )
      return fail( QStringLiteral( "petrophysics_param_invalid" ) );
    out.insert( QStringLiteral( "DT_MA" ), ma );
    out.insert( QStringLiteral( "DT_FLUID" ), fluid );
    out.insert( QStringLiteral( "SONIC_UNIT_CANONICAL" ), QStringLiteral( "us/m" ) );
    out.insert( key( key::kCp ), cp );
  }
  if( formula == Formula::SwArchie )
  {
    double a = 0.0, m = 0.0, n = 0.0, rw = 0.0;
    if( !number( key::kArchieA, &a ) || !number( key::kArchieM, &m ) || !number( key::kArchieN, &n ) ||
        !number( key::kRw, &rw ) || !( a > 0.0 ) || !( m > 0.0 ) || !( n > 0.0 ) || !( rw > 0.0 ) )
      return fail( QStringLiteral( "petrophysics_param_invalid" ) );
    out.insert( QStringLiteral( "ARCHIE_A" ), a );
    out.insert( QStringLiteral( "ARCHIE_M" ), m );
    out.insert( QStringLiteral( "ARCHIE_N" ), n );
    out.insert( QStringLiteral( "RW" ), rw );
    out.insert( QStringLiteral( "RESISTIVITY_UNIT" ), units.first().canonicalUnit );
    if( !request.archieInlineDensity )
      out.insert( QStringLiteral( "POROSITY_INPUT_PERCENT" ), units.last().family == UnitFamily::Percent );
  }
  out.insert( QStringLiteral( "OUTPUT_UNIT" ), QString::fromLatin1( kOutputUnit ) );
  *canonical = out;
  return {};
}

QString checkSemantics( const CurveRequest &request, QVector<UnitResolution> *units,
                        QVariantMap *canonical )
{
  const auto fail = []( const QString &code ) { return code; };
  const QVector<Role> roles = rolesForFormula( request.formula, request.archieInlineDensity );
  units->clear();
  QString reference;
  bool first = true;
  QSet<QString> sources, bores;
  bool allKeyed = true;
  for( int i = 0; i < request.roles.size(); ++i )
  {
    const InputRef &ref = request.roles.at( i );
    if( ref.depthType != QLatin1String( "MD" ) ) // 字段名 DEPT/MD 不构成语义
      return fail( QStringLiteral( "petrophysics_depth_unsupported" ) );
    if( resolveDepthUnit( ref.depthUnit ).family == UnitFamily::Unknown )
      return fail( QStringLiteral( "petrophysics_depth_unit_unsupported" ) );
    if( !isBoundedText( ref.depthReference, kMaxParamText ) || unknownWord( normalizeUnit( ref.depthReference ) ) )
      return fail( QStringLiteral( "petrophysics_depth_reference_required" ) );
    if( first )
    {
      reference = normalizeUnit( ref.depthReference );
      first = false;
    }
    else if( reference != normalizeUnit( ref.depthReference ) )
      return fail( QStringLiteral( "petrophysics_depth_reference_mismatch" ) );
    if( request.sampleCount < 1 || request.sampleCount > kMaxSamplesPerRole ||
        request.firstSample < 0 || request.firstSample > ref.totalSamples - request.sampleCount )
      return fail( QStringLiteral( "petrophysics_window_out_of_range" ) );
    const UnitResolution unit = roleUnit( roles.at( i ), ref.unit );
    if( unit.family == UnitFamily::Unknown )
      return fail( QStringLiteral( "petrophysics_unit_unsupported" ) );
    units->append( unit );
    sources.insert( QString::number( ref.source.sourceId ) );
    allKeyed = allKeyed && !ref.wellboreKey.isEmpty();
    if( !ref.wellboreKey.isEmpty() )
      bores.insert( ref.wellboreKey );
  }
  // 井支键只能全有且一致：跨来源合成必须证明同一已确认井支；同一次请求里
  // 有键/无键混用是自相矛盾的声称，同样不受理（全部无键的单源 = 如实记录未确认）。
  if( bores.size() > 1 || ( !bores.isEmpty() && !allKeyed ) ||
      ( sources.size() > 1 && !( allKeyed && bores.size() == 1 ) ) )
    return fail( QStringLiteral( "petrophysics_wellbore_unconfirmed" ) );
  const QVariantMap &params = request.parameters;
  const auto text = [&]( const char *name ) { return params.value( key( name ) ).toString(); };
  if( isVshFormula( request.formula ) && text( key::kGrBaselineMode ) == QLatin1String( kBaselineFixed ) )
  {
    // 固定基线必须与实际 GR 曲线的已声明单位一致；API/计数率等不可互换。
    if( normalizeUnit( text( key::kGrBaselineUnit ) ) != units->first().canonicalUnit )
      return fail( QStringLiteral( "petrophysics_unit_conflict" ) );
  }
  if( request.formula == Formula::PhiDensity || ( request.formula == Formula::SwArchie && request.archieInlineDensity ) )
  {
    if( resolveDensityUnit( text( key::kDensityUnit ) ).family == UnitFamily::Unknown )
      return fail( QStringLiteral( "petrophysics_unit_unsupported" ) );
  }
  if( request.formula == Formula::PhiNeutron &&
      resolvePorosityUnit( text( key::kNeutronUnit ) ).family != units->first().family )
    return fail( QStringLiteral( "petrophysics_unit_conflict" ) );
  if( request.formula == Formula::PhiSonicWyllie &&
      resolveAcousticUnit( text( key::kSonicUnit ) ).family == UnitFamily::Unknown )
    return fail( QStringLiteral( "petrophysics_unit_unsupported" ) );
  if( request.formula == Formula::SwArchie )
  {
    if( resolveResistivityUnit( text( key::kRwUnit ) ).family != units->first().family )
      return fail( QStringLiteral( "petrophysics_unit_conflict" ) );
    if( !request.archieInlineDensity &&
        resolvePorosityUnit( text( key::kPorosityUnit ) ).family != units->last().family )
      return fail( QStringLiteral( "petrophysics_unit_conflict" ) );
  }
  QVariantMap resolved;
  const QString code = resolveCanonical( request, *units, &resolved );
  if( !code.isEmpty() )
    return code;
  if( canonical )
    *canonical = resolved;
  return {};
}

// 公式参数：闭合键集、条件必填/禁止、类型与值域、AlgorithmSpec 默认值。空串 = 通过。
QString decodeParameters( const QJsonObject &parameters, CurveRequest *request )
{
  const auto fail = []( const QString &code ) { return code; };
  const auto invalid = [] { return QStringLiteral( "petrophysics_param_invalid" ); };
  Formula formula = Formula::VshLinear;
  if( !parameters.contains( QLatin1String( key::kFormula ) ) )
    return fail( QStringLiteral( "petrophysics_param_missing" ) );
  if( !parameters.value( key::kFormula ).isString() ||
      !formulaFromId( parameters.value( key::kFormula ).toString(), &formula ) )
    return fail( invalid() );
  bool inlineDensity = false;
  QString baselineMode;
  if( formula == Formula::SwArchie )
  {
    const QJsonValue source = parameters.value( key::kArchiePorositySource );
    if( !source.isString() )
      return fail( invalid() );
    if( source.toString() == QLatin1String( kPorosityDensityInline ) )
      inlineDensity = true;
    else if( source.toString() != QLatin1String( kPorosityPhiCurve ) )
      return fail( invalid() );
  }
  if( isVshFormula( formula ) )
  {
    const QJsonValue mode = parameters.value( key::kGrBaselineMode );
    if( !mode.isString() )
      return fail( invalid() );
    baselineMode = mode.toString();
    if( baselineMode != QLatin1String( kBaselineFixed ) && baselineMode != QLatin1String( kBaselineWindowExtrema ) )
      return fail( invalid() );
  }
  const QStringList applicable = applicableParams( formula, inlineDensity );
  const QStringList optional = optionalParams();
  bool modeOk = false;
  const QStringList required = requiredParams( formula, inlineDensity, baselineMode, &modeOk );
  if( !modeOk )
    return fail( invalid() );
  for( auto it = parameters.constBegin(); it != parameters.constEnd(); ++it )
    if( !applicable.contains( it.key() ) )
      return fail( QStringLiteral( "petrophysics_param_unknown" ) );
  for( const QString &name : applicable )
  {
    const bool present = parameters.contains( name );
    if( required.contains( name ) && !present )
      return fail( QStringLiteral( "petrophysics_param_missing" ) );
    // 非必填且无合同默认值的键（另一模式的参数）出现即冲突，不静默忽略。
    if( !required.contains( name ) && !optional.contains( name ) && present )
      return fail( QStringLiteral( "petrophysics_param_conflict" ) );
  }
  static const QSet<QString> numeric{ QString::fromLatin1( key::kGrMin ), QString::fromLatin1( key::kGrMax ),
                                      QString::fromLatin1( key::kRhoMa ), QString::fromLatin1( key::kRhoFluid ),
                                      QString::fromLatin1( key::kDtMa ), QString::fromLatin1( key::kDtFluid ),
                                      QString::fromLatin1( key::kCp ), QString::fromLatin1( key::kArchieA ),
                                      QString::fromLatin1( key::kArchieM ), QString::fromLatin1( key::kArchieN ),
                                      QString::fromLatin1( key::kRw ), QString::fromLatin1( key::kQcLo ),
                                      QString::fromLatin1( key::kQcHi ) };
  static const QSet<QString> flags{ QString::fromLatin1( key::kQcBandEnabled ), QString::fromLatin1( key::kSwClampToOne ) };
  const int descriptionMax = QString::fromLatin1( key::kOutputDescription ).size();
  for( auto it = parameters.constBegin(); it != parameters.constEnd(); ++it )
  {
    if( numeric.contains( it.key() ) )
    {
      if( !( it.value().isDouble() && std::isfinite( it.value().toDouble() ) ) )
        return fail( invalid() );
    }
    else if( !trimmedString( it.value(), it.key().size() == descriptionMax &&
                                         it.key() == QString::fromLatin1( key::kOutputDescription )
                                     ? kMaxTextLength
                                     : kMaxParamText ) )
      return fail( invalid() );
    if( flags.contains( it.key() ) && it.value().toString() != QLatin1String( "true" ) &&
        it.value().toString() != QLatin1String( "false" ) )
      return fail( invalid() );
  }
  if( !isValidMnemonic( parameters.value( key::kOutputMnemonic ).toString() ) )
    return fail( QStringLiteral( "petrophysics_mnemonic_invalid" ) );
  // AlgorithmSpec 单源：类型/值域/枚举复核并补合同默认值。
  const ValidatedParams validated =
      validateAndFillParams( QLatin1String( kAlgorithmId ), kAlgorithmContractVersion, parameters.toVariantMap() );
  if( !validated.ok )
    return fail( invalid() );
  // AlgorithmSpec 的合同默认值按能力整表补齐；不属于本公式的键不进入有效参数。
  QVariantMap effective = validated.effective;
  for( auto it = effective.begin(); it != effective.end(); )
  {
    if( applicable.contains( it.key() ) )
      ++it;
    else
      it = effective.erase( it );
  }
  const double cp = effective.value( key::kCp ).toDouble();
  if( formula == Formula::PhiSonicWyllie && !( cp >= 1.0 ) )
    return fail( invalid() );
  if( !( effective.value( key::kQcLo ).toDouble() < effective.value( key::kQcHi ).toDouble() ) )
    return fail( invalid() );
  request->formula = formula;
  request->archieInlineDensity = inlineDensity;
  request->parameters = effective;
  return {};
}

} // namespace

QString normalizeUnit( const QString &unit )
{
  QString normalized = unit.trimmed().toUpper();
  while( normalized.endsWith( QLatin1Char( '.' ) ) )
    normalized.chop( 1 );
  return normalized.trimmed();
}

UnitResolution resolveDepthUnit( const QString &unit )
{
  const std::optional<double> scale = wellnumeric::depthScaleToMetres( unit );
  if( !scale || !( *scale > 0.0 ) || !std::isfinite( *scale ) )
    return {};
  UnitResolution out;
  out.family = *scale == 1.0 ? UnitFamily::DepthMetre : UnitFamily::DepthFoot;
  out.scale = *scale;
  out.canonicalUnit = QStringLiteral( "m" );
  return out;
}

UnitResolution resolveDensityUnit( const QString &unit )
{
  // wellnumeric 对空单位按 g/cc 的遗留假设不对外部合同放行。
  const std::optional<double> scale = wellnumeric::densityScaleToGPerCc( unit );
  if( normalizeUnit( unit ).isEmpty() || !scale || !( *scale > 0.0 ) || !std::isfinite( *scale ) )
    return {};
  UnitResolution out;
  out.family = *scale == 1.0 ? UnitFamily::DensityGPerCc : UnitFamily::DensityKgPerM3;
  out.scale = *scale;
  out.canonicalUnit = QStringLiteral( "g/cc" );
  return out;
}

UnitResolution resolveAcousticUnit( const QString &unit )
{
  const std::optional<double> scale = wellnumeric::acousticScaleToUsPerM( unit );
  if( normalizeUnit( unit ).isEmpty() || !scale || !( *scale > 0.0 ) || !std::isfinite( *scale ) )
    return {};
  UnitResolution out;
  out.family = *scale == 1.0 ? UnitFamily::AcousticUsPerM : UnitFamily::AcousticUsPerFt;
  out.scale = *scale;
  out.canonicalUnit = QStringLiteral( "us/m" );
  return out;
}

UnitResolution resolvePorosityUnit( const QString &unit )
{
  const QString normalized = normalizeUnit( unit );
  static const QSet<QString> percent{ QStringLiteral( "%" ), QStringLiteral( "PERCENT" ), QStringLiteral( "PCT" ),
                                      QStringLiteral( "PU" ) };
  static const QSet<QString> fraction{ QStringLiteral( "V/V" ), QStringLiteral( "DEC" ), QStringLiteral( "DECIMAL" ),
                                       QStringLiteral( "FRACTION" ) };
  UnitResolution out;
  if( percent.contains( normalized ) )
    out.family = UnitFamily::Percent;
  else if( fraction.contains( normalized ) )
    out.family = UnitFamily::Fraction;
  else
    return {};
  out.scale = 1.0;
  out.canonicalUnit = out.family == UnitFamily::Percent ? QStringLiteral( "%" ) : QString::fromLatin1( kOutputUnit );
  return out;
}

UnitResolution resolveResistivityUnit( const QString &unit )
{
  const QString normalized = normalizeUnit( unit );
  static const QSet<QString> metre{ QStringLiteral( "OHM.M" ), QStringLiteral( "OHMM" ), QStringLiteral( "OHM-M" ) };
  static const QSet<QString> foot{ QStringLiteral( "OHM.FT" ), QStringLiteral( "OHMFT" ), QStringLiteral( "OHM-FT" ) };
  UnitResolution out;
  if( metre.contains( normalized ) )
  {
    out.family = UnitFamily::ResistivityMetre;
    out.canonicalUnit = QStringLiteral( "ohm.m" );
  }
  else if( foot.contains( normalized ) )
  {
    out.family = UnitFamily::ResistivityFoot;
    out.canonicalUnit = QStringLiteral( "ohm.ft" );
  }
  else
    return {};
  out.scale = 1.0; // 比值 Rw/Rt 只要求同族，不换算
  return out;
}

UnitResolution resolveResponseUnit( const QString &unit )
{
  const QString normalized = normalizeUnit( unit );
  if( unknownWord( normalized ) || normalized.size() > kMaxUnitLength )
    return {};
  UnitResolution out;
  out.family = UnitFamily::Response;
  out.scale = 1.0;
  out.canonicalUnit = normalized;
  return out;
}

bool isDecimalId( const QString &text, qlonglong *value, bool allowZero )
{
  if( text.isEmpty() || text.size() > 18 || ( text.size() > 1 && text.at( 0 ) == QLatin1Char( '0' ) ) )
    return false;
  for( const QChar c : text )
    if( c < QLatin1Char( '0' ) || c > QLatin1Char( '9' ) )
      return false;
  bool ok = false;
  const qlonglong parsed = text.toLongLong( &ok );
  if( !ok || ( !allowZero && parsed <= 0 ) )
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
    if( !c.isLetterOrNumber() && c != QLatin1Char( '-' ) && c != QLatin1Char( '_' ) )
      return false;
  return true;
}

bool isValidMnemonic( const QString &mnemonic )
{
  // DEPT 是输出 LAS 的深度道名：成果助记符不得占用它（否则文件里出现两条同名曲线）。
  if( mnemonic.isEmpty() || mnemonic.size() > kMaxMnemonicLength ||
      mnemonic.compare( QLatin1String( "DEPT" ), Qt::CaseInsensitive ) == 0 )
    return false;
  for( const QChar c : mnemonic )
  {
    const char16_t u = c.unicode();
    const bool ok = ( u >= 'a' && u <= 'z' ) || ( u >= 'A' && u <= 'Z' ) || ( u >= '0' && u <= '9' ) || u == '_';
    if( !ok )
      return false;
  }
  return true;
}

bool isBoundedText( const QString &text, int maximum )
{
  if( text.isEmpty() || text.size() > maximum || text.trimmed() != text )
    return false;
  for( const QChar c : text )
    if( c.unicode() < 0x20 || c.unicode() == 0x7f )
      return false;
  return true;
}

bool parseInputRef( const QJsonObject &json, const document::WellRef &well, InputRef *ref, QString *code )
{
  const auto fail = [code]( const QString &value ) {
    if( code )
      *code = value;
    return false;
  };
  static const QStringList required{ QStringLiteral( "source_ref" ), QStringLiteral( "source_version_id" ),
                                     QStringLiteral( "well_id" ), QStringLiteral( "log_set_id" ),
                                     QStringLiteral( "curve_id" ), QStringLiteral( "unit" ),
                                     QStringLiteral( "depth_type" ), QStringLiteral( "depth_unit" ),
                                     QStringLiteral( "depth_reference" ), QStringLiteral( "total_samples" ) };
  const bool keyed = json.contains( QStringLiteral( "wellbore_key" ) );
  if( json.size() != required.size() + ( keyed ? 1 : 0 ) )
    return fail( QStringLiteral( "petrophysics_input_ref_invalid" ) );
  for( const QString &name : required )
    if( !json.contains( name ) )
      return fail( QStringLiteral( "petrophysics_input_ref_invalid" ) );
  InputRef out;
  const QJsonValue source = json.value( QStringLiteral( "source_ref" ) );
  if( !source.isObject() || !document::sourceRefFromJson( source.toObject(), out.source ) ||
      document::sourceRefJson( out.source ) != source.toObject() ||
      out.source.documentId != well.documentId )
    return fail( QStringLiteral( "petrophysics_input_ref_invalid" ) );
  const QJsonValue version = json.value( QStringLiteral( "source_version_id" ) );
  if( !isBoundedText( version.toString(), 256 ) || !version.isString() )
    return fail( QStringLiteral( "petrophysics_input_ref_invalid" ) );
  out.sourceVersionId = version.toString();
  qlonglong ids[4] = { 0, 0, 0, 0 };
  const char *names[4] = { "well_id", "log_set_id", "curve_id", "total_samples" };
  for( int i = 0; i < 4; ++i )
  {
    const QJsonValue value = json.value( QLatin1String( names[i] ) );
    if( !value.isString() || !isDecimalId( value.toString(), &ids[i], i == 3 ) )
      return fail( QStringLiteral( "petrophysics_input_ref_invalid" ) );
  }
  out.wellId = ids[0];
  out.logSetId = ids[1];
  out.curveId = ids[2];
  out.totalSamples = ids[3];
  if( out.wellId != well.modelWellId )
    return fail( QStringLiteral( "petrophysics_well_mismatch" ) );
  const char *texts[4] = { "unit", "depth_type", "depth_unit", "depth_reference" };
  QString *targets[4] = { &out.unit, &out.depthType, &out.depthUnit, &out.depthReference };
  for( int i = 0; i < 4; ++i )
  {
    const QJsonValue value = json.value( QLatin1String( texts[i] ) );
    // 声明值可为空（语义是否充分由 checkSemantics 判定），但须是短纯文本。
    if( !value.isString() || value.toString().size() > kMaxParamText ||
        value.toString().contains( QChar( 0 ) ) || value.toString().trimmed() != value.toString() )
      return fail( QStringLiteral( "petrophysics_input_ref_invalid" ) );
    *targets[i] = value.toString();
  }
  if( keyed )
  {
    const QJsonValue bore = json.value( QStringLiteral( "wellbore_key" ) );
    if( !bore.isString() || !document::validWellboreKey( bore.toString() ) )
      return fail( QStringLiteral( "petrophysics_input_ref_invalid" ) );
    out.wellboreKey = bore.toString();
  }
  *ref = out;
  if( code )
    code->clear();
  return true;
}

QJsonObject inputRefJson( const InputRef &ref )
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

QString decodeCurveRequest( const QJsonObject &arguments, CurveRequest *request )
{
  const auto fail = []( const QString &code ) { return code; };
  *request = CurveRequest{};
  for( const char *authority : { "actor", "approved", "caller_scope" } )
    if( arguments.contains( QLatin1String( authority ) ) )
      return fail( QStringLiteral( "untrusted_authority" ) );
  if( arguments.contains( QStringLiteral( "contract_version" ) ) )
  {
    const QJsonValue version = arguments.value( QStringLiteral( "contract_version" ) );
    if( !version.isDouble() || version.toDouble() != 1.0 )
      return fail( QStringLiteral( "unsupported_version" ) );
  }
  if( arguments.contains( QStringLiteral( "binding_mode" ) ) &&
      arguments.value( QStringLiteral( "binding_mode" ) ).toString() != QLatin1String( "pinned-value" ) )
    return fail( QStringLiteral( "binding_mode_unsupported_in_v1" ) );
  if( !arguments.value( QStringLiteral( "publish_intent" ) ).isString() )
    return fail( QStringLiteral( "petrophysics_phase_invalid" ) );
  const QString phase = arguments.value( QStringLiteral( "publish_intent" ) ).toString();
  if( phase != QLatin1String( "prepare" ) && phase != QLatin1String( "compute-only" ) &&
      phase != QLatin1String( "publish" ) )
    return fail( QStringLiteral( "petrophysics_phase_invalid" ) );
  const QJsonValue inputsValue = arguments.value( QStringLiteral( "inputs" ) );
  const QJsonValue parametersValue = arguments.value( QStringLiteral( "parameters" ) );
  if( !inputsValue.isObject() || ( !parametersValue.isUndefined() && !parametersValue.isObject() ) )
    return fail( QStringLiteral( "petrophysics_required_inputs" ) );
  const QJsonObject inputs = inputsValue.toObject();
  request->phase = phase;
  if( phase != QLatin1String( "prepare" ) )
  {
    // 继承阶段：唯一输入是持久 operationId；输入/参数不可重述。
    const QJsonValue source = inputs.value( QStringLiteral( "source_operation_id" ) );
    if( inputs.size() != 1 || !source.isString() || !isOpaqueId( source.toString() ) )
      return fail( QStringLiteral( "petrophysics_source_operation_required" ) );
    if( parametersValue.isObject() && !parametersValue.toObject().isEmpty() )
      return fail( QStringLiteral( "petrophysics_parameters_not_inheritable" ) );
    request->sourceOperationId = source.toString();
    return {};
  }
  if( !parametersValue.isObject() )
    return fail( QStringLiteral( "petrophysics_parameters_required" ) );
  static const QSet<QString> allowed{ QStringLiteral( "well_ref" ), QStringLiteral( "roles" ),
                                      QStringLiteral( "driver_role" ), QStringLiteral( "window" ),
                                      QStringLiteral( "processed" ) };
  for( auto it = inputs.constBegin(); it != inputs.constEnd(); ++it )
    if( !allowed.contains( it.key() ) )
      return fail( QStringLiteral( "petrophysics_required_inputs" ) );
  for( const char *name : { "well_ref", "roles", "window", "processed" } )
    if( !inputs.contains( QLatin1String( name ) ) )
      return fail( QStringLiteral( "petrophysics_required_inputs" ) );
  const QJsonObject wellJson = inputs.value( QStringLiteral( "well_ref" ) ).toObject();
  if( !inputs.value( QStringLiteral( "well_ref" ) ).isObject() ||
      !document::wellRefFromJson( wellJson, request->well ) || document::wellRefJson( request->well ) != wellJson ||
      !request->well.modelAvailable )
    return fail( QStringLiteral( "invalid_well_ref" ) );
  const QJsonObject window = inputs.value( QStringLiteral( "window" ) ).toObject();
  const QJsonValue first = window.value( QStringLiteral( "first_sample" ) );
  const QJsonValue count = window.value( QStringLiteral( "sample_count" ) );
  if( !inputs.value( QStringLiteral( "window" ) ).isObject() || window.size() != 2 || !first.isDouble() ||
      !count.isDouble() )
    return fail( QStringLiteral( "petrophysics_invalid_window" ) );
  const double firstNumber = first.toDouble(), countNumber = count.toDouble();
  if( !std::isfinite( firstNumber ) || !std::isfinite( countNumber ) ||
      firstNumber != std::floor( firstNumber ) || countNumber != std::floor( countNumber ) )
    return fail( QStringLiteral( "petrophysics_invalid_window" ) );
  // 先限域再转换：整值检查挡不住 1e300，越界 double→int 是 UB。
  if( firstNumber < -9.0e15 || firstNumber > 9.0e15 || countNumber < 0 ||
      countNumber > double( kMaxSamplesPerRole ) )
    return fail( QStringLiteral( "petrophysics_window_out_of_range" ) );
  request->firstSample = qlonglong( firstNumber );
  request->sampleCount = int( countNumber );
  if( !inputs.value( QStringLiteral( "processed" ) ).isBool() )
    return fail( QStringLiteral( "petrophysics_required_inputs" ) );
  request->processed = inputs.value( QStringLiteral( "processed" ) ).toBool();
  QString code = decodeParameters( parametersValue.toObject(), request );
  if( !code.isEmpty() )
    return code;
  const QJsonValue rolesValue = inputs.value( QStringLiteral( "roles" ) );
  const QVector<Role> expected = rolesForFormula( request->formula, request->archieInlineDensity );
  if( !rolesValue.isObject() || rolesValue.toObject().size() != expected.size() )
    return fail( QStringLiteral( "petrophysics_roles_invalid" ) );
  const QJsonObject roles = rolesValue.toObject();
  for( Role role : expected )
  {
    const QJsonValue ref = roles.value( roleId( role ) );
    InputRef parsed;
    if( !ref.isObject() || !parseInputRef( ref.toObject(), request->well, &parsed, &code ) )
      return fail( code.isEmpty() ? QStringLiteral( "petrophysics_roles_invalid" ) : code );
    request->roles.append( parsed );
  }
  const QJsonValue driver = inputs.value( QStringLiteral( "driver_role" ) );
  Role driverRole = Role::GR;
  if( driver.isUndefined() )
  {
    if( expected.size() != 1 )
      return fail( QStringLiteral( "petrophysics_driver_role_invalid" ) );
    driverRole = expected.first();
  }
  else if( !driver.isString() || !roleFromId( driver.toString(), &driverRole ) || !expected.contains( driverRole ) )
    return fail( QStringLiteral( "petrophysics_driver_role_invalid" ) );
  request->driverRole = driverRole;
  QVector<UnitResolution> units;
  return checkSemantics( *request, &units, nullptr );
}

QString finalizeCurvePlan( const CurveRequest &request, PetrophysCurvePlan *plan )
{
  *plan = PetrophysCurvePlan{};
  QVector<UnitResolution> units;
  QString code = checkSemantics( request, &units, &plan->canonical );
  if( !code.isEmpty() )
    return code;
  plan->well = request.well;
  plan->firstSample = request.firstSample;
  plan->sampleCount = request.sampleCount;
  plan->processed = request.processed;
  plan->formula = request.formula;
  plan->archieInlineDensity = request.archieInlineDensity;
  plan->driverRole = request.driverRole;
  const QVector<Role> roles = rolesForFormula( request.formula, request.archieInlineDensity );
  const int driverIndex = roles.indexOf( request.driverRole );
  const UnitResolution depth = resolveDepthUnit( request.roles.at( driverIndex ).depthUnit );
  // 输出 DEPT 保存驱动角色的已声明 MD 单位（规范 LAS 写法 M / FT）与基准。
  plan->depthUnit = depth.family == UnitFamily::DepthFoot ? QStringLiteral( "FT" ) : QStringLiteral( "M" );
  plan->depthReference = request.roles.at( driverIndex ).depthReference;
  QSet<QString> bores;
  bool allKeyed = true;
  for( const InputRef &ref : request.roles )
  {
    allKeyed = allKeyed && !ref.wellboreKey.isEmpty();
    if( !ref.wellboreKey.isEmpty() )
      bores.insert( ref.wellboreKey );
  }
  const bool confirmed = allKeyed && bores.size() == 1;
  plan->wellboreStatus = confirmed ? QStringLiteral( "confirmed" ) : QStringLiteral( "unconfirmed" );
  plan->wellboreKey = confirmed ? *bores.cbegin() : QString();
  for( int i = 0; i < request.roles.size(); ++i )
  {
    RolePlan role;
    role.role = roles.at( i );
    role.ref = request.roles.at( i );
    role.unit = units.at( i );
    plan->roles.append( role );
  }
  plan->effectiveParameters = request.parameters;
  const QVariantMap &params = request.parameters;
  if( isVshFormula( request.formula ) )
  {
    plan->grBaselineMode = params.value( key::kGrBaselineMode ).toString();
    plan->grBaselineUnit = units.first().canonicalUnit;
    if( plan->grBaselineMode == QLatin1String( kBaselineFixed ) )
    {
      plan->grBaselineMin = plan->canonical.value( QStringLiteral( "GR_MIN" ) ).toDouble();
      plan->grBaselineMax = plan->canonical.value( QStringLiteral( "GR_MAX" ) ).toDouble();
      plan->grBaselineResolved = true;
    }
  }
  plan->qcBandEnabled = params.value( key::kQcBandEnabled ).toString() == QLatin1String( "true" );
  plan->qcLo = params.value( key::kQcLo ).toDouble();
  plan->qcHi = params.value( key::kQcHi ).toDouble();
  plan->outputMnemonic = params.value( key::kOutputMnemonic ).toString();
  plan->outputDescription = params.value( key::kOutputDescription ).toString();
  bool estimateOk = false;
  plan->estimate = estimateCurveResources( plan->roles.size(), plan->sampleCount, &estimateOk );
  if( !estimateOk )
    return QStringLiteral( "petrophysics_budget_exceeded" );
  return validateCurvePlan( *plan, false );
}

} // namespace paleo::petrophys_atom

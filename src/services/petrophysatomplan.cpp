// 层：数据
// services/petrophysatomplan.cpp — 冻结计划的 JSON 往返、一致性校验、摘要、模型可见
// 事实与 checked 资源估算（见 petrophysatomcontract.h）。
#include "petrophysatomcontract.h"
#include "petrophysatom_internal.h"

#include <QCryptographicHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QSet>

#include <cmath>
#include <limits>

namespace paleo::petrophys_atom
{
namespace
{

using detail::key;

constexpr qint64 kSnapshotHeaderBytes = 4096;
constexpr qint64 kLasHeaderBytes = 4096;
constexpr qint64 kLasDepthTextBytes = 32;
constexpr qint64 kLasValueTextBytes = 24;
constexpr qint64 kScratchBytes = 1024 * 1024;
constexpr int kMaxWellName = 256;

bool addChecked( qint64 a, qint64 b, qint64 *out )
{
  if( a < 0 || b < 0 || a > std::numeric_limits<qint64>::max() - b )
    return false;
  *out = a + b;
  return true;
}

bool mulChecked( qint64 a, qint64 b, qint64 *out )
{
  if( a < 0 || b < 0 || ( a != 0 && b > std::numeric_limits<qint64>::max() / a ) )
    return false;
  *out = a * b;
  return true;
}

bool chain( const QVector<qint64> &values, qint64 *out )
{
  qint64 sum = 0;
  for( qint64 value : values )
    if( !addChecked( sum, value, &sum ) )
      return false;
  *out = sum;
  return true;
}

bool countValue( const QJsonValue &value, qint64 maximum, qint64 *out )
{
  if( !value.isDouble() || !std::isfinite( value.toDouble() ) || value.toDouble() != std::floor( value.toDouble() ) ||
      value.toDouble() < 0.0 || value.toDouble() > double( maximum ) )
    return false;
  *out = qint64( value.toDouble() );
  return true;
}

QJsonObject rolePlanJson( const RolePlan &role )
{
  return { { QStringLiteral( "role" ), roleId( role.role ) },
           { QStringLiteral( "ref" ), inputRefJson( role.ref ) },
           { QStringLiteral( "curve_name" ), role.curveName },
           { QStringLiteral( "canonical_unit" ), role.unit.canonicalUnit },
           { QStringLiteral( "unit_scale" ), role.unit.scale },
           { QStringLiteral( "resampled" ), role.resampled },
           { QStringLiteral( "samples" ), double( role.samples ) },
           { QStringLiteral( "missing" ), double( role.missing ) },
           { QStringLiteral( "source_null" ), double( role.sourceNull ) },
           { QStringLiteral( "threshold_anomaly" ), double( role.thresholdAnomaly ) },
           { QStringLiteral( "edited" ), double( role.edited ) },
           { QStringLiteral( "uncovered" ), double( role.uncovered ) },
           { QStringLiteral( "resample_missing" ), double( role.resampleMissing ) } };
}

bool rolePlanFromJson( const QJsonObject &json, const document::WellRef &well, RolePlan *role, QString *code )
{
  const auto fail = [code]( const QString &value ) {
    if( code )
      *code = value;
    return false;
  };
  static const QStringList keys{ QStringLiteral( "role" ),      QStringLiteral( "ref" ),
                                 QStringLiteral( "curve_name" ), QStringLiteral( "canonical_unit" ),
                                 QStringLiteral( "unit_scale" ),  QStringLiteral( "resampled" ),
                                 QStringLiteral( "samples" ),    QStringLiteral( "missing" ),
                                 QStringLiteral( "source_null" ), QStringLiteral( "threshold_anomaly" ),
                                 QStringLiteral( "edited" ),     QStringLiteral( "uncovered" ),
                                 QStringLiteral( "resample_missing" ) };
  if( json.size() != keys.size() )
    return fail( QStringLiteral( "petrophysics_invalid_plan" ) );
  for( const QString &name : keys )
    if( !json.contains( name ) )
      return fail( QStringLiteral( "petrophysics_invalid_plan" ) );
  RolePlan out;
  Role parsedRole = Role::GR;
  if( !json.value( QStringLiteral( "role" ) ).isString() ||
      !roleFromId( json.value( QStringLiteral( "role" ) ).toString(), &parsedRole ) )
    return fail( QStringLiteral( "petrophysics_invalid_plan" ) );
  out.role = parsedRole;
  QString refCode;
  if( !json.value( QStringLiteral( "ref" ) ).isObject() ||
      !parseInputRef( json.value( QStringLiteral( "ref" ) ).toObject(), well, &out.ref, &refCode ) )
    return fail( QStringLiteral( "petrophysics_invalid_plan" ) );
  out.curveName = json.value( QStringLiteral( "curve_name" ) ).toString();
  // 单位解析不持久化族别：按角色与声明单位重算，再与持久化的规范单位/系数对账。
  switch( parsedRole )
  {
  case Role::GR:
    out.unit = resolveResponseUnit( out.ref.unit );
    break;
  case Role::RHOB:
    out.unit = resolveDensityUnit( out.ref.unit );
    break;
  case Role::NPHI:
  case Role::PHI:
    out.unit = resolvePorosityUnit( out.ref.unit );
    break;
  case Role::DT:
    out.unit = resolveAcousticUnit( out.ref.unit );
    break;
  case Role::RT:
    out.unit = resolveResistivityUnit( out.ref.unit );
    break;
  }
  if( out.unit.family == UnitFamily::Unknown ||
      json.value( QStringLiteral( "canonical_unit" ) ).toString() != out.unit.canonicalUnit ||
      !json.value( QStringLiteral( "unit_scale" ) ).isDouble() ||
      json.value( QStringLiteral( "unit_scale" ) ).toDouble() != out.unit.scale ||
      !json.value( QStringLiteral( "resampled" ) ).isBool() )
    return fail( QStringLiteral( "petrophysics_invalid_plan" ) );
  out.resampled = json.value( QStringLiteral( "resampled" ) ).toBool();
  struct
  {
    const char *name;
    qint64 RolePlan::*member;
  } counts[] = { { "samples", &RolePlan::samples },
                 { "missing", &RolePlan::missing },
                 { "source_null", &RolePlan::sourceNull },
                 { "threshold_anomaly", &RolePlan::thresholdAnomaly },
                 { "edited", &RolePlan::edited },
                 { "uncovered", &RolePlan::uncovered },
                 { "resample_missing", &RolePlan::resampleMissing } };
  for( const auto &count : counts )
    if( !countValue( json.value( QLatin1String( count.name ) ), kMaxSamplesPerRole, &( out.*( count.member ) ) ) )
      return fail( QStringLiteral( "petrophysics_invalid_plan" ) );
  *role = out;
  return true;
}

// 规范常数满足核前提（与 petrophysatomcontract.cpp 的运行前校验同口径）。
QString checkCanonical( const PetrophysCurvePlan &plan )
{
  const auto fail = [] { return QStringLiteral( "petrophysics_invalid_plan" ); };
  const QVariantMap &c = plan.canonical;
  const auto number = [&]( const char *name, double *out ) {
    const QVariant value = c.value( key( name ) );
    if( value.userType() != QMetaType::Double && value.userType() != QMetaType::Float &&
        value.userType() != QMetaType::Int && value.userType() != QMetaType::LongLong )
      return false;
    *out = value.toDouble();
    return std::isfinite( *out );
  };
  const Formula formula = plan.formula;
  if( c.value( QStringLiteral( "OUTPUT_UNIT" ) ).toString() != QLatin1String( kOutputUnit ) )
    return fail();
  if( isVshFormula( formula ) )
  {
    const QString mode = c.value( key::kGrBaselineMode ).toString();
    if( c.value( key::kGrBaselineMode ).userType() != QMetaType::QString )
      return fail();
    if( mode == QLatin1String( kBaselineFixed ) )
    {
      double lo = 0.0, hi = 0.0;
      if( !number( "GR_MIN", &lo ) || !number( "GR_MAX", &hi ) || !( hi > lo ) )
        return fail();
    }
    else if( mode != QLatin1String( kBaselineWindowExtrema ) )
      return fail();
  }
  if( formula == Formula::PhiDensity || ( formula == Formula::SwArchie && plan.archieInlineDensity ) )
  {
    double ma = 0.0, fluid = 0.0;
    if( !number( "RHO_MA", &ma ) || !number( "RHO_FLUID", &fluid ) || !( ma > fluid ) )
      return fail();
  }
  if( formula == Formula::PhiSonicWyllie )
  {
    double ma = 0.0, fluid = 0.0, cp = 0.0;
    if( !number( "DT_MA", &ma ) || !number( "DT_FLUID", &fluid ) || !( fluid > ma ) ||
        !number( key::kCp, &cp ) || !( cp >= 1.0 ) )
      return fail();
  }
  if( formula == Formula::SwArchie )
  {
    double a = 0.0, m = 0.0, n = 0.0, rw = 0.0;
    if( !number( "ARCHIE_A", &a ) || !number( "ARCHIE_M", &m ) || !number( "ARCHIE_N", &n ) ||
        !number( "RW", &rw ) || !( a > 0.0 ) || !( m > 0.0 ) || !( n > 0.0 ) || !( rw > 0.0 ) )
      return fail();
  }
  return {};
}

} // namespace

QString petrophysSnapshotRelativePath( const QString &sha256 )
{
  return QStringLiteral( ".paleo/capability-ops/petrophys-snapshots/" ) + sha256 + QStringLiteral( "/curves.bin" );
}

QVariantMap estimateCurveResources( int roleCount, int samples, bool *ok )
{
  const auto fail = [ok]( QVariantMap *out ) {
    if( ok )
      *ok = false;
    *out = {};
    return QVariantMap{};
  };
  QVariantMap out;
  qint64 sampleBytes = 0, alignedBytes = 0, snapshotBytes = 0, lasBytes = 0, outputBytes = 0, peakBytes = 0;
  qint64 term = 0, perRole = 0, rows = 0;
  if( !ok )
    return out;
  *ok = false;
  if( roleCount < 1 || roleCount > kMaxRoles || samples < 1 || samples > kMaxSamplesPerRole )
    return fail( &out );
  // SDK 向量：depths/raw/values/quality（+ 2× 容量）。
  if( !mulChecked( 4 * 8 + 1, 2, &term ) || !mulChecked( term, roleCount, &perRole ) ||
      !mulChecked( perRole, samples, &sampleBytes ) )
    return fail( &out );
  // 对齐后：驱动轴 + 每角色规范值（f64）与质量位（u8）。
  if( !mulChecked( roleCount, 9, &perRole ) || !addChecked( 8, perRole, &rows ) ||
      !mulChecked( rows, samples, &alignedBytes ) )
    return fail( &out );
  if( !mulChecked( roleCount, 9, &perRole ) || !addChecked( 8, perRole, &rows ) ||
      !mulChecked( rows, samples, &term ) || !addChecked( kSnapshotHeaderBytes, term, &snapshotBytes ) )
    return fail( &out );
  if( !mulChecked( kLasDepthTextBytes + kLasValueTextBytes, samples, &term ) ||
      !addChecked( kLasHeaderBytes, term, &lasBytes ) )
    return fail( &out );
  if( !addChecked( lasBytes, kMaxQcBytes, &outputBytes ) )
    return fail( &out );
  if( !chain( { 4 * kReadByteBudget, sampleBytes, alignedBytes, snapshotBytes, outputBytes, kScratchBytes },
              &peakBytes ) )
    return fail( &out );
  if( snapshotBytes > kMaxSnapshotBytes || outputBytes > kMaxOutputBytes )
    return fail( &out );
  out.insert( QStringLiteral( "sdk_sample_bytes" ), qlonglong( sampleBytes ) );
  out.insert( QStringLiteral( "aligned_bytes" ), qlonglong( alignedBytes ) );
  out.insert( QStringLiteral( "snapshot_bytes" ), qlonglong( snapshotBytes ) );
  out.insert( QStringLiteral( "las_bytes_estimate" ), qlonglong( lasBytes ) );
  out.insert( QStringLiteral( "qc_bytes_limit" ), qlonglong( kMaxQcBytes ) );
  out.insert( QStringLiteral( "output_bytes_estimate" ), qlonglong( outputBytes ) );
  out.insert( QStringLiteral( "peak_bytes_estimate" ), qlonglong( peakBytes ) );
  out.insert( QStringLiteral( "read_byte_budget" ), qlonglong( kReadByteBudget ) );
  out.insert( QStringLiteral( "measurement" ), QStringLiteral( "structural_estimate_not_rss" ) );
  *ok = true;
  return out;
}

QJsonObject PetrophysCurvePlan::toJson() const
{
  const bool materialized = !snapshotSha256.isEmpty();
  QJsonArray rolesJson;
  for( const RolePlan &role : roles )
    rolesJson.append( rolePlanJson( role ) );
  const auto optionalDouble = []( double value, bool present ) {
    return present ? QJsonValue( value ) : QJsonValue( QJsonValue::Null );
  };
  QJsonObject out{ { QStringLiteral( "schema" ), QString::fromLatin1( kPlanSchema ) },
                   { QStringLiteral( "contract_version" ), contractVersion },
                   { QStringLiteral( "implementation_version" ), implementationVersion },
                   { QStringLiteral( "well" ), document::wellRefJson( well ) },
                   { QStringLiteral( "well_name" ), wellName },
                   { QStringLiteral( "wellbore" ),
                     QJsonObject{ { QStringLiteral( "status" ), wellboreStatus },
                                   { QStringLiteral( "key" ), wellboreKey } } },
                   { QStringLiteral( "window" ),
                     QJsonObject{ { QStringLiteral( "first_sample" ), QString::number( firstSample ) },
                                   { QStringLiteral( "sample_count" ), sampleCount },
                                   { QStringLiteral( "processed" ), processed } } },
                   { QStringLiteral( "formula" ), formulaId( formula ) },
                   { QStringLiteral( "archie_inline_density" ), archieInlineDensity },
                   { QStringLiteral( "driver_role" ), roleId( driverRole ) },
                   { QStringLiteral( "depth" ),
                     QJsonObject{ { QStringLiteral( "unit" ), depthUnit },
                                   { QStringLiteral( "reference" ), depthReference },
                                   { QStringLiteral( "first" ), optionalDouble( mdFirst, axisResolved ) },
                                   { QStringLiteral( "last" ), optionalDouble( mdLast, axisResolved ) } } },
                   { QStringLiteral( "roles" ), rolesJson },
                   { QStringLiteral( "effective_parameters" ), detail::scalarMapJson( effectiveParameters ) },
                   { QStringLiteral( "canonical" ), detail::scalarMapJson( canonical ) },
                   { QStringLiteral( "gr_baseline" ),
                     QJsonObject{ { QStringLiteral( "mode" ), grBaselineMode },
                                   { QStringLiteral( "min" ), optionalDouble( grBaselineMin, grBaselineResolved ) },
                                   { QStringLiteral( "max" ), optionalDouble( grBaselineMax, grBaselineResolved ) },
                                   { QStringLiteral( "unit" ), grBaselineUnit } } },
                   { QStringLiteral( "qc_band" ),
                     QJsonObject{ { QStringLiteral( "enabled" ), qcBandEnabled }, { QStringLiteral( "lo" ), qcLo },
                                   { QStringLiteral( "hi" ), qcHi } } },
                   { QStringLiteral( "output" ),
                     QJsonObject{ { QStringLiteral( "mnemonic" ), outputMnemonic },
                                   { QStringLiteral( "unit" ), QString::fromLatin1( kOutputUnit ) },
                                   { QStringLiteral( "description" ), outputDescription } } },
                   { QStringLiteral( "read_metrics" ), detail::scalarMapJson( readMetrics ) },
                   { QStringLiteral( "estimate" ), detail::scalarMapJson( estimate ) } };
  if( materialized )
  {
    out.insert( QStringLiteral( "snapshot" ),
                QJsonObject{ { QStringLiteral( "path" ), snapshotPath },
                              { QStringLiteral( "sha256" ), snapshotSha256 },
                              { QStringLiteral( "bytes" ), double( snapshotBytes ) } } );
    // operation retention 已识别的引用形态：快照目录随操作记录成为保留根。
    QString driverVersion;
    for( const RolePlan &role : roles )
      if( role.role == driverRole )
        driverVersion = role.ref.sourceVersionId;
    out.insert( QStringLiteral( "sourceVerification" ),
                QJsonObject{ { QStringLiteral( "path" ), snapshotPath },
                              { QStringLiteral( "versionId" ), driverVersion } } );
  }
  return out;
}

bool PetrophysCurvePlan::fromJson( const QJsonObject &json, PetrophysCurvePlan *plan, QString *code )
{
  const auto fail = [plan, code]( const QString &value ) {
    if( plan )
      *plan = PetrophysCurvePlan{};
    if( code )
      *code = value;
    return false;
  };
  *plan = PetrophysCurvePlan{};
  if( code )
    code->clear();
  static const QStringList required{ QStringLiteral( "schema" ),
                                     QStringLiteral( "contract_version" ),
                                     QStringLiteral( "implementation_version" ),
                                     QStringLiteral( "well" ),
                                     QStringLiteral( "well_name" ),
                                     QStringLiteral( "wellbore" ),
                                     QStringLiteral( "window" ),
                                     QStringLiteral( "formula" ),
                                     QStringLiteral( "archie_inline_density" ),
                                     QStringLiteral( "driver_role" ),
                                     QStringLiteral( "depth" ),
                                     QStringLiteral( "roles" ),
                                     QStringLiteral( "effective_parameters" ),
                                     QStringLiteral( "canonical" ),
                                     QStringLiteral( "gr_baseline" ),
                                     QStringLiteral( "qc_band" ),
                                     QStringLiteral( "output" ),
                                     QStringLiteral( "read_metrics" ),
                                     QStringLiteral( "estimate" ) };
  const QString invalid = QStringLiteral( "petrophysics_invalid_plan" );
  const bool materialized = json.contains( QStringLiteral( "snapshot" ) );
  if( materialized != json.contains( QStringLiteral( "sourceVerification" ) ) )
    return fail( invalid );
  for( auto it = json.constBegin(); it != json.constEnd(); ++it )
    if( !required.contains( it.key() ) && it.key() != QLatin1String( "snapshot" ) &&
        it.key() != QLatin1String( "sourceVerification" ) )
      return fail( invalid );
  for( const QString &name : required )
    if( !json.contains( name ) )
      return fail( invalid );
  const QJsonValue version = json.value( QStringLiteral( "contract_version" ) );
  if( json.value( QStringLiteral( "schema" ) ).toString() != QLatin1String( kPlanSchema ) ||
      !version.isDouble() || version.toDouble() != double( kContractVersion ) ||
      json.value( QStringLiteral( "implementation_version" ) ).toString() != QLatin1String( kImplementationVersion ) )
    return fail( invalid );
  PetrophysCurvePlan out;
  const QJsonObject well = json.value( QStringLiteral( "well" ) ).toObject();
  if( !json.value( QStringLiteral( "well" ) ).isObject() || !document::wellRefFromJson( well, out.well ) ||
      document::wellRefJson( out.well ) != well )
    return fail( invalid );
  out.wellName = json.value( QStringLiteral( "well_name" ) ).toString();
  const QJsonObject bore = json.value( QStringLiteral( "wellbore" ) ).toObject();
  if( !detail::plainText( out.wellName, kMaxWellName ) || !json.value( QStringLiteral( "wellbore" ) ).isObject() ||
      bore.size() != 2 || !bore.value( QStringLiteral( "status" ) ).isString() ||
      !bore.value( QStringLiteral( "key" ) ).isString() )
    return fail( invalid );
  out.wellboreStatus = bore.value( QStringLiteral( "status" ) ).toString();
  out.wellboreKey = bore.value( QStringLiteral( "key" ) ).toString();
  const QJsonObject window = json.value( QStringLiteral( "window" ) ).toObject();
  qlonglong first = 0;
  const QJsonValue count = window.value( QStringLiteral( "sample_count" ) );
  if( !json.value( QStringLiteral( "window" ) ).isObject() || window.size() != 3 ||
      !isDecimalId( window.value( QStringLiteral( "first_sample" ) ).toString(), &first, true ) ||
      !window.value( QStringLiteral( "first_sample" ) ).isString() || !count.isDouble() ||
      !std::isfinite( count.toDouble() ) || count.toDouble() < 0.0 ||
      count.toDouble() != std::floor( count.toDouble() ) )
    return fail( invalid );
  out.firstSample = first;
  if( count.toDouble() > double( kMaxSamplesPerRole ) ) // 先限域再转换：越界 double→int 是 UB
    return fail( invalid );
  out.sampleCount = int( count.toDouble() );
  if( !window.value( QStringLiteral( "processed" ) ).isBool() )
    return fail( invalid );
  out.processed = window.value( QStringLiteral( "processed" ) ).toBool();
  if( !json.value( QStringLiteral( "formula" ) ).isString() ||
      !formulaFromId( json.value( QStringLiteral( "formula" ) ).toString(), &out.formula ) ||
      !json.value( QStringLiteral( "archie_inline_density" ) ).isBool() )
    return fail( invalid );
  out.archieInlineDensity = json.value( QStringLiteral( "archie_inline_density" ) ).toBool();
  if( !json.value( QStringLiteral( "driver_role" ) ).isString() ||
      !roleFromId( json.value( QStringLiteral( "driver_role" ) ).toString(), &out.driverRole ) )
    return fail( invalid );
  const QJsonObject depth = json.value( QStringLiteral( "depth" ) ).toObject();
  const QJsonValue mdFirst = depth.value( QStringLiteral( "first" ) );
  const QJsonValue mdLast = depth.value( QStringLiteral( "last" ) );
  if( !json.value( QStringLiteral( "depth" ) ).isObject() || depth.size() != 4 ||
      !depth.value( QStringLiteral( "unit" ) ).isString() || !depth.value( QStringLiteral( "reference" ) ).isString() ||
      ( !mdFirst.isNull() && !mdFirst.isDouble() ) || ( !mdLast.isNull() && !mdLast.isDouble() ) ||
      mdFirst.isNull() != mdLast.isNull() || ( materialized && mdFirst.isNull() ) )
    return fail( invalid );
  out.depthUnit = depth.value( QStringLiteral( "unit" ) ).toString();
  out.depthReference = depth.value( QStringLiteral( "reference" ) ).toString();
  out.axisResolved = !mdFirst.isNull();
  if( out.axisResolved )
  {
    out.mdFirst = mdFirst.toDouble();
    out.mdLast = mdLast.toDouble();
  }
  const QJsonArray rolesJson = json.value( QStringLiteral( "roles" ) ).toArray();
  if( !json.value( QStringLiteral( "roles" ) ).isArray() || rolesJson.size() < 1 || rolesJson.size() > kMaxRoles )
    return fail( invalid );
  for( const QJsonValue value : rolesJson )
  {
    RolePlan role;
    QString roleCode;
    if( !value.isObject() || !rolePlanFromJson( value.toObject(), out.well, &role, &roleCode ) )
      return fail( invalid );
    out.roles.append( role );
  }
  if( !detail::scalarMap( json.value( QStringLiteral( "effective_parameters" ) ), &out.effectiveParameters ) ||
      !detail::scalarMap( json.value( QStringLiteral( "canonical" ) ), &out.canonical ) ||
      !detail::scalarMap( json.value( QStringLiteral( "read_metrics" ) ), &out.readMetrics ) ||
      !detail::scalarMap( json.value( QStringLiteral( "estimate" ) ), &out.estimate ) )
    return fail( invalid );
  const QJsonObject baseline = json.value( QStringLiteral( "gr_baseline" ) ).toObject();
  const QJsonValue min = baseline.value( QStringLiteral( "min" ) );
  const QJsonValue max = baseline.value( QStringLiteral( "max" ) );
  if( !json.value( QStringLiteral( "gr_baseline" ) ).isObject() || baseline.size() != 4 ||
      !baseline.value( QStringLiteral( "mode" ) ).isString() || !baseline.value( QStringLiteral( "unit" ) ).isString() ||
      ( !min.isNull() && !min.isDouble() ) || ( !max.isNull() && !max.isDouble() ) || min.isNull() != max.isNull() )
    return fail( invalid );
  out.grBaselineMode = baseline.value( QStringLiteral( "mode" ) ).toString();
  out.grBaselineUnit = baseline.value( QStringLiteral( "unit" ) ).toString();
  out.grBaselineResolved = !min.isNull();
  if( out.grBaselineResolved )
  {
    out.grBaselineMin = min.toDouble();
    out.grBaselineMax = max.toDouble();
  }
  const QJsonObject qc = json.value( QStringLiteral( "qc_band" ) ).toObject();
  if( !json.value( QStringLiteral( "qc_band" ) ).isObject() || qc.size() != 3 ||
      !qc.value( QStringLiteral( "enabled" ) ).isBool() || !qc.value( QStringLiteral( "lo" ) ).isDouble() ||
      !qc.value( QStringLiteral( "hi" ) ).isDouble() )
    return fail( invalid );
  out.qcBandEnabled = qc.value( QStringLiteral( "enabled" ) ).toBool();
  out.qcLo = qc.value( QStringLiteral( "lo" ) ).toDouble();
  out.qcHi = qc.value( QStringLiteral( "hi" ) ).toDouble();
  const QJsonObject output = json.value( QStringLiteral( "output" ) ).toObject();
  if( !json.value( QStringLiteral( "output" ) ).isObject() || output.size() != 3 ||
      !output.value( QStringLiteral( "mnemonic" ) ).isString() ||
      !output.value( QStringLiteral( "description" ) ).isString() )
    return fail( invalid );
  out.outputMnemonic = output.value( QStringLiteral( "mnemonic" ) ).toString();
  out.outputDescription = output.value( QStringLiteral( "description" ) ).toString();
  if( materialized )
  {
    const QJsonObject snapshot = json.value( QStringLiteral( "snapshot" ) ).toObject();
    const QJsonObject verification = json.value( QStringLiteral( "sourceVerification" ) ).toObject();
    qint64 bytes = 0;
    if( !json.value( QStringLiteral( "snapshot" ) ).isObject() || snapshot.size() != 3 ||
        !snapshot.value( QStringLiteral( "path" ) ).isString() || !snapshot.value( QStringLiteral( "sha256" ) ).isString() ||
        !countValue( snapshot.value( QStringLiteral( "bytes" ) ), kMaxSnapshotBytes, &bytes ) ||
        !json.value( QStringLiteral( "sourceVerification" ) ).isObject() || verification.size() != 2 ||
        !verification.value( QStringLiteral( "path" ) ).isString() ||
        !verification.value( QStringLiteral( "versionId" ) ).isString() )
      return fail( invalid );
    out.snapshotPath = snapshot.value( QStringLiteral( "path" ) ).toString();
    out.snapshotSha256 = snapshot.value( QStringLiteral( "sha256" ) ).toString();
    out.snapshotBytes = bytes;
    if( verification.value( QStringLiteral( "path" ) ).toString() != out.snapshotPath )
      return fail( invalid );
  }
  const QString problem = validateCurvePlan( out, materialized );
  if( !problem.isEmpty() )
    return fail( problem );
  *plan = out;
  return true;
}

QString validateCurvePlan( const PetrophysCurvePlan &plan, bool materialized )
{
  const auto fail = [] { return QStringLiteral( "petrophysics_invalid_plan" ); };
  if( plan.contractVersion != kContractVersion ||
      plan.implementationVersion != QLatin1String( kImplementationVersion ) || !plan.well.valid() ||
      !plan.well.modelAvailable ||
      ( !plan.wellName.isEmpty() && !detail::plainText( plan.wellName, kMaxWellName ) ) )
    return fail();
  const bool confirmed = plan.wellboreStatus == QLatin1String( "confirmed" );
  if( ( !confirmed && plan.wellboreStatus != QLatin1String( "unconfirmed" ) ) ||
      ( confirmed && !document::validWellboreKey( plan.wellboreKey ) ) ||
      ( !confirmed && !plan.wellboreKey.isEmpty() ) )
    return fail();
  if( plan.firstSample < 0 || plan.sampleCount < 1 || plan.sampleCount > kMaxSamplesPerRole )
    return fail();
  const QVector<Role> expected = rolesForFormula( plan.formula, plan.archieInlineDensity );
  if( expected.isEmpty() || plan.roles.size() != expected.size() || !expected.contains( plan.driverRole ) )
    return fail();
  if( plan.depthUnit != QLatin1String( "M" ) && plan.depthUnit != QLatin1String( "FT" ) )
    return fail();
  const bool foot = plan.depthUnit == QLatin1String( "FT" );
  for( int i = 0; i < plan.roles.size(); ++i )
  {
    const RolePlan &role = plan.roles.at( i );
    const InputRef &ref = role.ref;
    const UnitResolution depth = resolveDepthUnit( ref.depthUnit );
    if( role.role != expected.at( i ) || !ref.source.valid() || ref.source.documentId != plan.well.documentId ||
        ref.wellId != plan.well.modelWellId || ref.depthType != QLatin1String( "MD" ) ||
        depth.family == UnitFamily::Unknown ||
        // 输出轴单位取驱动角色的声明单位；其它角色只要求已知米/英尺（对齐时确定换算）。
        ( role.role == plan.driverRole && ( depth.family == UnitFamily::DepthFoot ) != foot ) ||
        !isBoundedText( plan.depthReference, 64 ) || !isBoundedText( ref.depthReference, 64 ) ||
        normalizeUnit( ref.depthReference ) != normalizeUnit( plan.depthReference ) )
      return fail();
    if( role.unit.family == UnitFamily::Unknown || !std::isfinite( role.unit.scale ) || !( role.unit.scale > 0.0 ) )
      return fail();
    if( role.missing < 0 || role.sourceNull < 0 || role.thresholdAnomaly < 0 || role.edited < 0 || role.uncovered < 0 ||
        role.resampleMissing < 0 || ( !role.resampled && role.sourceNull > role.missing ) ||
        role.missing > kMaxSamplesPerRole ||
        role.thresholdAnomaly > kMaxSamplesPerRole || role.edited > kMaxSamplesPerRole ||
        role.uncovered > kMaxSamplesPerRole || role.resampleMissing > kMaxSamplesPerRole )
      return fail();
    if( !materialized )
      continue;
    if( role.samples != plan.sampleCount || !detail::plainText( role.curveName, kMaxWellName ) )
      return fail();
    if( role.role == plan.driverRole && ( role.resampled || role.uncovered != 0 ) )
      return fail();
  }
  if( !std::isfinite( plan.qcLo ) || !std::isfinite( plan.qcHi ) || !( plan.qcLo < plan.qcHi ) ||
      !isValidMnemonic( plan.outputMnemonic ) ||
      ( !plan.outputDescription.isEmpty() && !isBoundedText( plan.outputDescription, kMaxTextLength ) ) )
    return fail();
  if( isVshFormula( plan.formula ) != !plan.grBaselineMode.isEmpty() )
    return fail();
  if( isVshFormula( plan.formula ) )
  {
    // 固定基线在解码时即已解析；窗口极值基线只能在物化后确定——物化后必须已解析。
    const bool fixed = plan.grBaselineMode == QLatin1String( kBaselineFixed );
    if( ( !fixed && plan.grBaselineMode != QLatin1String( kBaselineWindowExtrema ) ) ||
        plan.grBaselineResolved != ( fixed || materialized ) )
      return fail();
  }
  else if( plan.grBaselineResolved )
    return fail();
  if( plan.grBaselineResolved && ( !std::isfinite( plan.grBaselineMin ) || !std::isfinite( plan.grBaselineMax ) ||
                                   !( plan.grBaselineMax > plan.grBaselineMin ) ) )
    return fail();
  if( plan.effectiveParameters.value( key::kFormula ).toString() != formulaId( plan.formula ) )
    return fail();
  QString problem = checkCanonical( plan );
  if( !problem.isEmpty() )
    return problem;
  if( !materialized )
    return {};
  // 井名随来源解析一并冻结；物化后的计划必须带它。
  if( !detail::plainText( plan.wellName, kMaxWellName ) )
    return fail();
  // 物化凭据：内容寻址路径、摘要形态、驱动轴已解析且严格递增。
  if( !detail::isHex64( plan.snapshotSha256 ) || plan.snapshotBytes <= 0 || plan.snapshotBytes > kMaxSnapshotBytes ||
      plan.snapshotPath != petrophysSnapshotRelativePath( plan.snapshotSha256 ) || !plan.axisResolved )
    return fail();
  if( !std::isfinite( plan.mdFirst ) || !std::isfinite( plan.mdLast ) ||
      ( plan.sampleCount > 1 && !( plan.mdLast > plan.mdFirst ) ) )
    return fail();
  return {};
}

QString curvePlanDigest( const PetrophysCurvePlan &plan )
{
  QJsonObject json = plan.toJson();
  json.remove( QStringLiteral( "snapshot" ) );
  json.remove( QStringLiteral( "sourceVerification" ) );
  return QString::fromLatin1( QCryptographicHash::hash( QJsonDocument( json ).toJson( QJsonDocument::Compact ),
                                                        QCryptographicHash::Sha256 ).toHex() );
}

QString finalizeCurvePlan( const QJsonObject &arguments, PetrophysCurvePlan *plan )
{
  CurveRequest request;
  const QString code = decodeCurveRequest( arguments, &request );
  if( !code.isEmpty() )
    return code;
  return finalizeCurvePlan( request, plan );
}

QJsonObject curvePlanFacts( const PetrophysCurvePlan &plan )
{
  const bool materialized = !plan.snapshotSha256.isEmpty();
  QJsonArray roles;
  for( const RolePlan &role : plan.roles )
    roles.append( QJsonObject{ { QStringLiteral( "role" ), roleId( role.role ) },
                               { QStringLiteral( "curve" ), role.curveName },
                               { QStringLiteral( "curve_id" ), QString::number( role.ref.curveId ) },
                               { QStringLiteral( "source_version_id" ), role.ref.sourceVersionId },
                               { QStringLiteral( "unit" ), role.ref.unit },
                               { QStringLiteral( "canonical_unit" ), role.unit.canonicalUnit },
                               { QStringLiteral( "unit_scale" ), role.unit.scale },
                               { QStringLiteral( "resampled" ), role.resampled },
                               { QStringLiteral( "samples" ), double( role.samples ) },
                               { QStringLiteral( "missing" ), double( role.missing ) },
                               { QStringLiteral( "uncovered" ), double( role.uncovered ) } } );
  return { { QStringLiteral( "schema" ), QStringLiteral( "paleo.petrophysics-curve-facts.v1" ) },
           { QStringLiteral( "capability" ), QString::fromLatin1( kCapabilityId ) },
           { QStringLiteral( "contract_version" ), plan.contractVersion },
           { QStringLiteral( "formula" ), formulaId( plan.formula ) },
           { QStringLiteral( "archie_inline_density" ), plan.archieInlineDensity },
           { QStringLiteral( "well" ),
             QJsonObject{ { QStringLiteral( "catalog_entity_id" ), plan.well.catalogEntityId },
                           { QStringLiteral( "model_well_id" ), QString::number( plan.well.modelWellId ) },
                           { QStringLiteral( "name" ), plan.wellName } } },
           { QStringLiteral( "wellbore" ),
             QJsonObject{ { QStringLiteral( "status" ), plan.wellboreStatus },
                           { QStringLiteral( "key" ), plan.wellboreKey } } },
           { QStringLiteral( "window" ),
             QJsonObject{ { QStringLiteral( "first_sample" ), QString::number( plan.firstSample ) },
                           { QStringLiteral( "sample_count" ), plan.sampleCount },
                           { QStringLiteral( "processed" ), plan.processed },
                           { QStringLiteral( "depth_unit" ), plan.depthUnit },
                           { QStringLiteral( "depth_reference" ), plan.depthReference },
                           { QStringLiteral( "md_first" ), materialized ? QJsonValue( plan.mdFirst ) : QJsonValue( QJsonValue::Null ) },
                           { QStringLiteral( "md_last" ), materialized ? QJsonValue( plan.mdLast ) : QJsonValue( QJsonValue::Null ) } } },
           { QStringLiteral( "driver_role" ), roleId( plan.driverRole ) },
           { QStringLiteral( "roles" ), roles },
           { QStringLiteral( "effective_parameters" ), detail::scalarMapJson( plan.effectiveParameters ) },
           { QStringLiteral( "canonical_constants" ), detail::scalarMapJson( plan.canonical ) },
           { QStringLiteral( "gr_baseline" ),
             QJsonObject{ { QStringLiteral( "mode" ), plan.grBaselineMode },
                           { QStringLiteral( "min" ), plan.grBaselineResolved ? QJsonValue( plan.grBaselineMin ) : QJsonValue( QJsonValue::Null ) },
                           { QStringLiteral( "max" ), plan.grBaselineResolved ? QJsonValue( plan.grBaselineMax ) : QJsonValue( QJsonValue::Null ) },
                           { QStringLiteral( "unit" ), plan.grBaselineUnit },
                           { QStringLiteral( "scope" ),
                             plan.grBaselineMode == QLatin1String( kBaselineWindowExtrema )
                                 ? QStringLiteral( "selected_window_not_whole_well" )
                                 : ( plan.grBaselineResolved ? QStringLiteral( "explicit_fixed" )
                                                             : QStringLiteral( "not_applicable" ) ) } } },
           { QStringLiteral( "qc_band" ),
             QJsonObject{ { QStringLiteral( "enabled" ), plan.qcBandEnabled },
                           { QStringLiteral( "lo" ), plan.qcLo },
                           { QStringLiteral( "hi" ), plan.qcHi } } },
           { QStringLiteral( "output" ),
             QJsonObject{ { QStringLiteral( "mnemonic" ), plan.outputMnemonic },
                           { QStringLiteral( "unit" ), QString::fromLatin1( kOutputUnit ) },
                           { QStringLiteral( "format" ), QStringLiteral( "LAS 2.0" ) } } },
           { QStringLiteral( "snapshot_sha256" ), plan.snapshotSha256 },
           { QStringLiteral( "materialized" ), materialized },
           { QStringLiteral( "read_metrics" ), detail::scalarMapJson( plan.readMetrics ) },
           { QStringLiteral( "estimate" ), detail::scalarMapJson( plan.estimate ) },
           { QStringLiteral( "kind" ), QStringLiteral( "agent_result_computed_curve" ) },
           { QStringLiteral( "scope_note" ),
             QStringLiteral( "declared MD window; not a stratigraphic unit; not written to the well_log model" ) } };
}

} // namespace paleo::petrophys_atom

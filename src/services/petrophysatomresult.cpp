// 层：数据
// services/petrophysatomresult.cpp — 见 petrophysatomresult.h。
#include "petrophysatomresult.h"
#include "algorithms/petrophys.h"
#include "io/lasdoc.h"
#include "io/lasparser.h"
#include "io/laswriter.h"
#include "petrophysatom_internal.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QSaveFile>

#include <cmath>
#include <limits>

namespace paleo::petrophys_atom
{

namespace
{

constexpr double kNan = std::numeric_limits<double>::quiet_NaN();
constexpr auto kDepthMnemonic = "DEPT";
constexpr auto kOutputFile = "OUTPUT.las";
constexpr auto kQcFile = "QC.json";

using detail::key;

QString sha256Hex( const QByteArray &bytes )
{
  return QString::fromLatin1( QCryptographicHash::hash( bytes, QCryptographicHash::Sha256 ).toHex() );
}

// 与 LasWriter::fmtValue 同一格式：派生文本精度（6 位小数），不是逐位无损。
double round6( double value )
{
  return std::isnan( value ) ? kNan : QString::number( value, 'f', kLasValuePrecision ).toDouble();
}

QJsonValue numberOrNull( double value )
{
  return std::isfinite( value ) ? QJsonValue( value ) : QJsonValue( QJsonValue::Null );
}

int roleIndex( const PetrophysCurvePlan &plan, Role role )
{
  for( int i = 0; i < plan.roles.size(); ++i )
    if( plan.roles.at( i ).role == role )
      return i;
  return -1;
}

// 把规范化的纯值数组和显式常数组装到已有核；不复制方程、不改阈值。
QString runKernel( const PetrophysCurvePlan &plan, const FrozenSnapshot &snapshot, double grMin, double grMax,
                   QVector<double> *values )
{
  const int n = plan.sampleCount;
  const QVariantMap &c = plan.canonical;
  const auto number = [&]( const char *name ) { return c.value( key( name ) ).toDouble(); };
  const auto input = [&]( Role role ) -> const double * {
    const int index = roleIndex( plan, role );
    return index < 0 ? nullptr : snapshot.curves.at( index ).values.constData();
  };
  values->assign( n, kNan );
  double *out = values->data();
  switch( plan.formula )
  {
  case Formula::VshLinear:
    if( !input( Role::GR ) )
      break;
    paleo::petrophys::vshGrLinear( input( Role::GR ), n, grMin, grMax, out );
    return {};
  case Formula::VshLarionovYoung:
    if( !input( Role::GR ) )
      break;
    paleo::petrophys::vshGrLarionovYoung( input( Role::GR ), n, grMin, grMax, out );
    return {};
  case Formula::VshLarionovOld:
    if( !input( Role::GR ) )
      break;
    paleo::petrophys::vshGrLarionovOld( input( Role::GR ), n, grMin, grMax, out );
    return {};
  case Formula::VshClavier:
    if( !input( Role::GR ) )
      break;
    paleo::petrophys::vshGrClavier( input( Role::GR ), n, grMin, grMax, out );
    return {};
  case Formula::PhiDensity:
    if( !input( Role::RHOB ) )
      break;
    paleo::petrophys::phiDensity( input( Role::RHOB ), n, number( "RHO_MA" ), number( "RHO_FLUID" ), out );
    return {};
  case Formula::PhiNeutron:
    if( !input( Role::NPHI ) )
      break;
    paleo::petrophys::phiNeutron( input( Role::NPHI ), n, c.value( QStringLiteral( "NEUTRON_INPUT_PERCENT" ) ).toBool(),
                                  out );
    return {};
  case Formula::PhiSonicWyllie:
    if( !input( Role::DT ) )
      break;
    paleo::petrophys::phiSonicWyllie( input( Role::DT ), n, number( "DT_MA" ), number( "DT_FLUID" ),
                                      number( key::kCp ), out );
    return {};
  case Formula::SwArchie:
  {
    if( !input( Role::RT ) )
      break;
    // 密度内联 = 同一原子内既有的两步核（phiDensity → swArchie），不是新节点。
    QVector<double> phi( n, kNan );
    if( plan.archieInlineDensity )
    {
      if( !input( Role::RHOB ) )
        break;
      paleo::petrophys::phiDensity( input( Role::RHOB ), n, number( "RHO_MA" ), number( "RHO_FLUID" ), phi.data() );
    }
    else
    {
      if( !input( Role::PHI ) )
        break;
      paleo::petrophys::phiNeutron( input( Role::PHI ), n,
                                    c.value( QStringLiteral( "POROSITY_INPUT_PERCENT" ) ).toBool(), phi.data() );
    }
    paleo::petrophys::swArchie( phi.constData(), input( Role::RT ), n, number( "ARCHIE_A" ), number( "ARCHIE_M" ),
                                number( "ARCHIE_N" ), number( "RW" ), out,
                                plan.effectiveParameters.value( key( key::kSwClampToOne ) ).toString() ==
                                    QLatin1String( "true" ) );
    return {};
  }
  }
  return QStringLiteral( "petrophysics_invalid_plan" );
}

QJsonObject wellJson( const PetrophysCurvePlan &plan )
{
  return { { QStringLiteral( "catalog_entity_id" ), plan.well.catalogEntityId },
           { QStringLiteral( "model_well_id" ), QString::number( plan.well.modelWellId ) },
           { QStringLiteral( "name" ), plan.wellName },
           { QStringLiteral( "model_store_identity" ), plan.well.modelStoreIdentity },
           { QStringLiteral( "model_generation" ), plan.well.modelGeneration },
           { QStringLiteral( "model_head" ), QString::number( plan.well.queryHead ) } };
}

QJsonObject wellboreJson( const PetrophysCurvePlan &plan )
{
  return { { QStringLiteral( "status" ), plan.wellboreStatus }, { QStringLiteral( "key" ), plan.wellboreKey } };
}

QJsonObject windowJson( const PetrophysCurvePlan &plan )
{
  return { { QStringLiteral( "first_sample" ), QString::number( plan.firstSample ) },
           { QStringLiteral( "sample_count" ), plan.sampleCount },
           { QStringLiteral( "processed" ), plan.processed },
           { QStringLiteral( "depth_type" ), QStringLiteral( "MD" ) },
           { QStringLiteral( "depth_unit" ), plan.depthUnit },
           { QStringLiteral( "depth_reference" ), plan.depthReference },
           { QStringLiteral( "md_first" ), plan.mdFirst },
           { QStringLiteral( "md_last" ), plan.mdLast },
           { QStringLiteral( "unit_scope" ), QStringLiteral( "declared_md_window_not_stratigraphic_unit" ) } };
}

QJsonObject grBaselineJson( const PetrophysCurvePlan &plan, bool resolved, double min, double max )
{
  return { { QStringLiteral( "mode" ), plan.grBaselineMode },
           { QStringLiteral( "min" ), resolved ? QJsonValue( min ) : QJsonValue( QJsonValue::Null ) },
           { QStringLiteral( "max" ), resolved ? QJsonValue( max ) : QJsonValue( QJsonValue::Null ) },
           { QStringLiteral( "unit" ), plan.grBaselineUnit },
           { QStringLiteral( "scope" ),
             plan.grBaselineMode == QLatin1String( kBaselineWindowExtrema )
                 ? QStringLiteral( "selected_window_extrema_not_whole_well_sand_shale" )
                 : plan.grBaselineMode } };
}

QJsonObject roleJson( const RolePlan &role, bool withRef )
{
  QJsonObject out{ { QStringLiteral( "role" ), roleId( role.role ) },
                   { QStringLiteral( "curve_name" ), role.curveName },
                   { QStringLiteral( "declared_unit" ), role.ref.unit },
                   { QStringLiteral( "canonical_unit" ), role.unit.canonicalUnit },
                   { QStringLiteral( "unit_scale" ), role.unit.scale },
                   { QStringLiteral( "alignment" ), role.resampled ? QStringLiteral( "resample_linear" )
                                                                   : QStringLiteral( "exact" ) },
                   { QStringLiteral( "samples" ), double( role.samples ) },
                   { QStringLiteral( "missing" ), double( role.missing ) },
                   { QStringLiteral( "source_null" ), double( role.sourceNull ) },
                   { QStringLiteral( "threshold_anomaly" ), double( role.thresholdAnomaly ) },
                   { QStringLiteral( "edited" ), double( role.edited ) },
                   { QStringLiteral( "uncovered" ), double( role.uncovered ) },
                   { QStringLiteral( "resample_missing" ), double( role.resampleMissing ) } };
  if( withRef )
    out.insert( QStringLiteral( "ref" ), inputRefJson( role.ref ) );
  return out;
}

struct Anomalies
{
  QJsonArray rows;
  qint64 count = 0;
  bool truncated = false;
};

Anomalies anomalyJson( const PetrophysCurvePlan &plan, const QVector<double> &depths,
                       const QVector<double> &values )
{
  Anomalies out;
  if( !plan.qcBandEnabled )
    return out;
  const std::vector<paleo::petrophys::DepthInterval> intervals =
      paleo::petrophys::anomalyIntervals( depths.constData(), values.constData(), plan.sampleCount, plan.qcLo,
                                          plan.qcHi );
  out.count = qint64( intervals.size() );
  out.truncated = out.count > kMaxQcAnomalyIntervals;
  for( size_t i = 0; i < intervals.size() && int( i ) < kMaxQcAnomalyIntervals; ++i )
    out.rows.append( QJsonObject{ { QStringLiteral( "from_index" ), intervals[i].fromIndex },
                                  { QStringLiteral( "to_index" ), intervals[i].toIndex },
                                  { QStringLiteral( "from_md" ), intervals[i].from },
                                  { QStringLiteral( "to_md" ), intervals[i].to },
                                  { QStringLiteral( "samples" ), intervals[i].samples } } );
  return out;
}

QJsonObject resultJson( const PetrophysCurvePlan &plan, const paleo::petrophys::CurveStats &stats )
{
  return { { QStringLiteral( "mnemonic" ), plan.outputMnemonic },
           { QStringLiteral( "unit" ), QString::fromLatin1( kOutputUnit ) },
           { QStringLiteral( "samples" ), stats.n },
           { QStringLiteral( "valid" ), stats.valid },
           { QStringLiteral( "missing" ), stats.nulls },
           { QStringLiteral( "null_rate" ), stats.nullRate },
           { QStringLiteral( "min" ), numberOrNull( stats.min ) },
           { QStringLiteral( "max" ), numberOrNull( stats.max ) },
           { QStringLiteral( "mean" ), numberOrNull( stats.mean ) },
           { QStringLiteral( "stddev" ), numberOrNull( stats.stddev ) },
           { QStringLiteral( "stddev_note" ),
             QStringLiteral( "sample standard deviation (n-1); a dispersion measure, not a confidence level" ) },
           { QStringLiteral( "all_missing" ), stats.valid == 0 } };
}

QJsonObject limitsJson()
{
  return { { QStringLiteral( "max_samples_per_role" ), kMaxSamplesPerRole },
           { QStringLiteral( "max_roles" ), kMaxRoles },
           { QStringLiteral( "read_byte_budget" ), qlonglong( kReadByteBudget ) },
           { QStringLiteral( "max_legacy_bytes" ), 0 },
           { QStringLiteral( "max_output_bytes" ), qlonglong( kMaxOutputBytes ) },
           { QStringLiteral( "max_qc_bytes" ), qlonglong( kMaxQcBytes ) } };
}

QVariantMap rolesSummary( const PetrophysCurvePlan &plan )
{
  QVariantList roles;
  for( const RolePlan &role : plan.roles )
    roles.append( QVariantMap{ { QStringLiteral( "role" ), roleId( role.role ) },
                               { QStringLiteral( "curve" ), role.curveName },
                               { QStringLiteral( "alignment" ),
                                 role.resampled ? QStringLiteral( "resample_linear" ) : QStringLiteral( "exact" ) },
                               { QStringLiteral( "missing" ), qlonglong( role.missing ) },
                               { QStringLiteral( "uncovered" ), qlonglong( role.uncovered ) } } );
  return { { QStringLiteral( "roles" ), roles } };
}

// 用现有 LasParser 反读刚写出的文件：行数、MD 轴、NaN/NULL、单位与数值精度。
QString verifyWrittenLas( const QString &path, const PetrophysCurvePlan &plan, const QVector<double> &depths,
                          const QVector<double> &values )
{
  const auto invalid = [] { return QStringLiteral( "petrophysics_output_invalid" ); };
  QStringList names;
  QList<LasCurve> curves;
  QString error;
  if( !LasParser::parse( path, names, curves, &error ) )
    return invalid();
  if( names != ( QStringList{ QString::fromLatin1( kDepthMnemonic ), plan.outputMnemonic } ) || curves.size() != 2 )
    return invalid();
  const LasCurve &depth = curves.at( 0 );
  const LasCurve &value = curves.at( 1 );
  if( depth.unit != plan.depthUnit || value.unit != QLatin1String( kOutputUnit ) ||
      depth.values.size() != depths.size() || value.values.size() != values.size() )
    return invalid();
  for( int i = 0; i < depths.size(); ++i )
  {
    // 同一十进制文本 → 同一 double：MD 与有效值都要求逐位相等；缺测 ↔ NaN。
    const bool missing = std::isnan( values.at( i ) );
    if( !( depth.values.at( i ) == depths.at( i ) ) ||
         ( missing ? !std::isnan( value.values.at( i ) ) : !( value.values.at( i ) == round6( values.at( i ) ) ) ) )
      return invalid();
  }
  return {};
}

bool writeFile( const QString &path, const QByteArray &bytes )
{
  QSaveFile file( path );
  return file.open( QIODevice::WriteOnly ) && file.write( bytes ) == bytes.size() && file.commit();
}

// 自产 LAS 文本的有界内存解析：头段交给 LasParser::scanSections（同一 WRAP/~C/NULL
// 口径），~A 两列按解析器同语义取值（token→double，NULL/非数 → NaN）。
QString parseOwnedLas( const QByteArray &bytes, QVector<double> *depths, QVector<double> *values )
{
  const auto invalid = [] { return QStringLiteral( "petrophysics_output_invalid" ); };
  LasParser::SectionMap sections;
  QList<LasIssue> issues;
  if( !LasParser::scanSections( bytes, &sections, &issues ) || !sections.ok || sections.asciiDataOffset < 0 ||
      sections.header.wrap || sections.header.delimiter != 0 ||
      sections.header.curveNames.size() != 2 || sections.header.curveNames.first() != QLatin1String( kDepthMnemonic ) )
    return invalid();
  const double nullValue = sections.header.nullValue;
  const char *begin = bytes.constData() + sections.asciiDataOffset;
  const char *end = bytes.constData() + bytes.size();
  if( const void *stop = std::memchr( begin, 0x1A, size_t( end - begin ) ) )
    end = static_cast<const char *>( stop );
  depths->clear();
  values->clear();
  const char *cursor = begin;
  while( cursor < end )
  {
    const char *lineEnd = static_cast<const char *>( std::memchr( cursor, '\n', size_t( end - cursor ) ) );
    const char *stop = lineEnd ? lineEnd : end;
    double numbers[2] = { kNan, kNan };
    int count = 0;
    const char *token = nullptr;
    for( const char *p = cursor;; ++p )
    {
      const bool blank = p >= stop || *p == ' ' || *p == '\t' || *p == '\r';
      if( !blank && !token )
        token = p;
      if( blank && token )
      {
        if( count < 2 )
        {
          bool ok = false;
          const double number = QByteArray::fromRawData( token, int( p - token ) ).toDouble( &ok );
          numbers[count] = ok && number == number && number != nullValue ? number : kNan;
        }
        ++count;
        token = nullptr;
      }
      if( p >= stop )
        break;
    }
    if( count > 0 )
    {
      if( count != 2 )
        return invalid();
      if( depths->size() >= kMaxSamplesPerRole )
        return invalid();
      depths->append( numbers[0] );
      values->append( numbers[1] );
    }
    if( !lineEnd )
      break;
    cursor = lineEnd + 1;
  }
  if( depths->isEmpty() )
    return invalid();
  return {};
}

} // namespace

QString computePetrophysCurve( const PetrophysCurvePlan &plan, const FrozenSnapshot &snapshot,
                               const QString &privateDir, const QString &operationId,
                               const std::function<bool()> &cancelled, ComputeResult *out )
{
  *out = ComputeResult{};
  const auto fail = [out]( const QString &code ) {
    out->ok = false;
    out->code = code;
    out->values.clear();
    out->qcJson.clear();
    return code;
  };
  const auto stopped = [&] { return cancelled && cancelled(); };
  const int n = plan.sampleCount;
  if( privateDir.isEmpty() || !isOpaqueId( operationId ) || snapshot.depths.size() != n ||
      snapshot.curves.size() != plan.roles.size() )
    return fail( QStringLiteral( "petrophysics_invalid_plan" ) );
  for( const FrozenCurve &curve : snapshot.curves )
    if( curve.values.size() != n )
      return fail( QStringLiteral( "petrophysics_invalid_plan" ) );
  if( stopped() )
    return fail( QStringLiteral( "cancelled" ) );
  const QString lasPath = QDir( privateDir ).filePath( QLatin1String( kOutputFile ) );
  const QString qcPath = QDir( privateDir ).filePath( QLatin1String( kQcFile ) );
  const auto discard = [&] {
    // 失败/取消只清自己的未提交 attempt 成员；绝不触碰输入或其它操作。
    QFile::remove( lasPath );
    QFile::remove( qcPath );
  };
  // 基线只来自冻结计划：窗口极值已在物化时解析并随计划摘要冻结，这里用快照复核
  // 一致性而不是重新推导（被改过的快照或与计划不符 → 拒，不出数）。
  const double grMin = plan.grBaselineMin, grMax = plan.grBaselineMax;
  const bool baselineResolved = plan.grBaselineResolved;
  {
    PetrophysCurvePlan checked = plan;
    const QString problem = resolveFrozenBaseline( snapshot, &checked );
    if( !problem.isEmpty() )
      return fail( problem );
    if( checked.grBaselineMin != grMin || checked.grBaselineMax != grMax )
      return fail( QStringLiteral( "petrophysics_result_mismatch" ) );
  }
  QVector<double> values;
  QString code = runKernel( plan, snapshot, grMin, grMax, &values );
  if( !code.isEmpty() )
    return fail( code );
  if( stopped() )
    return fail( QStringLiteral( "cancelled" ) );
  for( double &value : values )
    if( !std::isnan( value ) && !std::isfinite( value ) )
      value = kNan; // 结果非有限 → 缺测表示；depth 与结果始终行对齐
  const paleo::petrophys::CurveStats stats = paleo::petrophys::curveStats( values.constData(), n );
  if( stats.valid == 0 )
    return fail( QStringLiteral( "petrophysics_all_missing" ) ); // 全无有效结果不发布成功空曲线
  const Anomalies anomalies = anomalyJson( plan, snapshot.depths, values );
  QVector<double> depths( n );
  for( int i = 0; i < n; ++i )
  {
    depths[i] = round6( snapshot.depths.at( i ) );
    // 写出前的 MD 文本精度检查：6 位小数后仍须严格递增（步长过细会折叠）。
    if( !std::isfinite( depths.at( i ) ) || ( i > 0 && !( depths.at( i ) > depths.at( i - 1 ) ) ) )
      return fail( QStringLiteral( "petrophysics_depth_precision_loss" ) );
  }
  const QString description = plan.outputDescription.isEmpty() ? formulaLabel( plan.formula ) : plan.outputDescription;
  const QList<LasCurve> curves{
      { QString::fromLatin1( kDepthMnemonic ), plan.depthUnit,
        QStringLiteral( "Measured depth (MD); reference: " ) + plan.depthReference, depths },
      { plan.outputMnemonic, QString::fromLatin1( kOutputUnit ), description, values } };
  LasWriteOptions options;
  options.wellName = plan.wellName;
  options.valuePrecision = kLasValuePrecision;
  QString error;
  if( stopped() )
    return fail( QStringLiteral( "cancelled" ) );
  if( !LasWriter::writeLasFile( lasPath, curves, options, &error ) )
    return fail( QStringLiteral( "petrophysics_output_write_failed" ) );
  code = verifyWrittenLas( lasPath, plan, depths, values );
  if( !code.isEmpty() )
  {
    discard();
    return fail( code );
  }
  QFile lasFile( lasPath );
  const QByteArray lasBytes = lasFile.open( QIODevice::ReadOnly ) ? lasFile.readAll() : QByteArray();
  if( lasBytes.isEmpty() || lasBytes.size() > kMaxOutputBytes )
  {
    discard();
    return fail( QStringLiteral( "petrophysics_output_budget_exceeded" ) );
  }
  out->outputSha256 = sha256Hex( lasBytes );
  out->outputBytes = lasBytes.size();
  if( stopped() )
  {
    discard();
    return fail( QStringLiteral( "cancelled" ) );
  }
  QJsonArray roles;
  for( const RolePlan &role : plan.roles )
    roles.append( roleJson( role, true ) );
  const QJsonObject qc{ { QStringLiteral( "schema" ), QString::fromLatin1( kQcSchema ) },
                        { QStringLiteral( "operation_id" ), operationId },
                        { QStringLiteral( "capability" ), QString::fromLatin1( kCapabilityId ) },
                        { QStringLiteral( "contract_version" ), plan.contractVersion },
                        { QStringLiteral( "algorithm" ), QString::fromLatin1( kAlgorithmId ) },
                        { QStringLiteral( "implementation_version" ), plan.implementationVersion },
                        { QStringLiteral( "formula" ), formulaId( plan.formula ) },
                        { QStringLiteral( "archie_inline_density" ), plan.archieInlineDensity },
                        { QStringLiteral( "well" ), wellJson( plan ) },
                        { QStringLiteral( "wellbore" ), wellboreJson( plan ) },
                        { QStringLiteral( "window" ), windowJson( plan ) },
                        { QStringLiteral( "driver_role" ), roleId( plan.driverRole ) },
                        { QStringLiteral( "roles" ), roles },
                        { QStringLiteral( "effective_parameters" ), detail::scalarMapJson( plan.effectiveParameters ) },
                        { QStringLiteral( "canonical_constants" ), detail::scalarMapJson( plan.canonical ) },
                        { QStringLiteral( "gr_baseline" ), grBaselineJson( plan, baselineResolved, grMin, grMax ) },
                        { QStringLiteral( "quality_policy" ),
                          QJsonObject{ { QStringLiteral( "missing_rule" ),
                                         QStringLiteral( "non_finite_or_curve_null_or_source_null_bit" ) },
                                       { QStringLiteral( "threshold_anomaly" ), QStringLiteral( "counted_not_dropped" ) },
                                       { QStringLiteral( "edited" ), QStringLiteral( "counted_not_dropped" ) },
                                       { QStringLiteral( "value_selection" ),
                                         plan.processed ? QStringLiteral( "processed" ) : QStringLiteral( "raw" ) } } },
                        { QStringLiteral( "result" ), resultJson( plan, stats ) },
                        { QStringLiteral( "qc_band" ),
                          QJsonObject{ { QStringLiteral( "enabled" ), plan.qcBandEnabled },
                                        { QStringLiteral( "lo" ), plan.qcLo },
                                        { QStringLiteral( "hi" ), plan.qcHi },
                                        { QStringLiteral( "anomaly_interval_count" ), double( anomalies.count ) },
                                        { QStringLiteral( "anomaly_intervals_truncated" ), anomalies.truncated },
                                        { QStringLiteral( "anomaly_intervals" ), anomalies.rows } } },
                        { QStringLiteral( "output" ),
                          QJsonObject{ { QStringLiteral( "port" ), QString::fromLatin1( kOutputPort ) },
                                        { QStringLiteral( "file" ), QString::fromLatin1( kOutputFile ) },
                                        { QStringLiteral( "format" ), QStringLiteral( "LAS 2.0" ) },
                                        { QStringLiteral( "rows" ), n },
                                        { QStringLiteral( "mnemonic" ), plan.outputMnemonic },
                                        { QStringLiteral( "unit" ), QString::fromLatin1( kOutputUnit ) },
                                        { QStringLiteral( "depth_unit" ), plan.depthUnit },
                                        { QStringLiteral( "depth_reference" ), plan.depthReference },
                                        { QStringLiteral( "sha256" ), out->outputSha256 },
                                        { QStringLiteral( "byte_size" ), double( lasBytes.size() ) },
                                        { QStringLiteral( "value_precision_decimals" ), kLasValuePrecision },
                                        { QStringLiteral( "text_precision_note" ),
                                          QStringLiteral( "decimal text with 6 fractional digits; not bit-exact IEEE double" ) } } },
                        { QStringLiteral( "read_metrics" ), detail::scalarMapJson( plan.readMetrics ) },
                        { QStringLiteral( "estimate" ), detail::scalarMapJson( plan.estimate ) },
                        { QStringLiteral( "limits" ), limitsJson() },
                        { QStringLiteral( "result_kind" ), QStringLiteral( "agent_result_computed_curve" ) },
                        { QStringLiteral( "scope_note" ),
                          QStringLiteral( "declared MD window analysis; not a stratigraphic unit; not written to the "
                                          "well_log model; no primary selection or display change" ) } };
  out->qcJson = QJsonDocument( qc ).toJson( QJsonDocument::Compact );
  if( out->qcJson.size() > kMaxQcBytes || lasBytes.size() + out->qcJson.size() > kMaxOutputBytes )
  {
    // 科学成果文件里的必要事实不为聊天预算截断：超过合同即在发布前失败。
    discard();
    out->qcJson.clear();
    return fail( QStringLiteral( "petrophysics_output_budget_exceeded" ) );
  }
  if( !writeFile( qcPath, out->qcJson ) )
  {
    discard();
    out->qcJson.clear();
    return fail( QStringLiteral( "petrophysics_output_write_failed" ) );
  }
  if( stopped() )
  {
    discard();
    out->qcJson.clear();
    return fail( QStringLiteral( "cancelled" ) );
  }
  out->qcSha256 = sha256Hex( out->qcJson );
  out->qcBytes = out->qcJson.size();
  out->values = values;
  const QVariantMap wellSummary{ { QStringLiteral( "catalog_entity_id" ), plan.well.catalogEntityId },
                                 { QStringLiteral( "name" ), plan.wellName } };
  const QVariantMap windowSummary{ { QStringLiteral( "first_sample" ), QString::number( plan.firstSample ) },
                                   { QStringLiteral( "sample_count" ), plan.sampleCount },
                                   { QStringLiteral( "md_first" ), plan.mdFirst },
                                   { QStringLiteral( "md_last" ), plan.mdLast },
                                   { QStringLiteral( "depth_unit" ), plan.depthUnit },
                                   { QStringLiteral( "depth_reference" ), plan.depthReference } };
  const QVariantMap baselineSummary{
      { QStringLiteral( "mode" ), plan.grBaselineMode },
      { QStringLiteral( "min" ), baselineResolved ? QVariant( grMin ) : QVariant() },
      { QStringLiteral( "max" ), baselineResolved ? QVariant( grMax ) : QVariant() },
      { QStringLiteral( "unit" ), plan.grBaselineUnit }
  };
  const QVariantMap resultSummary{ { QStringLiteral( "mnemonic" ), plan.outputMnemonic },
                                   { QStringLiteral( "unit" ), QString::fromLatin1( kOutputUnit ) },
                                   { QStringLiteral( "samples" ), stats.n },
                                   { QStringLiteral( "valid" ), stats.valid },
                                   { QStringLiteral( "missing" ), stats.nulls },
                                   { QStringLiteral( "min" ), stats.valid ? QVariant( stats.min ) : QVariant() },
                                   { QStringLiteral( "max" ), stats.valid ? QVariant( stats.max ) : QVariant() },
                                   { QStringLiteral( "mean" ), stats.valid ? QVariant( stats.mean ) : QVariant() } };
  const QVariantMap bandSummary{ { QStringLiteral( "enabled" ), plan.qcBandEnabled },
                                 { QStringLiteral( "lo" ), plan.qcLo },
                                 { QStringLiteral( "hi" ), plan.qcHi },
                                 { QStringLiteral( "anomaly_intervals" ), qlonglong( anomalies.count ) },
                                 { QStringLiteral( "anomaly_intervals_truncated" ), anomalies.truncated } };
  const QVariantMap outputSummary{ { QStringLiteral( "port" ), QString::fromLatin1( kOutputPort ) },
                                   { QStringLiteral( "file" ), QString::fromLatin1( kOutputFile ) },
                                   { QStringLiteral( "rows" ), n },
                                   { QStringLiteral( "sha256" ), out->outputSha256 },
                                   { QStringLiteral( "byte_size" ), qlonglong( lasBytes.size() ) } };
  const QVariantMap qcSummary{ { QStringLiteral( "port" ), QString::fromLatin1( kQcPort ) },
                               { QStringLiteral( "byte_size" ), qlonglong( out->qcBytes ) } };
  out->summary = QVariantMap{
      { QStringLiteral( "formula" ), formulaId( plan.formula ) },
      { QStringLiteral( "well" ), wellSummary },
      { QStringLiteral( "window" ), windowSummary },
      { QStringLiteral( "driver_role" ), roleId( plan.driverRole ) },
      { QStringLiteral( "alignment" ), rolesSummary( plan ) },
      { QStringLiteral( "gr_baseline" ), baselineSummary },
      { QStringLiteral( "result" ), resultSummary },
      { QStringLiteral( "qc_band" ), bandSummary },
      { QStringLiteral( "output" ), outputSummary },
      { QStringLiteral( "qc" ), qcSummary },
      { QStringLiteral( "read_metrics" ), plan.readMetrics },
      { QStringLiteral( "result_kind" ), QStringLiteral( "agent_result_computed_curve" ) },
      { QStringLiteral( "scope_note" ),
        QStringLiteral( "declared MD window; not a stratigraphic unit; not written to the well_log model" ) }
  };
  out->ok = true;
  out->code = QStringLiteral( "ok" );
  return {};
}

QVariantMap petrophysOutputExtra( const PetrophysCurvePlan &plan, const ComputeResult &result )
{
  QStringList sources;
  for( const RolePlan &role : plan.roles )
    if( !sources.contains( role.ref.sourceVersionId ) )
      sources.append( role.ref.sourceVersionId );
  return { { QStringLiteral( "kind" ), QStringLiteral( "agent_result_computed_curve" ) },
           { QStringLiteral( "algorithm_id" ), QString::fromLatin1( kAlgorithmId ) },
           { QStringLiteral( "capability_id" ), QString::fromLatin1( kCapabilityId ) },
           { QStringLiteral( "capability_contract_version" ), plan.contractVersion },
           { QStringLiteral( "formula" ), formulaId( plan.formula ) },
           { QStringLiteral( "archie_inline_density" ), plan.archieInlineDensity },
           { QStringLiteral( "mnemonic" ), plan.outputMnemonic },
           { QStringLiteral( "value_unit" ), QString::fromLatin1( kOutputUnit ) },
           { QStringLiteral( "depth_type" ), QStringLiteral( "MD" ) },
           { QStringLiteral( "depth_unit" ), plan.depthUnit },
           { QStringLiteral( "depth_reference" ), plan.depthReference },
           { QStringLiteral( "md_first" ), plan.mdFirst },
           { QStringLiteral( "md_last" ), plan.mdLast },
           { QStringLiteral( "first_sample" ), QString::number( plan.firstSample ) },
           { QStringLiteral( "sample_count" ), plan.sampleCount },
           { QStringLiteral( "well_entity_id" ), plan.well.catalogEntityId },
           { QStringLiteral( "well_model_id" ), QString::number( plan.well.modelWellId ) },
           { QStringLiteral( "wellbore_status" ), plan.wellboreStatus },
           { QStringLiteral( "source_version_ids" ), sources },
           { QStringLiteral( "qc_sha256" ), result.qcSha256 },
           { QStringLiteral( "gr_baseline_mode" ), plan.grBaselineMode },
           { QStringLiteral( "unit_scope" ), QStringLiteral( "declared_md_window_not_stratigraphic_unit" ) } };
}

QVariantMap petrophysQcExtra( const PetrophysCurvePlan &plan, const ComputeResult &result )
{
  QVariantMap extra = petrophysOutputExtra( plan, result );
  extra.insert( QStringLiteral( "kind" ), QStringLiteral( "agent_result_qc" ) );
  extra.insert( QStringLiteral( "output_sha256" ), result.outputSha256 );
  return extra;
}

QJsonObject buildCurveReadPage( const PetrophysCurvePlan &plan, const QByteArray &lasBytes, const QByteArray &qcBytes,
                                const ReadSelection &selection, const QString &operationId, QString *code,
                                const QString &computedByOperationId )
{
  const auto fail = [code]( const QString &value ) {
    if( code )
      *code = value;
    return QJsonObject();
  };
  if( code )
    code->clear();
  const QString computedBy = computedByOperationId.isEmpty() ? operationId : computedByOperationId;
  if( !isOpaqueId( operationId ) || !isOpaqueId( computedBy ) )
    return fail( QStringLiteral( "petrophysics_result_invalid" ) );
  // 先证明这是本原子生成且在硬上限内的成果，再有界解析。
  if( lasBytes.isEmpty() || lasBytes.size() > kMaxOutputBytes || qcBytes.isEmpty() || qcBytes.size() > kMaxQcBytes )
    return fail( QStringLiteral( "petrophysics_result_invalid" ) );
  QJsonParseError parseError;
  const QJsonDocument document = QJsonDocument::fromJson( qcBytes, &parseError );
  if( parseError.error != QJsonParseError::NoError || !document.isObject() )
    return fail( QStringLiteral( "petrophysics_qc_invalid" ) );
  const QJsonObject qc = document.object();
  const QJsonObject output = qc.value( QStringLiteral( "output" ) ).toObject();
  if( qc.value( QStringLiteral( "schema" ) ).toString() != QLatin1String( kQcSchema ) ||
      qc.value( QStringLiteral( "capability" ) ).toString() != QLatin1String( kCapabilityId ) ||
      qc.value( QStringLiteral( "operation_id" ) ).toString() != computedBy ||
      qc.value( QStringLiteral( "formula" ) ).toString() != formulaId( plan.formula ) ||
      output.value( QStringLiteral( "sha256" ) ).toString() != sha256Hex( lasBytes ) ||
      output.value( QStringLiteral( "rows" )).toInt( -1 ) < 1 ||
      output.value( QStringLiteral( "rows" ) ).toInt() > kMaxSamplesPerRole )
    return fail( QStringLiteral( "petrophysics_result_mismatch" ) );
  QVector<double> depths, values;
  const QString parsed = parseOwnedLas( lasBytes, &depths, &values );
  if( !parsed.isEmpty() )
    return fail( parsed );
  if( depths.size() != output.value( QStringLiteral( "rows" ) ).toInt() ||
      output.value( QStringLiteral( "mnemonic" ) ).toString() != plan.outputMnemonic )
    return fail( QStringLiteral( "petrophysics_result_mismatch" ) );
  const qlonglong rows = depths.size();
  if( selection.rowCount < 1 || selection.rowCount > kMaxReadRows || selection.firstRow < 0 )
    return fail( QStringLiteral( "petrophysics_read_page_invalid" ) );
  const qlonglong first = qMin( selection.firstRow, rows );
  const qlonglong last = qMin( rows, first + selection.rowCount );
  QJsonArray page;
  for( qlonglong i = first; i < last; ++i )
  {
    const bool missing = std::isnan( values.at( int( i ) ) );
    page.append( QJsonObject{ { QStringLiteral( "md" ), depths.at( int( i ) ) },
                              { QStringLiteral( "value" ), missing ? QJsonValue( QJsonValue::Null ) : QJsonValue( values.at( int( i ) ) ) },
                              { QStringLiteral( "status" ), missing ? QStringLiteral( "missing" ) : QStringLiteral( "ok" ) } } );
  }
  const bool more = last < rows;
  // 读取页是行窗：QC 只带摘要，越界区间全表留在 QC.json（不随每一页重复，页也更小）。
  QJsonObject band = qc.value( QStringLiteral( "qc_band" ) ).toObject();
  band.remove( QStringLiteral( "anomaly_intervals" ) );
  QJsonArray roles;
  for( const RolePlan &role : plan.roles )
    roles.append( QJsonObject{ { QStringLiteral( "role" ), roleId( role.role ) },
                               { QStringLiteral( "curve" ), role.curveName },
                               { QStringLiteral( "unit" ), role.unit.canonicalUnit },
                               { QStringLiteral( "alignment" ), role.resampled ? QStringLiteral( "resample_linear" )
                                                                               : QStringLiteral( "exact" ) },
                               { QStringLiteral( "missing" ), double( role.missing ) },
                               { QStringLiteral( "uncovered" ), double( role.uncovered ) } } );
  return { { QStringLiteral( "contract" ), QString::fromLatin1( kReadContract ) },
           { QStringLiteral( "ok" ), true },
           { QStringLiteral( "code" ), QStringLiteral( "ok" ) },
           { QStringLiteral( "operation_id" ), operationId },
           { QStringLiteral( "computed_by_operation_id" ), computedBy }, // publish 记录指向其源 compute 记录
           { QStringLiteral( "capability" ), QString::fromLatin1( kCapabilityId ) },
           { QStringLiteral( "contract_version" ), plan.contractVersion },
           { QStringLiteral( "formula" ), formulaId( plan.formula ) },
           { QStringLiteral( "well" ), wellJson( plan ) },
           { QStringLiteral( "wellbore" ), wellboreJson( plan ) },
           { QStringLiteral( "curve" ),
             QJsonObject{ { QStringLiteral( "mnemonic" ), plan.outputMnemonic },
                           { QStringLiteral( "unit" ), QString::fromLatin1( kOutputUnit ) },
                           { QStringLiteral( "depth_type" ), QStringLiteral( "MD" ) },
                           { QStringLiteral( "depth_unit" ), plan.depthUnit },
                           { QStringLiteral( "depth_reference" ), plan.depthReference } } },
           { QStringLiteral( "artifact" ),
             QJsonObject{ { QStringLiteral( "port" ), QString::fromLatin1( kOutputPort ) },
                           { QStringLiteral( "sha256" ), output.value( QStringLiteral( "sha256" ) ) },
                           { QStringLiteral( "byte_size" ), double( lasBytes.size() ) },
                           { QStringLiteral( "rows" ), double( rows ) },
                           { QStringLiteral( "value_precision_decimals" ), kLasValuePrecision } } },
           { QStringLiteral( "page" ),
             QJsonObject{ { QStringLiteral( "first_row" ), QString::number( first ) },
                           { QStringLiteral( "returned" ), double( last - first ) },
                           { QStringLiteral( "has_more" ), more },
                           { QStringLiteral( "next_cursor" ), more ? QJsonValue( QString::number( last ) ) : QJsonValue( QJsonValue::Null ) } } },
           { QStringLiteral( "rows" ), page },
           { QStringLiteral( "qc" ),
             QJsonObject{ { QStringLiteral( "result" ), qc.value( QStringLiteral( "result" ) ) },
                           { QStringLiteral( "qc_band" ), band },
                           { QStringLiteral( "gr_baseline" ), qc.value( QStringLiteral( "gr_baseline" ) ) },
                           { QStringLiteral( "roles" ), roles } } },
           { QStringLiteral( "result_kind" ), QStringLiteral( "agent_result_computed_curve" ) },
           { QStringLiteral( "scope_note" ),
             QStringLiteral( "declared MD window; not a stratigraphic unit; not written to the well_log model" ) } };
}

} // namespace paleo::petrophys_atom

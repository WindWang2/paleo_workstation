// 层：数据
// services/synthetictraceplan.cpp — L1 冻结计划序列化、资源估算、一致性校验与摘要。
#include "synthetictracecontract.h"
#include "synthetictrace_internal.h"

#include <QCryptographicHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QSet>

#include <algorithm>
#include <cmath>
#include <limits>

namespace paleo::synthetic_atom
{
namespace
{

using detail::addChecked;
using detail::mulChecked;

QString sha256Hex( const QJsonObject &object )
{
  return QString::fromLatin1(
      QCryptographicHash::hash( QJsonDocument( object ).toJson( QJsonDocument::Compact ),
                                QCryptographicHash::Sha256 )
          .toHex() );
}

bool finiteDouble( const QJsonObject &obj, const QString &name, double *out )
{
  const QJsonValue v = obj.value( name );
  if( !v.isDouble() || !std::isfinite( v.toDouble() ) )
    return false;
  if( out )
    *out = v.toDouble();
  return true;
}

bool intInRange( const QJsonObject &obj, const QString &name, int lo, int hi, int *out )
{
  const QJsonValue v = obj.value( name );
  if( !v.isDouble() )
    return false;
  const double d = v.toDouble();
  if( !std::isfinite( d ) || d != std::floor( d ) || d < double( lo ) || d > double( hi ) )
    return false;
  if( out )
    *out = int( d );
  return true;
}

bool nonNegCount( const QJsonObject &obj, const QString &name, qint64 maxVal, qint64 *out )
{
  const QJsonValue v = obj.value( name );
  if( !v.isDouble() )
    return false;
  const double d = v.toDouble();
  if( !std::isfinite( d ) || d != std::floor( d ) || d < 0.0 || d > double( maxVal ) )
    return false;
  if( out )
    *out = qint64( d );
  return true;
}

bool parseWindowSelection( const QJsonObject &obj, CurveWindowSelection *out, QString *code )
{
  if( !obj.value( QStringLiteral( "input_ref" ) ).isObject() )
  {
    if( code )
      *code = QStringLiteral( "synthetic_invalid_plan" );
    return false;
  }
  CurveWindowSelection sel;
  if( !parseCurveInputRef( obj.value( QStringLiteral( "input_ref" ) ).toObject(), &sel.ref, code ) )
    return false;
  if( !intInRange( obj, QStringLiteral( "first_sample" ), 0, std::numeric_limits<int>::max(), &sel.firstSample ) ||
      !intInRange( obj, QStringLiteral( "sample_count" ), kMinCurveSamples, kMaxCurveSamples, &sel.sampleCount ) ||
      qint64( sel.firstSample ) > sel.ref.totalSamples - qint64( sel.sampleCount ) )
  {
    if( code )
      *code = QStringLiteral( "synthetic_invalid_plan" );
    return false;
  }
  *out = sel;
  return true;
}

QJsonObject windowSelectionJson( const CurveWindowSelection &sel )
{
  return { { QStringLiteral( "input_ref" ), curveInputRefJson( sel.ref ) },
           { QStringLiteral( "first_sample" ), sel.firstSample },
           { QStringLiteral( "sample_count" ), sel.sampleCount } };
}

QJsonObject planBodyJson( const SyntheticTracePlan &plan )
{
  return {
      { QStringLiteral( "schema" ), QString::fromLatin1( kPlanSchema ) },
      { QStringLiteral( "contract_version" ), plan.contractVersion },
      { QStringLiteral( "implementation_version" ), plan.implementationVersion },
      { QStringLiteral( "well_ref" ), document::wellRefJson( plan.well ) },
      { QStringLiteral( "ac" ), windowSelectionJson( plan.ac ) },
      { QStringLiteral( "den" ), windowSelectionJson( plan.den ) },
      { QStringLiteral( "td_ref" ), tdSelectionRefJson( plan.tdRef ) },
      { QStringLiteral( "td_asset_id" ), plan.tdAssetId },
      { QStringLiteral( "td_version_id" ), plan.tdVersionId },
      { QStringLiteral( "target_volume_version_id" ), plan.targetVolumeVersionId },
      { QStringLiteral( "processed" ), plan.processed },
      { QStringLiteral( "wellbore_scope" ), plan.wellboreScope },
      { QStringLiteral( "wellbore_key" ), plan.wellboreKey },
      { QStringLiteral( "md_reference" ), plan.mdReference },
      { QStringLiteral( "ac_original_unit" ), plan.acOriginalUnit },
      { QStringLiteral( "ac_scale_to_us_per_m" ), plan.acScaleToUsPerM },
      { QStringLiteral( "den_original_unit" ), plan.denOriginalUnit },
      { QStringLiteral( "den_scale_to_g_per_cc" ), plan.denScaleToGPerCc },
      { QStringLiteral( "ac_depth_original_unit" ), plan.acDepthOriginalUnit },
      { QStringLiteral( "ac_depth_scale_to_m" ), plan.acDepthScaleToM },
      { QStringLiteral( "den_depth_original_unit" ), plan.denDepthOriginalUnit },
      { QStringLiteral( "den_depth_scale_to_m" ), plan.denDepthScaleToM },
      { QStringLiteral( "td_depth_original_unit" ), plan.tdDepthOriginalUnit },
      { QStringLiteral( "td_depth_scale_to_m" ), plan.tdDepthScaleToM },
      { QStringLiteral( "td_time_original_unit" ), plan.tdTimeOriginalUnit },
      { QStringLiteral( "td_time_type" ), plan.tdTimeType },
      { QStringLiteral( "td_time_reference" ), plan.tdTimeReference },
      { QStringLiteral( "td_time_sign" ), plan.tdTimeSign },
      { QStringLiteral( "td_time_scale_to_ms" ), plan.tdTimeScaleToMs },
      { QStringLiteral( "ricker_hz" ), plan.rickerHz },
      { QStringLiteral( "effective_parameters" ), detail::scalarMapJson( plan.effectiveParameters ) },
      { QStringLiteral( "estimate" ), detail::scalarMapJson( plan.estimate ) } };
}

} // namespace

QVariantMap ResourceEstimate::toVariantMap() const
{
  return { { QStringLiteral( "curve_samples" ), curveSamples },
           { QStringLiteral( "td_points" ), tdPoints },
           { QStringLiteral( "retained_interfaces" ), retainedInterfaces },
           { QStringLiteral( "output_samples" ), outputSamples },
           { QStringLiteral( "work_ops" ), qlonglong( workOps ) },
           { QStringLiteral( "prepare_curve_reserve_bytes" ), qlonglong( prepareCurveReserveBytes ) },
           { QStringLiteral( "td_parse_reserve_bytes" ), qlonglong( tdParseReserveBytes ) },
           { QStringLiteral( "compute_memory_bytes" ), qlonglong( computeMemoryBytes ) },
           { QStringLiteral( "max_output_bytes" ), qlonglong( maxOutputBytes ) } };
}

ResourceEstimate estimatePrepareResources( int curveSamples )
{
  ResourceEstimate est;
  if( curveSamples < kMinCurveSamples || curveSamples > kMaxCurveSamples )
  {
    est.code = QStringLiteral( "synthetic_window_out_of_range" );
    return est;
  }
  // 2 曲线窗口（depths f64 + values f64 + quality u32 + rawValues f64 + 转换后数组）
  qint64 perCurve = 0;
  qint64 both = 0;
  qint64 reserve = 0;
  if( !mulChecked( curveSamples, 64, &perCurve ) || !mulChecked( perCurve, 2, &both ) ||
      !addChecked( both, 256LL * 1024, &reserve ) || reserve > kMaxCurveReadBytes )
  {
    est.code = QStringLiteral( "budget_exceeded" );
    return est;
  }
  est.ok = true;
  est.code = QStringLiteral( "ok" );
  est.curveSamples = curveSamples;
  est.prepareCurveReserveBytes = reserve;
  est.tdParseReserveBytes = kTdParseConservativeReserveBytes;
  return est;
}

ResourceEstimate estimateComputeResources( int curveSamples, int tdPoints, int retainedInterfaces, int outputSamples )
{
  ResourceEstimate est;
  if( curveSamples < kMinCurveSamples || curveSamples > kMaxCurveSamples )
  {
    est.code = QStringLiteral( "synthetic_window_out_of_range" );
    return est;
  }
  if( tdPoints < 2 || tdPoints > kMaxTdPoints )
  {
    est.code = QStringLiteral( "synthetic_td_out_of_range" );
    return est;
  }
  if( retainedInterfaces < 1 )
  {
    est.code = QStringLiteral( "synthetic_no_reflectivity" );
    return est;
  }
  if( outputSamples <= 4 || outputSamples > kMaxOutputSamples )
  {
    est.code = QStringLiteral( "synthetic_output_budget_exceeded" );
    return est;
  }

  qint64 workOps = 0;
  if( !mulChecked( retainedInterfaces, outputSamples, &workOps ) || workOps > kMaxWorkOps )
  {
    est.code = QStringLiteral( "work_budget_exceeded" );
    return est;
  }

  // 快照矢量（curveSamples * 18 + tdPoints * 16）+ 核中间数组（merged * 24 + retained * 12）+ 输出（outputSamples * 12）+ 序列化缓冲
  qint64 curveMem = 0, tdMem = 0, rcMem = 0, outMem = 0, totalMem = 0, outFiles = 0;
  if( !mulChecked( curveSamples, 48, &curveMem ) || !mulChecked( tdPoints, 16, &tdMem ) ||
      !mulChecked( retainedInterfaces, 12, &rcMem ) || !mulChecked( outputSamples, 24, &outMem ) ||
      !addChecked( curveMem, tdMem, &totalMem ) || !addChecked( totalMem, rcMem, &totalMem ) ||
      !addChecked( totalMem, outMem, &totalMem ) || !addChecked( totalMem, 512LL * 1024, &totalMem ) ||
      totalMem > kMaxComputeMemoryBytes )
  {
    est.code = QStringLiteral( "budget_exceeded" );
    return est;
  }

  qint64 timeAmp = 0;
  if( !mulChecked( outputSamples, 12, &timeAmp ) || !addChecked( timeAmp, kMaxQcJsonBytes, &outFiles ) )
  {
    est.code = QStringLiteral( "budget_exceeded" );
    return est;
  }

  est.ok = true;
  est.code = QStringLiteral( "ok" );
  est.curveSamples = curveSamples;
  est.tdPoints = tdPoints;
  est.retainedInterfaces = retainedInterfaces;
  est.outputSamples = outputSamples;
  est.workOps = workOps;
  est.prepareCurveReserveBytes = estimatePrepareResources( curveSamples ).prepareCurveReserveBytes;
  est.tdParseReserveBytes = kTdParseConservativeReserveBytes;
  est.computeMemoryBytes = totalMem;
  est.maxOutputBytes = outFiles;
  return est;
}

QJsonObject SyntheticTracePlan::toJson() const
{
  QJsonObject obj = planBodyJson( *this );
  obj.insert( QStringLiteral( "materialized" ), materialized );
  obj.insert( QStringLiteral( "curve_samples" ), curveSamples );
  obj.insert( QStringLiteral( "td_points" ), tdPoints );
  obj.insert( QStringLiteral( "retained_interfaces" ), retainedInterfaces );
  obj.insert( QStringLiteral( "expected_output_samples" ), expectedOutputSamples );
  obj.insert( QStringLiteral( "min_retained_twt_ms" ), minRetainedTwtMs );
  obj.insert( QStringLiteral( "max_retained_twt_ms" ), maxRetainedTwtMs );
  obj.insert( QStringLiteral( "expected_t_start_ms" ), expectedTStartMs );
  obj.insert( QStringLiteral( "expected_t_end_ms" ), expectedTEndMs );
  obj.insert( QStringLiteral( "ac_edited_count" ), double( acEditedCount ) );
  obj.insert( QStringLiteral( "ac_out_of_range_count" ), double( acOutOfRangeCount ) );
  obj.insert( QStringLiteral( "den_edited_count" ), double( denEditedCount ) );
  obj.insert( QStringLiteral( "den_out_of_range_count" ), double( denOutOfRangeCount ) );
  obj.insert( QStringLiteral( "min_md_step_m" ), minMdStepM );
  obj.insert( QStringLiteral( "max_md_step_m" ), maxMdStepM );
  obj.insert( QStringLiteral( "median_md_step_m" ), medianMdStepM );
  obj.insert( QStringLiteral( "irregular_spacing" ), irregularSpacing );
  obj.insert( QStringLiteral( "ac_quant_max_abs_us_per_m" ), acQuantMaxAbsUsPerM );
  obj.insert( QStringLiteral( "den_quant_max_abs_g_per_cc" ), denQuantMaxAbsGPerCc );
  obj.insert( QStringLiteral( "snapshot_path" ), snapshotPath );
  obj.insert( QStringLiteral( "snapshot_sha256" ), snapshotSha256 );
  obj.insert( QStringLiteral( "snapshot_bytes" ), double( snapshotBytes ) );
  obj.insert( QStringLiteral( "read_metrics" ), detail::scalarMapJson( readMetrics ) );
  return obj;
}

bool SyntheticTracePlan::fromJson( const QJsonObject &json, SyntheticTracePlan *plan, QString *code )
{
  const auto fail = [code]( const QString &c ) {
    if( code )
      *code = c;
    return false;
  };
  if( json.value( QStringLiteral( "schema" ) ).toString() != QLatin1String( kPlanSchema ) )
    return fail( QStringLiteral( "synthetic_invalid_plan" ) );

  SyntheticTracePlan out;
  if( !intInRange( json, QStringLiteral( "contract_version" ), kContractVersion, kContractVersion,
                   &out.contractVersion ) ||
      !isBoundedText( json.value( QStringLiteral( "implementation_version" ) ).toString(), 32 ) )
    return fail( QStringLiteral( "synthetic_invalid_plan" ) );
  out.implementationVersion = json.value( QStringLiteral( "implementation_version" ) ).toString();

  if( !json.value( QStringLiteral( "well_ref" ) ).isObject() ||
      !document::wellRefFromJson( json.value( QStringLiteral( "well_ref" ) ).toObject(), out.well ) ||
      !out.well.modelAvailable )
    return fail( QStringLiteral( "synthetic_invalid_plan" ) );
  if( !parseWindowSelection( json.value( QStringLiteral( "ac" ) ).toObject(), &out.ac, code ) ||
      !parseWindowSelection( json.value( QStringLiteral( "den" ) ).toObject(), &out.den, code ) ||
      !parseTdSelectionRef( json.value( QStringLiteral( "td_ref" ) ).toObject(), &out.tdRef, code ) )
    return false;

  out.tdAssetId = json.value( QStringLiteral( "td_asset_id" ) ).toString();
  out.tdVersionId = json.value( QStringLiteral( "td_version_id" ) ).toString();
  out.targetVolumeVersionId = json.value( QStringLiteral( "target_volume_version_id" ) ).toString();
  if( !json.value( QStringLiteral( "processed" ) ).isBool() )
    return fail( QStringLiteral( "synthetic_invalid_plan" ) );
  out.processed = json.value( QStringLiteral( "processed" ) ).toBool();

  out.wellboreScope = json.value( QStringLiteral( "wellbore_scope" ) ).toString();
  out.wellboreKey = json.value( QStringLiteral( "wellbore_key" ) ).toString();
  out.mdReference = json.value( QStringLiteral( "md_reference" ) ).toString();

  out.acOriginalUnit = json.value( QStringLiteral( "ac_original_unit" ) ).toString();
  out.denOriginalUnit = json.value( QStringLiteral( "den_original_unit" ) ).toString();
  out.acDepthOriginalUnit = json.value( QStringLiteral( "ac_depth_original_unit" ) ).toString();
  out.denDepthOriginalUnit = json.value( QStringLiteral( "den_depth_original_unit" ) ).toString();
  out.tdDepthOriginalUnit = json.value( QStringLiteral( "td_depth_original_unit" ) ).toString();
  out.tdTimeOriginalUnit = json.value( QStringLiteral( "td_time_original_unit" ) ).toString();
  out.tdTimeType = json.value( QStringLiteral( "td_time_type" ) ).toString();
  out.tdTimeReference = json.value( QStringLiteral( "td_time_reference" ) ).toString();
  out.tdTimeSign = json.value( QStringLiteral( "td_time_sign" ) ).toString();

  if( !finiteDouble( json, QStringLiteral( "ac_scale_to_us_per_m" ), &out.acScaleToUsPerM ) ||
      !finiteDouble( json, QStringLiteral( "den_scale_to_g_per_cc" ), &out.denScaleToGPerCc ) ||
      !finiteDouble( json, QStringLiteral( "ac_depth_scale_to_m" ), &out.acDepthScaleToM ) ||
      !finiteDouble( json, QStringLiteral( "den_depth_scale_to_m" ), &out.denDepthScaleToM ) ||
      !finiteDouble( json, QStringLiteral( "td_depth_scale_to_m" ), &out.tdDepthScaleToM ) ||
      !finiteDouble( json, QStringLiteral( "td_time_scale_to_ms" ), &out.tdTimeScaleToMs ) ||
      !finiteDouble( json, QStringLiteral( "ricker_hz" ), &out.rickerHz ) ||
      !detail::scalarMap( json.value( QStringLiteral( "effective_parameters" ) ), &out.effectiveParameters ) ||
      !detail::scalarMap( json.value( QStringLiteral( "estimate" ) ), &out.estimate ) )
    return fail( QStringLiteral( "synthetic_invalid_plan" ) );

  if( !json.value( QStringLiteral( "materialized" ) ).isBool() )
    return fail( QStringLiteral( "synthetic_invalid_plan" ) );
  out.materialized = json.value( QStringLiteral( "materialized" ) ).toBool();

  if( out.materialized )
  {
    if( !intInRange( json, QStringLiteral( "curve_samples" ), kMinCurveSamples, kMaxCurveSamples,
                     &out.curveSamples ) ||
        !intInRange( json, QStringLiteral( "td_points" ), 2, kMaxTdPoints, &out.tdPoints ) ||
        !intInRange( json, QStringLiteral( "retained_interfaces" ), 1, kMaxCurveSamples * 2,
                     &out.retainedInterfaces ) ||
        !intInRange( json, QStringLiteral( "expected_output_samples" ), 5, kMaxOutputSamples,
                     &out.expectedOutputSamples ) ||
        !finiteDouble( json, QStringLiteral( "min_retained_twt_ms" ), &out.minRetainedTwtMs ) ||
        !finiteDouble( json, QStringLiteral( "max_retained_twt_ms" ), &out.maxRetainedTwtMs ) ||
        !finiteDouble( json, QStringLiteral( "expected_t_start_ms" ), &out.expectedTStartMs ) ||
        !finiteDouble( json, QStringLiteral( "expected_t_end_ms" ), &out.expectedTEndMs ) ||
        !nonNegCount( json, QStringLiteral( "ac_edited_count" ), out.curveSamples, &out.acEditedCount ) ||
        !nonNegCount( json, QStringLiteral( "ac_out_of_range_count" ), out.curveSamples, &out.acOutOfRangeCount ) ||
        !nonNegCount( json, QStringLiteral( "den_edited_count" ), out.curveSamples, &out.denEditedCount ) ||
        !nonNegCount( json, QStringLiteral( "den_out_of_range_count" ), out.curveSamples, &out.denOutOfRangeCount ) ||
        !finiteDouble( json, QStringLiteral( "min_md_step_m" ), &out.minMdStepM ) ||
        !finiteDouble( json, QStringLiteral( "max_md_step_m" ), &out.maxMdStepM ) ||
        !finiteDouble( json, QStringLiteral( "median_md_step_m" ), &out.medianMdStepM ) ||
        !json.value( QStringLiteral( "irregular_spacing" ) ).isBool() ||
        !finiteDouble( json, QStringLiteral( "ac_quant_max_abs_us_per_m" ), &out.acQuantMaxAbsUsPerM ) ||
        !finiteDouble( json, QStringLiteral( "den_quant_max_abs_g_per_cc" ), &out.denQuantMaxAbsGPerCc ) ||
        !nonNegCount( json, QStringLiteral( "snapshot_bytes" ), kMaxSnapshotBytes, &out.snapshotBytes ) ||
        !detail::scalarMap( json.value( QStringLiteral( "read_metrics" ) ), &out.readMetrics ) )
      return fail( QStringLiteral( "synthetic_invalid_plan" ) );
    out.irregularSpacing = json.value( QStringLiteral( "irregular_spacing" ) ).toBool();
    out.snapshotPath = json.value( QStringLiteral( "snapshot_path" ) ).toString();
    out.snapshotSha256 = json.value( QStringLiteral( "snapshot_sha256" ) ).toString();
  }

  const QString validErr = validateSyntheticPlan( out, out.materialized );
  if( !validErr.isEmpty() )
    return fail( validErr );
  *plan = out;
  return true;
}

QVariantMap SyntheticTracePlan::tdDependencyVariant() const
{
  if( tdAssetId.isEmpty() )
    return {};
  const document::TimeDepthDependency dep{ tdRef.use, tdRef.objectRef, tdAssetId };
  return dep.valid() ? dep.toVariantMap() : QVariantMap{};
}

QString validateSyntheticPlan( const SyntheticTracePlan &plan, bool materialized )
{
  if( plan.contractVersion != kContractVersion ||
      plan.implementationVersion != QLatin1String( kImplementationVersion ) ||
      !plan.well.modelAvailable || !plan.well.valid() )
    return QStringLiteral( "synthetic_invalid_plan" );
  if( plan.ac.ref.source.documentId != plan.well.documentId ||
      plan.den.ref.source.documentId != plan.well.documentId ||
      plan.tdRef.use.context.documentId != plan.well.documentId ||
      plan.ac.ref.wellId != plan.well.modelWellId || plan.den.ref.wellId != plan.well.modelWellId ||
      plan.tdRef.use.wellEntityId != plan.well.catalogEntityId ||
      plan.tdRef.use.modelWellId != plan.well.modelWellId ||
      plan.ac.ref.curveId == plan.den.ref.curveId || plan.ac.sampleCount != plan.den.sampleCount ||
      plan.ac.ref.depthReference != plan.den.ref.depthReference ||
      plan.ac.ref.wellboreKey != plan.den.ref.wellboreKey )
    return QStringLiteral( "synthetic_invalid_plan" );
  if( !resolveAcUnit( plan.ac.ref.unit ).ok || !resolveDenUnit( plan.den.ref.unit ).ok ||
      !resolveMdUnit( plan.ac.ref.depthUnit ).ok || !resolveMdUnit( plan.den.ref.depthUnit ).ok )
    return QStringLiteral( "synthetic_unit_unsupported" );
  if( !std::isfinite( plan.rickerHz ) || !( plan.rickerHz > kMinExclusiveRickerHz ) ||
      !( plan.rickerHz < kMaxExclusiveRickerHz ) )
    return QStringLiteral( "synthetic_frequency_out_of_range" );

  if( !materialized )
    return {};

  if( !isOpaqueId( plan.tdAssetId ) || !isOpaqueId( plan.tdVersionId ) ||
      ( plan.tdRef.use.context.targetVolume && !isOpaqueId( plan.targetVolumeVersionId ) ) )
    return QStringLiteral( "synthetic_invalid_plan" );
  if( plan.wellboreScope != QLatin1String( "well" ) && plan.wellboreScope != QLatin1String( "wellbore" ) )
    return QStringLiteral( "synthetic_invalid_plan" );
  if( plan.wellboreScope == QLatin1String( "wellbore" ) && !document::validWellboreKey( plan.wellboreKey ) )
    return QStringLiteral( "synthetic_invalid_plan" );
  if( plan.wellboreScope == QLatin1String( "well" ) && !plan.wellboreKey.isEmpty() )
    return QStringLiteral( "synthetic_invalid_plan" );
  if( !isBoundedText( plan.mdReference, kMaxTextLength ) ||
      !resolveAcUnit( plan.acOriginalUnit ).ok || !resolveDenUnit( plan.denOriginalUnit ).ok ||
      !resolveMdUnit( plan.acDepthOriginalUnit ).ok || !resolveMdUnit( plan.denDepthOriginalUnit ).ok ||
      !resolveMdUnit( plan.tdDepthOriginalUnit ).ok ||
      !resolveTdTimeUnits( plan.tdTimeOriginalUnit, plan.tdTimeType, plan.tdTimeSign ).ok ||
      !isBoundedText( plan.tdTimeReference, kMaxTextLength ) )
    return QStringLiteral( "synthetic_invalid_plan" );
  if( plan.curveSamples != plan.ac.sampleCount ||
      !detail::isHex64( plan.snapshotSha256 ) ||
      plan.snapshotPath != syntheticSnapshotRelativePath( plan.snapshotSha256 ) ||
      plan.snapshotBytes < 1 || plan.snapshotBytes > kMaxSnapshotBytes )
    return QStringLiteral( "synthetic_invalid_plan" );

  const ResourceEstimate est = estimateComputeResources( plan.curveSamples, plan.tdPoints,
                                                         plan.retainedInterfaces, plan.expectedOutputSamples );
  if( !est.ok )
    return est.code;
  return {};
}

QString syntheticPlanDigest( const SyntheticTracePlan &plan )
{
  return sha256Hex( planBodyJson( plan ) );
}

QString finalizeSyntheticPlan( const SyntheticTraceRequest &request, SyntheticTracePlan *plan )
{
  if( !request.hasPrepareInputs || !plan )
    return QStringLiteral( "synthetic_invalid_plan" );
  const ResourceEstimate prep = estimatePrepareResources( request.ac.sampleCount );
  if( !prep.ok )
    return prep.code;

  SyntheticTracePlan out;
  out.contractVersion = kContractVersion;
  out.implementationVersion = QString::fromLatin1( kImplementationVersion );
  out.well = request.well;
  out.ac = request.ac;
  out.den = request.den;
  out.tdRef = request.tdRef;
  out.processed = request.processed;
  out.wellboreKey = request.ac.ref.wellboreKey;
  out.wellboreScope = out.wellboreKey.isEmpty() ? QStringLiteral( "well" ) : QStringLiteral( "wellbore" );
  out.mdReference = request.ac.ref.depthReference;

  const UnitScale acUnit = resolveAcUnit( request.ac.ref.unit );
  const UnitScale denUnit = resolveDenUnit( request.den.ref.unit );
  const UnitScale acDepth = resolveMdUnit( request.ac.ref.depthUnit );
  const UnitScale denDepth = resolveMdUnit( request.den.ref.depthUnit );
  if( !acUnit.ok || !denUnit.ok || !acDepth.ok || !denDepth.ok )
    return QStringLiteral( "synthetic_unit_unsupported" );

  out.acOriginalUnit = acUnit.rawUnit;
  out.acScaleToUsPerM = acUnit.scale;
  out.denOriginalUnit = denUnit.rawUnit;
  out.denScaleToGPerCc = denUnit.scale;
  out.acDepthOriginalUnit = acDepth.rawUnit;
  out.acDepthScaleToM = acDepth.scale;
  out.denDepthOriginalUnit = denDepth.rawUnit;
  out.denDepthScaleToM = denDepth.scale;

  out.rickerHz = request.rickerHz;
  out.effectiveParameters = request.parameters;
  out.estimate = prep.toVariantMap();

  const QString err = validateSyntheticPlan( out, false );
  if( !err.isEmpty() )
    return err;
  *plan = out;
  return {};
}

QJsonObject syntheticPlanFacts( const SyntheticTracePlan &plan )
{
  QJsonObject obj{
      { QStringLiteral( "capability_id" ), QString::fromLatin1( kCapabilityId ) },
      { QStringLiteral( "contract_version" ), plan.contractVersion },
      { QStringLiteral( "implementation_version" ), plan.implementationVersion },
      { QStringLiteral( "well_entity_id" ), plan.well.catalogEntityId },
      { QStringLiteral( "model_well_id" ), QString::number( plan.well.modelWellId ) },
      { QStringLiteral( "wellbore_scope" ), plan.wellboreScope },
      { QStringLiteral( "md_reference" ), plan.mdReference },
      { QStringLiteral( "processed" ), plan.processed },
      { QStringLiteral( "ricker_hz" ), plan.rickerHz },
      { QStringLiteral( "curve_samples" ), plan.curveSamples },
      { QStringLiteral( "td_points" ), plan.tdPoints },
      { QStringLiteral( "retained_interfaces" ), plan.retainedInterfaces },
      { QStringLiteral( "expected_output_samples" ), plan.expectedOutputSamples },
      { QStringLiteral( "snapshot_sha256" ), plan.snapshotSha256 },
      { QStringLiteral( "td_binding_id" ), plan.tdRef.bindingId },
      { QStringLiteral( "td_object_id" ), QString::number( plan.tdRef.objectRef.id ) },
      { QStringLiteral( "td_object_revision" ), plan.tdRef.objectRef.revision } };
  if( !plan.wellboreKey.isEmpty() )
    obj.insert( QStringLiteral( "wellbore_key" ), plan.wellboreKey );
  return obj;
}

QString syntheticSnapshotRelativePath( const QString &sha256 )
{
  return QStringLiteral( ".paleo/capability-ops/synthetic-trace-snapshots/" ) + sha256 +
         QStringLiteral( "/snapshot.bin" );
}

QJsonObject normalizedSyntheticIntent( const QJsonObject &baseIntent, const QVariantMap &inputs,
                                       const QVariantMap &parameters, const QString &bindingMode )
{
  QJsonObject out = baseIntent;
  out.insert( QStringLiteral( "bindingMode" ),
              bindingMode.isEmpty() ? QStringLiteral( "pinned-value" ) : bindingMode );
  if( inputs.contains( QStringLiteral( "source_operation_id" ) ) )
  {
    out.insert( QStringLiteral( "inputs" ),
                QJsonObject{ { QStringLiteral( "source_operation_id" ),
                               inputs.value( QStringLiteral( "source_operation_id" ) ).toString() } } );
    out.insert( QStringLiteral( "parameters" ), QJsonObject{} );
    return out;
  }
  const QJsonObject rawInputs = QJsonObject::fromVariantMap( inputs );
  QJsonObject normInputs = rawInputs;
  double hz = kDefaultRickerHz;
  const QJsonObject rawParams = QJsonObject::fromVariantMap( parameters );
  if( rawParams.contains( QString::fromLatin1( key::kRickerHz ) ) &&
      rawParams.value( QString::fromLatin1( key::kRickerHz ) ).isDouble() )
    hz = rawParams.value( QString::fromLatin1( key::kRickerHz ) ).toDouble();
  out.insert( QStringLiteral( "inputs" ), normInputs );
  out.insert( QStringLiteral( "parameters" ),
              QJsonObject{ { QString::fromLatin1( key::kRickerHz ), hz } } );
  return out;
}

} // namespace paleo::synthetic_atom

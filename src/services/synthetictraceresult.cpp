// 层：数据
// services/synthetictraceresult.cpp — 见 synthetictraceresult.h。
#include "synthetictraceresult.h"
#include "algorithms/synthetictrace.h"
#include "synthetictrace_internal.h"
#include "toolresultprotocol.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QSaveFile>
#include <QtEndian>

#include <algorithm>
#include <cmath>
#include <cstring>

namespace paleo::synthetic_atom
{
namespace
{

bool regularFile( const QFileInfo &info )
{
  const bool junction = false
#ifdef Q_OS_WIN
      || info.isJunction()
#endif
      ;
  return info.isFile() && !info.isSymLink() && !junction;
}

QByteArray encodeLittleEndianF64( const std::vector<double> &values )
{
  QByteArray bytes;
  bytes.resize( qsizetype( values.size() ) * 8 );
  char *dst = bytes.data();
  for( size_t i = 0; i < values.size(); ++i )
  {
    quint64 bits = 0;
    std::memcpy( &bits, &values[i], sizeof( bits ) );
    const quint64 le = qToLittleEndian( bits );
    std::memcpy( dst + qsizetype( i ) * 8, &le, 8 );
  }
  return bytes;
}

QByteArray encodeLittleEndianF32( const std::vector<float> &values )
{
  QByteArray bytes;
  bytes.resize( qsizetype( values.size() ) * 4 );
  char *dst = bytes.data();
  for( size_t i = 0; i < values.size(); ++i )
  {
    quint32 bits = 0;
    std::memcpy( &bits, &values[i], sizeof( bits ) );
    const quint32 le = qToLittleEndian( bits );
    std::memcpy( dst + qsizetype( i ) * 4, &le, 4 );
  }
  return bytes;
}

bool decodeF64Value( const char *ptr, double *out )
{
  quint64 le = 0;
  std::memcpy( &le, ptr, 8 );
  const quint64 bits = qFromLittleEndian( le );
  double v = 0.0;
  std::memcpy( &v, &bits, 8 );
  if( !std::isfinite( v ) )
    return false;
  *out = v;
  return true;
}

bool decodeF32Value( const char *ptr, float *out )
{
  quint32 le = 0;
  std::memcpy( &le, ptr, 4 );
  const quint32 bits = qFromLittleEndian( le );
  float v = 0.0f;
  std::memcpy( &v, &bits, 4 );
  if( !std::isfinite( v ) )
    return false;
  *out = v;
  return true;
}

bool writeAndVerifyBinary( const QString &path, const QByteArray &expectedBytes, QString *shaOut, qint64 *sizeOut )
{
  QSaveFile saver( path );
  if( !saver.open( QIODevice::WriteOnly ) || saver.write( expectedBytes ) != expectedBytes.size() || !saver.commit() )
    return false;
  const QFileInfo fi( path );
  if( !regularFile( fi ) || fi.size() != expectedBytes.size() )
    return false;
  QFile file( path );
  if( !file.open( QIODevice::ReadOnly ) )
    return false;
  const QByteArray readBack = file.read( expectedBytes.size() + 1 );
  if( readBack != expectedBytes )
    return false;
  *shaOut = QString::fromLatin1( QCryptographicHash::hash( readBack, QCryptographicHash::Sha256 ).toHex() );
  *sizeOut = readBack.size();
  return true;
}

QJsonObject buildQcObject( const SyntheticTracePlan &plan, const QString &operationId,
                           const paleo::algorithms::synthetic::SyntheticTraceOutput &core,
                           const QString &timeSha, qint64 timeBytes,
                           const QString &ampSha, qint64 ampBytes )
{
  const int n = int( core.twtMs.size() );
  const double firstTwt = core.twtMs.front();
  const double lastTwt = core.twtMs.back();

  QJsonObject acInput{
      { QStringLiteral( "input_ref" ), curveInputRefJson( plan.ac.ref ) },
      { QStringLiteral( "first_sample" ), plan.ac.firstSample },
      { QStringLiteral( "sample_count" ), plan.ac.sampleCount },
      { QStringLiteral( "original_unit" ), plan.acOriginalUnit },
      { QStringLiteral( "canonical_unit" ), QString::fromLatin1( kCanonicalAcUnit ) },
      { QStringLiteral( "scale_to_us_per_m" ), plan.acScaleToUsPerM },
      { QStringLiteral( "depth_original_unit" ), plan.acDepthOriginalUnit },
      { QStringLiteral( "depth_scale_to_m" ), plan.acDepthScaleToM },
      { QStringLiteral( "quant_max_abs_us_per_m" ), plan.acQuantMaxAbsUsPerM },
      { QStringLiteral( "edited_count" ), double( plan.acEditedCount ) },
      { QStringLiteral( "out_of_range_count" ), double( plan.acOutOfRangeCount ) } };

  QJsonObject denInput{
      { QStringLiteral( "input_ref" ), curveInputRefJson( plan.den.ref ) },
      { QStringLiteral( "first_sample" ), plan.den.firstSample },
      { QStringLiteral( "sample_count" ), plan.den.sampleCount },
      { QStringLiteral( "original_unit" ), plan.denOriginalUnit },
      { QStringLiteral( "canonical_unit" ), QString::fromLatin1( kCanonicalDenUnit ) },
      { QStringLiteral( "scale_to_g_per_cc" ), plan.denScaleToGPerCc },
      { QStringLiteral( "depth_original_unit" ), plan.denDepthOriginalUnit },
      { QStringLiteral( "depth_scale_to_m" ), plan.denDepthScaleToM },
      { QStringLiteral( "quant_max_abs_g_per_cc" ), plan.denQuantMaxAbsGPerCc },
      { QStringLiteral( "edited_count" ), double( plan.denEditedCount ) },
      { QStringLiteral( "out_of_range_count" ), double( plan.denOutOfRangeCount ) } };

  QJsonObject tdInput{
      { QStringLiteral( "binding_id" ), plan.tdRef.bindingId },
      { QStringLiteral( "use" ), document::relationUseSpecJson( plan.tdRef.use ) },
      { QStringLiteral( "object_ref" ), document::modelObjectRefJson( plan.tdRef.objectRef ) },
      { QStringLiteral( "point_count" ), plan.tdPoints },
      { QStringLiteral( "depth_original_unit" ), plan.tdDepthOriginalUnit },
      { QStringLiteral( "depth_scale_to_m" ), plan.tdDepthScaleToM },
      { QStringLiteral( "time_original_unit" ), plan.tdTimeOriginalUnit },
      { QStringLiteral( "time_type" ), plan.tdTimeType },
      { QStringLiteral( "time_reference" ), plan.tdTimeReference },
      { QStringLiteral( "time_sign" ), plan.tdTimeSign },
      { QStringLiteral( "time_sign_applied_by_sdk" ), true },
      { QStringLiteral( "time_scale_to_ms" ), plan.tdTimeScaleToMs } };

  QJsonObject inputsObj{
      { QStringLiteral( "well_entity_id" ), plan.well.catalogEntityId },
      { QStringLiteral( "model_well_id" ), QString::number( plan.well.modelWellId ) },
      { QStringLiteral( "wellbore_scope" ), plan.wellboreScope },
      { QStringLiteral( "md_reference" ), plan.mdReference },
      { QStringLiteral( "processed" ), plan.processed },
      { QStringLiteral( "ac" ), acInput },
      { QStringLiteral( "den" ), denInput },
      { QStringLiteral( "md_spacing" ),
        QJsonObject{ { QStringLiteral( "min_step_m" ), plan.minMdStepM },
                     { QStringLiteral( "max_step_m" ), plan.maxMdStepM },
                     { QStringLiteral( "median_step_m" ), plan.medianMdStepM },
                     { QStringLiteral( "irregular_spacing" ), plan.irregularSpacing } } },
      { QStringLiteral( "td" ), tdInput },
      { QStringLiteral( "snapshot_sha256" ), plan.snapshotSha256 },
      { QStringLiteral( "plan_digest" ), syntheticPlanDigest( plan ) } };
  if( !plan.wellboreKey.isEmpty() )
    inputsObj.insert( QStringLiteral( "wellbore_key" ), plan.wellboreKey );

  // QC 仅记录 TIME 与 AMPLITUDE 的摘要，不自引用 QC 字节的 hash；三端口摘要统一由外部 manifest 认证。
  const QJsonArray ports{
      QJsonObject{ { QStringLiteral( "port_id" ), QString::fromLatin1( kTimePort ) },
                   { QStringLiteral( "byte_size" ), QString::number( timeBytes ) },
                   { QStringLiteral( "sha256" ), timeSha },
                   { QStringLiteral( "sample_count" ), n } },
      QJsonObject{ { QStringLiteral( "port_id" ), QString::fromLatin1( kAmplitudePort ) },
                   { QStringLiteral( "byte_size" ), QString::number( ampBytes ) },
                   { QStringLiteral( "sha256" ), ampSha },
                   { QStringLiteral( "sample_count" ), n } } };

  return QJsonObject{
      { QStringLiteral( "schema" ), QString::fromLatin1( kQcSchema ) },
      { QStringLiteral( "operation_id" ), operationId },
      { QStringLiteral( "capability_id" ), QString::fromLatin1( kCapabilityId ) },
      { QStringLiteral( "contract_version" ), kContractVersion },
      { QStringLiteral( "implementation_version" ), QString::fromLatin1( kImplementationVersion ) },
      { QStringLiteral( "axis" ),
        QJsonObject{ { QStringLiteral( "sample_count" ), n },
                     { QStringLiteral( "first_twt_ms" ), firstTwt },
                     { QStringLiteral( "last_twt_ms" ), lastTwt },
                     { QStringLiteral( "sample_interval_ms" ), kOutputSampleIntervalMs },
                     { QStringLiteral( "time_unit" ), QString::fromLatin1( kCanonicalTimeUnit ) },
                     { QStringLiteral( "time_type" ), QString::fromLatin1( kCanonicalTimeType ) },
                     { QStringLiteral( "time_reference" ), plan.tdTimeReference },
                     { QStringLiteral( "grid_aligned_to_start" ), true },
                     { QStringLiteral( "global_even_grid" ), false } } },
      { QStringLiteral( "amplitude" ),
        QJsonObject{ { QStringLiteral( "semantics" ), QStringLiteral( "normalized_synthetic_amplitude" ) },
                     { QStringLiteral( "unit" ), QString::fromLatin1( kDimensionlessUnit ) },
                     { QStringLiteral( "absolute_amplitude" ), false },
                     { QStringLiteral( "raw_max_abs_before_norm" ), double( core.diag.rawMaxAbsBeforeNorm ) },
                     { QStringLiteral( "norm_divisor" ), double( core.diag.normDivisor ) },
                     { QStringLiteral( "floored_by_norm_min" ), core.diag.flooredByNormMin } } },
      { QStringLiteral( "parameters" ),
        QJsonObject{ { QString::fromLatin1( key::kRickerHz ), plan.rickerHz },
                     { QStringLiteral( "nyquist_hz" ), kMaxExclusiveRickerHz },
                     { QStringLiteral( "fixed_sample_interval_ms" ), kOutputSampleIntervalMs } } },
      { QStringLiteral( "inputs" ), inputsObj },
      { QStringLiteral( "diagnostics" ),
        QJsonObject{ { QStringLiteral( "merged_depth_count" ), double( core.diag.mergedDepthCount ) },
                     { QStringLiteral( "total_intervals" ), double( core.diag.totalIntervals ) },
                     { QStringLiteral( "skipped_small_denom" ), double( core.diag.skippedSmallDenom ) },
                     { QStringLiteral( "skipped_small_reflectivity" ), double( core.diag.skippedSmallReflectivity ) },
                     { QStringLiteral( "skipped_invalid_twt" ), double( core.diag.skippedInvalidTwt ) },
                     { QStringLiteral( "retained_interfaces" ), double( core.diag.retainedInterfaces ) },
                     { QStringLiteral( "work_ops" ), double( core.diag.workOps ) } } },
      { QStringLiteral( "ports" ), ports } };
}

} // namespace

QString computeSyntheticTraceOutputs( const SyntheticTracePlan &plan, const FrozenSyntheticSnapshot &snapshot,
                                      const QString &privateDir, const QString &operationId,
                                      const BudgetCallbacks &budget, const std::function<bool()> &cancelled,
                                      SyntheticComputeResult *out )
{
  const auto fail = []( const QString &code ) { return code; };
  if( !out || !plan.materialized || operationId.isEmpty() || privateDir.isEmpty() )
    return fail( QStringLiteral( "synthetic_invalid_plan" ) );
  if( cancelled && cancelled() )
    return fail( QStringLiteral( "cancelled" ) );

  const ResourceEstimate est = estimateComputeResources( plan.curveSamples, plan.tdPoints,
                                                         plan.retainedInterfaces, plan.expectedOutputSamples );
  if( !est.ok )
    return fail( est.code );

  BudgetGuard guard( budget );
  if( !guard.reserve( est.computeMemoryBytes, kMaxComputeMemoryBytes ) )
    return fail( QStringLiteral( "budget_exceeded" ) );

  paleo::algorithms::synthetic::SyntheticTraceOptions opts;
  opts.rickerHz = plan.rickerHz;
  opts.strictValidation = true;
  opts.cancelled = cancelled;
  opts.maxOutputSamples = kMaxOutputSamples;
  opts.maxWorkOps = kMaxWorkOps;

  const paleo::algorithms::synthetic::SyntheticTraceOutput core =
      paleo::algorithms::synthetic::computeSyntheticTraceCore(
          snapshot.mdM, snapshot.acUsPerM, snapshot.mdM, snapshot.denGPerCc,
          [&snapshot]( double d ) {
            return paleo::algorithms::synthetic::interpTimeDepthLinear( snapshot.tdMdM, snapshot.tdTwtMs, d );
          },
          opts );
  if( !core.ok )
  {
    using Err = paleo::algorithms::synthetic::SyntheticError;
    switch( core.error )
    {
    case Err::Cancelled:
      return fail( QStringLiteral( "cancelled" ) );
    case Err::InvalidFrequency:
      return fail( QStringLiteral( "synthetic_frequency_out_of_range" ) );
    case Err::EmptyReflectivity:
      return fail( QStringLiteral( "synthetic_no_reflectivity" ) );
    case Err::ZeroAmplitude:
      return fail( QStringLiteral( "synthetic_zero_amplitude" ) );
    case Err::OutputCountExceeded:
      return fail( QStringLiteral( "synthetic_output_budget_exceeded" ) );
    case Err::WorkBudgetExceeded:
      return fail( QStringLiteral( "work_budget_exceeded" ) );
    case Err::GridStalled:
      return fail( QStringLiteral( "synthetic_grid_stalled" ) );
    case Err::TooFewSamples:
      return fail( QStringLiteral( "synthetic_output_too_short" ) );
    default:
      return fail( QStringLiteral( "synthetic_compute_failed" ) );
    }
  }
  if( core.twtMs.size() != core.amplitude.size() || core.twtMs.size() <= 4 ||
      core.twtMs.size() > size_t( kMaxOutputSamples ) ||
      !std::isfinite( core.diag.rawMaxAbsBeforeNorm ) || !( core.diag.rawMaxAbsBeforeNorm > 0.0f ) )
    return fail( QStringLiteral( "synthetic_output_invalid" ) );

  for( size_t i = 0; i < core.twtMs.size(); ++i )
  {
    if( !std::isfinite( core.twtMs[i] ) || !std::isfinite( core.amplitude[i] ) )
      return fail( QStringLiteral( "synthetic_output_invalid" ) );
    if( i > 0 && std::abs( ( core.twtMs[i] - core.twtMs[i - 1] ) - kOutputSampleIntervalMs ) > 1e-9 )
      return fail( QStringLiteral( "synthetic_output_invalid" ) );
  }

  const QDir dir( privateDir );
  if( !dir.exists() && !QDir().mkpath( privateDir ) )
    return fail( QStringLiteral( "synthetic_output_write_failed" ) );

  const QString timePath = dir.filePath( QStringLiteral( "time.f64le" ) );
  const QString ampPath = dir.filePath( QStringLiteral( "amplitude.f32le" ) );
  const QString qcPath = dir.filePath( QStringLiteral( "qc.json" ) );

  const QByteArray timeBytesRaw = encodeLittleEndianF64( core.twtMs );
  const QByteArray ampBytesRaw = encodeLittleEndianF32( core.amplitude );
  QString timeSha, ampSha, qcSha;
  qint64 timeBytesLen = 0, ampBytesLen = 0, qcBytesLen = 0;
  if( !writeAndVerifyBinary( timePath, timeBytesRaw, &timeSha, &timeBytesLen ) ||
      !writeAndVerifyBinary( ampPath, ampBytesRaw, &ampSha, &ampBytesLen ) )
    return fail( QStringLiteral( "synthetic_output_write_failed" ) );

  // 显式按 LE 字节流解码复核（防止字节序或填充错位）
  for( size_t i = 0; i < core.twtMs.size(); ++i )
  {
    double tVal = 0.0;
    float aVal = 0.0f;
    if( !decodeF64Value( timeBytesRaw.constData() + qsizetype( i ) * 8, &tVal ) || tVal != core.twtMs[i] ||
        !decodeF32Value( ampBytesRaw.constData() + qsizetype( i ) * 4, &aVal ) || aVal != core.amplitude[i] )
      return fail( QStringLiteral( "synthetic_output_invalid" ) );
  }

  const QJsonObject qcObj = buildQcObject( plan, operationId, core, timeSha, timeBytesLen, ampSha, ampBytesLen );
  const QByteArray qcBytesRaw = QJsonDocument( qcObj ).toJson( QJsonDocument::Compact );
  if( qcBytesRaw.isEmpty() || qcBytesRaw.size() > kMaxQcJsonBytes )
    return fail( QStringLiteral( "synthetic_qc_budget_exceeded" ) );
  if( !writeAndVerifyBinary( qcPath, qcBytesRaw, &qcSha, &qcBytesLen ) )
    return fail( QStringLiteral( "synthetic_output_write_failed" ) );

  SyntheticComputeResult res;
  res.ok = true;
  res.code = QStringLiteral( "ok" );
  res.timePath = timePath;
  res.amplitudePath = ampPath;
  res.qcPath = qcPath;
  res.timeSha256 = timeSha;
  res.amplitudeSha256 = ampSha;
  res.qcSha256 = qcSha;
  res.timeBytes = timeBytesLen;
  res.amplitudeBytes = ampBytesLen;
  res.qcBytes = qcBytesLen;
  res.sampleCount = int( core.twtMs.size() );
  res.firstTwtMs = core.twtMs.front();
  res.lastTwtMs = core.twtMs.back();
  res.rawMaxAbsBeforeNorm = core.diag.rawMaxAbsBeforeNorm;
  res.normDivisor = core.diag.normDivisor;
  res.summary = { { QStringLiteral( "sample_count" ), res.sampleCount },
                  { QStringLiteral( "first_twt_ms" ), res.firstTwtMs },
                  { QStringLiteral( "last_twt_ms" ), res.lastTwtMs },
                  { QStringLiteral( "sample_interval_ms" ), kOutputSampleIntervalMs },
                  { QStringLiteral( "retained_interfaces" ), int( core.diag.retainedInterfaces ) },
                  { QStringLiteral( "raw_max_abs_before_norm" ), double( res.rawMaxAbsBeforeNorm ) },
                  { QStringLiteral( "ricker_hz" ), plan.rickerHz },
                  { QStringLiteral( "time_reference" ), plan.tdTimeReference },
                  { QStringLiteral( "md_reference" ), plan.mdReference } };
  *out = std::move( res );
  return {};
}

QVariantMap syntheticPortExtra( const SyntheticTracePlan &plan, const SyntheticComputeResult &result,
                                const QString &portId )
{
  QVariantMap extra{
      { QStringLiteral( "kind" ), portId == QLatin1String( kQcPort )
                                      ? QStringLiteral( "agent_result_synthetic_qc" )
                                      : QStringLiteral( "agent_result_synthetic_trace" ) },
      { QStringLiteral( "capability_id" ), QString::fromLatin1( kCapabilityId ) },
      { QStringLiteral( "contract_version" ), kContractVersion },
      { QStringLiteral( "port_id" ), portId },
      { QStringLiteral( "well_entity_id" ), plan.well.catalogEntityId },
      { QStringLiteral( "wellbore_scope" ), plan.wellboreScope },
      { QStringLiteral( "md_reference" ), plan.mdReference },
      { QStringLiteral( "time_reference" ), plan.tdTimeReference },
      { QStringLiteral( "sample_count" ), result.sampleCount },
      { QStringLiteral( "first_twt_ms" ), result.firstTwtMs },
      { QStringLiteral( "last_twt_ms" ), result.lastTwtMs },
      { QStringLiteral( "sample_interval_ms" ), kOutputSampleIntervalMs },
      { QStringLiteral( "ricker_hz" ), plan.rickerHz } };
  if( !plan.wellboreKey.isEmpty() )
    extra.insert( QStringLiteral( "wellbore_key" ), plan.wellboreKey );
  const QVariantMap dep = plan.tdDependencyVariant();
  if( !dep.isEmpty() )
    extra.insert( QStringLiteral( "timeDepthDependencies" ), QVariantList{ dep } );
  return extra;
}

QString parseSyntheticTraceQc( const QByteArray &qcBytes, const QString &expectedOperationId,
                               const QString &expectedComputedBy, const SyntheticTracePlan &plan,
                               const ManifestPortDigest &timeManifest,
                               const ManifestPortDigest &amplitudeManifest, ParsedSyntheticQc *out )
{
  const auto invalid = []() { return QStringLiteral( "synthetic_result_invalid" ); };
  if( qcBytes.isEmpty() || qcBytes.size() > kMaxQcJsonBytes )
    return invalid();
  const QJsonDocument doc = QJsonDocument::fromJson( qcBytes );
  if( !doc.isObject() )
    return invalid();
  const QJsonObject qc = doc.object();
  if( qc.value( QStringLiteral( "schema" ) ).toString() != QLatin1String( kQcSchema ) ||
      qc.value( QStringLiteral( "capability_id" ) ).toString() != QLatin1String( kCapabilityId ) ||
      qc.value( QStringLiteral( "contract_version" ) ).toInt( -1 ) != kContractVersion ||
      qc.value( QStringLiteral( "implementation_version" ) ).toString() != QLatin1String( kImplementationVersion ) )
    return invalid();

  const QString qcOp = qc.value( QStringLiteral( "operation_id" ) ).toString();
  const QString expectedBy = expectedComputedBy.isEmpty() ? expectedOperationId : expectedComputedBy;
  if( qcOp != expectedBy )
    return invalid();

  const QJsonObject axis = qc.value( QStringLiteral( "axis" ) ).toObject();
  const int n = axis.value( QStringLiteral( "sample_count" ) ).toInt( -1 );
  if( n <= 4 || n > kMaxOutputSamples ||
      timeManifest.byteSize != qint64( n ) * 8 || amplitudeManifest.byteSize != qint64( n ) * 4 )
    return invalid();
  const double firstTwt = axis.value( QStringLiteral( "first_twt_ms" ) ).toDouble( std::numeric_limits<double>::quiet_NaN() );
  const double lastTwt = axis.value( QStringLiteral( "last_twt_ms" ) ).toDouble( std::numeric_limits<double>::quiet_NaN() );
  const double interval = axis.value( QStringLiteral( "sample_interval_ms" ) ).toDouble( -1.0 );
  if( !std::isfinite( firstTwt ) || !std::isfinite( lastTwt ) || std::abs( interval - kOutputSampleIntervalMs ) > 1e-9 ||
      axis.value( QStringLiteral( "time_unit" ) ).toString() != QLatin1String( kCanonicalTimeUnit ) ||
      axis.value( QStringLiteral( "time_type" ) ).toString() != QLatin1String( kCanonicalTimeType ) ||
      axis.value( QStringLiteral( "time_reference" ) ).toString() != plan.tdTimeReference )
    return invalid();

  const QJsonObject params = qc.value( QStringLiteral( "parameters" ) ).toObject();
  if( std::abs( params.value( QString::fromLatin1( key::kRickerHz ) ).toDouble( -1.0 ) - plan.rickerHz ) > 1e-9 )
    return invalid();

  const QJsonObject inputs = qc.value( QStringLiteral( "inputs" ) ).toObject();
  if( inputs.value( QStringLiteral( "snapshot_sha256" ) ).toString() != plan.snapshotSha256 ||
      inputs.value( QStringLiteral( "plan_digest" ) ).toString() != syntheticPlanDigest( plan ) )
    return invalid();

  const QJsonArray ports = qc.value( QStringLiteral( "ports" ) ).toArray();
  if( ports.size() != 2 )
    return invalid();
  bool seenTime = false, seenAmp = false;
  for( const QJsonValue &val : ports )
  {
    const QJsonObject p = val.toObject();
    const QString id = p.value( QStringLiteral( "port_id" ) ).toString();
    const qint64 sz = p.value( QStringLiteral( "byte_size" ) ).toString().toLongLong();
    const QString sha = p.value( QStringLiteral( "sha256" ) ).toString();
    if( p.value( QStringLiteral( "sample_count" ) ).toInt( -1 ) != n )
      return invalid();
    if( id == QLatin1String( kTimePort ) )
    {
      if( sz != timeManifest.byteSize || sha != timeManifest.sha256 )
        return invalid();
      seenTime = true;
    }
    else if( id == QLatin1String( kAmplitudePort ) )
    {
      if( sz != amplitudeManifest.byteSize || sha != amplitudeManifest.sha256 )
        return invalid();
      seenAmp = true;
    }
    else
      return invalid();
  }
  if( !seenTime || !seenAmp )
    return invalid();

  ParsedSyntheticQc parsed;
  parsed.operationId = expectedOperationId;
  parsed.computedByOperationId = qcOp;
  parsed.sampleCount = n;
  parsed.firstTwtMs = firstTwt;
  parsed.lastTwtMs = lastTwt;
  parsed.sampleIntervalMs = interval;
  parsed.timeUnit = axis.value( QStringLiteral( "time_unit" ) ).toString();
  parsed.timeType = axis.value( QStringLiteral( "time_type" ) ).toString();
  parsed.timeReference = axis.value( QStringLiteral( "time_reference" ) ).toString();
  parsed.rickerHz = params.value( QString::fromLatin1( key::kRickerHz ) ).toDouble();
  parsed.timeSha256 = timeManifest.sha256;
  parsed.amplitudeSha256 = amplitudeManifest.sha256;
  parsed.axisJson = axis;
  parsed.amplitudeJson = qc.value( QStringLiteral( "amplitude" ) ).toObject();
  parsed.parametersJson = params;
  parsed.inputsJson = inputs;
  parsed.diagnosticsJson = qc.value( QStringLiteral( "diagnostics" ) ).toObject();
  *out = std::move( parsed );
  return {};
}

QString encodeReadCursor( const ReadCursorState &state )
{
  const QJsonObject obj{ { QStringLiteral( "schema" ), QString::fromLatin1( kReadCursorSchema ) },
                         { QStringLiteral( "op" ), state.operationId },
                         { QStringLiteral( "scope" ), state.scopeHash },
                         { QStringLiteral( "time" ), state.timeSha256 },
                         { QStringLiteral( "amp" ), state.amplitudeSha256 },
                         { QStringLiteral( "qc" ), state.qcSha256 },
                         { QStringLiteral( "next" ), state.nextSample },
                         { QStringLiteral( "count" ), state.sampleCount } };
  return QString::fromLatin1(
      QJsonDocument( obj ).toJson( QJsonDocument::Compact ).toBase64( QByteArray::Base64UrlEncoding ) );
}

bool decodeReadCursor( const QString &cursor, const QString &expectedOperationId,
                       const QString &expectedScopeHash, const QString &expectedTimeSha,
                       const QString &expectedAmpSha, const QString &expectedQcSha,
                       ReadCursorState *out, QString *code )
{
  const auto fail = [code]( const QString &c ) {
    if( code )
      *code = c;
    return false;
  };
  const QByteArray decoded = QByteArray::fromBase64( cursor.toLatin1(), QByteArray::Base64UrlEncoding );
  const QJsonDocument doc = QJsonDocument::fromJson( decoded );
  if( !doc.isObject() )
    return fail( QStringLiteral( "invalid_cursor" ) );
  const QJsonObject obj = doc.object();
  if( obj.value( QStringLiteral( "schema" ) ).toString() != QLatin1String( kReadCursorSchema ) )
    return fail( QStringLiteral( "invalid_cursor" ) );
  if( obj.value( QStringLiteral( "op" ) ).toString() != expectedOperationId ||
      obj.value( QStringLiteral( "scope" ) ).toString() != expectedScopeHash )
    return fail( QStringLiteral( "cursor_scope_mismatch" ) );
  if( obj.value( QStringLiteral( "time" ) ).toString() != expectedTimeSha ||
      obj.value( QStringLiteral( "amp" ) ).toString() != expectedAmpSha ||
      obj.value( QStringLiteral( "qc" ) ).toString() != expectedQcSha )
    return fail( QStringLiteral( "result_changed" ) );
  const int nextSample = obj.value( QStringLiteral( "next" ) ).toInt( -1 );
  const int count = obj.value( QStringLiteral( "count" ) ).toInt( -1 );
  if( nextSample < 0 || count < 1 || count > kMaxReadSamples )
    return fail( QStringLiteral( "invalid_cursor" ) );
  out->operationId = expectedOperationId;
  out->scopeHash = expectedScopeHash;
  out->timeSha256 = expectedTimeSha;
  out->amplitudeSha256 = expectedAmpSha;
  out->qcSha256 = expectedQcSha;
  out->nextSample = nextSample;
  out->sampleCount = count;
  return true;
}

QJsonObject buildSyntheticTraceReadPage( const ParsedSyntheticQc &qc, const QByteArray &timeSliceBytes,
                                         const QByteArray &amplitudeSliceBytes, int firstSample,
                                         int requestedCount, const QString &operationId,
                                         const QString &scopeHash, const QString &qcSha256,
                                         const QJsonObject &operationJson, const QJsonObject &currentnessJson,
                                         int maxEnvelopeBytes, QString *code )
{
  const auto fail = [code]( const QString &c ) {
    if( code )
      *code = c;
    return QJsonObject{};
  };
  if( firstSample < 0 || requestedCount < 1 || requestedCount > kMaxReadSamples ||
      firstSample + requestedCount > qc.sampleCount )
    return fail( QStringLiteral( "synthetic_window_out_of_range" ) );
  if( timeSliceBytes.size() != qsizetype( requestedCount ) * 8 ||
      amplitudeSliceBytes.size() != qsizetype( requestedCount ) * 4 )
    return fail( QStringLiteral( "result_changed" ) );
  const int effectiveEnvelopeBytes =
      maxEnvelopeBytes > 0 ? qMin( maxEnvelopeBytes, paleo::chat::kResultHardBytes ) : paleo::chat::kResultHardBytes;
  if( effectiveEnvelopeBytes < paleo::chat::kMinimumEnvelopeBytes )
    return fail( QStringLiteral( "page_budget_too_small" ) );

  QVector<QJsonObject> allRows;
  allRows.reserve( requestedCount );
  const char *timePtr = timeSliceBytes.constData();
  const char *ampPtr = amplitudeSliceBytes.constData();
  double prevTwt = 0.0;
  for( int i = 0; i < requestedCount; ++i )
  {
    double twt = 0.0;
    float amp = 0.0f;
    if( !decodeF64Value( timePtr + qsizetype( i ) * 8, &twt ) ||
        !decodeF32Value( ampPtr + qsizetype( i ) * 4, &amp ) )
      return fail( QStringLiteral( "synthetic_result_invalid" ) );
    if( i > 0 && std::abs( ( twt - prevTwt ) - kOutputSampleIntervalMs ) > 1e-9 )
      return fail( QStringLiteral( "synthetic_result_invalid" ) );
    const int sampleIdx = firstSample + i;
    const double expectedTwt = qc.firstTwtMs + double( sampleIdx ) * kOutputSampleIntervalMs;
    if( std::abs( twt - expectedTwt ) > 1e-5 )
      return fail( QStringLiteral( "synthetic_result_invalid" ) );
    prevTwt = twt;

    allRows.append( QJsonObject{
        { QStringLiteral( "sample_index" ), sampleIdx },
        { QStringLiteral( "twt_ms" ), twt },
        { QStringLiteral( "amplitude" ), double( amp ) } } );
  }

  const auto makePayload = [&]( int count, bool compact ) {
    QJsonArray rows;
    for( int i = 0; i < count; ++i )
      rows.append( allRows.at( i ) );
    const int nextSample = firstSample + count;
    const bool hasMore = nextSample < qc.sampleCount;
    QJsonObject page{ { QStringLiteral( "first_sample" ), firstSample },
                      { QStringLiteral( "requested_count" ), requestedCount },
                      { QStringLiteral( "returned_count" ), count },
                      { QStringLiteral( "total_samples" ), qc.sampleCount },
                      { QStringLiteral( "has_more" ), hasMore } };
    if( hasMore )
    {
      page.insert( QStringLiteral( "next_sample" ), nextSample );
      page.insert( QStringLiteral( "next_cursor" ),
                   encodeReadCursor( ReadCursorState{ operationId, scopeHash, qc.timeSha256,
                                                      qc.amplitudeSha256, qcSha256, nextSample, requestedCount } ) );
    }
    const QJsonObject opSummary =
        compact ? QJsonObject{ { QStringLiteral( "execution" ), operationJson.value( QStringLiteral( "execution" ) ) },
                               { QStringLiteral( "commitState" ), operationJson.value( QStringLiteral( "commitState" ) ) } }
                : operationJson;
    QJsonObject obj{
        { QStringLiteral( "ok" ), true },
        { QStringLiteral( "code" ), QStringLiteral( "ok" ) },
        { QStringLiteral( "contract" ), QString::fromLatin1( kReadContract ) },
        { QStringLiteral( "operation_id" ), operationId },
        { QStringLiteral( "computed_by_operation_id" ), qc.computedByOperationId },
        { QStringLiteral( "operation" ), opSummary },
        { QStringLiteral( "axis" ), qc.axisJson },
        { QStringLiteral( "amplitude" ), qc.amplitudeJson },
        { QStringLiteral( "parameters" ), qc.parametersJson },
        { QStringLiteral( "currentness" ), currentnessJson },
        { QStringLiteral( "page" ), page },
        { QStringLiteral( "rows" ), rows } };
    if( !compact )
    {
      obj.insert( QStringLiteral( "inputs" ), qc.inputsJson );
      obj.insert( QStringLiteral( "diagnostics" ), qc.diagnosticsJson );
      obj.insert( QStringLiteral( "artifact" ),
                  QJsonObject{ { QStringLiteral( "time_sha256" ), qc.timeSha256 },
                               { QStringLiteral( "amplitude_sha256" ), qc.amplitudeSha256 },
                               { QStringLiteral( "qc_sha256" ), qcSha256 } } );
    }
    return obj;
  };

  // 按最终 H7 envelope 真实 UTF-8 字节数动态裁剪；窄配额（如 Pi 4 KiB）自动折叠重复重摘要以保样点页可用。
  for( const bool compact : { false, true } )
  {
    if( paleo::chat::resultEnvelopeBytes( makePayload( requestedCount, compact ), true, effectiveEnvelopeBytes ) <=
        effectiveEnvelopeBytes )
      return makePayload( requestedCount, compact );

    int lo = 1;
    int hi = requestedCount - 1;
    int best = 0;
    QJsonObject bestObj;
    while( lo <= hi )
    {
      const int mid = lo + ( hi - lo ) / 2;
      QJsonObject cand = makePayload( mid, compact );
      if( paleo::chat::resultEnvelopeBytes( cand, true, effectiveEnvelopeBytes ) <= effectiveEnvelopeBytes )
      {
        best = mid;
        bestObj = std::move( cand );
        lo = mid + 1;
      }
      else
      {
        hi = mid - 1;
      }
    }
    if( best >= 1 )
      return bestObj;
  }
  return fail( QStringLiteral( "page_budget_too_small" ) );
}

} // namespace paleo::synthetic_atom

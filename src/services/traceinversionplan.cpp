// 层：数据
// services/traceinversionplan.cpp — 冻结计划的 JSON 往返、资源估算、一致性校验与摘要。
#include "traceinversioncontract.h"
#include "algorithms/dsp/fft.h"
#include "traceinversion_internal.h"

#include <QCryptographicHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QSet>

#include <algorithm>
#include <cmath>
#include <limits>

namespace paleo::trace_inversion_atom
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

QJsonObject planBodyJson( const TraceInversionPlan &plan )
{
  QJsonObject obj{
      { QStringLiteral( "schema" ), QString::fromLatin1( kPlanSchema ) },
      { QStringLiteral( "contract_version" ), plan.contractVersion },
      { QStringLiteral( "implementation_version" ), plan.implementationVersion },
      { QStringLiteral( "method" ), methodId( plan.method ) },
      { QStringLiteral( "relative_semantics" ), relativeSemanticsId( plan.method ) },
      { QStringLiteral( "input_ref" ), seismicInputRefJson( plan.inputRef ) },
      { QStringLiteral( "trace_index" ), QString::number( plan.traceIndex ) },
      { QStringLiteral( "effective_parameters" ), detail::scalarMapJson( plan.effectiveParameters ) },
      { QStringLiteral( "wavelet_type" ), plan.waveletType },
      { QStringLiteral( "wavelet_freq_hz" ), plan.waveletFreqHz },
      { QStringLiteral( "wavelet_length_ms" ), plan.waveletLengthMs },
      { QStringLiteral( "wavelet_phase_deg" ), plan.waveletPhaseDeg },
      { QStringLiteral( "amplitude_scale" ), plan.amplitudeScale },
      { QStringLiteral( "amplitude_scale_basis" ), plan.amplitudeScaleBasis },
      { QStringLiteral( "max_clamped_fraction" ), plan.maxClampedFraction },
      { QStringLiteral( "lambda_mode" ), lambdaModeId( plan.lambdaMode ) },
      { QStringLiteral( "lambda" ), plan.lambda },
      { QStringLiteral( "max_iterations" ), plan.maxIterations },
      { QStringLiteral( "relative_tolerance" ), plan.relativeTolerance },
      { QStringLiteral( "estimate" ), detail::scalarMapJson( plan.estimate ) } };
  return obj;
}

} // namespace

QVariantMap ResourceEstimate::toVariantMap() const
{
  return { { QStringLiteral( "sample_count" ), sampleCount },
           { QStringLiteral( "wavelet_samples" ), waveletSamples },
           { QStringLiteral( "fft_length" ), fftLength },
           { QStringLiteral( "max_iterations" ), maxIterations },
           { QStringLiteral( "prepare_bytes" ), qlonglong( prepareBytes ) },
           { QStringLiteral( "compute_bytes" ), qlonglong( computeBytes ) },
           { QStringLiteral( "work_ops" ), qlonglong( workOps ) },
           { QStringLiteral( "max_output_bytes" ), qlonglong( maxOutputBytes ) } };
}

ResourceEstimate estimateTraceInversionResources( Method method, int sampleCount, double sampleIntervalMs,
                                                  double waveletFreqHz, double waveletLengthMs,
                                                  int maxIterations )
{
  ResourceEstimate est;
  const auto fail = [&est]( const QString &code ) {
    est.ok = false;
    est.code = code;
    return est;
  };
  if( sampleCount < kMinTraceSamples || sampleCount > kMaxTraceSamples )
    return fail( QStringLiteral( "trace_sample_count_out_of_range" ) );
  if( !std::isfinite( sampleIntervalMs ) || !( sampleIntervalMs > 0.0 ) ||
      !std::isfinite( waveletFreqHz ) || !( waveletFreqHz > 0.0 ) ||
      !std::isfinite( waveletLengthMs ) || !( waveletLengthMs > 0.0 ) )
    return fail( QStringLiteral( "trace_inversion_param_invalid" ) );

  const double nyquistHz = 500.0 / sampleIntervalMs;
  if( !( waveletFreqHz < nyquistHz ) )
    return fail( QStringLiteral( "wavelet_frequency_exceeds_nyquist" ) );

  const double halfFloat = waveletLengthMs * 0.5 / sampleIntervalMs;
  if( !std::isfinite( halfFloat ) || halfFloat > double( kMaxWaveletSamples ) )
    return fail( QStringLiteral( "wavelet_budget_exceeded" ) );
  const int half = std::max( 1, int( std::lround( halfFloat ) ) );
  const qint64 wl = qint64( 2 ) * half + 1;
  if( wl < kMinWaveletSamples || wl > kMaxWaveletSamples )
    return fail( QStringLiteral( "wavelet_budget_exceeded" ) );
  if( wl > sampleCount )
    return fail( QStringLiteral( "wavelet_longer_than_trace" ) );

  qint64 fftInput = 0;
  qint64 twoWl = 0;
  if( !mulChecked( 2, wl, &twoWl ) || !addChecked( sampleCount, twoWl, &fftInput ) ||
      !addChecked( fftInput, 16, &fftInput ) || fftInput > 1048576 )
    return fail( QStringLiteral( "budget_exceeded" ) );
  const int fftLength = paleo::dsp::nextPowerOfTwoAtLeast( int( fftInput ) );

  const qint64 rotFft = qint64( paleo::dsp::nextPowerOfTwoAtLeast( int( 4 * wl ) ) );
  qint64 prepareBytes = 0;
  qint64 traceBytes = 0;
  qint64 rotScratch = 0;
  if( !mulChecked( sampleCount, 16, &traceBytes ) ||
      !mulChecked( rotFft, 16, &rotScratch ) ||
      !addChecked( traceBytes, rotScratch, &prepareBytes ) ||
      !addChecked( prepareBytes, 128LL * 1024, &prepareBytes ) )
    return fail( QStringLiteral( "budget_exceeded" ) );
  if( prepareBytes > kMaxPrepareMemoryBytes )
    return fail( QStringLiteral( "budget_exceeded" ) );

  qint64 maxOut = 0;
  qint64 twoF32 = 0;
  if( !mulChecked( sampleCount, 8, &twoF32 ) ||
      !addChecked( twoF32, kMaxWaveletJsonBytes + kMaxQcJsonBytes, &maxOut ) )
    return fail( QStringLiteral( "budget_exceeded" ) );

  qint64 computeBytes = 0;
  qint64 workOps = 0;
  if( method == Method::Bandlimited )
  {
    qint64 fftScratch = 0;
    qint64 traceWork = 0;
    if( !mulChecked( fftLength, 32, &fftScratch ) ||
        !mulChecked( sampleCount, 32, &traceWork ) ||
        !addChecked( fftScratch, traceWork, &computeBytes ) ||
        !addChecked( computeBytes, 256LL * 1024, &computeBytes ) )
      return fail( QStringLiteral( "budget_exceeded" ) );
    int logN = 1;
    for( int p = fftLength; p > 1; p >>= 1 )
      ++logN;
    qint64 fftOps = 0;
    if( !mulChecked( fftLength, 4LL * logN, &fftOps ) ||
        !addChecked( fftOps, qint64( sampleCount ) * 16, &workOps ) )
      return fail( QStringLiteral( "budget_exceeded" ) );
  }
  else
  {
    if( maxIterations < kMinSparseIterations || maxIterations > kMaxSparseIterations )
      return fail( QStringLiteral( "trace_inversion_param_invalid" ) );
    qint64 vecWork = 0;
    if( !mulChecked( sampleCount, 96, &vecWork ) ||
        !addChecked( vecWork, 256LL * 1024, &computeBytes ) )
      return fail( QStringLiteral( "budget_exceeded" ) );
    qint64 nWl = 0;
    qint64 iterFactor = 0;
    if( !mulChecked( sampleCount, wl, &nWl ) ||
        !mulChecked( 2, maxIterations, &iterFactor ) ||
        !addChecked( 64, iterFactor, &iterFactor ) ||
        !mulChecked( iterFactor, nWl, &workOps ) )
      return fail( QStringLiteral( "work_budget_exceeded" ) );
    if( workOps > kMaxSparseWorkOps )
      return fail( QStringLiteral( "work_budget_exceeded" ) );
  }
  if( computeBytes > kMaxComputeMemoryBytes )
    return fail( QStringLiteral( "budget_exceeded" ) );

  est.ok = true;
  est.code = QStringLiteral( "ok" );
  est.sampleCount = sampleCount;
  est.waveletSamples = int( wl );
  est.fftLength = fftLength;
  est.maxIterations = method == Method::SparseSpike ? maxIterations : 0;
  est.prepareBytes = prepareBytes;
  est.computeBytes = computeBytes;
  est.workOps = workOps;
  est.maxOutputBytes = maxOut;
  return est;
}

QString traceInversionSnapshotRelativePath( const QString &sha256 )
{
  return QStringLiteral( ".paleo/capability-ops/trace-inversion-snapshots/" ) + sha256 +
         QStringLiteral( "/snapshot.bin" );
}

QJsonObject TraceInversionPlan::toJson() const
{
  QJsonObject obj = planBodyJson( *this );
  obj.insert( QStringLiteral( "materialized" ), materialized );
  obj.insert( QStringLiteral( "wavelet_sample_count" ), waveletSampleCount );
  obj.insert( QStringLiteral( "wavelet_t0_ms" ), waveletT0Ms );
  obj.insert( QStringLiteral( "wavelet_actual_length_ms" ), waveletActualLengthMs );
  obj.insert( QStringLiteral( "wavelet_dominant_freq_hz" ), waveletDominantFreqHz );
  obj.insert( QStringLiteral( "wavelet_sha256" ), waveletSha256 );
  obj.insert( QStringLiteral( "trace_sha256" ), traceSha256 );
  obj.insert( QStringLiteral( "missing_count" ), double( missingCount ) );
  obj.insert( QStringLiteral( "snapshot_path" ), snapshotPath );
  obj.insert( QStringLiteral( "snapshot_sha256" ), snapshotSha256 );
  obj.insert( QStringLiteral( "snapshot_bytes" ), double( snapshotBytes ) );
  obj.insert( QStringLiteral( "read_metrics" ), detail::scalarMapJson( readMetrics ) );
  return obj;
}

bool TraceInversionPlan::fromJson( const QJsonObject &json, TraceInversionPlan *plan, QString *code )
{
  const auto fail = [code]( const QString &reason ) {
    if( code )
      *code = reason;
    return false;
  };
  static const QStringList requiredKeys{
      QStringLiteral( "schema" ),                QStringLiteral( "contract_version" ),
      QStringLiteral( "implementation_version" ), QStringLiteral( "method" ),
      QStringLiteral( "relative_semantics" ),    QStringLiteral( "input_ref" ),
      QStringLiteral( "trace_index" ),           QStringLiteral( "effective_parameters" ),
      QStringLiteral( "wavelet_type" ),          QStringLiteral( "wavelet_freq_hz" ),
      QStringLiteral( "wavelet_length_ms" ),     QStringLiteral( "wavelet_phase_deg" ),
      QStringLiteral( "amplitude_scale" ),       QStringLiteral( "amplitude_scale_basis" ),
      QStringLiteral( "max_clamped_fraction" ),  QStringLiteral( "lambda_mode" ),
      QStringLiteral( "lambda" ),                QStringLiteral( "max_iterations" ),
      QStringLiteral( "relative_tolerance" ),    QStringLiteral( "estimate" ),
      QStringLiteral( "materialized" ),          QStringLiteral( "wavelet_sample_count" ),
      QStringLiteral( "wavelet_t0_ms" ),         QStringLiteral( "wavelet_actual_length_ms" ),
      QStringLiteral( "wavelet_dominant_freq_hz" ), QStringLiteral( "wavelet_sha256" ),
      QStringLiteral( "trace_sha256" ),          QStringLiteral( "missing_count" ),
      QStringLiteral( "snapshot_path" ),         QStringLiteral( "snapshot_sha256" ),
      QStringLiteral( "snapshot_bytes" ),        QStringLiteral( "read_metrics" ) };
  if( json.size() != requiredKeys.size() )
    return fail( QStringLiteral( "trace_inversion_invalid_plan" ) );
  for( const QString &k : requiredKeys )
    if( !json.contains( k ) )
      return fail( QStringLiteral( "trace_inversion_invalid_plan" ) );

  if( json.value( QStringLiteral( "schema" ) ).toString() != QLatin1String( kPlanSchema ) )
    return fail( QStringLiteral( "trace_inversion_invalid_plan" ) );

  TraceInversionPlan out;
  if( !intInRange( json, QStringLiteral( "contract_version" ), kContractVersion, kContractVersion,
                   &out.contractVersion ) )
    return fail( QStringLiteral( "trace_inversion_invalid_plan" ) );
  out.implementationVersion = json.value( QStringLiteral( "implementation_version" ) ).toString();
  if( out.implementationVersion != QLatin1String( kImplementationVersion ) )
    return fail( QStringLiteral( "trace_inversion_invalid_plan" ) );
  if( !methodFromId( json.value( QStringLiteral( "method" ) ).toString(), &out.method ) ||
      json.value( QStringLiteral( "relative_semantics" ) ).toString() != relativeSemanticsId( out.method ) )
    return fail( QStringLiteral( "trace_inversion_invalid_plan" ) );
  if( !json.value( QStringLiteral( "input_ref" ) ).isObject() ||
      !parseSeismicInputRef( json.value( QStringLiteral( "input_ref" ) ).toObject(), &out.inputRef, code ) )
    return false;
  if( !isDecimalId( json.value( QStringLiteral( "trace_index" ) ).toString(), &out.traceIndex, true ) ||
      out.traceIndex >= out.inputRef.traceCount )
    return fail( QStringLiteral( "trace_inversion_invalid_plan" ) );
  if( !detail::scalarMap( json.value( QStringLiteral( "effective_parameters" ) ), &out.effectiveParameters ) ||
      !detail::scalarMap( json.value( QStringLiteral( "estimate" ) ), &out.estimate ) ||
      !detail::scalarMap( json.value( QStringLiteral( "read_metrics" ) ), &out.readMetrics ) )
    return fail( QStringLiteral( "trace_inversion_invalid_plan" ) );

  out.waveletType = json.value( QStringLiteral( "wavelet_type" ) ).toString();
  out.amplitudeScaleBasis = json.value( QStringLiteral( "amplitude_scale_basis" ) ).toString();
  if( !finiteDouble( json, QStringLiteral( "wavelet_freq_hz" ), &out.waveletFreqHz ) ||
      !finiteDouble( json, QStringLiteral( "wavelet_length_ms" ), &out.waveletLengthMs ) ||
      !finiteDouble( json, QStringLiteral( "wavelet_phase_deg" ), &out.waveletPhaseDeg ) ||
      !finiteDouble( json, QStringLiteral( "amplitude_scale" ), &out.amplitudeScale ) ||
      !finiteDouble( json, QStringLiteral( "max_clamped_fraction" ), &out.maxClampedFraction ) ||
      !lambdaModeFromId( json.value( QStringLiteral( "lambda_mode" ) ).toString(), &out.lambdaMode ) ||
      !finiteDouble( json, QStringLiteral( "lambda" ), &out.lambda ) ||
      !intInRange( json, QStringLiteral( "max_iterations" ), kMinSparseIterations, kMaxSparseIterations,
                   &out.maxIterations ) ||
      !finiteDouble( json, QStringLiteral( "relative_tolerance" ), &out.relativeTolerance ) )
    return fail( QStringLiteral( "trace_inversion_invalid_plan" ) );

  if( !json.value( QStringLiteral( "materialized" ) ).isBool() )
    return fail( QStringLiteral( "trace_inversion_invalid_plan" ) );
  out.materialized = json.value( QStringLiteral( "materialized" ) ).toBool();
  if( !intInRange( json, QStringLiteral( "wavelet_sample_count" ), 0, kMaxWaveletSamples, &out.waveletSampleCount ) ||
      !finiteDouble( json, QStringLiteral( "wavelet_t0_ms" ), &out.waveletT0Ms ) ||
      !finiteDouble( json, QStringLiteral( "wavelet_actual_length_ms" ), &out.waveletActualLengthMs ) ||
      !finiteDouble( json, QStringLiteral( "wavelet_dominant_freq_hz" ), &out.waveletDominantFreqHz ) ||
      !nonNegCount( json, QStringLiteral( "missing_count" ), kMaxTraceSamples, &out.missingCount ) ||
      !nonNegCount( json, QStringLiteral( "snapshot_bytes" ), kMaxSnapshotBytes, &out.snapshotBytes ) )
    return fail( QStringLiteral( "trace_inversion_invalid_plan" ) );

  out.waveletSha256 = json.value( QStringLiteral( "wavelet_sha256" ) ).toString();
  out.traceSha256 = json.value( QStringLiteral( "trace_sha256" ) ).toString();
  out.snapshotPath = json.value( QStringLiteral( "snapshot_path" ) ).toString();
  out.snapshotSha256 = json.value( QStringLiteral( "snapshot_sha256" ) ).toString();

  const QString validError = validateInversionPlan( out, out.materialized );
  if( !validError.isEmpty() )
    return fail( validError );
  *plan = out;
  return true;
}

QString validateInversionPlan( const TraceInversionPlan &plan, bool materialized )
{
  if( plan.contractVersion != kContractVersion ||
      plan.implementationVersion != QLatin1String( kImplementationVersion ) )
    return QStringLiteral( "trace_inversion_invalid_plan" );
  if( plan.traceIndex < 0 || plan.traceIndex >= plan.inputRef.traceCount )
    return QStringLiteral( "seismic_trace_out_of_range" );
  if( plan.waveletType != QLatin1String( kWaveletTypeRicker ) ||
      !isBoundedText( plan.amplitudeScaleBasis, kMaxTextLength ) ||
      !( plan.waveletFreqHz > 0.0 ) || !( plan.waveletLengthMs > 0.0 ) ||
      plan.waveletPhaseDeg < -180.0 || plan.waveletPhaseDeg > 180.0 ||
      !( plan.amplitudeScale > 0.0 ) || plan.maxClampedFraction < 0.0 || plan.maxClampedFraction > 1.0 )
    return QStringLiteral( "trace_inversion_param_invalid" );
  if( plan.method == Method::SparseSpike )
  {
    if( plan.lambdaMode == LambdaMode::Fixed && !( plan.lambda > 0.0 ) )
      return QStringLiteral( "trace_inversion_param_invalid" );
    if( plan.lambdaMode == LambdaMode::AutoExisting && plan.lambda != 0.0 )
      return QStringLiteral( "trace_inversion_param_invalid" );
    if( plan.maxIterations < kMinSparseIterations || plan.maxIterations > kMaxSparseIterations ||
        plan.relativeTolerance < 1e-9 || plan.relativeTolerance > 1e-1 )
      return QStringLiteral( "trace_inversion_param_invalid" );
  }
  const ResourceEstimate est = estimateTraceInversionResources(
      plan.method, plan.inputRef.sampling.sampleCount, plan.inputRef.sampling.sampleIntervalMs,
      plan.waveletFreqHz, plan.waveletLengthMs, plan.maxIterations );
  if( !est.ok )
    return est.code;
  if( !materialized )
    return {};
  if( !plan.materialized || plan.waveletSampleCount != est.waveletSamples ||
      !detail::isHex64( plan.waveletSha256 ) || !detail::isHex64( plan.traceSha256 ) ||
      !detail::isHex64( plan.snapshotSha256 ) ||
      plan.snapshotPath != traceInversionSnapshotRelativePath( plan.snapshotSha256 ) ||
      plan.snapshotBytes <= 0 || plan.snapshotBytes > kMaxSnapshotBytes ||
      plan.missingCount < 0 || plan.missingCount > plan.inputRef.sampling.sampleCount )
    return QStringLiteral( "trace_inversion_invalid_plan" );
  return {};
}

QString traceInversionPlanDigest( const TraceInversionPlan &plan )
{
  return sha256Hex( planBodyJson( plan ) );
}

QString finalizeInversionPlan( const InversionRequest &request, TraceInversionPlan *plan )
{
  if( !request.hasInputRef )
    return QStringLiteral( "invalid_seismic_input" );
  TraceInversionPlan out;
  out.method = request.method;
  out.inputRef = request.inputRef;
  out.traceIndex = request.traceIndex;
  out.effectiveParameters = request.parameters;
  out.waveletType = request.parameters.value( detail::key( key::kWaveletType ) ).toString();
  out.waveletFreqHz = request.parameters.value( detail::key( key::kWaveletFreqHz ) ).toDouble();
  out.waveletLengthMs = request.parameters.value( detail::key( key::kWaveletLengthMs ) ).toDouble();
  out.waveletPhaseDeg = request.parameters.value( detail::key( key::kWaveletPhaseDeg ), 0.0 ).toDouble();
  out.amplitudeScale = request.parameters.value( detail::key( key::kAmplitudeScale ) ).toDouble();
  out.amplitudeScaleBasis = request.parameters.value( detail::key( key::kAmplitudeScaleBasis ),
                                                      QString::fromLatin1( kDefaultAmplitudeScaleBasis ) )
                                .toString();
  out.maxClampedFraction = request.parameters.value( detail::key( key::kMaxClampedFraction ), 0.05 ).toDouble();
  if( out.method == Method::SparseSpike )
  {
    LambdaMode mode = LambdaMode::AutoExisting;
    if( !lambdaModeFromId( request.parameters.value( detail::key( key::kLambdaMode ) ).toString(), &mode ) )
      return QStringLiteral( "trace_inversion_param_invalid" );
    out.lambdaMode = mode;
    out.lambda = mode == LambdaMode::Fixed ? request.parameters.value( detail::key( key::kLambda ) ).toDouble() : 0.0;
    out.maxIterations = request.parameters.value( detail::key( key::kMaxIterations ), 200 ).toInt();
    out.relativeTolerance = request.parameters.value( detail::key( key::kRelativeTolerance ), 1e-4 ).toDouble();
  }
  const ResourceEstimate est = estimateTraceInversionResources(
      out.method, out.inputRef.sampling.sampleCount, out.inputRef.sampling.sampleIntervalMs,
      out.waveletFreqHz, out.waveletLengthMs, out.maxIterations );
  if( !est.ok )
    return est.code;
  out.estimate = est.toVariantMap();
  const QString code = validateInversionPlan( out, false );
  if( !code.isEmpty() )
    return code;
  *plan = out;
  return {};
}

QString finalizeInversionPlan( const QJsonObject &arguments, TraceInversionPlan *plan )
{
  InversionRequest req;
  const QString code = decodeInversionRequest( arguments, &req );
  if( !code.isEmpty() )
    return code;
  return finalizeInversionPlan( req, plan );
}

QJsonObject traceInversionPlanFacts( const TraceInversionPlan &plan )
{
  QJsonObject obj{
      { QStringLiteral( "schema" ), QString::fromLatin1( kPlanSchema ) },
      { QStringLiteral( "method" ), methodId( plan.method ) },
      { QStringLiteral( "relative_semantics" ), relativeSemanticsId( plan.method ) },
      { QStringLiteral( "relative_unit" ), QString::fromLatin1( kDimensionlessUnit ) },
      { QStringLiteral( "low_freq_merged" ), false },
      { QStringLiteral( "low_cut_applied" ), false },
      { QStringLiteral( "asset_id" ), plan.inputRef.assetId },
      { QStringLiteral( "version_id" ), plan.inputRef.versionId },
      { QStringLiteral( "survey_entity_id" ), plan.inputRef.surveyEntityId },
      { QStringLiteral( "model_generation" ), plan.inputRef.modelGeneration },
      { QStringLiteral( "volume_id" ), QString::number( plan.inputRef.volume.id ) },
      { QStringLiteral( "volume_revision" ), plan.inputRef.volume.revision },
      { QStringLiteral( "trace_index" ), QString::number( plan.traceIndex ) },
      { QStringLiteral( "axis" ),
        QJsonObject{ { QStringLiteral( "sample_count" ), plan.inputRef.sampling.sampleCount },
                     { QStringLiteral( "first_time_ms" ), plan.inputRef.sampling.firstTimeMs },
                     { QStringLiteral( "sample_interval_ms" ), plan.inputRef.sampling.sampleIntervalMs },
                     { QStringLiteral( "time_unit" ), plan.inputRef.sampling.timeUnit },
                     { QStringLiteral( "time_type" ), plan.inputRef.sampling.timeType },
                     { QStringLiteral( "time_reference" ), plan.inputRef.sampling.timeReference } } },
      { QStringLiteral( "wavelet" ),
        QJsonObject{ { QStringLiteral( "type" ), plan.waveletType },
                     { QStringLiteral( "freq_hz" ), plan.waveletFreqHz },
                     { QStringLiteral( "requested_length_ms" ), plan.waveletLengthMs },
                     { QStringLiteral( "phase_deg" ), plan.waveletPhaseDeg },
                     { QStringLiteral( "sample_count" ), plan.waveletSampleCount },
                     { QStringLiteral( "t0_ms" ), plan.waveletT0Ms },
                     { QStringLiteral( "actual_length_ms" ), plan.waveletActualLengthMs },
                     { QStringLiteral( "dominant_freq_hz" ), plan.waveletDominantFreqHz },
                     { QStringLiteral( "sha256" ), plan.waveletSha256 } } },
      { QStringLiteral( "calibration" ),
        QJsonObject{ { QStringLiteral( "amplitude_scale" ), plan.amplitudeScale },
                     { QStringLiteral( "amplitude_scale_basis" ), plan.amplitudeScaleBasis },
                     { QStringLiteral( "input_amplitude_unit" ), plan.inputRef.amplitudeUnit },
                     { QStringLiteral( "physical_well_tie_calibrated" ), false } } },
      { QStringLiteral( "effective_parameters" ), detail::scalarMapJson( plan.effectiveParameters ) },
      { QStringLiteral( "estimate" ), detail::scalarMapJson( plan.estimate ) },
      { QStringLiteral( "materialized" ), plan.materialized },
      { QStringLiteral( "missing_count" ), double( plan.missingCount ) },
      { QStringLiteral( "trace_sha256" ), plan.traceSha256 },
      { QStringLiteral( "snapshot_sha256" ), plan.snapshotSha256 },
      { QStringLiteral( "snapshot_bytes" ), double( plan.snapshotBytes ) } };
  if( !plan.readMetrics.isEmpty() )
    obj.insert( QStringLiteral( "read_metrics" ), detail::scalarMapJson( plan.readMetrics ) );
  return obj;
}

QJsonObject normalizedInversionIntent( const QJsonObject &baseIntent, const QVariantMap &inputs,
                                       const QVariantMap &parameters, const QString &bindingMode )
{
  QJsonObject intent = baseIntent;
  intent.insert( QStringLiteral( "bindingMode" ),
                 bindingMode.isEmpty() ? QStringLiteral( "pinned-value" ) : bindingMode );
  // 对参数按规范计划字段归一（含默认值），确保等价/不等价意图精确区分。
  QJsonObject rawArgs{ { QStringLiteral( "client_request_id" ), QStringLiteral( "intent-probe" ) },
                       { QStringLiteral( "publish_intent" ), intent.value( QStringLiteral( "intent" ) ).toString() },
                       { QStringLiteral( "contract_version" ), kContractVersion },
                       { QStringLiteral( "binding_mode" ), QStringLiteral( "pinned-value" ) },
                       { QStringLiteral( "inputs" ), QJsonObject::fromVariantMap( inputs ) } };
  if( !parameters.isEmpty() )
    rawArgs.insert( QStringLiteral( "parameters" ), QJsonObject::fromVariantMap( parameters ) );
  InversionRequest decoded;
  if( decodeInversionRequest( rawArgs, &decoded ).isEmpty() && decoded.hasInputRef )
  {
    TraceInversionPlan plan;
    if( finalizeInversionPlan( decoded, &plan ).isEmpty() )
    {
      intent.insert( QStringLiteral( "canonicalPlanDigest" ), traceInversionPlanDigest( plan ) );
      intent.insert( QStringLiteral( "canonicalMethod" ), methodId( plan.method ) );
      intent.insert( QStringLiteral( "canonicalEffectiveParameters" ),
                     detail::scalarMapJson( plan.effectiveParameters ) );
    }
  }
  return intent;
}

} // namespace paleo::trace_inversion_atom

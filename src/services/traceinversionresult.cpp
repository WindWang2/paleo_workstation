// 层：数据
// services/traceinversionresult.cpp — 见 traceinversionresult.h。
#include "traceinversionresult.h"
#include "algorithms/inversion/bandlimit.h"
#include "algorithms/inversion/sparse.h"
#include "algorithms/inversion/wavelet.h"
#include "traceinversion_internal.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QSaveFile>
#include <QtEndian>

#include <algorithm>
#include <atomic>
#include <bit>
#include <cmath>
#include <cstring>
#include <limits>

namespace paleo::trace_inversion_atom
{
namespace
{

std::atomic<qint64> g_kernelCalls{ 0 };

constexpr double kInternalBandlimitLowCutHz = 8.0;
constexpr auto kReflectivityFile = "REFLECTIVITY.f32";
constexpr auto kRelativeFile = "RELATIVE.f32";
constexpr auto kWaveletFile = "WAVELET.json";
constexpr auto kQcFile = "QC.json";

QString sha256Hex( QByteArrayView bytes )
{
  return QString::fromLatin1( QCryptographicHash::hash( bytes, QCryptographicHash::Sha256 ).toHex() );
}

bool regularFile( const QFileInfo &file )
{
  const bool junction = false
#ifdef Q_OS_WIN
      || file.isJunction()
#endif
      ;
  return file.isFile() && !file.isSymLink() && !junction;
}

bool writeBoundedFile( const QString &path, const QByteArray &bytes, qint64 maxBytes )
{
  if( bytes.isEmpty() || bytes.size() > maxBytes )
    return false;
  QSaveFile out( path );
  return out.open( QIODevice::WriteOnly ) && out.write( bytes ) == bytes.size() && out.commit();
}

QByteArray encodeFloat32Le( const std::vector<float> &values )
{
  static_assert( sizeof( float ) == 4 && std::endian::native == std::endian::little );
  QByteArray out;
  out.resize( qsizetype( values.size() * 4 ) );
  std::memcpy( out.data(), values.data(), size_t( out.size() ) );
  return out;
}

struct TraceStats
{
  int valid = 0;
  int missing = 0;
  double min = 0.0;
  double max = 0.0;
  double mean = 0.0;
  double rms = 0.0;
};

TraceStats computeStats( const std::vector<float> &values )
{
  TraceStats st;
  double sum = 0.0;
  double sumSq = 0.0;
  bool first = true;
  for( float f : values )
  {
    if( !std::isfinite( f ) )
    {
      ++st.missing;
      continue;
    }
    const double d = double( f );
    if( first )
    {
      st.min = d;
      st.max = d;
      first = false;
    }
    else
    {
      st.min = std::min( st.min, d );
      st.max = std::max( st.max, d );
    }
    sum += d;
    sumSq += d * d;
    ++st.valid;
  }
  if( st.valid > 0 )
  {
    st.mean = sum / double( st.valid );
    st.rms = std::sqrt( sumSq / double( st.valid ) );
  }
  return st;
}

QJsonObject statsJson( const TraceStats &st, bool includeMean )
{
  QJsonObject obj{ { QStringLiteral( "valid" ), st.valid }, { QStringLiteral( "missing" ), st.missing } };
  if( st.valid > 0 )
  {
    obj.insert( QStringLiteral( "min" ), st.min );
    obj.insert( QStringLiteral( "max" ), st.max );
    obj.insert( QStringLiteral( "rms" ), st.rms );
    if( includeMean )
      obj.insert( QStringLiteral( "mean" ), st.mean );
  }
  else
  {
    obj.insert( QStringLiteral( "min" ), QJsonValue( QJsonValue::Null ) );
    obj.insert( QStringLiteral( "max" ), QJsonValue( QJsonValue::Null ) );
    obj.insert( QStringLiteral( "rms" ), QJsonValue( QJsonValue::Null ) );
    if( includeMean )
      obj.insert( QStringLiteral( "mean" ), QJsonValue( QJsonValue::Null ) );
  }
  return obj;
}

QString mapKernelFailure( const std::string &reason )
{
  const QString r = QString::fromUtf8( reason );
  if( r.contains( QStringLiteral( ">30%" ) ) )
    return QStringLiteral( "trace_inversion_too_many_missing" );
  if( r.contains( QStringLiteral( "钳位" ) ) || r.contains( QStringLiteral( "物理范围" ) ) )
    return QStringLiteral( "trace_inversion_clamped_exceeded" );
  if( r.contains( QStringLiteral( "道能量为零" ) ) )
    return QStringLiteral( "trace_inversion_zero_energy" );
  if( r == QLatin1String( "cancelled" ) )
    return QStringLiteral( "cancelled" );
  return QStringLiteral( "trace_inversion_kernel_failed" );
}

QString verifyWrittenOutputs( const QString &privateDir, const std::vector<float> &expectedRefl,
                              const std::vector<float> &expectedRel, const paleo::inversion::Wavelet &expectedWavelet,
                              const QString &reflSha, const QString &relSha, const QString &waveletSha,
                              const QString &qcSha, qint64 reflSize, qint64 relSize, qint64 waveletSize,
                              qint64 qcSize )
{
  const auto fail = [] { return QStringLiteral( "trace_inversion_output_verification_failed" ); };
  const auto readChecked = [&]( const char *fileName, qint64 expectedSize, const QString &expectedSha,
                                qint64 cap ) -> QByteArray {
    const QString path = QDir( privateDir ).filePath( QLatin1String( fileName ) );
    const QFileInfo info( path );
    QFile f( path );
    if( !regularFile( info ) || info.size() != expectedSize || info.size() > cap || !f.open( QIODevice::ReadOnly ) )
      return {};
    const QByteArray data = f.read( cap + 1 );
    if( data.size() != expectedSize || sha256Hex( data ) != expectedSha )
      return {};
    return data;
  };
  const QByteArray reflDisk = readChecked( kReflectivityFile, reflSize, reflSha, kMaxPortF32Bytes );
  const QByteArray relDisk = readChecked( kRelativeFile, relSize, relSha, kMaxPortF32Bytes );
  const QByteArray wavDisk = readChecked( kWaveletFile, waveletSize, waveletSha, kMaxWaveletJsonBytes );
  const QByteArray qcDisk = readChecked( kQcFile, qcSize, qcSha, kMaxQcJsonBytes );
  if( reflDisk.isEmpty() || relDisk.isEmpty() || wavDisk.isEmpty() || qcDisk.isEmpty() )
    return fail();
  if( reflDisk != encodeFloat32Le( expectedRefl ) || relDisk != encodeFloat32Le( expectedRel ) )
    return fail();
  paleo::inversion::Wavelet wavRead;
  QJsonObject extra;
  QString err;
  if( !paleo::inversion::waveletFromJson( wavDisk, &wavRead, &extra, &err ) ||
      wavRead.samples != expectedWavelet.samples ||
      !extra.value( QStringLiteral( "used_in_computation" ) ).toBool( false ) )
    return fail();
  const QJsonDocument qcDoc = QJsonDocument::fromJson( qcDisk );
  if( !qcDoc.isObject() || qcDoc.object().value( QStringLiteral( "schema" ) ).toString() != QLatin1String( kQcSchema ) )
    return fail();
  return {};
}

QJsonObject portEntryJson( const QString &portId, const QString &file, const QString &encoding, int sampleCount,
                           qint64 byteSize, const QString &sha )
{
  QJsonObject obj{ { QStringLiteral( "port_id" ), portId },
                   { QStringLiteral( "file" ), file },
                   { QStringLiteral( "encoding" ), encoding },
                   { QStringLiteral( "byte_size" ), QString::number( byteSize ) },
                   { QStringLiteral( "sha256" ), sha } };
  if( sampleCount > 0 )
    obj.insert( QStringLiteral( "sample_count" ), sampleCount );
  return obj;
}

} // namespace

qint64 traceInversionKernelCallCount()
{
  return g_kernelCalls.load( std::memory_order_relaxed );
}

void resetTraceInversionKernelCallCount()
{
  g_kernelCalls.store( 0, std::memory_order_relaxed );
}

QString computeTraceRelativeInversion( const TraceInversionPlan &plan, const FrozenTraceSnapshot &snapshot,
                                       const QString &privateDir, const QString &operationId,
                                       const BudgetCallbacks &budget, const std::function<bool()> &cancelled,
                                       ComputeResult *out )
{
  *out = {};
  const auto stopped = [&] { return cancelled && cancelled(); };
  if( stopped() )
    return QStringLiteral( "cancelled" );

  const QString planCode = validateInversionPlan( plan, true );
  if( !planCode.isEmpty() )
    return planCode;
  const int n = plan.inputRef.sampling.sampleCount;
  const double dtMs = plan.inputRef.sampling.sampleIntervalMs;
  if( int( snapshot.traceSamples.size() ) != n ||
      int( snapshot.waveletSamples.size() ) != plan.waveletSampleCount ||
      std::fabs( snapshot.waveletDtMs - dtMs ) > 1e-9 )
    return QStringLiteral( "trace_inversion_snapshot_invalid" );
  for( float v : snapshot.traceSamples )
    if( std::isinf( v ) )
      return QStringLiteral( "seismic_trace_inf_unsupported" );

  const ResourceEstimate est = estimateTraceInversionResources(
      plan.method, n, dtMs, plan.waveletFreqHz, plan.waveletLengthMs, plan.maxIterations );
  if( !est.ok )
    return est.code;

  BudgetGuard guard( budget );
  if( !guard.reserve( est.computeBytes, kMaxComputeMemoryBytes ) )
    return QStringLiteral( "budget_exceeded" );

  paleo::inversion::Wavelet wavelet;
  wavelet.sampleIntervalMs = snapshot.waveletDtMs;
  wavelet.t0Ms = snapshot.waveletT0Ms;
  wavelet.samples = snapshot.waveletSamples;
  wavelet.amplitudeScale = 0.0;
  if( wavelet.isEmpty() || !( wavelet.peakAmplitude() > 0.0 ) )
    return QStringLiteral( "wavelet_generation_failed" );

  if( stopped() )
    return QStringLiteral( "cancelled" );

  std::vector<float> reflectivity;
  std::vector<float> relative;
  double ampUsed = plan.amplitudeScale;
  bool ampCalibrated = true;
  double clampedFrac = 0.0;
  bool converged = true;
  QString stopReason = QStringLiteral( "completed" );
  int iterations = 0;
  double lambdaUsed = 0.0;
  double residualRatio = 0.0;
  QString kernelReason;

  g_kernelCalls.fetch_add( 1, std::memory_order_relaxed );

  if( plan.method == Method::Bandlimited )
  {
    paleo::inversion::BandlimitedOptions opt;
    opt.lowCutHz = kInternalBandlimitLowCutHz;
    opt.amplitudeScale = plan.amplitudeScale;
    opt.maxClampedFraction = plan.maxClampedFraction;
    const paleo::inversion::BandlimitedResult r = paleo::inversion::bandlimitedInversion(
        snapshot.traceSamples.data(), n, dtMs, &wavelet, nullptr, opt );
    if( stopped() )
      return QStringLiteral( "cancelled" );
    if( !r.ok )
      return mapKernelFailure( r.reason );
    reflectivity = r.reflectivity;
    relative = r.impedance;
    ampUsed = r.amplitudeScaleUsed;
    ampCalibrated = r.amplitudeCalibrated;
    clampedFrac = r.clampedFraction;
    kernelReason = QString::fromUtf8( r.reason );
  }
  else
  {
    paleo::inversion::SparseSpikeOptions opt;
    opt.lambda = plan.lambdaMode == LambdaMode::Fixed ? plan.lambda : 0.0;
    opt.maxIterations = plan.maxIterations;
    opt.relativeTolerance = plan.relativeTolerance;
    opt.amplitudeScale = plan.amplitudeScale;
    opt.maxClampedFraction = plan.maxClampedFraction;
    const paleo::inversion::SparseSpikeResult r = paleo::inversion::sparseSpikeInversion(
        snapshot.traceSamples.data(), n, dtMs, wavelet, nullptr, opt, cancelled );
    if( r.cancelled || stopped() )
      return QStringLiteral( "cancelled" );
    if( !r.ok )
      return mapKernelFailure( r.reason );
    reflectivity = r.reflectivity;
    relative = r.impedance;
    ampUsed = r.amplitudeScaleUsed;
    ampCalibrated = r.amplitudeCalibrated;
    clampedFrac = r.clampedFraction;
    converged = r.converged;
    stopReason = r.converged ? QStringLiteral( "tolerance" ) : QStringLiteral( "iteration_limit" );
    iterations = r.iterations;
    lambdaUsed = r.lambdaUsed;
    residualRatio = r.residualEnergyRatio;
    kernelReason = QString::fromUtf8( r.reason );
  }

  if( int( reflectivity.size() ) != n || int( relative.size() ) != n )
    return QStringLiteral( "trace_inversion_kernel_failed" );

  int sourceMissing = 0;
  for( int i = 0; i < n; ++i )
  {
    if( std::isnan( snapshot.traceSamples[size_t( i )] ) )
    {
      ++sourceMissing;
      reflectivity[size_t( i )] = detail::canonicalQNaN();
      relative[size_t( i )] = detail::canonicalQNaN();
    }
    else if( !std::isfinite( reflectivity[size_t( i )] ) || !std::isfinite( relative[size_t( i )] ) )
    {
      return QStringLiteral( "trace_inversion_numeric_overflow" );
    }
  }

  const QByteArray reflBytes = encodeFloat32Le( reflectivity );
  const QByteArray relBytes = encodeFloat32Le( relative );
  if( reflBytes.size() > kMaxPortF32Bytes || relBytes.size() > kMaxPortF32Bytes )
    return QStringLiteral( "budget_exceeded" );
  const QString reflSha = sha256Hex( reflBytes );
  const QString relSha = sha256Hex( relBytes );

  const QJsonObject waveletExtra{
      { QStringLiteral( "schema" ), QStringLiteral( "paleo.trace-relative-inversion-wavelet.v1" ) },
      { QStringLiteral( "operation_id" ), operationId },
      { QStringLiteral( "method" ), methodId( plan.method ) },
      { QStringLiteral( "type" ), plan.waveletType },
      { QStringLiteral( "requested_freq_hz" ), plan.waveletFreqHz },
      { QStringLiteral( "requested_length_ms" ), plan.waveletLengthMs },
      { QStringLiteral( "phase_deg" ), plan.waveletPhaseDeg },
      { QStringLiteral( "sample_count" ), wavelet.sampleCount() },
      { QStringLiteral( "actual_length_ms" ), wavelet.lengthMs() },
      { QStringLiteral( "dominant_freq_hz" ), wavelet.dominantFreqHz() },
      { QStringLiteral( "used_in_computation" ), true } };
  const QByteArray waveletBytes = paleo::inversion::waveletToJson( wavelet, waveletExtra );
  if( waveletBytes.isEmpty() || waveletBytes.size() > kMaxWaveletJsonBytes )
    return QStringLiteral( "budget_exceeded" );
  const QString waveletSha = sha256Hex( waveletBytes );

  const TraceStats reflStats = computeStats( reflectivity );
  const TraceStats relStats = computeStats( relative );

  QJsonObject diag{
      { QStringLiteral( "source_missing_count" ), sourceMissing },
      { QStringLiteral( "source_missing_fraction" ), n > 0 ? double( sourceMissing ) / double( n ) : 0.0 },
      { QStringLiteral( "valid_count" ), reflStats.valid },
      { QStringLiteral( "clamped_fraction" ), clampedFrac },
      { QStringLiteral( "max_clamped_fraction" ), plan.maxClampedFraction },
      { QStringLiteral( "reflectivity_stats" ), statsJson( reflStats, false ) },
      { QStringLiteral( "relative_stats" ), statsJson( relStats, true ) } };
  if( plan.method == Method::SparseSpike )
  {
    diag.insert( QStringLiteral( "lambda_mode" ), lambdaModeId( plan.lambdaMode ) );
    diag.insert( QStringLiteral( "lambda_rule" ),
                 plan.lambdaMode == LambdaMode::AutoExisting ? QStringLiteral( "0.05*max|A^T s|" )
                                                             : QStringLiteral( "explicit_fixed" ) );
    diag.insert( QStringLiteral( "lambda_used" ), lambdaUsed );
    diag.insert( QStringLiteral( "iterations" ), iterations );
    diag.insert( QStringLiteral( "max_iterations" ), plan.maxIterations );
    diag.insert( QStringLiteral( "relative_tolerance" ), plan.relativeTolerance );
    diag.insert( QStringLiteral( "converged" ), converged );
    diag.insert( QStringLiteral( "stop_reason" ), stopReason );
    diag.insert( QStringLiteral( "residual_energy_ratio" ), residualRatio );
  }
  else
  {
    diag.insert( QStringLiteral( "converged" ), true );
    diag.insert( QStringLiteral( "stop_reason" ), QStringLiteral( "direct_deconvolution" ) );
  }

  const QJsonObject axisJson{
      { QStringLiteral( "sample_count" ), n },
      { QStringLiteral( "first_time" ), plan.inputRef.sampling.firstTime },
      { QStringLiteral( "sample_interval" ), plan.inputRef.sampling.sampleInterval },
      { QStringLiteral( "time_unit" ), plan.inputRef.sampling.timeUnit },
      { QStringLiteral( "time_scale_to_ms" ), plan.inputRef.sampling.timeScaleToMs },
      { QStringLiteral( "first_time_ms" ), plan.inputRef.sampling.firstTimeMs },
      { QStringLiteral( "sample_interval_ms" ), dtMs },
      { QStringLiteral( "time_type" ), plan.inputRef.sampling.timeType },
      { QStringLiteral( "time_reference" ), plan.inputRef.sampling.timeReference } };

  const QJsonObject waveletSummary{
      { QStringLiteral( "type" ), plan.waveletType },
      { QStringLiteral( "requested_freq_hz" ), plan.waveletFreqHz },
      { QStringLiteral( "requested_length_ms" ), plan.waveletLengthMs },
      { QStringLiteral( "phase_deg" ), plan.waveletPhaseDeg },
      { QStringLiteral( "sample_count" ), wavelet.sampleCount() },
      { QStringLiteral( "t0_ms" ), wavelet.t0Ms },
      { QStringLiteral( "actual_length_ms" ), wavelet.lengthMs() },
      { QStringLiteral( "sample_interval_ms" ), wavelet.sampleIntervalMs },
      { QStringLiteral( "dominant_freq_hz" ), wavelet.dominantFreqHz() },
      { QStringLiteral( "sha256" ), waveletSha },
      { QStringLiteral( "used_in_computation" ), true } };

  const QJsonObject calibration{
      { QStringLiteral( "amplitude_scale_requested" ), plan.amplitudeScale },
      { QStringLiteral( "amplitude_scale_used" ), ampUsed },
      { QStringLiteral( "amplitude_calibrated" ), ampCalibrated },
      { QStringLiteral( "amplitude_scale_basis" ), plan.amplitudeScaleBasis },
      { QStringLiteral( "input_amplitude_unit" ), plan.inputRef.amplitudeUnit },
      { QStringLiteral( "physical_well_tie_calibrated" ), false } };

  const QJsonArray ports{
      portEntryJson( QString::fromLatin1( kReflectivityPort ), QString::fromLatin1( kReflectivityFile ),
                     QStringLiteral( "float32le" ), n, reflBytes.size(), reflSha ),
      portEntryJson( QString::fromLatin1( kRelativePort ), QString::fromLatin1( kRelativeFile ),
                     QStringLiteral( "float32le" ), n, relBytes.size(), relSha ),
      portEntryJson( QString::fromLatin1( kWaveletPort ), QString::fromLatin1( kWaveletFile ),
                     QStringLiteral( "json" ), 0, waveletBytes.size(), waveletSha ) };

  const QJsonObject qcObj{
      { QStringLiteral( "schema" ), QString::fromLatin1( kQcSchema ) },
      { QStringLiteral( "capability_id" ), QString::fromLatin1( kCapabilityId ) },
      { QStringLiteral( "contract_version" ), kContractVersion },
      { QStringLiteral( "implementation_version" ), plan.implementationVersion },
      { QStringLiteral( "operation_id" ), operationId },
      { QStringLiteral( "method" ), methodId( plan.method ) },
      { QStringLiteral( "relative_semantics" ), relativeSemanticsId( plan.method ) },
      { QStringLiteral( "relative_unit" ), QString::fromLatin1( kDimensionlessUnit ) },
      { QStringLiteral( "reflectivity_unit" ), QString::fromLatin1( kDimensionlessUnit ) },
      { QStringLiteral( "low_freq_merged" ), false },
      { QStringLiteral( "low_cut_applied" ), false },
      { QStringLiteral( "nan_encoding" ), QStringLiteral( "ieee754_qnan_0x7fc00000_f32le" ) },
      { QStringLiteral( "source" ),
        QJsonObject{ { QStringLiteral( "asset_id" ), plan.inputRef.assetId },
                     { QStringLiteral( "version_id" ), plan.inputRef.versionId },
                     { QStringLiteral( "survey_entity_id" ), plan.inputRef.surveyEntityId },
                     { QStringLiteral( "model_generation" ), plan.inputRef.modelGeneration },
                     { QStringLiteral( "volume" ), document::modelObjectRefJson( plan.inputRef.volume ) },
                     { QStringLiteral( "trace_index" ), QString::number( plan.traceIndex ) },
                     { QStringLiteral( "trace_sha256" ), plan.traceSha256 },
                     { QStringLiteral( "snapshot_sha256" ), plan.snapshotSha256 },
                     { QStringLiteral( "amplitude_unit" ), plan.inputRef.amplitudeUnit } } },
      { QStringLiteral( "axis" ), axisJson },
      { QStringLiteral( "wavelet" ), waveletSummary },
      { QStringLiteral( "calibration" ), calibration },
      { QStringLiteral( "effective_parameters" ), detail::scalarMapJson( plan.effectiveParameters ) },
      { QStringLiteral( "diagnostics" ), diag },
      { QStringLiteral( "ports" ), ports },
      { QStringLiteral( "budget" ),
        QJsonObject{ { QStringLiteral( "prepare_bytes" ), qlonglong( est.prepareBytes ) },
                     { QStringLiteral( "compute_bytes" ), qlonglong( est.computeBytes ) },
                     { QStringLiteral( "work_ops" ), qlonglong( est.workOps ) },
                     { QStringLiteral( "max_sparse_work_ops" ), qlonglong( kMaxSparseWorkOps ) },
                     { QStringLiteral( "cancellation_mode" ),
                       plan.method == Method::SparseSpike ? QStringLiteral( "cooperative_per_iteration" )
                                                          : QStringLiteral( "pre_post_fft_boundary" ) } } } };
  const QByteArray qcBytes = QJsonDocument( qcObj ).toJson( QJsonDocument::Compact );
  if( qcBytes.isEmpty() || qcBytes.size() > kMaxQcJsonBytes )
    return QStringLiteral( "budget_exceeded" );
  const QString qcSha = sha256Hex( qcBytes );

  const QFileInfo dirInfo( privateDir );
  const bool dirJunction = false
#ifdef Q_OS_WIN
      || dirInfo.isJunction()
#endif
      ;
  if( !dirInfo.isDir() || dirInfo.isSymLink() || dirJunction )
    return QStringLiteral( "stage_failed" );

  const QDir dir( privateDir );
  if( !writeBoundedFile( dir.filePath( QLatin1String( kReflectivityFile ) ), reflBytes, kMaxPortF32Bytes ) ||
      !writeBoundedFile( dir.filePath( QLatin1String( kRelativeFile ) ), relBytes, kMaxPortF32Bytes ) ||
      !writeBoundedFile( dir.filePath( QLatin1String( kWaveletFile ) ), waveletBytes, kMaxWaveletJsonBytes ) ||
      !writeBoundedFile( dir.filePath( QLatin1String( kQcFile ) ), qcBytes, kMaxQcJsonBytes ) )
    return QStringLiteral( "stage_failed" );

  const QString verifyCode = verifyWrittenOutputs(
      privateDir, reflectivity, relative, wavelet, reflSha, relSha, waveletSha, qcSha,
      reflBytes.size(), relBytes.size(), waveletBytes.size(), qcBytes.size() );
  if( !verifyCode.isEmpty() )
    return verifyCode;

  QVariantMap summary{
      { QStringLiteral( "method" ), methodId( plan.method ) },
      { QStringLiteral( "relative_semantics" ), relativeSemanticsId( plan.method ) },
      { QStringLiteral( "relative_unit" ), QString::fromLatin1( kDimensionlessUnit ) },
      { QStringLiteral( "low_freq_merged" ), false },
      { QStringLiteral( "low_cut_applied" ), false },
      { QStringLiteral( "sample_count" ), n },
      { QStringLiteral( "valid_count" ), reflStats.valid },
      { QStringLiteral( "missing_count" ), sourceMissing },
      { QStringLiteral( "clamped_fraction" ), clampedFrac },
      { QStringLiteral( "amplitude_scale_used" ), ampUsed },
      { QStringLiteral( "physical_well_tie_calibrated" ), false },
      { QStringLiteral( "converged" ), converged },
      { QStringLiteral( "stop_reason" ), stopReason },
      { QStringLiteral( "reflectivity_sha256" ), reflSha },
      { QStringLiteral( "relative_sha256" ), relSha },
      { QStringLiteral( "wavelet_sha256" ), waveletSha },
      { QStringLiteral( "qc_sha256" ), qcSha } };
  if( plan.method == Method::SparseSpike )
  {
    summary.insert( QStringLiteral( "iterations" ), iterations );
    summary.insert( QStringLiteral( "lambda_used" ), lambdaUsed );
    summary.insert( QStringLiteral( "residual_energy_ratio" ), residualRatio );
  }

  out->ok = true;
  out->code = QStringLiteral( "ok" );
  out->summary = summary;
  out->qcJson = qcBytes;
  out->waveletJson = waveletBytes;
  out->reflectivitySha256 = reflSha;
  out->relativeSha256 = relSha;
  out->waveletSha256 = waveletSha;
  out->qcSha256 = qcSha;
  out->reflectivityBytes = reflBytes.size();
  out->relativeBytes = relBytes.size();
  out->waveletBytes = waveletBytes.size();
  out->qcBytes = qcBytes.size();
  return {};
}

QVariantMap traceInversionPortExtra( const TraceInversionPlan &plan, const ComputeResult &result,
                                     const QString &portId )
{
  QVariantMap extra{
      { QStringLiteral( "schema" ), QString::fromLatin1( kQcSchema ) },
      { QStringLiteral( "portId" ), portId },
      { QStringLiteral( "method" ), methodId( plan.method ) },
      { QStringLiteral( "relativeSemantics" ), relativeSemanticsId( plan.method ) },
      { QStringLiteral( "lowFreqMerged" ), false },
      { QStringLiteral( "lowCutApplied" ), false },
      { QStringLiteral( "assetId" ), plan.inputRef.assetId },
      { QStringLiteral( "versionId" ), plan.inputRef.versionId },
      { QStringLiteral( "surveyEntityId" ), plan.inputRef.surveyEntityId },
      { QStringLiteral( "volumeId" ), QString::number( plan.inputRef.volume.id ) },
      { QStringLiteral( "traceIndex" ), QString::number( plan.traceIndex ) },
      { QStringLiteral( "sampleCount" ), plan.inputRef.sampling.sampleCount } };
  if( portId == QLatin1String( kReflectivityPort ) )
    extra.insert( QStringLiteral( "sha256" ), result.reflectivitySha256 );
  else if( portId == QLatin1String( kRelativePort ) )
    extra.insert( QStringLiteral( "sha256" ), result.relativeSha256 );
  else if( portId == QLatin1String( kWaveletPort ) )
    extra.insert( QStringLiteral( "sha256" ), result.waveletSha256 );
  else if( portId == QLatin1String( kQcPort ) )
    extra.insert( QStringLiteral( "sha256" ), result.qcSha256 );
  return extra;
}

QString parseTraceInversionQc( const QByteArray &qcBytes, const QString &expectedOperationId,
                               const QString &expectedComputedBy, const TraceInversionPlan &plan,
                               const ManifestPortDigest &reflectivityManifest,
                               const ManifestPortDigest &relativeManifest,
                               const ManifestPortDigest &waveletManifest, ParsedTraceQc *out )
{
  const auto invalid = [] { return QStringLiteral( "trace_inversion_result_invalid" ); };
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

  Method m = Method::Bandlimited;
  if( !methodFromId( qc.value( QStringLiteral( "method" ) ).toString(), &m ) || m != plan.method ||
      qc.value( QStringLiteral( "relative_semantics" ) ).toString() != relativeSemanticsId( plan.method ) ||
      qc.value( QStringLiteral( "low_freq_merged" ) ).toBool( true ) ||
      qc.value( QStringLiteral( "low_cut_applied" ) ).toBool( true ) )
    return invalid();

  const QJsonObject axis = qc.value( QStringLiteral( "axis" ) ).toObject();
  const int n = axis.value( QStringLiteral( "sample_count" ) ).toInt( -1 );
  if( n != plan.inputRef.sampling.sampleCount || n < kMinTraceSamples || n > kMaxTraceSamples ||
      std::fabs( axis.value( QStringLiteral( "first_time_ms" ) ).toDouble( 0.0 ) -
                 plan.inputRef.sampling.firstTimeMs ) > 1e-6 ||
      std::fabs( axis.value( QStringLiteral( "sample_interval_ms" ) ).toDouble( -1.0 ) -
                 plan.inputRef.sampling.sampleIntervalMs ) > 1e-6 )
    return invalid();

  if( reflectivityManifest.byteSize != qint64( n ) * 4 || relativeManifest.byteSize != qint64( n ) * 4 )
    return invalid();

  const QJsonArray ports = qc.value( QStringLiteral( "ports" ) ).toArray();
  if( ports.size() != 3 )
    return invalid();
  bool seenRefl = false, seenRel = false, seenWav = false;
  for( const QJsonValue &val : ports )
  {
    const QJsonObject p = val.toObject();
    const QString id = p.value( QStringLiteral( "port_id" ) ).toString();
    const qint64 sz = p.value( QStringLiteral( "byte_size" ) ).toString().toLongLong();
    const QString sha = p.value( QStringLiteral( "sha256" ) ).toString();
    if( id == QLatin1String( kReflectivityPort ) )
    {
      if( sz != reflectivityManifest.byteSize || sha != reflectivityManifest.sha256 ||
          p.value( QStringLiteral( "sample_count" ) ).toInt( -1 ) != n )
        return invalid();
      seenRefl = true;
    }
    else if( id == QLatin1String( kRelativePort ) )
    {
      if( sz != relativeManifest.byteSize || sha != relativeManifest.sha256 ||
          p.value( QStringLiteral( "sample_count" ) ).toInt( -1 ) != n )
        return invalid();
      seenRel = true;
    }
    else if( id == QLatin1String( kWaveletPort ) )
    {
      if( sz != waveletManifest.byteSize || sha != waveletManifest.sha256 )
        return invalid();
      seenWav = true;
    }
    else
      return invalid();
  }
  if( !seenRefl || !seenRel || !seenWav )
    return invalid();

  ParsedTraceQc parsed;
  parsed.operationId = expectedOperationId;
  parsed.computedByOperationId = qcOp;
  parsed.method = m;
  parsed.relativeSemantics = relativeSemanticsId( m );
  parsed.sampleCount = n;
  parsed.firstTimeMs = axis.value( QStringLiteral( "first_time_ms" ) ).toDouble();
  parsed.sampleIntervalMs = axis.value( QStringLiteral( "sample_interval_ms" ) ).toDouble();
  parsed.timeUnit = axis.value( QStringLiteral( "time_unit" ) ).toString();
  parsed.timeType = axis.value( QStringLiteral( "time_type" ) ).toString();
  parsed.timeReference = axis.value( QStringLiteral( "time_reference" ) ).toString();
  parsed.calibrationJson = qc.value( QStringLiteral( "calibration" ) ).toObject();
  parsed.inputAmplitudeUnit = parsed.calibrationJson.value( QStringLiteral( "input_amplitude_unit" ) ).toString();
  parsed.amplitudeScaleUsed = parsed.calibrationJson.value( QStringLiteral( "amplitude_scale_used" ) ).toDouble();
  parsed.amplitudeScaleBasis = parsed.calibrationJson.value( QStringLiteral( "amplitude_scale_basis" ) ).toString();
  parsed.diagnosticsJson = qc.value( QStringLiteral( "diagnostics" ) ).toObject();
  parsed.sourceMissingCount = parsed.diagnosticsJson.value( QStringLiteral( "source_missing_count" ) ).toInt();
  parsed.validCount = parsed.diagnosticsJson.value( QStringLiteral( "valid_count" ) ).toInt();
  parsed.clampedFraction = parsed.diagnosticsJson.value( QStringLiteral( "clamped_fraction" ) ).toDouble();
  parsed.converged = parsed.diagnosticsJson.value( QStringLiteral( "converged" ) ).toBool( true );
  parsed.stopReason = parsed.diagnosticsJson.value( QStringLiteral( "stop_reason" ) ).toString();
  parsed.iterations = parsed.diagnosticsJson.value( QStringLiteral( "iterations" ) ).toInt();
  parsed.lambdaUsed = parsed.diagnosticsJson.value( QStringLiteral( "lambda_used" ) ).toDouble();
  parsed.residualEnergyRatio = parsed.diagnosticsJson.value( QStringLiteral( "residual_energy_ratio" ) ).toDouble();
  parsed.reflectivitySha256 = reflectivityManifest.sha256;
  parsed.relativeSha256 = relativeManifest.sha256;
  parsed.waveletSha256 = waveletManifest.sha256;
  parsed.waveletSummaryJson = qc.value( QStringLiteral( "wavelet" ) ).toObject();
  parsed.axisJson = axis;
  *out = parsed;
  return {};
}

QString encodeReadCursor( const ReadCursorState &state )
{
  const QJsonObject obj{ { QStringLiteral( "schema" ), QString::fromLatin1( kReadCursorSchema ) },
                         { QStringLiteral( "op" ), state.operationId },
                         { QStringLiteral( "scope" ), state.scopeHash },
                         { QStringLiteral( "refl" ), state.reflectivitySha256 },
                         { QStringLiteral( "rel" ), state.relativeSha256 },
                         { QStringLiteral( "qc" ), state.qcSha256 },
                         { QStringLiteral( "next" ), state.nextSample },
                         { QStringLiteral( "count" ), state.sampleCount } };
  return QString::fromLatin1(
      QJsonDocument( obj ).toJson( QJsonDocument::Compact ).toBase64( QByteArray::Base64UrlEncoding ) );
}

bool decodeReadCursor( const QString &cursor, const QString &expectedOperationId, const QString &expectedScopeHash,
                       const QString &expectedReflSha, const QString &expectedRelSha, const QString &expectedQcSha,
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
  if( obj.value( QStringLiteral( "refl" ) ).toString() != expectedReflSha ||
      obj.value( QStringLiteral( "rel" ) ).toString() != expectedRelSha ||
      obj.value( QStringLiteral( "qc" ) ).toString() != expectedQcSha )
    return fail( QStringLiteral( "result_changed" ) );
  const int nextSample = obj.value( QStringLiteral( "next" ) ).toInt( -1 );
  const int count = obj.value( QStringLiteral( "count" ) ).toInt( -1 );
  if( nextSample < 0 || count < 1 || count > kMaxReadSamples )
    return fail( QStringLiteral( "invalid_cursor" ) );
  out->operationId = expectedOperationId;
  out->scopeHash = expectedScopeHash;
  out->reflectivitySha256 = expectedReflSha;
  out->relativeSha256 = expectedRelSha;
  out->qcSha256 = expectedQcSha;
  out->nextSample = nextSample;
  out->sampleCount = count;
  return true;
}

QJsonObject buildTraceInversionReadPage( const ParsedTraceQc &qc, const QByteArray &reflectivitySliceBytes,
                                         const QByteArray &relativeSliceBytes, int firstSample, int count,
                                         const QString &operationId, const QString &scopeHash,
                                         const QString &qcSha256, QString *code )
{
  const auto fail = [code]( const QString &c ) {
    if( code )
      *code = c;
    return QJsonObject{};
  };
  if( firstSample < 0 || count < 1 || count > kMaxReadSamples || firstSample + count > qc.sampleCount )
    return fail( QStringLiteral( "trace_window_out_of_range" ) );
  if( reflectivitySliceBytes.size() != qsizetype( count ) * 4 ||
      relativeSliceBytes.size() != qsizetype( count ) * 4 )
    return fail( QStringLiteral( "result_changed" ) );

  QJsonArray rows;
  const char *reflPtr = reflectivitySliceBytes.constData();
  const char *relPtr = relativeSliceBytes.constData();
  for( int i = 0; i < count; ++i )
  {
    quint32 reflBits = 0, relBits = 0;
    std::memcpy( &reflBits, reflPtr + i * 4, 4 );
    std::memcpy( &relBits, relPtr + i * 4, 4 );
    reflBits = qFromLittleEndian( reflBits );
    relBits = qFromLittleEndian( relBits );
    float reflVal = 0.0f, relVal = 0.0f;
    std::memcpy( &reflVal, &reflBits, 4 );
    std::memcpy( &relVal, &relBits, 4 );

    if( std::isinf( reflVal ) || std::isinf( relVal ) )
      return fail( QStringLiteral( "trace_inversion_result_invalid" ) );
    const bool reflNan = std::isnan( reflVal );
    const bool relNan = std::isnan( relVal );
    if( reflNan != relNan )
      return fail( QStringLiteral( "trace_inversion_result_invalid" ) );

    const int sampleIdx = firstSample + i;
    const double twtMs = qc.firstTimeMs + double( sampleIdx ) * qc.sampleIntervalMs;
    rows.append( QJsonObject{
        { QStringLiteral( "sample_index" ), sampleIdx },
        { QStringLiteral( "twt_ms" ), twtMs },
        { QStringLiteral( "reflectivity" ), reflNan ? QJsonValue( QJsonValue::Null ) : QJsonValue( double( reflVal ) ) },
        { QStringLiteral( "relative_impedance" ),
          relNan ? QJsonValue( QJsonValue::Null ) : QJsonValue( double( relVal ) ) },
        { QStringLiteral( "status" ), reflNan ? QStringLiteral( "missing" ) : QStringLiteral( "ok" ) } } );
  }

  const int nextSample = firstSample + count;
  const bool hasMore = nextSample < qc.sampleCount;
  QJsonObject page{ { QStringLiteral( "first_sample" ), firstSample },
                    { QStringLiteral( "sample_count" ), count },
                    { QStringLiteral( "returned_count" ), count },
                    { QStringLiteral( "total_samples" ), qc.sampleCount },
                    { QStringLiteral( "has_more" ), hasMore } };
  if( hasMore )
  {
    page.insert( QStringLiteral( "next_sample" ), nextSample );
    page.insert( QStringLiteral( "next_cursor" ),
                 encodeReadCursor( ReadCursorState{ operationId, scopeHash, qc.reflectivitySha256,
                                                    qc.relativeSha256, qcSha256, nextSample, count } ) );
  }

  return QJsonObject{
      { QStringLiteral( "ok" ), true },
      { QStringLiteral( "code" ), QStringLiteral( "ok" ) },
      { QStringLiteral( "contract" ), QString::fromLatin1( kReadContract ) },
      { QStringLiteral( "operation_id" ), operationId },
      { QStringLiteral( "computed_by_operation_id" ), qc.computedByOperationId },
      { QStringLiteral( "method" ), methodId( qc.method ) },
      { QStringLiteral( "relative_semantics" ), qc.relativeSemantics },
      { QStringLiteral( "low_freq_merged" ), false },
      { QStringLiteral( "low_cut_applied" ), false },
      { QStringLiteral( "units" ),
        QJsonObject{ { QStringLiteral( "reflectivity" ), QString::fromLatin1( kDimensionlessUnit ) },
                     { QStringLiteral( "relative_impedance" ), QString::fromLatin1( kDimensionlessUnit ) },
                     { QStringLiteral( "time" ), QStringLiteral( "ms" ) } } },
      { QStringLiteral( "axis" ), qc.axisJson },
      { QStringLiteral( "wavelet" ), qc.waveletSummaryJson },
      { QStringLiteral( "calibration" ), qc.calibrationJson },
      { QStringLiteral( "diagnostics" ), qc.diagnosticsJson },
      { QStringLiteral( "artifact" ),
        QJsonObject{ { QStringLiteral( "reflectivity_sha256" ), qc.reflectivitySha256 },
                     { QStringLiteral( "relative_sha256" ), qc.relativeSha256 },
                     { QStringLiteral( "wavelet_sha256" ), qc.waveletSha256 },
                     { QStringLiteral( "qc_sha256" ), qcSha256 } } },
      { QStringLiteral( "page" ), page },
      { QStringLiteral( "rows" ), rows } };
}

} // namespace paleo::trace_inversion_atom

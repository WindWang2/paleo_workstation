// 层：测试壳
#include "../support/paleo_qtest_batch.h"
#include "algorithms/inversion/bandlimit.h"
#include "algorithms/inversion/sparse.h"
#include "algorithms/inversion/wavelet.h"
#include "services/traceinversioncapabilityspec.h"
#include "services/traceinversioncontract.h"
#include "services/traceinversioninputs.h"
#include "services/traceinversionresult.h"

#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTemporaryDir>
#include <QtEndian>
#include <QtTest>

#include <cmath>
#include <cstring>
#include <limits>
#include <vector>

using namespace paleo::trace_inversion_atom;

namespace
{

std::vector<float> convolveSame( const std::vector<float> &r, const paleo::inversion::Wavelet &w )
{
  const int n = int( r.size() );
  const int wl = w.sampleCount();
  const int peakOffset = int( std::lround( w.t0Ms / w.sampleIntervalMs ) );
  std::vector<float> out( size_t( n ), 0.0f );
  for( int i = 0; i < n; ++i )
  {
    double acc = 0.0;
    for( int j = 0; j < wl; ++j )
    {
      const int k = i - peakOffset - j;
      if( k >= 0 && k < n )
        acc += double( r[size_t( k )] ) * double( w.samples[size_t( j )] );
    }
    out[size_t( i )] = float( acc );
  }
  return out;
}

TraceInversionPlan makeSyntheticPlan( Method method, const std::vector<float> &trace, double dtMs, double freqHz,
                                      double lengthMs, double phaseDeg, double ampScale,
                                      LambdaMode lambdaMode = LambdaMode::AutoExisting, double lambda = 0.0,
                                      int maxIter = 200 )
{
  SeismicInputRef ref;
  ref.assetId = QStringLiteral( "ast-syn" );
  ref.versionId = QStringLiteral( "ver-syn" );
  ref.surveyEntityId = QStringLiteral( "survey-syn" );
  ref.modelGeneration = QStringLiteral( "gen-syn" );
  ref.volume.kind = paleo::document::ObjectKind::SeismicVolume;
  ref.volume.id = 1;
  ref.volume.revision = QStringLiteral( "rev-1" );
  ref.volume.source = { QStringLiteral( "doc-1" ), QStringLiteral( "area-model" ), 1, QStringLiteral( "segy-quick-v1:1" ) };
  ref.sampling = { int( trace.size() ), 0.0, dtMs, QStringLiteral( "ms" ), QStringLiteral( "TWT" ),
                   QStringLiteral( "MSL" ), 1.0, 0.0, dtMs };
  ref.traceCount = 1;
  ref.amplitudeUnit = QStringLiteral( "arbitrary" );

  QJsonObject params{ { QStringLiteral( "METHOD" ), methodId( method ) },
                      { QStringLiteral( "WAVELET_TYPE" ), QStringLiteral( "ricker" ) },
                      { QStringLiteral( "WAVELET_FREQ_HZ" ), freqHz },
                      { QStringLiteral( "WAVELET_LENGTH_MS" ), lengthMs },
                      { QStringLiteral( "WAVELET_PHASE_DEG" ), phaseDeg },
                      { QStringLiteral( "AMPLITUDE_SCALE" ), ampScale } };
  if( method == Method::SparseSpike )
  {
    params.insert( QStringLiteral( "LAMBDA_MODE" ), lambdaModeId( lambdaMode ) );
    if( lambdaMode == LambdaMode::Fixed )
      params.insert( QStringLiteral( "LAMBDA" ), lambda );
    params.insert( QStringLiteral( "MAX_ITERATIONS" ), maxIter );
  }

  TraceInversionPlan plan;
  const QString err = finalizeInversionPlan(
      QJsonObject{ { QStringLiteral( "client_request_id" ), QStringLiteral( "syn-1" ) },
                   { QStringLiteral( "publish_intent" ), QStringLiteral( "prepare" ) },
                   { QStringLiteral( "inputs" ),
                     QJsonObject{ { QStringLiteral( "input_ref" ), seismicInputRefJson( ref ) },
                                  { QStringLiteral( "trace_index" ), 0 } } },
                   { QStringLiteral( "parameters" ), params } },
      &plan );
  Q_ASSERT( err.isEmpty() );
  return plan;
}

FrozenTraceSnapshot makeSnapshotForPlan( TraceInversionPlan &plan, const std::vector<float> &trace )
{
  const double dtMs = plan.inputRef.sampling.sampleIntervalMs;
  paleo::inversion::Wavelet w = paleo::inversion::makeRicker( plan.waveletFreqHz, dtMs, plan.waveletLengthMs );
  if( std::fabs( plan.waveletPhaseDeg ) > 0.0 )
    w = paleo::inversion::rotateWaveletPhase( w, plan.waveletPhaseDeg );
  w.amplitudeScale = 0.0;
  FrozenTraceSnapshot snap;
  snap.traceSamples = trace;
  snap.waveletSamples = w.samples;
  snap.waveletT0Ms = w.t0Ms;
  snap.waveletDtMs = w.sampleIntervalMs;
  plan.materialized = true;
  plan.waveletSampleCount = w.sampleCount();
  plan.waveletT0Ms = w.t0Ms;
  plan.waveletActualLengthMs = w.lengthMs();
  plan.waveletDominantFreqHz = w.dominantFreqHz();
  plan.waveletSha256 = QString( 64, QLatin1Char( '1' ) );
  plan.traceSha256 = QString( 64, QLatin1Char( '2' ) );
  plan.snapshotSha256 = QString( 64, QLatin1Char( '3' ) );
  plan.snapshotPath = traceInversionSnapshotRelativePath( plan.snapshotSha256 );
  plan.snapshotBytes = 512;
  return snap;
}

std::vector<float> readF32File( const QString &path )
{
  QFile f( path );
  if( !f.open( QIODevice::ReadOnly ) )
    return {};
  const QByteArray bytes = f.readAll();
  if( bytes.size() % 4 != 0 )
    return {};
  std::vector<float> out( size_t( bytes.size() / 4 ) );
  for( size_t i = 0; i < out.size(); ++i )
  {
    quint32 bits = 0;
    std::memcpy( &bits, bytes.constData() + i * 4, 4 );
    bits = qFromLittleEndian( bits );
    std::memcpy( &out[i], &bits, 4 );
  }
  return out;
}

} // namespace

class TestK1TraceInversionNumeric : public QObject
{
  Q_OBJECT

private slots:
  void bandlimitedLogRelativeAndAmplitudeScaleEquivalence()
  {
    const int n = 256;
    const double dt = 2.0;
    std::vector<float> refl( size_t( n ), 0.0f );
    refl[60] = 0.12f;
    refl[120] = -0.09f;
    refl[180] = 0.08f;

    const paleo::inversion::Wavelet w = paleo::inversion::makeRicker( 30.0, dt, 80.0 );
    std::vector<float> trace1 = convolveSame( refl, w );
    std::vector<float> trace1000 = trace1;
    for( float &v : trace1000 )
      v *= 1000.0f;

    QTemporaryDir dir1, dir2;
    TraceInversionPlan p1 = makeSyntheticPlan( Method::Bandlimited, trace1, dt, 30.0, 80.0, 0.0, 1.0 );
    FrozenTraceSnapshot s1 = makeSnapshotForPlan( p1, trace1 );
    ComputeResult r1;
    QCOMPARE( computeTraceRelativeInversion( p1, s1, dir1.path(), QStringLiteral( "op-1" ), {}, {}, &r1 ), QString() );

    TraceInversionPlan p2 = makeSyntheticPlan( Method::Bandlimited, trace1000, dt, 30.0, 80.0, 0.0, 1000.0 );
    FrozenTraceSnapshot s2 = makeSnapshotForPlan( p2, trace1000 );
    ComputeResult r2;
    QCOMPARE( computeTraceRelativeInversion( p2, s2, dir2.path(), QStringLiteral( "op-2" ), {}, {}, &r2 ), QString() );

    const auto fRefl1 = readF32File( dir1.filePath( QStringLiteral( "REFLECTIVITY.f32" ) ) );
    const auto fRel1 = readF32File( dir1.filePath( QStringLiteral( "RELATIVE.f32" ) ) );
    const auto fRel2 = readF32File( dir2.filePath( QStringLiteral( "RELATIVE.f32" ) ) );
    QCOMPARE( int( fRefl1.size() ), n );
    QCOMPARE( int( fRel1.size() ), n );
    QCOMPARE( int( fRel2.size() ), n );

    // Independent oracle: log-relative impedance must have ~0 mean and step in sign matching spikes
    double meanRel = 0.0;
    for( float v : fRel1 )
      meanRel += double( v );
    meanRel /= double( n );
    QVERIFY( std::fabs( meanRel ) < 1e-4 );
    QVERIFY( fRefl1[60] > 0.02f );
    QVERIFY( fRefl1[120] < -0.02f );
    QVERIFY( fRel1[80] > fRel1[40] );
    QVERIFY( fRel1[140] < fRel1[80] );

    // Scale equivalence: trace*1000 with scale=1000 matches unscaled within 1e-4
    for( int i = 0; i < n; ++i )
      QVERIFY( std::fabs( double( fRel1[size_t( i )] ) - double( fRel2[size_t( i )] ) ) < 1e-4 );

    const QJsonObject qc = QJsonDocument::fromJson( r1.qcJson ).object();
    QCOMPARE( qc.value( QStringLiteral( "relative_semantics" ) ).toString(),
              QStringLiteral( "log_relative_demeaned" ) );
    QCOMPARE( qc.value( QStringLiteral( "low_freq_merged" ) ).toBool( true ), false );
    QCOMPARE( qc.value( QStringLiteral( "low_cut_applied" ) ).toBool( true ), false );
    QCOMPARE( qc.value( QStringLiteral( "calibration" ) ).toObject().value( QStringLiteral( "physical_well_tie_calibrated" ) ).toBool( true ),
              false );
  }

  void sparseSpikeSeedOneSemanticsIterationLimitAndCancellation()
  {
    const int n = 256;
    const double dt = 2.0;
    std::vector<float> refl( size_t( n ), 0.0f );
    refl[50] = 0.10f;
    refl[130] = -0.10f;
    paleo::inversion::Wavelet w = paleo::inversion::rotateWaveletPhase( paleo::inversion::makeRicker( 30.0, dt, 80.0 ), 30.0 );
    std::vector<float> trace = convolveSame( refl, w );
    for( float &v : trace )
      v *= 50.0f;

    QTemporaryDir dir1, dir2, dir3;
    TraceInversionPlan pFixed = makeSyntheticPlan( Method::SparseSpike, trace, dt, 30.0, 80.0, 30.0, 50.0,
                                                   LambdaMode::Fixed, 0.02, 400 );
    FrozenTraceSnapshot sFixed = makeSnapshotForPlan( pFixed, trace );
    ComputeResult rFixed;
    QCOMPARE( computeTraceRelativeInversion( pFixed, sFixed, dir1.path(), QStringLiteral( "op-sp1" ), {}, {}, &rFixed ),
              QString() );

    const auto spRefl = readF32File( dir1.filePath( QStringLiteral( "REFLECTIVITY.f32" ) ) );
    const auto spRel = readF32File( dir1.filePath( QStringLiteral( "RELATIVE.f32" ) ) );
    QCOMPARE( int( spRefl.size() ), n );
    QCOMPARE( int( spRel.size() ), n );
    // Independent seed-1.0 recursion oracle check（契约 Z(i+1)=Z(i)(1+r)/(1-r)：
    // 先写当前样再施加跳变——#1376 前 oracle 错按实现固化，已纠正）
    double z = 1.0;
    for( int i = 0; i < n; ++i )
    {
      const double rk = std::clamp( double( spRefl[size_t( i )] ), -0.45, 0.45 );
      QVERIFY( std::fabs( double( spRel[size_t( i )] ) - z ) < 1e-4 );
      z = z * ( 1.0 + rk ) / ( 1.0 - rk );
    }
    // Positive spike at 50 increases seed-1 ratio above 1.0; negative spike at 130 drops it back near 1.0
    QVERIFY( spRel[80] > 1.05 );
    QVERIFY( spRel[160] < spRel[80] );

    // Iteration cap = 8 must report converged=false and stop_reason=iteration_limit
    TraceInversionPlan pCap = makeSyntheticPlan( Method::SparseSpike, trace, dt, 30.0, 80.0, 30.0, 50.0,
                                                 LambdaMode::AutoExisting, 0.0, 8 );
    FrozenTraceSnapshot sCap = makeSnapshotForPlan( pCap, trace );
    ComputeResult rCap;
    QCOMPARE( computeTraceRelativeInversion( pCap, sCap, dir2.path(), QStringLiteral( "op-cap" ), {}, {}, &rCap ),
              QString() );
    QVERIFY( rCap.summary.contains( QStringLiteral( "converged" ) ) &&
             !rCap.summary.value( QStringLiteral( "converged" ) ).toBool() );
    QCOMPARE( rCap.summary.value( QStringLiteral( "stop_reason" ) ).toString(), QStringLiteral( "iteration_limit" ) );

    // Cooperative cancellation stops mid-iteration cleanly without touching 6-arg behavior
    int polls = 0;
    ComputeResult rCancel;
    QCOMPARE( computeTraceRelativeInversion(
                  pFixed, sFixed, dir3.path(), QStringLiteral( "op-can" ), {},
                  [&]() { return ++polls > 3; }, &rCancel ),
              QStringLiteral( "cancelled" ) );
    paleo::inversion::SparseSpikeOptions baselineOpt;
    baselineOpt.amplitudeScale = 50.0;
    const auto baselineNoCancel = paleo::inversion::sparseSpikeInversion( trace.data(), n, dt, w, nullptr, baselineOpt );
    QVERIFY( baselineNoCancel.ok && !baselineNoCancel.cancelled );
  }

  void missingMaskAndErrorContracts()
  {
    const int n = 64;
    const double dt = 2.0;
    const paleo::inversion::Wavelet w = paleo::inversion::makeRicker( 30.0, dt, 40.0 );
    std::vector<float> refl( size_t( n ), 0.0f );
    refl[25] = 0.1f;
    std::vector<float> trace = convolveSame( refl, w );
    trace[5] = std::numeric_limits<float>::quiet_NaN();

    QTemporaryDir dir1, dir2;
    TraceInversionPlan pNan = makeSyntheticPlan( Method::Bandlimited, trace, dt, 30.0, 40.0, 0.0, 1.0 );
    FrozenTraceSnapshot sNan = makeSnapshotForPlan( pNan, trace );
    ComputeResult rNan;
    QCOMPARE( computeTraceRelativeInversion( pNan, sNan, dir1.path(), QStringLiteral( "op-nan" ), {}, {}, &rNan ),
              QString() );
    const auto outRefl = readF32File( dir1.filePath( QStringLiteral( "REFLECTIVITY.f32" ) ) );
    const auto outRel = readF32File( dir1.filePath( QStringLiteral( "RELATIVE.f32" ) ) );
    QCOMPARE( int( outRefl.size() ), n );
    QCOMPARE( int( outRel.size() ), n );
    QVERIFY( std::isnan( outRefl[5] ) );
    QVERIFY( std::isnan( outRel[5] ) );
    QCOMPARE( rNan.summary.value( QStringLiteral( "missing_count" ) ).toInt(), 1 );

    // >30% missing rejected
    std::vector<float> tooManyMissing = trace;
    for( int i = 0; i < 24; ++i )
      tooManyMissing[size_t( i )] = std::numeric_limits<float>::quiet_NaN();
    FrozenTraceSnapshot sBad = makeSnapshotForPlan( pNan, tooManyMissing );
    ComputeResult rBad;
    QCOMPARE( computeTraceRelativeInversion( pNan, sBad, dir2.path(), QStringLiteral( "op-miss" ), {}, {}, &rBad ),
              QStringLiteral( "trace_inversion_too_many_missing" ) );

    // Zero energy sparse trace rejected
    std::vector<float> zeros( size_t( n ), 0.0f );
    TraceInversionPlan pZero = makeSyntheticPlan( Method::SparseSpike, zeros, dt, 30.0, 40.0, 0.0, 1.0 );
    FrozenTraceSnapshot sZero = makeSnapshotForPlan( pZero, zeros );
    QCOMPARE( computeTraceRelativeInversion( pZero, sZero, dir2.path(), QStringLiteral( "op-zero" ), {}, {}, &rBad ),
              QStringLiteral( "trace_inversion_zero_energy" ) );
  }
};

PALEO_QTEST_MAIN( TestK1TraceInversionNumeric )
#include "tst_k1_trace_inversion_numeric.moc"

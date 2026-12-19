// 层：测试壳
#include <QtTest>

#include "algorithms/synthetictrace.h"
#include "services/seismictaskservice.h"

#include <atomic>
#include <cmath>
#include <limits>
#include <vector>

using namespace paleo::algorithms::synthetic;

class TestL1SyntheticKernel : public QObject
{
  Q_OBJECT

private slots:
  void twoLayerOracleAndLegacyParity()
  {
    // 1000–3000 m, AC 240/200 us/m, DEN 2.30/2.50 g/cm3, v=2500 m/s -> 1950 m 中点对应 1560 ms
    const std::vector<double> depths = { 1000, 1100, 1200, 1300, 1400, 1500, 1600, 1700, 1800, 1900, 2000,
                                         2100, 2200, 2300, 2400, 2500, 2600, 2700, 2800, 2900, 3000 };
    std::vector<float> ac( depths.size() ), den( depths.size() );
    for( size_t i = 0; i < depths.size(); ++i )
    {
      ac[i] = depths[i] < 2000.0 ? 240.0f : 200.0f;
      den[i] = depths[i] < 2000.0 ? 2.30f : 2.50f;
    }
    const std::vector<double> tdD{ 1000.0, 2000.0, 3000.0 };
    const std::vector<double> tdT{ 800.0, 1600.0, 2400.0 };

    const auto legacy =
        seismic::SeismicTaskService::computeSyntheticSeismogram( depths, ac, depths, den, tdD, tdT, 25.0 );
    QVERIFY2( legacy.ok, qPrintable( legacy.reason ) );

    SyntheticTraceOptions opts;
    opts.rickerHz = 25.0;
    opts.strictValidation = true;
    opts.maxOutputSamples = 32768;
    opts.maxWorkOps = 200000000LL;
    const auto core = computeSyntheticTraceCore(
        depths, ac, depths, den, [&]( double d ) { return interpTimeDepthLinear( tdD, tdT, d ); }, opts );
    QVERIFY( core.ok );
    QVERIFY( core.twtMs == legacy.twtMs );
    QVERIFY( core.amplitude == legacy.amplitude );
    QCOMPARE( core.diag.retainedInterfaces, 1 );
    QCOMPARE( core.diag.minRetainedTwtMs, 1560.0 );
    QCOMPARE( core.diag.tStartMs, 1460.0 );
    QCOMPARE( core.diag.tEndMs, 1660.0 );

    // 峰值在 1560 ms，25 Hz 零点半宽约 9.0 ms (±1.5 ms)
    int peakIdx = -1;
    float peakAbs = 0.0f;
    for( int i = 0; i < int( core.amplitude.size() ); ++i )
    {
      if( std::abs( core.amplitude[size_t( i )] ) > peakAbs )
      {
        peakAbs = std::abs( core.amplitude[size_t( i )] );
        peakIdx = i;
      }
    }
    QVERIFY( peakIdx >= 0 );
    QCOMPARE( core.twtMs[size_t( peakIdx )], 1560.0 );
    auto zeroCross = [&]( int step ) {
      int i = peakIdx;
      while( i + step >= 0 && i + step < int( core.amplitude.size() ) )
      {
        const float a0 = core.amplitude[size_t( i )];
        const float a1 = core.amplitude[size_t( i + step )];
        if( a0 * a1 <= 0.0f )
        {
          const double frac = ( a0 != a1 ) ? std::abs( a0 ) / ( std::abs( a0 ) + std::abs( a1 ) ) : 0.5;
          return core.twtMs[size_t( i )] + step * frac * 2.0;
        }
        i += step;
      }
      return -1.0;
    };
    const double peakT = core.twtMs[size_t( peakIdx )];
    const double leftZc = zeroCross( -1 );
    const double rightZc = zeroCross( +1 );
    QVERIFY( std::abs( ( peakT - leftZc ) - 9.0 ) < 1.5 );
    QVERIFY( std::abs( ( rightZc - peakT ) - 9.0 ) < 1.5 );
  }

  void perWellTdShiftAndNonEvenStartGrid()
  {
    const std::vector<double> depths{ 1000, 1900, 2000, 3000 };
    const std::vector<float> ac{ 240.0f, 240.0f, 200.0f, 200.0f };
    const std::vector<float> den{ 2.30f, 2.30f, 2.50f, 2.50f };

    // 逐井 TD 平移 +40 ms → 主峰移至 1600 ms
    const std::vector<double> tdD{ 1000.0, 2000.0, 3000.0 };
    const std::vector<double> tdTShift{ 840.0, 1640.0, 2440.0 };
    SyntheticTraceOptions opts;
    opts.strictValidation = true;
    const auto shifted = computeSyntheticTraceCore(
        depths, ac, depths, den, [&]( double d ) { return interpTimeDepthLinear( tdD, tdTShift, d ); }, opts );
    QVERIFY( shifted.ok );
    int peakIdx = 0;
    for( int i = 1; i < int( shifted.amplitude.size() ); ++i )
      if( std::abs( shifted.amplitude[size_t( i )] ) > std::abs( shifted.amplitude[size_t( peakIdx )] ) )
        peakIdx = i;
    QCOMPARE( shifted.twtMs[size_t( peakIdx )], 1600.0 );

    // 非偶数毫秒起点：1950 m → 1561.3 ms → tStart = 1461.3 ms，不可偷偷吸附偶数毫秒
    const std::vector<double> tdTOdd{ 801.3, 1601.3, 2401.3 };
    const auto odd = computeSyntheticTraceCore(
        depths, ac, depths, den, [&]( double d ) { return interpTimeDepthLinear( tdD, tdTOdd, d ); }, opts );
    QVERIFY( odd.ok );
    QVERIFY( std::abs( odd.twtMs.front() - 1461.3 ) < 1e-9 );
    for( size_t i = 1; i < odd.twtMs.size(); ++i )
      QVERIFY( std::abs( ( odd.twtMs[i] - odd.twtMs[i - 1] ) - 2.0 ) < 1e-9 );
  }

  void nullAcSamplesDoNotSpikeReflectivity()
  {
    // #1375：声波空样（LAS -999.25 / NaN）不得按阻抗 0 产生 ±1 满幅伪反射——
    // 缺测界面跳过，真实界面（2000 m → 1560 ms）主峰位置不变。
    const std::vector<double> depths = { 1000, 1100, 1200, 1300, 1400, 1500, 1600, 1700, 1800, 1900, 2000,
                                         2100, 2200, 2300, 2400, 2500, 2600, 2700, 2800, 2900, 3000 };
    std::vector<float> ac( depths.size() ), den( depths.size(), 2.40f );
    for( size_t i = 0; i < depths.size(); ++i )
      ac[i] = depths[i] < 2000.0 ? 240.0f : 200.0f;
    ac[5] = -999.25f;                                        // 1500 m LAS 空值
    ac[15] = std::numeric_limits<float>::quiet_NaN();        // 2500 m NaN
    const std::vector<double> tdD{ 1000.0, 2000.0, 3000.0 };
    const std::vector<double> tdT{ 800.0, 1600.0, 2400.0 };

    SyntheticTraceOptions opts;
    opts.rickerHz = 25.0;
    opts.strictValidation = false;
    const auto core = computeSyntheticTraceCore(
        depths, ac, depths, den, [&]( double d ) { return interpTimeDepthLinear( tdD, tdT, d ); }, opts );
    QVERIFY2( core.ok, "缺测不应让合成失败" );

    // 1500 m 空样封 2 个界面；2500 m NaN 额外经插值污染 2600 m，共封 3 个界面
    QCOMPARE( core.diag.skippedInvalidImpedance, 5 );
    QCOMPARE( core.diag.retainedInterfaces, 1 );

    // 归一化后的主峰必须仍在真实界面 1560 ms，而非空样 1200/2000 ms
    int peakIdx = -1;
    float peakAbs = 0.0f;
    for( int i = 0; i < int( core.amplitude.size() ); ++i )
    {
      if( std::abs( core.amplitude[size_t( i )] ) > peakAbs )
      {
        peakAbs = std::abs( core.amplitude[size_t( i )] );
        peakIdx = i;
      }
    }
    QVERIFY( peakIdx >= 0 );
    QCOMPARE( core.twtMs[size_t( peakIdx )], 1560.0 );

    // 空样附近不得有反射能量峰：1200 ms 与 2000 ms 处振幅应接近零
    auto ampAt = [&]( double t ) {
      double best = 0.0;
      for( size_t i = 0; i < core.twtMs.size(); ++i )
        if( std::abs( core.twtMs[i] - t ) < 1.5 )
          best = std::max( best, double( std::abs( core.amplitude[i] ) ) );
      return best;
    };
    QVERIFY( ampAt( 1200.0 ) < 0.05 );
    QVERIFY( ampAt( 2000.0 ) < 0.05 );

    // 密度缺测同样封界面：干净声波 + 1500 m 密度 NaN（连带污染 1600 m）
    std::vector<float> acClean( depths.size() ), denHole( depths.size(), 2.40f );
    for( size_t i = 0; i < depths.size(); ++i )
      acClean[i] = depths[i] < 2000.0 ? 240.0f : 200.0f;
    denHole[5] = std::numeric_limits<float>::quiet_NaN();
    const auto coreDen = computeSyntheticTraceCore(
        depths, acClean, depths, denHole, [&]( double d ) { return interpTimeDepthLinear( tdD, tdT, d ); }, opts );
    QVERIFY( coreDen.ok );
    QCOMPARE( coreDen.diag.skippedInvalidImpedance, 3 );
    QCOMPARE( coreDen.diag.retainedInterfaces, 1 );
  }

  void strictRejectionsAndBoundaries()
  {
    const std::vector<double> depths{ 1000, 1900, 2000, 3000 };
    const std::vector<float> ac{ 240.0f, 240.0f, 200.0f, 200.0f };
    const std::vector<float> den{ 2.30f, 2.30f, 2.50f, 2.50f };
    const std::vector<double> tdD{ 1000.0, 3000.0 };
    const std::vector<double> tdT{ 800.0, 2400.0 };
    const auto map = [&]( double d ) { return interpTimeDepthLinear( tdD, tdT, d ); };

    for( double badHz : { 0.0, -5.0, 250.0, 300.0, std::numeric_limits<double>::quiet_NaN(),
                          std::numeric_limits<double>::infinity(), 1e-200 } )
    {
      SyntheticTraceOptions opts;
      opts.strictValidation = true;
      opts.rickerHz = badHz;
      const auto res = computeSyntheticTraceCore( depths, ac, depths, den, map, opts );
      QVERIFY( !res.ok );
      QCOMPARE( res.error, SyntheticError::InvalidFrequency );
    }

    // 平直曲线无有效反射
    const std::vector<float> flatAc{ 240.0f, 240.0f, 240.0f, 240.0f };
    const std::vector<float> flatDen{ 2.30f, 2.30f, 2.30f, 2.30f };
    {
      SyntheticTraceOptions opts;
      opts.strictValidation = true;
      const auto res = computeSyntheticTraceCore( depths, flatAc, depths, flatDen, map, opts );
      QVERIFY( !res.ok );
      QCOMPARE( res.error, SyntheticError::EmptyReflectivity );
    }

    // 大时间导致 t+2==t 网格停滞
    {
      SyntheticTraceOptions opts;
      opts.strictValidation = true;
      const auto res = computeSyntheticTraceCore(
          depths, ac, depths, den, []( double ) { return 1e18; }, opts );
      QVERIFY( !res.ok );
      QCOMPARE( res.error, SyntheticError::GridStalled );
    }

    // 预算拒止（输出样本数 / 工作量）
    {
      SyntheticTraceOptions opts;
      opts.strictValidation = true;
      opts.maxOutputSamples = 20;
      const auto res = computeSyntheticTraceCore( depths, ac, depths, den, map, opts );
      QVERIFY( !res.ok );
      QCOMPARE( res.error, SyntheticError::OutputCountExceeded );
    }
    {
      SyntheticTraceOptions opts;
      opts.strictValidation = true;
      opts.maxOutputSamples = 1000;
      opts.maxWorkOps = 10;
      const auto res = computeSyntheticTraceCore( depths, ac, depths, den, map, opts );
      QVERIFY( !res.ok );
      QCOMPARE( res.error, SyntheticError::WorkBudgetExceeded );
    }

    // 存在保留反射但归一化前振幅全部下溢到 0（或非常小非零受 1e-12 归一化保护区分）
    {
      // 极小正值确保 rawMaxAbsBeforeNorm < 1e-12f 但 > 0：flooredByNormMin=true
      // 极远时间偏移（使 Ricker exp(-arg) == 0）或极小 RC 使 float32 全为 0：ZeroAmplitude
      // 造两个极大非等距时间点：不，只需令 rickerHz = 249.99，界面在 100.5ms，使所有采样点落在
      // exp(-pi^2*249.99^2*(0.0005)^2) 不为零但令 RC = 1e-39（denom 巨大）?
      // 用 AC=100 vs 100+eps 无法让 RC<1e-10 通过阈值；反过来，若 1e-45f 被 float(r) 截断?
      // r >= 1e-10 时 float(r) >= 1e-10；但当 tau 使得 w(tau) 下溢为 0 (e.g. 高频 249Hz 且 tau=1.0ms? No, at t=rcTwt+0.5?):
      // 更直接：让 interface twt = 1e6 ms（不触发 GridStalled，但让 tStart 舍入后所有 t 离 rcTwt > 1.0 s? 1e6 + 2.0 > 1e6 成立！若 tStart = 1e6-100，t = tStart + 2*k 会命中 1e6，除非 rcTwt 为半奇小数 + f=249Hz 导致 exp(-arg) < 1e-45）。
      // 校验 exp(-pi^2 * 249^2 * (0.0005)^2) ≈ exp(-0.15)；要让 exp(-arg)==0 需 tau >= 35 ms，但 tStart+2*k 总会在 ±1 ms 内命中 rcTwt!
      // 那用对称反号双反射在同一深度？两个相反反射会在不同时间或对称抵消：若两个同幅反号界面完全抵消是不可能的除非 twt 相同，若 twt 完全相等（非单调被拒）？
      // 哈哈！若在对称时刻 t1=1000.0 与 t2=1002.0？不行，子波宽度 > 2 ms。若用两对对称界面 t0±0，或用 float32 累加下溢！例如：界面 1 在 1000.0 ms（但 DEN=2.3,2.300001 -> rc=1e-9），加上主界面? 不，主界面非零。
      // 其实更简单：如果界面 1 在 1000.0 ms 且 rc = +1e-9（wait: <1e-10 被跳过，>1e-10 为 2e-10），当 rickerHz = 240 Hz 时 2ms 采样会正好采在 1000.0? 如果 tStart = 900.0, t=1000.0 采中峰值。那怎样让 float(amp) == 0? 在 0<hz<250 下，总能采在 1 ms 以内，exp(-pi^2*249^2*0.001^2)=exp(-0.61)=0.54，所以单个界面在 0<hz<250 下不会全零；但若两个界面恰好在同一 TWT 且反号（例如不同深度对映射到同一 TWT：如 TD 平台段，但 TD 严格递增不会平台）——或者：两个对称界面？不，Ricker 非奇函数。唯一能全零就是 double amp 恰好为 0（如两个同 TWT 相反反射，若旧 UI 用非严格 TD 允许重复 TWT）或下溢。我们在 strictValidation 测试 `ZeroAmplitude` 分支可以通过非单调 TD (同 TWT 相反 RC) 专门触发 kernel 的 `ZeroAmplitude` 防御分支！
      const std::vector<double> flatTdD{ 1000.0, 3000.0 };
      const std::vector<double> flatTdT{ 1000.0, 1000.0 }; // 两界面映射到同一 1000 ms 且大小相等反号
      const std::vector<double> symDepths{ 1000.0, 1500.0, 2000.0, 2500.0 };
      const std::vector<float> symAc{ 200.0f, 100.0f, 200.0f, 200.0f };
      const std::vector<float> symDen{ 2.0f, 2.0f, 2.0f, 2.0f };
      SyntheticTraceOptions opts;
      opts.strictValidation = true;
      const auto res = computeSyntheticTraceCore(
          symDepths, symAc, symDepths, symDen,
          [&]( double d ) { return interpTimeDepthLinear( flatTdD, flatTdT, d ); }, opts );
      QVERIFY( !res.ok );
      QCOMPARE( res.error, SyntheticError::ZeroAmplitude );
    }

    // 取消中断
    {
      std::atomic_int calls{ 0 };
      SyntheticTraceOptions opts;
      opts.strictValidation = true;
      opts.cancelled = [&]() { return ++calls >= 2; };
      const auto res = computeSyntheticTraceCore( depths, ac, depths, den, map, opts );
      QVERIFY( !res.ok );
      QCOMPARE( res.error, SyntheticError::Cancelled );
    }
  }
};

QTEST_MAIN( TestL1SyntheticKernel )
#include "tst_l1_synthetic_kernel.moc"

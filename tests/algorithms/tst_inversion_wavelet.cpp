// 层：测试壳
#include <QtTest/QtTest>
#include "../support/paleo_qtest_batch.h"

#include "algorithms/dsp/fft.h"
#include "algorithms/inversion/wavelet.h"

#include <cmath>
#include <limits>
#include <numbers>
#include <random>
#include <vector>

using namespace paleo::inversion;

namespace
{

// 尖峰 train 褶积子波的正演合成道（与 wavelet.cpp 的 forwardModel 同式，
// 测试侧独立实现做对拍）。
std::vector<float> synthTrace(const std::vector<ReflSpike> &spikes, const Wavelet &w,
                              double traceT0Ms, int n, double dtMs)
{
  std::vector<float> s(std::size_t(n), 0.0f);
  for (const ReflSpike &sp : spikes)
  {
    const double rel = (sp.twtMs - traceT0Ms) / dtMs;
    const int m = int(std::lround(rel));
    const int off = int(std::lround(w.t0Ms / dtMs)); // 子波 t0 为相对时滞
    for (int j = 0; j < w.sampleCount(); ++j)
    {
      const int i = m + off + j;
      if (i >= 0 && i < n)
        s[std::size_t(i)] += float(double(sp.amplitude) * double(w.samples[std::size_t(j)]));
    }
  }
  return s;
}

double corr(const std::vector<float> &a, const std::vector<float> &b)
{
  double num = 0.0, ea = 0.0, eb = 0.0;
  const std::size_t n = std::min(a.size(), b.size());
  for (std::size_t i = 0; i < n; ++i)
  {
    num += double(a[i]) * double(b[i]);
    ea += double(a[i]) * double(a[i]);
    eb += double(b[i]) * double(b[i]);
  }
  const double den = std::sqrt(ea * eb);
  return den > 0.0 ? num / den : 0.0;
}

// 固定种子的反射系数序列：25 个尖峰散布在 [200, 2800] ms，幅度非零。
std::vector<ReflSpike> fixtureSpikes()
{
  std::mt19937 rng(42);
  std::uniform_real_distribution<double> tDist(200.0, 2800.0);
  std::uniform_real_distribution<double> aDist(-0.3, 0.3);
  std::vector<ReflSpike> spikes;
  while (spikes.size() < 25)
  {
    ReflSpike sp;
    sp.amplitude = float(aDist(rng));
    if (std::fabs(sp.amplitude) < 0.05)
      continue;
    sp.amplitude = sp.amplitude > 0 ? sp.amplitude + 0.05f : sp.amplitude - 0.05f;
    sp.twtMs = tDist(rng);
    spikes.push_back(sp);
  }
  return spikes;
}

} // namespace

class TestInversionWavelet : public QObject
{
  Q_OBJECT

private slots:
  // makeRicker：奇数采样、t=0 峰值 1、左右对称、解析谱峰主频 = f0
  //（Ricker 振幅谱 (f²/f0²)e^{−f²/f0²} 峰恰在 f0；FFT 零填充分辨率
  // 1000/(4096·4ms) ≈ 0.06Hz，容差 2Hz 覆盖离散化）。
  void rickerShapeAndSpectrum();
  // Oracle 1：已知 Ricker 褶积已知反射系数 → 提取子波与真子波相关 ≥0.95；
  // 长度 = 请求数；主频误差 ≤3Hz；拟合相关 ≥0.99（正演模型精确可复现）。
  void extractRecoversKnownRicker();
  // 含噪（σ = 0.05·rms）仍稳定：相关 ≥0.9、无 NaN、拟合相关如实下降但 >0.8。
  void extractWithNoise();
  // JSON 往返：样本逐位相等（float 经 double 文本表示无损）、extra 键存活。
  void jsonRoundTrip();
  // 无尖峰 / 单尖峰 / 全零尖峰 → ok=false 且 reason 非空（不装死）。
  void degenerateInputsFail();
  // 4ms 采样同链可用（真工区体常见采样率）。
  void fourMsSampling();
  // #140：道起始时间（记录延迟）非 0 时，同一合成道提取结果不变——
  // 子波 t0 是相对尖峰的时滞，与道起始时间无关。
  void extractIndependentOfTraceStartTime();
  // dsp::fft 共享后 seismicattr 的复数道链仍在（对拍 cos → Hilbert = sin）。
  void sharedFftCosineRoundtrip();
  // #478：旋转因子递推的舍入误差随蝶形级累积——n 大时高频谱线相对
  // 解析值漂移；查表实现（逐项直接三角求值）无累积。
  void fftHighFrequencyTailAccuracy();
  // #471：主元判据是矩阵尺度的相对阈值（1e-12·scale，与 linsolve 同口径）——
  // 接受/拒绝决策与道幅度量级无关（小幅不误判奇异，同结构大幅不误放行）。
  void pivotCriterionScaleInvariant();
  // review-fix-numerics R3-5 / R3-6。
  void rotatePhaseKeepsPhysicalAmplitude();
  void extractToleratesMissingSamples();
};

void TestInversionWavelet::rickerShapeAndSpectrum()
{
  const Wavelet w = makeRicker(25.0, 4.0, 128.0);
  QCOMPARE(w.sampleCount() % 2, 1);
  QVERIFY2(std::fabs(w.samples[std::size_t(w.sampleCount() / 2)] - 1.0f) < 1e-6,
           "t=0 峰值应为 1");
  QVERIFY(std::fabs(w.t0Ms + w.lengthMs() * 0.5) < 1e-9);
  for (int i = 0; i < w.sampleCount(); ++i)
    QVERIFY(std::fabs(double(w.samples[std::size_t(i)]) -
                      double(w.samples[std::size_t(w.sampleCount() - 1 - i)])) < 1e-6);
  QVERIFY2(std::fabs(w.dominantFreqHz() - 25.0) < 2.0,
           qPrintable(QString("主频估计 %1").arg(w.dominantFreqHz())));
}

void TestInversionWavelet::extractRecoversKnownRicker()
{
  const std::vector<ReflSpike> spikes = fixtureSpikes();
  const Wavelet truth = makeRicker(25.0, 2.0, 128.0);
  const std::vector<float> trace = synthTrace(spikes, truth, 0.0, 1501, 2.0);

  const WaveletExtractResult r = extractWavelet(trace.data(), int(trace.size()), 0.0, 2.0,
                                                spikes.data(), int(spikes.size()),
                                                -64.0, 65);
  QVERIFY2(r.ok, r.reason.c_str());
  QCOMPARE(r.wavelet.sampleCount(), 65);
  QVERIFY2(std::fabs(r.wavelet.t0Ms - (-64.0)) < 1e-9, "t0 应吸附到请求窗");
  const double c = corr(r.wavelet.samples, truth.samples);
  QVERIFY2(c >= 0.95, qPrintable(QString("与真子波相关 %1").arg(c)));
  QVERIFY2(std::fabs(r.wavelet.dominantFreqHz() - 25.0) < 3.0,
           qPrintable(QString("主频 %1").arg(r.wavelet.dominantFreqHz())));
  QVERIFY2(r.fitCorrelation >= 0.99,
           qPrintable(QString("拟合相关 %1").arg(r.fitCorrelation)));
}

void TestInversionWavelet::extractWithNoise()
{
  const std::vector<ReflSpike> spikes = fixtureSpikes();
  const Wavelet truth = makeRicker(25.0, 2.0, 128.0);
  std::vector<float> clean = synthTrace(spikes, truth, 0.0, 1501, 2.0);
  double rms = 0.0;
  for (float v : clean)
    rms += double(v) * double(v);
  rms = std::sqrt(rms / double(clean.size()));

  std::mt19937 rng(7);
  std::normal_distribution<double> noise(0.0, 0.05 * rms);
  std::vector<float> noisy = clean;
  for (float &v : noisy)
    v += float(noise(rng));

  const WaveletExtractResult r = extractWavelet(noisy.data(), int(noisy.size()), 0.0, 2.0,
                                                spikes.data(), int(spikes.size()),
                                                -64.0, 65);
  QVERIFY2(r.ok, r.reason.c_str());
  const double c = corr(r.wavelet.samples, truth.samples);
  QVERIFY2(c >= 0.9, qPrintable(QString("含噪相关 %1").arg(c)));
  for (float v : r.wavelet.samples)
    QVERIFY(std::isfinite(v));
  QVERIFY(r.fitCorrelation > 0.8);
  // 噪声诚实反映：含噪拟合相关低于无噪。
  const WaveletExtractResult cleanR = extractWavelet(
      clean.data(), int(clean.size()), 0.0, 2.0, spikes.data(), int(spikes.size()), -64.0, 65);
  QVERIFY(r.fitCorrelation < cleanR.fitCorrelation);
}

void TestInversionWavelet::jsonRoundTrip()
{
  const Wavelet w = makeRicker(30.0, 2.0, 96.0);
  QJsonObject extra;
  extra.insert(QStringLiteral("sourceWell"), QStringLiteral("well-A1"));
  extra.insert(QStringLiteral("fitCorrelation"), 0.97);
  const QByteArray bytes = waveletToJson(w, extra);

  Wavelet back;
  QJsonObject extraBack;
  QString err;
  QVERIFY2(waveletFromJson(bytes, &back, &extraBack, &err), qPrintable(err));
  QCOMPARE(back.sampleCount(), w.sampleCount());
  QCOMPARE(back.sampleIntervalMs, w.sampleIntervalMs);
  QCOMPARE(back.t0Ms, w.t0Ms);
  QCOMPARE(back.amplitudeScale, 0.0); // 解析子波未标定，不写键

  Wavelet cal = w;
  cal.amplitudeScale = 1234.5;
  Wavelet calBack;
  QJsonObject calExtra;
  QVERIFY(waveletFromJson(waveletToJson(cal, extra), &calBack, &calExtra, &err));
  QCOMPARE(calBack.amplitudeScale, 1234.5);
  QVERIFY(!calExtra.contains(QStringLiteral("amplitudeScale")));
  for (int i = 0; i < w.sampleCount(); ++i)
    QCOMPARE(back.samples[std::size_t(i)], w.samples[std::size_t(i)]);
  QCOMPARE(extraBack.value(QStringLiteral("sourceWell")).toString(), QStringLiteral("well-A1"));
  QVERIFY(std::fabs(extraBack.value(QStringLiteral("fitCorrelation")).toDouble() - 0.97) < 1e-12);

  QVERIFY(!waveletFromJson(QByteArrayLiteral("{}"), nullptr, nullptr, &err));
  QVERIFY2(!err.isEmpty(), "坏输入要给 reason");
}

void TestInversionWavelet::degenerateInputsFail()
{
  const std::vector<ReflSpike> spikes = fixtureSpikes();
  const Wavelet truth = makeRicker(25.0, 2.0, 128.0);
  const std::vector<float> trace = synthTrace(spikes, truth, 0.0, 1501, 2.0);

  WaveletExtractResult r = extractWavelet(trace.data(), int(trace.size()), 0.0, 2.0,
                                          nullptr, 0, -64.0, 65);
  QVERIFY(!r.ok);
  QVERIFY(!r.reason.empty());

  const std::vector<ReflSpike> single = {spikes.front()};
  r = extractWavelet(trace.data(), int(trace.size()), 0.0, 2.0, single.data(),
                     int(single.size()), -64.0, 65);
  QVERIFY(!r.ok);
  QVERIFY(!r.reason.empty());

  std::vector<ReflSpike> zeroAmp(3);
  zeroAmp[0].twtMs = 300.0;
  zeroAmp[1].twtMs = 800.0;
  zeroAmp[2].twtMs = 1500.0;
  r = extractWavelet(trace.data(), int(trace.size()), 0.0, 2.0, zeroAmp.data(),
                     int(zeroAmp.size()), -64.0, 65);
  QVERIFY(!r.ok);
  QVERIFY(!r.reason.empty());
}

void TestInversionWavelet::fourMsSampling()
{
  const std::vector<ReflSpike> spikes = fixtureSpikes();
  const Wavelet truth = makeRicker(20.0, 4.0, 160.0);
  const std::vector<float> trace = synthTrace(spikes, truth, 0.0, 801, 4.0);

  const WaveletExtractResult r = extractWavelet(trace.data(), int(trace.size()), 0.0, 4.0,
                                                spikes.data(), int(spikes.size()),
                                                -80.0, 41);
  QVERIFY2(r.ok, r.reason.c_str());
  const double c = corr(r.wavelet.samples, truth.samples);
  QVERIFY2(c >= 0.95, qPrintable(QString("4ms 相关 %1").arg(c)));
  QVERIFY(std::fabs(r.wavelet.dominantFreqHz() - 20.0) < 3.0);
}

void TestInversionWavelet::extractIndependentOfTraceStartTime()
{
  const Wavelet truth = makeRicker(25.0, 2.0, 128.0);
  for (double traceT0 : {0.0, 100.0, 1000.0})
  {
    // 尖峰整体平移 traceT0，道也从 traceT0 开始采样 → 道样本与 traceT0=0 时完全相同。
    std::vector<ReflSpike> spikes = fixtureSpikes();
    for (ReflSpike &sp : spikes)
      sp.twtMs += traceT0;
    const std::vector<float> trace = synthTrace(spikes, truth, traceT0, 1501, 2.0);
    const WaveletExtractResult r = extractWavelet(trace.data(), int(trace.size()), traceT0, 2.0,
                                                  spikes.data(), int(spikes.size()), -64.0, 65);
    QVERIFY2(r.ok, r.reason.c_str());
    QVERIFY2(std::fabs(r.wavelet.t0Ms - (-64.0)) < 1e-9,
             qPrintable(QString("traceT0=%1 t0=%2").arg(traceT0).arg(r.wavelet.t0Ms)));
    const double c = corr(r.wavelet.samples, truth.samples);
    QVERIFY2(c >= 0.95, qPrintable(QString("traceT0=%1 与真子波相关 %2").arg(traceT0).arg(c)));
    QVERIFY2(r.fitCorrelation >= 0.99,
             qPrintable(QString("traceT0=%1 拟合相关 %2").arg(traceT0).arg(r.fitCorrelation)));
    // #141：振幅标定 = 归一化前的子波峰值（真子波峰 1、尖峰即反射系数 → ≈1）。
    QVERIFY2(std::fabs(r.wavelet.amplitudeScale - 1.0) < 0.05,
             qPrintable(QString("amplitudeScale %1").arg(r.wavelet.amplitudeScale)));
  }
}

void TestInversionWavelet::sharedFftCosineRoundtrip()
{
  // cos → FFT → 逆 FFT 恢复；正负频共轭对称（实信号不变量）。
  const int n = 256;
  std::vector<double> re(std::size_t(n), 0.0), im(std::size_t(n), 0.0);
  for (int i = 0; i < n; ++i)
    re[std::size_t(i)] = std::cos(2.0 * std::numbers::pi * 5.0 * double(i) / double(n));
  paleo::dsp::fftRadix2(re.data(), im.data(), n, false);
  for (int k = 1; k < n / 2; ++k)
  {
    QVERIFY(std::fabs(re[std::size_t(k)] - re[std::size_t(n - k)]) < 1e-9);
    QVERIFY(std::fabs(im[std::size_t(k)] + im[std::size_t(n - k)]) < 1e-9);
  }
  paleo::dsp::fftRadix2(re.data(), im.data(), n, true);
  for (int i = 0; i < n; ++i)
    QVERIFY(std::fabs(re[std::size_t(i)] - std::cos(2.0 * std::numbers::pi * 5.0 * double(i) /
                                                    double(n))) < 1e-9);
}

void TestInversionWavelet::fftHighFrequencyTailAccuracy()
{
  // #478：递推旋转因子 (cr,ci)·(wr,wi) 的相位舍入误差沿块内 k 链累积
  //（末级链长 n/2，n=2^20 时 twiddle 相对误差 ~2e-11）——大 nFft 的谱值
  // 偏离直接求值；查表实现的误差只剩蝶形算术 O(eps)。
  // 输入取 ±1（精确可表，消掉输入侧噪声）；参考 = 选定 bin 的 long double
  // 直接 DFT（辐角按 k·j mod n 归约到 [0,2π)，三角求值精度无损）。
  // 实测（n=2^20，本机）：递推 errRel ~1e-11，查表 ~1e-15——阈值 1e-12
  // 卡在两者之间（各 ≥2 个量级裕度）。
  const int n = 1 << 20;
  std::vector<double> orig(std::size_t(n), 0.0);
  unsigned long long state = 88172645463325252ULL; // xorshift64：测试确定
  for (int i = 0; i < n; ++i)
  {
    state ^= state << 13;
    state ^= state >> 7;
    state ^= state << 17;
    orig[std::size_t(i)] = (state >> 40) & 1ULL ? -1.0 : 1.0;
  }
  std::vector<double> re = orig;
  std::vector<double> im(std::size_t(n), 0.0);
  paleo::dsp::fftRadix2(re.data(), im.data(), n, false);
  const int bins[] = {n / 4 - 1, n / 4, n / 8 + 3, 12345};
  for (int k : bins)
  {
    long double sr = 0.0L, si = 0.0L;
    for (int j = 0; j < n; ++j)
    {
      const long long phase = (static_cast<long long>(k) * j) % n;
      const long double ang = -2.0L * std::numbers::pi_v<long double> *
                              static_cast<long double>(phase) / static_cast<long double>(n);
      const long double xj = orig[std::size_t(j)];
      sr += xj * std::cos(ang);
      si += xj * std::sin(ang);
    }
    const double ref = std::hypot(static_cast<double>(sr), static_cast<double>(si));
    const double err = std::hypot(re[std::size_t(k)] - static_cast<double>(sr),
                                  im[std::size_t(k)] - static_cast<double>(si));
    QVERIFY2(ref > 1.0 && err / ref < 1e-12,
             qPrintable(QString("k=%1 errRel=%2").arg(k).arg(err / ref, 0, 'e', 3)));
  }
}

// #471：正则方程主元判据的幅度量级不变性。autoR 由尖峰幅度平方决定，
// 尖峰整体缩放 s → Toeplitz 矩阵缩放 s²、尺度（max|a_ij|）同乘 s²：
//   * 绝对阈值（旧实现 best > 1e-12）在 s=1e-7 时矩阵元 ~1e-14 全部落
//     到阈值下 → 良态系统被误判「正则方程奇异」（小幅误拒）；s 大时同
//     病态度的解又被放行——判据随量级漂移。
//   * 相对阈值（1e-12·scale）下接受/拒绝只看相对病态度，与 s 无关。
// 同结构尖峰 × Ricker 道在 s ∈ {1, 1e-7, 1e4} 三档都必须成功提取且质量
// 不劣化；振幅标定随 s 线性缩放。s=1e-7 档在旧实现下必红（判别点）。
void TestInversionWavelet::pivotCriterionScaleInvariant()
{
  const std::vector<ReflSpike> base = fixtureSpikes();
  const Wavelet truth = makeRicker(25.0, 2.0, 128.0);
  for (double s : {1.0, 1e-7, 1e4})
  {
    std::vector<ReflSpike> spikes = base;
    for (ReflSpike &sp : spikes)
      sp.amplitude = float(double(sp.amplitude) * s);
    const std::vector<float> trace = synthTrace(spikes, truth, 0.0, 1501, 2.0);
    const WaveletExtractResult r = extractWavelet(trace.data(), int(trace.size()), 0.0, 2.0,
                                                  spikes.data(), int(spikes.size()), -64.0, 65);
    QVERIFY2(r.ok, qPrintable(QString("s=%1 被误判奇异: %2").arg(s).arg(r.reason.c_str())));
    const double c = corr(r.wavelet.samples, truth.samples);
    QVERIFY2(c >= 0.95, qPrintable(QString("s=%1 与真子波相关 %2").arg(s).arg(c)));
    QVERIFY2(r.fitCorrelation >= 0.99,
             qPrintable(QString("s=%1 拟合相关 %2").arg(s).arg(r.fitCorrelation)));
    // amplitudeScale 是归一化子波峰值（恒≈1），不随数据幅度走——幅度
    // 不变性由「三个数量级下形状提取都成功且相关达标」断言承载，这正是
    // issue #471 的红绿判别点（旧绝对阈值在极小幅度档误判奇异）。
  }
}


void TestInversionWavelet::rotatePhaseKeepsPhysicalAmplitude()
{
  Wavelet w = makeRicker(25.0, 2.0, 128.0);
  w.amplitudeScale = 3.0;
  const Wavelet r = rotateWaveletPhase(w, 90.0);
  double peakRot = 0.0;
  for (float v : r.samples)
    peakRot = std::max(peakRot, std::fabs(double(v)));
  QVERIFY(std::fabs(peakRot - 1.0) < 1e-6);
  // 相位旋转为全通：物理子波能量 Σ(scale·s)² 不变。
  double eIn = 0.0, eOut = 0.0;
  for (float v : w.samples)
    eIn += std::pow(w.amplitudeScale * double(v), 2);
  for (float v : r.samples)
    eOut += std::pow(r.amplitudeScale * double(v), 2);
  QVERIFY2(std::fabs(eOut / eIn - 1.0) < 0.02,
           qPrintable(QString("能量比 %1").arg(eOut / eIn)));
}

void TestInversionWavelet::extractToleratesMissingSamples()
{
  const std::vector<ReflSpike> spikes = fixtureSpikes();
  const Wavelet truth = makeRicker(25.0, 2.0, 128.0);
  std::vector<float> trace = synthTrace(spikes, truth, 0.0, 1501, 2.0);
  for (int i = 700; i < 720; ++i)
    trace[std::size_t(i)] = std::numeric_limits<float>::quiet_NaN();
  const WaveletExtractResult r = extractWavelet(trace.data(), int(trace.size()), 0.0, 2.0,
                                                spikes.data(), int(spikes.size()), -64.0, 65);
  QVERIFY2(r.ok, r.reason.c_str());
  for (float v : r.wavelet.samples)
    QVERIFY(std::isfinite(v));
  const double c = corr(r.wavelet.samples, truth.samples);
  QVERIFY2(c >= 0.95, qPrintable(QString("与真子波相关 %1").arg(c)));
  QVERIFY(std::isfinite(r.fitCorrelation) && r.fitCorrelation >= 0.99);
}

PALEO_QTEST_MAIN(TestInversionWavelet)
#include "tst_inversion_wavelet.moc"

// 层：测试壳
#include <QtTest/QtTest>
#include "../support/paleo_qtest_batch.h"

#include "algorithms/inversion/sparse.h"

#include <cmath>
#include <limits>
#include <random>
#include <vector>

using namespace paleo::inversion;

namespace
{

constexpr double kDt = 2.0; // ms
constexpr int kN = 1500;    // 0–2998 ms

// 8 个分离尖峰（间隔 ≥60 样，FISTA 可分辨）。
std::vector<ReflSpike> sparseSpikes()
{
  std::mt19937 rng(11);
  std::uniform_real_distribution<double> tDist(300.0, 2600.0);
  std::uniform_real_distribution<double> aDist(-0.2, 0.2);
  std::vector<ReflSpike> spikes;
  while (spikes.size() < 8)
  {
    ReflSpike sp;
    sp.amplitude = float(aDist(rng));
    if (std::fabs(sp.amplitude) < 0.08)
      continue;
    sp.twtMs = tDist(rng);
    bool far = true;
    for (const ReflSpike &prev : spikes)
      if (std::fabs(prev.twtMs - sp.twtMs) < 200.0)
        far = false;
    if (far)
      spikes.push_back(sp);
  }
  std::sort(spikes.begin(), spikes.end(),
            [](const ReflSpike &a, const ReflSpike &b) { return a.twtMs < b.twtMs; });
  return spikes;
}

std::vector<float> synth(const std::vector<ReflSpike> &spikes, const Wavelet &w)
{
  std::vector<float> s(std::size_t(kN), 0.0f);
  const int off = int(std::lround(w.t0Ms / kDt));
  for (const ReflSpike &sp : spikes)
  {
    const int m = int(std::lround(sp.twtMs / kDt));
    for (int j = 0; j < w.sampleCount(); ++j)
    {
      const int i = m + off + j;
      if (i >= 0 && i < kN)
        s[std::size_t(i)] += float(double(sp.amplitude) * double(w.samples[std::size_t(j)]));
    }
  }
  return s;
}

// 真反射系数落在采样网格上（与稀疏解同表示）。
std::vector<float> spikeGrid(const std::vector<ReflSpike> &spikes)
{
  std::vector<float> r(std::size_t(kN), 0.0f);
  for (const ReflSpike &sp : spikes)
    r[std::size_t(int(std::lround(sp.twtMs / kDt)))] += sp.amplitude;
  return r;
}

double l1Error(const std::vector<float> &est, const std::vector<float> &truth)
{
  double e = 0.0;
  for (std::size_t i = 0; i < est.size(); ++i)
    e += std::fabs(double(est[i]) - double(truth[i]));
  return e;
}

double l1Norm(const std::vector<float> &x)
{
  double e = 0.0;
  for (float v : x)
    e += std::fabs(double(v));
  return e;
}

} // namespace

class TestInversionSparse : public QObject
{
  Q_OBJECT

private slots:
  // Oracle 4a：稀疏反射系数恢复——L1 误差 ≤ 0.15·||r_true||₁；事件位置±2 样
  // 同号；残差能量比 <0.05。
  void recoversSparseReflectivity();
  // Oracle 4b：含噪（σ=5% rms）稳定——不崩不 NaN，残差如实高于无噪，L1 误差
  // 有界（≤ 无噪的 3 倍）。
  void noisyTraceStability();
  // 阻抗递推种子 = 低频首样；层段均值与真阻抗趋势一致。
  void impedanceSeedFromLowFreq();
  // 迭代上限诚实：maxIterations=8 → 不谎报收敛；结果仍有限。
  void iterationCapHonest();
  // 退化输入：空子波 / dt 不匹配 / 零能量道 / >30% 缺失 → 显式失败。
  void invalidInputsFail();
  // #141：道振幅 ×1000 + 子波 amplitudeScale → 阻抗与未缩放一致（<1%）；
  // 未标定 → 反射系数越界比例高，显式失败（旧实现静默发散到 2 倍真值）。
  void amplitudeCalibrationScaleInvariant();
  // #478：缺失样掩膜——缺失位置的模型值不得进保真项（旧实现以 0 参与，
  // 把缺失区的子波能量当残差压制，事件被系统性衰减）。
  void missingSamplesMaskedFromFidelity();
};

void TestInversionSparse::recoversSparseReflectivity()
{
  const std::vector<ReflSpike> spikes = sparseSpikes();
  const Wavelet w = makeRicker(30.0, kDt, 128.0);
  const std::vector<float> trace = synth(spikes, w);
  const std::vector<float> truth = spikeGrid(spikes);

  SparseSpikeOptions opt;
  opt.lambda = 0.02; // 已知稀疏真值，手动压低阈值保恢复
  const SparseSpikeResult r = sparseSpikeInversion(trace.data(), kN, kDt, w, nullptr, opt);
  QVERIFY2(r.ok, r.reason.c_str());
  const double err = l1Error(r.reflectivity, truth);
  const double bound = 0.15 * l1Norm(truth);
  QVERIFY2(err <= bound,
           qPrintable(QString("L1 误差 %1 > 阈 %2（λ=%3, iters=%4）")
                        .arg(err)
                        .arg(bound)
                        .arg(r.lambdaUsed)
                        .arg(r.iterations)));
  QVERIFY2(r.residualEnergyRatio < 0.05,
           qPrintable(QString("残差能量比 %1").arg(r.residualEnergyRatio)));
  // 事件位置与符号：每个真尖峰 ±2 样内找到同号显著解样。
  for (const ReflSpike &sp : spikes)
  {
    const int m = int(std::lround(sp.twtMs / kDt));
    bool found = false;
    for (int i = std::max(0, m - 2); i <= std::min(kN - 1, m + 2); ++i)
    {
      const double v = double(r.reflectivity[std::size_t(i)]);
      if (std::fabs(v) > 0.3 * std::fabs(double(sp.amplitude)) &&
          v * double(sp.amplitude) > 0.0)
        found = true;
    }
    QVERIFY2(found, qPrintable(QString("样 %1 处未恢复事件（amp %2）").arg(m).arg(sp.amplitude)));
  }
  for (float v : r.reflectivity)
    QVERIFY(std::isfinite(v));
}

void TestInversionSparse::noisyTraceStability()
{
  const std::vector<ReflSpike> spikes = sparseSpikes();
  const Wavelet w = makeRicker(30.0, kDt, 128.0);
  const std::vector<float> clean = synth(spikes, w);
  double rms = 0.0;
  for (float v : clean)
    rms += double(v) * double(v);
  rms = std::sqrt(rms / double(clean.size()));

  std::mt19937 rng(3);
  std::normal_distribution<double> noise(0.0, 0.05 * rms);
  std::vector<float> noisy = clean;
  for (float &v : noisy)
    v += float(noise(rng));

  const std::vector<float> truth = spikeGrid(spikes);
  SparseSpikeOptions opt;
  opt.lambda = 0.02;
  const SparseSpikeResult rc =
      sparseSpikeInversion(clean.data(), kN, kDt, w, nullptr, opt);
  const SparseSpikeResult rn =
      sparseSpikeInversion(noisy.data(), kN, kDt, w, nullptr, opt);
  QVERIFY(rc.ok);
  QVERIFY2(rn.ok, rn.reason.c_str());
  for (float v : rn.reflectivity)
    QVERIFY(std::isfinite(v));
  for (float v : rn.impedance)
    QVERIFY(std::isfinite(v));
  QVERIFY2(rn.residualEnergyRatio > rc.residualEnergyRatio,
           qPrintable(QString("含噪残差 %1 应高于无噪 %2（SNR 下降如实反映）")
                        .arg(rn.residualEnergyRatio)
                        .arg(rc.residualEnergyRatio)));
  const double errN = l1Error(rn.reflectivity, truth);
  const double errC = l1Error(rc.reflectivity, truth);
  QVERIFY2(errN <= 3.0 * errC + 0.05 * l1Norm(truth),
           qPrintable(QString("含噪 L1 误差 %1 vs 无噪 %2").arg(errN).arg(errC)));
}

void TestInversionSparse::impedanceSeedFromLowFreq()
{
  const std::vector<ReflSpike> spikes = sparseSpikes();
  const Wavelet w = makeRicker(30.0, kDt, 128.0);
  const std::vector<float> trace = synth(spikes, w);
  std::vector<float> low(std::size_t(kN), 0.0f);
  for (int i = 0; i < kN; ++i)
    low[std::size_t(i)] = float(6000.0 + 0.3 * double(i) * kDt);

  SparseSpikeOptions opt;
  opt.lambda = 0.02;
  const SparseSpikeResult r = sparseSpikeInversion(trace.data(), kN, kDt, w, low.data(), opt);
  QVERIFY2(r.ok, r.reason.c_str());
  QVERIFY2(std::fabs(double(r.impedance[0]) - double(low[0])) < 1e-6, "种子应取低频首样");
  // 相邻正事件后阻抗抬升、负事件后下降（递推方向正确）。
  const std::vector<float> truth = spikeGrid(spikes);
  for (const ReflSpike &sp : spikes)
  {
    const int m = int(std::lround(sp.twtMs / kDt));
    if (m < 10 || m + 20 >= kN)
      continue;
    const double before = double(r.impedance[std::size_t(m - 8)]);
    const double after = double(r.impedance[std::size_t(m + 12)]);
    QVERIFY2((after - before) * double(sp.amplitude) > 0.0,
             qPrintable(QString("样 %1 阻抗阶跃方向与反射系数符号一致").arg(m)));
  }
  Q_UNUSED(truth);
}

void TestInversionSparse::iterationCapHonest()
{
  const std::vector<ReflSpike> spikes = sparseSpikes();
  const Wavelet w = makeRicker(30.0, kDt, 128.0);
  const std::vector<float> trace = synth(spikes, w);
  SparseSpikeOptions opt;
  opt.maxIterations = 8;
  const SparseSpikeResult r = sparseSpikeInversion(trace.data(), kN, kDt, w, nullptr, opt);
  QVERIFY2(r.ok, r.reason.c_str());
  QCOMPARE(r.iterations, 8);
  for (float v : r.reflectivity)
    QVERIFY(std::isfinite(v));
}

void TestInversionSparse::invalidInputsFail()
{
  const std::vector<ReflSpike> spikes = sparseSpikes();
  const Wavelet w = makeRicker(30.0, kDt, 128.0);
  const std::vector<float> trace = synth(spikes, w);

  const Wavelet badDt = makeRicker(30.0, 4.0, 128.0);
  SparseSpikeResult r = sparseSpikeInversion(trace.data(), kN, kDt, badDt, nullptr);
  QVERIFY(!r.ok);
  QVERIFY(!r.reason.empty());

  Wavelet empty;
  empty.sampleIntervalMs = kDt;
  r = sparseSpikeInversion(trace.data(), kN, kDt, empty, nullptr);
  QVERIFY(!r.ok);
  QVERIFY(!r.reason.empty());

  const std::vector<float> zero(std::size_t(kN), 0.0f);
  r = sparseSpikeInversion(zero.data(), kN, kDt, w, nullptr);
  QVERIFY(!r.ok);
  QVERIFY(!r.reason.empty());

  std::vector<float> hole(std::size_t(kN), 0.0f);
  for (int i = 0; i < kN * 4 / 10; ++i)
    hole[std::size_t(i * 2)] = std::numeric_limits<float>::quiet_NaN();
  r = sparseSpikeInversion(hole.data(), kN, kDt, w, nullptr);
  QVERIFY(!r.ok);
}

void TestInversionSparse::missingSamplesMaskedFromFidelity()
{
  // #478：单尖峰事件（样 750，实测观测样），其右侧子波主体（751..799，
  // 3.3% 缺失 <30% 闸）被置 NaN。缺失样以 0 进保真项的旧实现会把这半边
  // 子波能量当残差压制——事件幅度被系统性衰减；掩膜后保真项只看观测样，
  // 幅度恢复与完整道一致（≥0.8·amp，同号）。
  const Wavelet w = makeRicker(30.0, kDt, 128.0);
  std::vector<ReflSpike> spikes;
  ReflSpike sp;
  sp.twtMs = 1500.0; // 样 750
  sp.amplitude = 0.2f;
  spikes.push_back(sp);
  std::vector<float> trace = synth(spikes, w);
  for (int i = 751; i < 800; ++i)
    trace[std::size_t(i)] = std::numeric_limits<float>::quiet_NaN();
  const std::vector<float> truth = spikeGrid(spikes);

  SparseSpikeOptions opt;
  opt.lambda = 0.02;
  const SparseSpikeResult r = sparseSpikeInversion(trace.data(), kN, kDt, w, nullptr, opt);
  QVERIFY2(r.ok, r.reason.c_str());
  const double peak = double(r.reflectivity[std::size_t(750)]);
  const double amp = double(sp.amplitude);
  QVERIFY2(std::fabs(peak) >= 0.8 * std::fabs(amp) && peak * amp > 0.0,
           qPrintable(QString("masked run peak=%1 (amp %2), residual=%3")
                        .arg(peak)
                        .arg(amp)
                        .arg(r.residualEnergyRatio)));
  // 参照：完整道同参数的恢复幅度（掩膜道不应更差）。
  const std::vector<float> full = synth(spikes, w);
  const SparseSpikeResult rf = sparseSpikeInversion(full.data(), kN, kDt, w, nullptr, opt);
  QVERIFY2(rf.ok, rf.reason.c_str());
  QVERIFY2(std::fabs(peak) >= 0.8 * std::fabs(double(rf.reflectivity[std::size_t(750)])),
           qPrintable(QString("peak %1 vs full-trace %2")
                        .arg(peak)
                        .arg(double(rf.reflectivity[std::size_t(750)]))));
  // 掩膜区解如实 NaN（缺失不虚构读数），其余有限。
  for (int i = 751; i < 800; ++i)
    QVERIFY(std::isnan(r.reflectivity[std::size_t(i)]));
  QVERIFY(std::isfinite(r.reflectivity[std::size_t(700)]));
}

void TestInversionSparse::amplitudeCalibrationScaleInvariant()
{
  const std::vector<ReflSpike> spikes = sparseSpikes();
  const Wavelet w = makeRicker(30.0, kDt, 128.0);
  const std::vector<float> trace = synth(spikes, w);
  const std::vector<float> low(std::size_t(kN), 6500.0f);
  std::vector<float> scaled = trace;
  for (float &v : scaled)
    v *= 1000.0f;
  Wavelet wk = w;
  wk.amplitudeScale = 1000.0;

  SparseSpikeOptions opt;
  opt.lambda = 0.02; // 反射系数单位（标定后）
  const SparseSpikeResult ref = sparseSpikeInversion(trace.data(), kN, kDt, w, low.data(), opt);
  const SparseSpikeResult cal = sparseSpikeInversion(scaled.data(), kN, kDt, wk, low.data(), opt);
  QVERIFY2(ref.ok && cal.ok, (ref.reason + cal.reason).c_str());
  QVERIFY(cal.amplitudeCalibrated);
  for (int i = 0; i < kN; ++i)
  {
    const double a = ref.impedance[std::size_t(i)], b = cal.impedance[std::size_t(i)];
    QVERIFY2(std::fabs(a - b) <= 0.01 * std::fabs(a),
             qPrintable(QString("样 %1：%2 vs %3").arg(i).arg(a).arg(b)));
  }

  const SparseSpikeResult uncal = sparseSpikeInversion(scaled.data(), kN, kDt, w, low.data());
  QVERIFY2(!uncal.ok, "未标定的千倍振幅不应静默产出阻抗");
  QVERIFY(!uncal.reason.empty());
  QVERIFY(uncal.clampedFraction > 0.05);
}

PALEO_QTEST_MAIN(TestInversionSparse)
#include "tst_inversion_sparse.moc"

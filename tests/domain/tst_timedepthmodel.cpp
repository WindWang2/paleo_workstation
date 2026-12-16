// 层：测试壳
#include <QtTest>
#include "../support/paleo_qtest_batch.h"

#include "domain/seismic/timedepthmodel.h"

#include <cmath>

using seismic::TdPoint;
using seismic::TimeDepthModel;

// 时深模型纯域测试（无 QGIS/UI 依赖）。
class TimeDepthModelTests : public QObject
{
  Q_OBJECT
  private slots:
    void lenientDropsTimeReversalPoints();
    void lenientMonotoneTableUnchanged();
    void velocityBoundsSymmetric();
    void strictRejectsNegativeFirstPoint(); // #476
    void singlePointZeroTimeDoesNotInventVelocity(); // L1.2
    // 时深归一化与导入期建框架同口径：混排表（采样曲线 + 实测点）不再整表被拒。
    void normalizeCheckshotsMirrorsImportEnvelope();
};

// 导入期（Data_service buildSeismicStratigraphicFramework → extractWellTdCurve）对时深表
// 静默做了"剔除域外点 → 按深度排序 → 同深取均值 → 贪心保留时间递增点"，而显示期
// setCheckshots 遇到任何一处时间回落就整表拒收：同一张表导入期能出地震层位道、
// 显示期却报"时深表无效"。normalizeCheckshots 把导入期那套规则搬到显示侧——
// Data_service stratigraphic_framework_tests 用同一组数值钉住两处等价。
void TimeDepthModelTests::normalizeCheckshotsMirrorsImportEnvelope()
{
  // HZ21-1-1 式混排表（已换算到 m/ms，已按确认口径取反）：5 m 采样曲线里夹着
  // 时间更早的实测点（4204 m / 2819.35 ms）；另含基准面以上的负时间点、负深度、
  // 非有限点和一对同深点。输入乱序。
  const std::vector<TdPoint> mixed{
      {0.0, -29.35}, {25.0, -0.58}, {-5.0, 10.0}, {std::nan(""), 5.0}, {35.0, 10.54},
      {4305.0, 2865.0}, {30.0, 4.99}, {4204.0, 2819.35}, {4195.0, 2829.92},
      {4300.0, 2860.0}, {4200.0, 2832.16}, {4300.00005, 2860.6}, {4301.0, 2863.35},
      {4205.0, 2834.40}};
  std::size_t dropped = 0;
  const auto normalized = TimeDepthModel::normalizeCheckshots(mixed, &dropped);

  const std::vector<TdPoint> expected{{30.0, 4.99}, {35.0, 10.54}, {4195.0, 2829.92},
      {4200.0, 2832.16}, {4205.0, 2834.40}, {4300.0, 2860.3}, {4301.0, 2863.35},
      {4305.0, 2865.0}};
  QCOMPARE(normalized.size(), expected.size());
  for (std::size_t i = 0; i < expected.size() && i < normalized.size(); ++i) {
    QVERIFY(std::abs(normalized[i].depthM - expected[i].depthM) < 1e-9);
    QVERIFY(std::abs(normalized[i].timeMs - expected[i].timeMs) < 1e-9);
  }
  // 剔除：2 个域外点 + 1 个负深度 + 1 个非有限 + 1 个回落点 + 1 个并入同深的点。
  QCOMPARE(dropped, std::size_t{6});

  // 归一化结果必是严格表：不再因回落整表被拒。
  TimeDepthModel model;
  QVERIFY(model.setCheckshots(normalized));
  QVERIFY(std::abs(model.TwtMsToDepth(2833.28) - 4202.5) < 1e-6); // 回落点不参与插值
  QVERIFY(std::abs(model.TwtMsToDepth(2860.3) - 4300.0) < 1e-6);  // 同深均值点

  // 本就严格的表原样通过；整表回落只剩首点（不足两点，调用方据此判表不可用）。
  const std::vector<TdPoint> clean{{0.0, 0.0}, {1000.0, 800.0}, {2000.0, 1600.0}};
  std::size_t none = 99;
  QCOMPARE(TimeDepthModel::normalizeCheckshots(clean, &none).size(), std::size_t{3});
  QCOMPARE(none, std::size_t{0});
  std::size_t all = 0;
  QCOMPARE(TimeDepthModel::normalizeCheckshots({{100.0, 500.0}, {200.0, 400.0}, {300.0, 300.0}}, &all).size(),
           std::size_t{1});
  QCOMPARE(all, std::size_t{2});

  // 同深均值也可能造成回落：(0,100)、(1,200)+(1.00005,0) 的均值是 100，
  // 不能留下 (0,100)、(1,100) 的非严格表；该同深组整体剔除，保留 (0,100)、(2,300)。
  std::size_t afterMean = 0;
  const auto normalizedMean = TimeDepthModel::normalizeCheckshots(
      {{0.0, 100.0}, {1.0, 200.0}, {1.00005, 0.0}, {2.0, 300.0}}, &afterMean);
  QCOMPARE(normalizedMean.size(), std::size_t{2});
  QCOMPARE(normalizedMean[0].depthM, 0.0);
  QCOMPARE(normalizedMean[1].depthM, 2.0);
  QCOMPARE(normalizedMean[1].timeMs, 300.0);
  QCOMPARE(afterMean, std::size_t{2});
  TimeDepthModel meanModel;
  QVERIFY(meanModel.setCheckshots(normalizedMean));
}

// #476：setCheckshots strict 路径此前不查首点负深度/负时间（setPoints 有
// >= 0 检查）——负值首点会带着「合法 strict」标记进入插值面。
void TimeDepthModelTests::strictRejectsNegativeFirstPoint()
{
  TimeDepthModel model;
  {
    std::vector<TdPoint> bad;
    bad.push_back(TdPoint{ -100.0, 0.0 });
    bad.push_back(TdPoint{ 1000.0, 800.0 });
    bad.push_back(TdPoint{ 2000.0, 1600.0 });
    QVERIFY(!model.setCheckshots(bad)); // 首点负深度必须拒
  }
  {
    std::vector<TdPoint> bad;
    bad.push_back(TdPoint{ 0.0, -50.0 });
    bad.push_back(TdPoint{ 1000.0, 800.0 });
    QVERIFY(!model.setCheckshots(bad)); // 首点负时间同样拒
  }
  {
    std::vector<TdPoint> ok;
    ok.push_back(TdPoint{ 0.0, 0.0 });
    ok.push_back(TdPoint{ 1000.0, 800.0 });
    ok.push_back(TdPoint{ 2000.0, 1600.0 });
    QVERIFY(model.setCheckshots(ok)); // 合法表照常（首点 0/0 允许）
  }
}

void TimeDepthModelTests::lenientDropsTimeReversalPoints()
{
  // #218：宽松口径收进的脏表——1500m 处时间回落到 700ms（< 1000m 的 800ms）。
  // 修复前按 depth 排序后 TwtMsToDepth 在未按 time 排序的数组上 lower_bound，
  // 返回静默错值；修复后回落点被剔除，两个方向一致且互逆。
  TimeDepthModel model;
  model.setPoints({{0.0, 0.0}, {1000.0, 800.0}, {1500.0, 700.0}, {2000.0, 1600.0}});
  QCOMPARE(model.points().size(), std::size_t{3});
  for (std::size_t i = 1; i < model.points().size(); ++i)
    QVERIFY(model.points()[i].timeMs > model.points()[i - 1].timeMs);

  // 1200ms 落在 (1000m,800ms)-(2000m,1600ms) 段中点 → 1500m。
  QVERIFY(std::abs(model.TwtMsToDepth(1200.0) - 1500.0) < 1e-6);
  QVERIFY(std::abs(model.DepthToTwtMs(1500.0) - 1200.0) < 1e-6);
  for (double t = 0.0; t <= 1600.0; t += 50.0)
    QVERIFY(std::abs(model.DepthToTwtMs(model.TwtMsToDepth(t)) - t) < 1e-6);

  // 时间持平点同样剔除（零斜率段会让反向换算失去唯一解）。
  TimeDepthModel flat;
  flat.setPoints({{0.0, 0.0}, {500.0, 400.0}, {600.0, 400.0}, {1000.0, 800.0}});
  QCOMPARE(flat.points().size(), std::size_t{3});
}

void TimeDepthModelTests::lenientMonotoneTableUnchanged()
{
  TimeDepthModel model;
  model.setPoints({{2000.0, 1500.0}, {0.0, 0.0}, {1000.0, 800.0}, {3000.0, 2100.0}});
  QCOMPARE(model.points().size(), std::size_t{4});
  QVERIFY(std::abs(model.DepthToTwtMs(1500.0) - 1150.0) < 1e-6);
  QVERIFY(std::abs(model.TwtMsToDepth(1150.0) - 1500.0) < 1e-6);
}

void TimeDepthModelTests::velocityBoundsSymmetric()
{
  // opt-02（W6）：构造器/isValid 与 setVelocity/setCalibration 同界
  // [100,20000)。界外速度（手改时深 JSON 等）按缺省 2500 回落——旧实现
  // 单参构造器只查下界，30000 m/s 静默生效（先红：2500m → 166.67ms）。
  const TimeDepthModel absurd(30000.0);
  QVERIFY(absurd.isValid());
  QCOMPARE(absurd.DepthToTwtMs(2500.0),
           TimeDepthModel().DepthToTwtMs(2500.0)); // 2000 ms（缺省口径）
  QVERIFY(TimeDepthModel(150.0).isValid());
  QCOMPARE(TimeDepthModel(0.0).DepthToTwtMs(2500.0),
           TimeDepthModel().DepthToTwtMs(2500.0)); // 下界回落同口径
  // setVelocity 拒收路径的行为基准（口径不变量）。
  TimeDepthModel m(2000.0);
  m.setVelocity(30000.0);
  QCOMPARE(m.DepthToTwtMs(1000.0), 1000.0); // 仍是 2000 m/s
}

// L1.2（#592）：宽松口径的单点表且该点 timeMs==0（缺测记 0）时，旧实现用
// std::max(1e-3, 0) 兜底推出约 2×10⁹ m/s 常速，DepthToTwtMs 返回微秒级伪值
// 而不是报错。现在推不出合法速度带内的常速 → 两个方向都 NaN。
void TimeDepthModelTests::singlePointZeroTimeDoesNotInventVelocity()
{
  TimeDepthModel zero;
  zero.setPoints({{1000.0, 0.0}});
  QCOMPARE(zero.points().size(), std::size_t{1});
  QVERIFY(std::isnan(zero.DepthToTwtMs(500.0)));
  QVERIFY(std::isnan(zero.TwtMsToDepth(0.0005)));

  // 单点但速度落在合法带外（时差过小）同样不编速度。
  TimeDepthModel absurd;
  absurd.setPoints({{1000.0, 0.5}}); // 4×10⁶ m/s
  QVERIFY(std::isnan(absurd.DepthToTwtMs(500.0)));
  QVERIFY(std::isnan(absurd.TwtMsToDepth(200.0)));

  // 合法单点表照常反推常速（1000 m / 400 ms → 5000 m/s，双向互逆）。
  TimeDepthModel ok;
  ok.setPoints({{1000.0, 400.0}});
  QVERIFY(std::abs(ok.DepthToTwtMs(500.0) - 200.0) < 1e-6);
  QVERIFY(std::abs(ok.TwtMsToDepth(200.0) - 500.0) < 1e-6);

  // 近零深度单点仍回落缺省速度（深度太浅无从反推，不是脏数据）。
  TimeDepthModel shallow;
  shallow.setPoints({{0.0005, 400.0}});
  QVERIFY(std::abs(shallow.DepthToTwtMs(2500.0) -
                   TimeDepthModel().DepthToTwtMs(2500.0)) < 1e-9);
}

PALEO_QTEST_GUILESS_MAIN(TimeDepthModelTests)
#include "tst_timedepthmodel.moc"

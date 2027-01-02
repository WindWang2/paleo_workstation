// 层：测试壳
#include <QtTest/QtTest>
#include "../support/paleo_qtest_batch.h"

#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

#include "algorithms/stratigraphy/crosswell.h"
#include "algorithms/stratigraphy/routing.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>
#include <utility>

namespace {

QJsonObject crosswellGolden() {
  QFile file(QStringLiteral(PALEO_STRATIGRAPHY_WEB_GOLDEN_DIR "/numeric_golden.json"));
  if (!file.open(QIODevice::ReadOnly))
    qFatal("Cannot open stratigraphy Web golden");
  const auto root = QJsonDocument::fromJson(file.readAll()).object();
  for (const auto &value : root.value("cases").toArray()) {
    const auto object = value.toObject();
    if (object.value("name").toString() == "needleman_wunsch")
      return object;
  }
  qFatal("Missing needleman_wunsch golden");
  return {};
}

paleo::stratigraphy_web::CurveSeries sineCurve() {
  paleo::stratigraphy_web::CurveSeries curve;
  for (int i = 0; i <= 30; ++i) {
    curve.depth.push_back(static_cast<double>(i));
    curve.channels["GR"].push_back(std::sin(static_cast<double>(i) / 2.0));
  }
  return curve;
}

} // namespace

class TestStratigraphyWebCrosswell : public QObject {
  Q_OBJECT
private slots:
  void orderedMatchesGolden();
  void openEndpointsAreSkipped();
  void spatialMstIsDeterministic();
  void reversedTiesConflict();
  void confirmedTieHasPriority();
  void manualBendIsBounded();
  void featureBankRejectsInvalidStepAndNonMonotonicDepth();
  void featureBankKeepsExactSamplesAndFullSpan();
};

void TestStratigraphyWebCrosswell::orderedMatchesGolden() {
  const auto test = crosswellGolden();
  const auto input = test.value("inputs").toObject();
  std::vector<paleo::stratigraphy_web::CrosswellInterval> left, right;
  for (const auto &value : input.value("left").toArray()) {
    const auto row = value.toObject();
    left.push_back({row.value("topMd").toDouble(), row.value("bottomMd").toDouble(), false});
  }
  for (const auto &value : input.value("right").toArray()) {
    const auto row = value.toObject();
    right.push_back({row.value("topMd").toDouble(), row.value("bottomMd").toDouble(), false});
  }
  const auto curve = sineCurve();
  const paleo::stratigraphy_web::FeatureBank leftBank(curve);
  const paleo::stratigraphy_web::FeatureBank rightBank(curve);
  const auto actual = paleo::stratigraphy_web::orderedIntervalMatches(left, right, leftBank, rightBank);
  const auto expected = test.value("expected").toObject();
  const auto matches = expected.value("matches").toArray();
  QCOMPARE(actual.matches.size(), static_cast<std::size_t>(matches.size()));
  for (std::size_t i = 0; i < matches.size(); ++i) {
    const auto row = matches.at(static_cast<qsizetype>(i)).toArray();
    QCOMPARE(actual.matches[i].left, row.at(0).toInt());
    QCOMPARE(actual.matches[i].right, row.at(1).toInt());
    QVERIFY(std::abs(actual.matches[i].score - row.at(2).toDouble()) <= 1e-9);
  }
  const auto skipped = expected.value("skippedRight").toArray();
  QCOMPARE(actual.skippedRight.size(), static_cast<std::size_t>(skipped.size()));
  for (std::size_t i = 0; i < skipped.size(); ++i)
    QCOMPARE(actual.skippedRight[i], skipped.at(static_cast<qsizetype>(i)).toInt());
}

void TestStratigraphyWebCrosswell::openEndpointsAreSkipped() {
  const auto curve = sineCurve();
  const paleo::stratigraphy_web::FeatureBank bank(curve);
  const std::vector<paleo::stratigraphy_web::CrosswellInterval> intervals{
      {0, 10, false}, {10, 20, true}};
  const auto actual = paleo::stratigraphy_web::orderedIntervalMatches(intervals, intervals, bank, bank);
  QCOMPARE(actual.matches.size(), std::size_t(1));
  QCOMPARE(actual.matches.front().left, 0);
  QCOMPARE(actual.matches.front().right, 0);
  QCOMPARE(actual.skippedLeft, std::vector<int>({1}));
  QCOMPARE(actual.skippedRight, std::vector<int>({1}));
}

void TestStratigraphyWebCrosswell::spatialMstIsDeterministic() {
  const std::vector<paleo::stratigraphy_web::SpatialWell> wells{
      {"a", 0, 0}, {"b", 1, 0}, {"c", 2, 0}, {"d", 10, 0}};
  const auto pairs = paleo::stratigraphy_web::spatialPairs(wells);
  QCOMPARE(pairs.size(), std::size_t(3));
  QCOMPARE(pairs[0].left, "a");
  QCOMPARE(pairs[0].right, "b");
  QCOMPARE(pairs[1].left, "b");
  QCOMPARE(pairs[1].right, "c");
}

void TestStratigraphyWebCrosswell::reversedTiesConflict() {
  const std::vector<paleo::stratigraphy_web::RouteRequest> requests{
      {"good", 0, 1, 100, 100, 10, 20, 3, 0},
      {"bad", 0, 1, 200, 50, 10, 20, 3, 0}};
  const auto result = paleo::stratigraphy_web::planRoutes(requests);
  QCOMPARE(result.routes.size(), std::size_t(1));
  QCOMPARE(result.routes.front().request.id, "good");
  QCOMPARE(result.conflicts.size(), std::size_t(1));
  QCOMPARE(result.conflicts.front().id, "bad");
}

void TestStratigraphyWebCrosswell::confirmedTieHasPriority() {
  const std::vector<paleo::stratigraphy_web::RouteRequest> requests{
      {"review", 0, 1, 100, 100, 10, 20, 5, 0},
      {"confirmed", 0, 1, 200, 50, 10, 20, 0, 0}};
  const auto result = paleo::stratigraphy_web::planRoutes(requests);
  QCOMPARE(result.routes.size(), std::size_t(1));
  QCOMPARE(result.routes.front().request.id, "confirmed");
}

void TestStratigraphyWebCrosswell::manualBendIsBounded() {
  const std::vector<paleo::stratigraphy_web::RouteRequest> requests{
      {"lower", 0, 1, 80, 80, 10, 20, 3, 0},
      {"upper", 0, 1, 120, 120, 10, 20, 3, 0},
      {"bend", 0, 1, 100, 100, 10, 20, 0, 500}};
  const auto result = paleo::stratigraphy_web::planRoutes(requests);
  const auto bend = std::find_if(result.routes.begin(), result.routes.end(),
      [](const auto &route) { return route.request.id == "bend"; });
  QVERIFY(bend != result.routes.end());
  QVERIFY(bend->appliedControlOffset > 0.0);
  QVERIFY(bend->appliedControlOffset < 500.0);
  QVERIFY(!result.adjustments.empty());
}

void TestStratigraphyWebCrosswell::featureBankRejectsInvalidStepAndNonMonotonicDepth() {
  const auto curve = sineCurve();
  bool threwInf = false;
  try {
    const paleo::stratigraphy_web::FeatureBank bank(curve, std::numeric_limits<double>::infinity());
    Q_UNUSED(bank);
  } catch (const std::invalid_argument &) {
    threwInf = true;
  }
  QVERIFY(threwInf);

  auto unsorted = curve;
  std::swap(unsorted.depth[2], unsorted.depth[5]);
  bool threwUnsorted = false;
  try {
    const paleo::stratigraphy_web::FeatureBank bank(unsorted);
    Q_UNUSED(bank);
  } catch (const std::invalid_argument &) {
    threwUnsorted = true;
  }
  QVERIFY(threwUnsorted);

  // 细步长不得外推超过 z.back() 或在重复深度处除零
  const paleo::stratigraphy_web::FeatureBank fineBank(curve, 0.05);
  QVERIFY(!fineBank.depth.empty());
  QVERIFY(fineBank.depth.back() <= curve.depth.back() + 1e-9);
  for (double val : fineBank.normalizedGr)
    QVERIFY(std::isfinite(val));
}

void TestStratigraphyWebCrosswell::featureBankKeepsExactSamplesAndFullSpan() {
  // 缺口后的首个观测样恰为网格整数深度：精确命中不得因前段 gap 超限被抹掉。
  paleo::stratigraphy_web::CurveSeries gapped;
  for (int depth : {0, 1, 2, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20}) {
    gapped.depth.push_back(static_cast<double>(depth));
    gapped.channels["GR"].push_back(100.0 + depth);
  }
  const paleo::stratigraphy_web::FeatureBank bank(gapped);
  const auto indexAt = [&bank](double depth) -> std::size_t {
    const auto it = std::lower_bound(bank.depth.begin(), bank.depth.end(), depth);
    return it != bank.depth.end() && std::abs(*it - depth) <= 1e-12
        ? static_cast<std::size_t>(it - bank.depth.begin()) : bank.depth.size();
  };
  const std::size_t exactAfterGap = indexAt(10.0);
  QVERIFY(exactAfterGap < bank.depth.size());
  QVERIFY(std::isfinite(bank.normalizedGr[exactAfterGap]));
  const std::size_t insideGap = indexAt(5.0);
  QVERIFY(insideGap < bank.depth.size());
  QVERIFY(std::isnan(bank.normalizedGr[insideGap])); // 缺口内部仍按 maximumGap 屏蔽

  // 非整起点 + 小数尾部：网格须覆盖 z.front() 到 z.back() 全段。
  paleo::stratigraphy_web::CurveSeries fractional;
  for (int i = 0; i <= 10; ++i) {
    fractional.depth.push_back(0.5 + static_cast<double>(i));
    fractional.channels["GR"].push_back(100.0 + i);
  }
  const paleo::stratigraphy_web::FeatureBank fullSpan(fractional);
  QVERIFY(std::abs(fullSpan.depth.front() - 0.5) <= 1e-9);
  QVERIFY(std::abs(fullSpan.depth.back() - 10.5) <= 1e-9);
  for (double value : fullSpan.normalizedGr)
    QVERIFY(std::isfinite(value));

  paleo::stratigraphy_web::CurveSeries tail;
  for (int i = 0; i <= 10; ++i) {
    tail.depth.push_back(static_cast<double>(i));
    tail.channels["GR"].push_back(100.0 + i);
  }
  tail.depth.push_back(10.5);
  tail.channels["GR"].push_back(110.5);
  const paleo::stratigraphy_web::FeatureBank tailBank(tail);
  QVERIFY(std::abs(tailBank.depth.back() - 10.5) <= 1e-9);
  QVERIFY(std::isfinite(tailBank.normalizedGr.back()));
}

PALEO_QTEST_GUILESS_MAIN(TestStratigraphyWebCrosswell)
#include "tst_stratigraphy_web_crosswell.moc"

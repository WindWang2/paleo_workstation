// 层：测试壳
#include <QtTest/QtTest>
#include "../support/paleo_qtest_batch.h"

#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

#include <paleo_stratigraphy/core.h>

#include "algorithms/stratigraphy/dtw.h"
#include "algorithms/stratigraphy/filters.h"
#include "algorithms/stratigraphy/interpolation.h"
#include "algorithms/stratigraphy/normalize.h"
#include "algorithms/stratigraphy/pace_direction.h"
#include "algorithms/stratigraphy/resample.h"

#include <cmath>
#include <limits>
#include <vector>

namespace {

QJsonObject loadGolden() {
  QFile file(QStringLiteral(PALEO_STRATIGRAPHY_WEB_GOLDEN_DIR "/numeric_golden.json"));
  if (!file.open(QIODevice::ReadOnly))
    qFatal("Cannot open stratigraphy Web golden: %s", qPrintable(file.errorString()));
  QJsonParseError error{};
  const auto document = QJsonDocument::fromJson(file.readAll(), &error);
  if (error.error != QJsonParseError::NoError || !document.isObject())
    qFatal("Invalid stratigraphy Web golden JSON: %s", qPrintable(error.errorString()));
  return document.object();
}

QJsonObject namedCase(const QString &name) {
  const auto root = loadGolden();
  for (const auto &value : root.value("cases").toArray()) {
    const auto object = value.toObject();
    if (object.value("name").toString() == name)
      return object;
  }
  qFatal("Missing golden case %s", qPrintable(name));
  return {};
}

std::vector<double> array(const QJsonValue &value) {
  std::vector<double> result;
  for (const auto &item : value.toArray()) {
    if (item.isNull())
      result.push_back(std::numeric_limits<double>::quiet_NaN());
    else
      result.push_back(item.toDouble());
  }
  return result;
}

void compareArray(const QJsonValue &expected, const std::vector<double> &actual,
                  double tolerance) {
  const auto values = expected.toArray();
  QCOMPARE(actual.size(), static_cast<std::size_t>(values.size()));
  for (std::size_t i = 0; i < actual.size(); ++i) {
    const auto value = values.at(static_cast<qsizetype>(i));
    if (value.isNull()) {
      QVERIFY2(std::isnan(actual[i]), qPrintable(QString("index %1 expected NaN").arg(i)));
    } else {
      QVERIFY2(std::isfinite(actual[i]) &&
                   std::abs(actual[i] - value.toDouble()) <= tolerance,
               qPrintable(QString("index %1 expected %2 actual %3")
                              .arg(i).arg(value.toDouble(), 0, 'g', 17)
                              .arg(actual[i], 0, 'g', 17)));
    }
  }
}

} // namespace

class TestStratigraphyWebNumeric : public QObject {
  Q_OBJECT
private slots:
  void resampleGapGolden();
  void gaussianSegmentedGolden();
  void findPeaksGolden();
  void pchipGolden();
  void dtwGolden();
  // #1374：前导/尾随空样钉在端点（不越界读）——与显式端点填充参考逐位一致。
  void dtwEndGapsPinnedToEndpoints();
  void burgPaceGolden();
  void paceDirectionGolden();
  void robustZScoreGolden();
  void needlemanWunschAnalytic();
  void percentileFilterAnalytic();
  void normalizeGolden();
  void normalizeDecimateGolden();
  void invalidInputsAreExplicit();
};

void TestStratigraphyWebNumeric::resampleGapGolden() {
  const auto test = namedCase("resample_gap");
  const auto input = test.value("inputs").toObject();
  const auto actual = paleo::stratigraphy_web::sampleOnGrid(
      array(input.value("depth")), array(input.value("values")),
      array(input.value("grid")), input.value("maxGap").toDouble());
  compareArray(test.value("expected").toObject().value("values"), actual,
               test.value("tolerance").toDouble());
}

void TestStratigraphyWebNumeric::gaussianSegmentedGolden() {
  const auto test = namedCase("gaussian_segmented");
  const auto input = test.value("inputs").toObject();
  const auto actual = paleo::stratigraphy_web::gaussianSmoothSegmented(
      array(input.value("values")), input.value("sigma").toDouble());
  compareArray(test.value("expected").toObject().value("values"), actual,
               test.value("tolerance").toDouble());
}

void TestStratigraphyWebNumeric::findPeaksGolden() {
  const auto test = namedCase("find_peaks");
  const auto input = test.value("inputs").toObject();
  const auto actual = paleo::stratigraphy_web::findPeaks(
      array(input.value("values")), input.value("distance").toInt(),
      input.value("prominence").toDouble());
  const auto expected = test.value("expected").toObject();
  const auto indices = expected.value("indices").toArray();
  const auto prominences = expected.value("prominences").toArray();
  QCOMPARE(actual.size(), static_cast<std::size_t>(indices.size()));
  for (std::size_t i = 0; i < actual.size(); ++i) {
    QCOMPARE(actual[i].index, indices.at(static_cast<qsizetype>(i)).toInt());
    QVERIFY(std::abs(actual[i].prominence -
                     prominences.at(static_cast<qsizetype>(i)).toDouble()) <= 1e-12);
  }
}

void TestStratigraphyWebNumeric::pchipGolden() {
  const auto test = namedCase("pchip");
  const auto input = test.value("inputs").toObject();
  const auto actual = paleo::stratigraphy_web::pchipInterpolate(
      array(input.value("x")), array(input.value("y")), array(input.value("query")));
  compareArray(test.value("expected").toObject().value("values"), actual,
               test.value("tolerance").toDouble());
}

void TestStratigraphyWebNumeric::dtwGolden() {
  const auto test = namedCase("dtw_similarity");
  const auto input = test.value("inputs").toObject();
  const auto actual = paleo::stratigraphy_web::dtwSimilarity(
      array(input.value("left")), array(input.value("right")),
      input.value("bandFraction").toDouble());
  QVERIFY(std::abs(actual - test.value("expected").toObject().value("value").toDouble()) <=
          test.value("tolerance").toDouble());
}

void TestStratigraphyWebNumeric::dtwEndGapsPinnedToEndpoints() {
  const double nan = std::numeric_limits<double>::quiet_NaN();
  const std::vector<double> base = {1.0, 2.0, 3.0, 2.0, 1.0};
  const std::vector<double> gappy = {nan, 1.0, 2.0, 3.0, 2.0, 1.0, nan, nan};
  // 参考：端点值显式填充（fillByIndex 同口径）——填充语义正确则逐位一致。
  const std::vector<double> pinned = {1.0, 1.0, 2.0, 3.0, 2.0, 1.0, 1.0, 1.0};
  const double gappySim = paleo::stratigraphy_web::dtwSimilarity(gappy, base, 0.25);
  const double pinnedSim = paleo::stratigraphy_web::dtwSimilarity(pinned, base, 0.25);
  QVERIFY(std::isfinite(gappySim));
  QCOMPARE(gappySim, pinnedSim);
  // 确定性：同一输入重复计算结果一致（越界读会随栈垃圾漂移）。
  QCOMPARE(paleo::stratigraphy_web::dtwSimilarity(gappy, base, 0.25), gappySim);
}

void TestStratigraphyWebNumeric::burgPaceGolden() {
  const auto test = namedCase("burg_pace_reverse");
  const auto input = test.value("inputs").toObject();
  const auto actual = paleo::stratigraphy::burgPace(
      array(input.value("values")), input.value("order").toInt(),
      input.value("direction").toString().toStdString());
  compareArray(test.value("expected").toObject().value("values"), actual,
               test.value("tolerance").toDouble());
}

void TestStratigraphyWebNumeric::paceDirectionGolden() {
  const auto test = namedCase("pace_interval_direction");
  const auto input = test.value("inputs").toObject();
  const auto actual = paleo::stratigraphy_web::paceIntervalDirection(
      array(input.value("depth")), array(input.value("values")),
      input.value("top").toDouble(), input.value("bottom").toDouble());
  const auto expected = test.value("expected").toObject();
  const auto check = [&](const char *key, double value) {
    const auto wanted = expected.value(QLatin1String(key));
    if (wanted.isNull())
      QVERIFY2(std::isnan(value), key);
    else
      QVERIFY2(std::abs(value - wanted.toDouble()) <= test.value("tolerance").toDouble(),
               qPrintable(QStringLiteral("%1 expected %2 actual %3")
                              .arg(QLatin1String(key))
                              .arg(wanted.toDouble(), 0, 'g', 17)
                              .arg(value, 0, 'g', 17)));
  };
  QCOMPARE(actual.direction, expected.value("direction").toInt());
  QCOMPARE(actual.rawPointCount, expected.value("rawPointCount").toInt());
  check("lowerMedian", actual.lowerMedian);
  check("upperMedian", actual.upperMedian);
  check("topMinusBottomDelta", actual.topMinusBottomDelta);
  check("slopeVersusMd", actual.slopeVersusMd);
  check("monotonicDirectionFraction", actual.monotonicDirectionFraction);
  check("noiseMad", actual.noiseMad);
  check("directionSignalToNoise", actual.directionSignalToNoise);
  check("directionStrength", actual.directionStrength);
  check("directionReliability", actual.directionReliability);
  check("rawCoverage", actual.rawCoverage);
  check("maximumRawGapM", actual.maximumRawGapM);
}

void TestStratigraphyWebNumeric::robustZScoreGolden() {
  const auto test = namedCase("robust_zscore");
  const auto input = test.value("inputs").toObject();
  const auto actual = paleo::stratigraphy_web::robustZScore(array(input.value("values")));
  compareArray(test.value("expected").toObject().value("values"), actual,
               test.value("tolerance").toDouble());
}

void TestStratigraphyWebNumeric::needlemanWunschAnalytic() {
  const std::vector<std::vector<double>> scores(2, std::vector<double>(3, 0.9));
  const auto actual = paleo::stratigraphy_web::needlemanWunsch(scores);
  QCOMPARE(actual.skippedLeft.size(), std::size_t(0));
  QCOMPARE(actual.skippedRight.size(), std::size_t(1));
  QCOMPARE(actual.skippedRight.front(), 0);
  QCOMPARE(actual.matches.size(), std::size_t(2));
  QCOMPARE(actual.matches[0].left, 0);
  QCOMPARE(actual.matches[0].right, 1);
  QCOMPARE(actual.matches[1].left, 1);
  QCOMPARE(actual.matches[1].right, 2);
}

void TestStratigraphyWebNumeric::percentileFilterAnalytic() {
  const std::vector<double> values{1, 2, 3, std::numeric_limits<double>::quiet_NaN(), 10, 20, 30};
  const auto actual = paleo::stratigraphy_web::percentileFilterSegmented(values, 1, 50.0);
  QCOMPARE(actual.size(), values.size());
  QVERIFY(std::isnan(actual[3]));
  QVERIFY(std::abs(actual[1] - 2.0) < 1e-12);
  QVERIFY(std::abs(actual[5] - 20.0) < 1e-12);
}

void TestStratigraphyWebNumeric::normalizeGolden() {
  const auto test = namedCase(QStringLiteral("normalize_gr_curve"));
  const auto input = test.value("inputs").toObject();
  const auto decode = [](const QJsonValue &value) {
    std::vector<double> result;
    for (const auto &item : value.toArray()) {
      if (item.isString()) {
        const auto text = item.toString();
        if (text == QLatin1String("nan"))
          result.push_back(std::numeric_limits<double>::quiet_NaN());
        else if (text == QLatin1String("inf"))
          result.push_back(std::numeric_limits<double>::infinity());
        else
          result.push_back(-std::numeric_limits<double>::infinity());
      } else {
        result.push_back(item.toDouble());
      }
    }
    return result;
  };
  const auto normalized = paleo::stratigraphy_web::normalizeLogCurve(
      decode(input.value("depth")), decode(input.value("values")),
      input.value("validLower").toDouble(), input.value("validUpper").toDouble(),
      input.value("maxPoints").toInt());
  const auto expected = test.value("expected").toObject();
  const auto expectedDepth = array(expected.value("depth"));
  const auto expectedValues = array(expected.value("values"));
  QCOMPARE(normalized.originalSampleCount, expected.value("originalSampleCount").toInt());
  QCOMPARE(normalized.depth.size(), expectedDepth.size());
  QCOMPARE(normalized.values.size(), expectedValues.size());
  for (std::size_t i = 0; i < expectedDepth.size(); ++i) {
    QVERIFY(std::abs(normalized.depth[i] - expectedDepth[i]) <= test.value("tolerance").toDouble());
    QVERIFY(std::abs(normalized.values[i] - expectedValues[i]) <= test.value("tolerance").toDouble());
  }
}

void TestStratigraphyWebNumeric::normalizeDecimateGolden() {
  const auto test = namedCase(QStringLiteral("normalize_decimate"));
  const auto input = test.value("inputs").toObject();
  const auto normalized = paleo::stratigraphy_web::normalizeLogCurve(
      array(input.value("depth")), array(input.value("gr")),
      input.value("validLower").toDouble(), input.value("validUpper").toDouble(),
      input.value("maxPoints").toInt());
  const auto expected = test.value("expected").toObject();
  const auto expectedDepth = array(expected.value("depth"));
  const auto expectedValues = array(expected.value("values"));
  QCOMPARE(normalized.originalSampleCount, expected.value("originalSampleCount").toInt());
  QCOMPARE(normalized.depth.size(), expectedDepth.size());
  QCOMPARE(normalized.values.size(), expectedValues.size());
  for (std::size_t i = 0; i < expectedDepth.size(); ++i) {
    QVERIFY(std::abs(normalized.depth[i] - expectedDepth[i]) <= test.value("tolerance").toDouble());
    QVERIFY(std::abs(normalized.values[i] - expectedValues[i]) <= test.value("tolerance").toDouble());
  }
}

void TestStratigraphyWebNumeric::invalidInputsAreExplicit() {
  const std::vector<double> tooShort{0, 1, 2};
  const auto sampled = paleo::stratigraphy_web::sampleOnGrid(
      tooShort, tooShort, std::vector<double>{0, 1, 2}, 5.0);
  for (double value : sampled)
    QVERIFY(std::isnan(value));
  QVERIFY(std::isnan(paleo::stratigraphy_web::dtwSimilarity({}, {}, 0.2)));
  QVERIFY(paleo::stratigraphy_web::findPeaks({}, 1, 0.0).empty());
}

PALEO_QTEST_GUILESS_MAIN(TestStratigraphyWebNumeric)
#include "tst_stratigraphy_web_numeric.moc"

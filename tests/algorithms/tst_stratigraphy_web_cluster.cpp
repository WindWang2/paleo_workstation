// 层：测试壳
#include <QtTest/QtTest>
#include "../support/paleo_qtest_batch.h"

#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

#include "algorithms/stratigraphy/clustering.h"

#include <cmath>
#include <limits>
#include <stdexcept>

namespace {

QJsonObject loadGolden() {
  QFile file(QStringLiteral(PALEO_STRATIGRAPHY_WEB_GOLDEN_DIR "/numeric_golden.json"));
  if (!file.open(QIODevice::ReadOnly))
    qFatal("Cannot open stratigraphy Web golden: %s", qPrintable(file.errorString()));
  return QJsonDocument::fromJson(file.readAll()).object();
}

QJsonObject namedCase(const QString &name) {
  for (const auto &value : loadGolden().value("cases").toArray()) {
    const auto object = value.toObject();
    if (object.value("name").toString() == name)
      return object;
  }
  qFatal("Missing golden case %s", qPrintable(name));
  return {};
}

std::vector<double> array(const QJsonValue &value) {
  std::vector<double> result;
  for (const auto &item : value.toArray())
    result.push_back(item.isNull() ? std::numeric_limits<double>::quiet_NaN()
                                   : item.toDouble());
  return result;
}

std::vector<std::vector<double>> matrix(const QJsonValue &value) {
  std::vector<std::vector<double>> result;
  for (const auto &row : value.toArray())
    result.push_back(array(row));
  return result;
}

} // namespace

class TestStratigraphyWebCluster : public QObject {
  Q_OBJECT
private slots:
  void profilePreservesGaps();
  void manualDistanceGolden();
  void shapeDistanceAnalytic();
  void pairMatrixMissingEvidence();
  void clusterAverageGolden();
  void clusterCountGolden();
  void diagnosticsGolden();
  void invalidMatrixRejected();
};

void TestStratigraphyWebCluster::profilePreservesGaps() {
  std::vector<double> depth;
  std::vector<double> values;
  for (int i = 0; i < 100; ++i) {
    if (i >= 45 && i < 55)
      continue;
    depth.push_back(static_cast<double>(i));
    values.push_back(std::sin(static_cast<double>(i) / 10.0));
  }
  const auto result = paleo::stratigraphy_web::profile(depth, values, 0.0, 100.0, 20);
  QVERIFY(result.has_value());
  QCOMPARE(result->size(), std::size_t(20));
  QVERIFY(std::isnan((*result)[9]));
}

void TestStratigraphyWebCluster::manualDistanceGolden() {
  const auto test = namedCase("manual_distance");
  const auto input = test.value("inputs").toObject();
  const auto read = [](const QJsonObject &object) {
    paleo::stratigraphy_web::ManualSequence sequence;
    sequence.formationThicknessM = object.value("formation_thickness_m").toDouble();
    for (const auto &value : object.value("sequence").toArray()) {
      const auto row = value.toObject();
      sequence.sequence.push_back({row.value("relative_thickness").toDouble(),
                                   row.value("thickness_m").toDouble(),
                                   row.value("top_rel").toDouble(),
                                   row.value("sign").toInt()});
    }
    return sequence;
  };
  const auto actual = paleo::stratigraphy_web::manualDistance(
      read(input.value("left").toObject()), read(input.value("right").toObject()));
  QVERIFY(actual.has_value());
  QVERIFY(std::abs(*actual - test.value("expected").toObject().value("value").toDouble()) <=
          test.value("tolerance").toDouble());
}

void TestStratigraphyWebCluster::shapeDistanceAnalytic() {
  const auto actual = paleo::stratigraphy_web::shapeDistance({0, 1, 2}, {0, 1, 4});
  QVERIFY(actual.has_value());
  const double direct = 2.0 / 3.0;
  const double derivative = 1.0;
  QVERIFY(std::abs(*actual - (0.8 * direct + 0.2 * derivative)) <= 1e-12);
}

void TestStratigraphyWebCluster::pairMatrixMissingEvidence() {
  std::vector<paleo::stratigraphy_web::WellEvidence> wells(2);
  wells[0].gr = std::vector<double>{0, 1, 2};
  paleo::stratigraphy_web::ManualSequence manual;
  manual.formationThicknessM = 10.0;
  manual.sequence = {{1.0, 10.0, 0.0, 1}};
  wells[1].manual = manual;
  const auto result = paleo::stratigraphy_web::pairMatrix(wells, paleo::stratigraphy_web::ClusterMethod::Hybrid);
  QCOMPARE(result.missingPairCount, 1);
  QCOMPARE(result.partialEvidencePairCount, 1);
  QCOMPARE(result.pairCount, 1);
  QCOMPARE(result.distances[0][1], 3.0);
}

void TestStratigraphyWebCluster::clusterAverageGolden() {
  const auto test = namedCase("cluster_average");
  const auto input = test.value("inputs").toObject();
  const auto actual = paleo::stratigraphy_web::cluster(
      matrix(input.value("matrix")), input.value("count").toInt(),
      input.value("sensitivity").toDouble());
  const auto expected = test.value("expected").toObject().value("labels").toArray();
  QCOMPARE(actual.size(), static_cast<std::size_t>(expected.size()));
  for (std::size_t i = 0; i < actual.size(); ++i)
    QCOMPARE(actual[i], expected.at(static_cast<qsizetype>(i)).toInt());
}

void TestStratigraphyWebCluster::clusterCountGolden() {
  const auto test = namedCase("cluster_count");
  const auto input = test.value("inputs").toObject();
  const auto actual = paleo::stratigraphy_web::cluster(
      matrix(input.value("matrix")), input.value("count").toInt(),
      input.value("sensitivity").toDouble());
  const auto expected = test.value("expected").toObject().value("labels").toArray();
  QCOMPARE(actual.size(), static_cast<std::size_t>(expected.size()));
  for (std::size_t i = 0; i < actual.size(); ++i)
    QCOMPARE(actual[i], expected.at(static_cast<qsizetype>(i)).toInt());
}

void TestStratigraphyWebCluster::diagnosticsGolden() {
  std::vector<std::vector<double>> distances(6, std::vector<double>(6, 2.0));
  for (int i = 0; i < 6; ++i)
    distances[static_cast<std::size_t>(i)][static_cast<std::size_t>(i)] = 0.0;
  for (int i = 0; i < 3; ++i)
    for (int j = 0; j < 3; ++j)
      distances[static_cast<std::size_t>(i)][static_cast<std::size_t>(j)] = 0.0;
  for (int i = 3; i < 6; ++i)
    for (int j = 3; j < 6; ++j)
      distances[static_cast<std::size_t>(i)][static_cast<std::size_t>(j)] = 0.0;
  const auto labels = paleo::stratigraphy_web::cluster(distances);
  const auto result = paleo::stratigraphy_web::diagnostics(distances, labels);
  QCOMPARE(result.clusterSizes, std::vector<int>({3, 3}));
  QVERIFY(result.silhouette.has_value());
  QVERIFY(std::abs(*result.silhouette - 1.0) <= 1e-12);
  QCOMPARE(result.singletons, 0);
  QVERIFY(result.leaveOneWellOutAri.has_value());
  QVERIFY(std::abs(*result.leaveOneWellOutAri - 1.0) <= 1e-12);
}

void TestStratigraphyWebCluster::invalidMatrixRejected() {
  const auto rejects = [](const std::function<void()> &action) {
    bool threw = false;
    try {
      action();
    } catch (const std::invalid_argument &) {
      threw = true;
    }
    QVERIFY(threw);
  };
  rejects([] { paleo::stratigraphy_web::cluster({{0, 1}, {2, 0}}); });
  rejects([] { paleo::stratigraphy_web::cluster({{0, 1}}); });
}

PALEO_QTEST_GUILESS_MAIN(TestStratigraphyWebCluster)
#include "tst_stratigraphy_web_cluster.moc"

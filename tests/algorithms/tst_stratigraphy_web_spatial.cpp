// 层：测试壳
#include <QtTest/QtTest>
#include "../support/paleo_qtest_batch.h"

#include "algorithms/stratigraphy/spatial_partition.h"

#include <cmath>
#include <stdexcept>

class TestStratigraphyWebSpatial : public QObject {
  Q_OBJECT
private slots:
  void preservesHoleAndControlLabels();
  void invalidInputsRejected();
};

void TestStratigraphyWebSpatial::preservesHoleAndControlLabels() {
  paleo::stratigraphy_web::Polygon polygon;
  polygon.exterior.points = {{0, 0}, {10, 0}, {10, 10}, {0, 10}, {0, 0}};
  polygon.holes.push_back({{{4, 4}, {6, 4}, {6, 6}, {4, 6}, {4, 4}}});
  const std::vector<paleo::stratigraphy_web::PartitionWell> wells{{1, 1}, {9, 9}, {9, 1}};
  const std::vector<int> labels{0, 1, 1};
  const std::vector<std::vector<double>> matrix{{0, 2, 2}, {2, 0, .1}, {2, .1, 0}};
  const auto result = paleo::stratigraphy_web::spatialCells(polygon, wells, labels, matrix, 10);
  QVERIFY(!result.cells.empty());
  double area = 0.0;
  for (const auto &cell : result.cells)
    area += cell.geometry.area;
  QVERIFY(std::abs(area - 96.0) <= 1e-8);
  QCOMPARE(result.regions.size(), std::size_t(2));
  QCOMPARE(result.medoids, std::vector<int>({0, 1}));
  QCOMPARE(result.cells.front().cluster, 0);
  QVERIFY(result.extrapolatedAreaRatio >= 0.0);
}

void TestStratigraphyWebSpatial::invalidInputsRejected() {
  paleo::stratigraphy_web::Polygon polygon;
  polygon.exterior.points = {{0, 0}, {1, 0}, {1, 1}, {0, 1}, {0, 0}};
  bool threw = false;
  try {
    paleo::stratigraphy_web::spatialCells(polygon, {{0, 0}}, {0, 1}, {{0}}, 2);
  } catch (const std::invalid_argument &) {
    threw = true;
  }
  QVERIFY(threw);
}

PALEO_QTEST_GUILESS_MAIN(TestStratigraphyWebSpatial)
#include "tst_stratigraphy_web_spatial.moc"

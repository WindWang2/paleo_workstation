// 层：测试壳
#include <QtTest/QtTest>

#include <paleo_stratigraphy/core.h>

#include "workflow/stratigraphywebadapter.h"
#include "workflow/stratigraphywebadapter_internal.h"

#include <cmath>

namespace {

paleo::data::WellInterpretation well(long long id, double offset = 0.0) {
  paleo::data::WellInterpretation result;
  result.wellId = id;
  result.name = QStringLiteral("W%1").arg(id).toStdString();
  result.input.wellId = id;
  result.input.well.wellName = result.name;
  auto &log = result.input.log;
  log.id = "GR";
  log.name = "GR";
  log.kind = "GR";
  log.unit = "API";
  for (int i = 0; i <= 300; ++i) {
    log.axis.push_back(static_cast<double>(i));
    log.values.push_back(50.0 + 10.0 * std::sin((i + offset) / 10.0));
  }
  auto add = [&](const std::string &name, double depth) {
    paleo::data::InterpretationBoundary boundary;
    boundary.id = name;
    boundary.name = name;
    boundary.role = name;
    boundary.md = boundary.originalMd = depth;
    boundary.source = "manual";
    boundary.status = "confirmed";
    boundary.locked = true;
    result.boundaries.push_back(std::move(boundary));
  };
  add("T70", 100.0);
  add("T72", 200.0);
  for (int i = 0; i < 2; ++i) {
    paleo::data::InterpretationCycle cycle;
    cycle.id = "c" + std::to_string(i);
    cycle.name = cycle.id;
    cycle.segmentId = "E12";
    cycle.level = 4;
    cycle.direction = i == 0 ? 1 : -1;
    cycle.topBoundaryId = i == 0 ? "T70" : "m";
    cycle.bottomBoundaryId = i == 0 ? "m" : "T72";
    cycle.source = "manual";
    cycle.status = "confirmed";
    result.cycles.push_back(std::move(cycle));
  }
  paleo::data::InterpretationBoundary middle;
  middle.id = "m";
  middle.name = "m";
  middle.role = "cycle";
  middle.md = middle.originalMd = 150.0;
  middle.source = "manual";
  middle.status = "confirmed";
  middle.locked = true;
  result.boundaries.push_back(std::move(middle));
  return result;
}

} // namespace

class TestStratigraphyWebAdapter : public QObject {
  Q_OBJECT
private slots:
  void collectsEvidenceAndReference();
  void appliesClusteringAndSequence();
};

void TestStratigraphyWebAdapter::collectsEvidenceAndReference() {
  paleo::data::InterpretationDocument document;
  document.wells = {well(1), well(2, 2.0)};
  const auto evidence = paleo::stratigraphy_web::collectWellEvidence(document, {1, 2});
  QCOMPARE(evidence.size(), std::size_t(2));
  QVERIFY(evidence[0].gr.has_value());
  QVERIFY(evidence[0].manual.has_value());
  const auto reference = paleo::stratigraphy_web::makeReferenceWell(document.wells.front());
  QVERIFY(reference.has_value());
  QCOMPARE(reference->cycles.size(), std::size_t(2));
  const auto input = paleo::stratigraphy_web::makeSequenceInput(document.wells[1], document.wells.front());
  QVERIFY(input.has_value());
  QCOMPARE(input->topMd, 100.0);
  QCOMPARE(input->bottomMd, 200.0);
}

void TestStratigraphyWebAdapter::appliesClusteringAndSequence() {
  try {
  paleo::data::InterpretationDocument document;
  document.name = "test";
  document.wells = {well(1), well(2, 2.0)};
  const auto clustering = paleo::stratigraphy_web::computeClustering(document, {1, 2},
      paleo::stratigraphy_web::ClusterMethod::Hybrid, 2, 55, "run1");
  QVERIFY(clustering.contains("distanceMatrix"));
  QCOMPARE(document.clusterings.size(), std::size_t(1));
  QVERIFY(!document.activeClusteringId.empty());

  const auto sequence = paleo::stratigraphy_web::computeSequence(document, {1, 2}, 1, "run1");
  QVERIFY(sequence.contains("wells"));
  const auto crosswell = paleo::stratigraphy_web::computeCrosswell(document, {1, 2}, "run1");
  QVERIFY(crosswell.contains("matches"));
  QVERIFY(crosswell.contains("conflicts"));
  const auto issues = paleo::stratigraphy::validateInterpretation(document.wells[1]);
  QVERIFY2(issues.empty(), issues.empty() ? "" : issues.front().c_str());
  } catch (const std::exception &error) {
    QFAIL(qPrintable(QStringLiteral("exception: %1").arg(QString::fromUtf8(error.what()))));
  }
}

QTEST_GUILESS_MAIN(TestStratigraphyWebAdapter)
#include "tst_stratigraphy_web_adapter.moc"

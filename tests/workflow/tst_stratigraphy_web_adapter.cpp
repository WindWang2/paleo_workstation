// 层：测试壳
#include <QtTest/QtTest>

#include <paleo_stratigraphy/core.h>

#include "../../src/workflow/stratigraphywebadapter.h"
#include "../../src/workflow/stratigraphywebadapter_internal.h"
#include "../../src/workflow/stratigraphysectionlinks.h"
#include "../../src/services/stratigraphyediting.h"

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
  void resolvesPersistentSectionLinks();
  void manualLinkAuthoringRoundtrip();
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

void TestStratigraphyWebAdapter::manualLinkAuthoringRoundtrip() {
  paleo::data::InterpretationDocument document;
  document.wells = {well(1), well(2, 2.0)};

  // Object-snapped endpoint + free-depth endpoint.
  paleo::stratigraphy_edit::LinkEndpointSpec left;
  left.wellId = 1;
  left.objectId = "m";
  paleo::stratigraphy_edit::LinkEndpointSpec right;
  right.wellId = 2;
  right.depth = 148.5;
  const std::string id = paleo::stratigraphy_edit::addManualLink(document, left, right);
  QVERIFY(!id.empty());
  QCOMPARE(document.links.size(), std::size_t(1));
  const auto &created = document.links.front();
  QCOMPARE(created.source, std::string("manual"));
  QCOMPARE(created.status, std::string("confirmed")); // user intent is born confirmed
  QCOMPARE(created.left.type, std::string("boundaries"));
  QCOMPARE(created.left.objectId, std::string("m"));
  QCOMPARE(created.right.type, std::string("depth"));
  QCOMPARE(created.right.depth, 148.5);

  // Duplicate authoring returns the same link instead of stacking.
  QCOMPARE(paleo::stratigraphy_edit::addManualLink(document, left, right), id);
  QCOMPARE(document.links.size(), std::size_t(1));
  // Reverse orientation is also a duplicate.
  paleo::stratigraphy_edit::LinkEndpointSpec rleft;
  rleft.wellId = 2;
  rleft.depth = 148.5;
  paleo::stratigraphy_edit::LinkEndpointSpec rright;
  rright.wellId = 1;
  rright.objectId = "m";
  QCOMPARE(paleo::stratigraphy_edit::addManualLink(document, rleft, rright), id);
  QCOMPARE(document.links.size(), std::size_t(1));

  // Bend clamping and clearing.
  paleo::stratigraphy_edit::setLinkControlOffset(document, id, 5.0);
  QCOMPARE(document.links.front().controlOffset, 1.0);
  paleo::stratigraphy_edit::setLinkControlOffset(document, id, -0.25);
  QCOMPARE(document.links.front().controlOffset, -0.25);

  // Same-well and missing-object validation.
  paleo::stratigraphy_edit::LinkEndpointSpec bad = left;
  bad.wellId = 1;
  QVERIFY_EXCEPTION_THROWN(
      paleo::stratigraphy_edit::addManualLink(document, left, bad), std::runtime_error);
  paleo::stratigraphy_edit::LinkEndpointSpec ghost;
  ghost.wellId = 2;
  ghost.objectId = "no-such-boundary";
  QVERIFY_EXCEPTION_THROWN(
      paleo::stratigraphy_edit::addManualLink(document, left, ghost), std::runtime_error);

  // Removal.
  paleo::stratigraphy_edit::removeLink(document, id);
  QVERIFY(document.links.empty());
  QVERIFY_EXCEPTION_THROWN(paleo::stratigraphy_edit::removeLink(document, id),
                           std::runtime_error);
}

void TestStratigraphyWebAdapter::resolvesPersistentSectionLinks() {
  paleo::data::InterpretationDocument document;
  document.wells = {well(1), well(2, 2.0)};

  // cycles endpoint: resolves to the cycle's top boundary depth.
  paleo::data::InterpretationLink cycleLink;
  cycleLink.id = "weblink-c0-c0";
  cycleLink.left.wellId = 1;
  cycleLink.left.type = "cycles";
  cycleLink.left.objectId = "c0";
  cycleLink.right.wellId = 2;
  cycleLink.right.type = "cycles";
  cycleLink.right.objectId = "c0";
  cycleLink.status = "confirmed";
  cycleLink.source = "algorithm";
  cycleLink.score = 0.8;
  document.links.push_back(cycleLink);

  // free-depth manual endpoint with a routing bend.
  paleo::data::InterpretationLink manualLink;
  manualLink.id = "manual-1";
  manualLink.left.wellId = 1;
  manualLink.left.type = "depth";
  manualLink.left.depth = 150.0;
  manualLink.right.wellId = 2;
  manualLink.right.type = "boundaries";
  manualLink.right.objectId = "m";
  manualLink.status = "confirmed";
  manualLink.source = "manual";
  manualLink.controlOffset = 0.3;
  document.links.push_back(manualLink);

  // dangling endpoint: object id does not exist anymore.
  paleo::data::InterpretationLink danglingLink;
  danglingLink.id = "gone-1";
  danglingLink.left.wellId = 1;
  danglingLink.left.type = "cycles";
  danglingLink.left.objectId = "deleted-cycle";
  danglingLink.right.wellId = 2;
  danglingLink.right.type = "cycles";
  danglingLink.right.objectId = "c1";
  danglingLink.status = "review";
  danglingLink.source = "algorithm";
  document.links.push_back(danglingLink);

  const auto resolved = paleo::stratigraphy_web::resolveSectionLinks(document, 1, 2);
  QCOMPARE(resolved.size(), std::size_t(3));

  // Sorted by leftMd: c0 top = 100 first, manual 150 second, dangling last
  // (its left endpoint is unresolvable → NaN sorts behind by construction of
  // the comparator on finite values; only relative order of the first two is
  // asserted strictly).
  const auto &first = resolved.front();
  QCOMPARE(first.linkId, QStringLiteral("weblink-c0-c0"));
  QCOMPARE(first.leftMd, 100.0);   // cycle c0 top boundary T70 at 100
  QCOMPARE(first.rightMd, 100.0);
  QCOMPARE(first.leftBottomMd, 150.0);
  QCOMPARE(first.rightBottomMd, 150.0);
  QCOMPARE(first.direction, 1);
  QCOMPARE(first.status, QStringLiteral("confirmed"));
  QCOMPARE(first.source, QStringLiteral("algorithm"));
  QVERIFY(!first.dangling);
  QVERIFY(!first.conflict);

  bool sawManual = false;
  bool sawDangling = false;
  for (const auto &row : resolved) {
    if (row.linkId == QLatin1String("manual-1")) {
      sawManual = true;
      QCOMPARE(row.leftMd, 150.0);   // free depth verbatim
      QCOMPARE(row.rightMd, 150.0);  // boundary object "m" at 150
      QCOMPARE(row.controlOffset, 0.3);
      QCOMPARE(row.source, QStringLiteral("manual"));
      QVERIFY(!row.dangling);
    }
    if (row.linkId == QLatin1String("gone-1")) {
      sawDangling = true;
      QVERIFY(row.dangling);
      QVERIFY(!std::isfinite(row.leftMd));
      QCOMPARE(row.rightMd, 150.0);  // cycle c1 top boundary "m" at 150
    }
  }
  QVERIFY(sawManual);
  QVERIFY(sawDangling);

  // Reverse orientation resolves with endpoints swapped into display order.
  const auto reversed = paleo::stratigraphy_web::resolveSectionLinks(document, 2, 1);
  QCOMPARE(reversed.size(), std::size_t(3));
  QCOMPARE(reversed.front().linkId, QStringLiteral("weblink-c0-c0"));
  QCOMPARE(reversed.front().leftMd, 100.0);

  // Unrelated well pairs resolve empty.
  QVERIFY(paleo::stratigraphy_web::resolveSectionLinks(document, 1, 99).empty());
}

#include "../support/paleo_qtest_batch.h"
PALEO_QTEST_GUILESS_MAIN(TestStratigraphyWebAdapter)
#include "tst_stratigraphy_web_adapter.moc"

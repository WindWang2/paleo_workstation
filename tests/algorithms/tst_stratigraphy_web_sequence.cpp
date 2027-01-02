// 层：测试壳
#include <QtTest/QtTest>
#include "../support/paleo_qtest_batch.h"

#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

#include "algorithms/stratigraphy/sequence_engine.h"
#include "algorithms/stratigraphy/sequence_internal.h"
#include "algorithms/stratigraphy/sequence_orchestration.h"
#include "algorithms/stratigraphy/sequence_refinement.h"
#include "algorithms/stratigraphy/wavelet.h"

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace {

QJsonObject goldenCase(const char *name) {
  QFile file(QStringLiteral(PALEO_STRATIGRAPHY_WEB_GOLDEN_DIR "/numeric_golden.json"));
  if (!file.open(QIODevice::ReadOnly))
    qFatal("Cannot open stratigraphy Web golden");
  const auto root = QJsonDocument::fromJson(file.readAll()).object();
  for (const auto &value : root.value("cases").toArray()) {
    const auto object = value.toObject();
    if (object.value("name").toString() == QLatin1String(name))
      return object;
  }
  qFatal("Missing stratigraphy Web golden case %s", name);
  return {};
}

QJsonObject sequenceGolden() {
  return goldenCase("internal_sequence_default");
}

std::vector<double> array(const QJsonValue &value) {
  std::vector<double> result;
  for (const auto &item : value.toArray())
    result.push_back(item.toDouble());
  return result;
}

} // namespace

class TestStratigraphyWebSequence : public QObject {
  Q_OBJECT
private slots:
  void defaultGolden();
  void pathHypothesesGolden();
  void refineGolden();
  void waveletGolden();
  void anchoredGolden();
  void observedLimitKeepsTerminal();
  void beamDropsStalePathsOnEarlyStop();
  void invalidInputsRejected();
};

void TestStratigraphyWebSequence::defaultGolden() {
  const auto test = sequenceGolden();
  const auto input = test.value("inputs").toObject();
  paleo::stratigraphy_web::SequenceInput request;
  request.target.depth = array(input.value("targetDepth"));
  request.target.channels["GR"] = array(input.value("targetValues"));
  request.reference.curve.depth = array(input.value("referenceDepth"));
  request.reference.curve.channels["GR"] = array(input.value("referenceValues"));
  request.reference.formationTop = 200.0;
  request.reference.formationBottom = 800.0;
  for (const auto &value : input.value("cycles").toArray()) {
    const auto cycle = value.toObject();
    request.reference.cycles.push_back({cycle.value("sequenceId").toString().toStdString(),
                                        cycle.value("top").toDouble(),
                                        cycle.value("bottom").toDouble(),
                                        cycle.value("sign").toInt()});
  }
  request.topMd = input.value("top").toDouble();
  request.bottomMd = input.value("bottom").toDouble();
  const auto actual = paleo::stratigraphy_web::predictInternalSequence(request);
  const auto expected = test.value("expected").toObject();
  const auto boundaries = expected.value("boundaries").toArray();
  QCOMPARE(actual.boundaries.size(), static_cast<std::size_t>(boundaries.size()));
  for (std::size_t i = 0; i < boundaries.size(); ++i)
    QVERIFY(std::abs(actual.boundaries[i].depth - boundaries.at(static_cast<qsizetype>(i)).toDouble()) <=
            test.value("tolerance").toDouble());
  const auto ids = expected.value("sequenceIds").toArray();
  QCOMPARE(actual.sequences.size(), static_cast<std::size_t>(ids.size()));
  for (std::size_t i = 0; i < ids.size(); ++i)
    QCOMPARE(actual.sequences[i].sequenceId, ids.at(static_cast<qsizetype>(i)).toString());
  QVERIFY(std::abs(actual.confidence - expected.value("confidence").toDouble()) <= 1e-8);
  QCOMPARE(actual.method, expected.value("method").toString());
}

void TestStratigraphyWebSequence::pathHypothesesGolden() {
  const auto test = sequenceGolden();
  const auto input = test.value("inputs").toObject();
  paleo::stratigraphy_web::SequenceInput request;
  request.target.depth = array(input.value("targetDepth"));
  request.target.channels["GR"] = array(input.value("targetValues"));
  request.reference.curve.depth = array(input.value("referenceDepth"));
  request.reference.curve.channels["GR"] = array(input.value("referenceValues"));
  request.reference.formationTop = 200.0;
  request.reference.formationBottom = 800.0;
  for (const auto &value : input.value("cycles").toArray()) {
    const auto cycle = value.toObject();
    request.reference.cycles.push_back({cycle.value("sequenceId").toString().toStdString(),
                                        cycle.value("top").toDouble(),
                                        cycle.value("bottom").toDouble(),
                                        cycle.value("sign").toInt()});
  }
  request.topMd = input.value("top").toDouble();
  request.bottomMd = input.value("bottom").toDouble();
  const auto actual = paleo::stratigraphy_web::predictInternalSequence(request);
  const auto expected = test.value("expected").toObject();
  QCOMPARE(actual.censoringActive, expected.value("censoringActive").toBool());
  const auto hypotheses = expected.value("pathHypotheses").toArray();
  QCOMPARE(actual.pathHypotheses.size(), static_cast<std::size_t>(hypotheses.size()));
  for (std::size_t i = 0; i < hypotheses.size(); ++i) {
    const auto hypothesis = hypotheses.at(static_cast<qsizetype>(i)).toObject();
    const auto depths = array(hypothesis.value("depthsMd"));
    QCOMPARE(actual.pathHypotheses[i].depths.size(), depths.size());
    for (std::size_t j = 0; j < depths.size(); ++j)
      QVERIFY(std::abs(actual.pathHypotheses[i].depths[j] - depths[j]) <= 1e-6);
    QVERIFY(std::abs(actual.pathHypotheses[i].finalScore - hypothesis.value("finalScore").toDouble()) <= 1e-6);
  }
}

void TestStratigraphyWebSequence::refineGolden() {
  const auto test = goldenCase("internal_sequence_refine");
  const auto input = test.value("inputs").toObject();
  paleo::stratigraphy_web::SequencePrediction prediction;
  const auto baseline = array(input.value("baseline"));
  for (double depth : baseline) {
    paleo::stratigraphy_web::BoundaryPrediction boundary;
    boundary.depth = depth;
    prediction.boundaries.push_back(boundary);
  }
  prediction.censoringActive = input.value("censoringActive").toBool();
  for (const auto &value : input.value("pathHypotheses").toArray()) {
    const auto hypothesis = value.toObject();
    paleo::stratigraphy_web::SequencePathHypothesis row;
    row.depths = array(hypothesis.value("depthsMd"));
    row.finalScore = hypothesis.value("finalScore").toDouble();
    prediction.pathHypotheses.push_back(std::move(row));
  }
  paleo::stratigraphy_web::CurveSeries target;
  target.depth = array(input.value("targetDepth"));
  target.channels["GR"] = array(input.value("targetValues"));
  const auto refined = paleo::stratigraphy_web::refineSequencePath(prediction, target,
      input.value("waveletWeight").toDouble());
  const auto expected = test.value("expected").toObject();
  const auto depths = array(expected.value("depths"));
  QCOMPARE(refined.depths.size(), depths.size());
  for (std::size_t i = 0; i < depths.size(); ++i)
    QVERIFY(std::abs(refined.depths[i] - depths[i]) <= test.value("tolerance").toDouble());
  QCOMPARE(refined.changed, expected.value("changed").toBool());
  QCOMPARE(refined.pathCount, expected.value("pathCount").toInt());
  QCOMPARE(QString::fromStdString(refined.selected), expected.value("selected").toString());
}

void TestStratigraphyWebSequence::waveletGolden() {
  const auto test = goldenCase("wavelet_multiscale");
  const auto input = test.value("inputs").toObject();
  const auto evidence = paleo::stratigraphy_web::multiscaleWaveletEvidence(
      array(input.value("depth")), array(input.value("gr")),
      input.value("top").toDouble(), input.value("bottom").toDouble());
  const auto expected = test.value("expected").toObject();
  const auto depth = array(expected.value("depth"));
  const auto feature = array(expected.value("feature"));
  const auto valid = expected.value("validScaleCount").toArray();
  QCOMPARE(evidence.depth.size(), depth.size());
  QCOMPARE(evidence.feature.size(), feature.size());
  for (std::size_t i = 0; i < feature.size(); ++i) {
    QVERIFY(std::abs(evidence.depth[i] - depth[i]) <= 1e-9);
    QVERIFY(std::abs(evidence.feature[i] - feature[i]) <= test.value("tolerance").toDouble());
    QCOMPARE(evidence.validScaleCount[i], valid.at(static_cast<qsizetype>(i)).toInt());
  }
  const auto qc = expected.value("qc").toObject();
  QCOMPARE(evidence.contiguousRuns, qc.value("contiguousRuns").toInt());
  QCOMPARE(evidence.validTwoScaleSamples, qc.value("validTwoScaleSamples").toInt());
  QCOMPARE(evidence.totalSamples, qc.value("totalSamples").toInt());
  QCOMPARE(evidence.finiteRawSamples, qc.value("finiteRawSamples").toInt());
}

void TestStratigraphyWebSequence::anchoredGolden() {
  const auto test = goldenCase("internal_sequence_anchored");
  const auto input = test.value("inputs").toObject();
  paleo::stratigraphy_web::CurveSeries target;
  target.depth = array(input.value("targetDepth"));
  target.channels["GR"] = array(input.value("targetValues"));
  paleo::stratigraphy_web::ReferenceWell reference;
  reference.curve.depth = array(input.value("referenceDepth"));
  reference.curve.channels["GR"] = array(input.value("referenceValues"));
  reference.formationTop = input.value("formationTop").toDouble();
  reference.formationBottom = input.value("formationBottom").toDouble();
  for (const auto &value : input.value("cycles").toArray()) {
    const auto cycle = value.toObject();
    reference.cycles.push_back({cycle.value("sequenceId").toString().toStdString(),
                                cycle.value("top").toDouble(),
                                cycle.value("bottom").toDouble(),
                                cycle.value("sign").toInt()});
  }
  std::vector<paleo::stratigraphy_web::SequenceAnchor> anchors;
  for (const auto &value : input.value("anchors").toArray()) {
    const auto row = value.toObject();
    anchors.push_back({row.value("templateIndex").toInt(), row.value("depth").toDouble()});
  }
  const auto orchestrated = paleo::stratigraphy_web::predictAnchoredSegments(
      target, reference, anchors, input.value("bottomIsObservedLimit").toBool(),
      paleo::stratigraphy_web::SequenceConfig{}, input.value("waveletWeight").toDouble());
  const auto expected = test.value("expected").toObject();
  const auto depths = array(expected.value("depths"));
  QCOMPARE(orchestrated.depths.size(), depths.size());
  for (std::size_t i = 0; i < depths.size(); ++i)
    QVERIFY(std::abs(orchestrated.depths[i] - depths[i]) <= test.value("tolerance").toDouble());
  const auto signs = expected.value("signs").toArray();
  QCOMPARE(orchestrated.signs.size(), static_cast<std::size_t>(signs.size()));
  for (std::size_t i = 0; i < signs.size(); ++i)
    QCOMPARE(orchestrated.signs[i], signs.at(static_cast<qsizetype>(i)).toInt());
  const auto segments = expected.value("segments").toArray();
  QCOMPARE(orchestrated.segments.size(), static_cast<std::size_t>(segments.size()));
  for (std::size_t i = 0; i < segments.size(); ++i) {
    const auto row = segments.at(static_cast<qsizetype>(i)).toObject();
    QVERIFY(std::abs(orchestrated.segments[i].top - row.value("top").toDouble()) <= 1e-9);
    QVERIFY(std::abs(orchestrated.segments[i].bottom - row.value("bottom").toDouble()) <= 1e-9);
    QCOMPARE(orchestrated.segments[i].referenceCycles, row.value("referenceCycles").toInt());
    const auto segmentDepths = array(row.value("depths"));
    QCOMPARE(orchestrated.segments[i].refinement.depths.size(), segmentDepths.size());
    for (std::size_t j = 0; j < segmentDepths.size(); ++j)
      QVERIFY(std::abs(orchestrated.segments[i].refinement.depths[j] - segmentDepths[j]) <=
              test.value("tolerance").toDouble());
  }
}

void TestStratigraphyWebSequence::observedLimitKeepsTerminal() {
  const auto test = sequenceGolden();
  const auto input = test.value("inputs").toObject();
  paleo::stratigraphy_web::SequenceInput request;
  request.target.depth = array(input.value("targetDepth"));
  request.target.channels["GR"] = array(input.value("targetValues"));
  request.reference.curve.depth = array(input.value("referenceDepth"));
  request.reference.curve.channels["GR"] = array(input.value("referenceValues"));
  request.reference.formationTop = 200.0;
  request.reference.formationBottom = 800.0;
  for (const auto &value : input.value("cycles").toArray()) {
    const auto cycle = value.toObject();
    request.reference.cycles.push_back({cycle.value("sequenceId").toString().toStdString(),
                                        cycle.value("top").toDouble(),
                                        cycle.value("bottom").toDouble(),
                                        cycle.value("sign").toInt()});
  }
  request.topMd = 270.0;
  request.bottomMd = 800.0;
  request.bottomIsObservedLimit = true;
  request.target.depth.erase(std::remove_if(request.target.depth.begin(), request.target.depth.end(),
      [](double depth) { return depth > 800.0; }), request.target.depth.end());
  request.target.channels["GR"].resize(request.target.depth.size());
  const auto actual = paleo::stratigraphy_web::predictInternalSequence(request);
  QVERIFY(!actual.boundaries.empty());
  QVERIFY(std::abs(actual.boundaries.back().depth - 800.0) <= 1e-9);
  QVERIFY(std::all_of(actual.boundaries.begin(), actual.boundaries.end(),
      [](const auto &boundary) { return boundary.depth <= 800.0 + 1e-9; }));
  QVERIFY(!actual.sequences.empty());
  QVERIFY(std::abs(actual.sequences.back().bottom - 800.0) <= 1e-9);
}

void TestStratigraphyWebSequence::beamDropsStalePathsOnEarlyStop() {
  using namespace paleo::stratigraphy_web;
  using namespace paleo::stratigraphy_web::detail;
  const std::vector<std::vector<BoundaryCandidate>> groups{
      {{0.0, 1.0, 1.0, 1.0}}, {{10.0, 1.0, 1.0, 1.0}}, {{20.0, 1.0, 1.0, 1.0}}};
  std::vector<std::vector<std::vector<Transition>>> matrices(groups.size() - 1);
  for (std::size_t level = 0; level + 1 < groups.size(); ++level)
    matrices[level].assign(groups[level].size(),
        std::vector<Transition>(groups[level + 1].size()));
  std::vector<std::vector<std::vector<Transition>>> terminalMatrices(matrices.size());
  terminalMatrices[0].assign(groups[0].size(), std::vector<Transition>(1));
  terminalMatrices[0][0][0] = Transition{true, -1.0, 0.0, 0.0, 0.0, 0.0, 0.0, 1.0};
  const SequenceConfig config;
  const auto paths = beamDynamicProgram(groups, matrices, config,
      terminalMatrices, 0.0, 50.0);
  for (const auto &path : paths)
    QVERIFY2(path.matchedSequenceCount >= 0 || path.indices.size() == matrices.size() + 1,
             "提前结束不得返回缺层的旧路径");
  QCOMPARE(paths.size(), std::size_t(1));
  QCOMPARE(paths.front().matchedSequenceCount, 1);
  QCOMPARE(paths.front().indices.size(), std::size_t(2));
  QVERIFY(std::abs(paths.front().censoredBottom - 50.0) <= 1e-12);
}

void TestStratigraphyWebSequence::invalidInputsRejected() {
  paleo::stratigraphy_web::SequenceInput input;
  bool threw = false;
  try {
    paleo::stratigraphy_web::predictInternalSequence(input);
  } catch (const std::invalid_argument &) {
    threw = true;
  }
  QVERIFY(threw);
}

PALEO_QTEST_GUILESS_MAIN(TestStratigraphyWebSequence)
#include "tst_stratigraphy_web_sequence.moc"

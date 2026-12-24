// 层：测试壳
#include <QtTest/QtTest>
#include "../support/paleo_qtest_batch.h"
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QCryptographicHash>
#include <QSaveFile>

#include <cmath>
#include <limits>
#include <map>
#include <optional>
#include <vector>

#include "algorithms/stratigraphy/clustering.h"
#include "algorithms/stratigraphy/crosswell.h"
#include "algorithms/stratigraphy/routing.h"
#include "algorithms/stratigraphy/sequence_engine.h"
#include "algorithms/stratigraphy/sequence_refinement.h"

#ifdef Q_OS_WIN
#include <windows.h>
#include <psapi.h>
#else
#include <sys/resource.h>
#endif

namespace {

using paleo::stratigraphy_web::ClusterMethod;
using paleo::stratigraphy_web::CurveSeries;
using paleo::stratigraphy_web::FeatureBank;
using paleo::stratigraphy_web::ReferenceWell;
using paleo::stratigraphy_web::RouteRequest;
using paleo::stratigraphy_web::SequenceInput;

struct RealCycle {
  QString id;
  double top = 0.0;
  double bottom = 0.0;
  int sign = 0;
};

struct RealWell {
  QString id;
  double top = 0.0;
  double bottom = 0.0;
  double constraintBottom = 0.0;
  bool openBottom = false;
  std::vector<double> depth;
  std::vector<double> gr;
  std::vector<RealCycle> cycles;
  std::vector<double> paceDepth;
  std::map<int, std::vector<double>> pace;
};

double number(const QJsonValue &value) {
  return value.isDouble() ? value.toDouble() : value.toVariant().toDouble();
}

std::vector<double> numbers(const QJsonValue &value) {
  std::vector<double> result;
  for (const auto &item : value.toArray())
    result.push_back(item.isNull() ? std::numeric_limits<double>::quiet_NaN() : number(item));
  return result;
}

std::optional<std::vector<double>> optionalNumbers(const QJsonValue &value) {
  if (!value.isArray() || value.toArray().isEmpty())
    return std::nullopt;
  return numbers(value);
}

RealWell parseWell(const QJsonObject &object) {
  RealWell well;
  well.id = object.value("id").toString();
  well.top = number(object.value("top"));
  well.bottom = number(object.value("bottom"));
  well.constraintBottom = number(object.value("constraintBottom"));
  well.openBottom = object.value("openBottom").toBool();
  well.depth = numbers(object.value("depth"));
  well.gr = numbers(object.value("gr"));
  well.paceDepth = numbers(object.value("paceDepth"));
  const auto pace = object.value("pace").toObject();
  for (int order : {24, 60, 120})
    if (auto values = optionalNumbers(pace.value(QStringLiteral("PACE%1").arg(order))))
      well.pace[order] = std::move(*values);
  for (const auto &value : object.value("cycles").toArray()) {
    const auto cycle = value.toObject();
    well.cycles.push_back({cycle.value("id").toString(), number(cycle.value("top")),
                           number(cycle.value("bottom")), cycle.value("sign").toInt()});
  }
  return well;
}

CurveSeries curveOf(const RealWell &well) {
  return {well.depth, {{"GR", well.gr}}};
}

paleo::stratigraphy_web::WellEvidence evidenceOf(const RealWell &well) {
  paleo::stratigraphy_web::WellEvidence evidence;
  if (!well.cycles.empty()) {
    paleo::stratigraphy_web::ManualSequence manual;
    manual.formationThicknessM = well.bottom - well.top;
    for (const auto &cycle : well.cycles)
      manual.sequence.push_back({(cycle.bottom - cycle.top) / manual.formationThicknessM,
                                 cycle.bottom - cycle.top,
                                 (cycle.top - well.top) / manual.formationThicknessM,
                                 cycle.sign});
    evidence.manual = std::move(manual);
  }
  evidence.gr = paleo::stratigraphy_web::profile(well.depth, well.gr, well.top, well.bottom);
  for (const auto &[order, values] : well.pace)
    evidence.pace.push_back(values);
  return evidence;
}

bool compareNumber(double expected, double actual, double tolerance, const QString &path) {
  if (!std::isfinite(actual) || std::abs(expected - actual) > tolerance) {
    qWarning().noquote() << path << "expected" << expected << "actual" << actual << "tol" << tolerance;
    return false;
  }
  return true;
}

bool compareMatrix(const QJsonArray &expected, const std::vector<std::vector<double>> &actual,
                   double tolerance, const QString &path) {
  if (expected.size() != qint64(actual.size()))
    return false;
  for (int row = 0; row < expected.size(); ++row) {
    const auto values = expected.at(row).toArray();
    if (values.size() != qint64(actual.at(row).size()))
      return false;
    for (int column = 0; column < values.size(); ++column)
      if (!compareNumber(number(values.at(column)), actual.at(row).at(column), tolerance,
                         path + QStringLiteral("[%1][%2]").arg(row).arg(column)))
        return false;
  }
  return true;
}

quint64 peakWorkingSetBytes() {
#ifdef Q_OS_WIN
  PROCESS_MEMORY_COUNTERS_EX counters{};
  counters.cb = sizeof(counters);
  if (GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS *>(&counters),
                           sizeof(counters)))
    return counters.PeakWorkingSetSize;
  return 0;
#else
  struct rusage usage {};
  if (getrusage(RUSAGE_SELF, &usage) == 0)
    return static_cast<quint64>(usage.ru_maxrss) * 1024ULL;
  return 0;
#endif
}

} // namespace

class TestStratigraphyWebReal : public QObject {
  Q_OBJECT
private slots:
  void realDataParityAndPerformance();
};

void TestStratigraphyWebReal::realDataParityAndPerformance() {
  const QString inputPath = qEnvironmentVariable("PALEO_STRATIGRAPHY_WEB_REAL_INPUT");
  const QString goldenPath = qEnvironmentVariable("PALEO_STRATIGRAPHY_WEB_REAL_GOLDEN");
  if (inputPath.isEmpty() || goldenPath.isEmpty())
    QSKIP("[data] PALEO_STRATIGRAPHY_WEB_REAL_INPUT / PALEO_STRATIGRAPHY_WEB_REAL_GOLDEN not set");

  QFile inputFile(inputPath);
  QFile goldenFile(goldenPath);
  QVERIFY2(inputFile.open(QIODevice::ReadOnly), qPrintable(inputFile.errorString()));
  QVERIFY2(goldenFile.open(QIODevice::ReadOnly), qPrintable(goldenFile.errorString()));
  const QByteArray inputBytes = inputFile.readAll();
  const auto input = QJsonDocument::fromJson(inputBytes).object();
  const auto golden = QJsonDocument::fromJson(goldenFile.readAll()).object();
  QCOMPARE(input.value("schema").toString(), QStringLiteral("paleo.stratigraphy-web.real-input.v1"));
  QCOMPARE(golden.value("schema").toString(), QStringLiteral("paleo.stratigraphy-web.real-golden.v1"));
  QCOMPARE(golden.value("inputSha256").toString(),
           QString::fromLatin1(QCryptographicHash::hash(inputBytes, QCryptographicHash::Sha256).toHex()));

  std::vector<RealWell> wells;
  std::map<QString, int> index;
  for (const auto &value : input.value("wells").toArray()) {
    auto well = parseWell(value.toObject());
    index[well.id] = static_cast<int>(wells.size());
    wells.push_back(std::move(well));
  }
  QCOMPARE(wells.size(), size_t(28));

  QJsonObject report;
  report["inputSha256"] = golden.value("inputSha256");
  report["wellCount"] = static_cast<int>(wells.size());
  QElapsedTimer total;
  total.start();

  QElapsedTimer clusteringTimer;
  clusteringTimer.start();
  const std::map<QString, ClusterMethod> methods{{"hybrid", ClusterMethod::Hybrid},
                                                {"manual", ClusterMethod::Manual},
                                                {"gr", ClusterMethod::Gr},
                                                {"pace", ClusterMethod::Pace}};
  for (const auto &[name, method] : methods) {
    std::vector<paleo::stratigraphy_web::WellEvidence> evidence;
    for (const auto &well : wells)
      evidence.push_back(evidenceOf(well));
    const auto matrix = paleo::stratigraphy_web::pairMatrix(evidence, method);
    const auto labels = paleo::stratigraphy_web::cluster(matrix.distances, 0, 55);
    const auto quality = paleo::stratigraphy_web::diagnostics(matrix.distances, labels);
    const auto expected = golden.value("clustering").toObject().value(name).toObject();
    QVERIFY2(compareMatrix(expected.value("distanceMatrix").toArray(), matrix.distances, 1e-8, name),
             qPrintable(name));
    const auto expectedLabels = expected.value("labels").toArray();
    QCOMPARE(expectedLabels.size(), qint64(labels.size()));
    for (int i = 0; i < expectedLabels.size(); ++i)
      QCOMPARE(expectedLabels.at(i).toInt(), labels.at(i));
    const auto sizes = expected.value("clusterSizes").toArray();
    QCOMPARE(sizes.size(), qint64(quality.clusterSizes.size()));
    for (int i = 0; i < sizes.size(); ++i)
      QCOMPARE(sizes.at(i).toInt(), quality.clusterSizes.at(i));
  }
  report["clusteringSeconds"] = clusteringTimer.elapsed() / 1000.0;

  QElapsedTimer sequenceTimer;
  sequenceTimer.start();
  const auto sequenceCases = golden.value("sequence").toArray();
  QCOMPARE(sequenceCases.size(), 28);
  for (const auto &value : sequenceCases) {
    const auto testCase = value.toObject();
    const auto &target = wells.at(index.at(testCase.value("targetWellId").toString()));
    const auto &reference = wells.at(index.at(testCase.value("referenceWellId").toString()));
    ReferenceWell referenceModel;
    referenceModel.curve = curveOf(reference);
    referenceModel.formationTop = reference.top;
    referenceModel.formationBottom = reference.bottom;
    for (const auto &cycle : reference.cycles)
      referenceModel.cycles.push_back({cycle.id.toStdString(), cycle.top, cycle.bottom, cycle.sign});
    SequenceInput sequenceInput;
    sequenceInput.target = curveOf(target);
    sequenceInput.reference = std::move(referenceModel);
    sequenceInput.topMd = target.top;
    sequenceInput.bottomMd = target.constraintBottom;
    sequenceInput.bottomIsObservedLimit = target.openBottom;
    paleo::stratigraphy_web::SequencePrediction prediction;
    try {
      prediction = paleo::stratigraphy_web::predictInternalSequence(sequenceInput);
    } catch (const std::exception &error) {
      QFAIL(qPrintable(target.id + QStringLiteral(": ") + QString::fromUtf8(error.what())));
    }
    const auto expectedBoundaries = testCase.value("boundaries").toArray();
    QCOMPARE(expectedBoundaries.size(), qint64(prediction.boundaries.size()));
    for (int i = 0; i < expectedBoundaries.size(); ++i)
      QVERIFY2(compareNumber(number(expectedBoundaries.at(i)), prediction.boundaries.at(i).depth,
                             1e-6, target.id + QStringLiteral(" boundary %1").arg(i)),
               qPrintable(target.id));
    // Workbench parity: the semi-Markov baseline is re-selected through
    // runtime_wavelet_fusion before display. Compare the refined path the
    // same way the Web workbench presents it.
    const auto refinement = paleo::stratigraphy_web::refineSequencePath(prediction, curveOf(target));
    QCOMPARE(testCase.value("refineSelector").toString(), QString::fromStdString(refinement.selected));
    QCOMPARE(testCase.value("refineChanged").toBool(), refinement.changed);
    QCOMPARE(testCase.value("refinePathCount").toInt(), refinement.pathCount);
    const auto expectedRefined = testCase.value("refinedBoundaries").toArray();
    QCOMPARE(expectedRefined.size(), qint64(refinement.depths.size()));
    for (int i = 0; i < expectedRefined.size(); ++i)
      QVERIFY2(compareNumber(number(expectedRefined.at(i)), refinement.depths.at(i),
                             1e-6, target.id + QStringLiteral(" refined boundary %1").arg(i)),
               qPrintable(target.id));
    const auto expectedIds = testCase.value("sequenceIds").toArray();
    QCOMPARE(expectedIds.size(), qint64(prediction.sequences.size()));
    for (int i = 0; i < expectedIds.size(); ++i)
      QCOMPARE(expectedIds.at(i).toString(), QString::fromStdString(prediction.sequences.at(i).sequenceId));
    const auto expectedTransitions = testCase.value("transitionDiagnostics").toArray();
    QCOMPARE(expectedTransitions.size(), qint64(prediction.transitionDiagnostics.size()));
    for (int i = 0; i < expectedTransitions.size(); ++i) {
      const auto expected = expectedTransitions.at(i).toObject();
      const auto actual = prediction.transitionDiagnostics.at(i);
      QVERIFY2(compareNumber(expected.value("segmentScore").toDouble(), actual.segmentScore, 1e-8,
                             target.id + QStringLiteral(" segment %1").arg(i)), qPrintable(target.id));
      QVERIFY2(compareNumber(expected.value("dtwScore").toDouble(), actual.dtwScore, 1e-8,
                             target.id + QStringLiteral(" dtw %1").arg(i)), qPrintable(target.id));
      QVERIFY2(compareNumber(expected.value("polarityScore").toDouble(), actual.polarityScore, 1e-8,
                             target.id + QStringLiteral(" polarity %1").arg(i)), qPrintable(target.id));
      QVERIFY2(compareNumber(expected.value("durationScore").toDouble(), actual.durationScore, 1e-8,
                             target.id + QStringLiteral(" duration %1").arg(i)), qPrintable(target.id));
      QVERIFY2(compareNumber(expected.value("boundaryScore").toDouble(), actual.boundaryScore, 1e-8,
                             target.id + QStringLiteral(" boundary score %1").arg(i)), qPrintable(target.id));
      QVERIFY2(compareNumber(expected.value("stretchRatio").toDouble(), actual.stretchRatio, 1e-8,
                             target.id + QStringLiteral(" stretch %1").arg(i)), qPrintable(target.id));
      QVERIFY2(compareNumber(expected.value("total").toDouble(), actual.total, 1e-8,
                             target.id + QStringLiteral(" transition total %1").arg(i)), qPrintable(target.id));
      QVERIFY2(compareNumber(expected.value("smoothPenalty").toDouble(), actual.smoothPenalty, 1e-8,
                             target.id + QStringLiteral(" smooth %1").arg(i)), qPrintable(target.id));
    }
    QVERIFY2(compareNumber(testCase.value("bestPathScore").toDouble(), prediction.bestPathScore, 1e-8,
                           target.id + QStringLiteral(" best path score")), qPrintable(target.id));
    QVERIFY2(compareNumber(testCase.value("runnerUpMargin").toDouble(), prediction.runnerUpMargin, 1e-8,
                           target.id + QStringLiteral(" runner-up margin")), qPrintable(target.id));
    QCOMPARE(testCase.value("advancedEvidenceAvailable").toBool(), prediction.advancedEvidenceAvailable);
    QCOMPARE(testCase.value("globalWarpAccepted").toBool(), prediction.globalWarpAccepted);
    QCOMPARE(testCase.value("conservativePositionMode").toBool(), prediction.conservativePositionMode);
    const auto expectedWarp = testCase.value("globalWarpDepths").toArray();
    QCOMPARE(expectedWarp.size(), qint64(prediction.globalWarpDepths.size()));
    for (int i = 0; i < expectedWarp.size(); ++i)
      QVERIFY2(compareNumber(number(expectedWarp.at(i)), prediction.globalWarpDepths.at(i), 1e-8,
                             target.id + QStringLiteral(" warp %1").arg(i)), qPrintable(target.id));
    const auto expectedGroupSizes = testCase.value("candidateGroupSizes").toArray();
    QCOMPARE(expectedGroupSizes.size(), qint64(prediction.candidateGroupSizes.size()));
    for (int i = 0; i < expectedGroupSizes.size(); ++i)
      QCOMPARE(expectedGroupSizes.at(i).toInt(), prediction.candidateGroupSizes.at(i));
    const auto expectedRetained = testCase.value("beamRetainedCounts").toArray();
    QCOMPARE(expectedRetained.size(), qint64(prediction.beamRetainedCounts.size()));
    for (int i = 0; i < expectedRetained.size(); ++i)
      QCOMPARE(expectedRetained.at(i).toInt(), prediction.beamRetainedCounts.at(i));
    QCOMPARE(testCase.value("beamPathCount").toInt(), prediction.beamPathCount);
    const auto expectedConfidences = testCase.value("boundaryConfidences").toArray();
    QCOMPARE(expectedConfidences.size(), qint64(prediction.boundaries.size()));
    for (int i = 0; i < expectedConfidences.size(); ++i)
      QVERIFY2(compareNumber(number(expectedConfidences.at(i)), prediction.boundaries.at(i).confidence,
                             1e-8, target.id + QStringLiteral(" boundary confidence %1").arg(i)),
               qPrintable(target.id));
    QVERIFY2(compareNumber(testCase.value("confidence").toDouble(), prediction.confidence, 1e-8,
                           target.id + QStringLiteral(" confidence")), qPrintable(target.id));
    QCOMPARE(testCase.value("method").toString(), QString::fromStdString(prediction.method));
  }
  report["sequenceSeconds"] = sequenceTimer.elapsed() / 1000.0;
  report["sequenceCases"] = sequenceCases.size();

  QElapsedTimer crosswellTimer;
  crosswellTimer.start();
  std::vector<FeatureBank> banks;
  std::vector<std::vector<paleo::stratigraphy_web::CrosswellInterval>> intervals;
  for (const auto &well : wells) {
    banks.emplace_back(curveOf(well));
    std::vector<paleo::stratigraphy_web::CrosswellInterval> rows;
    for (const auto &cycle : well.cycles)
      rows.push_back({cycle.top, cycle.bottom, false});
    intervals.push_back(std::move(rows));
  }
  std::vector<RouteRequest> routes;
  const auto crosswellCases = golden.value("crosswell").toArray();
  QCOMPARE(crosswellCases.size(), qint64(wells.size() - 1));
  for (int pair = 0; pair < crosswellCases.size(); ++pair) {
    const auto testCase = crosswellCases.at(pair).toObject();
    const auto alignment = paleo::stratigraphy_web::orderedIntervalMatches(
        intervals.at(pair), intervals.at(pair + 1), banks.at(pair), banks.at(pair + 1));
    const auto expectedMatches = testCase.value("matches").toArray();
    QCOMPARE(expectedMatches.size(), qint64(alignment.matches.size()));
    for (int i = 0; i < expectedMatches.size(); ++i) {
      const auto match = expectedMatches.at(i).toObject();
      QCOMPARE(match.value("left").toInt(), alignment.matches.at(i).left);
      QCOMPARE(match.value("right").toInt(), alignment.matches.at(i).right);
      QVERIFY(compareNumber(match.value("score").toDouble(), alignment.matches.at(i).score, 1e-9,
                            QStringLiteral("crosswell score")));
      const QString id = QStringLiteral("link-%1-%2-%3").arg(pair).arg(match.value("left").toInt()).arg(match.value("right").toInt());
      routes.push_back({id.toStdString(), pair, pair + 1,
                        intervals.at(pair).at(match.value("left").toInt()).topMd,
                        intervals.at(pair + 1).at(match.value("right").toInt()).topMd,
                        pair * 1000.0 + 400.0, (pair + 1) * 1000.0 - 400.0, 3, 0.0});
    }
  }
  const auto routing = paleo::stratigraphy_web::planRoutes(routes);
  const auto expectedRouting = golden.value("routing").toObject();
  QCOMPARE(expectedRouting.value("acceptedRouteCount").toInt(), qint64(routing.routes.size()));
  const auto acceptedIds = expectedRouting.value("acceptedIds").toArray();
  QCOMPARE(acceptedIds.size(), qint64(routing.routes.size()));
  for (int i = 0; i < acceptedIds.size(); ++i)
    QCOMPARE(acceptedIds.at(i).toString(), QString::fromStdString(routing.routes.at(i).request.id));
  const auto expectedConflicts = expectedRouting.value("conflicts").toArray();
  QCOMPARE(expectedConflicts.size(), qint64(routing.conflicts.size()));
  for (int i = 0; i < expectedConflicts.size(); ++i) {
    const auto conflict = expectedConflicts.at(i).toObject();
    QCOMPARE(conflict.value("id").toString(), QString::fromStdString(routing.conflicts.at(i).id));
    QStringList expectedWith;
    for (const auto &id : conflict.value("conflictsWith").toArray())
      expectedWith.append(id.toString());
    QStringList actualWith;
    for (const auto &id : routing.conflicts.at(i).conflictsWith)
      actualWith.append(QString::fromStdString(id));
    QCOMPARE(expectedWith, actualWith);
  }
  report["crosswellSeconds"] = crosswellTimer.elapsed() / 1000.0;
  report["crosswellPairs"] = crosswellCases.size();
  report["acceptedRoutes"] = static_cast<int>(routing.routes.size());
  report["conflicts"] = static_cast<int>(routing.conflicts.size());
  report["totalSeconds"] = total.elapsed() / 1000.0;
  report["peakWorkingSetBytes"] = static_cast<qint64>(peakWorkingSetBytes());

  const QString reportPath = qEnvironmentVariable("PALEO_STRATIGRAPHY_WEB_REAL_REPORT");
  if (!reportPath.isEmpty()) {
    QSaveFile output(reportPath);
    QVERIFY2(output.open(QIODevice::WriteOnly), qPrintable(output.errorString()));
    const auto bytes = QJsonDocument(report).toJson(QJsonDocument::Indented);
    QCOMPARE(output.write(bytes), qint64(bytes.size()));
    QVERIFY2(output.commit(), qPrintable(output.errorString()));
  }
}

PALEO_QTEST_GUILESS_MAIN(TestStratigraphyWebReal)
#include "tst_stratigraphy_web_real.moc"

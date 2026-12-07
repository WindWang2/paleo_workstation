// 层：功能
#include "stratigraphywebadapter.h"
#include "stratigraphywebadapter_internal.h"
#include "stratigraphyworkflow_state.h"

#include <QJsonArray>
#include <QCryptographicHash>
#include <QJsonDocument>

#include <algorithm>
#include <set>
#include <cmath>
#include <limits>

#include "algorithms/stratigraphy/clustering.h"
#include "algorithms/stratigraphy/crosswell.h"
#include "algorithms/stratigraphy/routing.h"
#include "algorithms/stratigraphy/sequence_engine.h"

namespace paleo::stratigraphy_web {
namespace {

constexpr double kNaN = std::numeric_limits<double>::quiet_NaN();

const paleo::data::InterpretationBoundary *boundaryNamed(
    const paleo::data::WellInterpretation &well, const std::string &name) {
  for (const auto &boundary : well.boundaries)
    if (boundary.name == name || boundary.role == name)
      return &boundary;
  return nullptr;
}

std::optional<std::pair<double, double>> frameOf(const paleo::data::WellInterpretation &well) {
  const auto *top = boundaryNamed(well, "T70");
  const auto *bottom = boundaryNamed(well, "T80");
  if (!bottom)
    bottom = boundaryNamed(well, "T72");
  if (!top || !bottom || !(bottom->md > top->md))
    return std::nullopt;
  return std::make_pair(top->md, bottom->md);
}

CurveSeries curveOf(const paleo::data::WellInterpretation &well) {
  CurveSeries curve;
  curve.depth = well.input.log.axis;
  curve.channels["GR"] = well.input.log.values;
  return curve;
}

std::vector<const paleo::data::InterpretationCycle *> orderedCycles(
    const paleo::data::WellInterpretation &well) {
  std::vector<const paleo::data::InterpretationCycle *> cycles;
  for (const auto &cycle : well.cycles)
    if (cycle.level == 4)
      cycles.push_back(&cycle);
  std::sort(cycles.begin(), cycles.end(), [&](const auto *left, const auto *right) {
    const auto *a = boundaryNamed(well, left->topBoundaryId);
    const auto *b = boundaryNamed(well, right->topBoundaryId);
    return a && b ? a->md < b->md : left->id < right->id;
  });
  return cycles;
}

QJsonArray vectorJson(const std::vector<double> &values) {
  QJsonArray result;
  for (double value : values)
    result.append(std::isfinite(value) ? value : QJsonValue());
  return result;
}

QJsonArray matrixJson(const std::vector<std::vector<double>> &values) {
  QJsonArray result;
  for (const auto &row : values)
    result.append(vectorJson(row));
  return result;
}

} // namespace

std::vector<WellEvidence> collectWellEvidence(const paleo::data::InterpretationDocument &document,
                                              const std::vector<long long> &wellIds) {
  std::vector<WellEvidence> result;
  for (long long id : wellIds) {
    const auto found = std::find_if(document.wells.begin(), document.wells.end(),
        [&](const auto &well) { return well.wellId == id; });
    if (found == document.wells.end())
      continue;
    const auto frame = frameOf(*found);
    if (!frame)
      continue;
    WellEvidence evidence;
    evidence.wellId = id;
    evidence.gr = profile(found->input.log.axis, found->input.log.values,
                          frame->first, frame->second, 96);
    std::vector<ManualCycle> manual;
    for (const auto *cycle : orderedCycles(*found)) {
      const auto *top = boundaryNamed(*found, cycle->topBoundaryId);
      const auto *bottom = boundaryNamed(*found, cycle->bottomBoundaryId);
      if (!top || !bottom || !(bottom->md > top->md))
        continue;
      manual.push_back({(bottom->md - top->md) / (frame->second - frame->first),
                        bottom->md - top->md,
                        (top->md - frame->first) / (frame->second - frame->first),
                        cycle->direction});
    }
    if (!manual.empty())
      evidence.manual = ManualSequence{std::move(manual), frame->second - frame->first};
    for (const auto &series : found->series) {
      if (series.kind != "PACE" || series.axis.empty())
        continue;
      if (auto values = profile(series.axis, series.values, frame->first, frame->second, 96))
        evidence.pace.push_back(std::move(*values));
    }
    if (evidence.gr || evidence.manual || !evidence.pace.empty())
      result.push_back(std::move(evidence));
  }
  return result;
}

std::optional<ReferenceWell> makeReferenceWell(const paleo::data::WellInterpretation &well) {
  const auto frame = frameOf(well);
  if (!frame)
    return std::nullopt;
  ReferenceWell reference;
  reference.curve = curveOf(well);
  reference.formationTop = frame->first;
  reference.formationBottom = frame->second;
  for (const auto *cycle : orderedCycles(well)) {
    const auto *top = boundaryNamed(well, cycle->topBoundaryId);
    const auto *bottom = boundaryNamed(well, cycle->bottomBoundaryId);
    if (top && bottom)
      reference.cycles.push_back({cycle->id, top->md, bottom->md, cycle->direction});
  }
  if (reference.cycles.empty())
    return std::nullopt;
  return reference;
}

std::optional<SequenceInput> makeSequenceInput(const paleo::data::WellInterpretation &target,
                                               const paleo::data::WellInterpretation &referenceWell) {
  const auto frame = frameOf(target);
  const auto reference = makeReferenceWell(referenceWell);
  if (!frame || !reference)
    return std::nullopt;
  SequenceInput input;
  input.target = curveOf(target);
  input.reference = *reference;
  input.topMd = frame->first;
  input.bottomMd = frame->second;
  input.bottomIsObservedLimit = false;
  return input;
}

void applyClustering(paleo::data::InterpretationDocument &document,
                     const std::vector<long long> &wellIds,
                     const std::vector<WellEvidence> &evidence,
                     ClusterMethod method, int count, double sensitivity,
                     const QString &runId) {
  const auto matrix = pairMatrix(evidence, method);
  const auto labels = cluster(matrix.distances, count, sensitivity);
  const auto quality = diagnostics(matrix.distances, labels);
  paleo::data::InterpretationClustering clustering;
  clustering.id = "web-cluster-" + runId.toStdString();
  clustering.version = "1";
  clustering.name = "Web compatible well clustering";
  {
    QString canonical;
    for (const auto &well : evidence) {
      canonical += QString::number(well.wellId) + QLatin1Char('|');
      if (well.gr)
        for (double v : *well.gr)
          canonical += QString::number(v, 'g', 17) + QLatin1Char(',');
      for (const auto &pace : well.pace)
        for (double v : pace)
          canonical += QString::number(v, 'g', 17) + QLatin1Char(';');
      if (well.manual)
        for (const auto &cycle : well.manual->sequence)
          canonical += QString::number(cycle.relativeThickness, 'g', 17) + QLatin1Char(':')
              + QString::number(cycle.thicknessM, 'g', 17) + QLatin1Char(':')
              + QString::number(cycle.topRel, 'g', 17) + QLatin1Char(':')
              + QString::number(cycle.sign) + QLatin1Char('#');
      canonical += QLatin1Char('\n');
    }
    clustering.inputFingerprint = QString::fromLatin1(
        QCryptographicHash::hash(canonical.toUtf8(), QCryptographicHash::Sha256).toHex()).toStdString();
  }
  clustering.method = method == ClusterMethod::Hybrid ? "web_hybrid_average_linkage/v1"
      : method == ClusterMethod::Manual ? "web_manual_average_linkage/v1"
      : method == ClusterMethod::Gr ? "web_gr_average_linkage/v1"
                                    : "web_pace_average_linkage/v1";
  clustering.parametersJson = QJsonDocument(clusteringPayload(clustering, matrix, quality))
      .toJson(QJsonDocument::Compact).toStdString();
  for (std::size_t i = 0; i < evidence.size() && i < labels.size(); ++i)
    clustering.members.push_back({evidence[i].wellId, labels[i], false});
  document.clusterings.erase(std::remove_if(document.clusterings.begin(), document.clusterings.end(),
      [&](const auto &value) { return value.id == clustering.id; }), document.clusterings.end());
  document.clusterings.push_back(std::move(clustering));
  document.activeClusteringId = document.clusterings.back().id;
}

void applySequencePrediction(paleo::data::WellInterpretation &well,
                             const SequencePrediction &prediction,
                             const ReferenceWell &reference,
                             const QString &runId) {
  std::string segment = "E12";
  if (reference.formationTop >= 0 && reference.cycles.size() > 1) {
    const double top = reference.formationTop;
    const auto *t72 = boundaryNamed(well, "T72");
    const auto *t73 = boundaryNamed(well, "T73");
    if (t72 && t73 && std::abs(top - t72->md) < 1e-6)
      segment = "E3";
    else if (t73 && std::abs(top - t73->md) < 1e-6)
      segment = "E4";
  }
  const bool hasManual = std::any_of(well.cycles.begin(), well.cycles.end(), [&](const auto &cycle) {
    return cycle.segmentId == segment && cycle.source != "algorithm";
  });
  well.cycles.erase(std::remove_if(well.cycles.begin(), well.cycles.end(), [&](const auto &cycle) {
    return cycle.segmentId == segment && cycle.source == "algorithm";
  }), well.cycles.end());
  {
    std::set<std::string> referenced;
    for (const auto &cycle : well.cycles) {
      referenced.insert(cycle.topBoundaryId);
      referenced.insert(cycle.bottomBoundaryId);
    }
    well.boundaries.erase(std::remove_if(well.boundaries.begin(), well.boundaries.end(),
        [&](const auto &boundary) {
          return boundary.id.rfind("webseq-", 0) == 0 && !referenced.count(boundary.id);
        }), well.boundaries.end());
  }
  std::vector<std::string> ids;
  for (std::size_t i = 0; i < prediction.boundaries.size(); ++i) {
    paleo::data::InterpretationBoundary boundary;
    boundary.id = "webseq-" + runId.toStdString() + "-b" + std::to_string(i);
    boundary.name = "";
    boundary.role = hasManual ? "candidate:web_sequence" : "cycle";
    boundary.md = boundary.originalMd = prediction.boundaries[i].depth;
    boundary.source = "algorithm";
    boundary.status = "review";
    boundary.locked = false;
    QJsonObject evidence = sequencePayload(prediction);
    evidence["boundaryIndex"] = static_cast<int>(i);
    evidence["confidence"] = prediction.boundaries[i].confidence;
    QJsonArray alternatives;
    for (const auto &alternative : prediction.boundaries[i].alternatives)
      alternatives.append(QJsonObject{{"depth", alternative.depth},
                                      {"probability", alternative.probability}});
    evidence["alternatives"] = alternatives;
    boundary.evidenceJson = QJsonDocument(evidence).toJson(QJsonDocument::Compact).toStdString();
    ids.push_back(boundary.id);
    well.boundaries.push_back(std::move(boundary));
  }
  if (hasManual)
    return;
  for (std::size_t i = 0; i + 1 < ids.size(); ++i) {
    paleo::data::InterpretationCycle cycle;
    cycle.id = "webseq-" + runId.toStdString() + "-c" + std::to_string(i);
    cycle.name = cycle.id;
    cycle.segmentId = segment;
    cycle.level = 4;
    cycle.direction = i < reference.cycles.size() ? reference.cycles[i].sign : 0;
    cycle.topBoundaryId = ids[i];
    cycle.bottomBoundaryId = ids[i + 1];
    cycle.source = "algorithm";
    cycle.status = "review";
    well.cycles.push_back(std::move(cycle));
  }
}

QJsonObject clusteringPayload(const paleo::data::InterpretationClustering &clustering,
                              const PairMatrix &matrix,
                              const ClusterDiagnostics &diagnostics) {
  QJsonObject result;
  result["id"] = QString::fromStdString(clustering.id);
  result["method"] = QString::fromStdString(clustering.method);
  result["distanceMatrix"] = matrixJson(matrix.distances);
  result["missingPairCount"] = matrix.missingPairCount;
  result["partialEvidencePairCount"] = matrix.partialEvidencePairCount;
  QJsonArray sizes;
  for (int size : diagnostics.clusterSizes)
    sizes.append(size);
  result["clusterSizes"] = sizes;
  result["singletons"] = diagnostics.singletons;
  if (diagnostics.silhouette)
    result["silhouette"] = *diagnostics.silhouette;
  if (diagnostics.leaveOneWellOutAri)
    result["leaveOneWellOutAri"] = *diagnostics.leaveOneWellOutAri;
  return result;
}

QJsonObject sequencePayload(const SequencePrediction &prediction) {
  QJsonObject result;
  result["method"] = QString::fromStdString(prediction.method);
  result["confidence"] = prediction.confidence;
  QJsonArray boundaries;
  for (const auto &boundary : prediction.boundaries) {
    QJsonArray alternatives;
    for (const auto &alternative : boundary.alternatives)
      alternatives.append(QJsonObject{{"depth", alternative.depth},
                                      {"probability", alternative.probability}});
    boundaries.append(QJsonObject{{"index", boundary.index}, {"depth", boundary.depth},
                                  {"confidence", boundary.confidence}, {"fixed", boundary.fixed},
                                  {"alternatives", alternatives}});
  }
  result["boundaries"] = boundaries;
  QJsonArray sequences;
  for (const auto &sequence : prediction.sequences)
    sequences.append(QJsonObject{{"sequenceId", QString::fromStdString(sequence.sequenceId)},
                                 {"top", sequence.top}, {"bottom", sequence.bottom},
                                 {"confidence", sequence.confidence}});
  result["sequences"] = sequences;
  return result;
}

QJsonObject computeClustering(paleo::data::InterpretationDocument &document,
                              const std::vector<long long> &wellIds,
                              ClusterMethod method, int count, double sensitivity,
                              const QString &runId) {
  const auto evidence = collectWellEvidence(document, wellIds);
  const auto matrix = pairMatrix(evidence, method);
  const auto labels = cluster(matrix.distances, count, sensitivity);
  const auto quality = diagnostics(matrix.distances, labels);
  applyClustering(document, wellIds, evidence, method, count, sensitivity, runId);
  return clusteringPayload(document.clusterings.back(), matrix, quality);
}

QJsonObject computeSequence(paleo::data::InterpretationDocument &document,
                            const std::vector<long long> &wellIds,
                            long long referenceWellId, const QString &runId) {
  const auto reference = std::find_if(document.wells.begin(), document.wells.end(),
      [&](const auto &well) { return well.wellId == referenceWellId; });
  if (reference == document.wells.end())
    throw std::invalid_argument("reference well is not loaded");
  const auto referenceModel = makeReferenceWell(*reference);
  if (!referenceModel)
    throw std::invalid_argument("reference well has no usable T70/T80 or L4 template");
  QJsonObject result;
  result["kind"] = "sequence";
  result["referenceWellId"] = referenceWellId;
  QJsonArray wells;
  for (long long id : wellIds) {
    if (id == referenceWellId)
      continue;
    const auto target = std::find_if(document.wells.begin(), document.wells.end(),
        [&](const auto &well) { return well.wellId == id; });
    if (target == document.wells.end())
      continue;
    const auto input = makeSequenceInput(*target, *reference);
    if (!input)
      continue;
    const auto prediction = predictInternalSequence(*input);
    applySequencePrediction(*target, prediction, *referenceModel, runId);
    QJsonObject row = sequencePayload(prediction);
    row["wellId"] = id;
    wells.append(row);
  }
  result["wells"] = wells;
  return result;
}

QJsonObject computeCrosswell(paleo::data::InterpretationDocument &document,
                             const std::vector<long long> &wellIds,
                             const QString &runId) {
  std::vector<FeatureBank> banks;
  std::vector<std::vector<CrosswellInterval>> intervals;
  std::vector<QStringList> sequenceIds;
  for (long long id : wellIds) {
    const auto well = std::find_if(document.wells.begin(), document.wells.end(),
        [&](const auto &value) { return value.wellId == id; });
    if (well == document.wells.end())
      continue;
    CurveSeries curve;
    curve.depth = well->input.log.axis;
    curve.channels["GR"] = well->input.log.values;
    banks.emplace_back(curve);
    std::vector<CrosswellInterval> rows;
    QStringList ids;
    const auto cycles = orderedCycles(*well);
    for (const auto *cycle : cycles) {
      const auto *top = boundaryNamed(*well, cycle->topBoundaryId);
      const auto *bottom = boundaryNamed(*well, cycle->bottomBoundaryId);
      if (!top || !bottom)
        continue;
      rows.push_back({top->md, bottom->md, false});
      ids.push_back(QString::fromStdString(cycle->id));
    }
    intervals.push_back(std::move(rows));
    sequenceIds.push_back(std::move(ids));
  }
  QJsonObject result;
  result["kind"] = "crosswell";
  result["runId"] = runId;
  QJsonArray matches;
  std::vector<RouteRequest> routes;
  for (std::size_t i = 0; i + 1 < banks.size(); ++i) {
    const auto alignment = orderedIntervalMatches(intervals[i], intervals[i + 1],
                                                  banks[i], banks[i + 1]);
    for (const auto &match : alignment.matches) {
      const QString id = QStringLiteral("link-%1-%2-%3")
                             .arg(i).arg(match.left).arg(match.right);
      matches.append(QJsonObject{{"id", id},
          {"leftWellId", static_cast<qlonglong>(wellIds[i])},
          {"rightWellId", static_cast<qlonglong>(wellIds[i + 1])},
          {"leftSequenceId", sequenceIds[i][static_cast<int>(match.left)]},
          {"rightSequenceId", sequenceIds[i + 1][static_cast<int>(match.right)]},
          {"score", match.score}});
      routes.push_back({id.toStdString(), static_cast<int>(i), static_cast<int>(i + 1),
          intervals[i][static_cast<std::size_t>(match.left)].topMd,
          intervals[i + 1][static_cast<std::size_t>(match.right)].topMd,
          i * 1000.0 + 400.0, (i + 1) * 1000.0 - 400.0, 3, 0.0});
    }
  }
  result["matches"] = matches;
  const auto routing = planRoutes(routes);
  result["acceptedRouteCount"] = static_cast<int>(routing.routes.size());
  result["conflictCount"] = static_cast<int>(routing.conflicts.size());
  QJsonArray conflicts;
  for (const auto &conflict : routing.conflicts) {
    QJsonArray ids;
    for (const auto &id : conflict.conflictsWith)
      ids.append(QString::fromStdString(id));
    conflicts.append(QJsonObject{{"id", QString::fromStdString(conflict.id)},
                                 {"conflictsWith", ids},
                                 {"reason", QString::fromStdString(conflict.reason)}});
  }
  result["conflicts"] = conflicts;
  return result;
}

} // namespace paleo::stratigraphy_web

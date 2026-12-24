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
#include <paleo_stratigraphy/core.h>

#include <optional>

#include "algorithms/stratigraphy/normalize.h"
#include "algorithms/stratigraphy/sequence_engine.h"
#include "algorithms/stratigraphy/sequence_orchestration.h"
#include "algorithms/stratigraphy/sequence_refinement.h"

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

const paleo::data::InterpretationBoundary *boundaryById(
    const paleo::data::WellInterpretation &well, const std::string &id) {
  for (const auto &boundary : well.boundaries)
    if (boundary.id == id)
      return &boundary;
  return nullptr;
}

// Cycle endpoint references are object ids; falling back to the name/role
// alias keeps legacy fixtures (id == name) working without conflating the
// namespace in production documents.
const paleo::data::InterpretationBoundary *endpointBoundary(
    const paleo::data::WellInterpretation &well, const std::string &id) {
  if (const auto *boundary = boundaryById(well, id))
    return boundary;
  return boundaryNamed(well, id);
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
  // Web blind_correlation/data.py row semantics: sentinel/invalid samples are
  // dropped before the engine ever sees the curve.
  const auto normalized = normalizeLogCurve(well.input.log.axis, well.input.log.values,
                                            -20.0, 500.0);
  CurveSeries curve;
  curve.depth = normalized.depth;
  curve.channels["GR"] = normalized.values;
  return curve;
}

std::vector<const paleo::data::InterpretationCycle *> orderedCycles(
    const paleo::data::WellInterpretation &well) {
  std::vector<const paleo::data::InterpretationCycle *> cycles;
  for (const auto &cycle : well.cycles)
    if (cycle.level == 4)
      cycles.push_back(&cycle);
  std::sort(cycles.begin(), cycles.end(), [&](const auto *left, const auto *right) {
    const auto *a = endpointBoundary(well, left->topBoundaryId);
    const auto *b = endpointBoundary(well, right->topBoundaryId);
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
    auto frame = frameOf(*found);
    if (!frame) {
      // Web 语义：聚类是大层框架之前的第一步——无框架井回退到 GR 观测范围，
      // 否则全部静默跳过导致距离矩阵为空。
      double lo = std::numeric_limits<double>::max(), hi = -lo;
      for (double depth : found->input.log.axis)
        if (std::isfinite(depth)) { lo = std::min(lo, depth); hi = std::max(hi, depth); }
      if (!(hi > lo))
        continue;
      frame = std::make_pair(lo, hi);
    }
    WellEvidence evidence;
    evidence.wellId = id;
    evidence.gr = profile(found->input.log.axis, found->input.log.values,
                          frame->first, frame->second, 96);
    std::vector<ManualCycle> manual;
    for (const auto *cycle : orderedCycles(*found)) {
      const auto *top = endpointBoundary(*found, cycle->topBoundaryId);
      const auto *bottom = endpointBoundary(*found, cycle->bottomBoundaryId);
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
    const auto *top = endpointBoundary(well, cycle->topBoundaryId);
    const auto *bottom = endpointBoundary(well, cycle->bottomBoundaryId);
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
    std::string planError;
    const auto plan = buildAnchoredSequencePlan(*target,
        static_cast<int>(referenceModel->cycles.size()), 4, &planError);
    if (!plan) {
      QJsonObject row;
      row["wellId"] = id;
      row["error"] = QString::fromStdString(planError);
      wells.append(row);
      continue;
    }
    try {
      const auto orchestrated = predictAnchoredSegments(input->target, input->reference,
          plan->anchors, plan->bottomIsObservedLimit);
      applyAnchoredSequence(*target, orchestrated, *plan, runId);
      QJsonObject row;
      row["wellId"] = id;
      QJsonArray depths;
      for (double depth : orchestrated.depths)
        depths.append(depth);
      row["boundaries"] = depths;
      QJsonArray signs;
      for (int sign : orchestrated.signs)
        signs.append(sign);
      row["signs"] = signs;
      QJsonArray segments;
      for (const auto &segment : orchestrated.segments) {
        QJsonObject row2;
        row2["top"] = segment.top;
        row2["bottom"] = segment.bottom;
        row2["referenceCycles"] = segment.referenceCycles;
        row2["method"] = QString::fromStdString(segment.method);
        row2["selector"] = QString::fromStdString(segment.refinement.selected);
        row2["refined"] = segment.refinement.changed;
        row2["pathCount"] = segment.refinement.pathCount;
        if (!segment.refinement.reason.empty())
          row2["refineReason"] = QString::fromStdString(segment.refinement.reason);
        segments.append(row2);
      }
      row["segments"] = segments;
      row["anchorCount"] = static_cast<int>(plan->anchors.size());
      wells.append(row);
    } catch (const std::exception &error) {
      QJsonObject row;
      row["wellId"] = id;
      row["error"] = QString::fromUtf8(error.what());
      wells.append(row);
    }
  }
  // Algorithm rewrites replace cycle objects; persistent links whose endpoints
  // vanished become dangling, and links revive when stable ids reappear.
  const int reconciled = paleo::stratigraphy::reconcileLinkEndpoints(document);
  if (reconciled > 0)
    result["reconciledLinkCount"] = reconciled;
  result["wells"] = wells;
  return result;
}

QJsonObject computeCrosswell(paleo::data::InterpretationDocument &document,
                             const std::vector<long long> &wellIds,
                             const QString &runId) {
  // stratigraphy-web/crosswell-links/v1 production path: matches become
  // persistent link objects in the interpretation document instead of
  // run-payload-only rows. Manual and confirmed links are never rewritten;
  // review-state algorithm links in scope are replaced by the new generation.
  struct WellData {
    long long id = 0;
    const paleo::data::WellInterpretation *well = nullptr;
    std::optional<FeatureBank> bank;
    std::map<std::pair<std::string, std::string>,
             std::pair<std::vector<CrosswellInterval>, std::vector<std::string>>> levels;
  };
  std::vector<WellData> data;
  for (long long id : wellIds) {
    const auto well = std::find_if(document.wells.begin(), document.wells.end(),
        [&](const auto &value) { return value.wellId == id; });
    if (well == document.wells.end())
      continue;
    WellData row;
    row.id = id;
    row.well = &*well;
    row.bank.emplace(curveOf(*well));
    for (const auto &cycle : well->cycles) {
      const auto *top = endpointBoundary(*well, cycle.topBoundaryId);
      const auto *bottom = endpointBoundary(*well, cycle.bottomBoundaryId);
      if (!top || !bottom || !(bottom->md > top->md))
        continue;
      const std::string level = cycle.level == 3 ? "L3" : cycle.level == 4 ? "L4" : "local";
      auto &target = row.levels[{level, cycle.segmentId}];
      target.first.push_back({top->md, bottom->md, false});
      target.second.push_back(cycle.id);
    }
    for (auto &bucket : row.levels) {
      auto &intervals = bucket.second.first;
      auto &ids = bucket.second.second;
      std::vector<std::size_t> order(intervals.size());
      for (std::size_t i = 0; i < order.size(); ++i)
        order[i] = i;
      std::sort(order.begin(), order.end(), [&](std::size_t l, std::size_t r) {
        if (intervals[l].topMd != intervals[r].topMd)
          return intervals[l].topMd < intervals[r].topMd;
        return intervals[l].bottomMd < intervals[r].bottomMd;
      });
      std::vector<CrosswellInterval> sortedIntervals;
      std::vector<std::string> sortedIds;
      sortedIntervals.reserve(order.size());
      sortedIds.reserve(order.size());
      for (std::size_t i : order) {
        sortedIntervals.push_back(intervals[i]);
        sortedIds.push_back(ids[i]);
      }
      intervals = std::move(sortedIntervals);
      ids = std::move(sortedIds);
    }
    data.push_back(std::move(row));
  }

  // Section order: deterministic MST over wellhead coordinates when every
  // well carries finite coordinates, otherwise the caller's given order
  // (the Web workspace contract is user-specified order; MST is the natural
  // section order used when no manual order applies).
  std::vector<std::pair<std::size_t, std::size_t>> pairs;
  bool haveCoordinates = data.size() >= 2;
  std::vector<SpatialWell> spatial;
  for (const auto &row : data) {
    const double x = row.well->input.well.wellheadX;
    const double y = row.well->input.well.wellheadY;
    if (!std::isfinite(x) || !std::isfinite(y))
      haveCoordinates = false;
    spatial.push_back({std::to_string(row.id), x, y});
  }
  if (haveCoordinates) {
    std::map<std::string, std::size_t> position;
    for (std::size_t i = 0; i < data.size(); ++i)
      position[std::to_string(data[i].id)] = i;
    for (const auto &pair : spatialPairs(spatial)) {
      const auto left = position.find(pair.left);
      const auto right = position.find(pair.right);
      if (left != position.end() && right != position.end())
        pairs.emplace_back(left->second, right->second);
    }
  }
  if (pairs.empty())
    for (std::size_t i = 0; i + 1 < data.size(); ++i)
      pairs.emplace_back(i, i + 1);

  // Replace in-scope review-state algorithm links; everything confirmed or
  // manual survives untouched regardless of scope.
  std::set<long long> scopeWells;
  for (const auto &row : data)
    scopeWells.insert(row.id);
  document.links.erase(std::remove_if(document.links.begin(), document.links.end(),
      [&](const auto &link) {
        return link.source == "algorithm" && link.status == "review" &&
            scopeWells.count(link.left.wellId) && scopeWells.count(link.right.wellId);
      }), document.links.end());

  QJsonObject result;
  result["kind"] = "crosswell";
  result["runId"] = runId;
  result["schema"] = "stratigraphy-web/crosswell-links/v1";
  result["ordering"] = haveCoordinates ? "spatial_mst" : "given";
  QJsonArray matches;
  std::vector<RouteRequest> routes;
  int createdLinks = 0;
  int skippedDuplicates = 0;
  for (const auto &[leftIndex, rightIndex] : pairs) {
    const auto &left = data[leftIndex];
    const auto &right = data[rightIndex];
    for (const std::string level : {"L3", "L4", "local"}) {
      for (const auto &leftBucket : left.levels) {
        if (leftBucket.first.first != level)
          continue;
        const auto rightBucket = right.levels.find(leftBucket.first);
        if (rightBucket == right.levels.end())
          continue;
        const auto &leftRows = leftBucket.second.first;
        const auto &rightRows = rightBucket->second.first;
        if (leftRows.empty() || rightRows.empty())
          continue;
        const auto alignment = orderedIntervalMatches(leftRows, rightRows, *left.bank, *right.bank);
        for (const auto &match : alignment.matches) {
          const std::string &leftObject =
              leftBucket.second.second[static_cast<std::size_t>(match.left)];
          const std::string &rightObject =
              rightBucket->second.second[static_cast<std::size_t>(match.right)];
        // Never duplicate a manual or confirmed link covering the same objects.
        const auto duplicate = std::find_if(document.links.begin(), document.links.end(),
            [&](const auto &link) {
              const auto covers = [&](const paleo::data::InterpretationLinkEndpoint &a,
                                      const paleo::data::InterpretationLinkEndpoint &b) {
                return a.type == "cycles" && b.type == "cycles" &&
                    ((a.wellId == left.id && a.objectId == leftObject &&
                      b.wellId == right.id && b.objectId == rightObject) ||
                     (a.wellId == right.id && a.objectId == rightObject &&
                      b.wellId == left.id && b.objectId == leftObject));
              };
              return covers(link.left, link.right);
            });
        if (duplicate != document.links.end()) {
          ++skippedDuplicates;
          continue;
        }
        paleo::data::InterpretationLink link;
        link.id = "weblink-" + std::to_string(left.id) + "-" + leftObject + "-" +
                  std::to_string(right.id) + "-" + rightObject;
        link.left.wellId = left.id;
        link.left.type = "cycles";
        link.left.objectId = leftObject;
        link.right.wellId = right.id;
        link.right.type = "cycles";
        link.right.objectId = rightObject;
        link.status = "review";
        link.source = "algorithm";
        link.score = match.score;
        link.level = level;
        link.runId = runId.toStdString();
        document.links.push_back(link);
        ++createdLinks;

        const QString matchId = QString::fromStdString(link.id);
        matches.append(QJsonObject{{"id", matchId},
            {"leftWellId", static_cast<qlonglong>(left.id)},
            {"rightWellId", static_cast<qlonglong>(right.id)},
            {"leftSequenceId", QString::fromStdString(leftObject)},
            {"rightSequenceId", QString::fromStdString(rightObject)},
            {"level", QString::fromStdString(level)},
            {"score", match.score}});
        routes.push_back({link.id, static_cast<int>(leftIndex), static_cast<int>(rightIndex),
            leftRows[static_cast<std::size_t>(match.left)].topMd,
            rightRows[static_cast<std::size_t>(match.right)].topMd,
            static_cast<double>(leftIndex) * 1000.0 + 400.0,
            static_cast<double>(rightIndex) * 1000.0 - 400.0, 3, 0.0});
        }
      }
    }
  }
  result["matches"] = matches;
  result["createdLinkCount"] = createdLinks;
  result["skippedDuplicateCount"] = skippedDuplicates;
  result["persistedLinkCount"] = static_cast<int>(document.links.size());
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

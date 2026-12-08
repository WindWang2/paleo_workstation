// 层：功能
#include "stratigraphywebanchor.h"
#include "stratigraphyworkflow_state.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

#include <algorithm>
#include <cmath>
#include <set>

#include "algorithms/stratigraphy/sequence_engine.h"
#include "algorithms/stratigraphy/sequence_orchestration.h"
#include "algorithms/stratigraphy/sequence_refinement.h"

namespace paleo::stratigraphy_web {

namespace {

const paleo::data::InterpretationBoundary *boundaryById(
    const paleo::data::WellInterpretation &well, const std::string &id) {
  for (const auto &boundary : well.boundaries)
    if (boundary.id == id)
      return &boundary;
  return nullptr;
}

const paleo::data::InterpretationBoundary *frameworkBoundary(
    const paleo::data::WellInterpretation &well, const char *name) {
  for (const auto &boundary : well.boundaries)
    if (boundary.name == name || boundary.role == name)
      return &boundary;
  return nullptr;
}

double boundaryDepth(const paleo::data::WellInterpretation &well, const std::string &id) {
  const auto *boundary = boundaryById(well, id);
  if (!boundary)
    return std::numeric_limits<double>::quiet_NaN();
  if (!std::isfinite(boundary->md)) {
    for (const auto &row : well.boundaries)
      if (row.name == id || row.role == id)
        return row.md;
  }
  return boundary->md;
}

} // namespace

std::optional<AnchoredSequencePlan> buildAnchoredSequencePlan(
    const paleo::data::WellInterpretation &well, int templateCount, int level,
    std::string *error) {
  const auto fail = [&](const std::string &message) {
    if (error)
      *error = message;
    return std::nullopt;
  };
  const auto *top = frameworkBoundary(well, "T70");
  const auto *bottom = frameworkBoundary(well, "T80");
  if (!bottom)
    bottom = frameworkBoundary(well, "T72");
  if (!top || !bottom || !(bottom->md > top->md))
    return fail("missing usable T70/T80 framework");

  AnchoredSequencePlan plan;
  plan.topMd = top->md;
  plan.endMd = bottom->md;
  plan.bottomIsObservedLimit = false;

  // Same-level cycles fully inside the frame, ordered by top depth.
  std::vector<const paleo::data::InterpretationCycle *> existing;
  for (const auto &cycle : well.cycles) {
    if (cycle.level != level)
      continue;
    const double topMd = boundaryDepth(well, cycle.topBoundaryId);
    const double bottomMd = boundaryDepth(well, cycle.bottomBoundaryId);
    if (!std::isfinite(topMd) || !std::isfinite(bottomMd))
      continue;
    if (topMd >= top->md - 1e-8 && bottomMd <= plan.endMd + 1e-8)
      existing.push_back(&cycle);
    else if (topMd < plan.endMd && bottomMd > top->md)
      return fail("frame cuts through an existing cycle; split it at the endpoints first");
  }
  std::sort(existing.begin(), existing.end(), [&](const auto *left, const auto *right) {
    return boundaryDepth(well, left->topBoundaryId) < boundaryDepth(well, right->topBoundaryId);
  });
  for (const auto *cycle : existing) {
    plan.existing.push_back(*cycle);
    plan.replaceCycleIds.push_back(cycle->id);
  }

  for (const auto &cycle : well.cycles) {
    if (cycle.level == level)
      continue;
    plan.otherLevelEndpointIds.insert(cycle.topBoundaryId);
    plan.otherLevelEndpointIds.insert(cycle.bottomBoundaryId);
  }

  // Locked interior boundaries are protected anchors.
  std::vector<const paleo::data::InterpretationBoundary *> locks;
  for (const auto &boundary : well.boundaries)
    if (boundary.locked && top->md < boundary.md && boundary.md < plan.endMd)
      locks.push_back(&boundary);
  std::sort(locks.begin(), locks.end(), [](const auto *left, const auto *right) {
    return left->md < right->md;
  });

  plan.anchorBoundaryIds[0] = top->id;
  plan.anchorBoundaryIds[templateCount] = bottom->id;
  plan.anchors.push_back({0, top->md});
  plan.anchors.push_back({templateCount, plan.endMd});

  if (!locks.empty()) {
    // Web protection rule: locks are only mappable when the existing chain is
    // complete, continuous and matches the template count.
    if (static_cast<int>(existing.size()) != templateCount)
      return fail("protected interior anchors are incompatible with the template count");
    std::vector<std::string> chain;
    if (!existing.empty()) {
      chain.push_back(existing.front()->topBoundaryId);
      for (const auto *cycle : existing)
        chain.push_back(cycle->bottomBoundaryId);
      for (std::size_t i = 0; i + 1 < existing.size(); ++i)
        if (existing[i]->bottomBoundaryId != existing[i + 1]->topBoundaryId)
          return fail("manual cycles are discontinuous; cannot remap anchors");
    }
    plan.existingChainBoundaryIds = chain;
    for (const auto *lock : locks) {
      const auto position = std::find(chain.begin(), chain.end(), lock->id);
      if (position == chain.end())
        return fail("protected anchor has no template position; make it a frame endpoint first");
      const int index = static_cast<int>(position - chain.begin());
      if (index == 0 || index == templateCount)
        continue;
      plan.anchors.push_back({index, lock->md});
      plan.anchorBoundaryIds[index] = lock->id;
    }
    std::sort(plan.anchors.begin(), plan.anchors.end(),
        [](const auto &left, const auto &right) { return left.templateIndex < right.templateIndex; });
  } else if (!existing.empty()) {
    std::vector<std::string> chain{existing.front()->topBoundaryId};
    for (const auto *cycle : existing)
      chain.push_back(cycle->bottomBoundaryId);
    plan.existingChainBoundaryIds = chain;
  }
  return plan;
}

void applyAnchoredSequence(paleo::data::WellInterpretation &well,
                           const OrchestratedSequence &orchestrated,
                           const AnchoredSequencePlan &plan,
                           const QString &runId) {
  std::string segment = "E12";
  const auto *t72 = frameworkBoundary(well, "T72");
  const auto *t73 = frameworkBoundary(well, "T73");
  const auto *t70 = frameworkBoundary(well, "T70");
  if (t70 && t72 && t73 && std::abs(plan.topMd - t72->md) < 1e-6)
    segment = "E3";
  else if (t73 && std::abs(plan.topMd - t73->md) < 1e-6)
    segment = "E4";

  // Web object semantics: anchor positions reuse the manual boundary object
  // untouched; interior positions reuse the old chain ids only when the
  // previous count matches and the id is not shared with another level.
  const int n = static_cast<int>(orchestrated.depths.size()) - 1;
  const bool reuseIds = static_cast<int>(plan.existing.size()) == n;
  std::map<double, const paleo::data::InterpretationBoundary *> atDepth;
  for (const auto &[position, id] : plan.anchorBoundaryIds) {
    const auto *boundary = boundaryById(well, id);
    if (boundary)
      atDepth[boundary->md] = boundary;
  }

  // Interior reuse candidates must be decided before orphan cleanup: a reused
  // webseq id stays alive and is updated in place, preserving object identity
  // across runs (crosswell links keep pointing at the same boundary).
  std::map<std::size_t, std::string> reuseAt;
  if (reuseIds)
    for (std::size_t i = 1; i < static_cast<std::size_t>(n) && i < plan.existingChainBoundaryIds.size(); ++i) {
      const std::string &old = plan.existingChainBoundaryIds[i];
      if (!plan.otherLevelEndpointIds.count(old))
        reuseAt[i] = old;
    }

  // Remove replaced cycles of this run's level inside the frame plus previous
  // algorithm cycles in the same segment, then orphan webseq boundaries.
  std::set<std::string> replacedIds(plan.replaceCycleIds.begin(), plan.replaceCycleIds.end());
  well.cycles.erase(std::remove_if(well.cycles.begin(), well.cycles.end(), [&](const auto &cycle) {
    if (replacedIds.count(cycle.id))
      return true;
    return cycle.segmentId == segment && cycle.source == "algorithm" && cycle.level == 4;
  }), well.cycles.end());
  {
    std::set<std::string> referenced;
    for (const auto &cycle : well.cycles) {
      referenced.insert(cycle.topBoundaryId);
      referenced.insert(cycle.bottomBoundaryId);
    }
    // Anchor/manual boundaries and reuse candidates are never erased here.
    std::set<std::string> anchorIds;
    for (const auto &[position, id] : plan.anchorBoundaryIds)
      anchorIds.insert(id);
    std::set<std::string> kept;
    for (const auto &[position, id] : reuseAt)
      kept.insert(id);
    well.boundaries.erase(std::remove_if(well.boundaries.begin(), well.boundaries.end(),
        [&](const auto &boundary) {
          return boundary.id.rfind("webseq-", 0) == 0 && !referenced.count(boundary.id) &&
              !anchorIds.count(boundary.id) && !kept.count(boundary.id);
        }), well.boundaries.end());
  }

  // Positional evidence: merged positions map back to their segment boundary
  // so drag-adjust snapping keeps candidate depths and confidence.
  std::vector<QJsonObject> evidenceByPosition(orchestrated.depths.size());
  {
    std::size_t offset = 0;
    for (std::size_t segmentIndex = 0; segmentIndex < orchestrated.segments.size(); ++segmentIndex) {
      const auto &segment = orchestrated.segments[segmentIndex];
      const auto count = segment.refinement.depths.size();
      for (std::size_t j = 0; j < count; ++j) {
        const std::size_t merged = offset + j;
        if (merged >= orchestrated.depths.size() || evidenceByPosition[merged].isEmpty() == false)
          continue;
        QJsonObject evidence;
        evidence["method"] = QString::fromStdString(segment.method);
        evidence["selector"] = QString::fromStdString(segment.refinement.selected);
        evidence["refined"] = segment.refinement.changed;
        evidence["segmentIndex"] = static_cast<int>(segmentIndex);
        if (j < segment.prediction.boundaries.size()) {
          const auto &boundary = segment.prediction.boundaries[j];
          evidence["confidence"] = boundary.confidence;
          QJsonArray alternatives;
          for (const auto &alternative : boundary.alternatives)
            alternatives.append(QJsonObject{{"depth", alternative.depth},
                                            {"probability", alternative.probability}});
          evidence["alternatives"] = alternatives;
        }
        evidenceByPosition[merged] = evidence;
      }
      offset += count > 0 ? count - 1 : 0;
    }
  }

  std::vector<std::string> ids;
  for (std::size_t i = 0; i < orchestrated.depths.size(); ++i) {
    const double depth = orchestrated.depths[i];
    const auto anchored = atDepth.find(depth);
    if (anchored != atDepth.end()) {
      ids.push_back(anchored->second->id);
      continue;
    }
    std::string id;
    const auto reused = reuseAt.find(i);
    if (reused != reuseAt.end())
      id = reused->second;
    if (id.empty()) {
      paleo::data::InterpretationBoundary boundary;
      boundary.id = "webseq-" + runId.toStdString() + "-b" + std::to_string(i);
      boundary.name = "";
      boundary.role = "cycle";
      boundary.md = boundary.originalMd = depth;
      boundary.source = "algorithm";
      boundary.status = "review";
      boundary.locked = false;
      if (!evidenceByPosition[i].isEmpty())
        boundary.evidenceJson = QJsonDocument(evidenceByPosition[i]).toJson(QJsonDocument::Compact).toStdString();
      ids.push_back(boundary.id);
      well.boundaries.push_back(std::move(boundary));
      continue;
    }
    // Reused interior id: update the existing boundary's depth in place.
    bool found = false;
    for (auto &boundary : well.boundaries) {
      if (boundary.id == id) {
        boundary.md = depth;
        boundary.originalMd = depth;
        boundary.source = "algorithm";
        boundary.status = "review";
        if (!evidenceByPosition[i].isEmpty())
          boundary.evidenceJson = QJsonDocument(evidenceByPosition[i]).toJson(QJsonDocument::Compact).toStdString();
        found = true;
        break;
      }
    }
    if (!found) {
      paleo::data::InterpretationBoundary boundary;
      boundary.id = id;
      boundary.role = "cycle";
      boundary.md = boundary.originalMd = depth;
      boundary.source = "algorithm";
      boundary.status = "review";
      well.boundaries.push_back(std::move(boundary));
    }
    ids.push_back(id);
  }

  for (int i = 0; i < n; ++i) {
    paleo::data::InterpretationCycle cycle;
    if (reuseIds && i < static_cast<int>(plan.existing.size())) {
      cycle = plan.existing[static_cast<std::size_t>(i)];
      if (plan.otherLevelEndpointIds.count(cycle.id))
        cycle.id.clear();
    }
    if (cycle.id.empty())
      cycle.id = "webseq-" + runId.toStdString() + "-c" + std::to_string(i);
    if (cycle.name.empty() || cycle.name.rfind("webseq-", 0) == 0)
      cycle.name = "SQ" + std::to_string(i + 1);
    cycle.segmentId = segment;
    cycle.level = 4;
    cycle.direction = i < static_cast<int>(orchestrated.signs.size())
        ? orchestrated.signs[static_cast<std::size_t>(i)] : 0;
    cycle.topBoundaryId = ids[static_cast<std::size_t>(i)];
    cycle.bottomBoundaryId = ids[static_cast<std::size_t>(i) + 1];
    cycle.source = "algorithm";
    cycle.status = "review";
    well.cycles.push_back(std::move(cycle));
  }
}

} // namespace paleo::stratigraphy_web

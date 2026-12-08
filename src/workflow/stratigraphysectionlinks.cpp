// 层：功能
#include "stratigraphysectionlinks.h"
#include "algorithms/stratigraphy/routing.h"

#include <QObject>

#include <algorithm>
#include <cmath>
#include <limits>
#include <map>
#include <unordered_set>

namespace paleo::stratigraphy_web {

namespace {

const data::WellInterpretation *findWell(const data::InterpretationDocument &document,
                                         long long wellId) {
  for (const auto &well : document.wells)
    if (well.wellId == wellId)
      return &well;
  return nullptr;
}

const data::InterpretationBoundary *boundaryById(const data::WellInterpretation &well,
                                                 const std::string &id) {
  for (const auto &boundary : well.boundaries)
    if (boundary.id == id)
      return &boundary;
  return nullptr;
}

const data::InterpretationCycle *cycleById(const data::WellInterpretation &well,
                                           const std::string &id) {
  for (const auto &cycle : well.cycles)
    if (cycle.id == id)
      return &cycle;
  return nullptr;
}

// Resolve one endpoint to its current display depth (and bottom depth + polarity
// when referencing a cycle). Returns NaN when the referenced object no longer
// exists so dangling links are preserved with explicit warning state.
double endpointMd(const data::WellInterpretation *well,
                  const data::InterpretationLinkEndpoint &endpoint,
                  std::string *objectName,
                  double *bottomMdOut = nullptr,
                  int *directionOut = nullptr) {
  if (!well)
    return std::numeric_limits<double>::quiet_NaN();
  if (endpoint.type == "depth")
    return endpoint.depth;
  if (endpoint.type == "boundaries") {
    if (const auto *boundary = boundaryById(*well, endpoint.objectId)) {
      if (objectName)
        *objectName = !boundary->name.empty() ? boundary->name : boundary->role;
      return boundary->md;
    }
    return std::numeric_limits<double>::quiet_NaN();
  }
  if (endpoint.type == "cycles") {
    if (const auto *cycle = cycleById(*well, endpoint.objectId)) {
      if (objectName)
        *objectName = cycle->name;
      if (directionOut && *directionOut == 0)
        *directionOut = cycle->direction;
      if (bottomMdOut) {
        if (const auto *bottom = boundaryById(*well, cycle->bottomBoundaryId))
          *bottomMdOut = bottom->md;
      }
      if (const auto *top = boundaryById(*well, cycle->topBoundaryId))
        return top->md;
    }
    return std::numeric_limits<double>::quiet_NaN();
  }
  return std::numeric_limits<double>::quiet_NaN();
}

int routePriority(const SectionLink &row) {
  if (row.source == QLatin1String("manual"))
    return row.status == QLatin1String("confirmed") ? 0 : 1;
  if (row.level == QLatin1String("horizon"))
    return 2;
  if (row.level == QLatin1String("L4"))
    return 3;
  if (row.level == QLatin1String("L3"))
    return 4;
  return 5;
}

void evaluatePairRoutingConflicts(std::vector<SectionLink> &rows) {
  std::vector<RouteRequest> requests;
  requests.reserve(rows.size() * 2);
  for (const auto &row : rows) {
    if (row.dangling || !std::isfinite(row.leftMd) || !std::isfinite(row.rightMd))
      continue;
    const int prio = routePriority(row);
    const std::string baseId = row.linkId.toStdString();
    requests.push_back({baseId, 0, 1, row.leftMd, row.rightMd, 0.0, 100.0, prio, 0.0});
    if (std::isfinite(row.leftBottomMd) && std::isfinite(row.rightBottomMd)) {
      requests.push_back(
          {baseId + "#bot", 0, 1, row.leftBottomMd, row.rightBottomMd, 0.0, 100.0, prio, 0.0});
    }
  }
  if (requests.size() < 2)
    return;
  const auto routing = planRoutes(requests);
  std::unordered_set<std::string> conflictingIds;
  for (const auto &c : routing.conflicts) {
    std::string id = c.id;
    const std::size_t suffixPos = id.rfind("#bot");
    if (suffixPos != std::string::npos && suffixPos + 4 == id.size())
      id.erase(suffixPos);
    conflictingIds.insert(std::move(id));
  }
  if (conflictingIds.empty())
    return;
  for (auto &row : rows) {
    if (conflictingIds.count(row.linkId.toStdString()) > 0) {
      row.conflict = true;
      if (row.reviewReason.isEmpty())
        row.reviewReason = QObject::tr("端点对应顺序冲突，连线留待复核；解释点未移动");
    }
  }
}

} // namespace

std::vector<SectionLink> resolveSectionLinks(
    const data::InterpretationDocument &document,
    long long leftWellId, long long rightWellId) {
  std::vector<SectionLink> result;
  const auto *leftWell = findWell(document, leftWellId);
  const auto *rightWell = findWell(document, rightWellId);
  if (!leftWell || !rightWell)
    return result;

  for (const auto &link : document.links) {
    const bool forward = link.left.wellId == leftWellId && link.right.wellId == rightWellId;
    const bool reverse = link.left.wellId == rightWellId && link.right.wellId == leftWellId;
    if (!forward && !reverse)
      continue;
    const auto &leftEndpoint = forward ? link.left : link.right;
    const auto &rightEndpoint = forward ? link.right : link.left;
    std::string leftName, rightName;
    double leftBottom = std::numeric_limits<double>::quiet_NaN();
    double rightBottom = std::numeric_limits<double>::quiet_NaN();
    int direction = 0;
    const double leftMd = endpointMd(leftWell, leftEndpoint, &leftName, &leftBottom, &direction);
    const double rightMd = endpointMd(rightWell, rightEndpoint, &rightName, &rightBottom, &direction);
    const bool leftMissing = !std::isfinite(leftMd);
    const bool rightMissing = !std::isfinite(rightMd);
    if (leftMissing && rightMissing)
      continue; // both endpoints gone: nothing meaningful left to display
    SectionLink row;
    row.leftMd = leftMd;
    row.rightMd = rightMd;
    row.leftBottomMd = leftBottom;
    row.rightBottomMd = rightBottom;
    row.direction = direction;
    row.score = link.score;
    row.dangling = link.dangling || leftMissing || rightMissing;
    row.status = QString::fromStdString(link.status);
    row.source = QString::fromStdString(link.source);
    const bool isHorizonLink =
        link.left.type == "boundaries" && link.right.type == "boundaries" &&
        (link.level == "horizon" || link.id.rfind("weblink-hor-", 0) == 0);
    row.level = isHorizonLink ? QStringLiteral("horizon") : QString::fromStdString(link.level);
    row.controlOffset = link.controlOffset;
    row.linkId = QString::fromStdString(link.id);
    row.reviewReason = QString::fromStdString(link.reviewReason);
    if (!link.name.empty())
      row.name = QString::fromStdString(link.name);
    else if (!leftName.empty())
      row.name = QString::fromStdString(leftName);
    else if (!rightName.empty())
      row.name = QString::fromStdString(rightName);
    else
      row.name = QString::fromStdString(link.id);
    result.push_back(std::move(row));
  }

  // Evaluate inter-well ordered-corridor crossing conflicts across all active
  // ties in this gap before sorting for paint and hit-testing.
  evaluatePairRoutingConflicts(result);

  // Manual priority: at equal left depth the manual link wins hit-testing and
  // band ordering. Unresolvable (NaN) endpoints sort behind finite depths so
  // dangling links never interleave into valid band geometry — and the
  // comparator stays a strict weak ordering (raw NaN comparison would not).
  const auto key = [](double md) {
    return std::isfinite(md) ? md : std::numeric_limits<double>::max();
  };
  std::stable_sort(result.begin(), result.end(), [&](const auto &a, const auto &b) {
    const double ka = key(a.leftMd), kb = key(b.leftMd);
    if (std::abs(ka - kb) > 1e-8)
      return ka < kb;
    if ((a.source == "manual") != (b.source == "manual"))
      return a.source == "manual";
    return ka < kb;
  });
  return result;
}

} // namespace paleo::stratigraphy_web

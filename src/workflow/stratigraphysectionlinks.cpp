// 层：功能
#include "stratigraphysectionlinks.h"

#include <algorithm>
#include <cmath>
#include <map>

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

// Resolve one endpoint to its current display depth. Returns NaN when the
// referenced object no longer exists (the durable link keeps the reference
// as dangling instead of being silently dropped).
double endpointMd(const data::WellInterpretation *well,
                  const data::InterpretationLinkEndpoint &endpoint,
                  std::string *objectName) {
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
      if (const auto *top = boundaryById(*well, cycle->topBoundaryId))
        return top->md;
    }
    return std::numeric_limits<double>::quiet_NaN();
  }
  return std::numeric_limits<double>::quiet_NaN();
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
    const double leftMd = endpointMd(leftWell, leftEndpoint, &leftName);
    const double rightMd = endpointMd(rightWell, rightEndpoint, &rightName);
    const bool leftMissing = !std::isfinite(leftMd);
    const bool rightMissing = !std::isfinite(rightMd);
    if (leftMissing && rightMissing)
      continue; // both endpoints gone: nothing meaningful left to display
    SectionLink row;
    row.leftMd = leftMd;
    row.rightMd = rightMd;
    row.dangling = link.dangling || leftMissing || rightMissing;
    row.status = QString::fromStdString(link.status);
    row.source = QString::fromStdString(link.source);
    row.level = QString::fromStdString(link.level);
    row.controlOffset = link.controlOffset;
    row.linkId = QString::fromStdString(link.id);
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

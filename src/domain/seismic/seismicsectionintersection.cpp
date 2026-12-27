// 层：数据
#include "domain/seismic/seismicsectionintersection.h"

#include <algorithm>
#include <cmath>

namespace paleo::seismicobj {
namespace {

constexpr double kEps = 1e-9;
constexpr double kDupTol = 1e-6;

bool optDoubleEqual(double a, double b) {
  const bool na = std::isnan(a);
  const bool nb = std::isnan(b);
  if (na || nb) return na == nb;
  return std::abs(a - b) <= kEps * std::max(1.0, std::max(std::abs(a), std::abs(b)));
}

QVector<double> ensuredCumulative(const SectionPlanarGeometry &geom) {
  if (geom.cumulativeDistancesM.size() == geom.polyline.size() && !geom.polyline.isEmpty()) {
    return geom.cumulativeDistancesM;
  }
  QVector<double> out;
  out.reserve(geom.polyline.size());
  double sum = 0.0;
  out.append(0.0);
  for (int i = 1; i < geom.polyline.size(); ++i) {
    const double dx = geom.polyline.at(i).first - geom.polyline.at(i - 1).first;
    const double dy = geom.polyline.at(i).second - geom.polyline.at(i - 1).second;
    const double seg = std::hypot(dx, dy);
    sum += std::isfinite(seg) ? seg : 0.0;
    out.append(sum);
  }
  return out;
}

bool segmentIntersect(const QPair<double, double> &a, const QPair<double, double> &b,
                      const QPair<double, double> &c, const QPair<double, double> &d,
                      double *outT, double *outU, double *outX, double *outY) {
  const double rx = b.first - a.first;
  const double ry = b.second - a.second;
  const double sx = d.first - c.first;
  const double sy = d.second - c.second;
  const double denom = rx * sy - ry * sx;
  if (std::abs(denom) <= kEps) {
    return false; // 平行或共线（交点不唯一，忽略）
  }
  const double qpx = c.first - a.first;
  const double qpy = c.second - a.second;
  const double t = (qpx * sy - qpy * sx) / denom;
  const double u = (qpx * ry - qpy * rx) / denom;
  if (t < -kEps || t > 1.0 + kEps || u < -kEps || u > 1.0 + kEps) {
    return false;
  }
  const double ct = std::clamp(t, 0.0, 1.0);
  const double cu = std::clamp(u, 0.0, 1.0);
  if (outT) *outT = ct;
  if (outU) *outU = cu;
  if (outX) *outX = a.first + ct * rx;
  if (outY) *outY = a.second + ct * ry;
  return true;
}

bool hasNearbyHit(const QVector<SectionIntersection> &hits, const QString &otherId,
                  double mapX, double mapY) {
  for (const auto &h : hits) {
    if (h.otherSectionId == otherId && std::hypot(h.mapX - mapX, h.mapY - mapY) <= kDupTol) {
      return true;
    }
  }
  return false;
}

} // namespace

bool SectionHorizonTieDiff::operator==(const SectionHorizonTieDiff &other) const {
  return horizonName == other.horizonName &&
         optDoubleEqual(thisTwtMs, other.thisTwtMs) &&
         optDoubleEqual(otherTwtMs, other.otherTwtMs) &&
         optDoubleEqual(deltaMs, other.deltaMs);
}

bool SectionIntersection::operator==(const SectionIntersection &other) const {
  return otherSectionId == other.otherSectionId &&
         otherSectionName == other.otherSectionName &&
         otherLineCode == other.otherLineCode &&
         optDoubleEqual(thisFrac, other.thisFrac) &&
         optDoubleEqual(thisDistanceM, other.thisDistanceM) &&
         optDoubleEqual(otherFrac, other.otherFrac) &&
         optDoubleEqual(otherDistanceM, other.otherDistanceM) &&
         optDoubleEqual(mapX, other.mapX) &&
         optDoubleEqual(mapY, other.mapY) &&
         horizonDiffs == other.horizonDiffs;
}

QVector<SectionHorizonTieDiff> computeHorizonTieDiffs(
    const QVector<SectionStratumAttribute> &thisStrata,
    const QVector<SectionStratumAttribute> &otherStrata) {
  QVector<SectionHorizonTieDiff> out;
  for (const auto &ts : thisStrata) {
    if (!std::isfinite(ts.avgTwtMs)) continue;
    const SectionStratumAttribute *match = nullptr;
    if (!ts.horizonId.isEmpty()) {
      for (const auto &os : otherStrata) {
        if (std::isfinite(os.avgTwtMs) && ts.horizonId == os.horizonId) { match = &os; break; }
      }
    }
    if (!match && !ts.name.isEmpty()) {
      for (const auto &os : otherStrata) {
        if (std::isfinite(os.avgTwtMs) && ts.name == os.name) { match = &os; break; }
      }
    }
    if (!match) continue;
    SectionHorizonTieDiff diff;
    diff.horizonName = !ts.name.isEmpty() ? ts.name : match->name;
    diff.thisTwtMs = ts.avgTwtMs;
    diff.otherTwtMs = match->avgTwtMs;
    diff.deltaMs = match->avgTwtMs - ts.avgTwtMs;
    out.append(diff);
  }
  return out;
}

QVector<SectionIntersection> computeSectionIntersections(
    const SeismicSectionObject &target,
    const QVector<SeismicSectionObject> &candidates,
    bool visibleOnMapOnly) {
  QVector<SectionIntersection> out;
  if (!target.planar.isValid()) return out;
  if (visibleOnMapOnly && !target.planar.visibleOnMap) return out;

  const QVector<double> targetCum = ensuredCumulative(target.planar);
  const double targetLen = targetCum.last();
  if (!(std::isfinite(targetLen) && targetLen > kEps)) return out;
  const QString targetCrs = target.planar.crs.trimmed();

  for (const auto &cand : candidates) {
    if (cand.id == target.id || !cand.planar.isValid()) continue;
    if (visibleOnMapOnly && !cand.planar.visibleOnMap) continue;
    const QString candCrs = cand.planar.crs.trimmed();
    // 禁止单侧声明 CRS、另一侧空 CRS 的混合求交，也不允许不同 CRS 求交。
    if (targetCrs.isEmpty() != candCrs.isEmpty() ||
        (!targetCrs.isEmpty() && targetCrs.compare(candCrs, Qt::CaseInsensitive) != 0)) {
      continue;
    }

    const QVector<double> candCum = ensuredCumulative(cand.planar);
    const double candLen = candCum.last();
    if (!(std::isfinite(candLen) && candLen > kEps)) continue;

    const auto tieDiffs = computeHorizonTieDiffs(target.strata, cand.strata);

    for (int i = 1; i < target.planar.polyline.size(); ++i) {
      const auto &a = target.planar.polyline.at(i - 1);
      const auto &b = target.planar.polyline.at(i);
      const double td0 = targetCum.at(i - 1);
      const double td1 = targetCum.at(i);

      for (int j = 1; j < cand.planar.polyline.size(); ++j) {
        const auto &c = cand.planar.polyline.at(j - 1);
        const auto &d = cand.planar.polyline.at(j);
        double t = 0.0, u = 0.0, ix = 0.0, iy = 0.0;
        if (!segmentIntersect(a, b, c, d, &t, &u, &ix, &iy)) continue;
        if (hasNearbyHit(out, cand.id, ix, iy)) continue;

        const double cd0 = candCum.at(j - 1);
        const double cd1 = candCum.at(j);
        const double thisDist = td0 + t * (td1 - td0);
        const double otherDist = cd0 + u * (cd1 - cd0);
        if (!std::isfinite(thisDist) || !std::isfinite(otherDist) ||
            !std::isfinite(ix) || !std::isfinite(iy)) {
          continue;
        }
        SectionIntersection hit;
        hit.otherSectionId = cand.id;
        hit.otherSectionName = cand.name;
        hit.otherLineCode = cand.lineCode;
        hit.thisDistanceM = thisDist;
        hit.thisFrac = std::clamp(thisDist / targetLen, 0.0, 1.0);
        hit.otherDistanceM = otherDist;
        hit.otherFrac = std::clamp(otherDist / candLen, 0.0, 1.0);
        hit.mapX = ix;
        hit.mapY = iy;
        hit.horizonDiffs = tieDiffs;
        out.append(hit);
      }
    }
  }

  std::sort(out.begin(), out.end(), [](const SectionIntersection &lhs,
                                       const SectionIntersection &rhs) {
    if (lhs.thisFrac != rhs.thisFrac) return lhs.thisFrac < rhs.thisFrac;
    return lhs.otherSectionId < rhs.otherSectionId;
  });
  return out;
}

} // namespace paleo::seismicobj

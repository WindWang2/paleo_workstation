// 层：数据
#include "domain/seismic/sectionmarkerstrat.h"

#include <QtMath>
#include <algorithm>
#include <cmath>

namespace paleo::seismicobj {
namespace {

struct HorizonHit {
  QString name;
  double twtMs = qQNaN();
};

} // namespace

SectionPointStratPosition inferMarkerStratPosition(const MarkerStratInferInput &in)
{
  SectionPointStratPosition out;
  out.frameworkAssetId = in.frameworkAssetId;
  out.frameworkVersionId = in.frameworkVersionId;
  out.schemeId = in.schemeId;
  out.revision = in.revision;
  out.boundUtc = in.boundUtc;
  out.mode = StratBindingMode::Unbound;
  out.stale = false;

  if (!std::isfinite(in.twtMs)) {
    return out;
  }

  QVector<HorizonHit> hits;
  hits.reserve(in.columnHorizons.size());
  for (const auto &h : in.columnHorizons) {
    if (h.horizonName.trimmed().isEmpty()) continue;
    if (!std::isfinite(h.twtMs)) continue;
    hits.push_back({h.horizonName.trimmed(), h.twtMs});
  }
  std::sort(hits.begin(), hits.end(), [](const HorizonHit &a, const HorizonHit &b) {
    if (a.twtMs == b.twtMs) return a.name < b.name;
    return a.twtMs < b.twtMs;
  });

  const HorizonHit *top = nullptr;
  const HorizonHit *bottom = nullptr;
  for (const auto &h : hits) {
    if (h.twtMs <= in.twtMs) top = &h;
    if (h.twtMs >= in.twtMs) {
      bottom = &h;
      break;
    }
  }
  // 若点恰好落在某层位上，top==bottom；相对位置记 0。
  if (top) {
    out.topHorizonName = top->name;
    out.topTwtMs = top->twtMs;
  }
  if (bottom) {
    out.bottomHorizonName = bottom->name;
    out.bottomTwtMs = bottom->twtMs;
  }
  if (top && bottom && std::isfinite(top->twtMs) && std::isfinite(bottom->twtMs)) {
    const double span = bottom->twtMs - top->twtMs;
    if (span > 1e-9) {
      out.relativePosition = std::clamp((in.twtMs - top->twtMs) / span, 0.0, 1.0);
    } else {
      out.relativePosition = 0.0;
    }
  }

  // 单元归属：优先用顶界面覆盖的叶子单元；0 个或多个则留空（无归属/歧义）。
  if (!in.mappingHorizons.isEmpty() && !out.topHorizonName.isEmpty()) {
    const QStringList units = SequenceFramework::unitsCoveringHorizon(
        in.framework, out.topHorizonName, in.mappingHorizons);
    if (units.size() == 1) {
      out.unitId = units.first();
    }
  }

  // 标志层：点 TWT 与某 MarkerBed 对应层位曲线在容差内。
  const double tol = std::max(0.0, in.markerBedToleranceMs);
  for (const auto &bed : in.framework.markers) {
    for (const auto &layerName : bed.layerNames) {
      for (const auto &h : hits) {
        if (h.name.compare(layerName, Qt::CaseInsensitive) != 0) continue;
        if (std::abs(h.twtMs - in.twtMs) <= tol) {
          out.markerBedId = bed.id;
          if (out.unitId.isEmpty() && !bed.unitId.isEmpty()) {
            out.unitId = bed.unitId;
          }
          break;
        }
      }
      if (!out.markerBedId.isEmpty()) break;
    }
    if (!out.markerBedId.isEmpty()) break;
  }

  if (!out.unitId.isEmpty())
    out.unitPath = SequenceFramework::unitPath(in.framework, out.unitId);
  // 只有确实推断出单元/上下层位之一才标 Auto；全无效输入保持 Unbound，
  // 避免「自动绑定但无任何单元/层位」覆盖既有点位绑定。
  if (!out.unitId.isEmpty() || !out.topHorizonName.isEmpty() ||
      !out.bottomHorizonName.isEmpty())
    out.mode = StratBindingMode::Auto;
  return out;
}

QString stratDisplayName(const SequenceFramework::Framework &fw,
                         const SectionPointStratPosition &strat,
                         const QString &fallbackStratumName)
{
  if (!strat.unitId.isEmpty()) {
    const QString path = SequenceFramework::unitPath(fw, strat.unitId);
    if (!path.isEmpty()) return path;
  }
  if (!strat.topHorizonName.isEmpty() || !strat.bottomHorizonName.isEmpty()) {
    if (strat.topHorizonName == strat.bottomHorizonName) return strat.topHorizonName;
    return QStringLiteral("%1–%2").arg(strat.topHorizonName, strat.bottomHorizonName);
  }
  return fallbackStratumName;
}

} // namespace paleo::seismicobj

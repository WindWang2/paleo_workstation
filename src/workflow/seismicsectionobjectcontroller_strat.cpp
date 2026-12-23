// 层：功能
#include "workflow/seismicsectionobjectcontroller.h"
#include "domain/seismic/sectionmarkerstrat.h"

#include <QDateTime>
#include <QStringList>

#include <algorithm>
#include <cmath>

namespace paleo::seismicobj {
namespace {

QString utcNowLocal()
{
  return QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs);
}

paleo::VoidResult okUnitLocal() { return paleo::VoidResult::ok({}); }

} // namespace

paleo::VoidResult SeismicSectionObjectController::rebindMarkerStratigraphy(
    const QString &sectionId, const QString &markerId,
    const QVector<MarkerHorizonColumnSample> &columnHorizons,
    const MarkerStratInferInput &ctxBase) {
  auto *existing = m_collection.findById(sectionId);
  if (!existing) {
    return paleo::VoidResult::error(QStringLiteral("seismic.section_not_found"),
                                    QStringLiteral("未找到目标剖面对象：%1").arg(sectionId));
  }
  const auto *oldMk = existing->findMarker(markerId);
  if (!oldMk) {
    return paleo::VoidResult::error(QStringLiteral("seismic.marker_not_found"),
                                    QStringLiteral("未找到点位标注：%1").arg(markerId));
  }
  if (oldMk->strat.mode == StratBindingMode::Manual && !oldMk->strat.stale) {
    // 手动绑定且未要求复核时，自动重算不覆盖。
    return okUnitLocal();
  }

  const SeismicSectionObject before = *existing;
  SeismicSectionObject copy = before;
  auto *mk = copy.findMarker(markerId);
  MarkerStratInferInput in = ctxBase;
  in.twtMs = mk->twtMs;
  in.columnHorizons = columnHorizons;
  if (in.boundUtc.isEmpty()) in.boundUtc = utcNowLocal();

  if (mk->strat.mode == StratBindingMode::Manual) {
    // stale 手动：只刷新上下界面/相对位置指纹，保留 unitId 等手动字段？
    // 按设计：手动不被自动覆盖；此处仅清除 stale 需用户确认——保持 Manual 原样。
    return okUnitLocal();
  }

  const SectionPointStratPosition inferred = inferMarkerStratPosition(in);
  mk->strat = inferred;
  const QString display = stratDisplayName(in.framework, inferred, mk->stratumName);
  if (!display.isEmpty()) mk->stratumName = display;
  mk->updatedUtc = utcNowLocal();
  copy.updatedUtc = mk->updatedUtc;

  const auto saved = persistSection(copy);
  if (!saved) return saved;
  m_collection.upsert(copy);
  recordUndo(QStringLiteral("推断点位地层位置 %1").arg(mk->name), copy.id, before, copy);
  emit sectionUpdated(copy.id);
  emit collectionChanged();
  return okUnitLocal();
}

paleo::VoidResult SeismicSectionObjectController::refreshMarkersStratigraphy(
    const QString &sectionId, const QVector<HorizonProfileSample> &horizons,
    const MarkerStratInferInput &ctxBase) {
  auto *existing = m_collection.findById(sectionId);
  if (!existing) {
    return paleo::VoidResult::error(QStringLiteral("seismic.section_not_found"),
                                    QStringLiteral("未找到目标剖面对象：%1").arg(sectionId));
  }
  if (existing->markers.isEmpty()) return okUnitLocal();

  const SeismicSectionObject before = *existing;
  SeismicSectionObject copy = before;
  bool any = false;
  const int traceCount = std::max(1, copy.profile.traceCount);

  for (auto &mk : copy.markers) {
    if (mk.strat.mode == StratBindingMode::Manual) {
      if (!mk.strat.stale) continue;
      // 手动且 stale：不自动覆盖，保持待复核。
      continue;
    }
    QVector<MarkerHorizonColumnSample> column;
    column.reserve(horizons.size());
    const int col = std::clamp(int(std::lround(mk.traceFrac * double(std::max(1, traceCount - 1)))),
                               0, traceCount - 1);
    for (const auto &hz : horizons) {
      MarkerHorizonColumnSample sample;
      sample.horizonName = hz.name.isEmpty() ? hz.horizonId : hz.name;
      if (col >= 0 && col < hz.twtMsSamples.size()) sample.twtMs = hz.twtMsSamples.at(col);
      column.push_back(sample);
    }
    MarkerStratInferInput in = ctxBase;
    in.twtMs = mk.twtMs;
    in.columnHorizons = column;
    if (in.boundUtc.isEmpty()) in.boundUtc = utcNowLocal();
    const SectionPointStratPosition inferred = inferMarkerStratPosition(in);
    if (mk.strat != inferred) {
      mk.strat = inferred;
      const QString display = stratDisplayName(in.framework, inferred, mk.stratumName);
      if (!display.isEmpty()) mk.stratumName = display;
      mk.updatedUtc = in.boundUtc;
      any = true;
    } else if (mk.strat.stale) {
      mk.strat.stale = false;
      any = true;
    }
  }

  if (!any) return okUnitLocal();
  copy.updatedUtc = utcNowLocal();
  const auto saved = persistSection(copy);
  if (!saved) return saved;
  m_collection.upsert(copy);
  recordUndo(QStringLiteral("刷新点位地层格架位置"), copy.id, before, copy);
  emit sectionUpdated(copy.id);
  emit collectionChanged();
  return okUnitLocal();
}

paleo::VoidResult SeismicSectionObjectController::bindMarkerStratigraphyManual(
    const QString &sectionId, const QString &markerId, SectionPointStratPosition strat) {
  auto *existing = m_collection.findById(sectionId);
  if (!existing) {
    return paleo::VoidResult::error(QStringLiteral("seismic.section_not_found"),
                                    QStringLiteral("未找到目标剖面对象：%1").arg(sectionId));
  }
  if (!existing->findMarker(markerId)) {
    return paleo::VoidResult::error(QStringLiteral("seismic.marker_not_found"),
                                    QStringLiteral("未找到点位标注：%1").arg(markerId));
  }
  const SeismicSectionObject before = *existing;
  SeismicSectionObject copy = before;
  auto *mk = copy.findMarker(markerId);
  strat.mode = StratBindingMode::Manual;
  strat.stale = false;
  if (strat.boundUtc.isEmpty()) strat.boundUtc = utcNowLocal();
  mk->strat = strat;
  mk->updatedUtc = strat.boundUtc;
  copy.updatedUtc = mk->updatedUtc;
  const auto saved = persistSection(copy);
  if (!saved) return saved;
  m_collection.upsert(copy);
  recordUndo(QStringLiteral("手动指定点位地层位置 %1").arg(mk->name), copy.id, before, copy);
  emit sectionUpdated(copy.id);
  emit collectionChanged();
  return okUnitLocal();
}


} // namespace paleo::seismicobj

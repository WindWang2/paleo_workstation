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

  const SeismicSectionObject before = *existing;
  SeismicSectionObject copy = before;
  auto *mk = copy.findMarker(markerId);
  MarkerStratInferInput in = ctxBase;
  in.twtMs = mk->twtMs;
  in.columnHorizons = columnHorizons;
  if (in.boundUtc.isEmpty()) in.boundUtc = utcNowLocal();

  if (mk->strat.mode == StratBindingMode::Manual) {
    // 手动绑定不被自动覆盖；重新推断视为来源复核，标记待复核。
    if (mk->strat.stale) return okUnitLocal();
    mk->strat.stale = true;
    mk->updatedUtc = utcNowLocal();
    copy.updatedUtc = mk->updatedUtc;
    const auto savedManual = persistSection(copy);
    if (!savedManual) return savedManual;
    m_collection.upsert(copy);
    recordUndo(QStringLiteral("点位地层位置待复核 %1").arg(mk->name), copy.id, before, copy);
    emit sectionUpdated(copy.id);
    emit collectionChanged();
    return okUnitLocal();
  }
  if (columnHorizons.isEmpty()) {
    // 没有层位曲线：不臆造绑定，只标待复核。
    if (mk->strat.stale || mk->strat.mode == StratBindingMode::Unbound) return okUnitLocal();
    mk->strat.stale = true;
    mk->updatedUtc = utcNowLocal();
    copy.updatedUtc = mk->updatedUtc;
    const auto savedNoCurve = persistSection(copy);
    if (!savedNoCurve) return savedNoCurve;
    m_collection.upsert(copy);
    recordUndo(QStringLiteral("点位地层位置待复核 %1").arg(mk->name), copy.id, before, copy);
    emit sectionUpdated(copy.id);
    emit collectionChanged();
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
  setMarkerStratigraphySource(sectionId, horizons, ctxBase);
  if (existing->markers.isEmpty()) return okUnitLocal();

  const SeismicSectionObject before = *existing;
  SeismicSectionObject copy = before;
  bool any = false;
  const int traceCount = std::max(1, copy.profile.traceCount);

  for (auto &mk : copy.markers) {
    if (mk.strat.mode == StratBindingMode::Manual) {
      // 层位/格架来源变化：手动绑定不覆盖，只标待复核。
      if (!mk.strat.stale) {
        mk.strat.stale = true;
        any = true;
      }
      continue;
    }
    if (horizons.isEmpty()) {
      if (mk.strat.mode == StratBindingMode::Auto && !mk.strat.stale) {
        mk.strat.stale = true;
        any = true;
      }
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
    const QString nowUtc = utcNowLocal();
    if (in.boundUtc.isEmpty()) in.boundUtc = nowUtc;
    const SectionPointStratPosition inferred = inferMarkerStratPosition(in);
    // 比较地质内容（不含每次都变的 boundUtc）：无实际变化不写库/不清重做栈。
    const auto sameContent = [](const SectionPointStratPosition &a,
                                const SectionPointStratPosition &b) {
      const auto sameNum = [](double x, double y) {
        return x == y || (qIsNaN(x) && qIsNaN(y));
      };
      return a.frameworkAssetId == b.frameworkAssetId &&
             a.frameworkVersionId == b.frameworkVersionId && a.unitId == b.unitId &&
             a.unitPath == b.unitPath && a.markerBedId == b.markerBedId &&
             a.topHorizonName == b.topHorizonName &&
             a.bottomHorizonName == b.bottomHorizonName &&
             sameNum(a.topTwtMs, b.topTwtMs) && sameNum(a.bottomTwtMs, b.bottomTwtMs) &&
             sameNum(a.relativePosition, b.relativePosition) && a.schemeId == b.schemeId &&
             a.revision == b.revision && a.mode == b.mode && a.stale == b.stale;
    };
    if (!sameContent(mk.strat, inferred)) {
      mk.strat = inferred;
      const QString display = stratDisplayName(in.framework, inferred, mk.stratumName);
      if (!display.isEmpty()) mk.stratumName = display;
      mk.updatedUtc = mk.strat.boundUtc.isEmpty() ? nowUtc : mk.strat.boundUtc;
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



void SeismicSectionObjectController::setMarkerStratigraphySource(
    const QString &sectionId, const QVector<HorizonProfileSample> &horizons,
    const MarkerStratInferInput &ctxBase) {
  if (horizons.isEmpty()) {
    m_markerStratSources.remove(sectionId); // 层位撤下即失效，不得用旧曲线洗白
    return;
  }
  MarkerStratSource src;
  src.horizons = horizons;
  src.ctx = ctxBase;
  m_markerStratSources.insert(sectionId, src);
}

void SeismicSectionObjectController::reconcileMarkerStratAfterMove(
    const SeismicSectionObject &before, SeismicSectionObject &after) const {
  const auto srcIt = m_markerStratSources.constFind(after.id);
  const bool haveSource = srcIt != m_markerStratSources.constEnd() && !srcIt->horizons.isEmpty();
  const int traceCount = std::max(1, after.profile.traceCount);
  auto same = [](double a, double b) {
    if (!std::isfinite(a) && !std::isfinite(b)) return true;
    return a == b;
  };
  for (auto &mk : after.markers) {
    const auto *old = before.findMarker(mk.id);
    if (!old) continue;
    const bool posChanged = !same(old->traceFrac, mk.traceFrac) || !same(old->twtMs, mk.twtMs);
    if (!posChanged) continue;
    if (old->strat.mode == StratBindingMode::Manual) {
      // 用户在同一次编辑里重新手动指定了地层位置：尊重手动结果。
      const bool manualReassigned = mk.strat.mode == StratBindingMode::Manual && mk.strat != old->strat && !mk.strat.stale;
      if (manualReassigned) continue;
      mk.strat = old->strat;
      mk.strat.stale = true;
    } else if (old->strat.mode == StratBindingMode::Auto) {
      if (mk.strat.mode == StratBindingMode::Manual && mk.strat != old->strat) continue;
      if (haveSource) {
        QVector<MarkerHorizonColumnSample> column;
        const int col = std::clamp(int(std::lround(mk.traceFrac * double(std::max(1, traceCount - 1)))),
                                   0, traceCount - 1);
        for (const auto &hz : srcIt->horizons) {
          MarkerHorizonColumnSample sample;
          sample.horizonName = hz.name.isEmpty() ? hz.horizonId : hz.name;
          if (col >= 0 && col < hz.twtMsSamples.size()) sample.twtMs = hz.twtMsSamples.at(col);
          column.push_back(sample);
        }
        MarkerStratInferInput in = srcIt->ctx;
        in.twtMs = mk.twtMs;
        in.columnHorizons = column;
        in.boundUtc = utcNowLocal();
        mk.strat = inferMarkerStratPosition(in);
        const QString display = stratDisplayName(in.framework, mk.strat, old->stratumName);
        if (!display.isEmpty()) mk.stratumName = display;
      } else {
        mk.strat = old->strat;
        mk.strat.stale = true;
      }
    }
  }
}

paleo::VoidResult SeismicSectionObjectController::markMarkersStratigraphyStale(const QString &sectionId) {
  auto *existing = m_collection.findById(sectionId);
  if (!existing) {
    return paleo::VoidResult::error(QStringLiteral("seismic.section_not_found"),
                                    QStringLiteral("未找到目标剖面对象：%1").arg(sectionId));
  }
  const SeismicSectionObject before = *existing;
  SeismicSectionObject copy = before;
  bool any = false;
  for (auto &mk : copy.markers) {
    if (mk.strat.mode == StratBindingMode::Unbound || mk.strat.stale) continue;
    mk.strat.stale = true;
    any = true;
  }
  m_markerStratSources.remove(sectionId); // 标待复核后不再保留可用推断源
  if (!any) return okUnitLocal();
  copy.updatedUtc = utcNowLocal();
  const auto saved = persistSection(copy);
  if (!saved) return saved;
  m_collection.upsert(copy);
  recordUndo(QStringLiteral("点位地层格架位置待复核"), copy.id, before, copy);
  emit sectionUpdated(copy.id);
  emit collectionChanged();
  return okUnitLocal();
}

} // namespace paleo::seismicobj

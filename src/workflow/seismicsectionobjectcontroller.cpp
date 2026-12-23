// 层：功能
#include "workflow/seismicsectionobjectcontroller.h"
#include "domain/seismic/sectionmarkerstrat.h"

#include "metadata/seismicsectionobjectstore.h"

#include <QDateTime>
#include <QSet>
#include <QUuid>

#include <algorithm>
#include <cmath>
#include <limits>

namespace paleo::seismicobj {
namespace {

constexpr int kMaxUndoDepth = 64;

QString newUuid() {
  return QUuid::createUuid().toString(QUuid::WithoutBraces);
}

QString utcNow() {
  return QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs);
}

paleo::VoidResult okUnit() { return paleo::VoidResult::ok({}); }

QString candidateLineCode(int index) {
  if (index >= 0 && index < 26) {
    const QChar ch(QLatin1Char(static_cast<char>('A' + index)));
    return QStringLiteral("%1-%1'").arg(ch);
  }
  return QStringLiteral("L%1").arg(index + 1);
}

void syncPlanarEndpointLabels(SectionPlanarGeometry &planar, const QString &lineCode) {
  const int dash = lineCode.indexOf(QLatin1Char('-'));
  if (dash > 0 && dash + 1 < lineCode.size() &&
      planar.startLabel == QLatin1String("A") &&
      planar.endLabel == QLatin1String("A'")) {
    planar.startLabel = lineCode.left(dash);
    planar.endLabel = lineCode.mid(dash + 1);
  }
}

bool computeSampleStats(const QVector<double> &samples, double *outAvg,
                        double *outMin, double *outMax, double *outCov) {
  if (samples.isEmpty()) return false;
  int valid = 0;
  double sum = 0.0;
  double minV = std::numeric_limits<double>::infinity();
  double maxV = -std::numeric_limits<double>::infinity();
  for (double v : samples) {
    if (!std::isfinite(v)) continue;
    sum += v;
    minV = std::min(minV, v);
    maxV = std::max(maxV, v);
    ++valid;
  }
  if (valid == 0) return false;
  if (outAvg) *outAvg = sum / double(valid);
  if (outMin) *outMin = minV;
  if (outMax) *outMax = maxV;
  if (outCov) *outCov = double(valid) / double(samples.size());
  return true;
}

} // namespace

SeismicSectionObjectController::SeismicSectionObjectController(QObject *parent)
    : QObject(parent) {}

void SeismicSectionObjectController::setStore(::metadata::SeismicSectionObjectStore *store) {
  m_store = store;
}

paleo::VoidResult SeismicSectionObjectController::loadFromStore() {
  if (!m_store) {
    clear();
    return okUnit();
  }
  auto loadedRes = m_store->loadAll();
  if (!loadedRes) {
    return paleo::VoidResult::error(loadedRes.code(), loadedRes.message(), loadedRes.context());
  }
  SeismicSectionCollection loaded = loadedRes.value();

  for (auto &sec : loaded.sections) {
    if (sec.planar.isValid() && sec.planar.cumulativeDistancesM.size() != sec.planar.polyline.size()) {
      sec.planar.recomputeMetrics();
    }
    for (auto &marker : sec.markers) {
      normalizeMarkerCoordinates(sec, marker);
    }
  }
  m_collection = std::move(loaded);
  if (!m_collection.findById(m_activeSectionId)) {
    m_activeSectionId = m_collection.sections.isEmpty() ? QString() : m_collection.sections.first().id;
    m_activeMarkerId.clear();
    m_activeZoneId.clear();
  }
  clearUndoHistory();
  emit collectionChanged();
  emit activeSectionChanged(m_activeSectionId);
  return okUnit();
}

void SeismicSectionObjectController::clear() {
  m_collection = SeismicSectionCollection{};
  m_activeSectionId.clear();
  m_activeMarkerId.clear();
  m_activeZoneId.clear();
  clearUndoHistory();
  emit collectionChanged();
  emit activeSectionChanged(QString());
  emit activeMarkerChanged(QString(), QString());
  emit activeZoneChanged(QString(), QString());
}

const SeismicSectionObject *SeismicSectionObjectController::activeSection() const {
  return m_collection.findById(m_activeSectionId);
}

const SeismicSectionObject *SeismicSectionObjectController::sectionById(const QString &sectionId) const {
  return m_collection.findById(sectionId);
}

paleo::Result<QString> SeismicSectionObjectController::createSection(SeismicSectionObject section) {
  if (section.id.isEmpty()) section.id = newUuid();
  if (section.name.trimmed().isEmpty()) {
    section.name = QStringLiteral("剖面对象_%1").arg(m_collection.sections.size() + 1);
  }
  if (section.lineCode.trimmed().isEmpty()) {
    section.lineCode = generateUniqueLineCode();
  }
  syncPlanarEndpointLabels(section.planar, section.lineCode);
  const QString now = utcNow();
  if (section.createdUtc.isEmpty()) section.createdUtc = now;
  section.updatedUtc = now;
  section.planar.recomputeMetrics();
  for (auto &s : section.strata) {
    if (s.id.isEmpty()) s.id = newUuid();
  }
  for (auto &m : section.markers) {
    if (m.id.isEmpty()) m.id = newUuid();
    normalizeMarkerCoordinates(section, m);
  }
  for (auto &z : section.zones) {
    if (z.id.isEmpty()) z.id = newUuid();
    z = z.normalized();
  }

  const auto saved = persistSection(section);
  if (!saved) {
    return paleo::Result<QString>::error(saved.code(), saved.message(), saved.context());
  }
  m_collection.upsert(section);
  m_activeSectionId = section.id;
  m_activeMarkerId.clear();
  m_activeZoneId.clear();
  recordUndo(QStringLiteral("新建剖面 %1").arg(section.name), section.id, std::nullopt, section);
  emit collectionChanged();
  emit sectionUpdated(section.id);
  emit activeSectionChanged(m_activeSectionId);
  return paleo::Result<QString>::ok(section.id);
}

paleo::VoidResult SeismicSectionObjectController::updateSection(const SeismicSectionObject &section) {
  const auto *existing = m_collection.findById(section.id);
  if (!existing) {
    return paleo::VoidResult::error(
        QStringLiteral("seismic.section_not_found"),
        QStringLiteral("未找到目标剖面对象：%1").arg(section.id));
  }
  const SeismicSectionObject before = *existing;
  SeismicSectionObject updated = section;
  updated.updatedUtc = utcNow();
  if (updated.createdUtc.isEmpty()) updated.createdUtc = updated.updatedUtc;
  updated.planar.recomputeMetrics();
  for (auto &m : updated.markers) normalizeMarkerCoordinates(updated, m);
  for (auto &z : updated.zones) z = z.normalized();

  const auto saved = persistSection(updated);
  if (!saved) return saved;
  m_collection.upsert(updated);
  recordUndo(QStringLiteral("更新剖面 %1").arg(updated.name), updated.id, before, updated);
  emit sectionUpdated(updated.id);
  emit collectionChanged();
  return okUnit();
}

paleo::VoidResult SeismicSectionObjectController::deleteSection(const QString &sectionId) {
  const auto *existing = m_collection.findById(sectionId);
  if (!existing) return okUnit();
  const SeismicSectionObject before = *existing;
  if (m_store) {
    const auto removed = m_store->removeSection(sectionId);
    if (!removed) return removed;
  }
  m_collection.remove(sectionId);
  recordUndo(QStringLiteral("删除剖面 %1").arg(before.name), sectionId, before, std::nullopt);
  if (m_activeSectionId == sectionId) {
    m_activeSectionId = m_collection.sections.isEmpty() ? QString() : m_collection.sections.first().id;
    m_activeMarkerId.clear();
    m_activeZoneId.clear();
    emit activeSectionChanged(m_activeSectionId);
    emit activeMarkerChanged(m_activeSectionId, m_activeMarkerId);
    emit activeZoneChanged(m_activeSectionId, m_activeZoneId);
  }
  emit collectionChanged();
  return okUnit();
}

paleo::VoidResult SeismicSectionObjectController::setSectionMapVisible(
    const QString &sectionId, bool visible) {
  const auto *existing = m_collection.findById(sectionId);
  if (!existing) {
    return paleo::VoidResult::error(
        QStringLiteral("seismic.section_not_found"),
        QStringLiteral("未找到目标剖面对象：%1").arg(sectionId));
  }
  if (existing->planar.visibleOnMap == visible) return okUnit();
  const SeismicSectionObject before = *existing;
  SeismicSectionObject copy = before;
  copy.planar.visibleOnMap = visible;
  copy.updatedUtc = utcNow();
  const auto saved = persistSection(copy);
  if (!saved) return saved;
  m_collection.upsert(copy);
  recordUndo(visible ? QStringLiteral("显示剖面测线 %1").arg(copy.name)
                     : QStringLiteral("隐藏剖面测线 %1").arg(copy.name),
             copy.id, before, copy);
  emit sectionUpdated(copy.id);
  emit collectionChanged();
  return okUnit();
}

paleo::VoidResult SeismicSectionObjectController::applySectionSnapshot(
    const SeismicSectionObject &snapshot, const QString &undoLabel) {
  const auto *existing = m_collection.findById(snapshot.id);
  std::optional<SeismicSectionObject> before =
      existing ? std::optional<SeismicSectionObject>(*existing) : std::nullopt;
  SeismicSectionObject copy = snapshot;
  copy.updatedUtc = utcNow();
  copy.planar.recomputeMetrics();
  for (auto &m : copy.markers) normalizeMarkerCoordinates(copy, m);
  for (auto &z : copy.zones) z = z.normalized();

  const auto saved = persistSection(copy);
  if (!saved) return saved;
  m_collection.upsert(copy);
  if (!undoLabel.isEmpty()) {
    recordUndo(undoLabel, copy.id, before, copy);
  }
  emit sectionUpdated(copy.id);
  emit collectionChanged();
  return okUnit();
}

void SeismicSectionObjectController::setActiveSection(const QString &sectionId) {
  if (m_activeSectionId == sectionId) return;
  if (!sectionId.isEmpty() && !m_collection.findById(sectionId)) return;
  m_activeSectionId = sectionId;
  const auto *sec = activeSection();
  if (!sec || !sec->findMarker(m_activeMarkerId)) {
    m_activeMarkerId.clear();
    emit activeMarkerChanged(m_activeSectionId, QString());
  }
  if (!sec || !sec->findZone(m_activeZoneId)) {
    m_activeZoneId.clear();
    emit activeZoneChanged(m_activeSectionId, QString());
  }
  emit activeSectionChanged(m_activeSectionId);
}

void SeismicSectionObjectController::activateSectionView(const QString &sectionId) {
  const auto *sec = m_collection.findById(sectionId);
  if (!sec) return;
  setActiveSection(sectionId);
  emit sectionActivationRequested(*sec);
}

paleo::Result<QString> SeismicSectionObjectController::upsertStratum(
    const QString &sectionId, SectionStratumAttribute stratum) {
  auto *existing = m_collection.findById(sectionId);
  if (!existing) {
    return paleo::Result<QString>::error(
        QStringLiteral("seismic.section_not_found"),
        QStringLiteral("未找到目标剖面对象：%1").arg(sectionId));
  }
  SeismicSectionObject before = *existing;
  SeismicSectionObject copy = before;
  if (stratum.id.isEmpty()) stratum.id = newUuid();
  bool replaced = false;
  for (auto &s : copy.strata) {
    if (s.id == stratum.id) {
      s = stratum;
      replaced = true;
      break;
    }
  }
  if (!replaced) copy.strata.append(stratum);
  copy.updatedUtc = utcNow();
  const auto saved = persistSection(copy);
  if (!saved) {
    return paleo::Result<QString>::error(saved.code(), saved.message(), saved.context());
  }
  m_collection.upsert(copy);
  recordUndo(replaced ? QStringLiteral("更新地层 %1").arg(stratum.name)
                      : QStringLiteral("新增地层 %1").arg(stratum.name),
             copy.id, before, copy);
  emit sectionUpdated(copy.id);
  emit collectionChanged();
  return paleo::Result<QString>::ok(stratum.id);
}

paleo::VoidResult SeismicSectionObjectController::removeStratum(
    const QString &sectionId, const QString &stratumId) {
  auto *existing = m_collection.findById(sectionId);
  if (!existing) {
    return paleo::VoidResult::error(
        QStringLiteral("seismic.section_not_found"),
        QStringLiteral("未找到目标剖面对象：%1").arg(sectionId));
  }
  SeismicSectionObject before = *existing;
  SeismicSectionObject copy = before;
  bool removed = false;
  for (int i = 0; i < copy.strata.size(); ++i) {
    if (copy.strata.at(i).id == stratumId) {
      copy.strata.removeAt(i);
      removed = true;
      break;
    }
  }
  if (!removed) return okUnit();
  copy.updatedUtc = utcNow();
  const auto saved = persistSection(copy);
  if (!saved) return saved;
  m_collection.upsert(copy);
  recordUndo(QStringLiteral("删除地层属性"), copy.id, before, copy);
  emit sectionUpdated(copy.id);
  emit collectionChanged();
  return okUnit();
}

paleo::VoidResult SeismicSectionObjectController::refreshStrataFromHorizons(
    const QString &sectionId, const QVector<HorizonProfileSample> &horizons) {
  auto *existing = m_collection.findById(sectionId);
  if (!existing) {
    return paleo::VoidResult::error(
        QStringLiteral("seismic.section_not_found"),
        QStringLiteral("未找到目标剖面对象：%1").arg(sectionId));
  }
  const SeismicSectionObject before = *existing;
  SeismicSectionObject copy = before;

  for (const auto &h : horizons) {
    double avg = qQNaN(), minV = qQNaN(), maxV = qQNaN(), cov = qQNaN();
    if (!computeSampleStats(h.twtMsSamples, &avg, &minV, &maxV, &cov)) continue;

    SectionStratumAttribute *target = nullptr;
    for (auto &s : copy.strata) {
      const bool idMatch = !h.horizonId.isEmpty() && s.horizonId == h.horizonId;
      const bool nameMatch = !h.name.isEmpty() && s.name == h.name;
      if (idMatch || nameMatch) {
        target = &s;
        break;
      }
    }
    if (!target) {
      SectionStratumAttribute added;
      added.id = newUuid();
      added.horizonId = h.horizonId;
      added.name = h.name;
      added.topHorizonName = h.name;
      if (!h.colorHex.isEmpty()) added.colorHex = h.colorHex;
      copy.strata.append(added);
      target = &copy.strata.last();
    } else {
      if (target->horizonId.isEmpty()) target->horizonId = h.horizonId;
      if (target->topHorizonName.isEmpty()) target->topHorizonName = h.name;
      if (!h.colorHex.isEmpty()) target->colorHex = h.colorHex;
    }
    target->avgTwtMs = avg;
    target->minTwtMs = minV;
    target->maxTwtMs = maxV;
    target->sampleCoverage = cov;
  }

  // 按平均 TWT 排序后为相邻层位回填估算时差厚度 thicknessMs。
  QVector<int> order;
  order.reserve(copy.strata.size());
  for (int i = 0; i < copy.strata.size(); ++i) {
    if (std::isfinite(copy.strata.at(i).avgTwtMs)) order.append(i);
  }
  std::sort(order.begin(), order.end(), [&](int a, int b) {
    return copy.strata.at(a).avgTwtMs < copy.strata.at(b).avgTwtMs;
  });
  for (int k = 0; k + 1 < order.size(); ++k) {
    auto &upper = copy.strata[order.at(k)];
    const auto &lower = copy.strata.at(order.at(k + 1));
    upper.thicknessMs = lower.avgTwtMs - upper.avgTwtMs;
    if (upper.bottomHorizonName.isEmpty()) upper.bottomHorizonName = lower.name;
  }

  copy.updatedUtc = utcNow();
  const auto saved = persistSection(copy);
  if (!saved) return saved;
  m_collection.upsert(copy);
  recordUndo(QStringLiteral("从层位刷新地层属性"), copy.id, before, copy);
  emit sectionUpdated(copy.id);
  emit collectionChanged();
  return okUnit();
}

paleo::Result<QString> SeismicSectionObjectController::addMarker(
    const QString &sectionId, SectionPointMarker marker) {
  auto *existing = m_collection.findById(sectionId);
  if (!existing) {
    return paleo::Result<QString>::error(
        QStringLiteral("seismic.section_not_found"),
        QStringLiteral("未找到目标剖面对象：%1").arg(sectionId));
  }
  const SeismicSectionObject before = *existing;
  SeismicSectionObject copy = before;
  if (marker.id.isEmpty()) marker.id = newUuid();
  if (marker.name.trimmed().isEmpty()) {
    marker.name = QStringLiteral("标注点_%1").arg(copy.markers.size() + 1);
  }
  const QString now = utcNow();
  if (marker.createdUtc.isEmpty()) marker.createdUtc = now;
  marker.updatedUtc = now;
  normalizeMarkerCoordinates(copy, marker, MarkerCoordDomain::Auto);
  copy.markers.append(marker);
  copy.updatedUtc = marker.updatedUtc;
  const auto saved = persistSection(copy);
  if (!saved) {
    return paleo::Result<QString>::error(saved.code(), saved.message(), saved.context());
  }
  m_collection.upsert(copy);
  m_activeSectionId = copy.id;
  m_activeMarkerId = marker.id;
  recordUndo(QStringLiteral("添加点位 %1").arg(marker.name), copy.id, before, copy);
  emit sectionUpdated(copy.id);
  emit collectionChanged();
  emit activeMarkerChanged(copy.id, marker.id);
  return paleo::Result<QString>::ok(marker.id);
}

paleo::VoidResult SeismicSectionObjectController::updateMarker(
    const QString &sectionId, const SectionPointMarker &marker, MarkerCoordDomain domain) {
  auto *existing = m_collection.findById(sectionId);
  if (!existing) {
    return paleo::VoidResult::error(
        QStringLiteral("seismic.section_not_found"),
        QStringLiteral("未找到目标剖面对象：%1").arg(sectionId));
  }
  const SeismicSectionObject before = *existing;
  SeismicSectionObject copy = before;
  SectionPointMarker normalized = marker;
  normalized.updatedUtc = utcNow();
  normalizeMarkerCoordinates(copy, normalized, domain);

  bool found = false;
  for (auto &m : copy.markers) {
    if (m.id == normalized.id) {
      const bool posChanged =
          !qFuzzyCompare(m.traceFrac, normalized.traceFrac) ||
          !qFuzzyCompare(m.twtMs, normalized.twtMs);
      if (posChanged && m.strat.mode == StratBindingMode::Manual) {
        normalized.strat = m.strat;
        normalized.strat.stale = true;
      } else if (posChanged && m.strat.mode == StratBindingMode::Auto) {
        // 位置变了：保留旧结果但标 stale，等组装根调用 refresh/rebind。
        normalized.strat = m.strat;
        normalized.strat.stale = true;
      } else if (!posChanged) {
        // 非位置编辑保留既有 strat（调用方未带 strat 时）。
        if (normalized.strat.mode == StratBindingMode::Unbound && m.strat.mode != StratBindingMode::Unbound)
          normalized.strat = m.strat;
      }
      m = normalized;
      found = true;
      break;
    }
  }
  if (!found) {
    return paleo::VoidResult::error(
        QStringLiteral("seismic.marker_not_found"),
        QStringLiteral("未找到点位标注：%1").arg(marker.id));
  }
  copy.updatedUtc = normalized.updatedUtc;
  const auto saved = persistSection(copy);
  if (!saved) return saved;
  m_collection.upsert(copy);
  recordUndo(QStringLiteral("更新点位 %1").arg(normalized.name), copy.id, before, copy);
  emit sectionUpdated(copy.id);
  emit collectionChanged();
  return okUnit();
}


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
    return okUnit();
  }

  const SeismicSectionObject before = *existing;
  SeismicSectionObject copy = before;
  auto *mk = copy.findMarker(markerId);
  MarkerStratInferInput in = ctxBase;
  in.twtMs = mk->twtMs;
  in.columnHorizons = columnHorizons;
  if (in.boundUtc.isEmpty()) in.boundUtc = utcNow();

  if (mk->strat.mode == StratBindingMode::Manual) {
    // stale 手动：只刷新上下界面/相对位置指纹，保留 unitId 等手动字段？
    // 按设计：手动不被自动覆盖；此处仅清除 stale 需用户确认——保持 Manual 原样。
    return okUnit();
  }

  const SectionPointStratPosition inferred = inferMarkerStratPosition(in);
  mk->strat = inferred;
  const QString display = stratDisplayName(in.framework, inferred, mk->stratumName);
  if (!display.isEmpty()) mk->stratumName = display;
  mk->updatedUtc = utcNow();
  copy.updatedUtc = mk->updatedUtc;

  const auto saved = persistSection(copy);
  if (!saved) return saved;
  m_collection.upsert(copy);
  recordUndo(QStringLiteral("推断点位地层位置 %1").arg(mk->name), copy.id, before, copy);
  emit sectionUpdated(copy.id);
  emit collectionChanged();
  return okUnit();
}

paleo::VoidResult SeismicSectionObjectController::refreshMarkersStratigraphy(
    const QString &sectionId, const QVector<HorizonProfileSample> &horizons,
    const MarkerStratInferInput &ctxBase) {
  auto *existing = m_collection.findById(sectionId);
  if (!existing) {
    return paleo::VoidResult::error(QStringLiteral("seismic.section_not_found"),
                                    QStringLiteral("未找到目标剖面对象：%1").arg(sectionId));
  }
  if (existing->markers.isEmpty()) return okUnit();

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
    if (in.boundUtc.isEmpty()) in.boundUtc = utcNow();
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

  if (!any) return okUnit();
  copy.updatedUtc = utcNow();
  const auto saved = persistSection(copy);
  if (!saved) return saved;
  m_collection.upsert(copy);
  recordUndo(QStringLiteral("刷新点位地层格架位置"), copy.id, before, copy);
  emit sectionUpdated(copy.id);
  emit collectionChanged();
  return okUnit();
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
  if (strat.boundUtc.isEmpty()) strat.boundUtc = utcNow();
  mk->strat = strat;
  mk->updatedUtc = strat.boundUtc;
  copy.updatedUtc = mk->updatedUtc;
  const auto saved = persistSection(copy);
  if (!saved) return saved;
  m_collection.upsert(copy);
  recordUndo(QStringLiteral("手动指定点位地层位置 %1").arg(mk->name), copy.id, before, copy);
  emit sectionUpdated(copy.id);
  emit collectionChanged();
  return okUnit();
}

paleo::VoidResult SeismicSectionObjectController::updateMarkerFromSection(
    const QString &sectionId, const SectionPointMarker &marker) {
  return updateMarker(sectionId, marker, MarkerCoordDomain::Section);
}

paleo::VoidResult SeismicSectionObjectController::updateMarkerFromMap(
    const QString &sectionId, const SectionPointMarker &marker) {
  return updateMarker(sectionId, marker, MarkerCoordDomain::Map);
}

paleo::VoidResult SeismicSectionObjectController::removeMarker(
    const QString &sectionId, const QString &markerId) {
  auto *existing = m_collection.findById(sectionId);
  if (!existing) {
    return paleo::VoidResult::error(
        QStringLiteral("seismic.section_not_found"),
        QStringLiteral("未找到目标剖面对象：%1").arg(sectionId));
  }
  const SeismicSectionObject before = *existing;
  SeismicSectionObject copy = before;
  bool removed = false;
  for (int i = 0; i < copy.markers.size(); ++i) {
    if (copy.markers.at(i).id == markerId) {
      copy.markers.removeAt(i);
      removed = true;
      break;
    }
  }
  if (!removed) return okUnit();
  copy.updatedUtc = utcNow();
  const auto saved = persistSection(copy);
  if (!saved) return saved;
  m_collection.upsert(copy);
  recordUndo(QStringLiteral("删除点位标注"), copy.id, before, copy);
  if (m_activeMarkerId == markerId) {
    m_activeMarkerId.clear();
    emit activeMarkerChanged(sectionId, QString());
  }
  emit sectionUpdated(copy.id);
  emit collectionChanged();
  return okUnit();
}

paleo::Result<QString> SeismicSectionObjectController::addZone(
    const QString &sectionId, SectionZoneAnnotation zone) {
  auto *existing = m_collection.findById(sectionId);
  if (!existing) {
    return paleo::Result<QString>::error(
        QStringLiteral("seismic.section_not_found"),
        QStringLiteral("未找到目标剖面对象：%1").arg(sectionId));
  }
  const SeismicSectionObject before = *existing;
  SeismicSectionObject copy = before;
  zone = zone.normalized();
  if (zone.id.isEmpty()) zone.id = newUuid();
  if (zone.name.trimmed().isEmpty()) {
    zone.name = QStringLiteral("异常带_%1").arg(copy.zones.size() + 1);
  }
  zone.updatedUtc = utcNow();
  copy.zones.append(zone);
  copy.updatedUtc = zone.updatedUtc;
  const auto saved = persistSection(copy);
  if (!saved) {
    return paleo::Result<QString>::error(saved.code(), saved.message(), saved.context());
  }
  m_collection.upsert(copy);
  m_activeSectionId = copy.id;
  m_activeZoneId = zone.id;
  recordUndo(QStringLiteral("添加区间 %1").arg(zone.name), copy.id, before, copy);
  emit sectionUpdated(copy.id);
  emit collectionChanged();
  emit activeZoneChanged(copy.id, zone.id);
  return paleo::Result<QString>::ok(zone.id);
}

paleo::VoidResult SeismicSectionObjectController::updateZone(
    const QString &sectionId, const SectionZoneAnnotation &zone) {
  auto *existing = m_collection.findById(sectionId);
  if (!existing) {
    return paleo::VoidResult::error(
        QStringLiteral("seismic.section_not_found"),
        QStringLiteral("未找到目标剖面对象：%1").arg(sectionId));
  }
  const SeismicSectionObject before = *existing;
  SeismicSectionObject copy = before;
  SectionZoneAnnotation normalized = zone.normalized();
  normalized.updatedUtc = utcNow();
  bool found = false;
  for (auto &z : copy.zones) {
    if (z.id == normalized.id) {
      z = normalized;
      found = true;
      break;
    }
  }
  if (!found) {
    return paleo::VoidResult::error(
        QStringLiteral("seismic.zone_not_found"),
        QStringLiteral("未找到区间标注：%1").arg(zone.id));
  }
  copy.updatedUtc = normalized.updatedUtc;
  const auto saved = persistSection(copy);
  if (!saved) return saved;
  m_collection.upsert(copy);
  recordUndo(QStringLiteral("更新区间 %1").arg(normalized.name), copy.id, before, copy);
  emit sectionUpdated(copy.id);
  emit collectionChanged();
  return okUnit();
}

paleo::VoidResult SeismicSectionObjectController::removeZone(
    const QString &sectionId, const QString &zoneId) {
  auto *existing = m_collection.findById(sectionId);
  if (!existing) {
    return paleo::VoidResult::error(
        QStringLiteral("seismic.section_not_found"),
        QStringLiteral("未找到目标剖面对象：%1").arg(sectionId));
  }
  const SeismicSectionObject before = *existing;
  SeismicSectionObject copy = before;
  bool removed = false;
  for (int i = 0; i < copy.zones.size(); ++i) {
    if (copy.zones.at(i).id == zoneId) {
      copy.zones.removeAt(i);
      removed = true;
      break;
    }
  }
  if (!removed) return okUnit();
  copy.updatedUtc = utcNow();
  const auto saved = persistSection(copy);
  if (!saved) return saved;
  m_collection.upsert(copy);
  recordUndo(QStringLiteral("删除区间标注"), copy.id, before, copy);
  if (m_activeZoneId == zoneId) {
    m_activeZoneId.clear();
    emit activeZoneChanged(sectionId, QString());
  }
  emit sectionUpdated(copy.id);
  emit collectionChanged();
  return okUnit();
}

void SeismicSectionObjectController::selectZone(const QString &sectionId, const QString &zoneId) {
  const auto *sec = m_collection.findById(sectionId);
  if (!sec || !sec->findZone(zoneId)) return;
  if (m_activeSectionId != sectionId) {
    m_activeSectionId = sectionId;
    emit activeSectionChanged(sectionId);
  }
  m_activeZoneId = zoneId;
  emit activeZoneChanged(sectionId, zoneId);
}

QVector<SectionIntersection> SeismicSectionObjectController::intersectionsForSection(
    const QString &sectionId, bool visibleOnMapOnly) const {
  const auto *target = m_collection.findById(sectionId);
  if (!target) return {};
  return computeSectionIntersections(*target, m_collection.sections, visibleOnMapOnly);
}

QString SeismicSectionObjectController::undoText() const {
  return m_undoStack.isEmpty() ? QString() : m_undoStack.last().description;
}

QString SeismicSectionObjectController::redoText() const {
  return m_redoStack.isEmpty() ? QString() : m_redoStack.last().description;
}

paleo::VoidResult SeismicSectionObjectController::undo() {
  if (m_undoStack.isEmpty()) return okUnit();
  UndoEntry entry = m_undoStack.last();
  const auto res = applyUndoEntry(entry, true);
  if (!res) return res;
  m_undoStack.removeLast();
  m_redoStack.append(std::move(entry));
  emit undoStateChanged();
  return okUnit();
}

paleo::VoidResult SeismicSectionObjectController::redo() {
  if (m_redoStack.isEmpty()) return okUnit();
  UndoEntry entry = m_redoStack.last();
  const auto res = applyUndoEntry(entry, false);
  if (!res) return res;
  m_redoStack.removeLast();
  m_undoStack.append(std::move(entry));
  emit undoStateChanged();
  return okUnit();
}

void SeismicSectionObjectController::clearUndoHistory() {
  if (m_undoStack.isEmpty() && m_redoStack.isEmpty()) return;
  m_undoStack.clear();
  m_redoStack.clear();
  emit undoStateChanged();
}

paleo::VoidResult SeismicSectionObjectController::applyUndoEntry(
    const UndoEntry &entry, bool isUndo) {
  const auto &target = isUndo ? entry.before : entry.after;
  if (!target.has_value()) {
    if (m_store) {
      const auto rm = m_store->removeSection(entry.sectionId);
      if (!rm) return rm;
    }
    m_collection.remove(entry.sectionId);
    if (m_activeSectionId == entry.sectionId) {
      m_activeSectionId =
          m_collection.sections.isEmpty() ? QString() : m_collection.sections.first().id;
      m_activeMarkerId.clear();
      m_activeZoneId.clear();
      emit activeSectionChanged(m_activeSectionId);
      emit activeMarkerChanged(m_activeSectionId, QString());
      emit activeZoneChanged(m_activeSectionId, QString());
    }
    emit collectionChanged();
    return okUnit();
  }
  const auto saved = persistSection(*target);
  if (!saved) return saved;
  m_collection.upsert(*target);
  if (m_activeSectionId == entry.sectionId) {
    if (!target->findMarker(m_activeMarkerId)) {
      m_activeMarkerId.clear();
      emit activeMarkerChanged(entry.sectionId, QString());
    }
    if (!target->findZone(m_activeZoneId)) {
      m_activeZoneId.clear();
      emit activeZoneChanged(entry.sectionId, QString());
    }
  }
  emit sectionUpdated(entry.sectionId);
  emit collectionChanged();
  return okUnit();
}

void SeismicSectionObjectController::recordUndo(
    const QString &description, const QString &sectionId,
    std::optional<SeismicSectionObject> before,
    std::optional<SeismicSectionObject> after) {
  m_redoStack.clear();
  m_undoStack.append(UndoEntry{description, sectionId, std::move(before), std::move(after)});
  if (m_undoStack.size() > kMaxUndoDepth) {
    m_undoStack.removeFirst();
  }
  emit undoStateChanged();
}

QString SeismicSectionObjectController::generateUniqueLineCode() const {
  QSet<QString> used;
  for (const auto &sec : m_collection.sections) {
    if (!sec.lineCode.isEmpty()) used.insert(sec.lineCode);
  }
  for (int i = 0; i < 1000; ++i) {
    const QString code = candidateLineCode(i);
    if (!used.contains(code)) return code;
  }
  return QStringLiteral("L%1").arg(m_collection.sections.size() + 1);
}

void SeismicSectionObjectController::selectMarker(const QString &sectionId, const QString &markerId) {
  const auto *sec = m_collection.findById(sectionId);
  if (!sec || !sec->findMarker(markerId)) return;
  if (m_activeSectionId != sectionId) {
    m_activeSectionId = sectionId;
    emit activeSectionChanged(sectionId);
  }
  m_activeMarkerId = markerId;
  emit activeMarkerChanged(sectionId, markerId);
}

void SeismicSectionObjectController::locateMarker(const QString &sectionId, const QString &markerId) {
  const auto *sec = m_collection.findById(sectionId);
  if (!sec) return;
  const auto *marker = sec->findMarker(markerId);
  if (!marker) return;

  selectMarker(sectionId, markerId);
  emit sectionPositionFocused(sectionId, marker->traceFrac, marker->distanceM, markerId);

  double mx = marker->mapX;
  double my = marker->mapY;
  if ((!std::isfinite(mx) || !std::isfinite(my)) && sec->planar.isValid()) {
    sec->planar.pointAtFraction(marker->traceFrac, &mx, &my);
  }
  if (std::isfinite(mx) && std::isfinite(my)) {
    emit mapFocusRequested(mx, my, sec->planar.crs);
  }
}

void SeismicSectionObjectController::onSectionCursorMoved(double traceFrac, double, double mapX, double mapY) {
  const auto *sec = activeSection();
  double x = mapX;
  double y = mapY;
  QString crs;
  if (sec) {
    crs = sec->planar.crs;
    if ((!std::isfinite(x) || !std::isfinite(y)) && sec->planar.isValid()) {
      sec->planar.pointAtFraction(traceFrac, &x, &y);
    }
  }
  if (std::isfinite(x) && std::isfinite(y)) {
    emit mapCursorPositionChanged(true, x, y, crs);
  } else {
    emit mapCursorPositionChanged(false, qQNaN(), qQNaN(), {});
  }
}

void SeismicSectionObjectController::onSectionCursorLeft() {
  emit mapCursorPositionChanged(false, qQNaN(), qQNaN(), {});
}

void SeismicSectionObjectController::onSectionPositionClicked(double traceFrac, double,
                                                              double mapX, double mapY) {
  const auto *sec = activeSection();
  double x = mapX;
  double y = mapY;
  QString crs;
  if (sec) {
    crs = sec->planar.crs;
    if ((!std::isfinite(x) || !std::isfinite(y)) && sec->planar.isValid()) {
      sec->planar.pointAtFraction(traceFrac, &x, &y);
    }
  }
  if (std::isfinite(x) && std::isfinite(y)) {
    emit mapFocusRequested(x, y, crs);
  }
}

void SeismicSectionObjectController::onMapPointHovered(double mapX, double mapY, double toleranceM) {
  const auto *sec = activeSection();
  if (!sec || !sec->planar.isValid() || !std::isfinite(mapX) || !std::isfinite(mapY)) {
    emit sectionCursorHighlightChanged(false, 0.0, 0.0);
    return;
  }
  double frac = 0.0;
  double distM = 0.0;
  double perpM = 0.0;
  if (sec->planar.projectMapPoint(mapX, mapY, &frac, &distM, &perpM) && perpM <= toleranceM) {
    emit sectionCursorHighlightChanged(true, frac, distM);
  } else {
    emit sectionCursorHighlightChanged(false, 0.0, 0.0);
  }
}

void SeismicSectionObjectController::onMapPointClicked(double mapX, double mapY, double toleranceM) {
  if (!std::isfinite(mapX) || !std::isfinite(mapY)) return;

  // 1. 优先命中可见的特殊点位标注
  QString bestSecId;
  QString bestMarkerId;
  double bestMarkerDist = toleranceM;
  double bestFrac = 0.0;
  double bestDistM = 0.0;

  for (const auto &sec : m_collection.sections) {
    for (const auto &m : sec.markers) {
      if (!m.visible || !std::isfinite(m.mapX) || !std::isfinite(m.mapY)) continue;
      const double d = std::hypot(mapX - m.mapX, mapY - m.mapY);
      if (d <= bestMarkerDist) {
        bestMarkerDist = d;
        bestSecId = sec.id;
        bestMarkerId = m.id;
        bestFrac = m.traceFrac;
        bestDistM = m.distanceM;
      }
    }
  }
  if (!bestMarkerId.isEmpty()) {
    selectMarker(bestSecId, bestMarkerId);
    emit sectionPositionFocused(bestSecId, bestFrac, bestDistM, bestMarkerId);
    return;
  }

  // 2. 否则命中最近的剖面平面测线
  double bestPerp = toleranceM;
  for (const auto &sec : m_collection.sections) {
    if (!sec.planar.isValid()) continue;
    double frac = 0.0;
    double distM = 0.0;
    double perpM = 0.0;
    if (sec.planar.projectMapPoint(mapX, mapY, &frac, &distM, &perpM) && perpM <= bestPerp) {
      bestPerp = perpM;
      bestSecId = sec.id;
      bestFrac = frac;
      bestDistM = distM;
    }
  }
  if (!bestSecId.isEmpty()) {
    setActiveSection(bestSecId);
    emit sectionPositionFocused(bestSecId, bestFrac, bestDistM, QString());
  }
}

paleo::VoidResult SeismicSectionObjectController::persistSection(const SeismicSectionObject &section) {
  if (!m_store) return okUnit();
  return m_store->saveSection(section);
}

void SeismicSectionObjectController::normalizeMarkerCoordinates(const SeismicSectionObject &section,
                                                                SectionPointMarker &marker,
                                                                MarkerCoordDomain domain) const {
  // 先处理 Map 域：平面坐标是权威输入，反投影得到 traceFrac。
  if (domain == MarkerCoordDomain::Map && section.planar.isValid() &&
      std::isfinite(marker.mapX) && std::isfinite(marker.mapY)) {
    double frac = 0.0;
    double d = 0.0;
    if (section.planar.projectMapPoint(marker.mapX, marker.mapY, &frac, &d)) {
      marker.traceFrac = frac;
      marker.distanceM = d;
    }
  } else if (section.profile.traceCount > 1 && marker.traceFrac <= 0.0 && marker.tracePos > 0.0) {
    marker.traceFrac = std::clamp(marker.tracePos / double(section.profile.traceCount - 1), 0.0, 1.0);
  }

  marker.traceFrac = std::clamp(marker.traceFrac, 0.0, 1.0);
  // 始终以 traceFrac 回写 tracePos，避免拖动后 tracePos 陈旧。
  if (section.profile.traceCount > 1) {
    marker.tracePos = marker.traceFrac * double(section.profile.traceCount - 1);
  }

  if (!section.planar.isValid()) return;

  if (domain == MarkerCoordDomain::Map) {
    return; // 平面权威路径已完成反投影
  }

  double x = qQNaN();
  double y = qQNaN();
  double d = 0.0;
  const bool havePlanar = section.planar.pointAtFraction(marker.traceFrac, &x, &y, &d);
  if (!havePlanar) return;

  if (domain == MarkerCoordDomain::Section || !std::isfinite(marker.mapX) ||
      !std::isfinite(marker.mapY)) {
    marker.mapX = x;
    marker.mapY = y;
  }
  // 无论是否保留画布逐道坐标，distanceM 都按当前 frac 对齐。
  marker.distanceM = d;
}

} // namespace paleo::seismicobj

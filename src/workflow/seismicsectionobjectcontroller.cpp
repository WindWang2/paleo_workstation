// 层：功能
#include "workflow/seismicsectionobjectcontroller.h"

#include "metadata/seismicsectionobjectstore.h"

#include <QDateTime>
#include <QUuid>

#include <algorithm>
#include <cmath>
#include <limits>

namespace paleo::seismicobj {
namespace {

QString newUuid() {
  return QUuid::createUuid().toString(QUuid::WithoutBraces);
}

QString utcNow() {
  return QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs);
}

paleo::VoidResult okVoid() {
  return paleo::VoidResult::ok(paleo::Unit{});
}

paleo::VoidResult voidError(const QString &code, const QString &message, QVariantMap context = {}) {
  return paleo::VoidResult::error(code, message, std::move(context));
}

template <typename T>
paleo::Result<T> valueError(const QString &code, const QString &message, QVariantMap context = {}) {
  return paleo::Result<T>::error(code, message, std::move(context));
}

template <typename T>
paleo::Result<T> valueErrorFrom(const paleo::VoidResult &result) {
  return valueError<T>(result.code(), result.message(), result.context());
}

QVariantMap sectionContext(const QString &sectionId) {
  return {{QStringLiteral("section_id"), sectionId}};
}

paleo::VoidResult missingSection(const QString &sectionId) {
  return voidError(QStringLiteral("seismic_section_object_missing"),
                   QStringLiteral("未找到目标剖面对象：%1").arg(sectionId), sectionContext(sectionId));
}

template <typename T>
paleo::Result<T> missingSectionValue(const QString &sectionId) {
  return valueError<T>(QStringLiteral("seismic_section_object_missing"),
                       QStringLiteral("未找到目标剖面对象：%1").arg(sectionId), sectionContext(sectionId));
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
    return okVoid();
  }
  const auto loaded = m_store->loadAll();
  if (!loaded)
    return voidError(loaded.code(), loaded.message(), loaded.context());

  SeismicSectionCollection collection = loaded.value();
  for (auto &sec : collection.sections) {
    if (sec.planar.isValid() && sec.planar.cumulativeDistancesM.size() != sec.planar.polyline.size()) {
      sec.planar.recomputeMetrics();
    }
    for (auto &marker : sec.markers) {
      normalizeMarkerCoordinates(sec, marker);
    }
  }
  m_collection = std::move(collection);
  if (!m_collection.findById(m_activeSectionId)) {
    m_activeSectionId = m_collection.sections.isEmpty() ? QString() : m_collection.sections.first().id;
    m_activeMarkerId.clear();
  }
  emit collectionChanged();
  emit activeSectionChanged(m_activeSectionId);
  return okVoid();
}

void SeismicSectionObjectController::clear() {
  m_collection = SeismicSectionCollection{};
  m_activeSectionId.clear();
  m_activeMarkerId.clear();
  emit collectionChanged();
  emit activeSectionChanged(QString());
  emit activeMarkerChanged(QString(), QString());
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

  const auto persisted = persistSection(section);
  if (!persisted) return valueErrorFrom<QString>(persisted);
  m_collection.upsert(section);
  m_activeSectionId = section.id;
  m_activeMarkerId.clear();
  emit collectionChanged();
  emit sectionUpdated(section.id);
  emit activeSectionChanged(m_activeSectionId);
  return paleo::Result<QString>::ok(section.id);
}

paleo::VoidResult SeismicSectionObjectController::updateSection(const SeismicSectionObject &section) {
  if (!m_collection.findById(section.id)) return missingSection(section.id);
  SeismicSectionObject updated = section;
  updated.updatedUtc = utcNow();
  if (updated.createdUtc.isEmpty()) updated.createdUtc = updated.updatedUtc;
  updated.planar.recomputeMetrics();
  for (auto &m : updated.markers) normalizeMarkerCoordinates(updated, m);

  const auto persisted = persistSection(updated);
  if (!persisted) return persisted;
  m_collection.upsert(updated);
  emit sectionUpdated(updated.id);
  emit collectionChanged();
  return okVoid();
}

paleo::VoidResult SeismicSectionObjectController::deleteSection(const QString &sectionId) {
  if (!m_collection.findById(sectionId)) return okVoid();
  if (m_store) {
    const auto removed = m_store->removeSection(sectionId);
    if (!removed) return removed;
  }
  m_collection.remove(sectionId);
  if (m_activeSectionId == sectionId) {
    m_activeSectionId = m_collection.sections.isEmpty() ? QString() : m_collection.sections.first().id;
    m_activeMarkerId.clear();
    emit activeSectionChanged(m_activeSectionId);
    emit activeMarkerChanged(m_activeSectionId, m_activeMarkerId);
  }
  emit collectionChanged();
  return okVoid();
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
  emit activeSectionChanged(m_activeSectionId);
}

void SeismicSectionObjectController::activateSectionView(const QString &sectionId) {
  const auto *sec = m_collection.findById(sectionId);
  if (!sec) return;
  setActiveSection(sectionId);
  emit sectionActivationRequested(*sec);
}

paleo::Result<QString> SeismicSectionObjectController::upsertStratum(const QString &sectionId,
                                                                         SectionStratumAttribute stratum) {
  auto *existing = m_collection.findById(sectionId);
  if (!existing) return missingSectionValue<QString>(sectionId);
  SeismicSectionObject copy = *existing;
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
  const auto persisted = persistSection(copy);
  if (!persisted) return valueErrorFrom<QString>(persisted);
  m_collection.upsert(copy);
  emit sectionUpdated(copy.id);
  emit collectionChanged();
  return paleo::Result<QString>::ok(stratum.id);
}

paleo::VoidResult SeismicSectionObjectController::removeStratum(const QString &sectionId,
                                                                    const QString &stratumId) {
  auto *existing = m_collection.findById(sectionId);
  if (!existing) return missingSection(sectionId);
  SeismicSectionObject copy = *existing;
  bool removed = false;
  for (int i = 0; i < copy.strata.size(); ++i) {
    if (copy.strata.at(i).id == stratumId) {
      copy.strata.removeAt(i);
      removed = true;
      break;
    }
  }
  if (!removed) return okVoid();
  copy.updatedUtc = utcNow();
  const auto persisted = persistSection(copy);
  if (!persisted) return persisted;
  m_collection.upsert(copy);
  emit sectionUpdated(copy.id);
  emit collectionChanged();
  return okVoid();
}

paleo::Result<QString> SeismicSectionObjectController::addMarker(const QString &sectionId,
                                                                    SectionPointMarker marker) {
  auto *existing = m_collection.findById(sectionId);
  if (!existing) return missingSectionValue<QString>(sectionId);
  SeismicSectionObject copy = *existing;
  if (marker.id.isEmpty()) marker.id = newUuid();
  if (marker.name.trimmed().isEmpty()) {
    marker.name = QStringLiteral("标注点_%1").arg(copy.markers.size() + 1);
  }
  normalizeMarkerCoordinates(copy, marker);
  copy.markers.append(marker);
  copy.updatedUtc = utcNow();
  const auto persisted = persistSection(copy);
  if (!persisted) return valueErrorFrom<QString>(persisted);
  m_collection.upsert(copy);
  m_activeSectionId = copy.id;
  m_activeMarkerId = marker.id;
  emit sectionUpdated(copy.id);
  emit collectionChanged();
  emit activeMarkerChanged(copy.id, marker.id);
  return paleo::Result<QString>::ok(marker.id);
}

paleo::VoidResult SeismicSectionObjectController::updateMarker(const QString &sectionId,
                                                                   const SectionPointMarker &marker) {
  auto *existing = m_collection.findById(sectionId);
  if (!existing) return missingSection(sectionId);
  SeismicSectionObject copy = *existing;
  SectionPointMarker normalized = marker;
  normalizeMarkerCoordinates(copy, normalized);

  bool found = false;
  for (auto &m : copy.markers) {
    if (m.id == normalized.id) {
      m = normalized;
      found = true;
      break;
    }
  }
  if (!found) {
    return voidError(QStringLiteral("seismic_section_object_marker_missing"),
                     QStringLiteral("未找到点位标注：%1").arg(marker.id),
                     {{QStringLiteral("section_id"), sectionId}, {QStringLiteral("marker_id"), marker.id}});
  }
  copy.updatedUtc = utcNow();
  const auto persisted = persistSection(copy);
  if (!persisted) return persisted;
  m_collection.upsert(copy);
  emit sectionUpdated(copy.id);
  emit collectionChanged();
  return okVoid();
}

paleo::VoidResult SeismicSectionObjectController::removeMarker(const QString &sectionId,
                                                                    const QString &markerId) {
  auto *existing = m_collection.findById(sectionId);
  if (!existing) return missingSection(sectionId);
  SeismicSectionObject copy = *existing;
  bool removed = false;
  for (int i = 0; i < copy.markers.size(); ++i) {
    if (copy.markers.at(i).id == markerId) {
      copy.markers.removeAt(i);
      removed = true;
      break;
    }
  }
  if (!removed) return okVoid();
  copy.updatedUtc = utcNow();
  const auto persisted = persistSection(copy);
  if (!persisted) return persisted;
  m_collection.upsert(copy);
  if (m_activeMarkerId == markerId) {
    m_activeMarkerId.clear();
    emit activeMarkerChanged(sectionId, QString());
  }
  emit sectionUpdated(copy.id);
  emit collectionChanged();
  return okVoid();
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
  if (!m_store) return okVoid();
  return m_store->saveSection(section);
}

void SeismicSectionObjectController::normalizeMarkerCoordinates(const SeismicSectionObject &section,
                                                                SectionPointMarker &marker) const {
  if (section.profile.traceCount > 1 && marker.traceFrac <= 0.0 && marker.tracePos > 0.0) {
    marker.traceFrac = std::clamp(marker.tracePos / double(section.profile.traceCount - 1), 0.0, 1.0);
  }
  marker.traceFrac = std::clamp(marker.traceFrac, 0.0, 1.0);
  if (section.profile.traceCount > 1 && marker.tracePos <= 0.0 && marker.traceFrac > 0.0) {
    marker.tracePos = marker.traceFrac * double(section.profile.traceCount - 1);
  }
  if (!section.planar.isValid()) return;

  if (!std::isfinite(marker.mapX) || !std::isfinite(marker.mapY)) {
    double x = qQNaN();
    double y = qQNaN();
    double d = 0.0;
    if (section.planar.pointAtFraction(marker.traceFrac, &x, &y, &d)) {
      marker.mapX = x;
      marker.mapY = y;
      if (marker.distanceM <= 0.0) marker.distanceM = d;
    }
  } else if (marker.distanceM <= 0.0 && marker.traceFrac <= 0.0) {
    double frac = 0.0;
    double d = 0.0;
    if (section.planar.projectMapPoint(marker.mapX, marker.mapY, &frac, &d)) {
      marker.traceFrac = frac;
      marker.distanceM = d;
      if (section.profile.traceCount > 1) {
        marker.tracePos = frac * double(section.profile.traceCount - 1);
      }
    }
  }
}

} // namespace paleo::seismicobj

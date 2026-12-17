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

} // namespace

SeismicSectionObjectController::SeismicSectionObjectController(QObject *parent)
    : QObject(parent) {}

void SeismicSectionObjectController::setStore(::metadata::SeismicSectionObjectStore *store) {
  m_store = store;
}

bool SeismicSectionObjectController::loadFromStore(QString *error) {
  if (!m_store) {
    clear();
    return true;
  }
  SeismicSectionCollection loaded;
  if (!m_store->loadAll(&loaded, error)) return false;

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
  }
  emit collectionChanged();
  emit activeSectionChanged(m_activeSectionId);
  return true;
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

QString SeismicSectionObjectController::createSection(SeismicSectionObject section, QString *error) {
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

  if (!persistSection(section, error)) return {};
  m_collection.upsert(section);
  m_activeSectionId = section.id;
  m_activeMarkerId.clear();
  emit collectionChanged();
  emit sectionUpdated(section.id);
  emit activeSectionChanged(m_activeSectionId);
  return section.id;
}

bool SeismicSectionObjectController::updateSection(const SeismicSectionObject &section, QString *error) {
  if (!m_collection.findById(section.id)) {
    if (error) *error = QStringLiteral("未找到目标剖面对象：%1").arg(section.id);
    return false;
  }
  SeismicSectionObject updated = section;
  updated.updatedUtc = utcNow();
  if (updated.createdUtc.isEmpty()) updated.createdUtc = updated.updatedUtc;
  updated.planar.recomputeMetrics();
  for (auto &m : updated.markers) normalizeMarkerCoordinates(updated, m);

  if (!persistSection(updated, error)) return false;
  m_collection.upsert(updated);
  emit sectionUpdated(updated.id);
  emit collectionChanged();
  return true;
}

bool SeismicSectionObjectController::deleteSection(const QString &sectionId, QString *error) {
  if (!m_collection.findById(sectionId)) return true;
  if (m_store && !m_store->removeSection(sectionId, error)) return false;
  m_collection.remove(sectionId);
  if (m_activeSectionId == sectionId) {
    m_activeSectionId = m_collection.sections.isEmpty() ? QString() : m_collection.sections.first().id;
    m_activeMarkerId.clear();
    emit activeSectionChanged(m_activeSectionId);
    emit activeMarkerChanged(m_activeSectionId, m_activeMarkerId);
  }
  emit collectionChanged();
  return true;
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

QString SeismicSectionObjectController::upsertStratum(const QString &sectionId,
                                                      SectionStratumAttribute stratum,
                                                      QString *error) {
  auto *existing = m_collection.findById(sectionId);
  if (!existing) {
    if (error) *error = QStringLiteral("未找到目标剖面对象：%1").arg(sectionId);
    return {};
  }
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
  if (!persistSection(copy, error)) return {};
  m_collection.upsert(copy);
  emit sectionUpdated(copy.id);
  emit collectionChanged();
  return stratum.id;
}

bool SeismicSectionObjectController::removeStratum(const QString &sectionId,
                                                   const QString &stratumId,
                                                   QString *error) {
  auto *existing = m_collection.findById(sectionId);
  if (!existing) return false;
  SeismicSectionObject copy = *existing;
  bool removed = false;
  for (int i = 0; i < copy.strata.size(); ++i) {
    if (copy.strata.at(i).id == stratumId) {
      copy.strata.removeAt(i);
      removed = true;
      break;
    }
  }
  if (!removed) return true;
  copy.updatedUtc = utcNow();
  if (!persistSection(copy, error)) return false;
  m_collection.upsert(copy);
  emit sectionUpdated(copy.id);
  emit collectionChanged();
  return true;
}

QString SeismicSectionObjectController::addMarker(const QString &sectionId,
                                                  SectionPointMarker marker,
                                                  QString *error) {
  auto *existing = m_collection.findById(sectionId);
  if (!existing) {
    if (error) *error = QStringLiteral("未找到目标剖面对象：%1").arg(sectionId);
    return {};
  }
  SeismicSectionObject copy = *existing;
  if (marker.id.isEmpty()) marker.id = newUuid();
  if (marker.name.trimmed().isEmpty()) {
    marker.name = QStringLiteral("标注点_%1").arg(copy.markers.size() + 1);
  }
  normalizeMarkerCoordinates(copy, marker);
  copy.markers.append(marker);
  copy.updatedUtc = utcNow();
  if (!persistSection(copy, error)) return {};
  m_collection.upsert(copy);
  m_activeSectionId = copy.id;
  m_activeMarkerId = marker.id;
  emit sectionUpdated(copy.id);
  emit collectionChanged();
  emit activeMarkerChanged(copy.id, marker.id);
  return marker.id;
}

bool SeismicSectionObjectController::updateMarker(const QString &sectionId,
                                                  const SectionPointMarker &marker,
                                                  QString *error) {
  auto *existing = m_collection.findById(sectionId);
  if (!existing) return false;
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
    if (error) *error = QStringLiteral("未找到点位标注：%1").arg(marker.id);
    return false;
  }
  copy.updatedUtc = utcNow();
  if (!persistSection(copy, error)) return false;
  m_collection.upsert(copy);
  emit sectionUpdated(copy.id);
  emit collectionChanged();
  return true;
}

bool SeismicSectionObjectController::removeMarker(const QString &sectionId,
                                                  const QString &markerId,
                                                  QString *error) {
  auto *existing = m_collection.findById(sectionId);
  if (!existing) return false;
  SeismicSectionObject copy = *existing;
  bool removed = false;
  for (int i = 0; i < copy.markers.size(); ++i) {
    if (copy.markers.at(i).id == markerId) {
      copy.markers.removeAt(i);
      removed = true;
      break;
    }
  }
  if (!removed) return true;
  copy.updatedUtc = utcNow();
  if (!persistSection(copy, error)) return false;
  m_collection.upsert(copy);
  if (m_activeMarkerId == markerId) {
    m_activeMarkerId.clear();
    emit activeMarkerChanged(sectionId, QString());
  }
  emit sectionUpdated(copy.id);
  emit collectionChanged();
  return true;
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

bool SeismicSectionObjectController::persistSection(const SeismicSectionObject &section, QString *error) {
  if (!m_store) return true;
  return m_store->saveSection(section, error);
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

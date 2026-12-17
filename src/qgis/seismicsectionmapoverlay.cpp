// 层：QGIS 封装
#include "qgis/seismicsectionmapoverlay.h"

#include "catalog/datacatalog.h"
#include "qgis/projectmapreference.h"

#include <QColor>
#include <QEvent>
#include <QMouseEvent>
#include <Qt>

#include <qgsgeometry.h>
#include <qgsmapcanvas.h>
#include <qgspointxy.h>
#include <qgsrectangle.h>
#include <qgsrubberband.h>
#include <qgsvertexmarker.h>

#include <algorithm>
#include <cmath>

namespace {

QgsCoordinateReferenceSystem resolveSectionCrs(const QString &crsText) {
  if (!crsText.trimmed().isEmpty()) {
    QgsCoordinateReferenceSystem crs(crsText);
    if (crs.isValid()) return crs;
  }
  return QgsCoordinateReferenceSystem::fromWkt(DataCatalog::localGridCrsWkt());
}

} // namespace

SeismicSectionMapOverlay::SeismicSectionMapOverlay(QgsMapCanvas *canvas, QObject *parent)
    : QObject(parent), m_canvas(canvas) {
  if (m_canvas) {
    if (QWidget *vp = m_canvas->viewport()) vp->installEventFilter(this);
    connect(m_canvas.data(), &QObject::destroyed, this, [this] {
      m_sectionBands.clear();
      m_markerItems.clear();
      m_cursorMarker = nullptr;
    });
  }
}

SeismicSectionMapOverlay::~SeismicSectionMapOverlay() {
  if (m_canvas) releaseGraphics();
}

void SeismicSectionMapOverlay::releaseGraphics() {
  for (auto *band : m_sectionBands) delete band;
  m_sectionBands.clear();
  for (auto *marker : m_markerItems) delete marker;
  m_markerItems.clear();
  delete m_cursorMarker;
  m_cursorMarker = nullptr;
}

void SeismicSectionMapOverlay::clear() {
  if (m_canvas) {
    for (auto *band : m_sectionBands) delete band;
    for (auto *marker : m_markerItems) delete marker;
  }
  m_sectionBands.clear();
  m_markerItems.clear();
  if (m_cursorMarker) m_cursorMarker->hide();
}

bool SeismicSectionMapOverlay::cursorMarkerVisible() const {
  return m_cursorMarker && m_cursorMarker->isVisible();
}

void SeismicSectionMapOverlay::setOverlayVisible(bool visible) {
  m_visible = visible;
  for (auto *band : m_sectionBands)
    if (band) band->setVisible(visible);
  for (auto *marker : m_markerItems)
    if (marker) marker->setVisible(visible);
}

void SeismicSectionMapOverlay::setSections(const paleo::seismicobj::SeismicSectionCollection &collection,
                                           const QString &activeSectionId,
                                           const QString &activeMarkerId) {
  if (!m_canvas) return;
  for (auto *band : m_sectionBands) delete band;
  m_sectionBands.clear();
  for (auto *marker : m_markerItems) delete marker;
  m_markerItems.clear();
  m_activeSectionCrs.clear();

  const auto destCrs = m_canvas->mapSettings().destinationCrs();
  const auto *activeSec = collection.findById(activeSectionId);
  if (activeSec) m_activeSectionCrs = activeSec->planar.crs;

  for (const auto &sec : collection.sections) {
    if (!sec.planar.isValid()) continue;
    QgsPolylineXY line;
    line.reserve(sec.planar.polyline.size());
    for (const auto &pt : sec.planar.polyline) {
      double cx = pt.first;
      double cy = pt.second;
      if (!sectionPointToCanvas(pt.first, pt.second, sec.planar.crs, &cx, &cy)) continue;
      line.append(QgsPointXY(cx, cy));
    }
    if (line.size() < 2) continue;

    auto *band = new QgsRubberBand(m_canvas, Qgis::GeometryType::Line);
    const bool isActive = (sec.id == activeSectionId);
    band->setColor(isActive ? QColor(QStringLiteral("#1B73D0")) : QColor(QStringLiteral("#5D6E80")));
    band->setWidth(isActive ? 3 : 2);
    band->setLineStyle(isActive ? Qt::SolidLine : Qt::DashLine);
    band->setToGeometry(QgsGeometry::fromPolylineXY(line), destCrs);
    band->setVisible(m_visible);
    m_sectionBands.insert(sec.id, band);
  }

  for (const auto &sec : collection.sections) {
    const bool fromActive = (sec.id == activeSectionId);
    for (const auto &m : sec.markers) {
      if (!m.visible || !std::isfinite(m.mapX) || !std::isfinite(m.mapY)) continue;
      double cx = m.mapX;
      double cy = m.mapY;
      if (!sectionPointToCanvas(m.mapX, m.mapY, sec.planar.crs, &cx, &cy)) continue;

      auto *vm = new QgsVertexMarker(m_canvas);
      const bool selected = (fromActive && m.id == activeMarkerId);
      const QColor baseColor(m.colorHex.isEmpty() ? QStringLiteral("#F29900") : m.colorHex);
      vm->setIconType(selected ? QgsVertexMarker::ICON_BOX : QgsVertexMarker::ICON_CIRCLE);
      vm->setColor(selected ? QColor(QStringLiteral("#E53935")) : baseColor);
      vm->setFillColor(selected ? QColor(QStringLiteral("#E53935")) : QColor(Qt::white));
      vm->setIconSize(selected ? 15 : (fromActive ? 11 : 8));
      vm->setPenWidth(selected ? 3 : 2);
      vm->setCenter(QgsPointXY(cx, cy));
      vm->setVisible(m_visible);
      m_markerItems.append(vm);
    }
  }
}

void SeismicSectionMapOverlay::setSectionCursor(bool visible, double mapX, double mapY,
                                                const QString &crs) {
  if (!m_canvas) return;
  if (!visible || !std::isfinite(mapX) || !std::isfinite(mapY)) {
    if (m_cursorMarker) m_cursorMarker->hide();
    return;
  }
  double cx = mapX;
  double cy = mapY;
  if (!sectionPointToCanvas(mapX, mapY, crs, &cx, &cy)) {
    if (m_cursorMarker) m_cursorMarker->hide();
    return;
  }
  if (!m_cursorMarker) {
    m_cursorMarker = new QgsVertexMarker(m_canvas);
    m_cursorMarker->setIconType(QgsVertexMarker::ICON_X);
    m_cursorMarker->setColor(QColor(QStringLiteral("#1B73D0")));
    m_cursorMarker->setIconSize(14);
    m_cursorMarker->setPenWidth(2);
  }
  m_cursorMarker->setCenter(QgsPointXY(cx, cy));
  m_cursorMarker->show();
}

void SeismicSectionMapOverlay::focusMapPoint(double mapX, double mapY, const QString &crs) {
  if (!m_canvas || !std::isfinite(mapX) || !std::isfinite(mapY)) return;
  double cx = mapX;
  double cy = mapY;
  if (!sectionPointToCanvas(mapX, mapY, crs, &cx, &cy)) return;
  m_canvas->setCenter(QgsPointXY(cx, cy));
  m_canvas->refresh();
}

void SeismicSectionMapOverlay::focusSectionExtent(const paleo::seismicobj::SeismicSectionObject &section) {
  if (!m_canvas || !section.planar.isValid()) return;
  QgsPolylineXY pts;
  for (const auto &pt : section.planar.polyline) {
    double cx = pt.first;
    double cy = pt.second;
    if (sectionPointToCanvas(pt.first, pt.second, section.planar.crs, &cx, &cy)) {
      pts.append(QgsPointXY(cx, cy));
    }
  }
  if (pts.isEmpty()) return;
  const QgsGeometry geom = QgsGeometry::fromPolylineXY(pts);
  QgsRectangle box = geom.boundingBox();
  const double pad = std::max(50.0, std::max(box.width(), box.height()) * 0.15);
  box.grow(pad);
  m_canvas->setExtent(box);
  m_canvas->refresh();
}

bool SeismicSectionMapOverlay::eventFilter(QObject *watched, QEvent *event) {
  if (!m_canvas || !m_visible || watched != m_canvas->viewport()) {
    return QObject::eventFilter(watched, event);
  }
  switch (event->type()) {
    case QEvent::MouseButtonPress: {
      auto *me = static_cast<QMouseEvent *>(event);
      if (me->button() == Qt::LeftButton) {
        m_pressing = true;
        m_pressPos = me->pos();
      }
      break;
    }
    case QEvent::MouseMove: {
      auto *me = static_cast<QMouseEvent *>(event);
      double sx = 0.0, sy = 0.0, tol = 0.0;
      if (mapPointToSectionCrs(me->pos(), &sx, &sy, &tol)) {
        emit mapPointHovered(sx, sy, tol);
      }
      break;
    }
    case QEvent::Leave:
      m_pressing = false;
      emit mapHoverLeft();
      break;
    case QEvent::MouseButtonRelease: {
      auto *me = static_cast<QMouseEvent *>(event);
      if (m_pressing && me->button() == Qt::LeftButton) {
        m_pressing = false;
        if ((me->pos() - m_pressPos).manhattanLength() <= 4) {
          double sx = 0.0, sy = 0.0, tol = 0.0;
          if (mapPointToSectionCrs(me->pos(), &sx, &sy, &tol)) {
            emit mapPointClicked(sx, sy, tol);
          }
        }
      }
      break;
    }
    default:
      break;
  }
  return false;
}

bool SeismicSectionMapOverlay::mapPointToSectionCrs(const QPoint &widgetPos, double *outX,
                                                    double *outY, double *outTolM) const {
  if (!m_canvas || !m_canvas->getCoordinateTransform()) return false;
  const QgsPointXY canvasPt = m_canvas->getCoordinateTransform()->toMapCoordinates(widgetPos);
  const auto canvasCrs = m_canvas->mapSettings().destinationCrs();
  const auto secCrs = resolveSectionCrs(m_activeSectionCrs);
  QgsPointXY mapped = canvasPt;
  if (canvasCrs.isValid() && secCrs.isValid()) {
    if (!paleo::mapreference::transformPoint(m_canvas, canvasPt, canvasCrs, secCrs, &mapped)) {
      return false;
    }
  }
  if (outX) *outX = mapped.x();
  if (outY) *outY = mapped.y();
  if (outTolM) {
    const double mupp = m_canvas->mapUnitsPerPixel();
    *outTolM = std::max(10.0, (mupp > 0.0 && std::isfinite(mupp)) ? 14.0 * mupp : 50.0);
  }
  return true;
}

bool SeismicSectionMapOverlay::sectionPointToCanvas(double x, double y, const QString &crs,
                                                    double *outX, double *outY) const {
  if (!m_canvas || !std::isfinite(x) || !std::isfinite(y)) return false;
  const auto destCrs = m_canvas->mapSettings().destinationCrs();
  QgsPointXY mapped(x, y);
  if (destCrs.isValid()) {
    if (!paleo::mapreference::transformPoint(m_canvas, mapped, resolveSectionCrs(crs), destCrs, &mapped)) {
      return false;
    }
  }
  if (outX) *outX = mapped.x();
  if (outY) *outY = mapped.y();
  return true;
}

// 层：QGIS 封装
#include "mapcanvaslink.h"
#include <QScopedValueRollback>
#include <cmath>
#include <qgscoordinatetransform.h>
#include <qgsexception.h>
#include <qgsmapcanvas.h>
#include <qgsrubberband.h>
MapCanvasLink::MapCanvasLink(QgsMapCanvas *main, QgsMapCanvas *reference,
                             QObject *parent, bool enabled)
    : QObject(parent), m_main(main), m_reference(reference), m_enabled(enabled) {
  auto connectCanvas = [this](QgsMapCanvas *source, QgsMapCanvas *target) {
    connect(source, &QgsMapCanvas::extentsChanged, this,
            [this, source, target] { sync(source, target); });
    connect(source, &QgsMapCanvas::destinationCrsChanged, this,
            [this, source, target] { sync(source, target); });
    connect(source, &QgsMapCanvas::xyCoordinates, this,
            [this, source, target](const QgsPointXY &p) {
              cursor(source, target, p);
            });
  };
  connectCanvas(main, reference);
  connectCanvas(reference, main);
  // Markers must be released while each scene still exists.
  connect(main, &QObject::destroyed, this, [this] {
    delete m_mainMarker.data();
    m_mainMarker = nullptr;
    m_enabled = false;
  });
  connect(reference, &QObject::destroyed, this, [this] {
    delete m_referenceMarker.data();
    m_referenceMarker = nullptr;
    m_enabled = false;
  });
  sync(main, reference);
}
MapCanvasLink::~MapCanvasLink() { setEnabled(false); }
void MapCanvasLink::setEnabled(bool enabled) {
  m_enabled = enabled;
  if (!enabled) {
    delete m_mainMarker.data();
    m_mainMarker = nullptr;
    delete m_referenceMarker.data();
    m_referenceMarker = nullptr;
  } else if (m_main && m_reference)
    sync(m_main, m_reference);
}
void MapCanvasLink::sync(QgsMapCanvas *source, QgsMapCanvas *target) {
  if (!m_enabled || m_syncing || !m_main || !m_reference)
    return;
  // 联动打开时只认主画布。证据画布变大小或被拖动，不能把范围写回主图。
  if (source != m_main) {
    sync(m_main, m_reference);
    return;
  }
  QScopedValueRollback<bool> guard(m_syncing, true);
  Q_UNUSED(target);
  const double mupp = m_main->mapUnitsPerPixel();
  const QgsPointXY center = m_main->extent().center();
  QgsRectangle extent;
  if (mupp > 0.0 && std::isfinite(mupp) && m_reference->width() > 1 &&
      m_reference->height() > 1) {
    const double halfW = m_reference->width() * mupp / 2.0;
    const double halfH = m_reference->height() * mupp / 2.0;
    extent = QgsRectangle(center.x() - halfW, center.y() - halfH, center.x() + halfW,
                          center.y() + halfH);
  } else {
    extent = m_main->extent();
  }
  try {
    const auto srcCrs = m_main->mapSettings().destinationCrs();
    const auto dstCrs = m_reference->mapSettings().destinationCrs();
    if (srcCrs != dstCrs) {
      if (!srcCrs.isValid() || !dstCrs.isValid())
        return;
      QgsCoordinateTransform transform(srcCrs, dstCrs,
                                       m_main->mapSettings().transformContext());
      if (!transform.isValid())
        return;
      extent = transform.transformBoundingBox(extent);
    }
  } catch (const QgsCsException &) {
    return;
  }
  if (!extent.isEmpty() && extent.isFinite()) {
    m_reference->setExtent(extent);
    m_reference->refresh();
  }
}
void MapCanvasLink::cursor(QgsMapCanvas *source, QgsMapCanvas *target,
                           const QgsPointXY &point) {
  if (!m_enabled || !m_main || !m_reference)
    return;
  auto &marker = target == m_main ? m_mainMarker : m_referenceMarker;
  const auto hideMarker = [&marker]() {
    if (marker)
      marker->reset(Qgis::GeometryType::Point);
  };
  auto p = point;
  try {
    const auto srcCrs = source->mapSettings().destinationCrs();
    const auto dstCrs = target->mapSettings().destinationCrs();
    if (srcCrs != dstCrs) {
      if (!srcCrs.isValid() || !dstCrs.isValid()) {
        hideMarker();
        return;
      }
      QgsCoordinateTransform transform(srcCrs, dstCrs,
                                       source->mapSettings().transformContext());
      if (!transform.isValid()) {
        hideMarker();
        return;
      }
      p = transform.transform(point);
    }
  } catch (const QgsCsException &) {
    hideMarker();
    return;
  }
  if (!std::isfinite(p.x()) || !std::isfinite(p.y())) {
    hideMarker();
    return;
  }
  if (!marker) {
    marker = new QgsRubberBand(target, Qgis::GeometryType::Point);
    marker->setIcon(QgsRubberBand::ICON_CROSS);
    marker->setColor(QColor("#E53935"));
    marker->setIconSize(12);
    marker->setWidth(2);
  }
  marker->reset(Qgis::GeometryType::Point);
  marker->addPoint(p);
}

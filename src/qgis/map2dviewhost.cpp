// 层：QGIS 封装
#include "map2dviewhost.h"

#include "onlinebasemap.h"
#include "onlinebasemap_canvas.h"
#include "projectmapreference.h"
#include "projectmapreference_canvas.h"
#include "qgiscanvascontroller.h"
#include "qgisauxiliarylayerhelper.h"
#include "qgisprojectservice.h"
#include "../catalog/datacatalog.h"

#include <QColor>
#include <QDropEvent>
#include <QMouseEvent>
#include <qgsfeature.h>
#include <qgsfeaturerequest.h>
#include <qgsgeometry.h>
#include <qgsvectorlayer.h>
#include <QEvent>
#include <QScopedValueRollback>
#include <QSet>
#include <QVBoxLayout>

#include <qgscoordinatereferencesystem.h>
#include <qgscoordinatetransform.h>
#include <qgsexception.h>
#include <qgslayertree.h>
#include <qgslayertreemapcanvasbridge.h>
#include <qgslayertreemodel.h>
#include <qgsmapcanvas.h>
#include <qgsmaplayer.h>
#include <qgsmapsettings.h>
#include <qgsmapthemecollection.h>
#include <qgsmaptoolpan.h>
#include <qgspointxy.h>
#include <qgsproject.h>
#include <qgsrectangle.h>
#include <qgsrubberband.h>

#include <algorithm>
#include <cmath>
#include <limits>

namespace {

QgsRectangle defaultLocalGridExtent(QgsMapCanvas *canvas) {
  const auto grid = QgsCoordinateReferenceSystem::fromWkt(DataCatalog::localGridCrsWkt());
  return paleo::mapreference::mapExtent(canvas, QgsRectangle(0, 0, 10000, 10000), grid);
}

bool validFiniteExtent(const QgsRectangle &rect) {
  return !rect.isNull() && !rect.isEmpty() &&
         std::isfinite(rect.xMinimum()) && std::isfinite(rect.yMinimum()) &&
         std::isfinite(rect.xMaximum()) && std::isfinite(rect.yMaximum()) &&
         rect.width() <= 1e8 && rect.height() <= 1e8;
}

} // namespace

Map2DViewHost::Map2DViewHost(QgisProjectService *projectSvc,
                             QgisCanvasController *referenceCanvasCtl,
                             QWidget *parent)
    : QWidget(parent),
      m_projectSvc(projectSvc),
      m_referenceCanvasCtl(referenceCanvasCtl) {
  setObjectName(QStringLiteral("map2dViewHost"));
  setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
  setMinimumSize(0, 0);
  m_cursorTimer.start();

  m_canvas = new QgsMapCanvas(this);
  m_canvas->setObjectName(QStringLiteral("map2dViewInnerCanvas"));
  m_canvas->setMinimumSize(0, 0);
  paleo::onlinebasemap::enableResponsiveForeground(m_canvas);
  m_canvas->enableAntiAliasing(true);
  m_canvas->setCanvasColor(Qt::white); // DESIGN.md: map paper surface does not invert in dark mode
  m_canvas->setFocusPolicy(Qt::ClickFocus);
  setAcceptDrops(true);
  installEventFilter(this);
  m_canvas->setAcceptDrops(true);
  m_canvas->installEventFilter(this);
  if (QWidget *vp = m_canvas->viewport()) {
    vp->setAcceptDrops(true);
    vp->installEventFilter(this);
  }

  setupMapToolsAndContextMenu();

  auto *lay = new QVBoxLayout(this);
  lay->setContentsMargins(0, 0, 0, 0);
  lay->setSpacing(0);
  lay->addWidget(m_canvas, 1);

  connect(m_canvas, &QObject::destroyed, this, [this] {
    m_canvas = nullptr;
    m_tools = nullptr;
    m_cursorMarker = nullptr;
    delete m_bridge;
    m_bridge = nullptr;
  });
  connect(m_canvas, &QgsMapCanvas::xyCoordinates, this, [this](const QgsPointXY &pt) {
    if (m_teardown || !std::isfinite(pt.x()) || !std::isfinite(pt.y())) {
      return;
    }
    m_lastMouseX = pt.x();
    m_lastMouseY = pt.y();
    m_hasLastMousePos = true;
    const qint64 now = m_cursorTimer.isValid() ? m_cursorTimer.elapsed() : 0;
    if (m_lastCursorMs != 0 && now - m_lastCursorMs < 33) {
      return;
    }
    m_lastCursorMs = now;
    emit cursorMoved(pt.x(), pt.y(), crsAuthId(), scale());
  });
  connect(m_canvas, &QgsMapCanvas::extentsChanged, this, [this] {
    if (!m_teardown && !m_suppressExtentEmit) {
      emitCurrentExtent();
    }
  });
  connect(m_canvas, &QgsMapCanvas::scaleChanged, this, [this](double) {
    if (!m_teardown) {
      emit stateChanged();
    }
  });
  connect(m_canvas, &QgsMapCanvas::layersChanged, this, [this] {
    if (!m_teardown) {
      emit stateChanged();
      emit layerListChanged();
    }
  });

  bindProject();
}

Map2DViewHost::~Map2DViewHost() {
  m_teardown = true;
  if (m_themesConn) {
    QObject::disconnect(m_themesConn);
    m_themesConn = {};
  }
  if (m_treeVisConn) { QObject::disconnect(m_treeVisConn); m_treeVisConn = {}; }
  if (m_treeAddConn) { QObject::disconnect(m_treeAddConn); m_treeAddConn = {}; }
  if (m_treeRemConn) { QObject::disconnect(m_treeRemConn); m_treeRemConn = {}; }
  if (m_projectSvc) {
    disconnect(m_projectSvc, nullptr, this, nullptr);
  }
  if (m_canvas) {
    disconnect(m_canvas, &QObject::destroyed, this, nullptr);
    delete m_cursorMarker.data();
    m_cursorMarker = nullptr;
    // Skip unsetMapTool() during teardown: QgsMapCanvas::unsetMapTool constructs a QCursor
    // and can abort if the platform plugin is already shutting down.
    m_canvas->stopRendering();
  }
  delete m_bridge;
  m_bridge = nullptr;
}

void Map2DViewHost::applyProjectCrs(QgsProject *project) {
  if (!project || !m_canvas) {
    return;
  }
  QgsCoordinateReferenceSystem target = project->crs();
  if (!target.isValid()) {
    target = QgsCoordinateReferenceSystem::fromWkt(DataCatalog::localGridCrsWkt());
  }
  m_canvas->mapSettings().setTransformContext(project->transformContext());
  if (target.isValid()) {
    m_canvas->setDestinationCrs(target);
  }
}

void Map2DViewHost::applyInitialExtent(QgsProject *project) {
  if (!m_canvas) {
    return;
  }
  QgsRectangle extent;
  if (project) {
    for (QgsMapLayer *layer : project->mapLayers()) {
      if (!layer || layer->customProperty(QStringLiteral("paleoBasemap")).toBool()) {
        continue;
      }
      QgsRectangle bounds = layer->extent();
      if (!bounds.isNull() && bounds.isEmpty()) {
        bounds.grow(50.0);
      }
      if (!validFiniteExtent(bounds)) {
        continue;
      }
      const QgsRectangle mapped = paleo::mapreference::mapExtent(m_canvas, bounds, layer->crs());
      if (validFiniteExtent(mapped)) {
        extent.combineExtentWith(mapped);
      }
    }
  }
  if (!extent.isEmpty()) {
    extent.scale(1.08);
    QScopedValueRollback<bool> guard(m_suppressExtentEmit, true);
    m_canvas->setExtent(extent);
    return;
  }
  if (m_referenceCanvasCtl) {
    if (QgsMapCanvas *mainCanvas = m_referenceCanvasCtl->canvasIfCreated()) {
      QgsRectangle refExt = mainCanvas->extent();
      if (validFiniteExtent(refExt)) {
        const auto srcCrs = mainCanvas->mapSettings().destinationCrs();
        const auto dstCrs = m_canvas->mapSettings().destinationCrs();
        if (!srcCrs.isValid() || !dstCrs.isValid()) {
          refExt = QgsRectangle();
        } else if (srcCrs != dstCrs) {
          try {
            QgsCoordinateTransform xform(srcCrs, dstCrs, m_canvas->mapSettings().transformContext());
            refExt = xform.isValid() ? xform.transformBoundingBox(refExt) : QgsRectangle();
          } catch (const QgsCsException &) {
            refExt = QgsRectangle();
          }
        }
        if (validFiniteExtent(refExt)) {
          QScopedValueRollback<bool> guard(m_suppressExtentEmit, true);
          m_canvas->setExtent(refExt);
          return;
        }
      }
    }
  }
  const QgsRectangle fallback = defaultLocalGridExtent(m_canvas);
  if (validFiniteExtent(fallback)) {
    QScopedValueRollback<bool> guard(m_suppressExtentEmit, true);
    m_canvas->setExtent(fallback);
  }
}

void Map2DViewHost::bindProject() {
  if (!m_canvas) {
    return;
  }
  QgsProject *proj = m_projectSvc ? m_projectSvc->project() : nullptr;
  if (!proj) {
    proj = QgsProject::instance();
  }
  if (proj) {
    applyProjectCrs(proj);
    m_canvas->setProject(proj);
    delete m_bridge;
    m_bridge = new QgsLayerTreeMapCanvasBridge(proj->layerTreeRoot(), m_canvas, this);
    m_bridge->setAutoSetupOnFirstLayer(false);
    connectThemeCollection(proj);
    connectLayerTree(proj);
    applyInitialExtent(proj);
  }

  if (!m_projectSvc) {
    return;
  }
  connect(m_projectSvc, &QgisProjectService::projectOpened, this, [this] {
    if (m_teardown || !m_canvas || !m_projectSvc) {
      return;
    }
    QgsProject *p = m_projectSvc->project();
    if (!p) {
      return;
    }
    clearRemoteCursor();
    m_activeTheme.clear();
    m_canvas->setTheme(QString());
    m_canvas->setLayerStyleOverrides({});
    applyProjectCrs(p);
    m_canvas->setProject(p);
    delete m_bridge;
    m_bridge = new QgsLayerTreeMapCanvasBridge(p->layerTreeRoot(), m_canvas, this);
    m_bridge->setAutoSetupOnFirstLayer(false);
    connectThemeCollection(p);
    connectLayerTree(p);
    applyInitialExtent(p);
    emit mapThemeChanged(QString());
    emit stateChanged();
    emit layerListChanged();
  });
  connect(m_projectSvc, &QgisProjectService::projectClosed, this, [this] {
    if (m_teardown || !m_canvas) {
      return;
    }
    clearRemoteCursor();
    m_activeTheme.clear();
    if (m_themesConn) {
      QObject::disconnect(m_themesConn);
      m_themesConn = {};
    }
    if (m_treeVisConn) { QObject::disconnect(m_treeVisConn); m_treeVisConn = {}; }
    if (m_treeAddConn) { QObject::disconnect(m_treeAddConn); m_treeAddConn = {}; }
    if (m_treeRemConn) { QObject::disconnect(m_treeRemConn); m_treeRemConn = {}; }
    delete m_bridge;
    m_bridge = nullptr;
    m_canvas->setTheme(QString());
    m_canvas->setLayers({});
    emit mapThemeChanged(QString());
    emit stateChanged();
    emit layerListChanged();
  });
  connect(m_projectSvc, &QgisProjectService::mapConfigurationChanged, this,
          &Map2DViewHost::handleMapConfigurationChanged);
}

void Map2DViewHost::handleMapConfigurationChanged() {
  if (m_teardown || !m_canvas || !m_projectSvc || !m_projectSvc->project()) {
    return;
  }
  QgsProject *proj = m_projectSvc->project();
  const auto oldCrs = m_canvas->mapSettings().destinationCrs();
  const auto newCrs = proj->crs();
  QgsRectangle mapped = m_canvas->extent();
  bool hasMapped = validFiniteExtent(mapped);
  if (hasMapped && oldCrs.isValid() && newCrs.isValid() && oldCrs != newCrs) {
    try {
      auto context = proj->transformContext();
      if (!context.hasTransform(oldCrs, newCrs)) {
        context = m_canvas->mapSettings().transformContext();
      }
      QgsCoordinateTransform xform(oldCrs, newCrs, context);
      mapped = xform.isValid() ? xform.transformBoundingBox(mapped) : QgsRectangle();
      hasMapped = validFiniteExtent(mapped);
    } catch (const QgsCsException &) {
      hasMapped = false;
    }
  }
  applyProjectCrs(proj);
  QScopedValueRollback<bool> guard(m_suppressExtentEmit, true);
  if (hasMapped) {
    m_canvas->setExtent(mapped);
  } else {
    applyInitialExtent(proj);
  }
  m_canvas->refresh();
  emit stateChanged();
}

void Map2DViewHost::activatePanTool() {
  activateTool(QStringLiteral("pan"));
}

void Map2DViewHost::zoomIn() {
  if (m_canvas) {
    m_canvas->zoomWithCenter(m_canvas->width() / 2, m_canvas->height() / 2, true);
  }
}

void Map2DViewHost::zoomOut() {
  if (m_canvas) {
    m_canvas->zoomWithCenter(m_canvas->width() / 2, m_canvas->height() / 2, false);
  }
}

void Map2DViewHost::zoomToFullExtent() {
  if (!m_canvas) {
    return;
  }
  QgsRectangle extent;
  for (QgsMapLayer *layer : m_canvas->layers()) {
    if (!layer || layer->customProperty(QStringLiteral("paleoBasemap")).toBool()) {
      continue;
    }
    QgsRectangle bounds = layer->extent();
    if (!bounds.isNull() && bounds.isEmpty()) {
      bounds.grow(50.0);
    }
    if (!validFiniteExtent(bounds)) {
      continue;
    }
    const QgsRectangle mapped = paleo::mapreference::mapExtent(m_canvas, bounds, layer->crs());
    if (validFiniteExtent(mapped)) {
      extent.combineExtentWith(mapped);
    }
  }
  if (!extent.isEmpty()) {
    extent.scale(1.08);
    m_canvas->setExtent(extent);
    m_canvas->refresh();
  } else if (!m_canvas->layers().isEmpty()) {
    m_canvas->zoomToFullExtent();
  } else {
    const QgsRectangle fallback = defaultLocalGridExtent(m_canvas);
    if (validFiniteExtent(fallback)) {
      m_canvas->setExtent(fallback);
      m_canvas->refresh();
    }
  }
}

void Map2DViewHost::setExtentRect(double minX,
                                  double minY,
                                  double maxX,
                                  double maxY,
                                  const QString &crsAuthId) {
  if (!m_canvas || !std::isfinite(minX) || !std::isfinite(minY) ||
      !std::isfinite(maxX) || !std::isfinite(maxY) ||
      maxX <= minX || maxY <= minY) {
    return;
  }
  QgsRectangle rect(minX, minY, maxX, maxY);
  if (!crsAuthId.isEmpty()) {
    const QgsCoordinateReferenceSystem srcCrs(crsAuthId);
    const QgsCoordinateReferenceSystem dstCrs = m_canvas->mapSettings().destinationCrs();
    if (!srcCrs.isValid() || !dstCrs.isValid())
      return;
    if (srcCrs != dstCrs) {
      try {
        QgsCoordinateTransform xform(srcCrs, dstCrs, m_canvas->mapSettings().transformContext());
        if (!xform.isValid())
          return;
        rect = xform.transformBoundingBox(rect);
      } catch (const QgsCsException &) {
        return;
      }
    }
  }
  if (!validFiniteExtent(rect)) {
    return;
  }
  QScopedValueRollback<bool> guard(m_suppressExtentEmit, true);
  m_canvas->setExtent(rect);
  m_canvas->refresh();
}

bool Map2DViewHost::currentExtent(double *minX,
                                  double *minY,
                                  double *maxX,
                                  double *maxY) const {
  if (!m_canvas) {
    return false;
  }
  const QgsRectangle ext = m_canvas->extent();
  if (!validFiniteExtent(ext)) {
    return false;
  }
  if (minX) *minX = ext.xMinimum();
  if (minY) *minY = ext.yMinimum();
  if (maxX) *maxX = ext.xMaximum();
  if (maxY) *maxY = ext.yMaximum();
  return true;
}

void Map2DViewHost::centerOnPoint(double x, double y, const QString &crsAuthId) {
  if (!m_canvas || !std::isfinite(x) || !std::isfinite(y)) {
    return;
  }
  QgsPointXY pt(x, y);
  if (!crsAuthId.isEmpty()) {
    const QgsCoordinateReferenceSystem srcCrs(crsAuthId);
    const QgsCoordinateReferenceSystem dstCrs = m_canvas->mapSettings().destinationCrs();
    if (!srcCrs.isValid() || !dstCrs.isValid())
      return;
    if (srcCrs != dstCrs) {
      try {
        QgsCoordinateTransform xform(srcCrs, dstCrs, m_canvas->mapSettings().transformContext());
        if (!xform.isValid())
          return;
        pt = xform.transform(pt);
      } catch (const QgsCsException &) {
        return;
      }
    }
  }
  QgsRectangle cur = m_canvas->extent();
  const double halfW = validFiniteExtent(cur) ? cur.width() * 0.5 : 500.0;
  const double halfH = validFiniteExtent(cur) ? cur.height() * 0.5 : 500.0;
  const QgsRectangle target(pt.x() - halfW, pt.y() - halfH, pt.x() + halfW, pt.y() + halfH);
  QScopedValueRollback<bool> guard(m_suppressExtentEmit, true);
  m_canvas->setExtent(target);
  m_canvas->refresh();
}

bool Map2DViewHost::ensureExtentVisible(double minX,
                                        double minY,
                                        double maxX,
                                        double maxY,
                                        const QString &crsAuthId) {
  if (!m_canvas || !std::isfinite(minX) || !std::isfinite(minY) ||
      !std::isfinite(maxX) || !std::isfinite(maxY)) {
    return false;
  }
  QgsRectangle rect(std::min(minX, maxX), std::min(minY, maxY),
                    std::max(minX, maxX), std::max(minY, maxY));
  if (!crsAuthId.trimmed().isEmpty()) {
    const QgsCoordinateReferenceSystem srcCrs =
        crsAuthId.contains(QLatin1Char('['))
            ? QgsCoordinateReferenceSystem::fromWkt(crsAuthId)
            : QgsCoordinateReferenceSystem(crsAuthId);
    const QgsCoordinateReferenceSystem dstCrs = m_canvas->mapSettings().destinationCrs();
    if (!srcCrs.isValid() || !dstCrs.isValid()) return false;
    if (srcCrs != dstCrs) {
      try {
        QgsCoordinateTransform xform(srcCrs, dstCrs, m_canvas->mapSettings().transformContext());
        if (!xform.isValid()) return false;
        rect = xform.transformBoundingBox(rect);
      } catch (const QgsCsException &) { return false; }
    }
    if (!rect.isFinite()) return false;
  }
  const QgsRectangle cur = m_canvas->extent();
  if (!validFiniteExtent(cur) || cur.intersects(rect)) {
    return false;
  }
  QScopedValueRollback<bool> guard(m_suppressExtentEmit, true);
  if (rect.width() <= cur.width() * 0.85 && rect.height() <= cur.height() * 0.85) {
    m_canvas->setCenter(rect.center());
  } else {
    QgsRectangle fit = rect;
    const double mupp = m_canvas->mapUnitsPerPixel();
    const double minPad = m_canvas->mapSettings().destinationCrs().isGeographic()
                              ? ((mupp > 0.0 && std::isfinite(mupp)) ? 14.0 * mupp : 0.01)
                              : 50.0;
    fit.grow(std::max(minPad, std::max(fit.width(), fit.height()) * 0.15));
    m_canvas->setExtent(fit);
  }
  m_canvas->refresh();
  return true;
}

void Map2DViewHost::showRemoteCursor(double x, double y, const QString &crsAuthId) {
  if (!m_canvas || !std::isfinite(x) || !std::isfinite(y)) {
    return;
  }
  QgsPointXY pt(x, y);
  if (!crsAuthId.isEmpty()) {
    const QgsCoordinateReferenceSystem srcCrs(crsAuthId);
    const QgsCoordinateReferenceSystem dstCrs = m_canvas->mapSettings().destinationCrs();
    if (!srcCrs.isValid() || !dstCrs.isValid()) {
      clearRemoteCursor();
      return;
    }
    if (srcCrs != dstCrs) {
      try {
        QgsCoordinateTransform xform(srcCrs, dstCrs, m_canvas->mapSettings().transformContext());
        if (!xform.isValid()) {
          clearRemoteCursor();
          return;
        }
        pt = xform.transform(pt);
      } catch (const QgsCsException &) {
        clearRemoteCursor();
        return;
      }
    }
  }
  if (!m_cursorMarker) {
    m_cursorMarker = new QgsRubberBand(m_canvas, Qgis::GeometryType::Point);
    m_cursorMarker->setIcon(QgsRubberBand::ICON_CROSS);
    m_cursorMarker->setColor(QColor(QStringLiteral("#E53935"))); // DESIGN.md colors.error (matches MapCanvasLink)
    m_cursorMarker->setIconSize(12);
    m_cursorMarker->setWidth(2);
  }
  m_cursorMarker->reset(Qgis::GeometryType::Point);
  m_cursorMarker->addPoint(pt);
}

void Map2DViewHost::clearRemoteCursor() {
  if (m_cursorMarker) {
    m_cursorMarker->reset(Qgis::GeometryType::Point);
  }
}

QString Map2DViewHost::crsAuthId() const {
  return m_canvas ? m_canvas->mapSettings().destinationCrs().authid() : QString();
}

double Map2DViewHost::scale() const {
  return m_canvas ? m_canvas->scale() : 0.0;
}

int Map2DViewHost::layerCount() const {
  return m_canvas ? static_cast<int>(m_canvas->layers().size()) : 0;
}

QString Map2DViewHost::formatCursorReadout(double x, double y) const {
  if (!std::isfinite(x) || !std::isfinite(y)) {
    return QString();
  }
  const int decimals = crsAuthId().compare(QStringLiteral("EPSG:4326"), Qt::CaseInsensitive) == 0 ? 5 : 1;
  return QStringLiteral("X %1  Y %2")
      .arg(QString::number(x, 'f', decimals), QString::number(y, 'f', decimals));
}

void Map2DViewHost::emitCurrentExtent() {
  double minX = 0.0;
  double minY = 0.0;
  double maxX = 0.0;
  double maxY = 0.0;
  if (!currentExtent(&minX, &minY, &maxX, &maxY)) {
    return;
  }
  emit extentChanged(minX, minY, maxX, maxY, crsAuthId(), scale());
}

bool Map2DViewHost::eventFilter(QObject *watched, QEvent *event) {
  if (!m_teardown &&
      (watched == this || watched == m_canvas || (m_canvas && watched == m_canvas->viewport()))) {
    const QEvent::Type t = event->type();
    if (t == QEvent::DragEnter || t == QEvent::DragMove) {
      auto *de = static_cast<QDropEvent *>(event);
      if (QgisAuxiliaryLayerHelper::canAcceptOverlayDrop(de->mimeData())) {
        de->acceptProposedAction();
        return true;
      }
    } else if (t == QEvent::Drop) {
      auto *drop = static_cast<QDropEvent *>(event);
      const auto payload = QgisAuxiliaryLayerHelper::parseOverlayDrop(drop->mimeData());
      if (!payload.isEmpty()) {
        drop->acceptProposedAction();
        emit overlayDropped(payload.assetIds, payload.declaredLayerIds, payload.localFiles);
        return true;
      }
    } else if (m_canvas && watched == m_canvas->viewport()) {
      const bool allowPick = !m_canvas->mapTool() || qobject_cast<QgsMapToolPan *>(m_canvas->mapTool()) != nullptr;
      const auto pickAt = [this](const QPoint &pos) -> paleo::workspace::DataItemRef {
        if (!m_canvas || !m_canvas->getCoordinateTransform()) return {};
        const QgsPointXY canvasPt = m_canvas->getCoordinateTransform()->toMapCoordinates(pos);
        const QgsCoordinateReferenceSystem canvasCrs = m_canvas->mapSettings().destinationCrs();
        const double mupp = m_canvas->mapUnitsPerPixel();
        const double baseTol = (mupp > 0.0 && std::isfinite(mupp)) ? 10.0 * mupp : 25.0;
        paleo::workspace::DataItemRef bestRef;
        double bestNormDist = std::numeric_limits<double>::infinity();
        for (QgsMapLayer *ml : m_canvas->layers()) {
          auto *vl = qobject_cast<QgsVectorLayer *>(ml);
          if (!vl) continue;
          const bool isComp = vl->customProperty(QStringLiteral("paleo.companionLayer")).toBool();
          const bool isPin = vl->customProperty(QStringLiteral("paleo.pinnedFromCompanion")).toBool();
          if (!isComp && !isPin) continue;
          QgsPointXY qPt = canvasPt;
          double tol = baseTol;
          if (canvasCrs.isValid() && vl->crs().isValid() && canvasCrs != vl->crs()) {
            try {
              QgsCoordinateTransform xform(canvasCrs, vl->crs(), m_canvas->mapSettings().transformContext());
              if (!xform.isValid()) continue;
              qPt = xform.transform(canvasPt);
              const QgsPointXY step = xform.transform(QgsPointXY(canvasPt.x() + baseTol, canvasPt.y()));
              const double d = std::hypot(step.x() - qPt.x(), step.y() - qPt.y());
              if (std::isfinite(d) && d > 0.0) tol = d;
            } catch (const QgsCsException &) {
              continue;
            }
          }
          const QgsRectangle r(qPt.x() - tol, qPt.y() - tol, qPt.x() + tol, qPt.y() + tol);
          const QgsGeometry pg = QgsGeometry::fromPointXY(qPt);
          QgsFeatureIterator it = vl->getFeatures(QgsFeatureRequest().setFilterRect(r));
          QgsFeature feat;
          while (it.nextFeature(feat)) {
            if (!feat.hasGeometry()) continue;
            const double dist = feat.geometry().distance(pg);
            const double normDist = (tol > 0.0) ? (dist / tol) : dist;
            if (!std::isfinite(dist) || !std::isfinite(normDist) || dist > tol || normDist >= bestNormDist) continue;
            QString kind = feat.attribute(QStringLiteral("paleo_object_kind")).toString().trimmed();
            QString id = feat.attribute(QStringLiteral("paleo_object_id")).toString().trimmed();
            if (kind.isEmpty() || id.isEmpty()) {
              kind = vl->customProperty(QStringLiteral("paleo.companionObjectKind")).toString().trimmed();
              id = vl->customProperty(QStringLiteral("paleo.companionObjectId")).toString().trimmed();
            }
            if (kind.isEmpty() || id.isEmpty()) {
              const QString sid = feat.attribute(QStringLiteral("sectionId")).toString().trimmed();
              if (!sid.isEmpty()) {
                kind = QString::fromLatin1(paleo::workspace::DataItemKinds::kSeismicSectionObject);
                id = sid;
              }
            }
            if (!kind.isEmpty() && !id.isEmpty()) {
              bestNormDist = normDist;
              bestRef = {kind, id, {}, {}};
            }
          }
        }
        return bestRef;
      };
      if (t == QEvent::MouseButtonPress) {
        auto *me = static_cast<QMouseEvent *>(event);
        if (me->button() == Qt::LeftButton) {
          m_pressing = true;
          m_pressPos = me->pos();
        }
      } else if (t == QEvent::MouseButtonRelease) {
        auto *me = static_cast<QMouseEvent *>(event);
        if (m_pressing && me->button() == Qt::LeftButton) {
          m_pressing = false;
          if (allowPick && (me->pos() - m_pressPos).manhattanLength() <= 4) {
            const auto hit = pickAt(me->pos());
            if (hit.isValid()) emit companionObjectClicked(hit);
          }
        }
      } else if (t == QEvent::MouseButtonDblClick) {
        auto *me = static_cast<QMouseEvent *>(event);
        if (me->button() == Qt::LeftButton) {
          m_pressing = false;
          if (allowPick) {
            const auto hit = pickAt(me->pos());
            if (hit.isValid()) emit companionObjectDoubleClicked(hit);
          }
        }
      }
    }
  }
  return QWidget::eventFilter(watched, event);
}

void Map2DViewHost::connectThemeCollection(QgsProject *project) {
  if (m_themesConn) {
    QObject::disconnect(m_themesConn);
    m_themesConn = {};
  }
  if (m_treeVisConn) { QObject::disconnect(m_treeVisConn); m_treeVisConn = {}; }
  if (m_treeAddConn) { QObject::disconnect(m_treeAddConn); m_treeAddConn = {}; }
  if (m_treeRemConn) { QObject::disconnect(m_treeRemConn); m_treeRemConn = {}; }
  QgsMapThemeCollection *themes = project ? project->mapThemeCollection() : nullptr;
  if (!themes) {
    return;
  }
  m_themesConn = connect(themes, &QgsMapThemeCollection::mapThemesChanged, this, [this, project, themes] {
    if (m_teardown || !m_canvas) {
      return;
    }
    emit availableMapThemesChanged();
    if (m_activeTheme.isEmpty()) {
      return;
    }
    if (themes->hasMapTheme(m_activeTheme)) {
      applyThemeLayers(project, m_activeTheme);
    } else {
      (void)setMapTheme(QString());
    }
  });
}

void Map2DViewHost::applyThemeLayers(QgsProject *project, const QString &themeName) {
  if (!project || !m_canvas) {
    return;
  }
  QgsMapThemeCollection *themes = project->mapThemeCollection();
  if (!themes || !themes->hasMapTheme(themeName)) {
    return;
  }
  m_canvas->setTheme(themeName);
  m_canvas->setLayers(themes->mapThemeVisibleLayers(themeName));
  m_canvas->setLayerStyleOverrides(themes->mapThemeStyleOverrides(themeName));
  m_canvas->refresh();
}

QStringList Map2DViewHost::availableMapThemes() const {
  QgsProject *proj = m_projectSvc ? m_projectSvc->project() : QgsProject::instance();
  QgsMapThemeCollection *themes = proj ? proj->mapThemeCollection() : nullptr;
  if (!themes) {
    return {};
  }
  QStringList out;
  for (const QString &name : themes->mapThemes()) {
    if (!name.startsWith(QLatin1String("page:"))) {
      out.append(name);
    }
  }
  return out;
}

bool Map2DViewHost::setMapTheme(const QString &themeName) {
  QgsProject *proj = m_projectSvc ? m_projectSvc->project() : QgsProject::instance();
  if (!proj || !m_canvas) {
    return false;
  }
  const QString clean = themeName.trimmed();
  if (clean.isEmpty()) {
    m_activeTheme.clear();
    m_canvas->setTheme(QString());
    m_canvas->setLayerStyleOverrides({});
    delete m_bridge;
    m_bridge = new QgsLayerTreeMapCanvasBridge(proj->layerTreeRoot(), m_canvas, this);
    m_bridge->setAutoSetupOnFirstLayer(false);
    m_bridge->setCanvasLayers();
    m_canvas->refresh();
    emit mapThemeChanged(QString());
    emit stateChanged();
    return true;
  }
  QgsMapThemeCollection *themes = proj->mapThemeCollection();
  if (!themes || !themes->hasMapTheme(clean)) {
    return false;
  }
  delete m_bridge;
  m_bridge = nullptr;
  m_activeTheme = clean;
  applyThemeLayers(proj, clean);
  emit mapThemeChanged(m_activeTheme);
  emit stateChanged();
  return true;
}

QString Map2DViewHost::captureCurrentVisibilityAsTheme(const QString &themeName) {
  QgsProject *proj = m_projectSvc ? m_projectSvc->project() : QgsProject::instance();
  QgsMapThemeCollection *themes = proj ? proj->mapThemeCollection() : nullptr;
  if (!proj || !themes || !proj->layerTreeRoot()) {
    return {};
  }
  QString name = themeName.trimmed();
  if (name.isEmpty()) {
    int seq = 1;
    do {
      name = tr("视图组合 %1").arg(seq++);
    } while (themes->hasMapTheme(name));
  }
  QgsLayerTreeModel model(proj->layerTreeRoot());
  const auto rec = QgsMapThemeCollection::createThemeFromCurrentState(proj->layerTreeRoot(), &model);
  if (themes->hasMapTheme(name)) {
    themes->update(name, rec);
  } else {
    themes->insert(name, rec);
  }
  (void)setMapTheme(name);
  return name;
}

void Map2DViewHost::connectLayerTree(QgsProject *project) {
  if (m_treeVisConn) { QObject::disconnect(m_treeVisConn); m_treeVisConn = {}; }
  if (m_treeAddConn) { QObject::disconnect(m_treeAddConn); m_treeAddConn = {}; }
  if (m_treeRemConn) { QObject::disconnect(m_treeRemConn); m_treeRemConn = {}; }
  QgsLayerTree *root = project ? project->layerTreeRoot() : nullptr;
  if (!root)
    return;
  const auto notify = [this] {
    if (!m_teardown)
      emit layerListChanged();
  };
  m_treeVisConn = connect(root, &QgsLayerTreeNode::visibilityChanged, this,
                          [notify](QgsLayerTreeNode *) { notify(); });
  m_treeAddConn = connect(root, &QgsLayerTreeNode::addedChildren, this,
                          [notify](QgsLayerTreeNode *, int, int) { notify(); });
  m_treeRemConn = connect(root, &QgsLayerTreeNode::removedChildren, this,
                          [notify](QgsLayerTreeNode *, int, int) { notify(); });
}

QVector<Map2DViewHost::LayerEntry> Map2DViewHost::layerEntries() const {
  QVector<LayerEntry> out;
  QgsProject *proj = m_projectSvc ? m_projectSvc->project() : QgsProject::instance();
  QgsLayerTree *root = proj ? proj->layerTreeRoot() : nullptr;
  if (!root)
    return out;
  QSet<QString> themeVisibleIds;
  const bool useTheme = !m_activeTheme.isEmpty() && proj->mapThemeCollection() &&
                        proj->mapThemeCollection()->hasMapTheme(m_activeTheme);
  if (useTheme) {
    for (QgsMapLayer *l : proj->mapThemeCollection()->mapThemeVisibleLayers(m_activeTheme)) {
      if (l)
        themeVisibleIds.insert(l->id());
    }
  }
  const auto nodes = root->findLayers();
  out.reserve(static_cast<qsizetype>(nodes.size()));
  for (QgsLayerTreeLayer *node : nodes) {
    if (!node)
      continue;
    QgsMapLayer *layer = node->layer();
    LayerEntry entry;
    entry.layerId = layer ? layer->id() : node->layerId();
    entry.name = layer ? layer->name() : node->name();
    entry.visible = useTheme ? themeVisibleIds.contains(entry.layerId)
                             : node->itemVisibilityChecked();
    entry.isBasemap = layer && layer->customProperty(QStringLiteral("paleoBasemap")).toBool();
    out.append(std::move(entry));
  }
  return out;
}

bool Map2DViewHost::setLayerVisible(const QString &layerId, bool visible) {
  QgsProject *proj = m_projectSvc ? m_projectSvc->project() : QgsProject::instance();
  QgsLayerTree *root = proj ? proj->layerTreeRoot() : nullptr;
  if (!proj || !root || layerId.isEmpty())
    return false;
  if (!m_activeTheme.isEmpty()) {
    QgsMapThemeCollection *themes = proj->mapThemeCollection();
    if (!themes || !themes->hasMapTheme(m_activeTheme))
      return false;
    QgsMapThemeCollection::MapThemeRecord rec = themes->mapThemeState(m_activeTheme);
    if (visible) {
      if (QgsMapLayer *l = proj->mapLayer(layerId)) {
        bool exists = false;
        for (const auto &r : rec.layerRecords()) {
          if (r.layer() == l) { exists = true; break; }
        }
        if (!exists)
          rec.addLayerRecord(QgsMapThemeCollection::MapThemeLayerRecord(l));
      }
    } else {
      QList<QgsMapThemeCollection::MapThemeLayerRecord> kept;
      for (const auto &r : rec.layerRecords()) {
        if (r.layer() && r.layer()->id() != layerId)
          kept.append(r);
      }
      rec.setLayerRecords(kept);
    }
    themes->update(m_activeTheme, rec);
    applyThemeLayers(proj, m_activeTheme);
    emit stateChanged();
    emit layerListChanged();
    return true;
  }
  QgsLayerTreeLayer *node = root->findLayer(layerId);
  if (!node)
    return false;
  node->setItemVisibilityChecked(visible);
  emit stateChanged();
  emit layerListChanged();
  return true;
}

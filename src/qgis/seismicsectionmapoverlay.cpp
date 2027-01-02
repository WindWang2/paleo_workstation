// 层：QGIS 封装
#include "qgis/seismicsectionmapoverlay.h"
#include "projectmapreference_canvas.h"

#include "catalog/datacatalog.h"
#include "qgis/projectmapreference.h"
#include "qgis/seismicsectiontool.h"

#include <QColor>
#include <QEvent>
#include <QFont>
#include <QFontMetricsF>
#include <QMouseEvent>
#include <QPainter>
#include <QPen>
#include <Qt>

#include <qgscoordinatetransform.h>
#include <qgsexception.h>
#include <qgsfeature.h>
#include <qgsfeaturerequest.h>
#include <qgsgeometry.h>
#include <qgsvectorlayer.h>
#include <qgsmapcanvas.h>
#include <qgsmapcanvasitem.h>
#include <qgsmaptoolpan.h>
#include <qgspointxy.h>
#include <qgsrectangle.h>
#include <qgsrubberband.h>
#include <qgsvertexmarker.h>

#include <algorithm>
#include <cmath>
#include <limits>

namespace {

QgsCoordinateReferenceSystem resolveSectionCrs(const QString &crsText) {
  if (!crsText.trimmed().isEmpty()) {
    QgsCoordinateReferenceSystem crs(crsText);
    if (crs.isValid()) return crs;
  }
  return QgsCoordinateReferenceSystem::fromWkt(DataCatalog::localGridCrsWkt());
}

QgsVertexMarker::IconType markerIconType(paleo::seismicobj::MarkerSymbolShape shape) {
  using paleo::seismicobj::MarkerSymbolShape;
  switch (shape) {
    case MarkerSymbolShape::Diamond: return QgsVertexMarker::ICON_RHOMBUS;
    case MarkerSymbolShape::Triangle: return QgsVertexMarker::ICON_TRIANGLE;
    case MarkerSymbolShape::Star: return QgsVertexMarker::ICON_DOUBLE_TRIANGLE;
    case MarkerSymbolShape::Target: return QgsVertexMarker::ICON_X;
    case MarkerSymbolShape::Pin: return QgsVertexMarker::ICON_INVERTED_TRIANGLE;
  }
  return QgsVertexMarker::ICON_RHOMBUS;
}

class SectionMapBadgeItem final : public QgsMapCanvasItem {
public:
  SectionMapBadgeItem(QgsMapCanvas *canvas, const QgsPointXY &anchor, const QString &text,
                      const QColor &bg, const QColor &border, const QColor &fg,
                      const QPointF &pixelOffset = QPointF(0.0, 0.0), bool bold = false)
      : QgsMapCanvasItem(canvas),
        m_anchor(anchor),
        m_text(text),
        m_bg(bg),
        m_border(border),
        m_fg(fg),
        m_offset(pixelOffset) {
    m_font.setPointSizeF(8.5);
    m_font.setBold(bold);
    const QFontMetricsF fm(m_font);
    const QSizeF ts = fm.size(Qt::TextSingleLine, m_text);
    constexpr double padX = 5.0;
    constexpr double padY = 2.0;
    m_box = QRectF(-(ts.width() / 2.0 + padX), -(ts.height() / 2.0 + padY),
                   ts.width() + 2.0 * padX, ts.height() + 2.0 * padY);
    setZValue(90);
    updatePosition();
  }

  void updatePosition() override {
    prepareGeometryChange();
    setPos(toCanvasCoordinates(m_anchor) + m_offset);
    update();
  }

  QRectF boundingRect() const override {
    return m_box.adjusted(-2.0, -2.0, 2.0, 2.0);
  }

protected:
  void paint(QPainter *painter) override {
    if (!painter || m_text.isEmpty()) return;
    painter->save();
    painter->setRenderHint(QPainter::Antialiasing, true);
    painter->setPen(QPen(m_border, 1.0));
    painter->setBrush(m_bg);
    painter->drawRoundedRect(m_box, 3.0, 3.0);
    painter->setFont(m_font);
    painter->setPen(m_fg);
    painter->drawText(m_box, Qt::AlignCenter, m_text);
    painter->restore();
  }

private:
  QgsPointXY m_anchor;
  QString m_text;
  QColor m_bg;
  QColor m_border;
  QColor m_fg;
  QPointF m_offset;
  QFont m_font;
  QRectF m_box;
};

QVector<QPair<double, double>> extractSubPolyline(const paleo::seismicobj::SectionPlanarGeometry &geom,
                                                  double startFrac, double endFrac) {
  QVector<QPair<double, double>> pts;
  if (!geom.isValid()) return pts;
  const double f0 = std::clamp(std::min(startFrac, endFrac), 0.0, 1.0);
  const double f1 = std::clamp(std::max(startFrac, endFrac), 0.0, 1.0);
  if (f1 - f0 <= 1e-5) return pts;

  double x0 = 0.0, y0 = 0.0, x1 = 0.0, y1 = 0.0;
  if (!geom.pointAtFraction(f0, &x0, &y0) || !geom.pointAtFraction(f1, &x1, &y1)) return pts;
  pts.append({x0, y0});

  if (geom.totalLengthM > 1e-12 && geom.cumulativeDistancesM.size() == geom.polyline.size()) {
    for (int i = 1; i + 1 < geom.polyline.size(); ++i) {
      const double vf = geom.cumulativeDistancesM.at(i) / geom.totalLengthM;
      if (vf > f0 + 1e-5 && vf < f1 - 1e-5) {
        pts.append(geom.polyline.at(i));
      }
    }
  }
  pts.append({x1, y1});
  return pts;
}

} // namespace

SeismicSectionMapOverlay::SeismicSectionMapOverlay(QgsMapCanvas *canvas, QObject *parent)
    : QObject(parent), m_canvas(canvas) {
  if (m_canvas) {
    if (QWidget *vp = m_canvas->viewport()) vp->installEventFilter(this);
    connect(m_canvas.data(), &QgsMapCanvas::mapToolSet, this, [this](QgsMapTool *newTool, QgsMapTool *) {
      emit sectionDrawActiveChanged(m_drawTool != nullptr && newTool == m_drawTool);
    });
    connect(m_canvas.data(), &QObject::destroyed, this, [this] {
      m_sectionBands.clear();
      m_zoneBands.clear();
      m_markerItems.clear();
      m_labelItems.clear();
      m_cursorMarker = nullptr;
      m_drawTool = nullptr;
    });
  }
}

SeismicSectionMapOverlay::~SeismicSectionMapOverlay() {
  if (m_canvas) releaseGraphics();
}

void SeismicSectionMapOverlay::releaseGraphics() {
  for (auto *band : m_sectionBands) delete band;
  m_sectionBands.clear();
  for (auto *zb : m_zoneBands) delete zb;
  m_zoneBands.clear();
  for (auto *marker : m_markerItems) delete marker;
  m_markerItems.clear();
  for (auto *lbl : m_labelItems) delete lbl;
  m_labelItems.clear();
  delete m_cursorMarker;
  m_cursorMarker = nullptr;
}

void SeismicSectionMapOverlay::clear() {
  if (m_canvas) {
    for (auto *band : m_sectionBands) delete band;
    for (auto *zb : m_zoneBands) delete zb;
    for (auto *marker : m_markerItems) delete marker;
    for (auto *lbl : m_labelItems) delete lbl;
  }
  m_sectionBands.clear();
  m_zoneBands.clear();
  m_markerItems.clear();
  m_labelItems.clear();
  if (m_cursorMarker) m_cursorMarker->hide();
}

bool SeismicSectionMapOverlay::cursorMarkerVisible() const {
  return m_cursorMarker && m_cursorMarker->isVisible();
}

void SeismicSectionMapOverlay::setOverlayVisible(bool visible) {
  m_visible = visible;
  for (auto *band : m_sectionBands)
    if (band) band->setVisible(visible);
  for (auto *zb : m_zoneBands)
    if (zb) zb->setVisible(visible);
  for (auto *marker : m_markerItems)
    if (marker) marker->setVisible(visible);
  for (auto *lbl : m_labelItems)
    if (lbl) lbl->setVisible(visible);
}

void SeismicSectionMapOverlay::setCompanionLayerMode(bool enabled) {
  if (m_companionLayerMode == enabled) return;
  m_companionLayerMode = enabled;
  if (m_companionLayerMode) {
    if (m_canvas) {
      for (auto *band : m_sectionBands) delete band;
      for (auto *zb : m_zoneBands) delete zb;
      for (auto *marker : m_markerItems) delete marker;
      for (auto *lbl : m_labelItems) delete lbl;
    }
    m_sectionBands.clear();
    m_zoneBands.clear();
    m_markerItems.clear();
    m_labelItems.clear();
  }
}

void SeismicSectionMapOverlay::setCompanionSectionIds(const QSet<QString> &sectionIds) {
  m_companionSectionIds = sectionIds;
}

void SeismicSectionMapOverlay::setSections(const paleo::seismicobj::SeismicSectionCollection &collection,
                                           const QString &activeSectionId,
                                           const QString &activeMarkerId,
                                           const QString &activeZoneId) {
  if (!m_canvas) return;
  for (auto *band : m_sectionBands) delete band;
  m_sectionBands.clear();
  for (auto *zb : m_zoneBands) delete zb;
  m_zoneBands.clear();
  for (auto *marker : m_markerItems) delete marker;
  m_markerItems.clear();
  for (auto *lbl : m_labelItems) delete lbl;
  m_labelItems.clear();
  m_activeSectionCrs.clear();

  const auto destCrs = m_canvas->mapSettings().destinationCrs();
  const auto *activeSec = collection.findById(activeSectionId);
  if (activeSec) m_activeSectionCrs = activeSec->planar.crs;
  if (m_companionLayerMode) return;

  for (const auto &sec : collection.sections) {
    if (!sec.planar.isValid() || !sec.planar.visibleOnMap) continue;
    if (m_companionSectionIds.contains(sec.id)) continue;
    QgsPolylineXY line;
    line.reserve(sec.planar.polyline.size());
    for (const auto &pt : sec.planar.polyline) {
      double cx = pt.first;
      double cy = pt.second;
      if (!sectionPointToCanvas(pt.first, pt.second, sec.planar.crs, &cx, &cy)) continue;
      line.append(QgsPointXY(cx, cy));
    }
    if (line.size() < 2) continue;

    const bool isActive = (sec.id == activeSectionId);
    auto *band = new QgsRubberBand(m_canvas, Qgis::GeometryType::Line);
    band->setColor(isActive ? QColor(QStringLiteral("#1B73D0")) : QColor(QStringLiteral("#5D6E80")));
    band->setWidth(isActive ? 3 : 2);
    band->setLineStyle(isActive ? Qt::SolidLine : Qt::DashLine);
    band->setToGeometry(QgsGeometry::fromPolylineXY(line), destCrs);
    band->setVisible(m_visible);
    m_sectionBands.insert(sec.id, band);

    for (const auto &z : sec.zones) {
      if (!z.visible || z.endFrac <= z.startFrac + 1e-4) continue;
      const auto subPts = extractSubPolyline(sec.planar, z.startFrac, z.endFrac);
      QgsPolylineXY zLine;
      zLine.reserve(subPts.size());
      for (const auto &sp : subPts) {
        double cx = sp.first, cy = sp.second;
        if (sectionPointToCanvas(sp.first, sp.second, sec.planar.crs, &cx, &cy)) {
          zLine.append(QgsPointXY(cx, cy));
        }
      }
      if (zLine.size() < 2) continue;
      const bool zSelected = (isActive && !activeZoneId.isEmpty() && z.id == activeZoneId);
      QColor zColor(z.colorHex.isEmpty() ? QStringLiteral("#1B73D0") : z.colorHex);
      zColor.setAlpha(zSelected ? 220 : 150);
      auto *zb = new QgsRubberBand(m_canvas, Qgis::GeometryType::Line);
      zb->setColor(zColor);
      zb->setWidth(zSelected ? 9 : 7);
      zb->setLineStyle(Qt::SolidLine);
      zb->setToGeometry(QgsGeometry::fromPolylineXY(zLine), destCrs);
      zb->setVisible(m_visible);
      m_zoneBands.append(zb);
    }

    const QColor pillBg = isActive ? QColor(QStringLiteral("#1B73D0")) : QColor(255, 255, 255, 225);
    const QColor pillBorder = isActive ? QColor(QStringLiteral("#125199")) : QColor(QStringLiteral("#5D6E80"));
    const QColor pillFg = isActive ? QColor(Qt::white) : QColor(QStringLiteral("#1F2937"));
    const QString startTxt = sec.planar.startLabel.isEmpty() ? QStringLiteral("A") : sec.planar.startLabel;
    const QString endTxt = sec.planar.endLabel.isEmpty() ? QStringLiteral("A'") : sec.planar.endLabel;
    auto *startBadge = new SectionMapBadgeItem(m_canvas, line.first(), startTxt, pillBg, pillBorder, pillFg,
                                               QPointF(0.0, -14.0), isActive);
    startBadge->setVisible(m_visible);
    m_labelItems.append(startBadge);
    auto *endBadge = new SectionMapBadgeItem(m_canvas, line.last(), endTxt, pillBg, pillBorder, pillFg,
                                             QPointF(0.0, -14.0), isActive);
    endBadge->setVisible(m_visible);
    m_labelItems.append(endBadge);

    if (isActive && !sec.name.isEmpty()) {
      double mx = 0.0, my = 0.0;
      if (sec.planar.pointAtFraction(0.5, &mx, &my)) {
        double cx = mx, cy = my;
        if (sectionPointToCanvas(mx, my, sec.planar.crs, &cx, &cy)) {
          const QString caption = sec.lineCode.isEmpty()
                                      ? sec.name.left(18)
                                      : QStringLiteral("%1 · %2").arg(sec.lineCode, sec.name.left(14));
          auto *midBadge = new SectionMapBadgeItem(
              m_canvas, QgsPointXY(cx, cy), caption,
              QColor(255, 255, 255, 235), QColor(QStringLiteral("#1B73D0")),
              QColor(QStringLiteral("#125199")), QPointF(0.0, 15.0), false);
          midBadge->setVisible(m_visible);
          m_labelItems.append(midBadge);
        }
      }
    }
  }

  for (const auto &sec : collection.sections) {
    const bool fromActive = (sec.id == activeSectionId);
    for (const auto &m : sec.markers) {
      if (!m.visible) continue;
      double mx = m.mapX;
      double my = m.mapY;
      if ((!std::isfinite(mx) || !std::isfinite(my)) && sec.planar.isValid()) {
        sec.planar.pointAtFraction(m.traceFrac, &mx, &my);
      }
      if (!std::isfinite(mx) || !std::isfinite(my)) continue;
      double cx = mx;
      double cy = my;
      if (!sectionPointToCanvas(mx, my, sec.planar.crs, &cx, &cy)) continue;

      auto *vm = new QgsVertexMarker(m_canvas);
      const bool selected = (fromActive && m.id == activeMarkerId);
      const QColor baseColor(m.colorHex.isEmpty() ? QStringLiteral("#F29900") : m.colorHex);
      vm->setIconType(markerIconType(m.symbolShape));
      vm->setColor(selected ? QColor(QStringLiteral("#E53935")) : baseColor);
      vm->setFillColor(selected ? QColor(QStringLiteral("#E53935")) : QColor(Qt::white));
      vm->setIconSize(selected ? 15 : (fromActive ? 11 : 8));
      vm->setPenWidth(selected ? 3 : 2);
      vm->setCenter(QgsPointXY(cx, cy));
      vm->setVisible(m_visible);
      {
        QStringList tip;
        tip << (m.name.isEmpty() ? m.id : m.name);
        tip << QStringLiteral("%1% / %2 ms")
                   .arg(QString::number(m.traceFrac * 100.0, 'f', 1),
                        std::isfinite(m.twtMs) ? QString::number(m.twtMs, 'f', 0) : QStringLiteral("?"));
        if (m.strat.mode != paleo::seismicobj::StratBindingMode::Unbound) {
          QString strat = m.stratumName;
          if (strat.isEmpty())
            strat = QStringLiteral("%1–%2").arg(m.strat.topHorizonName, m.strat.bottomHorizonName);
          if (m.strat.stale) strat += QStringLiteral(" (待复核)");
          tip << strat;
        } else if (!m.stratumName.isEmpty()) {
          tip << m.stratumName;
        }
        vm->setToolTip(tip.join(QLatin1Char('\n')));
      }
      m_markerItems.append(vm);

      if (!m.name.isEmpty() && (fromActive || selected || !sec.planar.visibleOnMap)) {
        auto *ml = new SectionMapBadgeItem(
            m_canvas, QgsPointXY(cx, cy), m.name.left(16),
            selected ? QColor(QStringLiteral("#E53935")) : QColor(255, 255, 255, 235),
            selected ? QColor(QStringLiteral("#B71C1C")) : baseColor,
            selected ? QColor(Qt::white) : QColor(QStringLiteral("#1F2937")),
            QPointF(0.0, -16.0), selected);
        ml->setVisible(m_visible);
        m_labelItems.append(ml);
      }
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

void SeismicSectionMapOverlay::highlightMapPoint(double mapX, double mapY,
                                                 const QString &crs,
                                                 bool panOnlyIfOutside) {
  if (!m_canvas || !std::isfinite(mapX) || !std::isfinite(mapY)) return;
  setSectionCursor(true, mapX, mapY, crs);
  double cx = mapX;
  double cy = mapY;
  if (!sectionPointToCanvas(mapX, mapY, crs, &cx, &cy)) return;
  const QgsRectangle ext = m_canvas->extent();
  if (!panOnlyIfOutside || ext.isEmpty() || !ext.contains(QgsPointXY(cx, cy))) {
    m_canvas->setCenter(QgsPointXY(cx, cy));
  }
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
  // 画布 CRS 可为地理坐标系（QG-07-F04）：50 米最小边距在地理 CRS 下是 ±50°。
  // 地理画布按 14px 对应度数取最小边距，投影/工程画布沿用 50 米。
  const double mupp = m_canvas->mapUnitsPerPixel();
  const double minPad = m_canvas->mapSettings().destinationCrs().isGeographic()
                            ? ((mupp > 0.0 && std::isfinite(mupp)) ? 14.0 * mupp : 0.01)
                            : 50.0;
  const double pad = std::max(minPad, std::max(box.width(), box.height()) * 0.15);
  box.grow(pad);
  m_canvas->setExtent(box);
  m_canvas->refresh();
}

bool SeismicSectionMapOverlay::ensureSectionVisible(
    const paleo::seismicobj::SeismicSectionObject &section) {
  if (!m_canvas || !m_canvas->isVisible() || !section.planar.isValid()) return false;
  QgsPolylineXY pts;
  for (const auto &pt : section.planar.polyline) {
    double cx = pt.first;
    double cy = pt.second;
    if (sectionPointToCanvas(pt.first, pt.second, section.planar.crs, &cx, &cy)) {
      pts.append(QgsPointXY(cx, cy));
    }
  }
  if (pts.isEmpty()) return false;
  const QgsRectangle box = QgsGeometry::fromPolylineXY(pts).boundingBox();
  const QgsRectangle cur = m_canvas->extent();
  if (cur.isNull() || cur.isEmpty() || cur.intersects(box)) {
    return false;
  }
  if (box.width() <= cur.width() * 0.85 && box.height() <= cur.height() * 0.85) {
    m_canvas->setCenter(box.center());
  } else {
    const double mupp = m_canvas->mapUnitsPerPixel();
    const double minPad = m_canvas->mapSettings().destinationCrs().isGeographic()
                              ? ((mupp > 0.0 && std::isfinite(mupp)) ? 14.0 * mupp : 0.01)
                              : 50.0;
    QgsRectangle fit = box;
    fit.grow(std::max(minPad, std::max(fit.width(), fit.height()) * 0.15));
    m_canvas->setExtent(fit);
  }
  m_canvas->refresh();
  return true;
}

void SeismicSectionMapOverlay::startSectionLineDraw(const QVector<wellsection::Well> &snapWells,
                                                    const QString &targetCrs) {
  if (!m_canvas) return;
  m_drawTargetCrs = targetCrs;
  if (!m_drawTool) {
    m_drawTool = new SeismicSectionTool(m_canvas);
    connect(m_drawTool, &SeismicSectionTool::liveMetricsChanged,
            this, &SeismicSectionMapOverlay::sectionDrawMetricsChanged);
    connect(m_drawTool, &SeismicSectionTool::captureCancelled,
            this, &SeismicSectionMapOverlay::sectionDrawCancelled);
    connect(m_drawTool, &SeismicSectionTool::sectionPathCaptured, this,
            [this](const QVector<QgsPointXY> &points, const QStringList &wellIds,
                   const QStringList &vertexWellIds) {
              paleo::seismicobj::SectionPlanarGeometry planar;
              const auto canvasCrs = m_canvas ? m_canvas->mapSettings().destinationCrs()
                                              : QgsCoordinateReferenceSystem();
              const auto target = m_drawTargetCrs.trimmed().isEmpty()
                                      ? canvasCrs
                                      : resolveSectionCrs(m_drawTargetCrs);
              planar.crs = target.isValid() ? target.authid() : m_drawTargetCrs;
              if (planar.crs.isEmpty() && target.isValid()) planar.crs = target.toWkt();
              planar.vertexWellIds = vertexWellIds;
              bool transformed = true;
              for (const auto &pt : points) {
                QgsPointXY out = pt;
                if (canvasCrs != target) {
                  // 转换失败必须 fail-closed（QG-07-F03/X-CRS-01-F03）：不能把
                  // 未变换的画布坐标或 NaN 顶点标成目标 CRS 写进剖面几何。
                  if (!canvasCrs.isValid() || !target.isValid() ||
                      !paleo::mapreference::transformPoint(m_canvas, pt, canvasCrs, target, &out) ||
                      !std::isfinite(out.x()) || !std::isfinite(out.y())) {
                    transformed = false;
                    break;
                  }
                } else if (!std::isfinite(out.x()) || !std::isfinite(out.y())) {
                  transformed = false;
                  break;
                }
                planar.polyline.append({out.x(), out.y()});
              }
              if (m_canvas && m_drawTool && m_canvas->mapTool() == m_drawTool) {
                m_canvas->unsetMapTool(m_drawTool);
              }
              if (!transformed) {
                emit sectionDrawCancelled();
                return;
              }
              planar.recomputeMetrics();
              emit sectionLineDrawn(planar, wellIds);
            });
  }
  m_drawTool->setSnapWells(snapWells, targetCrs);
  m_canvas->setMapTool(m_drawTool);
  m_canvas->setFocus();
}

void SeismicSectionMapOverlay::cancelSectionLineDraw() {
  if (m_canvas && m_drawTool && m_canvas->mapTool() == m_drawTool) {
    m_canvas->unsetMapTool(m_drawTool);
  }
}

bool SeismicSectionMapOverlay::isDrawingSection() const {
  return m_canvas && m_drawTool && m_canvas->mapTool() == m_drawTool;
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
          const bool allowPick = !m_canvas->mapTool() || qobject_cast<QgsMapToolPan *>(m_canvas->mapTool()) != nullptr;
          if (allowPick) {
            const auto hit = pickCompanionObjectAt(me->pos());
            if (hit.isValid()) emit companionObjectClicked(hit);
            double sx = 0.0, sy = 0.0, tol = 0.0;
            if (mapPointToSectionCrs(me->pos(), &sx, &sy, &tol)) {
              emit mapPointClicked(sx, sy, tol);
            }
          }
        }
      }
      break;
    }
    case QEvent::MouseButtonDblClick: {
      auto *me = static_cast<QMouseEvent *>(event);
      if (me->button() == Qt::LeftButton) {
        m_pressing = false;
        const bool allowPick = !m_canvas->mapTool() || qobject_cast<QgsMapToolPan *>(m_canvas->mapTool()) != nullptr;
        if (allowPick) {
          const auto hit = pickCompanionObjectAt(me->pos());
          if (hit.isValid()) emit companionObjectDoubleClicked(hit);
          double sx = 0.0, sy = 0.0, tol = 0.0;
          if (mapPointToSectionCrs(me->pos(), &sx, &sy, &tol)) {
            emit mapPointDoubleClicked(sx, sy, tol);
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
    // 输出坐标与容差都在剖面 CRS（通常为测网米制）下；地理画布下
    // mapUnitsPerPixel() 是度/像素，不能直接当米用（QG-07-F04）。按 14px
    // 在剖面 CRS 中量取对应距离，画布与剖面同 CRS 时退化为 14×mupp。
    const double mupp = m_canvas->mapUnitsPerPixel();
    double tol = secCrs.isGeographic() ? 0.001 : 50.0;
    if (mupp > 0.0 && std::isfinite(mupp)) {
      if (canvasCrs == secCrs) {
        tol = 14.0 * mupp;
      } else {
        QgsPointXY right, up;
        const QgsPointXY stepX(canvasPt.x() + mupp * 14.0, canvasPt.y());
        const QgsPointXY stepY(canvasPt.x(), canvasPt.y() + mupp * 14.0);
        if (paleo::mapreference::transformPoint(m_canvas, stepX, canvasCrs, secCrs, &right) &&
            paleo::mapreference::transformPoint(m_canvas, stepY, canvasCrs, secCrs, &up)) {
          const double dx = std::hypot(right.x() - mapped.x(), right.y() - mapped.y());
          const double dy = std::hypot(up.x() - mapped.x(), up.y() - mapped.y());
          if (std::isfinite(dx) && std::isfinite(dy))
            tol = std::max(dx, dy);
        }
      }
    }
    *outTolM = std::max(secCrs.isGeographic() ? 0.0001 : 10.0, tol);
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

paleo::workspace::DataItemRef SeismicSectionMapOverlay::pickCompanionObjectAt(
    const QPoint &widgetPos) const {
  if (!m_canvas || !m_canvas->getCoordinateTransform()) return {};
  const QgsPointXY canvasPt = m_canvas->getCoordinateTransform()->toMapCoordinates(widgetPos);
  const auto canvasCrs = m_canvas->mapSettings().destinationCrs();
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
}

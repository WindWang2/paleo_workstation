// 层：QGIS 封装
#include "seismicsectiontool.h"

#include <QCoreApplication>
#include <QCursor>
#include <QKeyEvent>
#include <QtMath>
#include <qgscoordinatereferencesystem.h>
#include <qgscoordinatetransform.h>
#include <qgsdistancearea.h>
#include <qgsexception.h>
#include <qgsmapcanvas.h>
#include <qgsmapmouseevent.h>
#include <qgssnappingconfig.h>
#include <qgssnappingutils.h>
#include <qgsunittypes.h>
#include <qgsvertexmarker.h>

#include <cmath>

#include "catalog/datacatalog.h"
#include "projectmapreference.h"
#include "projectmapreference_canvas.h"

SeismicSectionTool::SeismicSectionTool(QgsMapCanvas *canvas)
  : QgsMapTool(canvas)
{
  setToolName(QCoreApplication::translate("SeismicSectionTool", "绘制地震剖面"));
  setProperty("paleo.captureHint",
              QCoreApplication::translate("SeismicSectionTool",
                                          "左键添加节点（自动吸附井口），Backspace 撤回，右键/双击完成，Esc 取消"));
  setCursor(QCursor(Qt::CrossCursor));
  if (canvas)
  {
    m_rubberBand = new QgsRubberBand(canvas, Qgis::GeometryType::Line);
    m_rubberBand->setColor(QColor(QStringLiteral("#1B73D0")));
    m_rubberBand->setWidth(2);
    m_rubberBand->setLineStyle(Qt::DashLine);
    m_snapMarker = new QgsVertexMarker(canvas);
    m_snapMarker->setIconType(QgsVertexMarker::ICON_CIRCLE);
    m_snapMarker->setColor(QColor(QStringLiteral("#D08C1B")));
    m_snapMarker->setIconSize(12);
    m_snapMarker->setPenWidth(2);
    m_snapMarker->hide();
  }
}

SeismicSectionTool::~SeismicSectionTool()
{
  // 橡皮带与顶点标记属 canvas scene（决策①，PreviewMapCanvas 同款）：canvas
  // 先死时 delete 即悬空 SIGSEGV（wave/deepen-perf D2 生命周期测试实证）——
  // scene 自会清理自己的项，工具不越权。
}

void SeismicSectionTool::setSnapWells(const QVector<wellsection::Well> &wells,const QString& sourceCrs)
{
  m_snapWells.clear();
  if (!canvas())
  {
    m_snapWells = wells;
    return;
  }
  // 井口坐标是局部测网米制值（DataCatalog::localGridCrsWkt），而吸附比较与
  // 落点都发生在画布 CRS 上——配准工程（画布 CRS ≠ 测网）下不投影就是「度
  // vs 米」的跨框架比较：吸附静默永不命中，数值巧合命中时落点双重错位
  // （#795；SeismicMapLink::onSectionPathCaptured 还会从画布 CRS 变换回测
  // 网）。故注入时按画布目标 CRS 整体投影；未配准工程（画布 CRS 与测网同源、
  // 无效，或无大地基准的工程网格且建不出坐标操作）原样直通。有真实转换时只
  // 丢掉该井自己转换失败的点，不因一口井失败清空其余井。
  const auto destination = canvas()->mapSettings().destinationCrs();
  // 井口坐标固定是局部测网米制值（DataCatalog::localGridCrsWkt）；sourceCrs
  // 是调用方传的 SEG-Y 体测网 CRS，不是井坐标的源 CRS，不能拿它变换局部网格
  // 米值（QG-07-F02）。参数保留只为签名兼容既有调用方。
  Q_UNUSED(sourceCrs);
  const auto source = QgsCoordinateReferenceSystem::fromWkt(DataCatalog::localGridCrsWkt());
  if (!destination.isValid() || destination == source ||
      destination.toWkt() == source.toWkt())
  {
    m_snapWells = wells;
    return;
  }
  const QgsCoordinateTransform transform(source, destination, canvas()->mapSettings().transformContext());
  if (!transform.isValid())
  {
    // 变换不可得时不清空全部井（QG-07-F02）：保留原井集，避免吸附整体失效。
    m_snapWells = wells;
    return;
  }
  for (const auto &well : wells)
  {
    QgsPointXY projected;
    if (!paleo::mapreference::transformPoint(canvas(), QgsPointXY(well.x, well.y), source,
                                             destination, &projected))
      continue;
    wellsection::Well snap = well;
    snap.x = projected.x();
    snap.y = projected.y();
    m_snapWells << snap;
  }
}

void SeismicSectionTool::activate()
{
  m_points.clear();
  m_vertexWellIds.clear();
  clearSnapFeedback();
  if (m_rubberBand)
    m_rubberBand->reset(Qgis::GeometryType::Line);
  QgsMapTool::activate();
}

void SeismicSectionTool::deactivate()
{
  m_points.clear();
  m_vertexWellIds.clear();
  clearSnapFeedback();
  if (m_rubberBand)
    m_rubberBand->reset(Qgis::GeometryType::Line);
  QgsMapTool::deactivate();
}

double SeismicSectionTool::snapToleranceMapUnits() const
{
  // 容差取画布 QGIS 吸附设置，单位按 QgsSnappingConfig::units() 分支：像素
  // 容差经 mapUnitsPerPixel 折算；工程（地图）单位已是本函数要回的地图单位
  // 口径；层单位没有参考层可依（吸附井集不属任何图层），按工程单位处理。
  // 未启用/未配置时回退 12 像素。
  double tolerance = 12.0;
  auto units = Qgis::MapToolUnit::Pixels;
  if (canvas() && canvas()->snappingUtils())
  {
    const QgsSnappingConfig cfg = canvas()->snappingUtils()->config();
    if (cfg.enabled() && cfg.tolerance() > 0)
    {
      tolerance = cfg.tolerance();
      units = cfg.units();
    }
  }
  if (units == Qgis::MapToolUnit::Pixels)
    return tolerance * (canvas() ? canvas()->mapUnitsPerPixel() : 1.0);
  return tolerance;
}

void SeismicSectionTool::clearSnapFeedback()
{
  if (m_snapMarker)
    m_snapMarker->hide();
  if (canvas())
    canvas()->setToolTip(QString()); // QgsMapCanvas 无 unsetToolTip——QWidget 清空口径
}

void SeismicSectionTool::canvasPressEvent(QgsMapMouseEvent *e)
{
  if (e->button() == Qt::LeftButton)
  {
    // 吸附命中在落点处重算，不复用 canvasMoveEvent 的缓存：程序化点击（测试
    // 注入）或指针瞬移可能不产生中间的 move 事件，缓存会给出过期命中（首点
    // 永不吸附）。
    const QgsPointXY pressed = e->mapPoint();
    const int hovered = m_snapWells.isEmpty()
                            ? -1
                            : wellsection::nearestWellWithin(m_snapWells, pressed.x(),
                                                             pressed.y(),
                                                             snapToleranceMapUnits());
    if (hovered >= 0)
    {
      const wellsection::Well &w = m_snapWells.at(hovered);
      // 连续同井忽略：不产生重复顶点与重复井序项
      if (m_vertexWellIds.isEmpty() || m_vertexWellIds.last() != w.id)
      {
        m_points.append(QgsPointXY(w.x, w.y));
        m_vertexWellIds.append(w.id);
      }
    }
    else
    {
      m_points.append(pressed);
      m_vertexWellIds.append(QString());
    }
    redraw();
    emitLiveMetrics();
  }
  else if (e->button() == Qt::RightButton)
  {
    finishCapture();
  }
}

void SeismicSectionTool::canvasDoubleClickEvent(QgsMapMouseEvent *e)
{
  if (e->button() != Qt::LeftButton)
    return;
  if (m_points.size() >= 3)
  {
    const QgsPointXY &prev = m_points.at(m_points.size() - 2);
    const QgsPointXY &last = m_points.last();
    if (std::hypot(last.x() - prev.x(), last.y() - prev.y()) <= 1e-6)
    {
      m_points.removeLast();
      m_vertexWellIds.removeLast();
    }
  }
  finishCapture();
}

void SeismicSectionTool::finishCapture()
{
  if (m_points.size() >= 2)
  {
    const QVector<QgsPointXY> captured = m_points;
    QStringList wellIds;
    for (const QString &id : m_vertexWellIds)
      if (!id.isEmpty() && !wellIds.contains(id))
        wellIds << id;
    const auto vertexWellIds = m_vertexWellIds;
    m_points.clear();
    m_vertexWellIds.clear();
    clearSnapFeedback();
    if (m_rubberBand)
      m_rubberBand->reset(Qgis::GeometryType::Line);
    emit liveMetricsChanged(0, 0.0, 0.0);
    emit sectionPathCaptured(captured, wellIds, vertexWellIds);
  }
  else
  {
    m_points.clear();
    m_vertexWellIds.clear();
    clearSnapFeedback();
    if (m_rubberBand)
      m_rubberBand->reset(Qgis::GeometryType::Line);
    emit liveMetricsChanged(0, 0.0, 0.0);
  }
}

void SeismicSectionTool::emitLiveMetrics(const QgsPointXY *hover)
{
  QVector<QgsPointXY> pts = m_points;
  if (hover)
    pts.append(*hover);
  double totalLen = 0.0;
  double azimuthDeg = 0.0;
  const QgsMapCanvas *cv = canvas();
  const QgsCoordinateReferenceSystem crs =
      cv ? cv->mapSettings().destinationCrs() : QgsCoordinateReferenceSystem();
  if (pts.size() >= 2)
  {
    if (crs.isValid())
    {
      // 长度按 CRS 单位换算为米（X-CRS-01-F05）：地理画布下直接 hypot 得到
      // 度数被当米，量级差数个数量级。地理 CRS 走椭球测距，投影/工程 CRS
      // 用平面测距后按 CRS mapUnits 换算到米。
      try
      {
        QgsDistanceArea da;
        da.setSourceCrs(crs, cv->mapSettings().transformContext());
        if (crs.isGeographic())
          da.setEllipsoid(QStringLiteral("WGS84"));
        totalLen = da.measureLine(pts);
        if (!crs.isGeographic())
        {
          const double factor = QgsUnitTypes::fromUnitToUnitFactor(
              crs.mapUnits(), Qgis::DistanceUnit::Meters);
          if (factor > 0.0 && std::isfinite(factor))
            totalLen *= factor;
        }
      }
      catch (const QgsCsException &)
      {
        totalLen = 0.0;
      }
    }
    else
    {
      for (int i = 1; i < pts.size(); ++i)
      {
        const double seg = std::hypot(pts.at(i).x() - pts.at(i - 1).x(),
                                      pts.at(i).y() - pts.at(i - 1).y());
        if (std::isfinite(seg))
          totalLen += seg;
      }
    }
    double dx = pts.last().x() - pts.first().x();
    const double dy = pts.last().y() - pts.first().y();
    if (crs.isValid() && crs.isGeographic())
      dx *= std::cos(qDegreesToRadians((pts.first().y() + pts.last().y()) / 2.0));
    if (std::hypot(dx, dy) > 1e-12)
    {
      azimuthDeg = qRadiansToDegrees(std::atan2(dx, dy));
      if (azimuthDeg < 0.0)
        azimuthDeg += 360.0;
    }
  }
  emit liveMetricsChanged(m_points.size(), totalLen, azimuthDeg);
}

void SeismicSectionTool::canvasMoveEvent(QgsMapMouseEvent *e)
{
  const auto pt = e->mapPoint();
  // 吸附命中在事件内现算并即用：press 路径同样复算（程序化点击或指针瞬移
  // 可能没有中间 move），不存在需要跨事件缓存的消费者。
  const int hovered = m_snapWells.isEmpty()
                          ? -1
                          : wellsection::nearestWellWithin(m_snapWells, pt.x(), pt.y(),
                                                           snapToleranceMapUnits());
  QgsPointXY hover = pt;
  if (hovered >= 0)
  {
    const wellsection::Well &w = m_snapWells.at(hovered);
    hover = QgsPointXY(w.x, w.y);
    if (m_snapMarker)
    {
      m_snapMarker->setCenter(hover);
      m_snapMarker->show();
    }
    if (canvas())
      canvas()->setToolTip(w.name.isEmpty() ? w.id : w.name);
  }
  else
  {
    clearSnapFeedback();
  }
  if (m_points.isEmpty() || !m_rubberBand)
    return;
  redraw(&hover);
  emitLiveMetrics(&hover);
}

void SeismicSectionTool::redraw(const QgsPointXY *hover) {
  if (!m_rubberBand)
    return;
  m_rubberBand->reset(Qgis::GeometryType::Line);
  for (const auto &p : m_points)
    m_rubberBand->addPoint(p, false);
  if (hover)
    m_rubberBand->addPoint(*hover, false);
  m_rubberBand->show();
  m_rubberBand->updatePosition();
}
void SeismicSectionTool::keyPressEvent(QKeyEvent *e) {
  if (e->key() == Qt::Key_Escape) {
    m_points.clear();
    m_vertexWellIds.clear();
    clearSnapFeedback();
    redraw();
    emit captureCancelled();
    if (canvas())
      canvas()->unsetMapTool(this);
  } else if (e->key() == Qt::Key_Backspace || e->key() == Qt::Key_Delete) {
    if (!m_points.isEmpty())
    {
      m_points.removeLast();
      m_vertexWellIds.removeLast();
    }
    redraw();
    emitLiveMetrics();
  } else
    QgsMapTool::keyPressEvent(e);
}

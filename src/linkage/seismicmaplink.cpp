// 层：功能
#include "seismicmaplink.h"
#include <QDebug>
#include <QSet>
#include "domain/seismic/sgycoordinatemapper.h"
#include "domain/seismic/sectionwellprojector.h"
#include "domain/seismic/sgyvolume.h"
#include "selectioncontext.h"
#include "qgis/projectmapreference.h"
#include "catalog/datacatalog.h"
#include "services/seismicsource.h"
#include "services/fspathutils.h"

#include <QSignalBlocker>
#include <algorithm>
#include <cmath>

#include <qgsfeature.h>
#include <qgsfeatureiterator.h>
#include <qgsfeaturerequest.h>
#include <qgsfields.h>
#include <qgsmapcanvas.h>
#include <qgsvectorlayer.h>
#include <qgsvertexmarker.h>

SeismicMapLink::SeismicMapLink(QgsMapCanvas *canvas, SelectionContext *ctx, QObject *parent)
  : QObject(parent), m_canvas(canvas), m_ctx(ctx)
{
  if (m_ctx)
    connect(m_ctx, &SelectionContext::selectionChanged,
            this, &SeismicMapLink::onContextSelection);
  if (m_canvas)
  {
    connect(m_canvas.data(), &QObject::destroyed, this, [this]() {
      m_cursorMarker = nullptr;
    });
  }
}

SeismicMapLink::~SeismicMapLink()
{
  if (m_canvas)
  {
    delete m_cursorMarker;
  }
}

void SeismicMapLink::setSeismicLayer(QgsVectorLayer *lineLayer, const QString &idField)
{
  if (m_layer == lineLayer && m_idField == idField)
    return;
  if (m_layer)
    disconnect(m_layer, nullptr, this, nullptr);

  m_layer = lineLayer;
  m_idField = idField;
  m_identityIndex.clear();
  m_indexDirty = true;
  m_indexBuilds = 0;
  if (!m_layer)
    return;

  connect(m_layer, &QgsVectorLayer::selectionChanged, this,
          [this](const QgsFeatureIds &, const QgsFeatureIds &, bool) {
            if (!m_ctx || !m_layer)
              return;
            if (m_ctx->broadcasting())
              return;
            const int idx = m_layer->fields().indexOf(m_idField);
            if (idx < 0)
              return;

            const QgsFeatureIds sel = m_layer->selectedFeatureIds();
            if (sel.isEmpty())
            {
              m_ctx->clear(QStringLiteral("seismic_map"));
              return;
            }

            QgsFeatureRequest req;
            req.setFilterFids(sel);
            req.setSubsetOfAttributes(QgsAttributeList{idx});
            req.setFlags(Qgis::FeatureRequestFlag::NoGeometry);

            QStringList lineIds;
            QgsFeature f;
            QgsFeatureIterator it = m_layer->getFeatures(req);
            while (it.nextFeature(f))
              lineIds << f.attribute(idx).toString();
            m_ctx->setSelection(lineIds, QStringLiteral("seismic_map"));
          });
  connect(m_layer, &QgsVectorLayer::featureAdded, this, &SeismicMapLink::invalidateIndex);
  connect(m_layer, &QgsVectorLayer::featureDeleted, this, &SeismicMapLink::invalidateIndex);
  connect(m_layer, &QgsVectorLayer::updatedFields, this, &SeismicMapLink::invalidateIndex);
  connect(m_layer, &QgsVectorLayer::attributeValueChanged, this,
          [this](QgsFeatureId, int field, const QVariant &) {
            if (m_layer && field == m_layer->fields().indexOf(m_idField))
              invalidateIndex();
          });
  connect(m_layer, &QgsVectorLayer::editingStopped, this, &SeismicMapLink::invalidateIndex);
  connect(m_layer, &QgsVectorLayer::afterRollBack, this, &SeismicMapLink::invalidateIndex);
}

QgsVectorLayer *SeismicMapLink::seismicLayer() const
{
  return m_layer.data();
}

void SeismicMapLink::setGridGeometry(const SurveyGridGeometry &geom)
{
  m_gridGeom = geom;
}

void SeismicMapLink::setActiveVolume(std::shared_ptr<const seismic::SgyVolume> volume)
{
  // LNK-06：先校验源 CRS，失败不得清空当前测网/CRS，也不得广播「体已切换」。
  QString sourceCrs;
  if (volume) {
    QString error;
    if (!paleo::readSeismicSourceCrs(paleo::fromFsPath(volume->Path()), sourceCrs, &error)) {
      qWarning() << "SeismicMapLink: failed to read source CRS for volume"
                 << paleo::fromFsPath(volume->Path()) << ":" << error;
      return;
    }
  }
  m_volume = volume;
  m_sourceCrs = sourceCrs;
  m_gridGeom = {};
  if (volume && volume->Index()) {
    const auto mapper = seismic::SgyCoordinateMapper::Fit(*volume->Index());
    if (mapper.valid()) {
      const auto &f = mapper.fit();
      m_gridGeom.valid = true;
      m_gridGeom.a = f.b;
      m_gridGeom.b = f.a;
      m_gridGeom.c = f.e;
      m_gridGeom.d = f.d;
      m_gridGeom.p1x = f.c;
      m_gridGeom.p1y = f.f;
      m_gridGeom.inlineMin = volume->InlineMin();
      m_gridGeom.inlineMax = volume->InlineMax();
      m_gridGeom.xlineMin = volume->XlineMin();
      m_gridGeom.xlineMax = volume->XlineMax();
    }
  }
  emit sectionVolumeChanged(volume);
}

void SeismicMapLink::requestSectionCapture()
{
  // R4 信号化（方向 49）：工具归壳持有（SeismicSectionTool 是 QgsMapTool
  // 派生的 widget 机械，qgis 封装域），这里只发意图——壳订阅后创建/激活
  // 工具，并把 sectionPathCaptured 接回 triggerSectionFromMapPolyline。
  emit sectionCaptureRequested();
}

namespace {
glm::dvec2 clipWellRouteExtension(const SurveyGridGeometry &grid, const glm::dvec2 &head,
                                  const glm::dvec2 &end)
{
  double startIl, startXl, endIl, endXl;
  grid.xyToInlineXlineContinuous(head.x, head.y, &startIl, &startXl);
  grid.xyToInlineXlineContinuous(end.x, end.y, &endIl, &endXl);
  double fraction = 1.;
  auto clip = [&fraction](double start, double finish, int low, int high) {
    if (finish < low && finish < start) fraction = std::min(fraction, (low - start) / (finish - start));
    if (finish > high && finish > start) fraction = std::min(fraction, (high - start) / (finish - start));
  };
  clip(startIl, endIl, grid.inlineMin, grid.inlineMax);
  clip(startXl, endXl, grid.xlineMin, grid.xlineMax);
  return head + std::max(0., fraction) * (end - head);
}
}

void SeismicMapLink::triggerSectionFromWellRoute(const std::vector<glm::dvec2> &vertices,
    const std::vector<seismic::SectionWellInfo> &wells, const QStringList &wellIds, const QStringList &vertexWellIds)
{
  auto wellheads = vertices;
  const bool captured = !vertexWellIds.isEmpty();
  if (captured) {
    if (size_t(vertexWellIds.size()) != vertices.size()) {
      emit sectionExtractedFromMap(false, tr("吸附井标识与剖面顶点数量不一致"));
      return;
    }
    for (qsizetype i=0; i<vertexWellIds.size(); ++i) {
      const auto &id = vertexWellIds[i];
      if (id.isEmpty()) continue;
      const auto well = std::find_if(wells.begin(), wells.end(), [&](const auto &w){ return w.wellId == id; });
      if (well == wells.end() || !std::isfinite(well->surfaceX) || !std::isfinite(well->surfaceY)) {
        emit sectionExtractedFromMap(false, tr("所选井缺少有效井口坐标"));
        return;
      }
      wellheads[size_t(i)] = {well->surfaceX, well->surfaceY};
    }
  }
  auto route = seismic::extendWellSectionRoute(wellheads, wells, wellIds,
      !captured || !vertexWellIds.front().isEmpty(), !captured || !vertexWellIds.back().isEmpty());
  if (m_gridGeom.valid && wellheads.size() >= 2) {
    if (route.front() != wellheads.front())
      route.front() = clipWellRouteExtension(m_gridGeom, wellheads.front(), route.front());
    if (route.back() != wellheads.back())
      route.back() = clipWellRouteExtension(m_gridGeom, wellheads.back(), route.back());
  }
  QVector<QgsPointXY> points;
  for (const auto &p : route) points.append(QgsPointXY(p.x, p.y));
  extractMappedRoute(points, tr("连井剖面 · %1 口井").arg(wellIds.size()), wellIds, wells);
}

void SeismicMapLink::triggerSectionFromMapPolyline(const QVector<QgsPointXY> &mapPoints, const QString &title,const QStringList &wellIds)
{
  extractMappedRoute(mapPoints,title,wellIds,{});
}

void SeismicMapLink::extractMappedRoute(const QVector<QgsPointXY> &mapPoints, const QString &title,const QStringList &wellIds,
    const std::vector<seismic::SectionWellInfo> &sectionWells)
{
  if (mapPoints.size() < 2)
  {
    emit sectionExtractedFromMap(false, tr("折线至少需要两个点"));
    return;
  }

  if (!m_volume || !m_gridGeom.valid)
  {
    emit sectionExtractedFromMap(false, tr("未加载有效地震体或测网几何"));
    return;
  }

  std::vector<glm::ivec2> pathPoints;
  std::vector<glm::dvec2> mapPolyline;
  for (const auto &pt : mapPoints)
  {
    int inl = 0, xl = 0;
    QString reason;
    if (!std::isfinite(pt.x()) || !std::isfinite(pt.y()) ||
        !m_gridGeom.xyToInlineXline(pt.x(), pt.y(), &inl, &xl, &reason)) {
      emit sectionExtractedFromMap(
          false,
          tr("节点位于地震范围外，保留完整路径后请重新绘制：%1").arg(reason));
      return;
    }
    if(m_volume->Index()&&!m_volume->InlineValues().empty()&&!m_volume->XlineValues().empty()) {
      double actualIl=0,actualXl=0;
      m_gridGeom.xyToInlineXlineContinuous(pt.x(),pt.y(),&actualIl,&actualXl);
      inl=m_volume->FindNearestInlineValue(actualIl);xl=m_volume->FindNearestXlineValue(actualXl);
    }
    if (!pathPoints.empty() && pathPoints.back() == glm::ivec2(inl, xl))
      continue;
    pathPoints.push_back({inl, xl});
    // The extractor uses the snapped grid path, so overlays use that same path.
    double x, y;
    m_gridGeom.inlineXlineToXy(inl, xl, &x, &y);
    mapPolyline.push_back({x, y});
  }

  if (pathPoints.size() < 2)
  {
    emit sectionExtractedFromMap(false, tr("拾取的折线点位于地震工区有效范围外"));
    return;
  }

  // 壳订阅：折线已换算成测线序——剖面 dock 走异步提取 + show/raise。
  emit sectionExtractRequested(
      m_volume, pathPoints,
      title.isEmpty() ? tr("地图折线剖面") : title, mapPolyline,wellIds,sectionWells);
  emit sectionExtractedFromMap(true, QString());
}

namespace
{
// PW-064（缓解）：悬停/点击每次 fromWkt 解析本地测网 CRS 代价高——按 WKT 文本
// 缓存（GUI 线程调用；thread_local 保证跨线程也安全）。坐标变换对象本身仍由
// mapreference::transformPoint 构造（共享助手，未改）。
QgsCoordinateReferenceSystem cachedLocalGridCrs()
{
  thread_local QString wkt;
  thread_local QgsCoordinateReferenceSystem crs;
  const QString now = DataCatalog::localGridCrsWkt();
  if (now != wkt || !crs.isValid())
  {
    wkt = now;
    crs = QgsCoordinateReferenceSystem::fromWkt(now);
  }
  return crs;
}
} // namespace

bool SeismicMapLink::isWellSelectionOrigin(const QString &origin)
{
  // I4（W3）：井域 origin 的封闭集合。well_map = 井层自身回声（本类早已
  // 跳过，此处一并登记）；datatree/datapreview = 数据页/预览页的 wellSelected
  // 广播（open_well_view 复用的旧路径）；agent_navigation = I4 select/clear；
  // rebind = WellMapLink 井层重绑恢复。这些载荷按业务约定只含井 ID——
  // 避免选井触发地震线层的整层扫描与误选/清空（同字串 line_id 隔离）。
  return origin == QLatin1String("well_map") || origin == QLatin1String("datatree") ||
         origin == QLatin1String("datapreview") ||
         origin == QLatin1String("agent_navigation") || origin == QLatin1String("rebind") ||
         origin == QLatin1String("evidence_well"); // 审查修复（I4-R6）：证据井来源同属井域
}

void SeismicMapLink::invalidateIndex() { m_indexDirty = true; }

void SeismicMapLink::rebuildIndex()
{
  if (!m_indexDirty || !m_layer)
    return;
  m_identityIndex.clear();
  const int index = m_layer->fields().indexOf(m_idField);
  if (index < 0)
    return;
  ++m_indexBuilds;
  QgsFeatureRequest request;
  request.setSubsetOfAttributes(QgsAttributeList{index});
  request.setFlags(Qgis::FeatureRequestFlag::NoGeometry);
  QgsFeatureIterator features = m_layer->getFeatures(request);
  QgsFeature feature;
  while (features.nextFeature(feature))
    m_identityIndex[feature.attribute(index).toString()].insert(feature.id());
  m_indexDirty = false;
}

void SeismicMapLink::onContextSelection(const QStringList &ids, const QString &origin)
{
  if (!m_layer || origin == QLatin1String("seismic_map"))
    return;
  // I4（W3）：井域来源隔离——井选择（含 Agent 的 select/clear 与预览页
  // wellSelected 旧广播）不触碰地震线层：不扫描、不选择、不清空。
  if (isWellSelectionOrigin(origin))
    return;

  const int idx = m_layer->fields().indexOf(m_idField);
  if (idx < 0)
    return;

  // ID→FID 索引按图层编辑信号失效，选择同步不再每次整层扫描（#963）。
  rebuildIndex();
  QgsFeatureIds fids;
  for (const QString &id : ids)
    fids.unite(m_identityIndex.value(id));

  {
    const QSignalBlocker blocker(m_layer);
    m_layer->selectByIds(fids);
  }
  m_layer->triggerRepaint();
}

void SeismicMapLink::onSectionTraceHovered(
    int, double, double, float, double mapX, double mapY)
{
  if (!m_canvas)
    return;

  if (!std::isfinite(mapX) || !std::isfinite(mapY)) {
    if (m_cursorMarker)
      m_cursorMarker->hide();
    return;
  }

  if (!m_cursorMarker)
  {
    m_cursorMarker = new QgsVertexMarker(m_canvas);
    m_cursorMarker->setIconType(QgsVertexMarker::ICON_CROSS);
    m_cursorMarker->setColor(QColor(QStringLiteral("#1B73D0")));
    m_cursorMarker->setIconSize(14);
    m_cursorMarker->setPenWidth(2);
  }

  QgsPointXY mapped(mapX, mapY);
  const auto destCrs = m_canvas->mapSettings().destinationCrs();
  if (destCrs.isValid()) {
    if (!paleo::mapreference::transformPoint(m_canvas, QgsPointXY(mapX, mapY),
        m_sourceCrs.isEmpty()?cachedLocalGridCrs():QgsCoordinateReferenceSystem(m_sourceCrs),
        destCrs, &mapped)) { m_cursorMarker->hide(); return; }
  }
  m_cursorMarker->setCenter(mapped);
  m_cursorMarker->show();
}

void SeismicMapLink::onSectionTraceClicked(
    int, double, double, float, double mapX, double mapY)
{
  if (!m_canvas)
    return;

  if (std::isfinite(mapX) && std::isfinite(mapY)) {
    QgsPointXY mapped(mapX, mapY);
    const auto destCrs = m_canvas->mapSettings().destinationCrs();
    if (destCrs.isValid()) {
      if (!paleo::mapreference::transformPoint(m_canvas, QgsPointXY(mapX, mapY),
          m_sourceCrs.isEmpty()?cachedLocalGridCrs():QgsCoordinateReferenceSystem(m_sourceCrs),
          destCrs, &mapped)) return;
    }
    m_canvas->setCenter(mapped);
    m_canvas->refresh();
  }
}

void SeismicMapLink::onSectionPathCaptured(const QVector<QgsPointXY> &points,
                                           const QStringList &wellIds, const QStringList &vertexWellIds)
{
  if (!m_canvas) return;
  QVector<QgsPointXY> local;
  for (const auto &point : points) {
    QgsPointXY transformed;
    if (!paleo::mapreference::transformPoint(m_canvas, point, m_canvas->mapSettings().destinationCrs(),
        m_sourceCrs.isEmpty()?cachedLocalGridCrs():QgsCoordinateReferenceSystem(m_sourceCrs), &transformed)) {
      emit sectionExtractedFromMap(false, tr("无法把地图位置换算到地震测网，请检查工程坐标设置"));
      return;
    }
    local << transformed;
  }
  if (wellIds.size() >= 2 && vertexWellIds.size() == local.size() && m_volume && m_gridGeom.valid) {
    std::vector<glm::dvec2> vertices;
    vertices.reserve(local.size());
    for (const auto &point : local) vertices.emplace_back(point.x(), point.y());
    emit snappedWellRouteCaptured(vertices, wellIds, vertexWellIds);
    return;
  }
  triggerSectionFromMapPolyline(
      local, wellIds.size() >= 2
                 ? tr("连井剖面 · %1 口井").arg(wellIds.size())
                 : tr("地图拾取任意剖面"), wellIds.size() < 2 && !vertexWellIds.isEmpty() ? QStringList{} : wellIds);
}

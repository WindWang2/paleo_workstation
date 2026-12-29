// 层：功能
#include "seismicmaplink.h"
#include <QDebug>
#include "domain/fspathutils.h"
#include "domain/seismic/sectionwellprojector.h"
#include "domain/seismic/sgycoordinatemapper.h"
#include "domain/seismic/sgyvolume.h"
#include "qgis/maplinkiface.h"
#include "qgis/mapselectionlink.h"
#include "selectioncontext.h"
#include "services/seismicsource.h"

#include <algorithm>
#include <cmath>

SeismicMapLink::SeismicMapLink(QObject *canvas, SelectionContext *ctx, QObject *parent)
  : QObject(parent), m_ctx(ctx)
{
  paleo::maplink::LayerSelectionLink::Callbacks cb;
  cb.isBroadcasting = [this] { return m_ctx && m_ctx->broadcasting(); };
  cb.layerSelectionChanged = [this](const QStringList &ids) {
    if (!m_ctx)
      return;
    if (ids.isEmpty())
      m_ctx->clear(QStringLiteral("seismic_map"));
    else
      m_ctx->setSelection(ids, QStringLiteral("seismic_map"));
  };
  m_layerLink = std::make_unique<paleo::maplink::LayerSelectionLink>(this, std::move(cb));
  m_cursorLink = paleo::maplink::createCanvasCursorBackend(canvas);
  if (m_ctx)
    connect(m_ctx, &SelectionContext::selectionChanged,
            this, &SeismicMapLink::onContextSelection);
}

SeismicMapLink::~SeismicMapLink() = default;

void SeismicMapLink::setSeismicLayer(QObject *lineLayer, const QString &idField)
{
  m_layerLink->setLayer(lineLayer, idField);
}

QObject *SeismicMapLink::seismicLayer() const
{
  return m_layerLink->layer();
}

int SeismicMapLink::identityIndexBuilds() const
{
  return m_layerLink->identityIndexBuilds();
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
} // namespace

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
    for (qsizetype i = 0; i < vertexWellIds.size(); ++i) {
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
  QVector<QPointF> points;
  for (const auto &p : route) points.append(QPointF(p.x, p.y));
  extractMappedRoute(points, tr("连井剖面 · %1 口井").arg(wellIds.size()), wellIds, wells);
}

void SeismicMapLink::triggerSectionFromMapPolyline(const QVector<QPointF> &mapPoints,
                                                   const QString &title,
                                                   const QStringList &wellIds)
{
  extractMappedRoute(mapPoints, title, wellIds, {});
}

void SeismicMapLink::extractMappedRoute(const QVector<QPointF> &mapPoints, const QString &title,
    const QStringList &wellIds, const std::vector<seismic::SectionWellInfo> &sectionWells)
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
    if (m_volume->Index() && !m_volume->InlineValues().empty() && !m_volume->XlineValues().empty()) {
      double actualIl = 0, actualXl = 0;
      m_gridGeom.xyToInlineXlineContinuous(pt.x(), pt.y(), &actualIl, &actualXl);
      inl = m_volume->FindNearestInlineValue(actualIl);
      xl = m_volume->FindNearestXlineValue(actualXl);
    }
    if (!pathPoints.empty() && pathPoints.back() == glm::ivec2(inl, xl))
      continue;
    pathPoints.push_back({inl, xl});
    double x, y;
    m_gridGeom.inlineXlineToXy(inl, xl, &x, &y);
    mapPolyline.push_back({x, y});
  }

  if (pathPoints.size() < 2)
  {
    emit sectionExtractedFromMap(false, tr("拾取的折线点位于地震工区有效范围外"));
    return;
  }

  emit sectionExtractRequested(
      m_volume, pathPoints,
      title.isEmpty() ? tr("地图折线剖面") : title, mapPolyline, wellIds, sectionWells);
  emit sectionExtractedFromMap(true, QString());
}

bool SeismicMapLink::isWellSelectionOrigin(const QString &origin)
{
  return origin == QLatin1String("well_map") || origin == QLatin1String("datatree") ||
         origin == QLatin1String("datapreview") ||
         origin == QLatin1String("agent_navigation") || origin == QLatin1String("rebind") ||
         origin == QLatin1String("evidence_well");
}

void SeismicMapLink::onContextSelection(const QStringList &ids, const QString &origin)
{
  if (!m_layerLink->layer() || origin == QLatin1String("seismic_map"))
    return;
  if (isWellSelectionOrigin(origin))
    return;
  m_layerLink->applyBusinessSelection(ids);
}

void SeismicMapLink::onSectionTraceHovered(
    int, double, double, float, double mapX, double mapY)
{
  m_cursorLink->showAt(mapX, mapY, m_sourceCrs);
}

void SeismicMapLink::onSectionTraceClicked(
    int, double, double, float, double mapX, double mapY)
{
  m_cursorLink->centerAt(mapX, mapY, m_sourceCrs);
}

void SeismicMapLink::onSectionPathCaptured(const QVector<QPointF> &points,
                                           const QStringList &wellIds,
                                           const QStringList &vertexWellIds)
{
  if (!m_cursorLink->hasCanvas())
    return;
  QVector<QPointF> local;
  if (!m_cursorLink->transformCanvasPointsToSource(points, m_sourceCrs, &local))
  {
    emit sectionExtractedFromMap(false, tr("无法把地图位置换算到地震测网，请检查工程坐标设置"));
    return;
  }
  if (wellIds.size() >= 2 && vertexWellIds.size() == local.size() && m_volume && m_gridGeom.valid)
  {
    std::vector<glm::dvec2> vertices;
    vertices.reserve(local.size());
    for (const auto &point : local)
      vertices.emplace_back(point.x(), point.y());
    emit snappedWellRouteCaptured(vertices, wellIds, vertexWellIds);
    return;
  }
  triggerSectionFromMapPolyline(
      local, wellIds.size() >= 2
                 ? tr("连井剖面 · %1 口井").arg(wellIds.size())
                 : tr("地图拾取任意剖面"),
      wellIds.size() < 2 && !vertexWellIds.isEmpty() ? QStringList{} : wellIds);
}

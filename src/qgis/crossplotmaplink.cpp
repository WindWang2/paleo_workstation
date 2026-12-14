// 层：QGIS 封装
#include "crossplotmaplink.h"
#include "catalog/datacatalog.h"
#include <cmath>
#include <qgscoordinatetransform.h>
#include <qgsgeometry.h>
#include <qgsmapcanvas.h>
#include <qgsproject.h>
#include <qgsrectangle.h>
#include <qgsrubberband.h>
namespace paleo::crossplot {
namespace {
// GeoTIFF 往返会丢掉规范 ENGCRS 的 EDATUM 子句（只剩 LOCAL_CS+单位），
// PROJ 因此不能把退化样本 CRS 配到工程画布/显式配准操作。与
// MappingArtifactWriter 上图恢复同口径，先把这种退化序列化恢复为规范
// CRS，再统一走原有坐标转换。绝不按「都是米制 engineering CRS」直通——
// 不同局部网格的基准/轴向/名称可能不同，非规范网格仍必须如实拒绝。
QString withoutLocalDatum(QString wkt)
{
  const int start = wkt.indexOf(QStringLiteral("LOCAL_DATUM["));
  if (start < 0)
    return wkt;
  int depth = 0;
  for (int i = start; i < wkt.size(); ++i) {
    if (wkt.at(i) == QLatin1Char('['))
      ++depth;
    else if (wkt.at(i) == QLatin1Char(']')) {
      --depth;
      if (depth == 0) {
        int end = i + 1;
        if (end < wkt.size() && wkt.at(end) == QLatin1Char(','))
          ++end;
        wkt.remove(start, end - start);
        return wkt;
      }
    }
  }
  return wkt;
}

void restoreCanonicalPaleoGrid(QgsCoordinateReferenceSystem &crs)
{
  // 局部构造而非常驻 static：测试进程在 exitQgis 后析构函数静态对象会把
  // CRS 引用计数拖过 QGIS/PROJ 关闭边界。恢复只在用户定位/高亮入口发生，
  // 一次 WKT 解析相对坐标操作可忽略。
  const QgsCoordinateReferenceSystem canonical =
      QgsCoordinateReferenceSystem::fromWkt(DataCatalog::localGridCrsWkt());
  if (!canonical.isValid() || crs == canonical ||
      crs.type() != Qgis::CrsType::Engineering ||
      crs.mapUnits() != Qgis::DistanceUnit::Meters)
    return;
  const QString wkt = crs.toWkt();
  // 只接「datum 子句被序列化丢掉/降为 unknown」的退化网格；带有另一个
  // 具名 datum 的同名 engineering CRS 仍是另一个网格。剥掉规范网格自己
  // 的 datum 后逐项比较名称、单位、轴向与顺序，避免把同单位的异网格误判
  // 成 Paleo 工程网格。
  const bool datumDegraded =
      !wkt.contains(QStringLiteral("LOCAL_DATUM[")) ||
      wkt.contains(QStringLiteral("LOCAL_DATUM[\"unknown\""), Qt::CaseInsensitive);
  if (!datumDegraded)
    return;
  if (withoutLocalDatum(wkt) == withoutLocalDatum(canonical.toWkt()))
    crs = canonical;
}
} // namespace

CrossplotMapLink::CrossplotMapLink(QgsMapCanvas *c, QObject *p)
    : QObject(p), m_canvas(c) {}
CrossplotMapLink::~CrossplotMapLink() { clear(); }
void CrossplotMapLink::clear() {
  delete m_band;
  m_band = nullptr;
}
bool CrossplotMapLink::coordinate(const SampleSet &s, int index, double *x,
                                  double *y, QString *e) const {
  auto fail = [&](const QString &t) {
    if (e)
      *e = t;
    return false;
  };
  if (!m_canvas || index < 0 || index >= s.locations.size() ||
      !s.locations[index].hasXY)
    return fail(tr("样本没有可定位的地图坐标"));
  const auto &loc = s.locations[index];
  if (!std::isfinite(loc.x) || !std::isfinite(loc.y))
    return fail(tr("样本坐标不是有限值"));
  auto source = QgsCoordinateReferenceSystem::fromWkt(
      s.grid.crs.isEmpty() ? DataCatalog::localGridCrsWkt() : s.grid.crs);
  if (!source.isValid())
    return fail(tr("样本 CRS 无效"));
  restoreCanonicalPaleoGrid(source);
  QgsPointXY point(loc.x, loc.y);
  const auto destination = m_canvas->mapSettings().destinationCrs();
  if (source != destination) {
    try {
      QgsCoordinateTransform transform(source, destination, m_canvas->mapSettings().transformContext());
      if (!transform.isValid())
        return fail(tr("无法建立坐标转换，请检查坐标系和基准操作。"));
      point = transform.transform(point);
    } catch (const QgsCsException &ex) {
      return fail(ex.what());
    }
  }
  *x = point.x();
  *y = point.y();
  if (!std::isfinite(*x) || !std::isfinite(*y))
    return fail(tr("坐标转换没有返回有限位置"));
  return true;
}
bool CrossplotMapLink::locate(const SampleSet &s, int sample, QString *e) {
  double x, y;
  if (!coordinate(s, sample, &x, &y, e))
    return false;
  // A well gets a 1km window in the local engineering grid. Raster locations
  // get a 16-pixel window. Transform its corners as well as its center so
  // projected/geographic destination units never inherit a metre span.
  const double dx =
      s.grid.spatial
          ? 8 * (std::abs(s.grid.transform[1]) + std::abs(s.grid.transform[2]))
          : 500;
  const double dy =
      s.grid.spatial
          ? 8 * (std::abs(s.grid.transform[4]) + std::abs(s.grid.transform[5]))
          : 500;
  SampleSet footprint;
  footprint.grid = s.grid;
  for (double sx : {-dx, dx})
    for (double sy : {-dy, dy}) {
      auto loc = s.locations[sample];
      loc.x += sx;
      loc.y += sy;
      footprint.locations << loc;
    }
  QgsRectangle extent(x, y, x, y);
  for (int i = 0; i < footprint.locations.size(); ++i) {
    double px, py;
    if (!coordinate(footprint, i, &px, &py, e))
      return false;
    extent.combineExtentWith(px, py);
  }
  m_canvas->setExtent(extent);
  m_canvas->refresh();
  return true;
}
bool CrossplotMapLink::highlight(const SampleSet &s,
                                 const QVector<int> &indices, QString *error) {
  clear();
  if (indices.isEmpty())
    return true;
  if (!m_canvas) {
    if (error)
      *error = tr("地图画布不可用");
    return false;
  }
  auto source = QgsCoordinateReferenceSystem::fromWkt(
      s.grid.crs.isEmpty() ? DataCatalog::localGridCrsWkt() : s.grid.crs);
  if (!source.isValid()) {
    if (error)
      *error = tr("样本 CRS 无效");
    return false;
  }
  restoreCanonicalPaleoGrid(source);
  const auto destination = m_canvas->mapSettings().destinationCrs();
  const bool reproject = source != destination;
  QgsCoordinateTransform transform(source, destination, m_canvas->mapSettings().transformContext());
  if (reproject && !transform.isValid()) {
    if (error)
      *error = tr("无法建立坐标转换，请检查坐标系和基准操作。");
    return false;
  }
  QgsMultiPointXY points;
  points.reserve(indices.size());
  try {
    for (int index : indices) {
      if (index < 0 || index >= s.locations.size() ||
          !s.locations[index].hasXY) {
        if (error)
          *error = tr("选区含不可定位样本");
        return false;
      }
      const auto &loc = s.locations[index];
      QgsPointXY point(loc.x, loc.y);
      if (reproject)
        point = transform.transform(point);
      points << point;
    }
  } catch (const QgsCsException &ex) {
    if (error)
      *error = ex.what();
    return false;
  }
  m_band = new QgsRubberBand(m_canvas, Qgis::GeometryType::Point);
  m_band->setColor(m_canvas->palette().highlight().color());
  m_band->setWidth(2);
  m_band->setIcon(QgsRubberBand::ICON_CIRCLE);
  m_band->setIconSize(4);
  m_band->setToGeometry(QgsGeometry::fromMultiPointXY(points), nullptr);
  return true;
}
} // namespace paleo::crossplot

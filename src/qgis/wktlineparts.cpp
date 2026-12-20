// 层：QGIS 封装
#include "wktlineparts.h"

#include <qgsgeometry.h>
#include <qgspointxy.h>
#include <qgswkbtypes.h>

namespace paleo::qgis {

QVector<QVector<QPointF>> parseLineWktParts(const QString &wkt, bool *isEmptyOut) {
  const QgsGeometry geometry = QgsGeometry::fromWkt(wkt);
  const bool empty = geometry.isNull() || geometry.isEmpty();
  if (isEmptyOut) {
    *isEmptyOut = empty;
  }
  if (empty || QgsWkbTypes::geometryType(geometry.wkbType()) != Qgis::GeometryType::Line) {
    return {};
  }
  const QgsMultiPolylineXY parts =
      geometry.isMultipart() ? geometry.asMultiPolyline() : QgsMultiPolylineXY{geometry.asPolyline()};
  QVector<QVector<QPointF>> out;
  out.reserve(parts.size());
  for (const QgsPolylineXY &pl : parts) {
    QVector<QPointF> vertices;
    vertices.reserve(pl.size());
    for (const QgsPointXY &pt : pl) {
      vertices.append(pt.toQPointF());
    }
    out.append(std::move(vertices));
  }
  return out;
}

QVector<QVector<QPointF>> parsePolygonWktRings(const QString &wkt, bool *isEmptyOut) {
  const QgsGeometry geometry = QgsGeometry::fromWkt(wkt);
  const bool empty = geometry.isNull() || geometry.isEmpty();
  if (isEmptyOut) {
    *isEmptyOut = empty;
  }
  if (empty || QgsWkbTypes::geometryType(geometry.wkbType()) != Qgis::GeometryType::Polygon) {
    return {};
  }
  const QgsMultiPolygonXY multi =
      geometry.isMultipart() ? geometry.asMultiPolygon() : QgsMultiPolygonXY{geometry.asPolygon()};
  QVector<QVector<QPointF>> out;
  out.reserve(multi.size());
  for (const QgsPolygonXY &poly : multi) {
    if (poly.isEmpty()) {
      continue;
    }
    const QgsPolylineXY &ring = poly.front();
    if (ring.size() < 3) {
      continue;
    }
    QVector<QPointF> vertices;
    vertices.reserve(ring.size());
    for (const QgsPointXY &pt : ring) {
      vertices.append(pt.toQPointF());
    }
    out.append(std::move(vertices));
  }
  return out;
}

} // namespace paleo::qgis

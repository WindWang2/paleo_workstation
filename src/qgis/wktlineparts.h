// 层：QGIS 封装
#pragma once

#include "domain/paleoexport.h"

#include <QPointF>
#include <QString>
#include <QVector>

namespace paleo::qgis {

// 解析 WKT 线/多线几何为纯 Qt 折线部件列表（无任何 qgs*.h 暴露）。
// 空串、非线几何或无效 WKT 返回空列表，并置 *isEmptyOut（true = null/空几何）。
PALEO_DATA_GIS_EXPORT QVector<QVector<QPointF>> parseLineWktParts(const QString &wkt,
                                                                  bool *isEmptyOut = nullptr);

// 解析 WKT 面/多面几何的外环列表（multipart 一并展开，仅保留 >= 3 顶点的环；
// 无任何 qgs*.h 暴露）。空串、非面几何或无效 WKT 返回空列表。
PALEO_DATA_GIS_EXPORT QVector<QVector<QPointF>> parsePolygonWktRings(const QString &wkt,
                                                                     bool *isEmptyOut = nullptr);

} // namespace paleo::qgis

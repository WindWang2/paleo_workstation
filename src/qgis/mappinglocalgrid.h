// 层：QGIS 封装
#pragma once

#include "domain/paleoexport.h"

#include <QString>

class QgsCoordinateReferenceSystem;

namespace paleo::qgis {

PALEO_DATA_GIS_EXPORT bool isProjectLocalGridCrs(const QgsCoordinateReferenceSystem &c);
PALEO_DATA_GIS_EXPORT bool isLocalGridCrs(const QgsCoordinateReferenceSystem &c);
PALEO_DATA_GIS_EXPORT bool acceptsLocalGrid(const QgsCoordinateReferenceSystem &c);

PALEO_DATA_GIS_EXPORT bool isProjectLocalGridCrsWkt(const QString &wkt);
PALEO_DATA_GIS_EXPORT bool isLocalGridCrsWkt(const QString &wkt);
PALEO_DATA_GIS_EXPORT bool acceptsLocalGridWkt(const QString &wkt);

} // namespace paleo::qgis

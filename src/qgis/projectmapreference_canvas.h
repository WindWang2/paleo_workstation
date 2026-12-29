// 层：QGIS 封装
#pragma once
#include "domain/paleoexport.h"

#include <qgscoordinatereferencesystem.h>
#include <qgspointxy.h>
#include <qgsrectangle.h>

class QgsMapCanvas;

namespace paleo::mapreference
{
PALEO_DATA_GIS_GUI_EXPORT bool transformPoint(
    QgsMapCanvas *canvas,
    const QgsPointXY &point,
    const QgsCoordinateReferenceSystem &source,
    const QgsCoordinateReferenceSystem &destination,
    QgsPointXY *result);

PALEO_DATA_GIS_GUI_EXPORT QgsRectangle mapExtent(
    QgsMapCanvas *canvas,
    const QgsRectangle &extent,
    const QgsCoordinateReferenceSystem &source);

PALEO_DATA_GIS_GUI_EXPORT QString attribution(QgsMapCanvas *canvas);
} // namespace paleo::mapreference

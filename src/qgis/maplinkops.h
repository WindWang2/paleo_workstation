// 层：QGIS 封装
#pragma once

#include "domain/paleoexport.h"

#include <QObject>

class QgsMapCanvas;

namespace paleo::maplink
{

// Helper for callers that only forward-declare QgsMapCanvas.
// Also ensures the GUI cursor backend factory is registered with headless paleo_data_gis.
PALEO_DATA_GIS_GUI_EXPORT QObject *canvasAsObject(QgsMapCanvas *canvas);
PALEO_DATA_GIS_GUI_EXPORT void registerMapLinkGuiBackend();

} // namespace paleo::maplink

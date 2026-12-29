// 层：QGIS 封装
#pragma once
#include "domain/paleoexport.h"

namespace QgisGuiRuntime
{
// Registers QGIS native attribute editor widgets (must run after QgisRuntime::initialize).
PALEO_DATA_GIS_GUI_EXPORT void initEditors();
} // namespace QgisGuiRuntime

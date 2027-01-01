// 层：QGIS 封装
#pragma once
#include "domain/paleoexport.h"

class QWidget;
class QgsPrintLayout;

// qgis/layoutpreview — QgsLayoutView 的薄壳工厂入口（#531）。
// 仅前向声明 QWidget / QgsPrintLayout，避免视图层经 qgis 头传递引入 QtWidgets
//（保持 check_layering.py --transitive 的 ui_qtwidgets_notes 基线不涨）。
// 实现位于 layoutpreview.cpp（paleo_data_gis_gui）。
namespace PaleoLayoutExport {
PALEO_DATA_GIS_GUI_EXPORT QWidget *createLayoutPreview(QWidget *parent = nullptr);
PALEO_DATA_GIS_GUI_EXPORT void setLayoutPreviewLayout(QWidget *preview, QgsPrintLayout *layout);
PALEO_DATA_GIS_GUI_EXPORT void zoomLayoutPreviewFull(QWidget *preview);
} // namespace PaleoLayoutExport

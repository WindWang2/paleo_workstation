// 层：QGIS 封装
#pragma once
#include "domain/paleoexport.h"

#include <functional>

class QObject;
class QgsAdvancedDigitizingDockWidget;
class QgsMapCanvas;
class QgsMapTool;
class QgsVectorLayer;

// qgis/faciespartitiontoolfactory — 相面分割/涂绘捕获工具的无 QtWidgets 工厂头。
// 供视图层（editingtoolbar.cpp）仅引用工厂入口而不引入 qgsmaptoolcapture.h 传递闭包。
namespace FaciesPartitionEditor {
enum class PartitionOperation { Split, Paint };
// PR-1.3b：捕获工具工厂归入 paleo_data_gis_gui，使 faciespartitioneditor 保持无头。
PALEO_DATA_GIS_GUI_EXPORT QgsMapTool *createCaptureTool(QgsMapCanvas *canvas,
                                                        QgsAdvancedDigitizingDockWidget *cad,
                                                        QgsVectorLayer *layer,
                                                        PartitionOperation operation,
                                                        const std::function<int()> &targetCode,
                                                        const std::function<void()> &aborted,
                                                        QObject *context = nullptr);
} // namespace FaciesPartitionEditor

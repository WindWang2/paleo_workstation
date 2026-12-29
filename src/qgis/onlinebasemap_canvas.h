// 层：QGIS 封装
#pragma once
#include "domain/paleoexport.h"

#include <QString>
#include <functional>

class QgsMapCanvas;
class QgsMapLayer;

namespace paleo::onlinebasemap
{
// 联网背景未完成时，QGIS 单独绘制可见矢量与原生标注，避免井点等待瓦片。
PALEO_DATA_GIS_GUI_EXPORT void enableResponsiveForeground(QgsMapCanvas *canvas);

PALEO_DATA_GIS_GUI_EXPORT bool canOverlay(const QgsMapCanvas *canvas, QString *reason = nullptr);

// 在线底图渲染失败（离线/被墙/超时）回调；timeoutMs 内画布仍未出完图也报超时。
PALEO_DATA_GIS_GUI_EXPORT void watchFailures(
    QgsMapCanvas *canvas,
    QgsMapLayer *layer,
    int timeoutMs,
    const std::function<void(const QString &)> &onFailure);
} // namespace paleo::onlinebasemap

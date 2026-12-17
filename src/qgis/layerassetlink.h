// 层：QGIS 封装
#pragma once

#include <QString>

class QgisLayerService;

namespace paleo::qgis {

//! 在 QgsMapLayer 自定义属性上登记 layerId ↔ catalog assetId 关联。
void stampLayerAssetLink(QgisLayerService *layers, const QString &layerId, const QString &assetId);

} // namespace paleo::qgis

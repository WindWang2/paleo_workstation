// 层：QGIS 封装
#include "layerassetlink.h"

#include "qgislayerservice.h"

#include <qgsmaplayer.h>

namespace paleo::qgis {

void stampLayerAssetLink(QgisLayerService *layers, const QString &layerId, const QString &assetId)
{
  if (!layers || layerId.isEmpty() || assetId.isEmpty())
    return;
  if (QgsMapLayer *layer = layers->layer(layerId))
    layer->setCustomProperty(QStringLiteral("paleoAssetId"), assetId);
}

} // namespace paleo::qgis

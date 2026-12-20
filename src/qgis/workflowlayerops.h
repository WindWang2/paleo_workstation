// 层：QGIS 封装
#pragma once

#include "domain/paleoexport.h"

#include <QString>

#include <functional>

class DataCatalog;
class QObject;
class QgisLayerService;

namespace paleo::qgis {

enum class WellSitingLayerStyle {
  Holes,
  PlannedWells,
};

// 实例化临时配准矢量层并挂告警橙虚线/三角点/半透明面样式（零 qgs*.h 暴露）。
PALEO_DATA_GIS_EXPORT bool applyProvisionalVectorStyle(QgisLayerService *layers,
                                                       const QString &layerId,
                                                       QString *error = nullptr);

// 以空 CRS 创建单波段 Float32 GeoTIFF（调用方随后自行 GDALSetProjection；
// 返回值等价 GDALDatasetH，失败返回 nullptr，不向功能层暴露 qgs*.h）。
PALEO_DATA_GIS_EXPORT void *createFloatRasterNoCrs(const QString &outPath,
                                                   int nCols,
                                                   int nRows,
                                                   const double geoTransform[6],
                                                   double nodata);

// 井属性矢量层句柄入口（返回 QObject* 避免功能层头文件/源依赖 QgsVectorLayer）。
PALEO_DATA_GIS_EXPORT QObject *openWellAttributeLayer(DataCatalog *catalog,
                                                      const QString &dir,
                                                      QgisLayerService *layers,
                                                      bool factors,
                                                      bool create,
                                                      QString *error = nullptr);
PALEO_DATA_GIS_EXPORT bool openWellFormationLayer(DataCatalog *catalog,
                                                  const QString &dir,
                                                  QgisLayerService *layers,
                                                  bool create,
                                                  QString *error = nullptr);
PALEO_DATA_GIS_EXPORT bool isVectorLayerEditable(const QObject *layerObj);
PALEO_DATA_GIS_EXPORT bool observeVectorLayerEdits(
    QObject *layerObj,
    QObject *receiver,
    const std::function<void()> &onEditingChanged,
    const std::function<void()> &onAfterCommit);

// 实例化井网辅助图层、刷新范围并挂对应样式（空洞面 / 计划井点）。
PALEO_DATA_GIS_EXPORT bool refreshAndStyleWellSitingLayer(QgisLayerService *layers,
                                                          const QString &layerId,
                                                          WellSitingLayerStyle style,
                                                          QString *error = nullptr);

} // namespace paleo::qgis

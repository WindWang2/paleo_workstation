// 层：QGIS 封装
#pragma once

#include "domain/paleoexport.h"

#include <QList>
#include <QRectF>
#include <QString>
#include <QVariant>
#include <QVariantList>

#include <functional>

class QgisLayerService;
class QgisProcessingService;
namespace MappingArtifactWriter {
struct ComposeReceipt;
}

namespace paleo::qgis {

// 按作业快照打开栅格/矢量来源并调用 MappingArtifactWriter::composeRaster
// （头文件零 qgs*.h 暴露）。
PALEO_DATA_GIS_EXPORT bool composeRasterFromSources(
    const QString &outputPath,
    const QVariantList &sources,
    const QVariantList &facies,
    const QList<double> &thresholds,
    QString *error,
    const std::function<bool()> &cancel = {},
    const std::function<void(double)> &progress = {},
    MappingArtifactWriter::ComposeReceipt *receipt = nullptr);

// 为聚类面产物补齐稳定要素身份字段（cluster_patches 图层）。
PALEO_DATA_GIS_EXPORT bool ensureClusterPatchIdentity(const QString &outputPath,
                                                      QString *error);

// 执行 paleo:paleo_facies_polygonize 并补齐身份字段与相属性同步。
PALEO_DATA_GIS_EXPORT bool runFaciesPolygonize(
    const QString &rasterUri,
    const QString &crsWkt,
    const QString &outputPath,
    const QString &valueRanges,
    const QVariantList &facies,
    QgisProcessingService *processing,
    const std::function<bool()> &cancelled,
    const std::function<void(double)> &progress,
    QVariant *provenanceOut,
    QString *error);

// 查询图层是否处于编辑态（layerId 经 QgisLayerService 解析，非矢量或不存在返回 false）。
PALEO_DATA_GIS_EXPORT bool isLayerEditable(QgisLayerService *layers,
                                           const QString &layerId);

// 将用户输入 CRS 标识转换为 WKT（无效输入返回空串）。
PALEO_DATA_GIS_EXPORT QString crsWktFromUserInput(const QString &crs);

// 实例化栅格层并返回其范围矩形（失败或非栅格返回 false）。
PALEO_DATA_GIS_EXPORT bool rasterLayerExtent(QgisLayerService *layers,
                                             const QString &layerId,
                                             QRectF *extentOut);

// 实例化图层；若为矢量层则创建父目录并写出 GPKG 快照（*isVectorOut = true）。
PALEO_DATA_GIS_EXPORT bool snapshotIfVectorLayer(QgisLayerService *layers,
                                                 const QString &layerId,
                                                 const QString &snapshotPath,
                                                 bool *isVectorOut,
                                                 QString *error);

} // namespace paleo::qgis

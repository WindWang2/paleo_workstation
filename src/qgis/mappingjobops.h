// 层：QGIS 封装
#pragma once

#include "domain/paleoexport.h"

#include <QByteArray>
#include <QList>
#include <QRectF>
#include <QString>
#include <QVariant>
#include <QVariantList>

#include <functional>
#include <memory>

class QgisLayerService;
class QgisProcessingService;
namespace MappingArtifactWriter {
struct ComposeReceipt;
}
namespace paleo::singlefactor {
struct CartographicConstraintParse;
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

// 持有独立栅格/矢量层的不透明 RAII 句柄（供 worker 线程隔离使用，零 qgs*.h 暴露）。
class PALEO_DATA_GIS_EXPORT OwnedMapLayer {
public:
  OwnedMapLayer() = default;
  static OwnedMapLayer openRaster(const QString &uri,
                                  const QString &name,
                                  const QString &provider);
  static OwnedMapLayer openVector(const QString &uri,
                                  const QString &name,
                                  const QString &provider);
  bool isValid() const;
  explicit operator bool() const { return isValid(); }
  QString source() const;
  void setCrsFromWkt(const QString &wkt);
  QVariant asInputParam() const;

private:
  explicit OwnedMapLayer(std::shared_ptr<void> layer) : m_layer(std::move(layer)) {}
  std::shared_ptr<void> m_layer;
};

struct LayerInputSnapshot {
  bool isLayer = false;
  bool isRaster = false;
  QString uri;
  QString provider;
  QString crsWkt;
};

// 实例化图层并打包为 Processing 输入参数 QVariant（可选返回 source）。
PALEO_DATA_GIS_EXPORT QVariant instantiateLayerInputParam(QgisLayerService *layers,
                                                          const QString &layerId,
                                                          QString *sourceOut = nullptr,
                                                          QString *error = nullptr);

// 从已声明图层中查找首个 layerId 前缀匹配且类型为 raster 的图层并打包为输入参数。
PALEO_DATA_GIS_EXPORT QVariant findFirstRasterInputParam(QgisLayerService *layers,
                                                         const QString &layerIdPrefix);

PALEO_DATA_GIS_EXPORT bool isLayerInputParam(const QVariant &value);
PALEO_DATA_GIS_EXPORT bool layerParamSource(const QVariant &value, QString *sourceOut = nullptr);
PALEO_DATA_GIS_EXPORT LayerInputSnapshot snapshotLayerInputParam(const QVariant &value);

// 将授权标识/用户输入 CRS 转为 GDAL WKT1（无效返回空）。
PALEO_DATA_GIS_EXPORT QByteArray crsAuthToGdalWkt1(const QString &auth);

// 以分析栅格的 CRS 解析制图约束线（栅格无效返回 false，避免功能层构造 QgsRasterLayer）。
PALEO_DATA_GIS_EXPORT bool parseCartographicConstraintsForRaster(
    const QString &rasterPath,
    const QString &constraintUri,
    paleo::singlefactor::CartographicConstraintParse *out);

} // namespace paleo::qgis

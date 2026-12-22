// 层：QGIS 封装
#pragma once

#include "domain/paleoexport.h"
#include "../domain/result.h"

#include <QList>
#include <QString>
#include <QVariantList>
#include <QVariantMap>
#include <QVector>

#include <functional>
#include <memory>

class QObject;

namespace paleo::attribution {
struct FrozenGrid;
}

namespace paleo::qgis {

struct ImpactReplayInputSpec {
  QString layerId;
  QString versionId;
  QString title;
  QString assetId;
  int priority = 0;
  bool continuous = false;
  bool raster = false;
  bool missing = false;
  bool catalogMissing = false;
  QString missingReason;
  std::shared_ptr<QObject> hold;
};

struct ImpactPoint {
  double x = 0.0;
  double y = 0.0;
};

struct ImpactGridDiff {
  bool valid = false;
  qint64 changedCells = 0;
  qint64 totalCells = 0;
  double xMin = 0.0;
  double yMin = 0.0;
  double xMax = 0.0;
  double yMax = 0.0;
  QVector<ImpactPoint> changedCenters;
  int samplingStride = 1;
};

// 重放前后两套输入并计算像元 diff（头文件零 qgs*.h 暴露）。
PALEO_DATA_GIS_EXPORT ImpactGridDiff diffImpactReplayGrids(
    const QList<ImpactReplayInputSpec> &baseInputs,
    const QList<ImpactReplayInputSpec> &subInputs,
    const QVariantList &facies,
    const QList<double> &thresholds,
    qint64 maxCells,
    const paleo::attribution::FrozenGrid &frozen);

struct ImpactFeatureMeta {
  qint64 fid = 0;
  QString uid;
  QString interpretationRaw;
  bool hasUidField = false;
};

// 无几何扫描图层解释字段（最多 maxScan 条，累计到 *scannedSoFar）。
PALEO_DATA_GIS_EXPORT void scanVectorInterpretationRows(
    const std::shared_ptr<QObject> &hold,
    int maxScan,
    int *scannedSoFar,
    bool *truncatedOut,
    const std::function<void(const ImpactFeatureMeta &)> &onRow);

// 空间索引查询：找出包含任意变化中心点的要素，按回调决定是否继续（返回 false 即提前停）。
PALEO_DATA_GIS_EXPORT bool locateImpactFeaturesAtCenters(
    const std::shared_ptr<QObject> &hold,
    const QVector<ImpactPoint> &centers,
    const std::function<bool()> &cancel,
    const std::function<bool(const ImpactFeatureMeta &)> &onHit,
    bool *openedOut,
    bool *cancelledOut);

// 对比两个栅格版本层，返回像元统计与转移矩阵（不含 polygon_counts / note）。
PALEO_DATA_GIS_EXPORT paleo::VoidResult compareVersionRasterLayers(
    const std::shared_ptr<QObject> &beforeHold,
    const std::shared_ptr<QObject> &afterHold,
    qint64 maxCells,
    const std::function<bool()> &cancel,
    const std::function<void(double, const QString &)> &progress,
    QVariantMap *statsOut);

PALEO_DATA_GIS_EXPORT int vectorLayerFeatureCountObj(const std::shared_ptr<QObject> &hold);

PALEO_DATA_GIS_EXPORT std::shared_ptr<QObject> openVersionLayerHandle(
    const QString &path,
    bool rasterFirst,
    const QString &localGridCrsWkt);

} // namespace paleo::qgis

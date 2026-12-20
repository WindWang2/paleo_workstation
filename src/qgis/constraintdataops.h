// 层：QGIS 封装
#pragma once

#include "domain/paleoexport.h"

#include <QList>
#include <QPair>
#include <QString>
#include <QStringList>
#include <QVariant>
#include <QVariantMap>
#include <QVector>

#include <functional>

class QObject;
class QgisLayerService;

namespace paleo::qgis {

// ---- 断层切割镜像图层（FaultInterpretationController）----
struct FaultCutLayerRow {
  QString faultId;
  QString faultName;
  QString horizon;
  QString wkt;
};

PALEO_DATA_GIS_EXPORT void selectFaultCutFeatures(QObject *layerObj,
                                                  const QStringList &faultIds);
PALEO_DATA_GIS_EXPORT QStringList selectedFaultCutIds(const QObject *layerObj);
PALEO_DATA_GIS_EXPORT QObject *ensureFaultCutMapLayer(
    QObject *existing,
    const QString &crsAuthId,
    QObject *fallbackParent,
    QObject *receiver,
    const std::function<void()> &onSelectionChanged);
PALEO_DATA_GIS_EXPORT void refreshFaultCutMapLayer(
    QObject *layerObj,
    const QVector<FaultCutLayerRow> &rows);

// ---- 约束线矢量文件导入（ConstraintImport）----
struct ConstraintVectorProbeResult {
  bool valid = false;
  bool acceptsLocalGrid = false;
  QVariantMap crsMeta;
};

PALEO_DATA_GIS_EXPORT ConstraintVectorProbeResult probeConstraintVectorFile(
    const QString &path,
    const QString &localGridCrsWkt);
PALEO_DATA_GIS_EXPORT bool copyConstraintVectorToGpkg(const QString &sourcePath,
                                                      const QString &destPath,
                                                      QString *error);
PALEO_DATA_GIS_EXPORT bool snapshotConstraintVectorFile(const QString &sourcePath,
                                                        const QString &destPath,
                                                        QString *error);

struct RawConstraintVectorFeature {
  QVector<QPair<QString, QVariant>> attributes;
  QStringList partWkts;
};

struct ConstraintVectorReadStatus {
  bool valid = false;
  bool roleRejected = false;
  bool cancelled = false;
  bool invalidGeometry = false;
  QVector<RawConstraintVectorFeature> features;
};

// 单次打开 OGR 矢量层并保持 poolPin 生命周期，回调按字段名解析角色，逐要素校验线几何并拆分为 WKT 部件。
PALEO_DATA_GIS_EXPORT ConstraintVectorReadStatus readConstraintVectorFeatures(
    const QString &path,
    const std::function<bool(const QStringList &fieldNames)> &acceptFields,
    const std::function<bool()> &cancelled = {});

// ---- 单因素井点与样本写出（ConstraintWorkflow）----
struct RawWellPointFeature {
  qint64 fid = 0;
  bool hasPoint = false;
  double x = 0.0;
  double y = 0.0;
  QString paleoFeatureUid;
  QVariantMap attributes;
};

PALEO_DATA_GIS_EXPORT bool readWellPointLayer(QgisLayerService *layers,
                                              const QString &pointsId,
                                              QString *crsWktOut,
                                              QString *crsAuthIdOut,
                                              QString *sourceOut,
                                              QVector<RawWellPointFeature> *rowsOut,
                                              bool *notPointOut,
                                              QString *error);

PALEO_DATA_GIS_EXPORT QString crsAuthIdFromWkt(const QString &wkt);

struct WellFactorSampleRow {
  QString wellId;
  QString wellName;
  double value = 0.0;
  double x = 0.0;
  double y = 0.0;
};

PALEO_DATA_GIS_EXPORT bool writeWellFactorSamplesGpkg(
    const QString &path,
    const QString &crsWkt,
    const QVector<WellFactorSampleRow> &rows,
    QString *error);

PALEO_DATA_GIS_EXPORT bool isVectorLayerModified(const QObject *layerObj);

} // namespace paleo::qgis

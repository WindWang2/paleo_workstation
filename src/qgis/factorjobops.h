// 层：QGIS 封装
#pragma once

#include "domain/paleoexport.h"

#include <QString>
#include <QVariantList>
#include <QVariantMap>
#include <QVector>

#include <functional>
#include <memory>
#include <vector>

class QObject;
class QgisLayerService;

namespace paleo::qgis {

PALEO_DATA_GIS_EXPORT bool checkLayerGridBudget(
    QgisLayerService *layers,
    const QString &layerId,
    double cellSize,
    bool *overBudgetOut,
    QString *error);

PALEO_DATA_GIS_EXPORT bool insertLayerParam(
    QgisLayerService *layers,
    const QString &layerId,
    const QString &paramKey,
    QVariantMap *runParams,
    QString *sourcePathOut,
    QString *error);

PALEO_DATA_GIS_EXPORT bool insertRasterLayerParam(
    QgisLayerService *layers,
    const QString &layerId,
    const QString &paramKey,
    QVariantMap *runParams,
    bool *notRasterOut,
    QString *sourcePathOut,
    QString *error);

enum class BoundaryLayerCheck {
  Ok,
  LoadFailed,
  IsPoint,
  Empty,
};

PALEO_DATA_GIS_EXPORT BoundaryLayerCheck insertBoundaryLayerParam(
    QgisLayerService *layers,
    const QString &layerId,
    const QString &paramKey,
    QVariantMap *runParams,
    QString *labelOut,
    QString *sourcePathOut,
    QString *crsWktOut,
    QString *error);

PALEO_DATA_GIS_EXPORT bool insertFrozenVectorLayerParam(
    const QString &gpkgLayerUri,
    const QString &layerName,
    const QString &paramKey,
    QVariantMap *runParams,
    std::shared_ptr<QObject> *ownerOut,
    QString *error);

PALEO_DATA_GIS_EXPORT bool writeStructuralSamplesGpkg(
    const QString &path,
    const QVariantList &wells,
    const QString &crsWkt,
    QString *error);

struct FactorLayerSourceSnapshot {
  QString key;
  QString uri;
  QString provider;
  QString type;
  QString crsWkt;
  int wkbType = 0;
  std::shared_ptr<void> features;
  qint64 rasterSize = -1;
  qint64 rasterMtimeMs = -1;
};

PALEO_DATA_GIS_EXPORT bool snapshotFactorAlgorithmParams(
    const QVariantMap &params,
    std::vector<FactorLayerSourceSnapshot> *sourcesOut,
    QVariantMap *optionsOut,
    QString *multiLayerRejectedKeyOut,
    QString *error);

PALEO_DATA_GIS_EXPORT QString materializeFactorLayerSources(
    const std::vector<FactorLayerSourceSnapshot> &sources,
    const std::function<bool()> &cancelled,
    QVariantMap *optionsOut,
    std::vector<std::shared_ptr<QObject>> *ownersOut,
    QString *boundaryCrsWktOut);

} // namespace paleo::qgis

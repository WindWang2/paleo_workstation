// 层：QGIS 封装
#pragma once

#include "domain/paleoexport.h"

#include <QHash>
#include <QString>
#include <QVariantMap>

#include <cstddef>
#include <functional>
#include <vector>

class QgisLayerService;
class QgisProcessingService;

namespace paleo::faciesmapping {
struct FaciesMapUnit;
}

namespace paleo::qgis {

struct FaciesBoundaryFacts {
  qint64 fid = -1;
  int selfFaciesCode = -1;
  bool ringClosed = true;
  bool hasAdjacent = false;
  bool adjacentFaciesDiffers = false;
  int adjacentFaciesCode = -1;
  bool hasKind = false;
  QString kind;
};

PALEO_DATA_GIS_EXPORT void applyFaciesBoundaryStyleAndRepaint(
    QgisLayerService *layers,
    const QString &layerId);

PALEO_DATA_GIS_EXPORT bool resolveCompositionLayerInput(
    QgisLayerService *layers,
    const QString &layerId,
    QVariant *layerHandleOut,
    QString *sourcePathOut,
    QString *error);

PALEO_DATA_GIS_EXPORT bool snapshotCompositionLayerSource(
    QgisLayerService *layers,
    const QString &layerId,
    QString *uriOut,
    QString *crsWktOut,
    QString *providerOut,
    QString *sourcePathOut,
    QString *error);

PALEO_DATA_GIS_EXPORT bool runFaciesPolygonizeWithOwnedLayers(
    QgisProcessingService *proc,
    const QString &rasterLayerId,
    const QString &rasterUri,
    const QString &rasterCrsWkt,
    const QString &constraintUri,
    const QString &constraintProvider,
    const QVariantMap &algParams,
    const std::function<bool()> &cancelled,
    const std::function<void(double)> &progress,
    QString *outputPathOut,
    QString *error);

PALEO_DATA_GIS_EXPORT bool saveFaciesAttributesOnLayer(
    QgisLayerService *layers,
    const QString &layerId,
    const QVariantMap &attrs,
    const std::function<QString(QString *)> &prepareEditing,
    const std::function<bool(const FaciesBoundaryFacts &, QString *)> &validateBoundary,
    QString *error);

PALEO_DATA_GIS_EXPORT bool extractFaciesMapUnits(
    QgisLayerService *layers,
    const QString &layerId,
    std::vector<paleo::faciesmapping::FaciesMapUnit> *unitsOut,
    QHash<QString, std::size_t> *unitIndexOut,
    QString *error);

} // namespace paleo::qgis

// 层：QGIS 封装
#pragma once

#include "domain/paleoexport.h"
#include "../domain/result.h"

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

PALEO_DATA_GIS_EXPORT paleo::VoidResult resolveCompositionLayerInput(
    QgisLayerService *layers,
    const QString &layerId,
    QVariant *layerHandleOut,
    QString *sourcePathOut);

PALEO_DATA_GIS_EXPORT paleo::VoidResult snapshotCompositionLayerSource(
    QgisLayerService *layers,
    const QString &layerId,
    QString *uriOut,
    QString *crsWktOut,
    QString *providerOut,
    QString *sourcePathOut);

PALEO_DATA_GIS_EXPORT paleo::VoidResult runFaciesPolygonizeWithOwnedLayers(
    QgisProcessingService *proc,
    const QString &rasterLayerId,
    const QString &rasterUri,
    const QString &rasterCrsWkt,
    const QString &constraintUri,
    const QString &constraintProvider,
    const QVariantMap &algParams,
    const std::function<bool()> &cancelled,
    const std::function<void(double)> &progress,
    QString *outputPathOut);

PALEO_DATA_GIS_EXPORT paleo::VoidResult saveFaciesAttributesOnLayer(
    QgisLayerService *layers,
    const QString &layerId,
    const QVariantMap &attrs,
    const std::function<QString(QString *)> &prepareEditing,
    const std::function<bool(const FaciesBoundaryFacts &, QString *)> &validateBoundary);

PALEO_DATA_GIS_EXPORT paleo::VoidResult extractFaciesMapUnits(
    QgisLayerService *layers,
    const QString &layerId,
    std::vector<paleo::faciesmapping::FaciesMapUnit> *unitsOut,
    QHash<QString, std::size_t> *unitIndexOut);

} // namespace paleo::qgis

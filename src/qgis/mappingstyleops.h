// 层：QGIS 封装
#pragma once

#include "domain/paleoexport.h"
#include "../domain/result.h"

#include <QString>
#include <QVariantList>
#include <QVariantMap>

#include <functional>

class DataCatalog;
class QObject;
class QgisLayerService;
class QgisProjectService;

namespace paleo::qgis {

PALEO_DATA_GIS_GUI_EXPORT void renameLayerIfMatching(QgisLayerService *layers,
                                                 const QString &layerId,
                                                 const QString &legacyTitle,
                                                 const QString &newTitle);

PALEO_DATA_GIS_GUI_EXPORT paleo::VoidResult checkLayerExtentCellBudget(QgisLayerService *layers,
                                                                   const QString &layerId,
                                                                   double cellSize,
                                                                   bool *overBudgetOut);

PALEO_DATA_GIS_GUI_EXPORT void applyWellFaciesStyles(QgisLayerService *layers,
                                                 DataCatalog *catalog);

PALEO_DATA_GIS_GUI_EXPORT int mappingLayerLabelMode(QgisLayerService *layers,
                                                QgisProjectService *project,
                                                const QString &layerId);

PALEO_DATA_GIS_GUI_EXPORT bool setMappingLayerLabelMode(QgisLayerService *layers,
                                                    QgisProjectService *project,
                                                    const QString &layerId,
                                                    int mode);

struct MappingLayerStyleHooks {
  std::function<void()> emitDisplayChanged;
  std::function<void(const QString &)> emitError;
  std::function<void()> refreshLastExplanation;
  std::function<bool(qint64, const QString &, QString *)> recordSpatialEdit;
  std::function<QVariantMap()> currentVersionExtra;
  std::function<void(QObject *, const QString &)> materializePendingExplanations;
  std::function<void()> confirmMaterializedExplanations;
  std::function<void()> abortPendingMaterializedExplanations;
  std::function<bool(QString *)> reserveEditSave;
  std::function<void(const QString &)> discardEditSaveReservation;
  std::function<void()> restyle;
};

PALEO_DATA_GIS_GUI_EXPORT void styleMappingLayer(
    QgisLayerService *layers,
    const QString &layerId,
    const QString &projectDir,
    const DataCatalog *catalog,
    const QString &horizon,
    const QString &assetId,
    const QString &versionId,
    const QVariantMap &extra,
    bool analysisRaster,
    bool cartographic,
    bool supportsFacies,
    const QString &resolvedLevel,
    int labelMode,
    QObject *owner,
    const MappingLayerStyleHooks &hooks);

} // namespace paleo::qgis

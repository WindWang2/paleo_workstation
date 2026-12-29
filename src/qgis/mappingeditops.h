// 层：QGIS 封装
#pragma once

#include "domain/paleoexport.h"
#include "../domain/result.h"

#include <QHash>
#include <QPair>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QVariantList>
#include <QVariantMap>
#include <QVector>

#include <functional>

class QgisLayerService;
class QgisProjectService;

namespace paleo::qgis {

struct EditCopySourceInfo {
  bool valid = false;
  bool hasFaciesCode = false;
  bool hasFaciesIntervals = false;
  bool isPolygon = false;
  qint64 featureCount = 0;
  QString pinnedLevelsRaw;
  bool hasPinnedLevelsProp = false;
  QVector<QPair<qint64, QString>> sourceOrder;
  QStringList ambiguousSourceUids;
  QString error;
};

// 直接在内部调 FaciesHierarchyRenderer::validateTopology（零 qgs*.h 暴露）。
PALEO_DATA_GIS_GUI_EXPORT EditCopySourceInfo prepareFaciesEditCopySource(
    QgisLayerService *layers,
    const QString &layerId,
    bool collectOrder,
    QString *partitionFootprintOut,
    bool *topologyFailedOut);

PALEO_DATA_GIS_GUI_EXPORT paleo::VoidResult snapshotAndSyncEditCopy(
    QgisLayerService *layers,
    const QString &sourceLayerId,
    const QString &destPath,
    const QVariantList &schema,
    const QVector<QPair<qint64, QString>> &sourceOrder,
    const QStringList &ambiguousSourceUids,
    QHash<qint64, qint64> *copyFidBySourceFidOut,
    QHash<QString, qint64> *copyFidBySourceUidOut);

PALEO_DATA_GIS_GUI_EXPORT QString committedWorkingLayerRevision(QgisLayerService *layers,
                                                            const QString &layerId,
                                                            const QString &fallbackSource);

PALEO_DATA_GIS_GUI_EXPORT paleo::VoidResult checkWorkingLayerTopology(
    QgisLayerService *layers, const QString &layerId, bool *emptyFeaturesOut);

struct EditingVersionFeatureRow {
  QString uid;
  QString geometryHash;
  bool geometryInvalid = false;
  bool hasFaciesCode = false;
  QVariant faciesCode;
  bool hasEvidenceField = false;
  QString evidenceRaw;
  bool hasInterpretationField = false;
  QString interpretationRaw;
};

struct EditingVersionLayerState {
  bool valid = false;
  bool editable = false;
  bool isPolygon = false;
  bool hasFaciesIntervals = false;
  qint64 featureCount = 0;
  bool hasPinnedLevelsProp = false;
  QString pinnedLevelsRaw;
  QVariantList spatialChanges;
  QVector<EditingVersionFeatureRow> features;
  QString footprint;
};

PALEO_DATA_GIS_GUI_EXPORT paleo::VoidResult inspectEditingVersionLayer(
    QgisLayerService *layers,
    const QString &layerId,
    EditingVersionLayerState *out);

PALEO_DATA_GIS_GUI_EXPORT paleo::VoidResult finalizeEditingVersionLayer(
    QgisLayerService *layers,
    const QString &layerId,
    const QVariantList &schema,
    bool computeFootprint,
    QString *footprintOut,
    QString *revisionOut);

PALEO_DATA_GIS_GUI_EXPORT paleo::VoidResult snapshotEditingVersionLayer(
    QgisLayerService *layers,
    const QString &layerId,
    const QString &destPath);

PALEO_DATA_GIS_GUI_EXPORT void acknowledgeEditingVersionObserver(
    QgisLayerService *layers,
    const QString &layerId);

PALEO_DATA_GIS_GUI_EXPORT bool readWellSnapshotPoints(const QString &gpkgPath,
                                                  const QString &layerName,
                                                  QVariantList *pointsOut);

PALEO_DATA_GIS_GUI_EXPORT bool anyEditableProjectLayerIn(QgisProjectService *project,
                                                     const QSet<QString> &declaredIds);

PALEO_DATA_GIS_GUI_EXPORT paleo::VoidResult snapshotConstraintsToGpkg(
    const QString &sourceUri, const QString &localGridCrsWkt, const QString &destPath);

enum class BoundaryImportError {
  None,
  Unreadable,
  NotPolygon,
  BadCrs,
  SnapshotFailed,
};

struct BoundaryImportOutcome {
  BoundaryImportError status = BoundaryImportError::None;
  QString message;
};

PALEO_DATA_GIS_GUI_EXPORT BoundaryImportOutcome importAndSnapshotBoundary(
    const QString &path,
    const QString &localGridCrsWkt,
    const QString &destPath);

PALEO_DATA_GIS_GUI_EXPORT paleo::VoidResult styleAndRepaintBoundaryLayer(
    QgisLayerService *layers, const QString &layerId);

} // namespace paleo::qgis

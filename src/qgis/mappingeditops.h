// 层：QGIS 封装
#pragma once

#include "domain/paleoexport.h"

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
};

// 直接在内部调 FaciesHierarchyRenderer::validateTopology（零 qgs*.h 暴露）。
PALEO_DATA_GIS_EXPORT EditCopySourceInfo prepareFaciesEditCopySource(
    QgisLayerService *layers,
    const QString &layerId,
    bool collectOrder,
    QString *partitionFootprintOut,
    bool *topologyFailedOut,
    QString *error);

PALEO_DATA_GIS_EXPORT bool snapshotAndSyncEditCopy(
    QgisLayerService *layers,
    const QString &sourceLayerId,
    const QString &destPath,
    const QVariantList &schema,
    const QVector<QPair<qint64, QString>> &sourceOrder,
    const QStringList &ambiguousSourceUids,
    QHash<qint64, qint64> *copyFidBySourceFidOut,
    QHash<QString, qint64> *copyFidBySourceUidOut,
    QString *error);

PALEO_DATA_GIS_EXPORT QString committedWorkingLayerRevision(QgisLayerService *layers,
                                                            const QString &layerId,
                                                            const QString &fallbackSource);

PALEO_DATA_GIS_EXPORT bool checkWorkingLayerTopology(QgisLayerService *layers,
                                                     const QString &layerId,
                                                     bool *emptyFeaturesOut,
                                                     QString *error);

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

PALEO_DATA_GIS_EXPORT bool inspectEditingVersionLayer(
    QgisLayerService *layers,
    const QString &layerId,
    EditingVersionLayerState *out,
    QString *error);

PALEO_DATA_GIS_EXPORT bool finalizeEditingVersionLayer(
    QgisLayerService *layers,
    const QString &layerId,
    const QVariantList &schema,
    bool computeFootprint,
    QString *footprintOut,
    QString *revisionOut,
    QString *error);

PALEO_DATA_GIS_EXPORT bool snapshotEditingVersionLayer(
    QgisLayerService *layers,
    const QString &layerId,
    const QString &destPath,
    QString *error);

PALEO_DATA_GIS_EXPORT void acknowledgeEditingVersionObserver(
    QgisLayerService *layers,
    const QString &layerId);

PALEO_DATA_GIS_EXPORT bool readWellSnapshotPoints(const QString &gpkgPath,
                                                  const QString &layerName,
                                                  QVariantList *pointsOut);

PALEO_DATA_GIS_EXPORT bool anyEditableProjectLayerIn(QgisProjectService *project,
                                                     const QSet<QString> &declaredIds);

PALEO_DATA_GIS_EXPORT bool snapshotConstraintsToGpkg(const QString &sourceUri,
                                                     const QString &localGridCrsWkt,
                                                     const QString &destPath,
                                                     QString *error);

enum class BoundaryImportError {
  None,
  Unreadable,
  NotPolygon,
  BadCrs,
  SnapshotFailed,
};

PALEO_DATA_GIS_EXPORT BoundaryImportError importAndSnapshotBoundary(
    const QString &path,
    const QString &localGridCrsWkt,
    const QString &destPath,
    QString *error);

PALEO_DATA_GIS_EXPORT bool styleAndRepaintBoundaryLayer(QgisLayerService *layers,
                                                        const QString &layerId,
                                                        QString *error);

} // namespace paleo::qgis

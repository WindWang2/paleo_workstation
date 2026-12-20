// 层：QGIS 封装
#pragma once

#include "domain/paleoexport.h"

#include <QByteArray>
#include <QHash>
#include <QList>
#include <QPair>
#include <QPointF>
#include <QString>
#include <QStringList>
#include <QVariant>
#include <QVariantList>
#include <QVariantMap>
#include <QVector>

#include <functional>
#include <memory>

class QObject;
class QgisLayerService;

namespace paleo::qgis {

struct EvidenceFeatureSnapshot {
  bool layerLoaded = false;
  bool featureValid = false;
  bool readOnly = false;
  bool editable = false;
  qint64 fid = -1;
  QString uid;
  QString geometryHash;
  int faciesCode = 0;
  bool hasGeometry = false;
  bool isPolygon = false;
  bool reviewFlag = false;
  bool acceptsLocalGrid = false;
  bool isMeterCrs = false;
  double areaSqm = 0.0;
  QByteArray geometryWkb;
  QString crsWkt;
  QVariantMap identity;
  QVariantList records;
  QVariantMap interpretation;
  QString readError;
};

struct WellSurfacePoint {
  QString entityId;
  QString wellName;
  double x = 0.0;
  double y = 0.0;
};

struct ReplayInputSpec {
  QString layerId;
  QString versionId;
  QString title;
  QString assetId;
  int priority = 0;
  bool continuous = false;
  bool raster = false;
  bool catalogMissing = false;
  std::shared_ptr<QObject> hold;
  bool missing = false;
  QString missingReason;
};

PALEO_DATA_GIS_EXPORT QVariantList collectEvidenceList(
    QgisLayerService *layers,
    const QString &layerId,
    const QList<qint64> &ids,
    const QString &horizon,
    const QString &versionId,
    const QString &assetId,
    const QVariantList &schema,
    const QVariant &faciesRaw);

PALEO_DATA_GIS_EXPORT EvidenceFeatureSnapshot readEvidenceFeatureSnapshot(
    QgisLayerService *layers,
    const QString &layerId,
    qint64 fid,
    const QString &horizon,
    const QString &versionId,
    const QString &assetId,
    const QVariant &faciesRaw,
    bool instantiateIfNeeded,
    QString *errorOut);

PALEO_DATA_GIS_EXPORT QVariantList filterWellsInsidePolygonWkb(
    const QByteArray &polygonWkb,
    const QList<WellSurfacePoint> &wells,
    int limit,
    bool *truncatedOut);

PALEO_DATA_GIS_EXPORT QVariantMap replayFrozenComposePolygon(
    const QByteArray &polygonWkb,
    int faciesCode,
    const QList<ReplayInputSpec> &inputs,
    const QVariantMap &composedExtra,
    QString *errorOut);

PALEO_DATA_GIS_EXPORT QVariantMap replayFrozenComposePoint(
    const QPointF &point,
    int faciesCode,
    const QList<ReplayInputSpec> &inputs,
    const QVariantMap &composedExtra,
    QString *errorOut);

PALEO_DATA_GIS_EXPORT bool isLayerReadOnlyAlias(QgisLayerService *layers,
                                                const QString &layerId);

PALEO_DATA_GIS_EXPORT QVariantMap queryEvidenceSpatialCandidates(
    QgisLayerService *layers,
    const QString &sourceLayer,
    bool exactMode,
    const QVariantMap &spatialTarget,
    const QString &pinnedUid,
    int limit,
    QObject *cachedAdapter,
    QObject **createdAdapterOut,
    QObject *adapterOwner);

PALEO_DATA_GIS_EXPORT QVariantMap queryUnsavedEvidenceSpatialCandidates(
    QgisLayerService *layers,
    const QString &sourceLayer,
    const QVariantMap &spatialTarget,
    const QString &pinnedUid,
    QString *errorOut);

PALEO_DATA_GIS_EXPORT bool inspectEditableEvidenceLayer(
    QgisLayerService *layers,
    const QString &layerId,
    bool *readOnlyOut,
    QString *errorOut);

PALEO_DATA_GIS_EXPORT bool applyEvidenceRevisions(
    QgisLayerService *layers,
    const QString &layerId,
    const QVector<QPair<qint64, QPair<QVariantList, QVariantMap>>> &revisions,
    const QString &commandLabel,
    QString *errorOut);

PALEO_DATA_GIS_EXPORT bool writeSingleEvidenceRevision(
    QgisLayerService *layers,
    const QString &layerId,
    qint64 fid,
    const QVariantList &records,
    const QVariantMap &interpretation);

PALEO_DATA_GIS_EXPORT bool syncSpatialInterpretationFeature(
    QgisLayerService *layers,
    const QString &layerId,
    qint64 fid,
    const QString &kind,
    const QVariantMap &faciesAttrs,
    bool clearQuantitative,
    QVariantMap *beforeOut,
    QVariantList *parentUidsOut,
    QVariantList *observerChangesOut,
    bool *hasObserverOut,
    QString *errorOut);

PALEO_DATA_GIS_EXPORT void readEditingVersionLayerState(
    QgisLayerService *layers,
    const QString &layerId,
    bool *editableOut,
    bool *modifiedOut,
    bool *observerUnpublishedOut);

PALEO_DATA_GIS_EXPORT bool captureExplanationFeatureSnapshot(
    QgisLayerService *layers,
    const QString &layerId,
    const QString &featureUid,
    qint64 *featureCountOut,
    bool *featureFoundOut,
    EvidenceFeatureSnapshot *snapOut);

PALEO_DATA_GIS_EXPORT bool explanationFeatureMatches(
    QgisLayerService *layers,
    const QString &layerId,
    const QString &featureUid,
    const QString &expectedHash,
    int expectedCode);

PALEO_DATA_GIS_EXPORT QStringList materializePendingExplanationsOnLayer(
    QObject *layerObj,
    const QHash<QString, QVariantMap> &entries,
    const QString &horizon,
    const QString &versionId,
    const QString &assetId,
    const QVariant &faciesRaw,
    const QVariantList &schema,
    const QString &actorId,
    const std::function<QString(bool, const QString &)> &titleFor,
    const QString &defaultReason);

} // namespace paleo::qgis

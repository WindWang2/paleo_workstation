// 层：QGIS 封装
#pragma once

#include "domain/paleoexport.h"
#include "domain/workspace/spatialcompanionfootprint.h"

#include <QHash>
#include <QObject>
#include <QPointer>
#include <QString>
#include <QVector>

class QgisCanvasController;
class QgisProjectService;

// Maintains live, manageable, snappable vector companion layers inside the
// "联动参考" layer-tree group from published SpatialCompanionFootprints.
// Header exposes zero QGIS types so views/shell stay clean of qgis-spread.
class PALEO_DATA_GIS_EXPORT SpatialCompanionLayerRegistry final : public QObject {
  Q_OBJECT

public:
  explicit SpatialCompanionLayerRegistry(QgisProjectService *projectSvc,
                                         QgisCanvasController *canvasCtl = nullptr,
                                         QObject *parent = nullptr);
  ~SpatialCompanionLayerRegistry() override;

  void setProjectService(QgisProjectService *projectSvc);
  void setCanvasController(QgisCanvasController *canvasCtl);

  void setTargetChannel(paleo::workspace::LinkageChannel channel);
  paleo::workspace::LinkageChannel targetChannel() const { return m_targetChannel; }

  void upsertFootprint(const paleo::workspace::SpatialCompanionFootprint &footprint);
  void removeFootprint(const QString &viewInstanceId, const QString &footprintId);
  void clearViewFootprints(const QString &viewInstanceId);
  void syncFromFootprints(
      const QVector<paleo::workspace::SpatialCompanionFootprint> &footprints);
  void clearAllLiveLayers();

  bool pinLayerToReference(const QString &layerKey,
                           QString *outPinnedLayerId = nullptr,
                           QString *error = nullptr);

  QString companionLayerId(const QString &viewInstanceId, const QString &footprintId) const;
  int activeCompanionLayerCount() const;

signals:
  void companionLayerUpserted(const QString &viewInstanceId,
                              const QString &footprintId,
                              const QString &qgsLayerId);
  void companionLayerRemoved(const QString &viewInstanceId, const QString &footprintId);
  void companionLayerPinned(const QString &sourceLayerId, const QString &pinnedLayerId);

private:
  void bindProjectSignals();
  void unbindProjectSignals();
  void reconcileAll();
  void removeLiveLayerForKey(const QString &canonicalKey);
  void pruneEmptyCompanionGroup();

  QPointer<QgisProjectService> m_projectSvc;
  QPointer<QgisCanvasController> m_canvasCtl;
  QMetaObject::Connection m_layersWillRemoveConn;
  paleo::workspace::LinkageChannel m_targetChannel = paleo::workspace::LinkageChannel::A;
  QHash<QString, paleo::workspace::SpatialCompanionFootprint> m_footprints;
  QHash<QString, QString> m_layerIds;
  QHash<QString, QString> m_styleSig;
  bool m_removingInternally = false;
};

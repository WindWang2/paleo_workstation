// 层：QGIS 封装
#pragma once

#include "../domain/paleoexport.h"
#include "../domain/result.h"
#include "../domain/sourcesink/sourcesinksystem.h"

#include <QObject>
#include <QString>
#include <QVector>
#include <functional>

class DataCatalog;
class QgisEditingService;
class QgisLayerService;

namespace SourceSink
{

struct PALEO_DATA_GIS_EXPORT LoadedLayerIds
{
  QString sourcesLayerId;
  QString sinksLayerId;
  QString sourcesLayerName;
  QString sinksLayerName;
};

struct PALEO_DATA_GIS_EXPORT SelectedFaciesSinkSeed
{
  QVector<SinkPolygonPart> parts;
  QString name;
  SinkOriginProvenance origin;
  QString sourceHorizon;
  paleo::strat::UnitSelection sourceUnit;
};

// Headless session bridge implemented by SourceSinkNativeSession (paleo_data_gis_gui)
// so SourceSinkWorkflow (paleo_domain_mapping_wf) stays free of GUI GIS dependencies.
class PALEO_DATA_GIS_EXPORT SourceSinkSessionBridge : public QObject
{
  Q_OBJECT
public:
  explicit SourceSinkSessionBridge(QObject *parent = nullptr) : QObject(parent) {}
  ~SourceSinkSessionBridge() override = default;

  virtual void setEditingService(QgisEditingService *editingSvc) = 0;
  virtual QgisEditingService *editingService() const = 0;
  virtual void setManagedEditStarter(std::function<bool(const QString &layerId)> starter) = 0;

  virtual bool attachObject(const QString &unitId,
                            const QString &sourcesLayerId,
                            const QString &sinksLayerId,
                            QObject *canvasCtl = nullptr,
                            bool readOnly = false) = 0;
  virtual paleo::VoidResult detach(bool flushBeforeDetach = false) = 0;

  virtual bool isAttached() const = 0;
  virtual QString unitId() const = 0;
  virtual QString sourcesLayerId() const = 0;
  virtual QString sinksLayerId() const = 0;

  virtual paleo::VoidResult setReadOnly(bool readOnly) = 0;
  virtual bool isReadOnly() const = 0;

  virtual paleo::VoidResult addSourceFeature(const SourceFeature &source) = 0;
  virtual paleo::VoidResult updateSourceAzimuth(const QString &sourceId, double azimuthDeg) = 0;
  virtual paleo::VoidResult updateSourceAttributes(const SourceFeature &source) = 0;
  virtual paleo::VoidResult updateSourceProvenance(const QString &sourceId,
                                                   const SourceOriginProvenance &origin) = 0;
  virtual paleo::VoidResult updateSourceGeometryAndProvenance(const SourceFeature &source) = 0;
  virtual paleo::VoidResult addSinkFeature(const SinkFeature &sink) = 0;
  virtual paleo::VoidResult updateSinkProvenance(const QString &sinkId,
                                                 const SinkOriginProvenance &origin) = 0;
  virtual paleo::VoidResult removeFeature(const QString &featureId) = 0;

  virtual bool hasProvenanceFields() const = 0;
  virtual bool hasSinkProvenanceFields() const = 0;
  virtual bool readLiveFeatures(QVector<SourceFeature> *sourcesOut,
                                QVector<SinkFeature> *sinksOut) const = 0;
  virtual paleo::VoidResult flushToGpkg(bool keepEditable = false) = 0;

  virtual bool canUndoSources() const = 0;
  virtual bool canUndoSinks() const = 0;
  virtual bool undoSources() = 0;
  virtual bool undoSinks() = 0;

  virtual bool setActiveLayerForCapture(bool sinksLayer) = 0;

signals:
  void liveFeaturesChanged();
  void liveFeaturesRolledBack();
};

struct SourceSinkGuiHooks
{
  paleo::Result<LoadedLayerIds> (*loadIntoProject)(
      const QString &gpkgPath, const QString &title, const QString &unitId,
      QObject *canvasCtl, QgisLayerService *layerSvc, bool asReference) = nullptr;
  bool (*removeFromProject)(const QString &unitId, QObject *canvasCtl) = nullptr;
  paleo::Result<QVector<SelectedFaciesSinkSeed>> (*extractSinksFromSelectedFacies)(
      QObject *canvasCtl, const DataCatalog *catalog,
      const QString &projectDir, const QString &localGridCrsWkt) = nullptr;
  SourceSinkSessionBridge *(*createSession)(QObject *parent) = nullptr;
};

PALEO_DATA_GIS_EXPORT void installSourceSinkGuiHooks(const SourceSinkGuiHooks *hooks);

PALEO_DATA_GIS_EXPORT paleo::Result<QPointF> transformPointToLocalGridHeadless(
    const QPointF &srcPoint, const QString &sourceCrsWkt);
PALEO_DATA_GIS_EXPORT paleo::Result<LoadedLayerIds> loadIntoProjectHeadless(
    const QString &gpkgPath, const QString &title, const QString &unitId,
    QObject *canvasCtl = nullptr, QgisLayerService *layerSvc = nullptr,
    bool asReference = false);
PALEO_DATA_GIS_EXPORT bool removeFromProjectHeadless(const QString &unitId,
                                                     QObject *canvasCtl = nullptr);
PALEO_DATA_GIS_EXPORT paleo::Result<QVector<SelectedFaciesSinkSeed>>
extractSinksFromSelectedFaciesHeadless(QObject *canvasCtl, const DataCatalog *catalog,
                                       const QString &projectDir,
                                       const QString &localGridCrsWkt);
PALEO_DATA_GIS_EXPORT SourceSinkSessionBridge *createSourceSinkSession(QObject *parent = nullptr);

} // namespace SourceSink

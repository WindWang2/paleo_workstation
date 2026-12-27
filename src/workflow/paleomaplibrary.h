// 层：功能
#pragma once
#include "../domain/result.h"
#include "../domain/stratigraphicunit.h"
#include <QStringList>
#include <QVariantList>
#include <QVector>
#include <functional>
class DataCatalog;
struct CatalogVersion;
class QgisLayerService;
class PaleoTaskService;
class PaleoTask;
class QObject;
namespace PaleoMapLibrary {
struct AreaMapCandidate {
  int mapId = 0;
  QString mapName;
  QString mapType;
  QString areaName;
  QStringList stratigraphicNames;
  QString absSourceFile;
  QString coordinateSystem;
  QString description;
};
bool hasAreaModelMaps(const DataCatalog *catalog);
paleo::VoidResult listExternalAreaMaps(const DataCatalog *catalog, const QString &typeFilter,
                                       const QString &stratumFilter, QVector<AreaMapCandidate> *out);
struct Request {
  QStringList files;
  // Reprocess registered maps from managed RAW bundles, retaining identity and
  // each map's horizon. Mutually exclusive with files/folder.
  QStringList assetIds;
  QString folder, horizon;
  paleo::strat::UnitSelection unitSelection;
  bool inferHorizons = true, normalizeFacies = true;
  QString microfaciesField;
  QString titleOverride;
  QVariantMap expectedHashes; // Optional preview fingerprints for every dataset member.
};
struct Result { QStringList assets, errors; int unchanged = 0; bool cancelled = false; };
struct StoreEditedRequest {
  QString versionId;
  QString targetAssetId;
  bool saveAsNew = false;
  bool layerEditable = false;
  bool pendingRegistration = false;
  QString titleOverride;
};
struct StoreEditedResult {
  bool ok = false;
  QString assetId;
  QString versionId;
  bool createdNewAsset = false;
  QString error;
};
paleo::Result<PaleoTask *> importMaps(DataCatalog *catalog, QgisLayerService *layers, PaleoTaskService *tasks,
                                      const Request &request, QObject *receiver,
                                      std::function<void(const Result &)> done);
QStringList declareMaps(DataCatalog *catalog, QgisLayerService *layers);
QString findSourceMapAsset(const DataCatalog *catalog, const QString &versionId);
bool versionHasManualEdits(const CatalogVersion &version);
StoreEditedResult storeEdited(DataCatalog *catalog, QgisLayerService *layers,
                              const StoreEditedRequest &request);
PaleoTask *syncAreaModelMaps(DataCatalog *catalog, PaleoTaskService *tasks,
                             QObject *receiver,
                             std::function<void(int updated, const QStringList &errors)> done = {});
}

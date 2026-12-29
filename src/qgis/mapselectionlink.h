// 层：QGIS 封装
#pragma once

#include "domain/paleoexport.h"

#include <QObject>
#include <QString>
#include <QStringList>

#include <functional>
#include <memory>

namespace paleo::maplink
{

// Vector-layer <-> business ID selection sync with cached ID->FID index.
// Lives in headless paleo_data_gis so src/linkage/ stays free of GUI GIS dependencies.
class PALEO_DATA_GIS_EXPORT LayerSelectionLink
{
public:
  struct Callbacks
  {
    std::function<bool()> isBroadcasting;
    std::function<void(const QStringList &ids)> layerSelectionChanged;
    std::function<void()> dataReloaded;
  };

  explicit LayerSelectionLink(QObject *owner, Callbacks callbacks);
  ~LayerSelectionLink();

  void setLayer(QObject *layer, const QString &idField);
  QObject *layer() const;
  int selectedFeatureCount() const;
  int identityIndexBuilds() const;
  void applyBusinessSelection(const QStringList &ids);

private:
  struct Impl;
  std::unique_ptr<Impl> m_impl;
};

} // namespace paleo::maplink

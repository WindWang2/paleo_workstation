// 层：数据
#pragma once

#include "domain/paleoexport.h"
#include "domain/result.h"

#include <QHashFunctions>
#include <QString>
#include <QVariantMap>

#include <cstddef>

namespace paleo::workspace {

namespace DataItemKinds {
inline constexpr const char *kCatalogAsset = "catalog_asset";
inline constexpr const char *kModelWell = "model_well";
inline constexpr const char *kSeismicVolume = "seismic_volume";
inline constexpr const char *kSeismicSectionObject = "seismic_section_object";
inline constexpr const char *kQgisLayer = "qgis_layer";
inline constexpr const char *kFaciesMapVersion = "facies_map_version";
inline constexpr const char *kStratigraphyProject = "stratigraphy_project";
inline constexpr const char *kWellSection = "well_section";
inline constexpr const char *kTabularDataset = "tabular_dataset";
inline constexpr const char *kDocument = "document";
inline constexpr const char *kCompositePreset = "composite_preset";
} // namespace DataItemKinds

// Pure value reference identifying any visualizable or editable geological data item
// across views, tabs, linkage events, and persisted workspace sessions.
struct PALEO_CORE_SDK_EXPORT DataItemRef {
  QString kind;
  QString id;
  QString versionId;
  QString subTarget;

  bool isValid() const;
  QString toCanonicalKey() const;
  static paleo::Result<DataItemRef> fromCanonicalKey(const QString &key);

  QVariantMap toVariantMap() const;
  static paleo::Result<DataItemRef> fromVariantMap(const QVariantMap &map);

  bool operator==(const DataItemRef &other) const = default;
};

PALEO_CORE_SDK_EXPORT std::size_t qHash(const DataItemRef &ref, std::size_t seed = 0) noexcept;

} // namespace paleo::workspace

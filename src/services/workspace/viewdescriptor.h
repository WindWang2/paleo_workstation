// 层：数据
#pragma once

#include "domain/paleoexport.h"
#include "domain/workspace/dataitemref.h"
#include "domain/workspace/viewlinkageevent.h"

#include <QFlags>
#include <QList>
#include <QString>
#include <QVariantMap>

#include <optional>

namespace paleo::workspace {

namespace ViewTypeIds {
inline constexpr const char *kMap2D = "view.map2d";
inline constexpr const char *kSeismic3D = "view.seismic3d";
inline constexpr const char *kSeismicSection = "view.seismic_section";
inline constexpr const char *kWellComposite = "view.well_composite";
inline constexpr const char *kWellSection = "view.well_section";
inline constexpr const char *kStratigraphyCorr = "view.stratigraphy_corr";
inline constexpr const char *kFence = "view.fence";
inline constexpr const char *kCrossplot = "view.crossplot";
inline constexpr const char *kTable = "view.table";
inline constexpr const char *kOffice = "view.office";
inline constexpr const char *kImageGeoref = "view.image_georef";
inline constexpr const char *kDataGraph = "view.data_graph";
inline constexpr const char *kDashboard = "view.dashboard";
inline constexpr const char *kComposite = "view.composite";
} // namespace ViewTypeIds

enum class ViewBindingRole {
  Primary = 0,
  Secondary = 1,
  Overlay = 2,
};

enum class ViewCapability : unsigned int {
  None = 0,
  Editable = 1u << 0,
  MultiInstance = 1u << 1,
  SupportsOverlayDrop = 1u << 2,
  SupportsCursorSync = 1u << 3,
  SupportsViewportSync = 1u << 4,
  SupportsDepthTimeSync = 1u << 5,
  SupportsSelectionSync = 1u << 6,
  SupportsUndoRedo = 1u << 7,
  SupportsExport = 1u << 8,
  SupportsStratigraphicContext = 1u << 9,
};
Q_DECLARE_FLAGS(ViewCapabilities, ViewCapability)
Q_DECLARE_OPERATORS_FOR_FLAGS(ViewCapabilities)

enum class ViewInstancePolicy {
  ReuseByDataItem,
  Singleton,
  AlwaysNew,
};

struct ViewBindingRule {
  QString dataKind;
  QString assetType;
  ViewBindingRole role = ViewBindingRole::Primary;
  int priority = 0;
};

// Pure metadata descriptor advertised by built-in or plugin-provided view factories.
struct PALEO_RUNTIME_HOST_EXPORT ViewTypeDescriptor {
  QString viewTypeId;
  QString displayName;
  QString iconName;
  QList<ViewBindingRule> bindings;
  ViewCapabilities capabilities = ViewCapability::None;
  ViewInstancePolicy instancePolicy = ViewInstancePolicy::ReuseByDataItem;
  int maxActiveInstances = 0; // 0 = unlimited

  struct MatchResult {
    bool matched = false;
    ViewBindingRole role = ViewBindingRole::Primary;
    int priority = 0;
    bool exactAssetType = false;
  };

  bool isValid() const;
  MatchResult matchDataItem(const DataItemRef &item,
                            const QString &assetType = {},
                            std::optional<ViewBindingRole> roleFilter = std::nullopt) const;
  bool supportsOverlay(const DataItemRef &item, const QString &assetType = {}) const;
};

struct ViewOpenRequest {
  DataItemRef primaryItem;
  QString assetType;
  QString preferredViewTypeId;
  LinkageChannel linkageChannel = LinkageChannel::None;
  bool forceNewInstance = false;
  QList<DataItemRef> initialOverlayItems;
  QVariantMap initialViewState;
  bool readOnlyHint = false;
};

} // namespace paleo::workspace

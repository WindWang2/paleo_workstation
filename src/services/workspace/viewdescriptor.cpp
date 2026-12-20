// 层：数据
#include "services/workspace/viewdescriptor.h"

namespace paleo::workspace {

namespace {

bool isBetterMatch(const ViewTypeDescriptor::MatchResult &candidate,
                   const ViewTypeDescriptor::MatchResult &current) {
  if (!current.matched) {
    return true;
  }
  if (static_cast<int>(candidate.role) != static_cast<int>(current.role)) {
    return static_cast<int>(candidate.role) < static_cast<int>(current.role);
  }
  if (candidate.exactAssetType != current.exactAssetType) {
    return candidate.exactAssetType;
  }
  return candidate.priority > current.priority;
}

} // namespace

bool ViewTypeDescriptor::isValid() const {
  return !viewTypeId.trimmed().isEmpty() &&
         !displayName.trimmed().isEmpty() &&
         maxActiveInstances >= 0;
}

ViewTypeDescriptor::MatchResult ViewTypeDescriptor::matchDataItem(
    const DataItemRef &item,
    const QString &assetType,
    std::optional<ViewBindingRole> roleFilter) const {
  MatchResult best;
  if (!item.isValid()) {
    return best;
  }

  for (const ViewBindingRule &rule : bindings) {
    if (roleFilter.has_value() && rule.role != *roleFilter) {
      continue;
    }
    const bool kindMatches = rule.dataKind == QLatin1String("*") || rule.dataKind == item.kind;
    if (!kindMatches) {
      continue;
    }
    const bool exactAsset = !rule.assetType.isEmpty() && rule.assetType == assetType;
    const bool assetMatches = rule.assetType.isEmpty() || exactAsset;
    if (!assetMatches) {
      continue;
    }

    MatchResult candidate;
    candidate.matched = true;
    candidate.role = rule.role;
    candidate.priority = rule.priority;
    candidate.exactAssetType = exactAsset;
    if (isBetterMatch(candidate, best)) {
      best = candidate;
    }
  }
  return best;
}

bool ViewTypeDescriptor::supportsOverlay(const DataItemRef &item, const QString &assetType) const {
  if (!capabilities.testFlag(ViewCapability::SupportsOverlayDrop)) {
    return false;
  }
  return matchDataItem(item, assetType, ViewBindingRole::Overlay).matched;
}

} // namespace paleo::workspace

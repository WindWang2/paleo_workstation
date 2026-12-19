// 层：视图
#include "ui/host/viewregistry.h"

#include <algorithm>
#include <utility>

namespace paleo::workspace {

namespace {

struct RankedDescriptor {
  ViewTypeDescriptor descriptor;
  ViewTypeDescriptor::MatchResult match;
};

bool rankedLessThan(const RankedDescriptor &a, const RankedDescriptor &b) {
  if (static_cast<int>(a.match.role) != static_cast<int>(b.match.role)) {
    return static_cast<int>(a.match.role) < static_cast<int>(b.match.role);
  }
  if (a.match.exactAssetType != b.match.exactAssetType) {
    return a.match.exactAssetType;
  }
  if (a.match.priority != b.match.priority) {
    return a.match.priority > b.match.priority;
  }
  return a.descriptor.viewTypeId < b.descriptor.viewTypeId;
}

} // namespace

ViewRegistry::ViewRegistry(QObject *parent) : QObject(parent) {}

paleo::VoidResult ViewRegistry::registerFactory(std::shared_ptr<IPaleoViewFactory> factory) {
  if (!factory) {
    return paleo::VoidResult::error(
        QStringLiteral("view.null_factory"),
        QStringLiteral("View factory must not be null"));
  }
  const ViewTypeDescriptor &desc = factory->descriptor();
  if (!desc.isValid()) {
    return paleo::VoidResult::error(
        QStringLiteral("view.invalid_descriptor"),
        QStringLiteral("ViewTypeDescriptor requires non-empty viewTypeId, displayName, and non-negative maxActiveInstances"));
  }
  if (m_factories.contains(desc.viewTypeId)) {
    return paleo::VoidResult::error(
        QStringLiteral("view.duplicate"),
        QStringLiteral("View factory already registered: %1").arg(desc.viewTypeId));
  }
  const QString id = desc.viewTypeId;
  m_factories.insert(id, std::move(factory));
  emit factoryRegistered(id);
  return paleo::VoidResult::ok({});
}

bool ViewRegistry::unregisterFactory(const QString &viewTypeId) {
  if (!m_factories.remove(viewTypeId)) {
    return false;
  }
  emit factoryUnregistered(viewTypeId);
  return true;
}

void ViewRegistry::clear() {
  const QStringList ids = m_factories.keys();
  m_factories.clear();
  for (const QString &id : ids) {
    emit factoryUnregistered(id);
  }
}

bool ViewRegistry::contains(const QString &viewTypeId) const {
  return m_factories.contains(viewTypeId);
}

int ViewRegistry::count() const {
  return static_cast<int>(m_factories.size());
}

std::shared_ptr<IPaleoViewFactory> ViewRegistry::factory(const QString &viewTypeId) const {
  return m_factories.value(viewTypeId);
}

QList<ViewTypeDescriptor> ViewRegistry::allDescriptors() const {
  QList<ViewTypeDescriptor> out;
  out.reserve(m_factories.size());
  for (auto it = m_factories.constBegin(); it != m_factories.constEnd(); ++it) {
    out.append(it.value()->descriptor());
  }
  std::sort(out.begin(), out.end(), [](const ViewTypeDescriptor &a, const ViewTypeDescriptor &b) {
    return a.viewTypeId < b.viewTypeId;
  });
  return out;
}

QList<ViewTypeDescriptor> ViewRegistry::matchingDescriptors(
    const DataItemRef &item,
    const QString &assetType,
    std::optional<ViewBindingRole> roleFilter) const {
  QList<RankedDescriptor> ranked;
  for (auto it = m_factories.constBegin(); it != m_factories.constEnd(); ++it) {
    const ViewTypeDescriptor &desc = it.value()->descriptor();
    const auto match = desc.matchDataItem(item, assetType, roleFilter);
    if (match.matched) {
      ranked.append({desc, match});
    }
  }
  std::sort(ranked.begin(), ranked.end(), rankedLessThan);

  QList<ViewTypeDescriptor> out;
  out.reserve(ranked.size());
  for (RankedDescriptor &entry : ranked) {
    out.append(std::move(entry.descriptor));
  }
  return out;
}

std::optional<ViewTypeDescriptor> ViewRegistry::primaryDescriptorFor(
    const DataItemRef &item,
    const QString &assetType) const {
  const auto primaries = matchingDescriptors(item, assetType, ViewBindingRole::Primary);
  if (!primaries.isEmpty()) {
    return primaries.first();
  }
  const auto fallbacks = matchingDescriptors(item, assetType, ViewBindingRole::Secondary);
  if (!fallbacks.isEmpty()) {
    return fallbacks.first();
  }
  return std::nullopt;
}

QList<ViewTypeDescriptor> ViewRegistry::overlayDescriptorsFor(
    const DataItemRef &item,
    const QString &assetType) const {
  QList<RankedDescriptor> ranked;
  for (auto it = m_factories.constBegin(); it != m_factories.constEnd(); ++it) {
    const ViewTypeDescriptor &desc = it.value()->descriptor();
    if (!desc.capabilities.testFlag(ViewCapability::SupportsOverlayDrop)) {
      continue;
    }
    const auto match = desc.matchDataItem(item, assetType, ViewBindingRole::Overlay);
    if (match.matched) {
      ranked.append({desc, match});
    }
  }
  std::sort(ranked.begin(), ranked.end(), rankedLessThan);

  QList<ViewTypeDescriptor> out;
  out.reserve(ranked.size());
  for (RankedDescriptor &entry : ranked) {
    out.append(std::move(entry.descriptor));
  }
  return out;
}

paleo::Result<IPaleoView *> ViewRegistry::createView(const ViewOpenRequest &request,
                                                     QWidget *parent) const {
  QString targetViewTypeId = request.preferredViewTypeId.trimmed();
  if (targetViewTypeId.isEmpty()) {
    const auto primary = primaryDescriptorFor(request.primaryItem, request.assetType);
    if (!primary.has_value()) {
      return paleo::Result<IPaleoView *>::error(
          QStringLiteral("view.no_match"),
          QStringLiteral("No registered view matches data item: %1").arg(request.primaryItem.toCanonicalKey()));
    }
    targetViewTypeId = primary->viewTypeId;
  }

  const auto targetFactory = m_factories.value(targetViewTypeId);
  if (!targetFactory) {
    return paleo::Result<IPaleoView *>::error(
        QStringLiteral("view.not_found"),
        QStringLiteral("View factory not found: %1").arg(targetViewTypeId));
  }

  auto result = targetFactory->createView(request, parent);
  if (!result) {
    return result;
  }
  if (!result.value()) {
    return paleo::Result<IPaleoView *>::error(
        QStringLiteral("view.create_failed"),
        QStringLiteral("View factory returned null view: %1").arg(targetViewTypeId));
  }
  return result;
}

} // namespace paleo::workspace

// 层：视图
#include "shellhookregistry.h"

namespace paleo::host {

int ShellHookRegistry::addProjectResetHook(std::function<void()> hook) {
  if (!hook) return 0;
  const int handle = m_nextHandle++;
  m_resetHooks.insert(handle, std::move(hook));
  return handle;
}

int ShellHookRegistry::addUnsavedGuard(std::function<bool()> guard) {
  if (!guard) return 0;
  const int handle = m_nextHandle++;
  m_unsavedGuards.insert(handle, std::move(guard));
  return handle;
}

int ShellHookRegistry::addReadOnlyHook(std::function<void(bool)> hook) {
  if (!hook) return 0;
  const int handle = m_nextHandle++;
  m_readOnlyHooks.insert(handle, std::move(hook));
  return handle;
}

int ShellHookRegistry::trackUndoScope(QWidget *scopeWidget, std::function<void(QWidget *)> onRemove) {
  if (!scopeWidget) return 0;
  const int handle = m_nextHandle++;
  UndoScopeEntry entry;
  entry.widget = scopeWidget;
  entry.cleanup = std::move(onRemove);
  m_undoScopes.insert(handle, std::move(entry));
  return handle;
}

void ShellHookRegistry::removeHook(int handle) {
  if (handle <= 0) return;
  m_resetHooks.remove(handle);
  m_unsavedGuards.remove(handle);
  m_readOnlyHooks.remove(handle);
  if (m_undoScopes.contains(handle)) {
    const UndoScopeEntry entry = m_undoScopes.take(handle);
    if (entry.widget && entry.cleanup) {
      entry.cleanup(entry.widget.data());
    }
  }
}

void ShellHookRegistry::runProjectResetHooks() const {
  const auto hooks = m_resetHooks.values();
  for (const auto &hook : hooks) {
    if (hook) hook();
  }
}

bool ShellHookRegistry::runUnsavedGuards() const {
  const auto guards = m_unsavedGuards.values();
  for (const auto &guard : guards) {
    if (guard && !guard()) return false;
  }
  return true;
}

void ShellHookRegistry::runReadOnlyHooks(bool readOnly) const {
  const auto hooks = m_readOnlyHooks.values();
  for (const auto &hook : hooks) {
    if (hook) hook(readOnly);
  }
}

bool ShellHookRegistry::registerUiBridge(const QString &bridgeId, void *bridgePtr) {
  if (bridgeId.isEmpty() || !bridgePtr || m_uiBridges.contains(bridgeId)) {
    return false;
  }
  m_uiBridges.insert(bridgeId, bridgePtr);
  return true;
}

void ShellHookRegistry::unregisterUiBridge(const QString &bridgeId) {
  m_uiBridges.remove(bridgeId);
}

void *ShellHookRegistry::findUiBridgeRaw(const QString &bridgeId) const {
  return m_uiBridges.value(bridgeId, nullptr);
}

namespace {
using ProviderList = QList<QPair<QString, void *>>;

int providerIndex(const ProviderList &list, const QString &id) {
  for (int i = 0; i < list.size(); ++i) {
    if (list[i].first == id) return i;
  }
  return -1;
}

bool addProvider(ProviderList &list, const QString &id, void *provider) {
  if (id.isEmpty() || !provider || providerIndex(list, id) >= 0) return false;
  for (const auto &entry : list) {
    if (entry.second == provider) return false;
  }
  list.append(qMakePair(id, provider));
  return true;
}

QStringList providerIds(const ProviderList &list) {
  QStringList ids;
  for (const auto &entry : list) ids.append(entry.first);
  return ids;
}
} // namespace

bool ShellHookRegistry::registerInspectorProvider(const QString &providerId, void *provider) {
  return addProvider(m_inspectorProviders, providerId, provider);
}

bool ShellHookRegistry::unregisterInspectorProvider(const QString &providerId) {
  const int idx = providerIndex(m_inspectorProviders, providerId);
  if (idx < 0) return false;
  m_inspectorProviders.removeAt(idx);
  return true;
}

void *ShellHookRegistry::inspectorProviderRaw(const QString &providerId) const {
  const int idx = providerIndex(m_inspectorProviders, providerId);
  return idx < 0 ? nullptr : m_inspectorProviders[idx].second;
}

QStringList ShellHookRegistry::inspectorProviderIds() const {
  return providerIds(m_inspectorProviders);
}

bool ShellHookRegistry::registerContextToolbarProvider(const QString &providerId, void *provider) {
  return addProvider(m_contextToolbarProviders, providerId, provider);
}

bool ShellHookRegistry::unregisterContextToolbarProvider(const QString &providerId) {
  const int idx = providerIndex(m_contextToolbarProviders, providerId);
  if (idx < 0) return false;
  m_contextToolbarProviders.removeAt(idx);
  return true;
}

void *ShellHookRegistry::contextToolbarProviderRaw(const QString &providerId) const {
  const int idx = providerIndex(m_contextToolbarProviders, providerId);
  return idx < 0 ? nullptr : m_contextToolbarProviders[idx].second;
}

QStringList ShellHookRegistry::contextToolbarProviderIds() const {
  return providerIds(m_contextToolbarProviders);
}

} // namespace paleo::host

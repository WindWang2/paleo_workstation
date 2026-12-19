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

} // namespace paleo::host

// 层：数据
#include "paleohostregistry.h"

namespace paleo::host {

bool PaleoHostRegistry::registerService(const QString &serviceId, void *servicePtr) {
  if (serviceId.isEmpty() || !servicePtr || m_services.contains(serviceId)) {
    return false;
  }
  m_services.insert(serviceId, servicePtr);
  return true;
}

void PaleoHostRegistry::unregisterService(const QString &serviceId) {
  m_services.remove(serviceId);
}

void *PaleoHostRegistry::findServiceRaw(const QString &serviceId) const {
  return m_services.value(serviceId, nullptr);
}

int PaleoHostRegistry::addProjectOpenedHook(std::function<void(const QString &)> hook) {
  if (!hook) return 0;
  const int handle = m_nextHandle++;
  m_projectOpenedHooks.insert(handle, std::move(hook));
  return handle;
}

int PaleoHostRegistry::addProjectClosingHook(std::function<void()> hook) {
  if (!hook) return 0;
  const int handle = m_nextHandle++;
  m_projectClosingHooks.insert(handle, std::move(hook));
  return handle;
}

int PaleoHostRegistry::addReadOnlyChangedHook(std::function<void(bool)> hook) {
  if (!hook) return 0;
  const int handle = m_nextHandle++;
  m_readOnlyChangedHooks.insert(handle, std::move(hook));
  return handle;
}

void PaleoHostRegistry::removeHook(int handle) {
  if (handle <= 0) return;
  m_projectOpenedHooks.remove(handle);
  m_projectClosingHooks.remove(handle);
  m_readOnlyChangedHooks.remove(handle);
}

void PaleoHostRegistry::notifyProjectOpened(const QString &projectPath) const {
  const auto hooks = m_projectOpenedHooks.values();
  for (const auto &hook : hooks) {
    if (hook) hook(projectPath);
  }
}

void PaleoHostRegistry::notifyProjectClosing() const {
  const auto hooks = m_projectClosingHooks.values();
  for (const auto &hook : hooks) {
    if (hook) hook();
  }
}

void PaleoHostRegistry::notifyReadOnlyChanged(bool readOnly) const {
  const auto hooks = m_readOnlyChangedHooks.values();
  for (const auto &hook : hooks) {
    if (hook) hook(readOnly);
  }
}

} // namespace paleo::host

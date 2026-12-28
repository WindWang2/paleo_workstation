// 层：数据
#pragma once

#include "domain/paleoexport.h"

#include <QHash>
#include <QMap>
#include <QString>

#include <functional>

namespace paleo::host {

// Shared service locator and lifecycle-hook table used by IPaleoAppContext adapters and tests.
class PALEO_RUNTIME_HOST_EXPORT PaleoHostRegistry {
public:
  bool registerService(const QString &serviceId, void *servicePtr);
  void unregisterService(const QString &serviceId);
  void *findServiceRaw(const QString &serviceId) const;

  int addProjectOpenedHook(std::function<void(const QString &)> hook);
  int addProjectClosingHook(std::function<void()> hook);
  int addReadOnlyChangedHook(std::function<void(bool)> hook);
  void removeHook(int handle);

  void notifyProjectOpened(const QString &projectPath) const;
  void notifyProjectClosing() const;
  void notifyReadOnlyChanged(bool readOnly) const;

private:
  int m_nextHandle = 1;
  QHash<QString, void *> m_services;
  QMap<int, std::function<void(const QString &)>> m_projectOpenedHooks;
  QMap<int, std::function<void()>> m_projectClosingHooks;
  QMap<int, std::function<void(bool)>> m_readOnlyChangedHooks;
};

} // namespace paleo::host

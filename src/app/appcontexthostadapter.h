// 层：组装根
#pragma once
#include "domain/paleoexport.h"

#include "../services/host/ipaleoappcontext.h"
#include "../services/host/paleohostregistry.h"

#include <QObject>
#include <QPointer>

class AppContext;

namespace paleo::app {

// Composition-root adapter presenting AppContext through the host-neutral
// IPaleoAppContext interface for decoupled wiring and runtime feature plugins.
class PALEO_SHELL_EXPORT AppContextHostAdapter : public QObject, public paleo::host::IPaleoAppContext {
  Q_OBJECT
public:
  explicit AppContextHostAdapter(AppContext *ctx);
  ~AppContextHostAdapter() override = default;

  static AppContextHostAdapter *ensureForContext(AppContext *ctx);

  QObject *asQObject() override;
  bool isReady() const override;
  bool isProjectReadOnly() const override;
  QString currentProjectPath() const override;
  QString currentProjectDir() const override;

  DataCatalog *catalog() const override;
  PaleoProjectStore *projectStore() const override;
  PaleoTaskService *taskService() const override;
  ErrorHub *errorHub() const override;

  bool registerService(const QString &serviceId, void *servicePtr) override;
  void unregisterService(const QString &serviceId) override;
  void *findServiceRaw(const QString &serviceId) const override;

  int registerProjectOpenedHook(std::function<void(const QString &projectPath)> hook) override;
  int registerProjectClosingHook(std::function<void()> hook) override;
  int registerReadOnlyChangedHook(std::function<void(bool readOnly)> hook) override;
  void unregisterLifecycleHook(int handle) override;

private:
  QPointer<AppContext> m_ctx;
  paleo::host::PaleoHostRegistry m_registry;
};

} // namespace paleo::app

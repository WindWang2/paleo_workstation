// 层：组装根
#include "appcontexthostadapter.h"

#include "appcontext.h"
#include "../io/dataimportservice.h"
#include "../linkage/selectioncontext.h"
#include "../qgis/qgiscanvascontroller.h"
#include "../qgis/qgiseditingservice.h"
#include "../qgis/qgislayerservice.h"
#include "../qgis/qgislayoutservice.h"
#include "../qgis/qgisprojectservice.h"
#include "../services/projectdata.h"
#include "../services/previewdoc.h"
#include "../services/pythonrepl.h"
#include "../services/scriptrunner.h"
#include "../workflow/aichatcontroller.h"
#include "../workflow/documentsession.h"
#include "../workflow/folderimport.h"
#include "../workflow/mappingworkbench.h"
#include "../workflow/stratigraphyworkflow.h"

#include <QFileInfo>

namespace paleo::app {

AppContextHostAdapter::AppContextHostAdapter(AppContext *ctx)
    : QObject(ctx), m_ctx(ctx) {
  setObjectName(QStringLiteral("paleoAppContextHostAdapter"));
  if (!m_ctx) return;

  m_registry.registerService(QString::fromLatin1(paleo::host::ServiceIds::kQgisProjectService), m_ctx->projectSvc());
  m_registry.registerService(QString::fromLatin1(paleo::host::ServiceIds::kQgisLayerService), m_ctx->layerSvc());
  m_registry.registerService(QString::fromLatin1(paleo::host::ServiceIds::kQgisCanvasController), m_ctx->canvasCtl());
  m_registry.registerService(QString::fromLatin1(paleo::host::ServiceIds::kQgisEditingService), m_ctx->editingSvc());
  m_registry.registerService(QString::fromLatin1(paleo::host::ServiceIds::kQgisLayoutService), m_ctx->layoutSvc());
  m_registry.registerService(QString::fromLatin1(paleo::host::ServiceIds::kSelectionContext), m_ctx->selection());
  m_registry.registerService(QString::fromLatin1(paleo::host::ServiceIds::kDocumentSession), m_ctx->documentSession());
  m_registry.registerService(QString::fromLatin1(paleo::host::ServiceIds::kProjectDataService), m_ctx->projectData());
  m_registry.registerService(QString::fromLatin1(paleo::host::ServiceIds::kFolderImportWorkflow), m_ctx->folderImportWf());
  m_registry.registerService(QString::fromLatin1(paleo::host::ServiceIds::kAiChatController), m_ctx->aiChat());
  m_registry.registerService(QString::fromLatin1(paleo::host::ServiceIds::kStratigraphyWorkflow), m_ctx->stratigraphyWf());
  m_registry.registerService(QString::fromLatin1(paleo::host::ServiceIds::kMappingWorkbench), m_ctx->mappingWorkbench());
  m_registry.registerService(QString::fromLatin1(paleo::host::ServiceIds::kPreviewDocService), m_ctx->previewDoc());
  m_registry.registerService(QString::fromLatin1(paleo::host::ServiceIds::kDataImportService), m_ctx->importSvc());
  m_registry.registerService(QString::fromLatin1(paleo::host::ServiceIds::kScriptRunnerService), m_ctx->scriptRunner());
  m_registry.registerService(QString::fromLatin1(paleo::host::ServiceIds::kPythonReplSession), m_ctx->pythonRepl());

  if (auto *projSvc = m_ctx->projectSvc()) {
    connect(projSvc, &QgisProjectService::projectOpened, this,
            [this](const QString &qgzPath) { m_registry.notifyProjectOpened(qgzPath); });
    connect(projSvc, &QgisProjectService::projectAboutToClose, this,
            [this] { m_registry.notifyProjectClosing(); });
  }
  connect(m_ctx, &AppContext::projectReadOnlyChanged, this,
          [this](bool readOnly) { m_registry.notifyReadOnlyChanged(readOnly); });
}

AppContextHostAdapter *AppContextHostAdapter::ensureForContext(AppContext *ctx) {
  if (!ctx) return nullptr;
  if (auto *existing = ctx->findChild<AppContextHostAdapter *>(QStringLiteral("paleoAppContextHostAdapter"),
                                                               Qt::FindDirectChildrenOnly)) {
    return existing;
  }
  return new AppContextHostAdapter(ctx);
}

QObject *AppContextHostAdapter::asQObject() {
  return m_ctx.data();
}

bool AppContextHostAdapter::isReady() const {
  return m_ctx && m_ctx->ready();
}

bool AppContextHostAdapter::isProjectReadOnly() const {
  return m_ctx && m_ctx->isProjectReadOnly();
}

QString AppContextHostAdapter::currentProjectPath() const {
  return (m_ctx && m_ctx->projectSvc()) ? m_ctx->projectSvc()->projectPath() : QString();
}

QString AppContextHostAdapter::currentProjectDir() const {
  const QString path = currentProjectPath();
  return path.isEmpty() ? QString() : QFileInfo(path).absolutePath();
}

DataCatalog *AppContextHostAdapter::catalog() const {
  if (!m_ctx) return nullptr;
  if (m_ctx->importSvc() && m_ctx->importSvc()->catalog()) {
    return m_ctx->importSvc()->catalog();
  }
  return m_ctx->mappingWorkbench() ? m_ctx->mappingWorkbench()->catalog() : nullptr;
}

PaleoProjectStore *AppContextHostAdapter::projectStore() const {
  return m_ctx ? m_ctx->store() : nullptr;
}

PaleoTaskService *AppContextHostAdapter::taskService() const {
  return m_ctx ? m_ctx->taskSvc() : nullptr;
}

ErrorHub *AppContextHostAdapter::errorHub() const {
  return m_ctx ? m_ctx->errorHub() : nullptr;
}

bool AppContextHostAdapter::registerService(const QString &serviceId, void *servicePtr) {
  return m_registry.registerService(serviceId, servicePtr);
}

void AppContextHostAdapter::unregisterService(const QString &serviceId) {
  m_registry.unregisterService(serviceId);
}

void *AppContextHostAdapter::findServiceRaw(const QString &serviceId) const {
  return m_registry.findServiceRaw(serviceId);
}

int AppContextHostAdapter::registerProjectOpenedHook(std::function<void(const QString &projectPath)> hook) {
  return m_registry.addProjectOpenedHook(std::move(hook));
}

int AppContextHostAdapter::registerProjectClosingHook(std::function<void()> hook) {
  return m_registry.addProjectClosingHook(std::move(hook));
}

int AppContextHostAdapter::registerReadOnlyChangedHook(std::function<void(bool readOnly)> hook) {
  return m_registry.addReadOnlyChangedHook(std::move(hook));
}

void AppContextHostAdapter::unregisterLifecycleHook(int handle) {
  m_registry.removeHook(handle);
}

} // namespace paleo::app

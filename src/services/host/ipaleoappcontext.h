// 层：数据
#pragma once

#include "../../domain/result.h"

#include <QString>

#include <functional>

class DataCatalog;
class ErrorHub;
class PaleoProjectStore;
class PaleoTaskService;
class QObject;

namespace paleo::host {

namespace ServiceIds {
inline constexpr const char *kQgisProjectService = "paleo.qgis.project";
inline constexpr const char *kQgisLayerService = "paleo.qgis.layer";
inline constexpr const char *kQgisCanvasController = "paleo.qgis.canvas";
inline constexpr const char *kQgisEditingService = "paleo.qgis.editing";
inline constexpr const char *kQgisLayoutService = "paleo.qgis.layout";
inline constexpr const char *kSelectionContext = "paleo.linkage.selection";
inline constexpr const char *kDocumentSession = "paleo.workflow.documentSession";
inline constexpr const char *kLocalOnnxBackend = "paleo.ai.localOnnx";
inline constexpr const char *kSeismicSectionObjectController = "paleo.seismic.sectionObjectController";
inline constexpr const char *kProjectDataService = "paleo.services.projectData";
inline constexpr const char *kFolderImportWorkflow = "paleo.workflow.folderImport";
inline constexpr const char *kVdbExchangeWorkflow = "paleo.vdb.exchangeWorkflow";
inline constexpr const char *kAiChatController = "paleo.workflow.aiChat";
inline constexpr const char *kStratigraphyWorkflow = "paleo.workflow.stratigraphy";
inline constexpr const char *kMappingWorkbench = "paleo.workflow.mappingWorkbench";
inline constexpr const char *kPreviewDocService = "paleo.services.previewDoc";
inline constexpr const char *kDataImportService = "paleo.io.dataImport";
inline constexpr const char *kScriptRunnerService = "paleo.services.scriptRunner";
inline constexpr const char *kPythonReplSession = "paleo.services.pythonRepl";
inline constexpr const char *kPythonConsoleController = "paleo.workflow.pythonConsole";
} // namespace ServiceIds

// Stable host-application seam exposed by the composition root (AppContext)
// to decoupled feature modules and runtime plugins without pulling shell headers.
class IPaleoAppContext {
public:
  virtual ~IPaleoAppContext() = default;

  virtual QObject *asQObject() = 0;
  virtual bool isReady() const = 0;
  virtual bool isProjectReadOnly() const = 0;
  virtual QString currentProjectPath() const = 0;
  virtual QString currentProjectDir() const = 0;

  virtual DataCatalog *catalog() const = 0;
  virtual PaleoProjectStore *projectStore() const = 0;
  virtual PaleoTaskService *taskService() const = 0;
  virtual ErrorHub *errorHub() const = 0;

  virtual bool registerService(const QString &serviceId, void *servicePtr) = 0;
  virtual void unregisterService(const QString &serviceId) = 0;
  virtual void *findServiceRaw(const QString &serviceId) const = 0;

  template <typename T>
  T *findService(const QString &serviceId) const {
    return static_cast<T *>(findServiceRaw(serviceId));
  }

  virtual int registerProjectOpenedHook(std::function<void(const QString &projectPath)> hook) = 0;
  virtual int registerProjectClosingHook(std::function<void()> hook) = 0;
  virtual int registerReadOnlyChangedHook(std::function<void(bool readOnly)> hook) = 0;
  virtual void unregisterLifecycleHook(int handle) = 0;
};

} // namespace paleo::host

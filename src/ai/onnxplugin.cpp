// 层：功能
#include "onnxplugin.h"

#include "modelregistry.h"
#include "onnxpredictionservice.h"
#include "../services/host/ilocalonnxbackend.h"
#include "../services/host/ipaleoappcontext.h"

#include <QDir>
#include <QFileInfo>

namespace paleo::ai {

class LocalOnnxBackendAdapter final : public paleo::host::ILocalOnnxBackend {
public:
  explicit LocalOnnxBackendAdapter(PaleoOnnxService *service) : m_service(service) {}

  bool isRuntimeAvailable() const override {
    return PaleoOnnxService::runtimeAvailable();
  }

  QString runtimeVersion() const override {
    return PaleoOnnxService::runtimeDiagnostics().runtimeVersion;
  }

  QString runtimeRootDir() const override {
    return PaleoOnnxService::vendorRuntimeDir();
  }

  QStringList availableModels() const override {
    return m_service ? m_service->availableModels() : QStringList();
  }

  void setModelRoot(const QString &dir) override {
    if (m_service) {
      m_service->setModelRoot(dir);
    }
  }

  QObject *onnxServiceObject() override {
    return m_service;
  }

private:
  PaleoOnnxService *m_service = nullptr;
};

PaleoOnnxPlugin::PaleoOnnxPlugin(QObject *parent) : QObject(parent) {}

PaleoOnnxPlugin::~PaleoOnnxPlugin() {
  shutdown();
}

QString PaleoOnnxPlugin::pluginId() const {
  return QStringLiteral("com.paleo.plugin.onnx");
}

QString PaleoOnnxPlugin::displayName() const {
  return QStringLiteral("ONNX Local Inference");
}

paleo::VoidResult PaleoOnnxPlugin::initialize(paleo::host::IPaleoAppContext &app) {
  if (!m_service) {
    m_service = std::make_unique<PaleoOnnxService>();
  }
  if (!m_backend) {
    m_backend = std::make_unique<LocalOnnxBackendAdapter>(m_service.get());
  }
  m_app = &app;
  app.registerService(
      QString::fromLatin1(paleo::host::ServiceIds::kLocalOnnxBackend),
      m_backend.get());

  m_projectOpenedHandle = app.registerProjectOpenedHook([this](const QString &qgzPath) {
    if (!m_service || qgzPath.isEmpty()) return;
    const QString projectDir = QFileInfo(qgzPath).absolutePath();
    const QString modelsDir = QDir(projectDir).filePath(QStringLiteral("models"));
    m_service->setModelRoot(modelsDir);
    m_service->setModelRegistry(ModelRegistry::scan(modelsDir));
  });

  if (!app.currentProjectDir().isEmpty()) {
    const QString modelsDir = QDir(app.currentProjectDir()).filePath(QStringLiteral("models"));
    m_service->setModelRoot(modelsDir);
    m_service->setModelRegistry(ModelRegistry::scan(modelsDir));
  }

  return paleo::VoidResult::ok({});
}

paleo::VoidResult PaleoOnnxPlugin::attachWindow(paleo::host::IPaleoShellHost &) {
  return paleo::VoidResult::ok({});
}

void PaleoOnnxPlugin::detachWindow(paleo::host::IPaleoShellHost &) {}

void PaleoOnnxPlugin::shutdown() {
  if (m_app) {
    if (m_projectOpenedHandle > 0) {
      m_app->unregisterLifecycleHook(m_projectOpenedHandle);
      m_projectOpenedHandle = 0;
    }
    m_app->unregisterService(
        QString::fromLatin1(paleo::host::ServiceIds::kLocalOnnxBackend));
    m_app = nullptr;
  }
  m_backend.reset();
  m_service.reset();
}

} // namespace paleo::ai

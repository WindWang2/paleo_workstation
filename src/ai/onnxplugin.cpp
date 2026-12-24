// 层：功能
#include "onnxplugin.h"

#include "modelregistry.h"
#include "onnxpredictionservice.h"
#include "../services/host/ilocalonnxbackend.h"
#include "../services/host/ipaleoappcontext.h"

#include <atomic>
#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QPointer>
#include <QThreadPool>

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

  // 项目打开钩子在 GUI 线程同步槽链中执行：只做轻量换根，整文件哈希扫描
  // （ModelRegistry::scan → boundedFingerprint，单文件上限 512 MiB）放全局池，
  // 完成后再排队回本线程写注册表；代号保证只有最新一轮扫描生效。
  const auto scanGeneration = std::make_shared<std::atomic<quint64>>(0);
  const auto scheduleModelScan = [this, scanGeneration](const QString &modelsDir) {
    if (!m_service)
      return;
    m_service->setModelRoot(modelsDir);
    const quint64 generation = ++(*scanGeneration);
    const QPointer<PaleoOnnxPlugin> self(this);
    const QPointer<PaleoOnnxService> service(m_service.get());
    QThreadPool::globalInstance()->start([self, service, scanGeneration, generation, modelsDir] {
      const ModelRegistryScan scan = ModelRegistry::scan(modelsDir);
      QCoreApplication *app = QCoreApplication::instance();
      if (!app)
        return;
      QMetaObject::invokeMethod(
          app,
          [self, service, scanGeneration, generation, scan] {
            if (!self || !service || *scanGeneration != generation)
              return;
            service->setModelRegistry(scan);
          },
          Qt::QueuedConnection);
    });
  };

  m_projectOpenedHandle = app.registerProjectOpenedHook([this, scheduleModelScan](const QString &qgzPath) {
    if (!m_service || qgzPath.isEmpty()) return;
    const QString projectDir = QFileInfo(qgzPath).absolutePath();
    scheduleModelScan(QDir(projectDir).filePath(QStringLiteral("models")));
  });

  if (!app.currentProjectDir().isEmpty()) {
    scheduleModelScan(QDir(app.currentProjectDir()).filePath(QStringLiteral("models")));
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

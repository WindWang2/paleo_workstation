// 层：测试壳
#include <QtTest>

#include "../../src/services/errorhub.h"
#include "../../src/services/host/ilocalonnxbackend.h"
#include "../../src/services/host/ipaleoappcontext.h"
#include "../../src/services/host/paleohostregistry.h"
#include "../../src/services/host/paleopluginhost.h"
#include "../../src/services/host/ipaleofeatureplugin.h"

#include <QDir>
#include <QTemporaryDir>

namespace {

class MockAppContext final : public QObject, public paleo::host::IPaleoAppContext {
public:
  explicit MockAppContext(ErrorHub *hub) : m_hub(hub) {}

  QObject *asQObject() override { return this; }
  bool isReady() const override { return true; }
  bool isProjectReadOnly() const override { return false; }
  QString currentProjectPath() const override { return {}; }
  QString currentProjectDir() const override { return {}; }
  DataCatalog *catalog() const override { return nullptr; }
  PaleoProjectStore *projectStore() const override { return nullptr; }
  PaleoTaskService *taskService() const override { return nullptr; }
  ErrorHub *errorHub() const override { return m_hub; }

  bool registerService(const QString &serviceId, void *servicePtr) override {
    return m_registry.registerService(serviceId, servicePtr);
  }
  void unregisterService(const QString &serviceId) override {
    m_registry.unregisterService(serviceId);
  }
  void *findServiceRaw(const QString &serviceId) const override {
    return m_registry.findServiceRaw(serviceId);
  }

  int registerProjectOpenedHook(std::function<void(const QString &)> hook) override {
    return m_registry.addProjectOpenedHook(std::move(hook));
  }
  int registerProjectClosingHook(std::function<void()> hook) override {
    return m_registry.addProjectClosingHook(std::move(hook));
  }
  int registerReadOnlyChangedHook(std::function<void(bool)> hook) override {
    return m_registry.addReadOnlyChangedHook(std::move(hook));
  }
  void unregisterLifecycleHook(int handle) override {
    m_registry.removeHook(handle);
  }

private:
  ErrorHub *m_hub = nullptr;
  paleo::host::PaleoHostRegistry m_registry;
};

} // namespace

class TstPluginLoader : public QObject {
  Q_OBJECT
private slots:
  void testDiscoverTopoOrderAndAbiRejection() {
    ErrorHub hub;
    MockAppContext app(&hub);
    QStringList initOrder;
    QVERIFY(app.registerService(QStringLiteral("test.initOrder"), &initOrder));

    paleo::host::PaleoPluginHost host;
    host.setFileNamePrefix(QStringLiteral("tst_plugin_"));
    host.setUnloadOnShutdown(true);

    const paleo::VoidResult loadRes = host.loadDirectory(QStringLiteral(PALEO_TEST_PLUGIN_DIR), &hub);
    // badabi triggers a partial-failure warning/error while alpha and beta load cleanly.
    QVERIFY(!loadRes);

    const QStringList ids = host.loadedPluginIds();
    QCOMPARE(ids, QStringList({QStringLiteral("test.alpha"), QStringLiteral("test.beta")}));

    bool sawBadAbi = false;
    for (const auto &rec : host.records()) {
      if (rec.pluginId == QStringLiteral("test.badabi")) {
        sawBadAbi = true;
        QCOMPARE(rec.status, QStringLiteral("failed_abi"));
        QCOMPARE(rec.errorCode, QStringLiteral("plugin.abi_mismatch"));
        QCOMPARE(rec.abiVersion, 2);
        QVERIFY2(rec.errorMessage.contains(QStringLiteral("Expected ABI v3, got v2")),
                 qPrintable(rec.errorMessage));
      }
    }
    QVERIFY(sawBadAbi);
    QVERIFY(hub.size() >= 1);

    const paleo::VoidResult initRes = host.initializeAll(app);
    QVERIFY2(initRes.hasValue(), qPrintable(initRes.message()));
    QCOMPARE(initOrder, QStringList({QStringLiteral("test.alpha"), QStringLiteral("test.beta")}));

    host.shutdownAll();
    QVERIFY(host.loadedPluginIds().isEmpty());
  }

  void testEmptyPluginDirectoryGraceful() {
    QTemporaryDir emptyDir;
    QVERIFY(emptyDir.isValid());
    paleo::host::PaleoPluginHost host;
    const auto res = host.loadDirectory(emptyDir.path());
    QVERIFY(res.hasValue());
    QVERIFY(host.loadedPluginIds().isEmpty());

    ErrorHub hub;
    MockAppContext app(&hub);
    QCOMPARE(app.findService<paleo::host::ILocalOnnxBackend>(
                 QString::fromLatin1(paleo::host::ServiceIds::kLocalOnnxBackend)),
             nullptr);
  }

  void testOnnxPluginWhenBuilt() {
#if PALEO_HAVE_ORT
    ErrorHub hub;
    MockAppContext app(&hub);
    paleo::host::PaleoPluginHost host;
    host.setFileNamePrefix(QStringLiteral("paleo_plugin_onnx"));
    host.setUnloadOnShutdown(true);

    const auto loadRes = host.loadDirectory(QStringLiteral(PALEO_PROD_PLUGIN_DIR), &hub);
    QVERIFY2(loadRes.hasValue(), qPrintable(loadRes.message()));
    QCOMPARE(host.loadedPluginIds(), QStringList({QStringLiteral("com.paleo.plugin.onnx")}));

    const auto initRes = host.initializeAll(app);
    QVERIFY2(initRes.hasValue(), qPrintable(initRes.message()));

    auto *backend = app.findService<paleo::host::ILocalOnnxBackend>(
        QString::fromLatin1(paleo::host::ServiceIds::kLocalOnnxBackend));
    QVERIFY(backend != nullptr);
    QVERIFY(backend->isRuntimeAvailable());
    QVERIFY(!backend->runtimeVersion().isEmpty());
    QVERIFY(backend->onnxServiceObject() != nullptr);

    host.shutdownAll();
    QCOMPARE(app.findService<paleo::host::ILocalOnnxBackend>(
                 QString::fromLatin1(paleo::host::ServiceIds::kLocalOnnxBackend)),
             nullptr);
#else
    paleo::host::PaleoPluginHost host;
    host.setFileNamePrefix(QStringLiteral("paleo_plugin_onnx"));
    const auto res = host.loadDirectory(QStringLiteral(PALEO_PROD_PLUGIN_DIR));
    QVERIFY(res.hasValue());
    QVERIFY(host.pluginById(QStringLiteral("com.paleo.plugin.onnx")) == nullptr);
#endif
  }

  void testPluginShellDeclarationV3Metadata() {
    QCOMPARE(paleo::host::kPaleoPluginAbiVersion, 3);
    paleo::host::PluginShellDeclaration decl;
    QVERIFY(decl.isEmpty());

    paleo::host::PluginInspectorDeclaration inspector;
    inspector.providerId = QStringLiteral("alpha.inspector");
    inspector.moduleId = QStringLiteral("data");
    inspector.title = "Alpha Inspector";
    decl.inspectors.append(inspector);
    QVERIFY(!decl.isEmpty());

    paleo::host::PluginContextToolbarDeclaration toolbar;
    toolbar.providerId = QStringLiteral("beta.toolbar");
    toolbar.moduleId = QStringLiteral("correlation");
    toolbar.viewTypeId = QStringLiteral("stratigraphy");
    decl.contextToolbars.append(toolbar);
    QCOMPARE(decl.inspectors.size(), 1);
    QCOMPARE(decl.inspectors.first().providerId, QStringLiteral("alpha.inspector"));
    QCOMPARE(decl.contextToolbars.size(), 1);
    QCOMPARE(decl.contextToolbars.first().viewTypeId, QStringLiteral("stratigraphy"));

    decl.inspectors.clear();
    QVERIFY(!decl.isEmpty());
    decl.contextToolbars.clear();
    QVERIFY(decl.isEmpty());
  }
};

QTEST_MAIN(TstPluginLoader)
#include "tst_plugin_loader.moc"

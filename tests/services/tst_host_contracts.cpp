// 层：测试壳
#include <QtTest>

#include "../../src/services/commandplacement.h"
#include "../../src/services/commandspec.h"
#include "../../src/services/host/ipaleoappcontext.h"
#include "../../src/services/host/ipaleofeatureplugin.h"
#include "../../src/services/host/paleohostregistry.h"
#include "../../src/services/host/pluginshelldeclaration.h"
#include "../../src/ui/host/ipaleoshellhost.h"
#include "../../src/ui/host/shellhookregistry.h"

#include <QWidget>
#include <type_traits>

namespace {

template <typename T>
concept HasLegacyAddRibbonLargeAction = requires(T &h) {
  h.addRibbonLargeAction(QString(), QString(), {}, QString(), QString());
};
template <typename T>
concept HasLegacyAddDomainDock = requires(T &h) {
  h.addDomainDock(QString(), QString(), Qt::RightDockWidgetArea, nullptr);
};
template <typename T>
concept HasLegacyFindDockWidget = requires(T &h) {
  h.findDockWidget(QString());
};

static_assert(paleo::host::kPaleoPluginAbiVersion == 2,
              "Plugin contract v2 requires kPaleoPluginAbiVersion == 2");
static_assert(std::is_base_of_v<paleo::host::IPaleoShellDeclarationHost, paleo::host::IPaleoShellHost>,
              "IPaleoShellHost must derive from IPaleoShellDeclarationHost");
static_assert(!HasLegacyAddRibbonLargeAction<paleo::host::IPaleoShellHost>,
              "IPaleoShellHost v2 must not expose addRibbonLargeAction");
static_assert(!HasLegacyAddDomainDock<paleo::host::IPaleoShellHost>,
              "IPaleoShellHost v2 must not expose addDomainDock");
static_assert(!HasLegacyFindDockWidget<paleo::host::IPaleoShellHost>,
              "IPaleoShellHost v2 must not expose findDockWidget");

class DummyPlugin final : public QObject, public paleo::host::IPaleoFeaturePlugin {
  Q_OBJECT
  Q_INTERFACES(paleo::host::IPaleoFeaturePlugin)
public:
  QString pluginId() const override { return QStringLiteral("com.paleo.test.dummy"); }
  QString displayName() const override { return QStringLiteral("Dummy Test Plugin"); }
  paleo::VoidResult initialize(paleo::host::IPaleoAppContext &) override {
    initialized = true;
    return paleo::VoidResult::ok({});
  }
  paleo::VoidResult attachWindow(paleo::host::IPaleoShellHost &) override {
    attached = true;
    return paleo::VoidResult::ok({});
  }
  void detachWindow(paleo::host::IPaleoShellHost &) override { attached = false; }
  void shutdown() override { initialized = false; }

  bool initialized = false;
  bool attached = false;
};

} // namespace

class TstHostContracts : public QObject {
  Q_OBJECT
private slots:
  void testHostRegistryServicesAndLifecycle() {
    paleo::host::PaleoHostRegistry reg;
    int dummyService = 42;
    const QString svcId = QString::fromLatin1(paleo::host::ServiceIds::kLocalOnnxBackend);

    QVERIFY(reg.registerService(svcId, &dummyService));
    QVERIFY(!reg.registerService(svcId, &dummyService));
    QCOMPARE(reg.findServiceRaw(svcId), static_cast<void *>(&dummyService));

    QString openedPath;
    int closingCount = 0;
    bool latestRo = false;

    const int hOpen = reg.addProjectOpenedHook([&](const QString &p) { openedPath = p; });
    const int hClose = reg.addProjectClosingHook([&] { ++closingCount; });
    const int hRo = reg.addReadOnlyChangedHook([&](bool ro) { latestRo = ro; });
    QVERIFY(hOpen > 0 && hClose > 0 && hRo > 0);

    reg.notifyProjectOpened(QStringLiteral("C:/tmp/demo.qgz"));
    reg.notifyProjectClosing();
    reg.notifyReadOnlyChanged(true);
    QCOMPARE(openedPath, QStringLiteral("C:/tmp/demo.qgz"));
    QCOMPARE(closingCount, 1);
    QVERIFY(latestRo);

    reg.removeHook(hClose);
    reg.notifyProjectClosing();
    QCOMPARE(closingCount, 1);

    reg.unregisterService(svcId);
    QCOMPARE(reg.findServiceRaw(svcId), nullptr);
  }

  void testShellHookRegistryGuardsAndBridges() {
    paleo::host::ShellHookRegistry hooks;
    int resets = 0;
    bool roState = false;
    bool guardCalledAfterFail = false;

    const int hReset = hooks.addProjectResetHook([&] { ++resets; });
    hooks.runProjectResetHooks();
    QCOMPARE(resets, 1);
    hooks.removeHook(hReset);
    hooks.runProjectResetHooks();
    QCOMPARE(resets, 1);

    const int hGuard1 = hooks.addUnsavedGuard([] { return false; });
    const int hGuard2 = hooks.addUnsavedGuard([&] {
      guardCalledAfterFail = true;
      return true;
    });
    QVERIFY(!hooks.runUnsavedGuards());
    QVERIFY(!guardCalledAfterFail);
    hooks.removeHook(hGuard1);
    QVERIFY(hooks.runUnsavedGuards());
    QVERIFY(guardCalledAfterFail);
    hooks.removeHook(hGuard2);

    hooks.addReadOnlyHook([&](bool ro) { roState = ro; });
    hooks.runReadOnlyHooks(true);
    QVERIFY(roState);

    int bridgeObj = 99;
    QVERIFY(hooks.registerUiBridge(QStringLiteral("test.bridge"), &bridgeObj));
    QVERIFY(!hooks.registerUiBridge(QStringLiteral("test.bridge"), &bridgeObj));
    QCOMPARE(hooks.findUiBridgeRaw(QStringLiteral("test.bridge")), static_cast<void *>(&bridgeObj));
    hooks.unregisterUiBridge(QStringLiteral("test.bridge"));
    QCOMPARE(hooks.findUiBridgeRaw(QStringLiteral("test.bridge")), nullptr);

    QWidget scopeWidget;
    QWidget *cleaned = nullptr;
    const int hUndo = hooks.trackUndoScope(&scopeWidget, [&](QWidget *w) { cleaned = w; });
    QVERIFY(hUndo > 0);
    hooks.removeHook(hUndo);
    QCOMPARE(cleaned, &scopeWidget);
  }

  void testDynamicCommandRegistryLifecycle() {
    using namespace paleo::command;
    CommandRegistry::clearDynamicSpecs();

    CommandSpec invalid;
    invalid.commandId = QStringLiteral("plugin.bad");
    invalid.title = "";
    invalid.stageId = QStringLiteral("data");
    QVERIFY(!CommandRegistry::registerDynamicSpec(invalid));

    CommandSpec collide = CommandRegistry::spec(QStringLiteral("app.quit"));
    QVERIFY(collide.isValid());
    QVERIFY(!CommandRegistry::registerDynamicSpec(collide));

    CommandSpec pluginCmd;
    pluginCmd.commandId = QStringLiteral("plugin.dummy.hello");
    pluginCmd.kind = CommandKind::View;
    pluginCmd.title = "Dummy Hello";
    pluginCmd.tooltip = "Runs dummy hello command";
    pluginCmd.stageId = QStringLiteral("view");
    pluginCmd.effect = QStringLiteral("ui");
    pluginCmd.surfaces = SurfaceRibbon | SurfaceLocator;

    const auto res = CommandRegistry::registerDynamicSpec(pluginCmd);
    QVERIFY2(res.hasValue(), qPrintable(res.message()));
    QVERIFY(CommandRegistry::contains(pluginCmd.commandId));
    const CommandSpec loaded = CommandRegistry::spec(pluginCmd.commandId);
    QCOMPARE(QString::fromUtf8(loaded.title), QStringLiteral("Dummy Hello"));
    QVERIFY(CommandRegistry::validate().isEmpty());

    const auto dup = CommandRegistry::registerDynamicSpec(pluginCmd);
    QVERIFY(!dup);
    QCOMPARE(dup.code(), QStringLiteral("command.duplicate"));

    QVERIFY(CommandRegistry::unregisterDynamicSpec(pluginCmd.commandId));
    QVERIFY(!CommandRegistry::contains(pluginCmd.commandId));
  }

  void testPluginContractV2AndPlacementLifecycle() {
    QCOMPARE(paleo::host::kPaleoPluginAbiVersion, 2);
    QCOMPARE(QLatin1String(PALEO_FEATURE_PLUGIN_IID),
             QLatin1String("com.paleo.IPaleoFeaturePlugin/2.0"));

    using namespace paleo::command;
    CommandPlacementRegistry::clearDynamicPlacements();

    // Reject core placement hijack.
    CommandPlacement hijack = CommandPlacementRegistry::placement(QStringLiteral("data.import.files"));
    const auto hijackRes = CommandPlacementRegistry::registerPluginPlacement(
        QStringLiteral("com.paleo.test.hijack"), hijack);
    QVERIFY(!hijackRes);
    QCOMPARE(hijackRes.code(), QStringLiteral("placement.duplicate"));

    // Reject placement without any visible ShellSurface.
    CommandPlacement invisible;
    invisible.commandId = QStringLiteral("plugin.dummy.invisible");
    invisible.moduleId = QStringLiteral("data");
    invisible.shellSurfaces = ShellSurfaceNone;
    const auto invRes = CommandPlacementRegistry::registerPluginPlacement(
        QStringLiteral("com.paleo.test.dummy"), invisible);
    QVERIFY(!invRes);
    QCOMPARE(invRes.code(), QStringLiteral("placement.no_visible_surface"));

    // Valid plugin placement lifecycle.
    CommandPlacement valid;
    valid.commandId = QStringLiteral("plugin.dummy.action");
    valid.moduleId = QStringLiteral("data");
    valid.shellSurfaces = ShellSidebarAction;
    valid.shellGroup = QStringLiteral("test");
    const auto okRes = CommandPlacementRegistry::registerPluginPlacement(
        QStringLiteral("com.paleo.test.dummy"), valid);
    QVERIFY2(okRes.hasValue(), qPrintable(okRes.message()));
    QVERIFY(CommandPlacementRegistry::contains(valid.commandId));

    const auto dupRes = CommandPlacementRegistry::registerPluginPlacement(
        QStringLiteral("com.paleo.test.other"), valid);
    QVERIFY(!dupRes);
    QCOMPARE(dupRes.code(), QStringLiteral("placement.duplicate"));

    CommandPlacementRegistry::unregisterPluginPlacements(QStringLiteral("com.paleo.test.dummy"));
    QVERIFY(!CommandPlacementRegistry::contains(valid.commandId));
    CommandRegistry::clearDynamicSpecs();
  }

  void testPluginInterfaceAndAbi() {
    DummyPlugin plugin;
    QCOMPARE(plugin.abiVersion(), paleo::host::kPaleoPluginAbiVersion);
    QCOMPARE(plugin.pluginId(), QStringLiteral("com.paleo.test.dummy"));
    auto *iface = qobject_cast<paleo::host::IPaleoFeaturePlugin *>(&plugin);
    QVERIFY(iface != nullptr);
    QVERIFY(iface->dependsOn().isEmpty());
  }
};

#include "../support/paleo_qtest_batch.h"
PALEO_QTEST_MAIN(TstHostContracts)
#include "tst_host_contracts.moc"

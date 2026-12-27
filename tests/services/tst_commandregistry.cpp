// 层：测试壳
// U0 命令盘点：CommandRegistry 纯数据自检（无 QtWidgets、无主窗）。
#include <QtTest/QtTest>
#include "../support/paleo_qtest_batch.h"

#include "services/capabilityspec.h"
#include "services/commandplacement.h"
#include "services/commandspec.h"

using namespace paleo::command;

class TestCommandRegistry : public QObject {
  Q_OBJECT
private slots:
  void tableIsHealthy() {
    const QStringList errors = CommandRegistry::validate();
    QVERIFY2(errors.isEmpty(), qPrintable(errors.join(QLatin1Char('\n'))));
    QVERIFY(CommandRegistry::all().size() >= 80);
  }

  void lookupByIdAndVersion() {
    const CommandSpec idw = CommandRegistry::spec(QStringLiteral("constraint.idw"));
    QVERIFY(idw.isValid());
    QCOMPARE(idw.kind, CommandKind::Compute);
    QCOMPARE(idw.capabilityId, QStringLiteral("constraint.idw"));
    QVERIFY(idw.hasSurface(SurfaceRibbon));
    QVERIFY(idw.hasSurface(SurfaceAgent));
    QVERIFY(!CommandRegistry::spec(QStringLiteral("constraint.idw"), 2).isValid());
    QVERIFY(!CommandRegistry::spec(QStringLiteral("no.such.command")).isValid());
    QVERIFY(CommandRegistry::contains(QStringLiteral("project.open")));
    QVERIFY(!CommandRegistry::contains(QString()));
  }

  void everyComputeCommandResolvesItsCapability() {
    int compute = 0;
    for (const CommandSpec &s : CommandRegistry::all()) {
      if (s.kind != CommandKind::Compute)
        continue;
      ++compute;
      const CapabilitySpec cap = CapabilityRegistry::spec(s.capabilityId, s.contractVersion);
      QVERIFY2(!cap.capabilityId.isEmpty(), qPrintable(s.commandId));
      QCOMPARE(s.commandId, cap.capabilityId);
    }
    QVERIFY(compute >= 4);
  }

  // Agent 位 = CapabilityRegistry::callableIds() 的子集，且四条 Callable 都可达。
  void agentSurfaceIsExactlyCallableCapabilities() {
    QStringList agent = CommandRegistry::agentCommandIds();
    QStringList callable = CapabilityRegistry::callableIds();
    agent.sort();
    callable.sort();
    QCOMPARE(agent, callable);
    QVERIFY(!agent.contains(QStringLiteral("wellfacies.predict")));
    QVERIFY(!agent.contains(QStringLiteral("facies.draft.publish")));
  }

  void stageAndSurfaceQueries() {
    const auto data = CommandRegistry::forStage(QStringLiteral("data"));
    QVERIFY(data.size() >= 10);
    for (const CommandSpec &s : data)
      QCOMPARE(s.stageId, QStringLiteral("data"));
    QVERIFY(CommandRegistry::forStage(QStringLiteral("nope")).isEmpty());
    const auto shortcuts = CommandRegistry::forSurface(SurfaceShortcut);
    for (const CommandSpec &s : shortcuts)
      QVERIFY2(!s.shortcutId.isEmpty(), qPrintable(s.commandId));
    // 页快捷键 Ctrl+1..5 全部登记。
    for (const char *page : {"data", "correlation", "predict", "seismic", "compose"})
      QCOMPARE(CommandRegistry::spec(QStringLiteral("view.stage.") + QLatin1String(page)).shortcutId,
               QStringLiteral("main.page.") + QLatin1String(page));
    QVERIFY(CommandRegistry::forDocKind(QStringLiteral("map")).isEmpty()); // U2 起才填 docKinds
  }

  void viewCommandsNeverReferenceCapabilities() {
    for (const CommandSpec &s : CommandRegistry::all())
      if (s.kind == CommandKind::View)
        QVERIFY2(s.capabilityId.isEmpty(), qPrintable(s.commandId));
  }

  void kindNames() {
    QCOMPARE(commandKindName(CommandKind::Compute), QStringLiteral("compute"));
    QCOMPARE(commandKindName(CommandKind::View), QStringLiteral("view"));
  }

  void placementTableIsHealthy() {
    const QStringList errors = CommandPlacementRegistry::validate();
    QVERIFY2(errors.isEmpty(), qPrintable(errors.join(QLatin1Char('\n'))));
  }

  void all104RibbonCommandsHaveVisibleShellEntry() {
    const auto ribbonCommands = CommandRegistry::forSurface(SurfaceRibbon);
    QCOMPARE(ribbonCommands.size(), 104);
    for (const CommandSpec &s : ribbonCommands) {
      const CommandPlacement p = CommandPlacementRegistry::placement(s.commandId);
      QVERIFY2(p.isValid(), qPrintable(QStringLiteral("missing placement: ") + s.commandId));
      QVERIFY2(p.hasVisibleShellSurface(),
               qPrintable(QStringLiteral("no visible shell entry: ") + s.commandId));
    }
    QVERIFY(CommandPlacementRegistry::placement(QStringLiteral("edit.addFeature")).editModeOnly);
    QVERIFY(CommandPlacementRegistry::placement(QStringLiteral("edit.vertex")).editModeOnly);
    QVERIFY(CommandPlacementRegistry::placement(QStringLiteral("edit.save")).editModeOnly);
    QVERIFY(!CommandPlacementRegistry::placement(QStringLiteral("map.pan")).editModeOnly);
    QVERIFY(!CommandPlacementRegistry::placement(QStringLiteral("edit.mode")).editModeOnly);
  }

  void placementQueriesBySurfaceModuleAndRibbonPanel() {
    QCOMPARE(CommandPlacementRegistry::forShellSurface(ShellActivityBar).size(), 5);
    QVERIFY(CommandPlacementRegistry::forShellSurface(ShellProjectMenu).size() >= 10);
    QVERIFY(CommandPlacementRegistry::forShellSurface(ShellSidebarAction).size() >= 12);
    QVERIFY(CommandPlacementRegistry::forShellSurface(ShellContextToolbar).size() >= 30);
    QVERIFY(CommandPlacementRegistry::forShellSurface(ShellOutputMenu).size() >= 8);
    QVERIFY(CommandPlacementRegistry::forModule(QStringLiteral("data")).size() >= 15);
    const auto ss = CommandPlacementRegistry::forRibbonPanel(
        QStringLiteral("ribbonPanel.compose.sourcesink"));
    QCOMPARE(ss.size(), 10);
    QCOMPARE(ss.first().commandId, QStringLiteral("compose.sourcesink.new"));
    QCOMPARE(ss.last().commandId, QStringLiteral("compose.sourcesink.exportVector"));
  }
};

PALEO_QTEST_GUILESS_MAIN(TestCommandRegistry)
#include "tst_commandregistry.moc"

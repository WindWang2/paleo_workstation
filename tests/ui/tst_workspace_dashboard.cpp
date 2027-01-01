// 层：测试壳
#include <QApplication>
#include <QCoreApplication>
#include <QFrame>
#include <QLabel>
#include <QProgressBar>
#include <QScrollArea>
#include <QPushButton>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QtTest/QtTest>
#include "../support/paleo_qtest_batch.h"

#include "../../src/catalog/datacatalog.h"
#include "../../src/services/errorhub.h"
#include "../../src/ui/datapreview/dashboardview.h"
#include "../../src/ui/datapreview/projectstatisticspage.h"
#include "../../src/ui/datapreview/workspacedashboardsnapshot.h"
#include "../../src/ui/paleotheme.h"
#include "../../src/ui/workspace/workspacelayoutpresets.h"

using namespace paleo::dashboard;

class TestWorkspaceDashboard : public QObject {
  Q_OBJECT
private slots:
  void emptyStateWhenProjectNotOpen() {
    ProjectStatisticsPage page(CatalogQuery{});
    int openCalls = 0;
    int newCalls = 0;
    WorkspaceDashboardHostContext host;
    host.onOpenProject = [&] { ++openCalls; };
    host.onNewProject = [&] { ++newCalls; };
    page.setHostContext(std::move(host));

    auto *emptyCard = page.findChild<QFrame *>(QStringLiteral("dashboardEmptyState"));
    auto *contentHost = page.findChild<QWidget *>(QStringLiteral("dashboardContentHost"));
    auto *openMap = page.findChild<QPushButton *>(QStringLiteral("dashboardOpenMap"));
    auto *badge = page.findChild<QLabel *>(QStringLiteral("dashboardStatusBadge"));
    QVERIFY(emptyCard && contentHost && openMap && badge);
    QVERIFY(!emptyCard->isHidden());
    QVERIFY(contentHost->isHidden());
    QVERIFY(!openMap->isEnabled());
    QCOMPARE(badge->text(), QStringLiteral("未打开工程"));

    auto *openBtn = page.findChild<QPushButton *>(QStringLiteral("dashboardEmptyOpenProject"));
    auto *newBtn = page.findChild<QPushButton *>(QStringLiteral("dashboardEmptyNewProject"));
    QVERIFY(openBtn && newBtn);
    openBtn->click();
    newBtn->click();
    QCOMPARE(openCalls, 1);
    QCOMPARE(newCalls, 1);
  }

  void loadedProjectSnapshotAndKpiMetrics() {
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    DataCatalog catalog;
    QVERIFY(catalog.open(dir.path()));

    CatalogEntity well;
    well.id = QStringLiteral("w-1");
    well.entityType = QStringLiteral("well");
    well.name = QStringLiteral("W1");
    well.hasSurface = true;
    well.surfaceX = 1000.0;
    well.surfaceY = 2000.0;
    QVERIFY(catalog.addEntity(well));

    CatalogAsset asset{QStringLiteral("a-1"), QStringLiteral("well_log"),
                       QStringLiteral("las"), QStringLiteral("W1.las")};
    QVERIFY(catalog.addAsset(asset));
    CatalogVersion ver;
    ver.id = QStringLiteral("v-1");
    ver.assetId = asset.id;
    ver.stage = QStringLiteral("RAW");
    ver.fileName = QStringLiteral("W1.las");
    QVERIFY(catalog.addVersion(ver));

    EntityAssetLink unresolved;
    unresolved.entityType = QStringLiteral("well");
    unresolved.assetId = asset.id;
    unresolved.role = QStringLiteral("well_log");
    unresolved.unresolved = true;
    QVERIFY(catalog.addLink(unresolved));

    ErrorHub hub;
    hub.raise(ErrorHub::Level::Error, QStringLiteral("mapping"),
              QStringLiteral("测试错误"), QStringLiteral("详细原因"));

    WorkspaceDashboardHostContext host;
    host.errorHub = &hub;
    host.projectInfoProvider = [&] {
      WorkspaceDashboardProjectInfo info;
      info.projectOpen = true;
      info.projectName = QStringLiteral("塔里木工区");
      info.projectPath = dir.filePath(QStringLiteral("tarim.qgz"));
      info.crsDisplay = QStringLiteral("EPSG:32649");
      info.activeHorizon = QStringLiteral("D61");
      info.hasUnsavedChanges = true;
      info.declaredLayerCount = 5;
      info.instantiatedLayerCount = 3;
      return info;
    };
    host.viewInfoProvider = [] {
      WorkspaceDashboardViewInfo info;
      info.openViewCount = 3;
      info.activeViewTitle = QStringLiteral("二维主地图");
      return info;
    };

    const auto snap = buildWorkspaceDashboardSnapshot(&catalog, host);
    QVERIFY(snap.catalogReady);
    QCOMPARE(snap.project.projectName, QStringLiteral("塔里木工区"));
    QCOMPARE(snap.wellCount, 1);
    QCOMPARE(snap.positionedWellCount, 1);
    QCOMPARE(snap.assetCount, 1);
    QCOMPARE(snap.unresolvedLinkCount, 1);
    QCOMPARE(snap.errorCount, 1);
    QCOMPARE(snap.views.openViewCount, 3);

    ProjectStatisticsPage page(&catalog);
    page.setHostContext(host);
    QCOMPARE(page.findChild<QLabel *>(QStringLiteral("dashboardProjectTitle"))->text(),
             QStringLiteral("塔里木工区"));
    QCOMPARE(page.findChild<QLabel *>(QStringLiteral("dashboardStatusBadge"))->text(),
             QStringLiteral("有未保存修改"));
    QVERIFY(page.findChild<QLabel *>(QStringLiteral("dashboardProjectMeta"))
                ->text()
                .contains(QStringLiteral("EPSG:32649")));
    QCOMPARE(page.findChild<QLabel *>(QStringLiteral("dashboardWells"))->text(),
             QStringLiteral("1 口"));
    QCOMPARE(page.findChild<QLabel *>(QStringLiteral("dashboardHealthBadge"))->text(),
             QStringLiteral("存在错误 1"));
    QVERIFY(page.findChild<QPushButton *>(QStringLiteral("dashboardRecentAsset_a-1")) != nullptr);
  }

  void debouncedAutoRefreshAndForceRefresh() {
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    DataCatalog catalog;
    QVERIFY(catalog.open(dir.path()));

    ErrorHub hub;
    WorkspaceDashboardHostContext host;
    host.errorHub = &hub;

    ProjectStatisticsPage page(&catalog);
    page.setHostContext(host);
    QSignalSpy refreshedSpy(&page, &ProjectStatisticsPage::dashboardRefreshed);

    // 连续变更合并到 150ms 防抖窗口
    CatalogEntity well;
    well.id = QStringLiteral("w-live");
    well.entityType = QStringLiteral("well");
    well.name = QStringLiteral("WL");
    QVERIFY(catalog.addEntity(well));
    QVERIFY(page.isRefreshPending());
    QTRY_COMPARE(page.findChild<QLabel *>(QStringLiteral("dashboardWells"))->text(),
                 QStringLiteral("1 口"));
    QVERIFY(refreshedSpy.count() >= 1);

    // 手动强制刷新同步生效
    page.notifyDataChanged();
    QVERIFY(page.isRefreshPending());
    const int beforeForce = refreshedSpy.count();
    page.forceRefresh();
    QVERIFY(!page.isRefreshPending());
    QCOMPARE(refreshedSpy.count(), beforeForce + 1);

    // 视图激活按需刷新
    page.notifyDataChanged();
    QVERIFY(page.isRefreshPending());
    page.onViewActivated();
    QVERIFY(!page.isRefreshPending());
    QCOMPARE(refreshedSpy.count(), beforeForce + 2);
  }

  void quickActionsPresetsAndLegacyApi() {
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    DataCatalog catalog;
    QVERIFY(catalog.open(dir.path()));
    CatalogAsset asset{QStringLiteral("a-9"), QStringLiteral("horizon"),
                       QStringLiteral("dat"), QStringLiteral("D61.dat")};
    QVERIFY(catalog.addAsset(asset));

    QString appliedPreset;
    QString openedAsset;
    int resetCalls = 0;
    int healthCalls = 0;
    int errorCalls = 0;

    WorkspaceDashboardHostContext host;
    host.onApplyLayoutPreset = [&](const QString &id) { appliedPreset = id; };
    host.onResetLayout = [&] { ++resetCalls; };
    host.onOpenHealthCheck = [&] { ++healthCalls; };
    host.onOpenErrorHistory = [&] { ++errorCalls; };
    host.onOpenAsset = [&](const QString &id) { openedAsset = id; };
    // 显式传入生产环境的预设列表（与主窗口 builtinPresets 同源）。
    for (const auto &preset : paleo::workspace::WorkspaceLayoutPresets::builtinPresets()) {
      host.layoutPresets.append({preset.id, preset.name});
    }

    ProjectStatisticsPage page(&catalog);
    page.setHostContext(host);
    QSignalSpy surveySpy(&page, &ProjectStatisticsPage::surveyMapRequested);

    QVERIFY(page.findChild<QPushButton *>(QStringLiteral("dashboardPreset_map_data")) == nullptr);
    auto *presetBtn = page.findChild<QPushButton *>(
        QStringLiteral("dashboardPreset_") +
        QString::fromLatin1(paleo::workspace::WorkspaceLayoutPresetIds::kMapDataSplit));
    QVERIFY(presetBtn);
    presetBtn->click();
    QCOMPARE(appliedPreset, QString::fromLatin1(paleo::workspace::WorkspaceLayoutPresetIds::kMapDataSplit));

    page.findChild<QPushButton *>(QStringLiteral("dashboardResetLayoutBtn"))->click();
    QCOMPARE(resetCalls, 1);

    page.findChild<QPushButton *>(QStringLiteral("dashboardHealthCheckBtn"))->click();
    QCOMPARE(healthCalls, 1);

    page.findChild<QPushButton *>(QStringLiteral("dashboardErrorHistoryBtn"))->click();
    QCOMPARE(errorCalls, 1);

    page.findChild<QPushButton *>(QStringLiteral("dashboardRecentAsset_a-9"))->click();
    QCOMPARE(openedAsset, QStringLiteral("a-9"));

    page.findChild<QPushButton *>(QStringLiteral("dashboardOpenMap"))->click();
    QCOMPARE(surveySpy.count(), 1);
  }

  void fallbackPresetsUseProductionIds() {
    ProjectStatisticsPage page(CatalogQuery{});
    WorkspaceDashboardHostContext host;
    host.onApplyLayoutPreset = [](const QString &) {};
    page.setHostContext(host); // 不提供 layoutPresets → 走兜底列表
    for (const char *id : {paleo::workspace::WorkspaceLayoutPresetIds::kSingleMap,
                           paleo::workspace::WorkspaceLayoutPresetIds::kMapDataSplit,
                           paleo::workspace::WorkspaceLayoutPresetIds::kGeologyInterpret,
                           paleo::workspace::WorkspaceLayoutPresetIds::kDataAnalysis}) {
      QVERIFY2(page.findChild<QPushButton *>(QStringLiteral("dashboardPreset_") + QString::fromLatin1(id)), id);
    }
    QVERIFY(page.findChild<QPushButton *>(QStringLiteral("dashboardPreset_focus_map")) == nullptr);
  }

  void capsuleKindRepeatedUpdatesStayThemed() {
    const auto original = PaleoTheme::currentTheme();
    QLabel *capsule = PaleoTheme::capsuleLabel(QStringLiteral("状态"), PaleoTheme::CapsuleKind::Neutral, nullptr);
    QCOMPARE(capsule->property("capsuleKind").toInt(), static_cast<int>(PaleoTheme::CapsuleKind::Neutral));

    const PaleoTheme::CapsuleKind kinds[] = {PaleoTheme::CapsuleKind::Success, PaleoTheme::CapsuleKind::Warning,
                                             PaleoTheme::CapsuleKind::Error, PaleoTheme::CapsuleKind::Neutral,
                                             PaleoTheme::CapsuleKind::Success};
    for (int i = 0; i < 40; ++i) {
      const auto kind = kinds[i % 5];
      PaleoTheme::setCapsuleKind(capsule, kind);
      QCOMPARE(capsule->property("capsuleKind").toInt(), static_cast<int>(kind));
      QCOMPARE(capsule->styleSheet(), PaleoTheme::capsuleStyleSheet(kind));
    }

    // 多次切换后主题切换仍按最后一次 kind 重算样式。
    PaleoTheme::setCapsuleKind(capsule, PaleoTheme::CapsuleKind::Error);
    const auto other = original == PaleoTheme::Theme::Light ? PaleoTheme::Theme::Dark : PaleoTheme::Theme::Light;
    PaleoTheme::applyTheme(other);
    QCOMPARE(capsule->styleSheet(), PaleoTheme::capsuleStyleSheet(PaleoTheme::CapsuleKind::Error, other));
    PaleoTheme::applyTheme(original);
    QCOMPARE(capsule->styleSheet(), PaleoTheme::capsuleStyleSheet(PaleoTheme::CapsuleKind::Error, original));
    QCOMPARE(capsule->property("capsuleKind").toInt(), static_cast<int>(PaleoTheme::CapsuleKind::Error));
    delete capsule;
  }

  void dashboardViewReceivesHostContextAndRefreshesOnActivation() {
    QWidget window;
    auto *bridge = WorkspaceDashboardHostBridge::ensureFor(&window);
    QVERIFY(bridge);
    QCOMPARE(WorkspaceDashboardHostBridge::ensureFor(&window), bridge);

    int providerCalls = 0;
    bool unsaved = false;
    WorkspaceDashboardHostContext host;
    host.projectInfoProvider = [&] {
      ++providerCalls;
      WorkspaceDashboardProjectInfo info;
      info.projectOpen = true;
      info.projectName = QStringLiteral("桥接工区");
      info.hasUnsavedChanges = unsaved;
      return info;
    };
    host.onOpenProject = [] {};
    bridge->setHostContext(host);

    DashboardView view(QStringLiteral("dashboard:test"), {}, &window);
    QCOMPARE(view.hostBridge(), bridge);
    auto *page = view.page();
    QVERIFY(page);
    auto *badge = page->findChild<QLabel *>(QStringLiteral("dashboardStatusBadge"));
    QVERIFY(badge);
    QCOMPARE(page->findChild<QLabel *>(QStringLiteral("dashboardProjectTitle"))->text(),
             QStringLiteral("桥接工区"));
    QCOMPARE(badge->text(), QStringLiteral("已保存"));

    // 宿主上下文更新经桥同步到工厂视图。
    unsaved = true;
    bridge->setHostContext(host);
    QCOMPARE(badge->text(), QStringLiteral("有未保存修改"));

    // 变更广播触发防抖刷新。
    QSignalSpy refreshedSpy(page, &ProjectStatisticsPage::dashboardRefreshed);
    bridge->notifyDataChanged();
    QVERIFY(page->isRefreshPending());
    QTRY_VERIFY(refreshedSpy.count() >= 1);
    QVERIFY(!page->isRefreshPending());

    // 无通知的宿主状态变化：切回视图时强制刷新为最新。
    unsaved = false;
    const int beforeActivate = refreshedSpy.count();
    const int callsBefore = providerCalls;
    view.onViewActivated();
    QVERIFY(providerCalls > callsBefore);
    QCOMPARE(refreshedSpy.count(), beforeActivate + 1);
    QCOMPARE(badge->text(), QStringLiteral("已保存"));
  }

  void dashboardViewWithoutBridgeKeepsHooksContext() {
    int calls = 0;
    DashboardViewHooks hooks;
    hooks.hostContext.projectInfoProvider = [&] {
      ++calls;
      WorkspaceDashboardProjectInfo info;
      info.projectOpen = true;
      info.projectName = QStringLiteral("独立工区");
      return info;
    };
    DashboardView view(QStringLiteral("dashboard:standalone"), hooks);
    QVERIFY(view.hostBridge() == nullptr);
    QVERIFY(calls > 0);
    QCOMPARE(view.page()->findChild<QLabel *>(QStringLiteral("dashboardProjectTitle"))->text(),
             QStringLiteral("独立工区"));
  }

  void horizonColumnsRelayoutAcross1220() {
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    DataCatalog catalog;
    QVERIFY(catalog.open(dir.path()));
    for (const char *name : {"D61", "D62", "D63"}) {
      CatalogEntity sb;
      sb.id = QStringLiteral("sb-") + QString::fromLatin1(name);
      sb.entityType = QStringLiteral("sequence_boundary");
      sb.name = QString::fromLatin1(name);
      QVERIFY(catalog.addEntity(sb));
    }
    WorkspaceDashboardHostContext host;
    host.projectInfoProvider = [] {
      WorkspaceDashboardProjectInfo info;
      info.projectOpen = true;
      return info;
    };
    ProjectStatisticsPage page(&catalog);
    page.setHostContext(host);
    page.resize(1300, 900);
    page.show();
    QCoreApplication::processEvents();

    const auto cards = page.findChildren<QFrame *>(QStringLiteral("dashboardHorizonCard"));
    QVERIFY2(cards.size() >= 2, qPrintable(QString::number(cards.size())));
    // 2 列时第二张卡位于第一张右侧；1 列时位于其下方。
    const auto sideBySide = [&] { return cards[1]->geometry().left() > cards[0]->geometry().left(); };

    auto *scroll = page.findChild<QScrollArea *>(QStringLiteral("dashboardScroll"));
    QVERIFY(scroll);

    page.resize(1300, 900);
    QTRY_VERIFY(scroll->viewport()->width() >= 1220);
    QTRY_VERIFY(sideBySide()); // 宽屏：分层位 2 列

    page.resize(1120, 900);
    QTRY_VERIFY(scroll->viewport()->width() >= 1040 && scroll->viewport()->width() < 1220);
    QTRY_VERIFY(!sideBySide()); // 1040–1219：KPI 仍 4 列，分层位回到 1 列

    page.resize(1300, 900);
    QTRY_VERIFY(scroll->viewport()->width() >= 1220);
    QTRY_VERIFY(sideBySide());
  }
};

PALEO_QTEST_MAIN(TestWorkspaceDashboard)
#include "tst_workspace_dashboard.moc"

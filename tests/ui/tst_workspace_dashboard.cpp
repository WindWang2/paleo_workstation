// 层：测试壳
#include <QApplication>
#include <QFrame>
#include <QLabel>
#include <QProgressBar>
#include <QPushButton>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QtTest/QtTest>

#include "../../src/catalog/datacatalog.h"
#include "../../src/services/errorhub.h"
#include "../../src/ui/datapreview/projectstatisticspage.h"
#include "../../src/ui/datapreview/workspacedashboardsnapshot.h"
#include "../../src/ui/paleotheme.h"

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

    ProjectStatisticsPage page(&catalog);
    page.setHostContext(host);
    QSignalSpy surveySpy(&page, &ProjectStatisticsPage::surveyMapRequested);

    page.findChild<QPushButton *>(QStringLiteral("dashboardPreset_map_data"))->click();
    QCOMPARE(appliedPreset, QStringLiteral("map_data"));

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
};

QTEST_MAIN(TestWorkspaceDashboard)
#include "tst_workspace_dashboard.moc"

// 层：测试壳
#include <QtTest>

#include <QAction>
#include <QApplication>
#include <QDir>
#include <QListWidget>
#include <QMenu>
#include <QPushButton>
#include <QTabWidget>
#include <QScopeGuard>
#include <QSet>
#include <QSettings>
#include <QStatusBar>
#include <QTemporaryDir>
#include <QToolButton>

#include "app/appcontext.h"
#include "linkage/selectioncontext.h"
#include "qgis/qgiscanvascontroller.h"
#include "qgis/qgisprojectservice.h"
#include "services/commandplacement.h"
#include "services/commandspec.h"
#include "ui/chrome/windowframebridge.h"
#include "ui/chrome/workbenchactivitybar.h"
#include "ui/chrome/workbenchcontexttoolbar.h"
#include "ui/chrome/workbenchinspector.h"
#include "ui/chrome/workbenchshell.h"
#include "ui/chrome/workbenchsidebar.h"
#include "ui/chrome/workbenchtitlebar.h"
#include "ui/paleomainwindow.h"
#include "ui/paleotheme.h"
#include "ui/workspace/map2dview.h"
#include "ui/workspace/openviewspanel.h"
#include "ui/workspace/viewoutlinehost.h"
#include "ui/workspacedockdocuments.h"
#include "workflow/commanddispatcher.h"

#include <qgsmapcanvas.h>

using namespace paleo::chrome;

class TestWorkbenchChrome : public QObject {
  Q_OBJECT
public:
  explicit TestWorkbenchChrome(AppContext *ctx) : m_ctx(ctx) {}

private:
  AppContext *m_ctx = nullptr;

  static void resetEnvAndSettings() {
    QSettings(QStringLiteral("paleo"), QStringLiteral("paleo")).clear();
    PaleoTheme::applyTheme(PaleoTheme::Theme::Light);
  }

  static void captureIfRequested(QWidget &win, const QString &fileName) {
    const QString dir = qEnvironmentVariable("PALEO_UI_SCREENSHOT_DIR");
    if (dir.isEmpty())
      return;
    QVERIFY(QDir().mkpath(dir));
    QCoreApplication::processEvents();
    QTest::qWait(100);
    const QString outPath = QDir(dir).filePath(fileName);
    QVERIFY2(win.grab().save(outPath), qPrintable(outPath));
    qInfo() << "Saved P4 screenshot:" << outPath;
  }

  void attachMinimalWorkflows(PaleoMainWindow &win) {
    win.attachWorkflows(nullptr, nullptr, nullptr, nullptr, nullptr, nullptr,
                        nullptr, nullptr, nullptr, nullptr, nullptr);
  }

private slots:
  void initTestCase() { QVERIFY2(m_ctx->ready(), "AppContext failed to initialize QgisRuntime"); }
  void init() { resetEnvAndSettings(); }
  void cleanup() { resetEnvAndSettings(); }

  void workbenchShellIsDefaultAndSoleShell() {
    QCOMPARE(configuredShellMode(), ShellMode::Workbench);
    QVERIFY(isWorkbenchShellEnabled());

    QgisCanvasController canvasWb(m_ctx);
    PaleoMainWindow wbWin(&canvasWb, m_ctx->projectSvc(), m_ctx->layerSvc(),
                          m_ctx->toolSvc(), m_ctx->selection());
    wbWin.resize(1440, 900);
    wbWin.show();
    QCoreApplication::processEvents();

    QVERIFY(wbWin.isWorkbenchShellActive());
    WorkbenchShell *shell = wbWin.workbenchShell();
    QVERIFY(shell != nullptr);
    QCOMPARE(shell->titleBar()->height(), 40);
    QCOMPARE(shell->activityBar()->width(), 48);
    QVERIFY(!shell->isInspectorVisible());
    QVERIFY(!shell->isBottomVisible());
  }

  void all104SurfaceRibbonCommandsHaveVisibleWorkbenchEntry() {
    QTemporaryDir project;
    QgisCanvasController canvas(m_ctx);
    PaleoMainWindow win(&canvas, m_ctx->projectSvc(), m_ctx->layerSvc(),
                        m_ctx->toolSvc(), m_ctx->selection());
    const auto closeProj = qScopeGuard([this] { m_ctx->projectSvc()->closeProject(); });
    attachMinimalWorkflows(win);
    QVERIFY(m_ctx->projectSvc()->createProject(project.filePath(QStringLiteral("cmds.qgz"))));
    win.resize(1440, 900);
    win.show();
    win.showPage(QStringLiteral("compose"));
    QCoreApplication::processEvents();

    const QStringList errors = paleo::command::CommandPlacementRegistry::validate();
    QVERIFY2(errors.isEmpty(), qPrintable(errors.join(QStringLiteral("\n"))));

    WorkbenchShell *shell = win.workbenchShell();
    QVERIFY(shell != nullptr);
    const QSet<QString> hosted = shell->hostedCommandIds();
    const auto ribbonSpecs =
        paleo::command::CommandRegistry::forSurface(paleo::command::SurfaceRibbon);
    QVERIFY2(ribbonSpecs.size() >= 104,
             qPrintable(QStringLiteral("expected >=104 SurfaceRibbon commands, got %1")
                            .arg(ribbonSpecs.size())));

    QStringList missing;
    for (const auto &spec : ribbonSpecs) {
      if (!hosted.contains(spec.commandId))
        missing.append(spec.commandId);
    }
    QVERIFY2(missing.isEmpty(),
             qPrintable(QStringLiteral("Missing %1 SurfaceRibbon commands in WorkbenchShell: %2")
                            .arg(missing.size())
                            .arg(missing.join(QStringLiteral(", ")))));
    qInfo() << "P4 command coverage:" << ribbonSpecs.size() - missing.size() << "/"
            << ribbonSpecs.size() << "hosted total:" << hosted.size();

    // Edit-mode-only tools are hidden in browse mode and shown when editing.
    QVERIFY(!shell->contextToolbar()->isEditToolsVisible());
    QVERIFY(!shell->contextToolbar()->editModeOnlyActions().isEmpty());
    shell->contextToolbar()->setEditState(true, false);
    QVERIFY(shell->contextToolbar()->isEditToolsVisible());
    shell->contextToolbar()->setEditState(false, false);
    QVERIFY(!shell->contextToolbar()->isEditToolsVisible());
  }

  void viewportCanvasRatioMeetsDesignBudget() {
    QTemporaryDir project;
    QgisCanvasController canvas(m_ctx);
    PaleoMainWindow win(&canvas, m_ctx->projectSvc(), m_ctx->layerSvc(),
                        m_ctx->toolSvc(), m_ctx->selection());
    const auto closeProj = qScopeGuard([this] { m_ctx->projectSvc()->closeProject(); });
    win.resize(1440, 900);
    win.show();
    win.activateWindow();
    QVERIFY(m_ctx->projectSvc()->createProject(project.filePath(QStringLiteral("ratio.qgz"))));
    win.showPage(QStringLiteral("compose"));
    QTest::qWait(80);

    const auto canvasRatio = [&] {
      const QSize vp = canvas.canvas()->viewport()->size();
      return double(vp.width()) * vp.height() / (double(win.width()) * win.height());
    };
    const double browseRatio = canvasRatio();
    qInfo() << "P4 Workbench browse canvas ratio:" << browseRatio
            << "vp:" << canvas.canvas()->viewport()->size()
            << "win:" << win.size()
            << "titlebar:" << win.workbenchShell()->titleBar()->height()
            << "context:" << win.workbenchShell()->contextToolbar()->height()
            << "activity:" << win.workbenchShell()->activityBar()->width()
            << "sidebar:" << win.workbenchShell()->sidebar()->width()
            << "status:" << win.statusBar()->height();
    QVERIFY2(browseRatio >= 0.65,
             qPrintable(QStringLiteral("P4 browse ratio %1 < 0.65").arg(browseRatio)));
    QCOMPARE(win.width(), 1440);
    QCOMPARE(win.height(), 900);

    auto *focusBtn = win.findChild<QToolButton *>(QStringLiteral("workspaceFocusButton"));
    QVERIFY(focusBtn != nullptr);
    focusBtn->click();
    QTRY_VERIFY(win.workbenchShell()->isFocusMode());
    QTest::qWait(80);
    const double focusRatio = canvasRatio();
    qInfo() << "P4 Workbench focus canvas ratio:" << focusRatio
            << "vp:" << canvas.canvas()->viewport()->size();
    QVERIFY2(focusRatio >= 0.82,
             qPrintable(QStringLiteral("P4 focus ratio %1 < 0.82").arg(focusRatio)));

    focusBtn->click();
    QTRY_VERIFY(!win.workbenchShell()->isFocusMode());
    QVERIFY(win.workbenchShell()->isSidebarVisible());
  }

  void activityBarCtrl1To5SidebarAndInspectorInteraction() {
    QTemporaryDir project;
    QgisCanvasController canvas(m_ctx);
    PaleoMainWindow win(&canvas, m_ctx->projectSvc(), m_ctx->layerSvc(),
                        m_ctx->toolSvc(), m_ctx->selection());
    const auto closeProj = qScopeGuard([this] { m_ctx->projectSvc()->closeProject(); });
    win.resize(1440, 900);
    win.show();
    QVERIFY(m_ctx->projectSvc()->createProject(project.filePath(QStringLiteral("nav.qgz"))));
    win.showPage(QStringLiteral("compose"));
    QCoreApplication::processEvents();

    WorkbenchShell *shell = win.workbenchShell();
    const QStringList mods = {
        QStringLiteral("data"),
        QStringLiteral("correlation"),
        QStringLiteral("predict"),
        QStringLiteral("seismic"),
        QStringLiteral("compose"),
    };
    for (const QString &m : mods) {
      QVERIFY(win.commandDispatcher()->trigger(
          QStringLiteral("view.stage.") + m, win.commandDispatcher()->currentContext(), {}));
      QCOMPARE(shell->activityBar()->activeModule(), m);
      QCOMPARE(shell->sidebar()->activeModule(), m);
      if (m == QLatin1String("correlation") || m == QLatin1String("data")) {
        QVERIFY(!shell->contextToolbar()->isSpatialSlotVisible());
      } else {
        QVERIFY(shell->contextToolbar()->isSpatialSlotVisible());
      }
    }

    // Selecting a primary task in inspector opens Inspector Task tab with active run button.
    emit shell->inspector()->taskSelected(QStringLiteral("predict.run"),
                                          QStringLiteral("运行预测"), true);
    QVERIFY(shell->isInspectorVisible());
    QCOMPARE(shell->inspector()->currentTab(), WorkbenchInspector::TaskTab);
    QVERIFY(!shell->inspector()->runButton()->text().isEmpty());

    // Dark/light toggle works cleanly with WorkbenchShell.
    win.commandDispatcher()->trigger(QStringLiteral("view.theme.dark"),
                                     win.commandDispatcher()->currentContext(),
                                     {{QStringLiteral("checked"), true}});
    QCOMPARE(PaleoTheme::currentTheme(), PaleoTheme::Theme::Dark);
    win.commandDispatcher()->trigger(QStringLiteral("view.theme.dark"),
                                     win.commandDispatcher()->currentContext(),
                                     {{QStringLiteral("checked"), false}});
    QCOMPARE(PaleoTheme::currentTheme(), PaleoTheme::Theme::Light);
  }

  void windowFrameBridgeOffscreenSafetyAndVisualShots() {
    QTemporaryDir project;
    QgisCanvasController canvas(m_ctx);
    PaleoMainWindow win(&canvas, m_ctx->projectSvc(), m_ctx->layerSvc(),
                        m_ctx->toolSvc(), m_ctx->selection());
    const auto closeProj = qScopeGuard([this] { m_ctx->projectSvc()->closeProject(); });
    attachMinimalWorkflows(win);
    win.resize(1440, 900);
    win.show();
    QVERIFY(m_ctx->projectSvc()->createProject(project.filePath(QStringLiteral("shots.qgz"))));
    win.showPage(QStringLiteral("compose"));
    m_ctx->selection()->setActiveHorizon(QStringLiteral("T72"));
    QCoreApplication::processEvents();

    WorkbenchShell *shell = win.workbenchShell();
    QVERIFY(shell != nullptr && shell->frameBridge() != nullptr);
    if (QGuiApplication::platformName().compare(QStringLiteral("offscreen"),
                                                Qt::CaseInsensitive) == 0) {
      QVERIFY(!shell->frameBridge()->isCustomFrameActive());
    }
    shell->frameBridge()->setDarkMode(true);
    shell->frameBridge()->setDarkMode(false);
    shell->frameBridge()->refreshInteractiveWidgets();

    captureIfRequested(win, QStringLiteral("p4_light_browse.png"));

    shell->contextToolbar()->setEditState(true, false);
    emit shell->inspector()->taskSelected(QStringLiteral("compose.thicknessChain"),
                                          QStringLiteral("生成等厚图"), true);
    captureIfRequested(win, QStringLiteral("p4_light_edit_inspector.png"));
    if (const QString dir = qEnvironmentVariable("PALEO_UI_SCREENSHOT_DIR"); !dir.isEmpty()) {
      if (auto *ssBtn = shell->contextToolbar()->findChild<QToolButton *>(QStringLiteral("workbenchSourceSinkMenuBtn"));
          ssBtn && ssBtn->menu()) {
        ssBtn->menu()->popup(ssBtn->mapToGlobal(QPoint(0, ssBtn->height())));
        QTest::qWait(80);
        ssBtn->menu()->grab().save(QDir(dir).filePath(QStringLiteral("batch4_light_sourcesink_menu.png")));
        ssBtn->menu()->hide();
      }
      if (auto *outBtn = shell->contextToolbar()->findChild<QToolButton *>(QStringLiteral("workbenchOutputButton"));
          outBtn && outBtn->menu()) {
        outBtn->menu()->popup(outBtn->mapToGlobal(QPoint(0, outBtn->height())));
        QTest::qWait(80);
        outBtn->menu()->grab().save(QDir(dir).filePath(QStringLiteral("batch4_light_output_menu.png")));
        outBtn->menu()->hide();
      }
    }

    shell->contextToolbar()->setEditState(false, false);
    shell->setInspectorVisible(false);
    shell->setFocusMode(true);
    captureIfRequested(win, QStringLiteral("p4_light_focus.png"));

    shell->setFocusMode(false);
    win.commandDispatcher()->trigger(QStringLiteral("view.theme.dark"),
                                     win.commandDispatcher()->currentContext(),
                                     {{QStringLiteral("checked"), true}});
    captureIfRequested(win, QStringLiteral("p4_dark_browse.png"));
    shell->contextToolbar()->setEditState(true, false);
    captureIfRequested(win, QStringLiteral("p4_dark_edit_inspector.png"));
    if (const QString dir = qEnvironmentVariable("PALEO_UI_SCREENSHOT_DIR"); !dir.isEmpty()) {
      if (auto *ssBtn = shell->contextToolbar()->findChild<QToolButton *>(QStringLiteral("workbenchSourceSinkMenuBtn"));
          ssBtn && ssBtn->menu()) {
        ssBtn->menu()->popup(ssBtn->mapToGlobal(QPoint(0, ssBtn->height())));
        QTest::qWait(80);
        ssBtn->menu()->grab().save(QDir(dir).filePath(QStringLiteral("batch4_dark_sourcesink_menu.png")));
        ssBtn->menu()->hide();
      }
      if (auto *outBtn = shell->contextToolbar()->findChild<QToolButton *>(QStringLiteral("workbenchOutputButton"));
          outBtn && outBtn->menu()) {
        outBtn->menu()->popup(outBtn->mapToGlobal(QPoint(0, outBtn->height())));
        QTest::qWait(80);
        outBtn->menu()->grab().save(QDir(dir).filePath(QStringLiteral("batch4_dark_output_menu.png")));
        outBtn->menu()->hide();
      }
    }
  }

  void openViewsPanelAndCollapsible2DLayers() {
    QTemporaryDir project;
    QgisCanvasController canvas(m_ctx);
    PaleoMainWindow win(&canvas, m_ctx->projectSvc(), m_ctx->layerSvc(),
                        m_ctx->toolSvc(), m_ctx->selection());
    const auto closeProj = qScopeGuard([this] { m_ctx->projectSvc()->closeProject(); });
    attachMinimalWorkflows(win);
    win.resize(1440, 900);
    win.show();
    QVERIFY(m_ctx->projectSvc()->createProject(project.filePath(QStringLiteral("views_layers.qgz"))));
    win.showPage(QStringLiteral("compose"));
    QCoreApplication::processEvents();

    WorkbenchShell *shell = win.workbenchShell();
    QVERIFY(shell != nullptr);

    // 1. 左侧栏常驻「工区数据」（可收起/展开）；「视图」与非二维大纲在右侧检查器
    auto *openViews = shell->inspector()->findChild<OpenViewsPanel *>(QStringLiteral("openViewsPanel"));
    QVERIFY(openViews != nullptr);
    QVERIFY(!shell->sidebar()->findChild<OpenViewsPanel *>(QStringLiteral("openViewsPanel")));
    QVERIFY(!shell->sidebar()->findChild<ViewOutlineHost *>(QStringLiteral("viewOutlineHost")));
    QVERIFY(!shell->sidebar()->findChild<QWidget *>(QStringLiteral("layerTreeView")));
    QVERIFY(openViews->viewCount() >= 1);
    QVERIFY(shell->isSidebarVisible());
    auto *collapseLeft = shell->sidebar()->findChild<QToolButton *>(QStringLiteral("workbenchSidebarCollapseButton"));
    auto *toggleLeft = shell->activityBar()->findChild<QAbstractButton *>(QStringLiteral("activityBar.dataToggle"));
    QVERIFY(collapseLeft && toggleLeft);
    collapseLeft->click();
    QCoreApplication::processEvents();
    QVERIFY(!shell->isSidebarVisible());
    captureIfRequested(win, QStringLiteral("data_left_collapsed.png"));
    toggleLeft->click();
    QCoreApplication::processEvents();
    QVERIFY(shell->isSidebarVisible());

    // 2. 主 QGIS 视图自带可折叠图层列表（默认折叠，不侵占画布占比）
    auto *drawer = win.findChild<QWidget *>(QStringLiteral("mainMapLayerDrawer"));
    auto *toggleBtn = win.findChild<QToolButton *>(QStringLiteral("mainMapLayersToggleBtn"));
    auto *collapseBtn = win.findChild<QToolButton *>(QStringLiteral("mainMapLayersCollapseBtn"));
    QVERIFY(drawer && toggleBtn && collapseBtn);
    QVERIFY(drawer->findChild<QWidget *>(QStringLiteral("layerTreeView")) != nullptr);
    QVERIFY(drawer->isHidden());
    QVERIFY(toggleBtn->isVisible());
    captureIfRequested(win, QStringLiteral("views_layers_light_collapsed.png"));

    toggleBtn->click();
    QCoreApplication::processEvents();
    QVERIFY(drawer->isVisible());
    QVERIFY(toggleBtn->isHidden());
    captureIfRequested(win, QStringLiteral("views_layers_light_expanded.png"));

    win.commandDispatcher()->trigger(QStringLiteral("view.theme.dark"),
                                     win.commandDispatcher()->currentContext(),
                                     {{QStringLiteral("checked"), true}});
    captureIfRequested(win, QStringLiteral("views_layers_dark_expanded.png"));
    win.commandDispatcher()->trigger(QStringLiteral("view.theme.dark"),
                                     win.commandDispatcher()->currentContext(),
                                     {{QStringLiteral("checked"), false}});

    collapseBtn->click();
    QCoreApplication::processEvents();
    QVERIFY(drawer->isHidden());
    QVERIFY(toggleBtn->isVisible());

    // 3. 打开多实例 Map2DView：验证「视图」管理同步增长、单击切换、内嵌图层列表可折叠
    auto *docs = win.findChild<WorkspaceDockDocuments *>();
    QVERIFY(docs != nullptr);
    Map2DViewHooks hooks;
    hooks.projectSvc = m_ctx->projectSvc();
    hooks.referenceCanvasCtl = &canvas;
    auto *map2d = new Map2DView(QStringLiteral("map2d:test-drawer"), hooks, &win);
    QVERIFY(!map2d->isLayerPanelVisible());
    map2d->setLayerPanelVisible(true);
    QVERIFY(map2d->isLayerPanelVisible());
    auto *map2dTree = map2d->findChild<QWidget *>(QStringLiteral("map2dLayerList"));
    QVERIFY(map2dTree != nullptr && map2dTree->inherits("QgsLayerTreeView"));
    const int beforeCount = openViews->viewCount();
    QVERIFY(docs->adoptDocument(QStringLiteral("map2d:test-drawer"), map2d, QStringLiteral("副二维图"), true));
    docs->setDocumentViewType(QStringLiteral("map2d:test-drawer"), QStringLiteral("paleo.view.map2d"));
    QCoreApplication::processEvents();
    QCOMPARE(openViews->viewCount(), beforeCount + 1);
    shell->setInspectorVisible(true);
    shell->inspector()->setCurrentTab(WorkbenchInspector::ViewsTab);
    captureIfRequested(win, QStringLiteral("map2d_qgis_tree_views_light.png"));
    win.commandDispatcher()->trigger(QStringLiteral("view.theme.dark"),
                                     win.commandDispatcher()->currentContext(),
                                     {{QStringLiteral("checked"), true}});
    captureIfRequested(win, QStringLiteral("map2d_qgis_tree_views_dark.png"));
    shell->inspector()->setCurrentTab(WorkbenchInspector::TaskTab);
    captureIfRequested(win, QStringLiteral("right_tasks_dark.png"));
    win.commandDispatcher()->trigger(QStringLiteral("view.theme.dark"),
                                     win.commandDispatcher()->currentContext(),
                                     {{QStringLiteral("checked"), false}});
    shell->setInspectorVisible(false);
    QVERIFY(docs->activateOpenView(QString(), QStringLiteral("compose")));
    QCoreApplication::processEvents();
    QVERIFY(docs->closeDocument(QStringLiteral("map2d:test-drawer"), false));
    QCoreApplication::processEvents();
    QCOMPARE(openViews->viewCount(), beforeCount);

    // 4. 非二维大纲迁移至检查器「大纲」页签，二维视图隐藏、非二维视图显现
    auto *inspTabs = shell->inspector()->findChild<QTabWidget *>(QStringLiteral("workbenchInspectorTabs"));
    QVERIFY(inspTabs != nullptr);
    QVERIFY(shell->inspector()->findChild<ViewOutlineHost *>(QStringLiteral("viewOutlineHost")) != nullptr);
    QVERIFY(!inspTabs->isTabVisible(WorkbenchInspector::OutlineTab));
    shell->inspector()->setOutlineTabVisible(true);
    QVERIFY(inspTabs->isTabVisible(WorkbenchInspector::OutlineTab));
    shell->inspector()->setOutlineTabVisible(false);
    QVERIFY(!inspTabs->isTabVisible(WorkbenchInspector::OutlineTab));
  }
};

int main(int argc, char *argv[]) {
  if (qgetenv("QT_QPA_PLATFORM").isEmpty())
    qputenv("QT_QPA_PLATFORM", "offscreen");
  static QTemporaryDir settingsDir;
  QSettings::setDefaultFormat(QSettings::IniFormat);
  QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, settingsDir.path());
  AppContext ctx(QStringLiteral("/usr"));
  if (!ctx.ready())
    qFatal("AppContext failed to initialize the QGIS runtime");
  TestWorkbenchChrome tc(&ctx);
  return QTest::qExec(&tc, argc, argv);
}

#include "tst_workbench_chrome.moc"

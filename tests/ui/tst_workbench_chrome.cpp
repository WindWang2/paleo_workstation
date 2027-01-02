// 层：测试壳
#include <QtTest>

#include <QAction>
#include <QApplication>
#include <QComboBox>
#include <QDir>
#include <QLineEdit>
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
#include <QTreeWidget>

#include "app/appcontext.h"
#include "catalog/datacatalog.h"
#include "io/dataimportservice.h"
#include "linkage/selectioncontext.h"
#include "metadata/paleoprojectstore.h"
#include "qgis/map2dviewhost.h"
#include "qgis/qgiscanvascontroller.h"
#include "qgis/qgisprojectservice.h"
#include "services/commandplacement.h"
#include "services/commandspec.h"
#include "services/previewdoc.h"
#include "ui/chrome/windowframebridge.h"
#include "ui/chrome/workbenchactivitybar.h"
#include "ui/chrome/workbenchcontexttoolbar.h"
#include "ui/chrome/workbenchinspector.h"
#include "ui/chrome/workbenchshell.h"
#include "ui/chrome/workbenchsidebar.h"
#include "ui/chrome/workbenchtitlebar.h"
#include "ui/paleomainwindow.h"
#include "ui/pages/datalist.h"
#include "ui/paleotheme.h"
#include "ui/workspace/map2dview.h"
#include "ui/workspace/openviewspanel.h"
#include "ui/workspace/viewoutlinehost.h"
#include "ui/workspacedockdocuments.h"
#include "workflow/commanddispatcher.h"

#include <qgslayertree.h>
#include <qgslayertreemodel.h>
#include <qgslayertreeview.h>
#include <qgsmapcanvas.h>
#include <qgsproject.h>
#include <qgsvectorlayer.h>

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

    // Edit-mode-only tools are hidden in browse mode and shown when editing;
    // Source-sink menu is always accessible in both browse and edit mode.
    QVERIFY(!shell->contextToolbar()->isEditToolsVisible());
    QVERIFY(!shell->contextToolbar()->editModeOnlyActions().isEmpty());
    auto *ssMenuBtn = shell->contextToolbar()->findChild<QToolButton *>(QStringLiteral("workbenchSourceSinkMenuBtn"));
    QVERIFY(ssMenuBtn && ssMenuBtn->menu() && ssMenuBtn->menu()->actions().size() >= 7);
    QVERIFY(!ssMenuBtn->isHidden());
    shell->contextToolbar()->setEditState(true, false);
    QVERIFY(shell->contextToolbar()->isEditToolsVisible());
    QVERIFY(!ssMenuBtn->isHidden());
    shell->contextToolbar()->setEditState(false, false);
    QVERIFY(!shell->contextToolbar()->isEditToolsVisible());

    // Stage-differentiated context toolbar & titlebar inspector button label
    auto *tb = shell->contextToolbar();
    auto *inspBtn = shell->titleBar()->findChild<QToolButton *>(QStringLiteral("workbenchInspectorButton"));
    QVERIFY(inspBtn != nullptr);
    auto vis = [tb](const char *nm) {
      auto *w = tb->findChild<QWidget *>(QLatin1String(nm));
      return w && !w->isHidden();
    };
    shell->selectModule(QStringLiteral("data"));
    QVERIFY(vis("workbenchDataStageTools") && !vis("workbenchPredictStageTools") && !vis("workbenchSeismicStageTools"));
    QCOMPARE(inspBtn->text(), QStringLiteral("检查器"));
    shell->selectModule(QStringLiteral("correlation"));
    QVERIFY(vis("workbenchStratToolsHost") && !vis("workbenchMapToolsHost"));
    QCOMPARE(inspBtn->text(), QStringLiteral("检查器"));
    shell->selectModule(QStringLiteral("predict"));
    QVERIFY(vis("workbenchPredictStageTools") && vis("workbenchConstraintMenuBtn") && !vis("workbenchSeismicStageTools"));
    QCOMPARE(inspBtn->text(), QStringLiteral("检查器"));
    shell->selectModule(QStringLiteral("seismic"));
    QVERIFY(vis("workbenchSeismicStageTools") && vis("workbenchDrawSectionBtn") && !vis("workbenchSourceSinkMenuBtn"));
    QCOMPARE(inspBtn->text(), QStringLiteral("检查器"));
    shell->selectModule(QStringLiteral("compose"));
    QVERIFY(vis("workbenchDrawSectionBtn") && vis("workbenchSourceSinkMenuBtn") && vis("workbenchComposeChainMenuBtn"));
    QCOMPARE(inspBtn->text(), QStringLiteral("检查器"));
    // A2/A3 去重断言：顶栏无重复「视图」钮，情境工具行无「组合/导航/选中」，无空壳 surface:data。
    QVERIFY(!shell->titleBar()->findChild<QToolButton *>(QStringLiteral("workbenchViewsButton")));
    QVERIFY(!win.findChild<QToolButton *>(QStringLiteral("workspaceCompositeButton")));
    QVERIFY(!win.findChild<QToolButton *>(QStringLiteral("workspaceNavigationButton")));
    QVERIFY(!win.findChild<QToolButton *>(QStringLiteral("workspaceInspectorButton")));
    QVERIFY(win.findChild<QToolButton *>(QStringLiteral("workspaceFocusButton")) != nullptr);
    QVERIFY(win.workspaceDocuments() && win.workspaceDocuments()->dockHost() &&
            !win.workspaceDocuments()->dockHost()->hasView(QStringLiteral("surface:data")));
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

    auto *ctxBar = win.workbenchShell()->contextToolbar();
    auto *focusBtn = win.findChild<QToolButton *>(QStringLiteral("workspaceFocusButton"));
    auto *overflowBtn = ctxBar->findChild<QToolButton *>(QStringLiteral("workbenchWorkspaceOverflowButton"));
    QVERIFY(ctxBar != nullptr && focusBtn != nullptr && overflowBtn != nullptr);
    QVERIFY(ctxBar->isAncestorOf(focusBtn));
    QVERIFY(ctxBar->findChild<QWidget *>(QStringLiteral("workspaceDocumentStrip")) != nullptr);
    QVERIFY(!overflowBtn->isVisible());
    auto *leftHost = ctxBar->findChild<QWidget *>(QStringLiteral("workbenchContextLeftHost"));
    QVERIFY(leftHost != nullptr && leftHost->isVisible());
    focusBtn->click();
    QTRY_VERIFY(win.workbenchShell()->isFocusMode());
    QTest::qWait(80);
    QVERIFY(ctxBar->isVisible());
    QVERIFY(ctxBar->isFocusMode());
    QVERIFY(focusBtn->isVisible());
    QVERIFY(!overflowBtn->isVisible());
    QVERIFY(!leftHost->isVisible());
    const double focusRatio = canvasRatio();
    qInfo() << "P4 Workbench focus canvas ratio:" << focusRatio
            << "vp:" << canvas.canvas()->viewport()->size();
    QVERIFY2(focusRatio >= 0.82,
             qPrintable(QStringLiteral("P4 focus ratio %1 < 0.82").arg(focusRatio)));

    focusBtn->click();
    QTRY_VERIFY(!win.workbenchShell()->isFocusMode());
    QVERIFY(!ctxBar->isFocusMode());
    QVERIFY(leftHost->isVisible());
    QVERIFY(win.workbenchShell()->isSidebarVisible());

    ctxBar->setEditState(true, false);
    QCoreApplication::processEvents();
    auto *ctxScroll = ctxBar->findChild<QScrollArea *>(QStringLiteral("workbenchContextScroll"));
    QVERIFY(ctxScroll != nullptr);
    QVERIFY2(leftHost->width() <= ctxScroll->viewport()->width(),
             qPrintable(QStringLiteral("edit overflow %1 > %2")
                            .arg(leftHost->width())
                            .arg(ctxScroll->viewport()->width())));
    for (const char *name : {
             "workbenchOutputButton",
             "workbenchAddFeatureMenuBtn",
             "workbenchVertexMenuBtn",
             "workbenchMoveMenuBtn",
             "workbenchDeleteMenuBtn",
             "workbenchSplitMenuBtn",
             "workbenchMergeMenuBtn",
             "workbenchGeometryMenuBtn",
             "workbenchClipboardMenuBtn",
             "workbenchFaciesMenuBtn",
         }) {
      auto *b = ctxBar->findChild<QToolButton *>(QLatin1String(name));
      QVERIFY2(b != nullptr, name);
      QVERIFY2(!b->icon().isNull(), name);
    }
    ctxBar->setEditState(false, false);
    QCoreApplication::processEvents();
    QVERIFY(!overflowBtn->isVisible());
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
    QVERIFY(win.commandDispatcher()->trigger(
        QStringLiteral("compose.splitMap2D"), win.commandDispatcher()->currentContext(), {}));
    QCoreApplication::processEvents();
    const QString activeBefore = win.workspaceDocuments()->activeViewId();
    QVERIFY(!activeBefore.isEmpty());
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
      QCOMPARE(win.workspaceDocuments()->activeViewId(), activeBefore);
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

    // 2. 主 QGIS 视图自带可折叠图层列表（默认折叠，不侵占画布占比）+ 剖面绘制入口
    auto *drawer = win.findChild<QWidget *>(QStringLiteral("mainMapLayerDrawer"));
    auto *corner = win.findChild<QWidget *>(QStringLiteral("mainMapCornerActions"));
    auto *drawBtn = win.findChild<QToolButton *>(QStringLiteral("mainMapDrawSectionBtn"));
    auto *toggleBtn = win.findChild<QToolButton *>(QStringLiteral("mainMapLayersToggleBtn"));
    auto *collapseBtn = win.findChild<QToolButton *>(QStringLiteral("mainMapLayersCollapseBtn"));
    auto *tbDrawBtn = shell->contextToolbar()->findChild<QToolButton *>(QStringLiteral("workbenchDrawSectionBtn"));
    QVERIFY(drawer && corner && drawBtn && toggleBtn && collapseBtn && tbDrawBtn);
    QCOMPARE(tbDrawBtn->toolButtonStyle(), Qt::ToolButtonTextBesideIcon);
    QCOMPARE(tbDrawBtn->text(), QStringLiteral("绘制剖面"));
    QVERIFY(drawer->findChild<QWidget *>(QStringLiteral("layerTreeView")) != nullptr);
    QVERIFY(drawer->isHidden());
    QVERIFY(drawBtn->isVisible());
    QVERIFY(toggleBtn->isVisible());
    captureIfRequested(win, QStringLiteral("views_layers_light_collapsed.png"));

    toggleBtn->click();
    QCoreApplication::processEvents();
    QVERIFY(drawer->isVisible());
    QVERIFY(toggleBtn->isHidden());
    QVERIFY(drawBtn->isVisible());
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

    // 3. 打开多实例 Map2DView：验证「视图」管理同步增长、单击切换、内嵌图层列表与样式面板可折叠
    QVERIFY(win.findChild<QWidget *>(QStringLiteral("mainMapMessageBar")) != nullptr);
    auto *mainStyleBtn = win.findChild<QToolButton *>(QStringLiteral("mainMapStyleToggleBtn"));
    auto *mainStyleDrawer = win.findChild<QWidget *>(QStringLiteral("mainMapStyleDrawer"));
    QVERIFY(mainStyleBtn != nullptr && mainStyleDrawer != nullptr);
    QVERIFY(win.findChild<QWidget *>(QStringLiteral("mainMapLiveStylingWidget")) != nullptr);
    QVERIFY(mainStyleDrawer->isHidden());
    mainStyleBtn->click();
    QCoreApplication::processEvents();
    QVERIFY(!mainStyleDrawer->isHidden());
    mainStyleBtn->click();
    QCoreApplication::processEvents();
    QVERIFY(mainStyleDrawer->isHidden());

    auto *docs = win.findChild<WorkspaceDockDocuments *>();
    QVERIFY(docs != nullptr);
    Map2DViewHooks hooks;
    hooks.projectSvc = m_ctx->projectSvc();
    hooks.referenceCanvasCtl = &canvas;
    auto *map2d = new Map2DView(QStringLiteral("map2d:test-drawer"), hooks, &win);
    QVERIFY(!map2d->isLayerPanelVisible());
    map2d->setLayerPanelVisible(true);
    QVERIFY(map2d->isLayerPanelVisible());
    QVERIFY(map2d->findChild<QWidget *>(QStringLiteral("map2dMessageBar")) != nullptr);
    QVERIFY(!map2d->isStylePanelVisible());
    auto *map2dStyleBtn = map2d->findChild<QToolButton *>(QStringLiteral("map2dStyleToggleBtn"));
    QVERIFY(map2dStyleBtn != nullptr);
    QVERIFY(map2d->findChild<QWidget *>(QStringLiteral("map2dLiveStylingWidget")) != nullptr);
    map2dStyleBtn->click();
    QVERIFY(map2d->isStylePanelVisible());
    map2dStyleBtn->click();
    QVERIFY(!map2d->isStylePanelVisible());
    auto *map2dTree = map2d->findChild<QgsLayerTreeView *>(QStringLiteral("map2dLayerList"));
    QVERIFY(map2dTree != nullptr);
    QVERIFY(map2dTree->layerTreeModel() != nullptr);
    QVERIFY(map2dTree->layerTreeModel()->testFlag(QgsLayerTreeModel::AllowLegendChangeState));
    auto *idBtn = map2d->findChild<QToolButton *>(QStringLiteral("map2dIdentifyBtn"));
    auto *mlBtn = map2d->findChild<QToolButton *>(QStringLiteral("map2dMeasureLineBtn"));
    auto *maBtn = map2d->findChild<QToolButton *>(QStringLiteral("map2dMeasureAreaBtn"));
    auto *bzBtn = map2d->findChild<QToolButton *>(QStringLiteral("map2dBoxZoomInBtn"));
    QVERIFY(idBtn && mlBtn && maBtn && bzBtn);
    idBtn->click();
    QCOMPARE(map2d->host()->activeToolId(), QStringLiteral("identify"));
    QVERIFY(idBtn->isChecked());
    mlBtn->click();
    QCOMPARE(map2d->host()->activeToolId(), QStringLiteral("measureLine"));
    QVERIFY(mlBtn->isChecked());
    QVERIFY(!idBtn->isChecked());
    maBtn->click();
    QCOMPARE(map2d->host()->activeToolId(), QStringLiteral("measureArea"));
    bzBtn->click();
    QCOMPARE(map2d->host()->activeToolId(), QStringLiteral("zoomIn"));
    map2d->host()->activatePanTool();
    QCOMPARE(map2d->host()->activeToolId(), QStringLiteral("pan"));
    auto *testLayer = new QgsVectorLayer(QStringLiteral("Point?field=id:integer"),
                                         QStringLiteral("map2d_prop_pts"), QStringLiteral("memory"));
    QVERIFY(testLayer->isValid());
    QgsProject::instance()->addMapLayer(testLayer);
    QCoreApplication::processEvents();
    QSignalSpy propSpy(map2d->host(), &Map2DViewHost::layerPropertiesRequested);
    const auto foundNodes = map2dTree->layerTreeModel()->rootGroup()->findLayers();
    QVERIFY(!foundNodes.isEmpty());
    const QModelIndex lIdx = map2dTree->node2index(foundNodes.first());
    QVERIFY(lIdx.isValid());
    emit map2dTree->doubleClicked(lIdx);
    QCOMPARE(propSpy.count(), 1);
    QCoreApplication::processEvents();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    QgsProject::instance()->removeMapLayer(testLayer->id());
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

  void testDataTreeAndSidebarAdjustability() {
    QgisCanvasController canvas(m_ctx);
    PaleoMainWindow win(&canvas, m_ctx->projectSvc(), m_ctx->layerSvc(), m_ctx->toolSvc(),
                        m_ctx->selection());
    win.resize(1440, 900);
    win.show();
    QCoreApplication::processEvents();
    auto *shell = win.workbenchShell();
    QVERIFY(shell != nullptr);
    QVERIFY(shell->sidebar()->minimumWidth() <= 180);
    QVERIFY(shell->inspector()->minimumWidth() <= 240);
    DataListPanel panel(&win, nullptr);
    panel.resize(264, 600);
    panel.show();
    QCoreApplication::processEvents();
    auto *tree = panel.findChild<QTreeWidget *>(QStringLiteral("dataTree"));
    QVERIFY(tree != nullptr);
    QVERIFY(!tree->isHeaderHidden());
    QCOMPARE(tree->indentation(), 10);
    auto *indCombo = panel.findChild<QComboBox *>(QStringLiteral("dataTreeIndentCombo"));
    auto *modeCombo = panel.findChild<QComboBox *>(QStringLiteral("dataTreeColumnModeCombo"));
    QVERIFY(indCombo != nullptr && modeCombo != nullptr);
    indCombo->setCurrentIndex(indCombo->findData(8));
    QCOMPARE(tree->indentation(), 8);
    modeCombo->setCurrentIndex(modeCombo->findData(1));
    QVERIFY(!tree->isColumnHidden(1));
    QCOMPARE(tree->columnWidth(1), 28);
    modeCombo->setCurrentIndex(modeCombo->findData(2));
    QVERIFY(tree->isColumnHidden(1));
    modeCombo->setCurrentIndex(modeCombo->findData(0));
    QVERIFY(!tree->isColumnHidden(1));

    // Verify 3-tab segmented options drawer inside dataListAdvancedOptions
    auto *optBtn = panel.findChild<QToolButton *>(QStringLiteral("dataListOptionsButton"));
    auto *adv = panel.findChild<QWidget *>(QStringLiteral("dataListAdvancedOptions"));
    auto *tabFilter = panel.findChild<QAbstractButton *>(QStringLiteral("dataOptionsTabFilter"));
    auto *tabView = panel.findChild<QAbstractButton *>(QStringLiteral("dataOptionsTabView"));
    auto *tabActions = panel.findChild<QAbstractButton *>(QStringLiteral("dataOptionsTabActions"));
    QVERIFY(optBtn && adv && tabFilter && tabView && tabActions);
    optBtn->click();
    QCoreApplication::processEvents();
    QVERIFY(adv->isVisible());
    QVERIFY(tabFilter->isChecked());
    auto *dim = adv->findChild<QComboBox *>(QStringLiteral("filterDimCombo"));
    auto *val = adv->findChild<QComboBox *>(QStringLiteral("filterValueCombo"));
    QVERIFY(dim && val && dim->isVisible() && val->isVisible());

    tabView->click();
    QCoreApplication::processEvents();
    for (const char *nm : {"dataTreeIndentCombo", "dataTreeColumnModeCombo", "treeViewButton", "groupViewButton"}) {
      auto *w = adv->findChild<QWidget *>(QLatin1String(nm));
      QVERIFY2(w && w->isVisible(), nm);
    }

    tabActions->click();
    QCoreApplication::processEvents();
    for (const char *nm : {"dataExportButton", "dataDeleteButton", "dataNormalizePaleomapButton",
                           "dataRecycleButton", "pendingResolveButton"}) {
      auto *w = adv->findChild<QWidget *>(QLatin1String(nm));
      QVERIFY2(w && w->isVisible(), nm);
    }
  }

  void testNestedSecondaryHorizonsInDataTree() {
    QTemporaryDir project;
    QVERIFY(project.isValid());
    PaleoProjectStore store;
    DataImportService importer(&store);
    importer.setProjectDir(project.path());
    auto *cat = importer.catalog();
    QVERIFY(cat && cat->isOpen());
    const QStringList names = {
        QStringLiteral("T30"), QStringLiteral("T32"),
        QStringLiteral("T70"), QStringLiteral("T72"), QStringLiteral("T73"), QStringLiteral("Tg"),
        QStringLiteral("(30-32)1_charisma"),
        QStringLiteral("(70-72)1_charisma"), QStringLiteral("(70-72)2_charisma"),
        QStringLiteral("(72-73)1_charisma"),
        QStringLiteral("orphan_charisma")};
    int idx = 0;
    for (const QString &nm : names) {
      CatalogAsset a;
      a.id = QStringLiteral("h-%1").arg(++idx);
      a.type = QStringLiteral("horizon");
      a.displayName = nm;
      QVERIFY(cat->addAsset(a));
    }
    PreviewDocService doc(&importer);
    DataListPanel panel(nullptr, nullptr);
    panel.setDocService(&doc);
    panel.resize(300, 680);
    panel.show();
    panel.refreshAssetTable();
    QCoreApplication::processEvents();

    auto *tree = panel.findChild<QTreeWidget *>(QStringLiteral("dataTree"));
    QVERIFY(tree != nullptr);
    QTreeWidgetItem *seis = nullptr;
    for (int i = 0; i < tree->topLevelItemCount(); ++i)
      if (tree->topLevelItem(i)->text(0).startsWith(QStringLiteral("地震")))
        seis = tree->topLevelItem(i);
    QVERIFY(seis != nullptr);
    QTreeWidgetItem *horRoot = nullptr;
    for (int i = 0; i < seis->childCount(); ++i)
      if (seis->child(i)->text(0).startsWith(QStringLiteral("层位")))
        horRoot = seis->child(i);
    QVERIFY(horRoot != nullptr);
    QCOMPARE(horRoot->text(0), QStringLiteral("层位 (11)"));

    auto findChildByPrefix = [](QTreeWidgetItem *p, const QString &prefix) -> QTreeWidgetItem * {
      for (int i = 0; i < p->childCount(); ++i)
        if (p->child(i)->text(0).startsWith(prefix)) return p->child(i);
      return nullptr;
    };
    QVERIFY(!findChildByPrefix(horRoot, QStringLiteral("一级层位")));
    QVERIFY(!findChildByPrefix(horRoot, QStringLiteral("二级层位")));
    auto *t30 = findChildByPrefix(horRoot, QStringLiteral("T30"));
    auto *t70 = findChildByPrefix(horRoot, QStringLiteral("T70"));
    auto *t72 = findChildByPrefix(horRoot, QStringLiteral("T72"));
    auto *unk = findChildByPrefix(horRoot, QStringLiteral("未匹配一级层段"));
    QVERIFY(t30 && t70 && t72 && unk);
    QCOMPARE(t30->childCount(), 1);
    QCOMPARE(t30->child(0)->text(0), QStringLiteral("(30-32)1"));
    QVERIFY(t30->text(1).contains(QStringLiteral("T30–T32")));
    QCOMPARE(t70->childCount(), 2);
    QCOMPARE(t70->child(0)->text(0), QStringLiteral("(70-72)1"));
    QCOMPARE(t70->child(1)->text(0), QStringLiteral("(70-72)2"));
    QVERIFY(t70->text(1).contains(QStringLiteral("T70–T72")));
    QCOMPARE(t72->childCount(), 1);
    QCOMPARE(unk->childCount(), 1);

    if (const QString capDir = qEnvironmentVariable("PALEO_HORIZON_TREE_CAPTURE_DIR"); !capDir.isEmpty()) {
      QDir().mkpath(capDir);
      seis->setExpanded(true); horRoot->setExpanded(true);
      t30->setExpanded(true); t70->setExpanded(true); t72->setExpanded(true);
      tree->resize(340, 420);
      tree->scrollToItem(horRoot, QAbstractItemView::PositionAtTop);
      QCoreApplication::processEvents();
      tree->grab().save(QDir(capDir).filePath(QStringLiteral("horizon_nested_tree.png")));
    }

    auto *search = panel.findChild<QLineEdit *>(QStringLiteral("assetSearchEdit"));
    QVERIFY(search != nullptr);
    search->setText(QStringLiteral("(70-72)2"));
    QTest::qWait(80);
    QCoreApplication::processEvents();
    QVERIFY(!t70->isHidden());
    QVERIFY(t70->isExpanded());
    QVERIFY(!t70->child(1)->isHidden());
    QVERIFY(t30->isHidden());
  }

  void paleomapEditAndReferenceMenuEntriesExposed() {
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    QgisCanvasController canvas(m_ctx);
    PaleoMainWindow win(&canvas, m_ctx->projectSvc(), m_ctx->layerSvc(),
                        m_ctx->toolSvc(), m_ctx->selection());
    const auto closeProj = qScopeGuard([this] { m_ctx->projectSvc()->closeProject(); });
    attachMinimalWorkflows(win);
    win.resize(1360, 820);
    win.show();
    QVERIFY(m_ctx->projectSvc()->createProject(
        QDir(tmp.path()).filePath(QStringLiteral("split_ref.qgz"))));
    win.showPage(QStringLiteral("compose"));
    QCoreApplication::processEvents();

    auto *shell = win.workbenchShell();
    QVERIFY(shell != nullptr);
    auto *ctxBar = shell->contextToolbar();
    QVERIFY(ctxBar != nullptr);
    shell->selectModule(QStringLiteral("compose"));
    ctxBar->setViewContext(QStringLiteral("compose"), QString(), true);
    ctxBar->setEditState(false, false);
    QCoreApplication::processEvents();

    auto *refBtn = ctxBar->findChild<QToolButton *>(QStringLiteral("workbenchReferenceMenuBtn"));
    QVERIFY2(refBtn != nullptr, "workbenchReferenceMenuBtn must exist");
    QVERIFY(refBtn->isVisible());
    QVERIFY(refBtn->menu() != nullptr);
    QStringList refCmds;
    for (QAction *a : refBtn->menu()->actions())
      if (a && !a->isSeparator())
        refCmds << a->property("paleoCommandId").toString();
    QVERIFY(refCmds.contains(QStringLiteral("compose.overlayLayer")));
    QVERIFY(refCmds.contains(QStringLiteral("compose.references")));
    QVERIFY(refCmds.contains(QStringLiteral("compose.splitMap2D")));
    QVERIFY(refCmds.contains(QStringLiteral("compose.splitReferenceView")));

    // 编辑模式下参考/同屏菜单依然可见，方便边看参考边编辑古地理图。
    ctxBar->setEditState(true, false);
    QCoreApplication::processEvents();
    QVERIFY(refBtn->isVisible());
    ctxBar->setEditState(false, false);

    auto *chainBtn = ctxBar->findChild<QToolButton *>(QStringLiteral("workbenchComposeChainMenuBtn"));
    QVERIFY(chainBtn != nullptr && chainBtn->menu() != nullptr);
    QStringList chainCmds;
    for (QAction *a : chainBtn->menu()->actions())
      if (a && !a->isSeparator())
        chainCmds << a->property("paleoCommandId").toString();
    QVERIFY(chainCmds.contains(QStringLiteral("compose.editPaleomap")));

    // 通过命令触发新建同屏 2D 对比图，验证视图文档已建立。
    auto *docs = win.workspaceDocuments();
    QVERIFY(docs != nullptr);
    const int beforeDocs = docs->count();
    QVERIFY(win.commandDispatcher()->trigger(
        QStringLiteral("compose.splitMap2D"),
        win.commandDispatcher()->currentContext()));
    QCoreApplication::processEvents();
    QCOMPARE(docs->count(), beforeDocs + 1);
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

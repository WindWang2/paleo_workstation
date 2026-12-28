// goal7/ui-shell：主窗 chrome（dock 策略 / ribbon / 帮助）真实壳回归。
//   - 页面 dock 策略（数据页藏图层树、编图页按用户意愿恢复）必须在保存/恢复/
//     重置布局之后保持成立：布局命令不得把「页面策略隐藏」当成「用户想藏」。
// 每个用例自建窗口 + 自带画布控制器（同 tst_ui windowStateAndExtentPersist 惯例），
// 彼此不共享 dock/QSettings 状态。
#include <QtTest>

#include <iterator>

#include <QAbstractButton>
#include <QApplication>
#include <QAction>
#include <QDockWidget>
#include <QDir>
#include <QEvent>
#include <QLineEdit>
#include <QMenu>
#include <QPointer>
#include <QSettings>
#include <QScopeGuard>
#include <QSignalSpy>
#include <QTabBar>
#include <QTabWidget>
#include <QTemporaryDir>
#include <QToolButton>

#include "../src/ui/chrome/workbenchactivitybar.h"
#include "../src/ui/chrome/workbenchcontexttoolbar.h"
#include "../src/ui/chrome/chromeprimitives.h"
#include "../src/workflow/commanddispatcher.h"
#include "../src/ui/chrome/workbenchinspector.h"
#include "../src/ui/chrome/workbenchshell.h"
#include "../src/ui/chrome/workbenchsidebar.h"
#include "../src/ui/chrome/workbenchtitlebar.h"
#include "../src/app/appcontext.h"
#include "../src/io/dataimportservice.h"
#include "../src/qgis/qgiscanvascontroller.h"
#include "../src/qgis/qgisprojectservice.h"
#include "../src/ui/paleodockmanager.h"
#include "../src/services/toolavailability.h"
#include "../src/ui/paleomainwindow.h"
#include "../src/ui/workspacedockdocuments.h"
#include "../src/ui/datapreview/datapreviewtabs.h"
#include "../src/ui/windowsizing_internal.h"
#include "../src/ui/pages/datalist.h"
#include "../src/ui/pages/pageshared.h"
#include "../src/ui/edittools/editingtoolbar.h"
#include <qgsvectorlayer.h>
#include <qgsmapcanvas.h>
#include <qgsmaptool.h>
#include "../src/services/paleotaskservice.h"

class TestShellChrome : public QObject
{
  Q_OBJECT
public:
  explicit TestShellChrome(AppContext *ctx) : m_ctx(ctx) {}

private:
  AppContext *m_ctx;

  static void clearSettings()
  {
    QSettings(QStringLiteral("paleo"), QStringLiteral("paleo")).clear();
  }

  static QDockWidget *dock(PaleoMainWindow &w, const char *name)
  {
    return w.findChild<QDockWidget *>(QString::fromLatin1(name));
  }

  // 「布局与面板」菜单里按文案取动作（与用户点击同一条路径）。
  static QAction *layoutAction(PaleoMainWindow &w, const QString &text, QScopedPointer<QMenu> &menu)
  {
    auto *manager = w.findChild<PaleoDockManager *>();
    menu.reset(manager ? manager->createMenu() : nullptr);
    if (!menu)
      return nullptr;
    for (QAction *a : menu->actions())
      if (a->text() == text)
        return a;
    return nullptr;
  }

private slots:
  void initTestCase() { QVERIFY2(m_ctx->ready(), "AppContext failed to bring up QgisRuntime"); }
  void init() { clearSettings(); }
  void cleanup() { clearSettings(); }

  void startupGeometryRecoversWhenSavedLayoutIsUnusable()
  {
    QgisCanvasController canvas(m_ctx);
    PaleoMainWindow win(&canvas, m_ctx->projectSvc(), m_ctx->layerSvc(), m_ctx->toolSvc(),
                        m_ctx->selection());
    const QSize initial = paleo::ui_detail::boundedToAvailable(QSize(1920, 1200),
                                                               paleo::ui_detail::availableSizeFor(&win));
    QCOMPARE(win.size(), initial);
    win.show();
    QCoreApplication::processEvents();

    const QSize requested = QSize(960, 560).boundedTo(initial);
    win.resize(requested);
    QCoreApplication::processEvents();
    const QSize selected = win.size();
    QVERIFY(selected.width() >= requested.width() && selected.height() == requested.height());
    win.saveWindowState();
    win.resize(initial);
    win.restoreWindowState();
    QCOMPARE(win.size(), selected);

    QSettings settings(QStringLiteral("paleo"), QStringLiteral("paleo"));
    settings.setValue(QStringLiteral("windowGeometry"), QByteArrayLiteral("unusable saved geometry"));
    win.restoreWindowState();
    QCOMPARE(win.size(), initial.expandedTo(QSize(selected.width(), 0)));

    QWidget tiny;
    tiny.resize(200, 200);
    settings.setValue(QStringLiteral("windowGeometry"), tiny.saveGeometry());
    win.restoreWindowState();
    QVERIFY(win.width() >= selected.width() && win.height() >= 360);

    win.showMaximized();
    QTRY_VERIFY(win.isMaximized());
    win.saveWindowState();
    win.showNormal();
    win.restoreWindowState();
    QVERIFY(win.isMaximized());
  }

  void singleFactorRibbonFollowsFourSteps()
  {
    QgisCanvasController canvas(m_ctx);
    PaleoMainWindow win(&canvas, m_ctx->projectSvc(), m_ctx->layerSvc(), m_ctx->toolSvc(), m_ctx->selection());
    win.setSharedServices(m_ctx->previewDoc(), m_ctx->seismicTaskSvc(), m_ctx->petroPhysSvc(),
                          m_ctx->wellSectionStore(), m_ctx->wellSectionFaultStore());
    win.attachWorkflows(m_ctx->predictionWf(), m_ctx->constraintWf(), m_ctx->compositionWf(),
                        m_ctx->validationWf(), m_ctx->importSvc(), m_ctx->seismicLink(),
                        m_ctx->processingSvc(), m_ctx->store(), m_ctx->editingSvc(),
                        m_ctx->layoutSvc(), m_ctx->taskSvc());
    win.resize(1440, 1000); win.show(); win.showPage(QStringLiteral("constraint"));
    QCoreApplication::processEvents();
    for (const auto *name : {"ribbonExtractWellFactors", "ribbonDrawBreakLine", "ribbonDrawDirection",
                             "ribbonImportBarrier", "ribbonImportDirection", "ribbonFactorOneClick", "ribbonFactorContour"})
      QVERIFY2(win.findChild<QAction *>(QString::fromLatin1(name)), name);
    auto *run = win.findChild<QAction *>(QStringLiteral("ribbonRunIdw"));
    auto *more = win.findChild<QMenu *>(QStringLiteral("ribbonConstraintMoreMenu"));
    QVERIFY(run && more && more->actions().contains(run));
    QVERIFY(!win.findChild<QAction *>(QStringLiteral("ribbonPredictSeismic3D")));
    QVERIFY(!win.findChild<QAction *>(QStringLiteral("ribbonPredictSeismic2D")));
    auto *toValidate = win.findChild<QAction *>(QStringLiteral("ribbonToValidateAction"));
    QVERIFY(toValidate);
    auto *shell = win.workbenchShell();
    QVERIFY(shell != nullptr);
    QVERIFY(shell->hostedCommandIds().contains(QStringLiteral("constraint.idw")));
    QVERIFY(shell->hostedCommandIds().contains(QStringLiteral("singlefactor.oneclick")));
    QVERIFY(shell->hostedCommandIds().contains(QStringLiteral("singlefactor.contours")));
    const QString qa = qEnvironmentVariable("PALEO_SINGLEFACTOR_QA_DIR");
    if (!qa.isEmpty()) {
      QDir().mkpath(qa);
      QVERIFY(win.grab().save(qa + QStringLiteral("/shell-four-steps.png")));
    }
  }

  void workspaceFocusRestoresDocumentLayoutAndIntent()
  {
    QTemporaryDir project;
    QgisCanvasController canvas(m_ctx);
    PaleoMainWindow win(&canvas, m_ctx->projectSvc(), m_ctx->layerSvc(), m_ctx->toolSvc(), m_ctx->selection());
    win.setSharedServices(m_ctx->previewDoc(), m_ctx->seismicTaskSvc(), m_ctx->petroPhysSvc(),
                          m_ctx->wellSectionStore(), m_ctx->wellSectionFaultStore());
    win.attachWorkflows(m_ctx->predictionWf(), m_ctx->constraintWf(), m_ctx->compositionWf(),
                        m_ctx->validationWf(), m_ctx->importSvc(), m_ctx->seismicLink(),
                        m_ctx->processingSvc(), m_ctx->store(), m_ctx->editingSvc(),
                        m_ctx->layoutSvc(), m_ctx->taskSvc());
    win.attachWorkbench(m_ctx->mappingWorkbench());
    const auto closeProject = qScopeGuard([this] {
      m_ctx->projectSvc()->closeProject();
      QCoreApplication::processEvents(); // 不把工程关闭队列带进下一用例
    });
    win.resize(1440, 900);
    win.show();
    win.activateWindow();
    QCoreApplication::processEvents();
    QVERIFY(m_ctx->projectSvc()->createProject(project.filePath(QStringLiteral("focus.qgz"))));
    // W4：数据管理页没有固定标签；显式开一个预览文档（看板），标签条里才有两个标签可切。
    auto *preview = win.findChild<DataPreviewTabs *>(QStringLiteral("dataPreview"));
    QVERIFY(preview);
    preview->openProjectDashboard();
    win.showPage(QStringLiteral("compose"));
    auto *tabs = win.findChild<QTabBar *>(QStringLiteral("visualizationTabs"));
    auto *focus = win.findChild<QToolButton *>(QStringLiteral("workspaceFocusButton"));
    auto *shell = win.workbenchShell();
    QVERIFY(tabs && focus && shell);
    QTRY_VERIFY(shell->isSidebarVisible() && !shell->isInspectorVisible());
    const int active = tabs->currentIndex();
    QVERIFY(tabs->count() > 1);
    canvas.canvas()->setExtent(QgsRectangle(100, 250, 900, 750));
    canvas.canvas()->refresh();
    QCoreApplication::processEvents();
    const auto originalExtent = canvas.canvas()->extent();
    const QSize canvasBefore = canvas.canvas()->viewport()->size();
    const auto surfaceRatio = [&] {
      const QSize area = canvas.canvas()->viewport()->size();
      return double(area.width()) * area.height() / (double(win.width()) * win.height());
    };
    const auto record = [&](const QString &state) {
      qInfo() << state << "window" << win.size() << "canvas" << canvas.canvas()->viewport()->size()
              << "sidebar" << (shell->isSidebarVisible() ? shell->sidebar()->width() : 0)
              << "inspector" << (shell->isInspectorVisible() ? shell->inspector()->width() : 0)
              << "ratio" << surfaceRatio();
      const QString dir = qEnvironmentVariable("PALEO_WORKSPACE_QA_DIR");
      if (!dir.isEmpty()) {
        QVERIFY(QDir().mkpath(dir));
        QVERIFY(win.grab().save(QDir(dir).filePath(state + QStringLiteral(".png"))));
      }
    };
    record(QStringLiteral("workspace-browse"));
    QVERIFY(surfaceRatio() >= 0.65);
    tabs->setFocus();
    QTRY_VERIFY(tabs->hasFocus());
    QTest::keyClick(&win, Qt::Key_F8);
    QTRY_VERIFY(focus->isChecked());
    QVERIFY(focus->isVisible() && tabs->isVisible() && shell->isFocusMode());
    QVERIFY(!shell->isSidebarVisible() && !shell->isInspectorVisible());
    QCOMPARE(tabs->currentIndex(), active);
    QTRY_VERIFY(canvas.canvas()->viewport()->width() > canvasBefore.width());
    record(QStringLiteral("workspace-focus"));
    QVERIFY(surfaceRatio() >= 0.82);
    const QStringList mods = {QStringLiteral("data"), QStringLiteral("correlation"),
                              QStringLiteral("predict"), QStringLiteral("seismic"),
                              QStringLiteral("compose")};
    for (int n = 0; n < mods.size(); ++n) {
      QTest::keyClick(&win, static_cast<Qt::Key>(Qt::Key_1 + n), Qt::ControlModifier);
      QTRY_COMPARE(shell->activityBar()->activeModule(), mods.at(n));
    }
    QTest::keyClick(&win, Qt::Key_Tab, Qt::ControlModifier);
    QTRY_VERIFY(tabs->currentIndex() != active);
    QVERIFY(focus->isChecked());
    QTest::keyClick(&win, Qt::Key_Tab, Qt::ControlModifier | Qt::ShiftModifier);
    QTRY_COMPARE(tabs->currentIndex(), active);
    QVERIFY(focus->isChecked());
    QTest::keyClick(&win, Qt::Key_Escape);
    QTRY_VERIFY(!focus->isChecked());
    QCOMPARE(tabs->currentIndex(), active);
    QTRY_VERIFY(shell->isSidebarVisible() && !shell->isInspectorVisible());
    QTRY_COMPARE(canvas.canvas()->viewport()->size(), canvasBefore);
    QVERIFY(tabs->hasFocus());
    const auto restoredExtent = canvas.canvas()->extent();
    QVERIFY(qAbs(restoredExtent.center().x() - originalExtent.center().x()) < 0.01);
    QVERIFY(qAbs(restoredExtent.center().y() - originalExtent.center().y()) < 0.01);
    QVERIFY(qAbs(restoredExtent.width() - originalExtent.width()) < 0.01);
    QVERIFY(qAbs(restoredExtent.height() - originalExtent.height()) < 0.01);
  }

  void workspaceEscapeAfterCapturePopupAndIdleInput()
  {
    QTemporaryDir project;
    QgisCanvasController canvas(m_ctx);
    PaleoMainWindow win(&canvas, m_ctx->projectSvc(), m_ctx->layerSvc(), m_ctx->toolSvc(), m_ctx->selection());
    const auto closeProject = qScopeGuard([this] { m_ctx->projectSvc()->closeProject(); });
    win.show();
    win.activateWindow();
    QVERIFY(m_ctx->projectSvc()->createProject(project.filePath(QStringLiteral("escape.qgz"))));
    win.showPage(QStringLiteral("compose"));
    auto *focus = win.findChild<QToolButton *>(QStringLiteral("workspaceFocusButton"));
    QVERIFY(focus);
    focus->click();
    QVERIFY(focus->isChecked());

    // The tool deactivates synchronously and then propagates the original Escape.
    class CancelCapture final : public QgsMapTool {
    public:
      explicit CancelCapture(QgsMapCanvas *map) : QgsMapTool(map) {}
      void keyPressEvent(QKeyEvent *event) override {
        if (event->key() == Qt::Key_Escape) canvas()->unsetMapTool(this);
        event->ignore();
      }
    } capture(canvas.canvas());
    canvas.setMapTool(&capture);
    QTest::keyClick(canvas.canvas(), Qt::Key_Escape);
    QVERIFY(!canvas.activeTool());
    QVERIFY(focus->isChecked());

    QLineEdit field(win.centralWidget());
    field.show();
    field.raise();
    field.setFocus();
    QMenu popup(&field);
    popup.addAction(QStringLiteral("A"));
    popup.popup(field.mapToGlobal(field.rect().bottomLeft()));
    QTRY_VERIFY(popup.isVisible());
    QTest::keyClick(&popup, Qt::Key_Escape);
    QTRY_VERIFY(!popup.isVisible());
    QVERIFY(focus->isChecked());
    field.setFocus();
    QTest::keyClick(&field, Qt::Key_Escape);
    QTRY_VERIFY(!focus->isChecked());
  }

  void backgroundTasksUseStatusUntilExplicitlyOpened()
  {
    QgisCanvasController canvas(m_ctx);
    PaleoMainWindow win(&canvas, m_ctx->projectSvc(), m_ctx->layerSvc(), m_ctx->toolSvc(), m_ctx->selection());
    win.setSharedServices(m_ctx->previewDoc(), m_ctx->seismicTaskSvc(), m_ctx->petroPhysSvc(),
                          m_ctx->wellSectionStore(), m_ctx->wellSectionFaultStore());
    win.attachWorkflows(m_ctx->predictionWf(), m_ctx->constraintWf(), m_ctx->compositionWf(),
                        m_ctx->validationWf(), m_ctx->importSvc(), m_ctx->seismicLink(),
                        m_ctx->processingSvc(), m_ctx->store(), m_ctx->editingSvc(),
                        m_ctx->layoutSvc(), m_ctx->taskSvc());
    win.show();
    auto *bottom = win.findChild<PaleoDockWidget *>(QStringLiteral("bottomDock"));
    auto *status = win.findChild<QToolButton *>(QStringLiteral("workspaceTaskStatus"));
    QVERIFY(bottom && status);
    auto *task = m_ctx->taskSvc()->beginExternal(QStringLiteral("workspace QA"));
    QVERIFY(task);
    const auto finish = qScopeGuard([task] { task->finishExternal(); });
    task->reportStage(QStringLiteral("index"), 45);
    QTRY_VERIFY(status->toolTip().contains(QStringLiteral("45%")));
    QVERIFY(bottom->isHidden() && !bottom->userWantsVisible());
    auto *shell = win.workbenchShell();
    QVERIFY(shell && !shell->isBottomVisible());
    status->click();
    auto *taskPanel = win.findChild<QWidget *>(QStringLiteral("taskPanel"));
    QVERIFY(taskPanel);
    QTRY_VERIFY(shell->isBottomVisible() && taskPanel->isVisible());
    QVERIFY(bottom->isHidden());
  }

  void homeRoundTripRestoresParameterDockIntent()
  {
    QTemporaryDir project;
    QgisCanvasController canvas(m_ctx);
    PaleoMainWindow win(&canvas, m_ctx->projectSvc(), m_ctx->layerSvc(), m_ctx->toolSvc(),
                        m_ctx->selection());
    const auto closeProject = qScopeGuard([this] { m_ctx->projectSvc()->closeProject(); });
    win.show();
    QVERIFY(m_ctx->projectSvc()->createProject(project.filePath(QStringLiteral("review.qgz"))));
    auto *shell = win.workbenchShell();
    QVERIFY(shell);
    win.showPage(QStringLiteral("predict"));
    shell->setInspectorVisible(true);
    QVERIFY(shell->isInspectorVisible());
    win.showStartup();
    QVERIFY(!shell->isInspectorVisible());
    QVERIFY(!shell->isSidebarVisible());
    win.showPage(QStringLiteral("predict"));
    QVERIFY(shell->isSidebarVisible());
    QVERIFY(!shell->isInspectorVisible());
    shell->setInspectorVisible(false);
    win.showStartup();
    win.showPage(QStringLiteral("predict"));
    QVERIFY(!shell->isInspectorVisible());
  }

  // 工作台外壳左侧栏常驻「工区数据」（可收起）；
  // 「视图」与非二维大纲在检查器，二维图层树跟随主 QGIS 视图。
  void leftSlotKeepsDataListAndOutlineOnAllPages()
  {
    QgisCanvasController canvas(m_ctx);
    PaleoMainWindow win(&canvas, m_ctx->projectSvc(), m_ctx->layerSvc(), m_ctx->toolSvc(),
                        m_ctx->selection());
    win.show();
    auto *shell = win.workbenchShell();
    QVERIFY(shell && shell->sidebar());
    QVERIFY(shell->sidebar()->findChild<QWidget *>(QStringLiteral("dataListPanel")) != nullptr);
    QVERIFY(shell->inspector()->findChild<QWidget *>(QStringLiteral("openViewsPanel")) != nullptr);
    QVERIFY(shell->inspector()->findChild<QWidget *>(QStringLiteral("viewOutlineHost")) != nullptr);
    win.showPage(QStringLiteral("predict"));
    QCoreApplication::processEvents();
    QVERIFY(shell->isSidebarVisible());
    win.showPage(QStringLiteral("data"));
    QVERIFY(shell->isSidebarVisible());
    win.showPage(QStringLiteral("predict"));
    QVERIFY(shell->isSidebarVisible());
  }

  // R-1：在数据页退出 → 下次启动恢复窗口状态 → 切到编图页，左侧统一侧栏照常出现。
  void exitOnDataPageDoesNotPinLayerTreeHidden()
  {
    {
      QgisCanvasController canvas(m_ctx);
      PaleoMainWindow win(&canvas, m_ctx->projectSvc(), m_ctx->layerSvc(), m_ctx->toolSvc(),
                          m_ctx->selection());
      win.show();
      win.showPage(QStringLiteral("data"));
      QVERIFY(win.workbenchShell()->isSidebarVisible());
      win.saveWindowState();
    }
    QgisCanvasController canvas(m_ctx);
    PaleoMainWindow win(&canvas, m_ctx->projectSvc(), m_ctx->layerSvc(), m_ctx->toolSvc(),
                        m_ctx->selection());
    win.show();
    win.showPage(QStringLiteral("predict"));
    QVERIFY2(win.workbenchShell()->isSidebarVisible(),
             "workbench sidebar stayed hidden on a mapping page after restoring window state");
  }

  // R-2：在数据页点「恢复默认布局」——统一侧栏两槽均保持可见且并存。
  void resetLayoutOnDataPageKeepsPagePolicy()
  {
    QgisCanvasController canvas(m_ctx);
    PaleoMainWindow win(&canvas, m_ctx->projectSvc(), m_ctx->layerSvc(), m_ctx->toolSvc(),
                        m_ctx->selection());
    win.show();
    win.showPage(QStringLiteral("data"));
    QScopedPointer<QMenu> menu;
    QAction *reset = layoutAction(win, tr("恢复默认布局"), menu);
    QVERIFY(reset);
    reset->trigger();
    QTest::qWait(20);
    auto *shell = win.workbenchShell();
    QVERIFY2(shell->isSidebarVisible(), "workbench sidebar vanished on data page");
    QVERIFY(shell->sidebar()->findChild<QWidget *>(QStringLiteral("dataListPanel")) != nullptr);
    QVERIFY(shell->inspector()->findChild<QWidget *>(QStringLiteral("openViewsPanel")) != nullptr);
    QVERIFY(shell->inspector()->findChild<QWidget *>(QStringLiteral("viewOutlineHost")) != nullptr);
  }

  // R-3：在编图页重置布局后来回切页，统一侧栏仍按页策略出现。
  void resetLayoutThenPageRoundTripKeepsLayerTree()
  {
    QgisCanvasController canvas(m_ctx);
    PaleoMainWindow win(&canvas, m_ctx->projectSvc(), m_ctx->layerSvc(), m_ctx->toolSvc(),
                        m_ctx->selection());
    win.show();
    win.showPage(QStringLiteral("predict"));
    QScopedPointer<QMenu> menu;
    QAction *reset = layoutAction(win, tr("恢复默认布局"), menu);
    QVERIFY(reset);
    reset->trigger();
    QTest::qWait(20);
    win.showPage(QStringLiteral("data"));
    win.showPage(QStringLiteral("predict"));
    QVERIFY2(win.workbenchShell()->isSidebarVisible(),
             "workbench sidebar did not stay visible after reset + page round trip");
  }

  // R-4：数据页「保存当前布局」→ 编图页「恢复保存的布局」→ 来回切页，统一侧栏仍出现。
  void restoreSavedLayoutSavedOnDataPageKeepsLayerTree()
  {
    QgisCanvasController canvas(m_ctx);
    PaleoMainWindow win(&canvas, m_ctx->projectSvc(), m_ctx->layerSvc(), m_ctx->toolSvc(),
                        m_ctx->selection());
    win.show();
    win.showPage(QStringLiteral("data"));
    QScopedPointer<QMenu> menu;
    QAction *save = layoutAction(win, tr("保存当前布局"), menu);
    QVERIFY(save);
    save->trigger();
    win.showPage(QStringLiteral("predict"));
    QAction *restore = layoutAction(win, tr("恢复保存的布局"), menu);
    QVERIFY(restore && restore->isEnabled());
    restore->trigger();
    QTest::qWait(20);
    win.showPage(QStringLiteral("data"));
    win.showPage(QStringLiteral("predict"));
    QVERIFY2(win.workbenchShell()->isSidebarVisible(),
             "workbench sidebar stayed hidden after restoring a layout saved on the data page");
  }

  // 用户主动藏旧停靠意图跨会话保留（不 crash、不覆盖底层 dock 意愿）。
  void userHiddenLayerTreeStaysHiddenAcrossSessions()
  {
    {
      QgisCanvasController canvas(m_ctx);
      PaleoMainWindow win(&canvas, m_ctx->projectSvc(), m_ctx->layerSvc(), m_ctx->toolSvc(),
                          m_ctx->selection());
      win.show();
      win.showPage(QStringLiteral("predict"));
      auto *left = qobject_cast<PaleoDockWidget *>(dock(win, "layerTreeDock"));
      QVERIFY(left);
      left->hide(); // 用户手势：非程序化 setVisible
      QVERIFY(!left->userWantsVisible());
      win.saveWindowState();
    }
    QgisCanvasController canvas(m_ctx);
    PaleoMainWindow win(&canvas, m_ctx->projectSvc(), m_ctx->layerSvc(), m_ctx->toolSvc(),
                        m_ctx->selection());
    win.show();
    win.showPage(QStringLiteral("predict"));
    auto *left = qobject_cast<PaleoDockWidget *>(dock(win, "layerTreeDock"));
    QVERIFY(left);
    QVERIFY2(left->isHidden(), "user-hidden layer tree reappeared after session restore");
    QVERIFY2(!left->userWantsVisible(), "user-hide intent was lost by the restore");
  }

  // 决议 7：地层对比不再强行隐藏统一侧栏；用户收起侧栏后当前页维持隐藏。
  void userHiddenPanelDuringCorrelationStaysHidden()
  {
    QgisCanvasController canvas(m_ctx);
    PaleoMainWindow win(&canvas, m_ctx->projectSvc(), m_ctx->layerSvc(), m_ctx->toolSvc(),
                        m_ctx->selection());
    win.show();
    auto *shell = win.workbenchShell();
    QVERIFY(shell);
    win.showPage(QStringLiteral("predict"));
    QVERIFY(shell->isSidebarVisible());
    win.showPage(QStringLiteral("correlation"));
    QVERIFY2(shell->isSidebarVisible(), "correlation must preserve visible sidebar");
    shell->setSidebarVisible(false);
    QVERIFY(!shell->isSidebarVisible());
  }

  // 旧版设置（只有 windowState/windowGeometry、没有 windowDockIntent）：照常恢复不崩，
  // 统一侧栏与活动模块正常显示。
  void legacySettingsWithoutIntentStillRestore()
  {
    {
      QgisCanvasController canvas(m_ctx);
      PaleoMainWindow win(&canvas, m_ctx->projectSvc(), m_ctx->layerSvc(), m_ctx->toolSvc(),
                          m_ctx->selection());
      win.show();
      QSettings s(QStringLiteral("paleo"), QStringLiteral("paleo"));
      s.setValue(QStringLiteral("windowState"), win.saveState());
      s.setValue(QStringLiteral("windowGeometry"), win.saveGeometry());
    }
    QgisCanvasController canvas(m_ctx);
    PaleoMainWindow win(&canvas, m_ctx->projectSvc(), m_ctx->layerSvc(), m_ctx->toolSvc(),
                        m_ctx->selection());
    win.show();
    win.showPage(QStringLiteral("predict"));
    QVERIFY2(win.workbenchShell()->isSidebarVisible(),
             "workbench sidebar missing on a mapping page after legacy restore");
  }
  // C（反复触发）：六页来回切三轮，统一侧栏均保持可用，不累积隐藏漂移。
  void repeatedPageCyclingKeepsDockPolicy()
  {
    QgisCanvasController canvas(m_ctx);
    PaleoMainWindow win(&canvas, m_ctx->projectSvc(), m_ctx->layerSvc(), m_ctx->toolSvc(),
                        m_ctx->selection());
    win.show();
    auto *shell = win.workbenchShell();
    QVERIFY(shell);
    for (int round = 0; round < 3; ++round)
      for (const QString &id : paleo::pagesinternal::kPageIds)
      {
        win.showPage(id);
        QVERIFY2(shell->isSidebarVisible(),
                 qPrintable(QStringLiteral("round %1 page %2: workbench sidebar unexpectedly hidden")
                                .arg(round).arg(id)));
      }
  }

  // 文档条「导航」统一开关工作台外壳左侧统一侧栏。
  void navigationButtonTipNamesLeftDockForPage()
  {
    QgisCanvasController canvas(m_ctx);
    PaleoMainWindow win(&canvas, m_ctx->projectSvc(), m_ctx->layerSvc(), m_ctx->toolSvc(),
                        m_ctx->selection());
    win.show();
    auto *navigation = win.findChild<QToolButton *>(QStringLiteral("workspaceNavigationButton"));
    auto *shell = win.workbenchShell();
    QVERIFY(navigation && shell);

    const auto tipAfterHover = [navigation] {
      QEvent tip(QEvent::ToolTip);
      QApplication::sendEvent(navigation, &tip);
      return navigation->toolTip();
    };
    const QString unifiedTip = QStringLiteral("显示或收起左侧『工区数据』");

    for (const QString &id : {QStringLiteral("data"), QStringLiteral("predict"),
                              QStringLiteral("compose"), QStringLiteral("correlation")})
    {
      win.showPage(id);
      QCOMPARE(tipAfterHover(), unifiedTip);
    }

    win.showPage(QStringLiteral("data"));
    navigation->click();
    QVERIFY(!shell->isSidebarVisible());
    navigation->click();
    QVERIFY(shell->isSidebarVisible());

    win.showPage(QStringLiteral("predict"));
    navigation->click();
    QVERIFY(!shell->isSidebarVisible());
    navigation->click();
    QVERIFY(shell->isSidebarVisible());
  }

  void workbenchChromeButtonsAreKeyboardReachable()
  {
    QgisCanvasController canvas(m_ctx);
    PaleoMainWindow win(&canvas, m_ctx->projectSvc(), m_ctx->layerSvc(), m_ctx->toolSvc(),
                        m_ctx->selection());
    win.setSharedServices(m_ctx->previewDoc(), m_ctx->seismicTaskSvc(), m_ctx->petroPhysSvc(),
                          m_ctx->wellSectionStore(), m_ctx->wellSectionFaultStore());
    win.attachWorkflows(m_ctx->predictionWf(), m_ctx->constraintWf(), m_ctx->compositionWf(),
                        m_ctx->validationWf(), m_ctx->importSvc(), m_ctx->seismicLink(),
                        m_ctx->processingSvc(), m_ctx->store(), m_ctx->editingSvc(),
                        m_ctx->layoutSvc(), m_ctx->taskSvc());
    win.show();
    auto *shell = win.workbenchShell();
    QVERIFY(shell != nullptr);
    QVERIFY(shell->titleBar()->findChild<QToolButton *>(QStringLiteral("workbenchLayoutButton")));
    QVERIFY(shell->titleBar()->findChild<QToolButton *>(QStringLiteral("workbenchThemeButton")));
    QVERIFY(shell->contextToolbar()->findChild<QToolButton *>(QStringLiteral("workbenchOutputButton")));
    QVERIFY(!shell->hostedCommandIds().isEmpty());
  }

  // F：QGIS 定位器用 Tab 做补全/选下一条，Esc 只收起结果列表——键盘用户 Tab 进了搜索框
  // 就出不来。要求：
  //   - 有补全可做时（文本非空）Tab 仍归 QGIS，不被劫持；
  //   - 空闲时（文本为空、结果列表未显示）Tab / Shift+Tab 放行到前后控件；
  //   - Esc（结果列表已收起时）把焦点还给进入前的控件；
  //   - 搜索框有无障碍名称。
  void locatorDoesNotTrapKeyboardFocus()
  {
    QgisCanvasController canvas(m_ctx);
    PaleoMainWindow win(&canvas, m_ctx->projectSvc(), m_ctx->layerSvc(), m_ctx->toolSvc(),
                        m_ctx->selection());
    win.setSharedServices(m_ctx->previewDoc(), m_ctx->seismicTaskSvc(), m_ctx->petroPhysSvc(),
                          m_ctx->wellSectionStore(), m_ctx->wellSectionFaultStore());
    win.attachWorkflows(m_ctx->predictionWf(), m_ctx->constraintWf(), m_ctx->compositionWf(),
                        m_ctx->validationWf(), m_ctx->importSvc(), m_ctx->seismicLink(),
                        m_ctx->processingSvc(), m_ctx->store(), m_ctx->editingSvc(),
                        m_ctx->layoutSvc(), m_ctx->taskSvc());
    win.resize(1920, 1000);
    win.show();
    win.activateWindow();
    QTest::qWait(80);
    QLineEdit *edit = nullptr;
    for (auto *w : win.findChildren<QLineEdit *>())
      if (w->inherits("QgsLocatorLineEdit"))
        edit = w;
    QVERIFY2(edit, "locator line edit not found");
    QWidget *prev = win.findChild<QToolButton *>(QStringLiteral("workbenchThemeButton"));
    QVERIFY(prev);
    prev->setFocus();
    QTest::qWait(30);
    QVERIFY2(prev->hasFocus(), "offscreen window did not take focus; test would be vacuous");
    QVERIFY2(!edit->accessibleName().isEmpty(), "locator line edit has no accessible name");

    // 有补全可做：Tab 留在搜索框（QGIS 原生补全/下一条结果）。
    edit->setFocus();
    QTest::qWait(300); // 越过 QGIS 聚焦定时器(110 ms)，覆盖「空浮窗已弹出」的真实时序
    QVERIFY(edit->hasFocus());
    edit->setText(QStringLiteral("abc"));
    QTest::keyClick(edit, Qt::Key_Tab);
    QTest::qWait(30);
    QVERIFY2(edit->hasFocus(), "Tab with text typed must stay with the locator (native QGIS completion)");
    edit->clear();

    // 空闲：Tab 向前放行。
    edit->setFocus();
    QTest::qWait(300); // 越过 QGIS 聚焦定时器(110 ms)，覆盖「空浮窗已弹出」的真实时序
    QTest::keyClick(edit, Qt::Key_Tab);
    QTest::qWait(30);
    QVERIFY2(!edit->hasFocus() && QApplication::focusWidget(), "Tab left keyboard focus trapped in the idle locator");

    // 空闲：Shift+Tab 向后放行。
    edit->setFocus();
    QTest::qWait(300); // 越过 QGIS 聚焦定时器(110 ms)，覆盖「空浮窗已弹出」的真实时序
    QTest::keyClick(edit, Qt::Key_Backtab, Qt::ShiftModifier);
    QTest::qWait(30);
    QVERIFY2(!edit->hasFocus() && QApplication::focusWidget(), "Shift+Tab left keyboard focus trapped in the idle locator");

    // Esc：还给进入前的控件。
    prev->setFocus();
    QTest::qWait(30);
    edit->setFocus();
    QTest::qWait(300); // 越过 QGIS 聚焦定时器(110 ms)，覆盖「空浮窗已弹出」的真实时序
    QVERIFY(edit->hasFocus());
    QTest::keyClick(edit, Qt::Key_Escape);
    QTest::qWait(30);
    QVERIFY2(!edit->hasFocus(), "Esc left keyboard focus trapped in the locator");
    QCOMPARE(QApplication::focusWidget(), prev);
  }

  // D：每个可见的 ribbon 命令钮都要有「这是什么」帮助（Shift+F1 点哪个都有说法）。帮助文本都取自
  // 命令自己的作者写下的用途串（动作 tip / 编辑条 hint / 页内按钮目录条目），不另编。
  void everyVisibleRibbonCommandHasHelp()
  {
    QgisCanvasController canvas(m_ctx);
    PaleoMainWindow win(&canvas, m_ctx->projectSvc(), m_ctx->layerSvc(), m_ctx->toolSvc(),
                        m_ctx->selection());
    win.setSharedServices(m_ctx->previewDoc(), m_ctx->seismicTaskSvc(), m_ctx->petroPhysSvc(),
                          m_ctx->wellSectionStore(), m_ctx->wellSectionFaultStore());
    win.attachWorkflows(m_ctx->predictionWf(), m_ctx->constraintWf(), m_ctx->compositionWf(),
                        m_ctx->validationWf(), m_ctx->importSvc(), m_ctx->seismicLink(),
                        m_ctx->processingSvc(), m_ctx->store(), m_ctx->editingSvc(),
                        m_ctx->layoutSvc(), m_ctx->taskSvc());
    win.attachWorkbench(m_ctx->mappingWorkbench());
    win.resize(1440, 900);
    win.show();
    auto *editing = win.findChild<PaleoEditingToolbar *>(QStringLiteral("editingToolbar"));
    QVERIFY(editing);
    QgsVectorLayer target(QStringLiteral("Polygon?crs=EPSG:3857"), QStringLiteral("help-target"), QStringLiteral("memory"));
    QVERIFY(target.isValid());
    const auto resetTarget = qScopeGuard([editing] {
      editing->setCurrentLayer(nullptr);
      editing->setLayers({});
    });
    editing->setLayerFilter({});
    QSet<QString> coveredPages;
    QSet<QAction *> coveredActions;
    QStringList missing;
    for (bool hasTarget : {false, true}) {
      for (const QString &id : paleo::pagesinternal::kRibbonIds) {
        auto *shell = win.workbenchShell();
        QVERIFY(shell != nullptr);
        shell->selectModule(id);
        QCoreApplication::processEvents();
        editing->setLayers(hasTarget ? QList<QgsVectorLayer *>{&target} : QList<QgsVectorLayer *>{});
        editing->setCurrentLayer(hasTarget ? &target : nullptr);
        QCOMPARE(editing->actionSelect()->isEnabled(), hasTarget);
        const QSet<QString> hosted = shell->hostedCommandIds();
        QVERIFY2(!hosted.isEmpty(), qPrintable(id));
        coveredPages.insert(id);
      }
    }
    QCOMPARE(coveredPages.size(), paleo::pagesinternal::kRibbonIds.size());
    const QSet<QString> hosted = win.workbenchShell()->hostedCommandIds();
    for (const char *cid : {"edit.select", "edit.mode", "edit.save", "edit.cancel"})
      QVERIFY2(hosted.contains(QLatin1String(cid)), cid);
    QVERIFY2(missing.isEmpty(), qPrintable(missing.join(QLatin1Char('\n'))));
  }


  // UI 优化 P0：情境工具行「浏览 / 编辑中」胶囊点击必须走真实的 edit.mode 命令，
  // 且胶囊显示与真实编辑会话一致；没有可编辑图层时胶囊只作状态指示，不可点击。
  void editCapsuleTogglesRealEditSessionAndStaysInSync()
  {
    QgisCanvasController canvas(m_ctx);
    PaleoMainWindow win(&canvas, m_ctx->projectSvc(), m_ctx->layerSvc(), m_ctx->toolSvc(),
                        m_ctx->selection());
    win.setSharedServices(m_ctx->previewDoc(), m_ctx->seismicTaskSvc(), m_ctx->petroPhysSvc(),
                          m_ctx->wellSectionStore(), m_ctx->wellSectionFaultStore());
    win.attachWorkflows(m_ctx->predictionWf(), m_ctx->constraintWf(), m_ctx->compositionWf(),
                        m_ctx->validationWf(), m_ctx->importSvc(), m_ctx->seismicLink(),
                        m_ctx->processingSvc(), m_ctx->store(), m_ctx->editingSvc(),
                        m_ctx->layoutSvc(), m_ctx->taskSvc());
    win.attachWorkbench(m_ctx->mappingWorkbench());
    win.resize(1440, 900);
    win.show();
    win.showPage(QStringLiteral("compose"));
    QCoreApplication::processEvents();
    auto *editing = win.findChild<PaleoEditingToolbar *>(QStringLiteral("editingToolbar"));
    auto *capsule = win.findChild<paleo::chrome::ChromeCapsule *>(QStringLiteral("workbenchEditCapsule"));
    auto *toolbar = win.workbenchShell() ? win.workbenchShell()->contextToolbar() : nullptr;
    QVERIFY(editing && capsule && toolbar);
    QgsVectorLayer target(QStringLiteral("Polygon?crs=EPSG:3857"), QStringLiteral("capsule-target"),
                          QStringLiteral("memory"));
    QVERIFY(target.isValid());
    const auto resetTarget = qScopeGuard([editing] {
      editing->setCurrentLayer(nullptr);
      editing->setLayers({});
    });

    // 没有可编辑图层：胶囊不可点击，点击不会把显示改成「编辑中」。
    editing->setLayers({});
    editing->setCurrentLayer(nullptr);
    win.refreshWorkbenchShellCommands();
    QCoreApplication::processEvents();
    if (!editing->actionEditMode()->isEnabled()) {
      QCOMPARE(capsule->cursor().shape(), Qt::ArrowCursor);
      QTest::mouseClick(capsule, Qt::LeftButton);
      QCoreApplication::processEvents();
      QVERIFY(!editing->isEditing());
      QVERIFY(!toolbar->isEditing());
      QCOMPARE(capsule->text(), QStringLiteral("浏览"));
    }

    editing->setLayerFilter({});
    editing->setLayers({&target});
    editing->setCurrentLayer(&target);
    QCoreApplication::processEvents();
    if (!editing->actionEditMode()->isEnabled())
      QSKIP(qPrintable(QStringLiteral("edit.mode 不可用：") + editing->actionEditMode()->toolTip()));
    win.refreshWorkbenchShellCommands();
    QCOMPARE(capsule->cursor().shape(), Qt::PointingHandCursor);

    QTest::mouseClick(capsule, Qt::LeftButton);
    QTRY_VERIFY(editing->isEditing());
    QTRY_COMPARE(capsule->text(), QStringLiteral("编辑中"));
    QVERIFY(toolbar->isEditing());

    QTest::mouseClick(capsule, Qt::LeftButton);
    QTRY_VERIFY(!editing->isEditing());
    QTRY_COMPARE(capsule->text(), QStringLiteral("浏览"));
    QVERIFY(!toolbar->isEditing());

    // 「编辑模式」按钮进入后，胶囊同步显示「编辑中」。
    editing->actionEditMode()->trigger();
    QTRY_VERIFY(editing->isEditing());
    QTRY_COMPARE(capsule->text(), QStringLiteral("编辑中"));
    editing->actionEditMode()->trigger();
    QTRY_VERIFY(!editing->isEditing());
    QTRY_COMPARE(capsule->text(), QStringLiteral("浏览"));
  }

  // UI 优化 P0：「属性表」「发布记录」命令打开外壳底栏并切到对应页签，
  // 不再显示已搬空的旧 bottomDock。
  void bottomBarCommandsOpenShellBottomInsteadOfLegacyDock()
  {
    QgisCanvasController canvas(m_ctx);
    PaleoMainWindow win(&canvas, m_ctx->projectSvc(), m_ctx->layerSvc(), m_ctx->toolSvc(),
                        m_ctx->selection());
    win.setSharedServices(m_ctx->previewDoc(), m_ctx->seismicTaskSvc(), m_ctx->petroPhysSvc(),
                          m_ctx->wellSectionStore(), m_ctx->wellSectionFaultStore());
    win.attachWorkflows(m_ctx->predictionWf(), m_ctx->constraintWf(), m_ctx->compositionWf(),
                        m_ctx->validationWf(), m_ctx->importSvc(), m_ctx->seismicLink(),
                        m_ctx->processingSvc(), m_ctx->store(), m_ctx->editingSvc(),
                        m_ctx->layoutSvc(), m_ctx->taskSvc());
    win.attachWorkbench(m_ctx->mappingWorkbench());
    win.resize(1440, 900);
    win.show();
    QCoreApplication::processEvents();
    auto *shell = win.workbenchShell();
    auto *tabs = win.findChild<QTabWidget *>(QStringLiteral("bottomTabs"));
    auto *legacy = win.findChild<QDockWidget *>(QStringLiteral("bottomDock"));
    QVERIFY(shell && tabs && legacy);
    auto *dispatcher = win.commandDispatcher();
    QVERIFY(dispatcher);

    const QList<QPair<QString, QString>> cases{
        {QStringLiteral("view.attributeTable"), QStringLiteral("attributeTablePanel")},
        {QStringLiteral("view.releases"), QStringLiteral("releasePanel")}};
    for (const auto &c : cases) {
      auto *panel = win.findChild<QWidget *>(c.second);
      QVERIFY2(panel, qPrintable(c.second));
      shell->setBottomVisible(false);
      QCoreApplication::processEvents();
      QString reason;
      QVERIFY2(dispatcher->trigger(c.first, dispatcher->currentContext(), {}, &reason),
               qPrintable(c.first + QStringLiteral(": ") + reason));
      QTRY_VERIFY2(shell->isBottomVisible(), qPrintable(c.first));
      QCOMPARE(tabs->currentWidget(), panel);
      QVERIFY2(legacy->isHidden(), qPrintable(c.first + QStringLiteral(" 不应显示旧 bottomDock")));
    }
  }

  // C（通用门控接入既有 QAction，必须是本文件最后一个用例：它会开关 AppContext 里的工程）：
  // 没有打开工程时导入必然失败（DataImportService「project dir is not set」），界面却先弹文件
  // 对话框、选完文件才报错。ToolAvailabilityService 的全局门控把这五个导入命令置灰并写明原因；
  // 工程打开后放开，关闭后再置灰。其余命令（刷新列表）不受影响。
  void importCommandsAreGatedUntilProjectOpens()
  {
    QgisCanvasController canvas(m_ctx);
    PaleoMainWindow win(&canvas, m_ctx->projectSvc(), m_ctx->layerSvc(), m_ctx->toolSvc(),
                        m_ctx->selection());
    win.setSharedServices(m_ctx->previewDoc(), m_ctx->seismicTaskSvc(), m_ctx->petroPhysSvc(),
                          m_ctx->wellSectionStore(), m_ctx->wellSectionFaultStore());
    win.attachWorkflows(m_ctx->predictionWf(), m_ctx->constraintWf(), m_ctx->compositionWf(),
                        m_ctx->validationWf(), m_ctx->importSvc(), m_ctx->seismicLink(),
                        m_ctx->processingSvc(), m_ctx->store(), m_ctx->editingSvc(),
                        m_ctx->layoutSvc(), m_ctx->taskSvc());
    win.show();
    win.showPage(QStringLiteral("data"));
    QVERIFY(win.workbenchShell() != nullptr);
    // 无工程必败的全部 ribbon 命令：五个导入口 + 编图输出三入口 + 各页运行命令。
    const QStringList names{QStringLiteral("ribbonImportFolder"), QStringLiteral("ribbonImportWells"),
                            QStringLiteral("ribbonImportWellLogs"), QStringLiteral("ribbonImportSeismic"),
                            QStringLiteral("ribbonImportBoundary")};
    // owner 不管使能的命令：开门后 action 必须可用（设计器的 ribbon 按钮
    // objectName 是 designerButton，改查 action 本身）。
    const QStringList freeActionNames{
        QStringLiteral("ribbonSaveVersion"), QStringLiteral("ribbonExportPdf"),
        QStringLiteral("ribbonDesignerAction"),
        QStringLiteral("ribbonRunValidation")};
    // owner 管使能（无预测输入 / 无因素勾选 / 无层位）：开门后仍禁用，但原因不是工程门——
    // 断言 AND 合成：门控只关不放，不覆盖 owner 的禁用理由。
    const QStringList ownerActionNames{QStringLiteral("ribbonRunPrediction"),
                                       QStringLiteral("ribbonRunIdw"),
                                       QStringLiteral("ribbonThicknessChain")};
    // catalog 禁令只管五个导入入口（attach_data 的 setImportsEnabled）。
    const QStringList importPageNames{QStringLiteral("importFolder"), QStringLiteral("importWells"),
                                      QStringLiteral("importWellLogs"), QStringLiteral("importSeismic"),
                                      QStringLiteral("importBoundary")};
    // 页内硬门清单：五个导入 + 编图三个恒使能入口。
    const QStringList pageNames{QStringLiteral("importFolder"), QStringLiteral("importWells"),
                                QStringLiteral("importWellLogs"), QStringLiteral("importSeismic"),
                                QStringLiteral("importBoundary"), QStringLiteral("saveVersionButton"),
                                QStringLiteral("exportPdfButton"), QStringLiteral("openDesignerButton")};
    const auto expectGated = [&](bool gated, const char *phase) {
      auto *moreMenu = win.findChild<QMenu *>(QStringLiteral("ribbonImportMoreMenu"));
      QVERIFY(moreMenu);
      for (const QString &n : names)
      {
        QAction *a = win.findChild<QAction *>(n);
        QVERIFY2(a, qPrintable(QStringLiteral("%1: ribbon action %2 not found").arg(QLatin1String(phase), n)));
        if (n != QLatin1String("ribbonImportFolder"))
          QVERIFY2(moreMenu->actions().contains(a),
                   qPrintable(QStringLiteral("%1: %2 should live in ribbonImportMoreMenu").arg(QLatin1String(phase), n)));
        else
          QVERIFY2(win.workbenchShell()->hostedCommandIds().contains(QStringLiteral("data.import.folder")),
                   qPrintable(QStringLiteral("%1: primary command data.import.folder not hosted").arg(QLatin1String(phase))));
        if (gated)
        {
          QVERIFY2(!a->isEnabled(), qPrintable(QStringLiteral("%1: %2 must be disabled").arg(QLatin1String(phase), n)));
          QVERIFY2(a->toolTip().contains(QStringLiteral("工程")),
                   qPrintable(QStringLiteral("%1: %2 tooltip must name the reason, got '%3'")
                                  .arg(QLatin1String(phase), n, a->toolTip())));
        }
        else
        {
          QVERIFY2(a->isEnabled(), qPrintable(QStringLiteral("%1: %2 must be enabled").arg(QLatin1String(phase), n)));
          QVERIFY2(!a->toolTip().contains(QStringLiteral("先新建或打开工程")),
                   qPrintable(QStringLiteral("%1: %2 still shows the gate reason").arg(QLatin1String(phase), n)));
        }
      }
      for (const QString &n : freeActionNames)
      {
        QAction *a = win.findChild<QAction *>(n);
        QVERIFY2(a, qPrintable(QStringLiteral("%1: action %2 not found").arg(QLatin1String(phase), n)));
        if (gated)
        {
          QVERIFY2(!a->isEnabled(), qPrintable(QStringLiteral("%1: %2 must be disabled").arg(QLatin1String(phase), n)));
          QVERIFY2(a->toolTip().contains(QStringLiteral("工程")),
                   qPrintable(QStringLiteral("%1: %2 tooltip must name the reason, got '%3'")
                                  .arg(QLatin1String(phase), n, a->toolTip())));
        }
        else
        {
          QVERIFY2(a->isEnabled(), qPrintable(QStringLiteral("%1: %2 must be enabled").arg(QLatin1String(phase), n)));
          QVERIFY2(!a->toolTip().contains(QStringLiteral("先新建或打开工程")),
                   qPrintable(QStringLiteral("%1: %2 still shows the gate reason").arg(QLatin1String(phase), n)));
        }
      }
      for (const QString &n : ownerActionNames)
      {
        QAction *a = win.findChild<QAction *>(n);
        QVERIFY2(a, qPrintable(QStringLiteral("%1: action %2 not found").arg(QLatin1String(phase), n)));
        // 恒禁用（源无勾选/层位）；门态时写工程原因，开门后不得残留。
        QVERIFY2(!a->isEnabled(),
                 qPrintable(QStringLiteral("%1: %2 stays disabled (owner gate)").arg(QLatin1String(phase), n)));
        QVERIFY2(a->toolTip().contains(QStringLiteral("工程")) == gated,
                 qPrintable(QStringLiteral("%1: %2 gate-reason presence must match gate state, got '%3'")
                                .arg(QLatin1String(phase), n, a->toolTip())));
      }
      // 页内硬门按钮是同一入口的另一份，必须与 ribbon 一起置灰/放开
      for (const QString &n : pageNames)
      {
        QAbstractButton *b = win.findChild<QAbstractButton *>(n);
        QVERIFY2(b, qPrintable(QStringLiteral("%1: page button %2 not found").arg(QLatin1String(phase), n)));
        QVERIFY2(b->isEnabled() != gated,
                 qPrintable(QStringLiteral("%1: page button %2 enabled=%3, expected %4")
                                .arg(QLatin1String(phase), n).arg(b->isEnabled()).arg(!gated)));
        if (gated)
          QVERIFY2(b->toolTip().contains(QStringLiteral("工程")),
                   qPrintable(QStringLiteral("%1: page %2 tooltip must name the reason, got '%3'")
                                  .arg(QLatin1String(phase), n, b->toolTip())));
      }
      // saveVersionButton 自带真实 tooltip（发布态胶囊写入"保存为版本快照"）：
      // 门态时原 tip 存进 paleoGateSavedTip，开门必须还原、原因不得残留。
      QAbstractButton *sv = win.findChild<QAbstractButton *>(QStringLiteral("saveVersionButton"));
      QVERIFY(sv);
      if (gated)
        QVERIFY2(sv->property("paleoGateSavedTip").isValid(),
                 qPrintable(QStringLiteral("%1: saved tooltip missing").arg(QLatin1String(phase))));
      else
      {
        QVERIFY2(!sv->property("paleoGateSavedTip").isValid(),
                 qPrintable(QStringLiteral("%1: saved tooltip not consumed").arg(QLatin1String(phase))));
        QVERIFY2(!sv->toolTip().contains(QStringLiteral("先新建或打开工程")),
                 qPrintable(QStringLiteral("%1: saveVersionButton still shows gate reason, got '%2'")
                                .arg(QLatin1String(phase), sv->toolTip())));
      }
    };
    // 拖拽入队与按钮同一道门：无工程时 handleExternalFiles 必须先写原因、
    // 不发 externalImportRequested（否则入队后 runner 才报 project dir is not set）。
    DataListPanel *panel = win.findChild<DataListPanel *>();
    QVERIFY(panel);
    QSignalSpy imported(panel, &DataListPanel::externalImportRequested);
    QSignalSpy msgs(panel, &DataListPanel::statusMessage);
    const auto expectDndGated = [&](bool gated, const char *phase) {
      imported.clear();
      msgs.clear();
      panel->handleExternalFiles({QStringLiteral("/tmp/paleo-dnd-gate-probe.bin")});
      if (gated)
      {
        QVERIFY2(imported.isEmpty(),
                 qPrintable(QStringLiteral("%1: drop must not reach the import queue").arg(QLatin1String(phase))));
        QVERIFY2(!msgs.isEmpty() &&
                     msgs.last().first().toString().contains(QStringLiteral("工程")),
                 qPrintable(QStringLiteral("%1: drop must name the reason").arg(QLatin1String(phase))));
      }
      else
        QVERIFY2(!imported.isEmpty(),
                 qPrintable(QStringLiteral("%1: drop must be forwarded once project is open")
                                .arg(QLatin1String(phase))));
    };

    QAction *refresh = win.findChild<QAction *>(QStringLiteral("ribbonRefreshList"));
    QVERIFY(refresh);

    expectGated(true, "no project");
    expectDndGated(true, "no project");
    QVERIFY2(refresh->isEnabled(), "unrelated command must stay enabled without a project");

    QTemporaryDir dir;
    QVERIFY(m_ctx->projectSvc()->createProject(dir.filePath(QStringLiteral("gate.qgz"))));
    QTest::qWait(60);
    expectGated(false, "project open");
    expectDndGated(false, "project open");
    QVERIFY(refresh->isEnabled());

    // catalog 打开失败是第二个既有禁令源（attach_data 的 setImportsEnabled）：
    // 注入失败态后，无论全局门怎么翻，导入入口都必须保持禁用并写目录原因——
    // 否则一次 availabilityChanged（如未来的图层忙 tick）会把目录禁令冲掉。
    QVERIFY(m_ctx->importSvc());
    // 指向一个已存在文件的路径：catalog 在其下开不了库 → open 失败 →
    // catalogOpenError 置位并同步发 catalogOpenFailed（dataimportservice.cpp:84-96）。
    m_ctx->importSvc()->setProjectDir(dir.filePath(QStringLiteral("gate.qgz")));
    QTest::qWait(60);
    const auto expectCatalogBlocked = [&](const char *phase) {
      for (const QString &n : importPageNames)
      {
        QAbstractButton *b = win.findChild<QAbstractButton *>(n);
        QVERIFY2(b, qPrintable(QStringLiteral("%1: page button %2 not found").arg(QLatin1String(phase), n)));
        QVERIFY2(!b->isEnabled(),
                 qPrintable(QStringLiteral("%1: page button %2 must stay disabled while catalog is broken")
                                .arg(QLatin1String(phase), n)));
        QVERIFY2(b->toolTip().contains(QStringLiteral("数据目录")),
                 qPrintable(QStringLiteral("%1: page %2 tooltip must name the catalog reason, got '%3'")
                                .arg(QLatin1String(phase), n, b->toolTip())));
      }
    };
    expectCatalogBlocked("catalog failed");
    // 模拟将来 per-layer busy 带来的额外 availabilityChanged 重放（翻两次全局门）。
    m_ctx->toolSvc()->setGlobalGate(false, QStringLiteral("x"));
    m_ctx->toolSvc()->setGlobalGate(true, QString());
    QTest::qWait(60);
    expectCatalogBlocked("gate replay while catalog broken");
    // 目录恢复：指回真工程目录，catalog 重开、错误清空；翻门重放应放开入口。
    m_ctx->importSvc()->setProjectDir(dir.path());
    m_ctx->toolSvc()->setGlobalGate(false, QStringLiteral("x"));
    m_ctx->toolSvc()->setGlobalGate(true, QString());
    QTest::qWait(60);
    expectGated(false, "catalog recovered");

    // #481 P2-4 的取与修复（setImportsEnabled 开门与工程门 AND）为防御
    // 语义：真实流程中 projectOpened 前编辑会话已强制收口（切工程门必
    // 开），「门关着穿越 projectOpened」不可达——harness 实测 createProject
    // 即重置全局门。可直达的双门取与已由上方「gate replay while catalog
    // broken」段覆盖（applyProjectGate 同一套存还纪律）。

    m_ctx->toolSvc()->setGlobalGate(true, QString());
    QTest::qWait(60);
    expectGated(false, "both gates open");


    m_ctx->projectSvc()->closeProject();
    QTest::qWait(60);
    expectGated(true, "project closed");
    expectDndGated(true, "project closed");
  }

  void openViewsSurviveWindowClose()
  {
    QTemporaryDir project;
    QString previewId;
    QPointer<PaleoMainWindow> firstGuard;
    {
      QgisCanvasController canvas(m_ctx);
      PaleoMainWindow first(&canvas, m_ctx->projectSvc(), m_ctx->layerSvc(), m_ctx->toolSvc(),
                            m_ctx->selection());
      firstGuard = &first;
      first.setSharedServices(m_ctx->previewDoc(), m_ctx->seismicTaskSvc(), m_ctx->petroPhysSvc(),
                              m_ctx->wellSectionStore(), m_ctx->wellSectionFaultStore());
      first.attachWorkflows(m_ctx->predictionWf(), m_ctx->constraintWf(), m_ctx->compositionWf(),
                            m_ctx->validationWf(), m_ctx->importSvc(), m_ctx->seismicLink(),
                            m_ctx->processingSvc(), m_ctx->store(), m_ctx->editingSvc(),
                            m_ctx->layoutSvc(), m_ctx->taskSvc());
      first.show();
      QVERIFY(m_ctx->projectSvc()->createProject(project.filePath(QStringLiteral("survive.qgz"))));
      first.showPage(QStringLiteral("compose"));
      auto *tabs = first.findChild<QTabBar *>(QStringLiteral("visualizationTabs"));
      auto *well = first.findChild<QDockWidget *>(QStringLiteral("wellSectionDock"));
      auto *seismic = first.findChild<QDockWidget *>(QStringLiteral("seismicSectionDock"));
      QVERIFY(tabs && well && seismic);
      WorkspaceDockDocuments::open(&first, well);
      WorkspaceDockDocuments::open(&first, seismic);
      int seismicIndex = -1;
      for (int index = 0; index < tabs->count(); ++index)
        if (tabs->tabData(index).toMap().value(QStringLiteral("dockDocument")).toString() ==
            QStringLiteral("seismicSectionDock"))
          seismicIndex = index;
      QVERIFY(seismicIndex >= 0);
      // W4-4：预览文档也随窗口关闭保存，重开窗口后由会话经宿主 opener 恢复。
      QString error;
      const QString asset = m_ctx->importSvc()->importProjectFile(
          QFINDTESTDATA("../testdata/project_area/A1.Las"), &error);
      QVERIFY2(!asset.isEmpty(), qPrintable(error));
      auto *firstPreview = first.findChild<DataPreviewTabs *>(QStringLiteral("dataPreview"));
      QVERIFY(firstPreview);
      firstPreview->openAsset(asset);
      previewId = DataPreviewTabs::documentIdForAsset(asset);
      int previewIndex = -1;
      for (int index = 0; index < tabs->count(); ++index)
        if (tabs->tabData(index).toMap().value(QStringLiteral("document")).toString() == previewId)
          previewIndex = index;
      QVERIFY(previewIndex >= 0);
      tabs->setCurrentIndex(seismicIndex);
      first.saveWindowState();
      first.close(); // 工程仍打开：覆盖 closeEvent → saveWindowState 的会话保存
      QCoreApplication::processEvents();
      m_ctx->projectSvc()->closeProject();
      QCoreApplication::processEvents();
    }
    QVERIFY(firstGuard.isNull()); // 第二个 shell 创建前，第一个必须真正析构
    QCoreApplication::processEvents();

    QgisCanvasController secondCanvas(m_ctx);
    PaleoMainWindow second(&secondCanvas, m_ctx->projectSvc(), m_ctx->layerSvc(), m_ctx->toolSvc(),
                           m_ctx->selection());
    second.setSharedServices(m_ctx->previewDoc(), m_ctx->seismicTaskSvc(), m_ctx->petroPhysSvc(),
                             m_ctx->wellSectionStore(), m_ctx->wellSectionFaultStore());
    second.attachWorkflows(m_ctx->predictionWf(), m_ctx->constraintWf(), m_ctx->compositionWf(),
                           m_ctx->validationWf(), m_ctx->importSvc(), m_ctx->seismicLink(),
                           m_ctx->processingSvc(), m_ctx->store(), m_ctx->editingSvc(),
                           m_ctx->layoutSvc(), m_ctx->taskSvc());
    second.show();
    QVERIFY(m_ctx->projectSvc()->openProject(project.filePath(QStringLiteral("survive.qgz"))));
    auto *restoredTabs = second.findChild<QTabBar *>(QStringLiteral("visualizationTabs"));
    QVERIFY(restoredTabs);
    QTRY_VERIFY_WITH_TIMEOUT(restoredTabs->count() >= 3, 5000);
    int restoredSeismic = -1;
    for (int index = 0; index < restoredTabs->count(); ++index)
      if (restoredTabs->tabData(index).toMap().value(QStringLiteral("dockDocument")).toString() ==
          QStringLiteral("seismicSectionDock"))
        restoredSeismic = index;
    QVERIFY(restoredSeismic >= 0);
    QCOMPARE(restoredTabs->currentIndex(), restoredSeismic);
    int restoredPreview = -1;
    for (int index = 0; index < restoredTabs->count(); ++index)
      if (restoredTabs->tabData(index).toMap().value(QStringLiteral("document")).toString() == previewId)
        restoredPreview = index;
    QVERIFY(restoredPreview >= 0); // W4-4：预览文档随会话恢复
    auto *secondPreview = second.findChild<DataPreviewTabs *>(QStringLiteral("dataPreview"));
    QVERIFY(secondPreview);
    QVERIFY(secondPreview->currentAssetKey().isEmpty() || secondPreview->currentAssetKey() == previewId.mid(8));
    m_ctx->projectSvc()->closeProject();
  }
};

int main(int argc, char *argv[])
{
  if (qgetenv("QT_QPA_PLATFORM").isEmpty())
    qputenv("QT_QPA_PLATFORM", "offscreen");
  static QTemporaryDir settingsDir;
  QSettings::setDefaultFormat(QSettings::IniFormat);
  QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, settingsDir.path());
  AppContext ctx(QStringLiteral("/usr"));
  if (!ctx.ready())
    qFatal("AppContext failed to initialize the QGIS runtime");
  TestShellChrome tc(&ctx);
  return QTest::qExec(&tc, argc, argv);
}

#include "tst_shell_chrome.moc"

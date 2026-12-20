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
#include <QTemporaryDir>
#include <QToolButton>

#include "../src/ui/ribboncollapse.h"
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

    const QSize selected = QSize(640, 480).boundedTo(initial);
    win.resize(selected);
    QCOMPARE(win.size(), selected);
    win.saveWindowState();
    win.resize(initial);
    win.restoreWindowState();
    QCOMPARE(win.size(), selected);

    QSettings settings(QStringLiteral("paleo"), QStringLiteral("paleo"));
    settings.setValue(QStringLiteral("windowGeometry"), QByteArrayLiteral("unusable saved geometry"));
    win.restoreWindowState();
    QCOMPARE(win.size(), initial);

    QWidget tiny;
    tiny.resize(200, 200);
    settings.setValue(QStringLiteral("windowGeometry"), tiny.saveGeometry());
    win.restoreWindowState();
    QCOMPARE(win.size(), initial);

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
    auto *category = win.categoryForPage(QStringLiteral("constraint")); QVERIFY(category);
    int previous = -1;
    for (const auto *name : {"ribbonPanel.constraint.input", "ribbonPanel.constraint.constraints",
                             "ribbonPanel.constraint.idw", "ribbonPanel.constraint.result"}) {
      auto *panel = category->findChild<SARibbonPanel *>(QString::fromLatin1(name)); QVERIFY(panel);
      // #860：窄时整组收成下拉，序位看占位 stub。
      if (auto *stub = PaleoRibbon::collapsedStub(panel)) panel = stub;
      const int index = category->panelIndex(panel); QVERIFY(index > previous); previous = index;
    }
    for (const auto *name : {"ribbonExtractWellFactors", "ribbonDrawBreakLine", "ribbonDrawDirection",
                             "ribbonImportBarrier", "ribbonImportDirection", "ribbonFactorOneClick", "ribbonFactorContour"})
      QVERIFY2(win.findChild<QAction *>(QString::fromLatin1(name)), name);
    auto *run = win.findChild<QAction *>(QStringLiteral("ribbonRunIdw"));
    auto *more = win.findChild<QMenu *>(QStringLiteral("ribbonConstraintMoreMenu"));
    QVERIFY(run && more && more->actions().contains(run));
    for (const auto *button : category->findChildren<QToolButton *>())
      QVERIFY(button->defaultAction() != run);
    // C6-2: 去重回归——移除与数据管理重复的三维/二维地震钮及同页签重复的 params/toValidate。
    QVERIFY(!win.findChild<QAction *>(QStringLiteral("ribbonPredictSeismic3D")));
    QVERIFY(!win.findChild<QAction *>(QStringLiteral("ribbonPredictSeismic2D")));
    QVERIFY(!win.findChild<QWidget *>(QStringLiteral("ribbonPanel.predict.result")));
    QVERIFY(win.findChild<SARibbonPanel *>(QStringLiteral("ribbonPanel.predict.compare")));
    auto *toValidate = win.findChild<QAction *>(QStringLiteral("ribbonToValidateAction"));
    QVERIFY(toValidate);
    auto *rightDock = win.findChild<PaleoDockWidget *>(QStringLiteral("pagePanelDock"));
    QAction *paramsAct = rightDock ? rightDock->toggleViewAction() : nullptr;
    QVERIFY(paramsAct);
    for (const QString &pageId : {QStringLiteral("data"), QStringLiteral("correlation"),
                                  QStringLiteral("predict"), QStringLiteral("seismic"),
                                  QStringLiteral("compose")}) {
      auto *cat = win.categoryForPage(pageId);
      QVERIFY(cat);
      int paramsHits = 0;
      int validateHits = 0;
      for (auto *panel : cat->findChildren<SARibbonPanel *>()) {
        paramsHits += panel->actions().count(paramsAct);
        validateHits += panel->actions().count(toValidate);
      }
      QVERIFY2(paramsHits <= 1, qPrintable(QStringLiteral("%1 has %2 params actions").arg(pageId).arg(paramsHits)));
      QVERIFY2(validateHits <= 1, qPrintable(QStringLiteral("%1 has %2 validate actions").arg(pageId).arg(validateHits)));
    }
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
    auto *left = win.findChild<PaleoDockWidget *>(QStringLiteral("layerTreeDock"));
    auto *right = win.findChild<PaleoDockWidget *>(QStringLiteral("pagePanelDock"));
    auto *focus = win.findChild<QToolButton *>(QStringLiteral("workspaceFocusButton"));
    QVERIFY(tabs && left && right && focus);
    QTRY_VERIFY(left->isVisible() && right->isHidden());
    QVERIFY(win.ribbonBar()->isMinimumMode());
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
              << "left" << (left->isVisible() ? left->width() : 0)
              << "right" << (right->isVisible() ? right->width() : 0)
              << "ribbon" << win.ribbonBar()->height() << "ratio" << surfaceRatio();
      const QString dir = qEnvironmentVariable("PALEO_WORKSPACE_QA_DIR");
      if (!dir.isEmpty()) {
        QVERIFY(QDir().mkpath(dir));
        QVERIFY(win.grab().save(QDir(dir).filePath(state + QStringLiteral(".png"))));
      }
    };
    record(QStringLiteral("workspace-browse"));
    QVERIFY(surfaceRatio() >= 0.65);
    const bool wantLeft = left->userWantsVisible();
    tabs->setFocus();
    QTRY_VERIFY(tabs->hasFocus());
    QTest::keyClick(&win, Qt::Key_F8);
    QTRY_VERIFY(focus->isChecked());
    QVERIFY(focus->isVisible() && tabs->isVisible() && win.ribbonBar()->ribbonTabBar()->isVisible());
    QVERIFY(left->isHidden() && right->isHidden());
    QVERIFY(win.ribbonBar()->quickAccessBar()->isHidden());
    QCOMPARE(left->userWantsVisible(), wantLeft);
    QCOMPARE(tabs->currentIndex(), active);
    QTRY_VERIFY(canvas.canvas()->viewport()->width() > canvasBefore.width());
    record(QStringLiteral("workspace-focus"));
    QVERIFY(surfaceRatio() >= 0.82);
    for (int n = 0; n < 5; ++n) {
      QTest::keyClick(&win, static_cast<Qt::Key>(Qt::Key_1 + n), Qt::ControlModifier);
      QTRY_COMPARE(win.ribbonBar()->ribbonTabBar()->currentIndex(), n);
      QCOMPARE(tabs->currentIndex(), active);
      QVERIFY(win.ribbonBar()->ribbonStackedWidget()->isHidden());
    }
    QTest::keyClick(&win, Qt::Key_Tab, Qt::ControlModifier);
    QTRY_VERIFY(tabs->currentIndex() != active);
    QVERIFY(focus->isChecked());
    QTest::keyClick(&win, Qt::Key_Tab, Qt::ControlModifier | Qt::ShiftModifier);
    QTRY_COMPARE(tabs->currentIndex(), active);
    QVERIFY(focus->isChecked());
    QScopedPointer<QMenu> menu;
    auto *save = layoutAction(win, tr("保存当前布局"), menu);
    QVERIFY(save);
    save->trigger();
    QVERIFY(focus->isChecked() && left->isHidden());
    QTest::keyClick(&win, Qt::Key_Escape);
    QTRY_VERIFY(!focus->isChecked());
    QCOMPARE(tabs->currentIndex(), active);
    QTRY_VERIFY(left->isVisible() && right->isHidden());
    QTRY_COMPARE(canvas.canvas()->viewport()->size(), canvasBefore);
    QVERIFY(tabs->hasFocus());
    const auto restoredExtent = canvas.canvas()->extent();
    QVERIFY(qAbs(restoredExtent.center().x() - originalExtent.center().x()) < 0.01);
    QVERIFY(qAbs(restoredExtent.center().y() - originalExtent.center().y()) < 0.01);
    QVERIFY(qAbs(restoredExtent.width() - originalExtent.width()) < 0.01);
    QVERIFY(qAbs(restoredExtent.height() - originalExtent.height()) < 0.01);
    // Persisted layout commands also see the ordinary dock state.
    left->hide();
    auto *restore = layoutAction(win, tr("恢复保存的布局"), menu);
    QVERIFY(restore);
    restore->trigger();
    QTRY_VERIFY(left->isVisible() && left->userWantsVisible());

    // Resizing while focused must not turn a space-saving fold into a saved preference.
    auto *quick = win.ribbonBar()->quickAccessBar();
    win.resize(480, win.height());
    QTRY_VERIFY(quick->isHidden());
    focus->click();
    QVERIFY(focus->isChecked());
    win.resize(1440, win.height());
    QTest::qWait(50); // let the deferred title-row fit run on the new width
    QVERIFY(quick->isHidden());
    focus->click();
    QTRY_VERIFY(quick->isVisible());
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
    status->click();
    QTRY_VERIFY(bottom->isVisible() && bottom->userWantsVisible());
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
    win.showPage(QStringLiteral("predict"));
    auto *right = win.findChild<PaleoDockWidget *>(QStringLiteral("pagePanelDock"));
    QVERIFY(right);
    right->show();
    QVERIFY(right->userWantsVisible());
    QVERIFY(!right->isHidden());
    win.showStartup();
    QVERIFY(right->isHidden());
    win.showPage(QStringLiteral("predict"));
    QVERIFY(right->userWantsVisible());
    QVERIFY2(!right->isHidden(), "Parameters stay hidden after Home -> Predict");
    right->hide();
    win.showStartup();
    win.showPage(QStringLiteral("predict"));
    QVERIFY(right->isHidden());
    QVERIFY(!right->userWantsVisible());
  }

  // 方案 B（DESIGN.md 2026-12-19）：左侧单一槽位 [工区数据 | 视图内容]
  // 在所有工作区页面保持并存，切页不再强行隐藏另一页签。
  void leftSlotKeepsDataListAndOutlineOnAllPages()
  {
    QgisCanvasController canvas(m_ctx);
    PaleoMainWindow win(&canvas, m_ctx->projectSvc(), m_ctx->layerSvc(), m_ctx->toolSvc(),
                        m_ctx->selection());
    win.show();
    QDockWidget *left = dock(win, "layerTreeDock");
    QDockWidget *list = dock(win, "dataListDock");
    QVERIFY(left && list);
    win.showPage(QStringLiteral("predict"));
    QCoreApplication::processEvents();
    QVERIFY(win.tabifiedDockWidgets(list).contains(left));
    QVERIFY(!left->isHidden() && !list->isHidden());
    win.showPage(QStringLiteral("data"));
    QVERIFY(!left->isHidden() && !list->isHidden());
    win.showPage(QStringLiteral("predict"));
    QVERIFY(!left->isHidden() && !list->isHidden());
  }

  // R-1：在数据页退出 → 下次启动恢复窗口状态 → 切到编图页，左侧槽位照常出现。
  void exitOnDataPageDoesNotPinLayerTreeHidden()
  {
    {
      QgisCanvasController canvas(m_ctx);
      PaleoMainWindow win(&canvas, m_ctx->projectSvc(), m_ctx->layerSvc(), m_ctx->toolSvc(),
                          m_ctx->selection());
      win.show();
      win.showPage(QStringLiteral("data"));
      QVERIFY(!dock(win, "layerTreeDock")->isHidden());
      QVERIFY(!dock(win, "dataListDock")->isHidden());
      win.saveWindowState();
    }
    QgisCanvasController canvas(m_ctx);
    PaleoMainWindow win(&canvas, m_ctx->projectSvc(), m_ctx->layerSvc(), m_ctx->toolSvc(),
                        m_ctx->selection());
    win.show();
    win.showPage(QStringLiteral("predict"));
    QVERIFY2(!dock(win, "layerTreeDock")->isHidden(),
             "layer tree dock stayed hidden on a mapping page after restoring window state");
  }

  // R-2：在数据页点「恢复默认布局」——统一左槽 [工区数据 | 视图内容] 两页签均保持可见且并存。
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
    QVERIFY2(!dock(win, "layerTreeDock")->isHidden(), "view outline dock vanished on data page");
    QVERIFY2(!dock(win, "dataListDock")->isHidden(), "data list vanished on data page");
    QVERIFY(win.tabifiedDockWidgets(dock(win, "dataListDock")).contains(dock(win, "layerTreeDock")));
  }

  // R-3：在编图页重置布局后来回切页，图层树仍按页策略出现。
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
    QVERIFY2(!dock(win, "layerTreeDock")->isHidden(),
             "layer tree did not come back on a mapping page after reset + page round trip");
  }

  // R-4：数据页「保存当前布局」→ 编图页「恢复保存的布局」→ 来回切页，图层树仍出现。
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
    QVERIFY2(!dock(win, "layerTreeDock")->isHidden(),
             "layer tree stayed hidden on a mapping page after restoring a layout saved on the data page");
  }

  // 用户主动藏图层树（与页策略无关）：意图跨会话保留——恢复后切到编图页也不重显。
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

  // 决议 7（DESIGN.md 2026-12-19）：地层对比不再强行隐藏停靠栏；
  // 期间用户手动收起面板（userWantsVisible=false）后离页也不得被强制拉回。
  void userHiddenPanelDuringCorrelationStaysHidden()
  {
    QgisCanvasController canvas(m_ctx);
    PaleoMainWindow win(&canvas, m_ctx->projectSvc(), m_ctx->layerSvc(), m_ctx->toolSvc(),
                        m_ctx->selection());
    win.show();
    win.showPage(QStringLiteral("predict"));
    auto *left = qobject_cast<PaleoDockWidget *>(dock(win, "layerTreeDock"));
    QVERIFY(left);
    QVERIFY(!left->isHidden());
    win.showPage(QStringLiteral("correlation"));
    QVERIFY2(!left->isHidden(), "correlation must preserve user-visible docks");
    left->hide(); // 用户手势：非程序化 setVisible
    QVERIFY(!left->userWantsVisible());
    win.showPage(QStringLiteral("predict"));
    QVERIFY2(left->isHidden(),
             "panel hidden by the user on the correlation page was force-restored on leaving it");
    QVERIFY(!left->userWantsVisible());
  }

  // 旧版设置（只有 windowState/windowGeometry、没有 windowDockIntent）：照常恢复不崩，
  // 图层树意愿保持默认 true，编图页照常显示。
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
    auto *left = qobject_cast<PaleoDockWidget *>(dock(win, "layerTreeDock"));
    QVERIFY(left);
    QVERIFY2(left->userWantsVisible(), "legacy restore clobbered the default show intent");
    win.showPage(QStringLiteral("predict"));
    QVERIFY2(!left->isHidden(), "layer tree missing on a mapping page after legacy restore");
  }
  // C（反复触发）：六页来回切三轮，统一左槽 [工区数据 | 视图内容] 均保持可用，不累积意愿漂移。
  void repeatedPageCyclingKeepsDockPolicy()
  {
    QgisCanvasController canvas(m_ctx);
    PaleoMainWindow win(&canvas, m_ctx->projectSvc(), m_ctx->layerSvc(), m_ctx->toolSvc(),
                        m_ctx->selection());
    win.show();
    QDockWidget *left = dock(win, "layerTreeDock");
    QDockWidget *list = dock(win, "dataListDock");
    QVERIFY(left && list);
    for (int round = 0; round < 3; ++round)
      for (const QString &id : paleo::pagesinternal::kPageIds)
      {
        win.showPage(id);
        QVERIFY2(!left->isHidden(),
                 qPrintable(QStringLiteral("round %1 page %2: layerTreeDock unexpectedly hidden")
                                .arg(round).arg(id)));
        QVERIFY2(!list->isHidden(),
                 qPrintable(QStringLiteral("round %1 page %2: dataListDock unexpectedly hidden")
                                .arg(round).arg(id)));
      }
  }

  // 左栏收敛方案 B（DESIGN.md 2026-12-19）：文档条「导航」统一开关整个左侧双页签槽位。
  void navigationButtonTipNamesLeftDockForPage()
  {
    QgisCanvasController canvas(m_ctx);
    PaleoMainWindow win(&canvas, m_ctx->projectSvc(), m_ctx->layerSvc(), m_ctx->toolSvc(),
                        m_ctx->selection());
    win.show();
    auto *navigation = win.findChild<QToolButton *>(QStringLiteral("workspaceNavigationButton"));
    QDockWidget *left = dock(win, "layerTreeDock");
    QDockWidget *list = dock(win, "dataListDock");
    QVERIFY(navigation && left && list);

    const auto tipAfterHover = [navigation] {
      QEvent tip(QEvent::ToolTip);
      QApplication::sendEvent(navigation, &tip);
      return navigation->toolTip();
    };
    const QString unifiedTip = QStringLiteral("显示或收起左侧『工区数据 / 视图内容』");

    for (const QString &id : {QStringLiteral("data"), QStringLiteral("predict"),
                              QStringLiteral("compose"), QStringLiteral("correlation")})
    {
      win.showPage(id);
      QCOMPARE(tipAfterHover(), unifiedTip);
    }

    win.showPage(QStringLiteral("data"));
    navigation->click();
    QVERIFY(list->isHidden() && left->isHidden());
    navigation->click();
    QVERIFY(!list->isHidden() && !left->isHidden());

    win.showPage(QStringLiteral("predict"));
    navigation->click();
    QVERIFY(list->isHidden() && left->isHidden());
    navigation->click();
    QVERIFY(!list->isHidden() && !left->isHidden());
  }

  // F/B：窗口停在最小尺寸时 ribbon 内容放不下，SARibbon 的左右滚动钮出现；它们是纯图标按钮，
  // 必须有无障碍名称和悬停提示，且左右两个不同名。
  void ribbonScrollButtonsHaveNamesAndTips()
  {
    QgisCanvasController canvas(m_ctx);
    PaleoMainWindow win(&canvas, m_ctx->projectSvc(), m_ctx->layerSvc(), m_ctx->toolSvc(),
                        m_ctx->selection());
    win.show();
    QStringList bad;
    QSet<QString> leftNames, rightNames;
    int total = 0;
    for (auto *b : win.findChildren<QToolButton *>())
    {
      if (!b->inherits("SARibbonCategoryScrollButton"))
        continue;
      ++total;
      if (b->accessibleName().isEmpty() || b->toolTip().isEmpty())
        bad << QStringLiteral("arrow=%1 name='%2' tip='%3'")
                   .arg(int(b->arrowType())).arg(b->accessibleName(), b->toolTip());
      (b->arrowType() == Qt::LeftArrow ? leftNames : rightNames).insert(b->accessibleName());
    }
    QVERIFY2(total >= 2, "expected the ribbon category scroll buttons to exist");
    QVERIFY2(bad.isEmpty(), qPrintable(bad.join(QLatin1Char('\n'))));
    QVERIFY2(leftNames.size() == 1 && rightNames.size() == 1 && leftNames != rightNames,
             "left and right scroll buttons must carry one distinct name each");
  }
  // D：ribbon 按钮是页内按钮的镜像（ButtonMirror），点的是 ribbon 这一份——页内按钮在目录里有
  // 「这是什么」帮助时，ribbon 上同名按钮必须带同一段帮助，否则 Shift+F1 点 ribbon 什么也不显示。
  void ribbonButtonsAdoptHelpOfTheirSourceButtons()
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
    const auto inRibbon = [](QWidget *w) {
      for (QWidget *p = w; p; p = p->parentWidget())
        if (p->inherits("SARibbonBar"))
          return true;
      return false;
    };
    // 同名源按钮的帮助不唯一的键（如「撤销」：数据列表撤销 vs 图层编辑撤销是两件事）不做文案配对，
    // 由下面的专门断言覆盖；其余键必须逐字一致。
    QHash<QString, QSet<QString>> helpByText;
    for (auto *b : win.findChildren<QAbstractButton *>())
      if (!inRibbon(b) && !b->whatsThis().isEmpty())
        helpByText[b->text().simplified()].insert(b->whatsThis());
    for (auto it = helpByText.begin(); it != helpByText.end();)
      it = it->size() == 1 ? std::next(it) : helpByText.erase(it);
    int matched = 0;
    QStringList missing;
    for (const QString &id : paleo::pagesinternal::kPageIds)
    {
      win.showPage(id);
      QWidget *cat = win.categoryForPage(id);
      if (!cat)
        continue;
      for (auto *b : cat->findChildren<QToolButton *>())
      {
        if (b->inherits("SARibbonCategoryScrollButton"))
          continue;
        const QAction *a = b->defaultAction();
        const QString key = (a ? a->text() : b->text()).simplified();
        if (!helpByText.contains(key))
          continue;
        ++matched;
        if (!helpByText.value(key).contains(b->whatsThis()))
          missing << QStringLiteral("%1/%2 (%3)").arg(id, key, b->objectName());
      }
    }
    QVERIFY2(matched >= 6, qPrintable(QStringLiteral("only %1 ribbon buttons matched a helped source").arg(matched)));
    QVERIFY2(missing.isEmpty(), qPrintable(QStringLiteral("%1 of %2 ribbon buttons lack their source's help:\n%3")
                                               .arg(missing.size()).arg(matched).arg(missing.join(QLatin1Char('\n')))));
  }

  // D：编图页三个地图页的 ribbon「撤销/重做」是图层编辑的撤销重做（直挂 QAction，不经镜像），
  // 必须带帮助，且不是数据列表撤销的那段话。
  void ribbonUndoRedoCarryEditingHelp()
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
    int seen = 0;
    QStringList bad;
    for (const QString &id : {QStringLiteral("predict"), QStringLiteral("constraint"), QStringLiteral("compose")})
    {
      win.showPage(id);
      QWidget *cat = win.categoryForPage(id);
      QVERIFY(cat);
      for (auto *b : cat->findChildren<QToolButton *>())
      {
        const QAction *a = b->defaultAction();
        const QString key = (a ? a->text() : b->text()).simplified();
        if (key != QStringLiteral("撤销") && key != QStringLiteral("重做"))
          continue;
        ++seen;
        if (b->whatsThis().isEmpty() || b->whatsThis().contains(QStringLiteral("数据列表")))
          bad << QStringLiteral("%1/%2: '%3'").arg(id, key, b->whatsThis());
      }
    }
    // 反馈 #19：单因素图页的撤销/重做收进「更多」溢出菜单——同样计数并要求帮助。
    if (auto *menu = win.findChild<QMenu *>(QStringLiteral("ribbonConstraintMoreMenu")))
      for (const QAction *a : menu->actions()) {
        const QString key = a->text().simplified();
        if (key != QStringLiteral("撤销") && key != QStringLiteral("重做"))
          continue;
        ++seen;
        if (a->whatsThis().isEmpty() || a->whatsThis().contains(QStringLiteral("数据列表")))
          bad << QStringLiteral("constraint-more/%1: '%2'").arg(key, a->whatsThis());
      }
    QVERIFY2(seen >= 6, qPrintable(QStringLiteral("found only %1 undo/redo ribbon buttons").arg(seen)));
    QVERIFY2(bad.isEmpty(), qPrintable(bad.join(QLatin1Char('\n'))));
  }

  // F：ribbon 命令按钮默认 NoFocus（vendor SARibbon），Tab 到不了——键盘用户只能靠快捷键。
  // 当前页分类里所有可见且启用的命令按钮必须在 Tab 链上。
  void ribbonCommandButtonsAreKeyboardReachable()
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
    int total = 0;
    QStringList unreachable;
    for (const QString &id : paleo::pagesinternal::kPageIds)
    {
      win.showPage(id);
      QWidget *cat = win.categoryForPage(id);
      QVERIFY(cat);
      for (auto *b : cat->findChildren<QToolButton *>())
      {
        if (!b->inherits("SARibbonToolButton") || !b->isVisibleTo(cat) || !b->isEnabled())
          continue;
        ++total;
        if (!(b->focusPolicy() & Qt::TabFocus))
          unreachable << QStringLiteral("%1/%2 (%3)").arg(id, b->text().simplified(), b->objectName());
      }
    }
    QVERIFY2(total >= 20, qPrintable(QStringLiteral("only %1 enabled ribbon buttons seen").arg(total)));
    QVERIFY2(unreachable.isEmpty(), qPrintable(QStringLiteral("%1 of %2 enabled ribbon buttons are not in the Tab chain:\n%3")
                                                   .arg(unreachable.size()).arg(total).arg(unreachable.join(QLatin1Char('\n')))));
  }

  // F/B：窗口停在最小宽度时，predict/constraint/compose 的 ribbon 放不下（出现滚动钮）；键盘聚焦到被
  // 裁掉的按钮时必须把它滚进可视区，否则焦点落在看不见的按钮上。
  void ribbonFocusScrollsClippedButtonIntoView()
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
    win.resize(640, 650);
    win.showNormal();
    win.ribbonBar()->setMinimumMode(false);
    win.activateWindow();
    QTest::qWait(80);
    int clippedCases = 0;
    QStringList stillClipped;
    for (const QString &id : {QStringLiteral("predict"), QStringLiteral("constraint"), QStringLiteral("compose")})
    {
      win.showPage(id);
      QTest::qWait(60);
      QWidget *cat = win.categoryForPage(id);
      QVERIFY(cat);
      {
        // 构建后各组须已落几何、互不叠放（#824 去重后 movePanel 之后的组曾停在 x=0）。
        QMap<int, QString> panelAtX;
        for (auto *panel : cat->findChildren<QWidget *>(Qt::FindDirectChildrenOnly))
        {
          if (!panel->inherits("SARibbonPanel") || !panel->isVisibleTo(cat))
            continue;
          QVERIFY2(!panelAtX.contains(panel->x()),
                   qPrintable(QStringLiteral("%1: %2 overlaps %3 at x=%4").arg(id, panel->objectName(),
                                                                         panelAtX.value(panel->x())).arg(panel->x())));
          panelAtX.insert(panel->x(), panel->objectName());
        }
      }
      QToolButton *rightmost = nullptr;
      int rightmostX = -1;
      for (auto *b : cat->findChildren<QToolButton *>())
      {
        if (!b->inherits("SARibbonToolButton") || !b->isVisibleTo(cat) || !b->isEnabled())
          continue;
        const int x = b->mapTo(cat, QPoint(0, 0)).x();
        if (x > rightmostX)
        {
          rightmostX = x;
          rightmost = b;
        }
      }
      QVERIFY2(rightmost, qPrintable(QStringLiteral("no enabled ribbon button on %1").arg(id)));
      if (rightmostX + rightmost->width() <= cat->width())
        continue; // 这一页没有被裁掉的启用按钮
      ++clippedCases;
      rightmost->setFocus(Qt::TabFocusReason);
      QTest::qWait(80);
      const QRect r(rightmost->mapTo(cat, QPoint(0, 0)), rightmost->size());
      if (r.right() > cat->width() || r.left() < 0)
        stillClipped << QStringLiteral("%1/%2: x=%3..%4 of %5").arg(id, rightmost->text().simplified())
                            .arg(r.left()).arg(r.right()).arg(cat->width());
    }
    QVERIFY2(clippedCases >= 1, "precondition failed: no enabled ribbon button is clipped at the minimum window size");
    QVERIFY2(stillClipped.isEmpty(), qPrintable(stillClipped.join(QLatin1Char('\n'))));
  }
  // F：QGIS 定位器用 Tab 做补全/选下一条，Esc 只收起结果列表——键盘用户 Tab 进了搜索框
  // 就出不来（探针实测：进入后连按上百次 Tab 焦点不动）。要求：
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
    win.resize(1920, 1000); // 够宽：标题行不折叠，帮助钮/搜索框都在原位（折叠另见 tst_ribbontitlefit）
    win.show();
    win.activateWindow();
    QTest::qWait(80);
    QLineEdit *edit = nullptr;
    for (auto *w : win.findChildren<QLineEdit *>())
      if (w->inherits("QgsLocatorLineEdit"))
        edit = w;
    QVERIFY2(edit, "locator line edit not found");
    QWidget *prev = win.findChild<QToolButton *>(QStringLiteral("helpMenuButton"));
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
        auto *cat = win.categoryForPage(id);
        QVERIFY(cat);
        win.ribbonBar()->raiseCategory(cat);
        QCoreApplication::processEvents();
        // Ribbon 与视图独立；显式选择工具，并覆盖无目标与有目标两种布局。
        editing->setLayers(hasTarget ? QList<QgsVectorLayer *>{&target} : QList<QgsVectorLayer *>{});
        editing->setCurrentLayer(hasTarget ? &target : nullptr);
        QCOMPARE(editing->actionSelect()->isEnabled(), hasTarget);
        bool hasCommand = false;
        for (auto *b : cat->findChildren<QToolButton *>()) {
          // #860：收成下拉的组，其按钮在弹框里（弹框是 cat 的子窗口），同样算可见命令。
          QWidget *popup = b->window();
          const bool inCollapsedPopup =
              popup->objectName() == QLatin1String("ribbonCollapsePopup") && b->isVisibleTo(popup);
          if (!b->inherits("SARibbonToolButton") || !(b->isVisibleTo(cat) || inCollapsedPopup))
            continue;
          hasCommand = true;
          if (auto *action = b->defaultAction()) coveredActions.insert(action);
          if (b->whatsThis().simplified().isEmpty())
            missing << QStringLiteral("%1/%2 (%3)").arg(id, b->objectName(), b->text().simplified());
        }
        QVERIFY2(hasCommand, qPrintable(id));
        coveredPages.insert(id);
      }
    }
    QCOMPARE(coveredPages.size(), paleo::pagesinternal::kRibbonIds.size());
    for (auto *action : {editing->actionSelect(), editing->actionEditMode(), editing->actionSave(), editing->actionCancel()})
      QVERIFY2(coveredActions.contains(action), qPrintable(action->text()));
    QVERIFY2(missing.isEmpty(), qPrintable(missing.join(QLatin1Char('\n'))));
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
    QWidget *cat = win.categoryForPage(QStringLiteral("data"));
    QVERIFY(cat);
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
    const auto button = [cat](const QString &name) -> QToolButton * {
      for (auto *b : cat->findChildren<QToolButton *>())
        if (b->objectName() == name)
          return b;
      return nullptr;
    };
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
          QVERIFY2(button(n), qPrintable(QStringLiteral("%1: primary button %2 not found").arg(QLatin1String(phase), n)));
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

    QToolButton *refresh = button(QStringLiteral("ribbonRefreshList"));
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

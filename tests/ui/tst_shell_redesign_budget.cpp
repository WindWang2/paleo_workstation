// Phase V3b + V4 shell UI redesign & viewport budget regression tests.
// Also supports optional desktop screenshot capture when PALEO_UI_SCREENSHOT_DIR is set.
#include <QtTest>

#include <QApplication>
#include <QDir>
#include <QDockWidget>
#include <QLabel>
#include <QMenu>
#include <QScopeGuard>
#include <QSettings>
#include <QStackedWidget>
#include <QTabBar>
#include <QTableWidget>
#include <QTemporaryDir>
#include <QToolButton>
#include <QTreeWidget>

#include "app/appcontext.h"
#include "linkage/selectioncontext.h"
#include "linkage/viewlinkagehub.h"
#include "qgis/qgiscanvascontroller.h"
#include "qgis/qgisprojectservice.h"
#include "qgis/spatialcompanionlayerregistry.h"
#include "services/workspace/viewdescriptor.h"
#include "ui/chrome/workbenchactivitybar.h"
#include "ui/chrome/workbenchcontexttoolbar.h"
#include "ui/chrome/workbenchshell.h"
#include "ui/chrome/workbenchtitlebar.h"
#include "ui/datapreview/datapreviewtabs.h"
#include "ui/paleodockwidget.h"
#include "ui/paleomainwindow.h"
#include "ui/paleotheme.h"
#include "ui/seismic3d/seismic3dview.h"
#include "ui/wellcomposite/wellcompositepanel.h"
#include "ui/wellcomposite/wellcompositeview.h"
#include "ui/wellsection/wellsectionview.h"
#include "ui/workspace/compositeviewtab.h"
#include "ui/workspace/datatableview.h"
#include "ui/workspace/imagerefview.h"
#include "ui/workspace/map2dview.h"
#include "ui/workspace/officedocumentview.h"
#include "ui/workspace/stratigraphycorrview.h"
#include "ui/workspace/viewoutlinehost.h"
#include "ui/workspace/workspaceinspectorpanel.h"
#include "ui/workspace/workspacestatusbar.h"
#include "ui/workspacedockdocuments.h"
#include "workflow/commanddispatcher.h"

#include <qgsmapcanvas.h>
#include <qgsmaptoolpan.h>
#include <qgsvectorlayer.h>

class TestShellRedesignBudget : public QObject {
  Q_OBJECT
public:
  explicit TestShellRedesignBudget(AppContext *ctx) : m_ctx(ctx) {}

private:
  AppContext *m_ctx = nullptr;

  static void clearSettings() {
    QSettings(QStringLiteral("paleo"), QStringLiteral("paleo")).clear();
    PaleoTheme::applyTheme(PaleoTheme::Theme::Light);
  }

  static void captureIfRequested(QWidget &win, const QString &fileName) {
    const QString dir = qEnvironmentVariable("PALEO_UI_SCREENSHOT_DIR");
    if (dir.isEmpty()) {
      return;
    }
    QVERIFY(QDir().mkpath(dir));
    QCoreApplication::processEvents();
    QTest::qWait(80);
    const QString outPath = QDir(dir).filePath(fileName);
    QVERIFY2(win.grab().save(outPath), qPrintable(outPath));
    qInfo() << "Saved screenshot:" << outPath;
  }

private slots:
  void initTestCase() { QVERIFY2(m_ctx->ready(), "AppContext failed to initialize QgisRuntime"); }
  void init() { clearSettings(); }
  void cleanup() { clearSettings(); }

  void testCompactRibbonAndViewportBudget() {
    QTemporaryDir project;
    QgisCanvasController canvas(m_ctx);
    PaleoMainWindow win(&canvas, m_ctx->projectSvc(), m_ctx->layerSvc(), m_ctx->toolSvc(),
                        m_ctx->selection());
    const auto closeProj = qScopeGuard([this] { m_ctx->projectSvc()->closeProject(); });

    QVERIFY(win.isWorkbenchShellActive());
    auto *shell = win.workbenchShell();
    QVERIFY(shell != nullptr);
    win.resize(1440, 900);
    win.show();
    win.activateWindow();
    QCoreApplication::processEvents();
    QVERIFY(m_ctx->projectSvc()->createProject(project.filePath(QStringLiteral("budget.qgz"))));
    win.showPage(QStringLiteral("compose"));
    QTest::qWait(60);

    auto *focusBtn = win.findChild<QToolButton *>(QStringLiteral("workspaceFocusButton"));
    QVERIFY(focusBtn != nullptr);
    QCOMPARE(shell->titleBar()->height(), 40);
    QCOMPARE(shell->contextToolbar()->height(), 32);
    QCOMPARE(shell->activityBar()->width(), 48);
    QVERIFY(shell->isSidebarVisible());
    QVERIFY(!shell->isInspectorVisible());
    QVERIFY(!shell->isBottomVisible());

    const auto ratio = [&] {
      const QSize vp = canvas.canvas()->viewport()->size();
      return double(vp.width()) * vp.height() / (double(win.width()) * win.height());
    };
    const double browseRatio = ratio();
    qInfo() << "P6 Workbench browse ratio:" << browseRatio;
    QVERIFY2(browseRatio >= 0.65,
             qPrintable(QStringLiteral("browse ratio %1 < 0.65").arg(browseRatio)));

    focusBtn->click();
    QTRY_VERIFY(focusBtn->isChecked());
    QTest::qWait(60);
    const double focusRatio = ratio();
    qInfo() << "P6 Workbench focus ratio:" << focusRatio;
    QVERIFY2(focusRatio >= 0.82,
             qPrintable(QStringLiteral("focus ratio %1 < 0.82").arg(focusRatio)));
    focusBtn->click();
    QTRY_VERIFY(!focusBtn->isChecked());
  }

  void testUnifiedLeftSlotAndDynamicViewOutline() {
    QgisCanvasController canvas(m_ctx);
    PaleoMainWindow win(&canvas, m_ctx->projectSvc(), m_ctx->layerSvc(), m_ctx->toolSvc(),
                        m_ctx->selection());
    win.resize(1440, 900);
    win.show();
    auto *outline = win.findChild<ViewOutlineHost *>(QStringLiteral("viewOutlineHost"));
    QVERIFY(outline);
    auto *stack = outline->findChild<QStackedWidget *>(QStringLiteral("viewOutlineStack"));
    QVERIFY(stack);
    QCOMPARE(stack->currentIndex(), 0); // LayerTreePanel for 2D map

    outline->setActiveView(QString::fromLatin1(paleo::workspace::ViewTypeIds::kSeismic3D),
                           QStringLiteral("三维地震"), false);
    QCOMPARE(stack->currentIndex(), 1);
    QVERIFY(outline->scopeHeaderText().contains(QStringLiteral("三维地震")));
    // 主窗登记了三维实时大纲。有面板时第一项是可勾选的真实包围盒，不是无键假分组。
    QVERIFY(outline->outlineTree()->topLevelItemCount() >= 4);
    auto *frame = outline->outlineTree()->topLevelItem(0);
    QVERIFY(frame);
    QCOMPARE(frame->text(0), QStringLiteral("工区包围盒"));
    QVERIFY(frame->flags() & Qt::ItemIsUserCheckable);
    QCOMPARE(frame->data(0, Qt::UserRole + 1).toString(), QStringLiteral("s3d:frame"));

    outline->setActiveView(QString::fromLatin1(paleo::workspace::ViewTypeIds::kDashboard),
                           QStringLiteral("工区看板"), false);
    QCOMPARE(stack->currentIndex(), 1);
    QVERIFY(outline->scopeHeaderText().contains(QStringLiteral("工区看板")));
    QCOMPARE(outline->outlineTree()->topLevelItemCount(), 1);
    auto *emptyDash = outline->outlineTree()->topLevelItem(0);
    QCOMPARE(emptyDash->text(0), QStringLiteral("此视图没有实时大纲"));
    QCOMPARE(emptyDash->flags(), Qt::NoItemFlags);

    outline->setActiveView(QString::fromLatin1(paleo::workspace::ViewTypeIds::kSeismicSection),
                           QStringLiteral("地震剖面"), true);
    QCOMPARE(stack->currentIndex(), 1);
    QVERIFY(outline->scopeHeaderText().contains(QStringLiteral("组合")));
    // 本测试不挂地震插件，剖面没有实时大纲，只留一行不可点的说明。
    QCOMPARE(outline->outlineTree()->topLevelItemCount(), 1);
    auto *emptySection = outline->outlineTree()->topLevelItem(0);
    QCOMPARE(emptySection->text(0), QStringLiteral("此视图没有实时大纲"));
    QCOMPARE(emptySection->flags(), Qt::NoItemFlags);

    outline->setActiveView(QString::fromLatin1(paleo::workspace::ViewTypeIds::kMap2D),
                           QStringLiteral("二维地图"), false);
    QCOMPARE(stack->currentIndex(), 0);
  }

  void testRightDrawerRoleSeparationAndInspector() {
    QgisCanvasController canvas(m_ctx);
    PaleoMainWindow win(&canvas, m_ctx->projectSvc(), m_ctx->layerSvc(), m_ctx->toolSvc(),
                        m_ctx->selection());
    win.resize(1440, 900);
    win.show();

    auto *inspectorDock = win.findChild<PaleoDockWidget *>(QStringLiteral("workspaceInspectorDock"));
    auto *taskDock = win.findChild<PaleoDockWidget *>(QStringLiteral("pagePanelDock"));
    auto *agentDock = win.findChild<PaleoDockWidget *>(QStringLiteral("aiAgentDock"));
    auto *panel = win.findChild<WorkspaceInspectorPanel *>(QStringLiteral("workspaceInspectorPanel"));
    QVERIFY(inspectorDock && taskDock && agentDock && panel);

    QVERIFY(inspectorDock->isHidden() && taskDock->isHidden() && agentDock->isHidden());

    // Qt's tabifiedDockWidgets() only reports currently visible tabified peers.
    taskDock->show();
    inspectorDock->show();
    agentDock->show();
    QCoreApplication::processEvents();
    QVERIFY(win.tabifiedDockWidgets(taskDock).contains(inspectorDock));
    QVERIFY(win.tabifiedDockWidgets(taskDock).contains(agentDock));
    taskDock->hide();
    agentDock->hide();
    inspectorDock->hide();
    QCoreApplication::processEvents();

    win.openWorkspaceInspector();
    QVERIFY(win.workbenchShell()->isInspectorVisible());
    QVERIFY(!panel->isMoreExpanded());

    m_ctx->selection()->setActiveHorizon(QStringLiteral("T72"));
    m_ctx->selection()->setSelection({QStringLiteral("A1")}, QStringLiteral("wellpanel"));
    QCOMPARE(panel->horizonValueText(), QStringLiteral("T72"));
    QCOMPARE(panel->wellValueText(), QStringLiteral("A1"));
    QVERIFY(panel->summaryTitle().contains(QStringLiteral("A1")));

    auto *moreToggle = panel->findChild<QToolButton *>(QStringLiteral("inspectorMoreToggle"));
    QVERIFY(moreToggle);
    moreToggle->click();
    QVERIFY(panel->isMoreExpanded());
    moreToggle->click();
    QVERIFY(!panel->isMoreExpanded());
  }

  void testBottomConsoleDocksTabified() {
    QgisCanvasController canvas(m_ctx);
    PaleoMainWindow win(&canvas, m_ctx->projectSvc(), m_ctx->layerSvc(), m_ctx->toolSvc(),
                        m_ctx->selection());
    win.attachErrorHub(m_ctx->errorHub());
    win.resize(1440, 900);
    win.show();

    QVERIFY(!win.findChild<QDockWidget *>(QStringLiteral("bottomDock")));
    auto *shell = win.workbenchShell();
    auto *tabs = win.findChild<QTabWidget *>(QStringLiteral("bottomTabs"));
    auto *errorPanel = win.findChild<QWidget *>(QStringLiteral("errorHistoryPanel"));
    QVERIFY(shell && tabs && errorPanel);
    QVERIFY(tabs->indexOf(errorPanel) >= 0);
    QVERIFY(!shell->isBottomVisible());

    win.showErrorHistory();
    QCoreApplication::processEvents();
    QVERIFY(shell->isBottomVisible());
    QCOMPARE(tabs->currentWidget(), errorPanel);
    shell->setBottomVisible(false);
  }

  void testPreviewDocIdClassificationStrictPrefix() {
    QgisCanvasController canvas(m_ctx);
    PaleoMainWindow win(&canvas, m_ctx->projectSvc(), m_ctx->layerSvc(), m_ctx->toolSvc(),
                        m_ctx->selection());
    auto *docs = win.findChild<WorkspaceDockDocuments *>();
    QVERIFY(!win.findChild<QWidget *>(QStringLiteral("workspaceContextBar")));
    auto *ctxBar = win.workbenchShell() ? win.workbenchShell()->contextToolbar() : nullptr;
    QVERIFY(docs && ctxBar);

    docs->adoptDocument(QStringLiteral("preview:my_well_report.pdf"), new QWidget(&win),
                        QStringLiteral("well_report"), true);
    docs->openDocument(QStringLiteral("preview:my_well_report.pdf"));
    QCOMPARE(ctxBar->activeViewTypeId(),
             QString::fromLatin1(paleo::workspace::ViewTypeIds::kTable));

    docs->adoptDocument(QStringLiteral("preview:dashboard_export.pdf"), new QWidget(&win),
                        QStringLiteral("dash_export"), true);
    docs->openDocument(QStringLiteral("preview:dashboard_export.pdf"));
    QCOMPARE(ctxBar->activeViewTypeId(),
             QString::fromLatin1(paleo::workspace::ViewTypeIds::kTable));

    docs->adoptDocument(QStringLiteral("preview:model-well:42"), new QWidget(&win),
                        QStringLiteral("W42"), true);
    docs->openDocument(QStringLiteral("preview:model-well:42"));
    QCOMPARE(ctxBar->activeViewTypeId(),
             QString::fromLatin1(paleo::workspace::ViewTypeIds::kWellComposite));

    docs->adoptDocument(QStringLiteral("preview:graph:g1"), new QWidget(&win),
                        QStringLiteral("G1"), true);
    docs->openDocument(QStringLiteral("preview:graph:g1"));
    QCOMPARE(ctxBar->activeViewTypeId(),
             QString::fromLatin1(paleo::workspace::ViewTypeIds::kDataGraph));
  }

  void testCorrelationNonDestructiveDockPolicy() {
    QgisCanvasController canvas(m_ctx);
    PaleoMainWindow win(&canvas, m_ctx->projectSvc(), m_ctx->layerSvc(), m_ctx->toolSvc(),
                        m_ctx->selection());
    win.resize(1440, 900);
    win.show();

    auto *sidebar = win.workbenchShell()->sidebar();
    QVERIFY(sidebar != nullptr);

    win.showPage(QStringLiteral("predict"));
    QVERIFY(win.workbenchShell()->isSidebarVisible());

    win.showPage(QStringLiteral("correlation"));
    QVERIFY2(win.workbenchShell()->isSidebarVisible(), "correlation must not force-hide sidebar");

    win.showPage(QStringLiteral("compose"));
    QVERIFY(win.workbenchShell()->isSidebarVisible());
  }

  void testPreV3bLayoutSchemaMigration() {
    QSettings s(QStringLiteral("paleo"), QStringLiteral("paleo"));
    s.setValue(QStringLiteral("windowState"), QByteArrayLiteral("legacy-pre-v3b"));
    s.setValue(QStringLiteral("windowDockIntent"), QVariantMap{{QStringLiteral("dataListDock"), true}});
    s.setValue(QStringLiteral("ui/workspace/compactRibbon"), false);
    s.remove(QStringLiteral("ui/layout/schemaVersion"));

    QgisCanvasController canvas(m_ctx);
    PaleoMainWindow win(&canvas, m_ctx->projectSvc(), m_ctx->layerSvc(), m_ctx->toolSvc(),
                        m_ctx->selection());
    win.resize(1440, 900);
    win.show();
    win.restoreWindowState();

    QCOMPARE(s.value(QStringLiteral("ui/layout/schemaVersion")).toInt(), 3);
    QVERIFY(win.isWorkbenchShellActive());
    QVERIFY(win.workbenchShell() && win.workbenchShell()->sidebar());
    QVERIFY(win.findChild<QWidget *>(QStringLiteral("dataListPanel")) != nullptr);
    QVERIFY(win.findChild<QWidget *>(QStringLiteral("viewOutlineHost")) != nullptr);
  }

  void testComposite2x2AndCaptureScreenshots() {
    QTemporaryDir project;
    QgisCanvasController canvas(m_ctx);
    PaleoMainWindow win(&canvas, m_ctx->projectSvc(), m_ctx->layerSvc(), m_ctx->toolSvc(),
                        m_ctx->selection());
    const auto closeProj = qScopeGuard([this] { m_ctx->projectSvc()->closeProject(); });

    win.resize(1440, 900);
    win.show();
    win.activateWindow();
    QVERIFY(m_ctx->projectSvc()->createProject(project.filePath(QStringLiteral("visual.qgz"))));
    win.showPage(QStringLiteral("compose"));
    m_ctx->selection()->setActiveHorizon(QStringLiteral("T72"));
    QTest::qWait(80);

    // Light single-view capture
    win.commandDispatcher()->trigger(QStringLiteral("view.theme.dark"),
                                     win.commandDispatcher()->currentContext(),
                                     {{QStringLiteral("checked"), false}});
    captureIfRequested(win, QStringLiteral("v3b_light_single_view.png"));

    // Dark single-view capture
    win.commandDispatcher()->trigger(QStringLiteral("view.theme.dark"),
                                     win.commandDispatcher()->currentContext(),
                                     {{QStringLiteral("checked"), true}});
    captureIfRequested(win, QStringLiteral("v3b_dark_single_view.png"));

    // Switch back to light and open 2x2 geological preset directly into native DockHost
    win.commandDispatcher()->trigger(QStringLiteral("view.theme.dark"),
                                     win.commandDispatcher()->currentContext(),
                                     {{QStringLiteral("checked"), false}});
    win.openCompositePreset(QStringLiteral("preset.well_seismic_joint"));
    QTest::qWait(80);

    auto *docs = win.workspaceDocuments();
    QVERIFY(docs && docs->dockHost());
    auto *shell = win.workbenchShell();
    QVERIFY(shell);

    // Collapse left sidebar to verify 400x300 budget per 2x2 native ADS pane at 1440x900
    shell->setSidebarVisible(false);
    QTest::qWait(80);

    const QString jointMapId = QStringLiteral("preset:preset.well_seismic_joint:joint-map");
    const QString joint3dId = QStringLiteral("preset:preset.well_seismic_joint:joint-3d");
    const QString jointSecId = QStringLiteral("preset:preset.well_seismic_joint:joint-section");
    const QString jointWellId = QStringLiteral("preset:preset.well_seismic_joint:joint-well");
    const QStringList leafIds = {jointMapId, joint3dId, jointSecId, jointWellId};
    auto *mapView = qobject_cast<Map2DView *>(docs->documentContent(jointMapId));
    QVERIFY2(mapView && mapView->host(),
             "joint-map pane must open as a real native DockHost Map2DView");
    QCOMPARE(mapView->viewTypeId(), QString::fromLatin1(paleo::workspace::ViewTypeIds::kMap2D));
    QVERIFY(!mapView->objectName().startsWith(QStringLiteral("viewHostPlaceholder.")));
    const QVariantMap savedMapState = mapView->saveViewState();
    QVERIFY(mapView->syncViewport());
    mapView->setSyncViewport(false);
    QVERIFY(!mapView->syncViewport());
    QVERIFY(mapView->restoreViewState(savedMapState).hasValue());
    QVERIFY(mapView->syncViewport());
    paleo::workspace::ViewLinkageEvent cursorEv;
    cursorEv.kind = paleo::workspace::LinkageEventKind::SpatialCursor;
    cursorEv.channel = mapView->linkageChannel();
    cursorEv.originViewId = QStringLiteral("peer-map-test");
    cursorEv.cursorVisible = true;
    cursorEv.worldX = 1234.5;
    cursorEv.worldY = 6789.0;
    mapView->onLinkageEvent(cursorEv);
    QVERIFY(mapView->statusReadout().cursorText.contains(QStringLiteral("1234.5")));

    paleo::workspace::ViewLinkageEvent vpEv;
    vpEv.kind = paleo::workspace::LinkageEventKind::ViewportSync;
    vpEv.channel = mapView->linkageChannel();
    vpEv.originViewId = QStringLiteral("peer-map-test");
    vpEv.minX = 100.0;
    vpEv.minY = 200.0;
    vpEv.maxX = 1100.0;
    vpEv.maxY = 1200.0;
    mapView->onLinkageEvent(vpEv);
    const QVariantMap afterVp = mapView->saveViewState();
    QVERIFY(afterVp.value(QStringLiteral("hasExtent")).toBool());

    auto *s3dView = qobject_cast<seismic::Seismic3DView *>(docs->documentContent(joint3dId));
    QVERIFY2(s3dView && s3dView->panel(),
             "joint-3d pane must open as a real native DockHost Seismic3DView");
    QCOMPARE(s3dView->viewTypeId(), QString::fromLatin1(paleo::workspace::ViewTypeIds::kSeismic3D));
    QVERIFY(!s3dView->objectName().startsWith(QStringLiteral("viewHostPlaceholder.")));
    const QVariantMap savedS3d = s3dView->saveViewState();
    QVERIFY(s3dView->restoreViewState(savedS3d).hasValue());
    paleo::workspace::ViewLinkageEvent twtEv;
    twtEv.kind = paleo::workspace::LinkageEventKind::LocationFocus;
    twtEv.channel = s3dView->linkageChannel();
    twtEv.originViewId = QStringLiteral("peer-s3d-test");
    twtEv.hasTwtMs = true;
    twtEv.twtMs = 1520.5;
    s3dView->onLinkageEvent(twtEv);
    QVERIFY(s3dView->statusReadout().cursorText.contains(QStringLiteral("1520.5")));

    auto *wellView = qobject_cast<WellComposite::WellCompositeView *>(docs->documentContent(jointWellId));
    QVERIFY2(wellView && wellView->panel() && wellView->editSession(),
             "joint-well pane must open as a real native DockHost WellCompositeView");
    QCOMPARE(wellView->viewTypeId(), QString::fromLatin1(paleo::workspace::ViewTypeIds::kWellComposite));
    const QVariantMap savedState = wellView->saveViewState();
    QVERIFY(wellView->restoreViewState(savedState).hasValue());
    wellView->setReadOnly(true);
    QVERIFY(wellView->isReadOnly());
    wellView->setReadOnly(false);
    QVERIFY(!wellView->isReadOnly());
    paleo::workspace::DataItemRef missingWell;
    missingWell.kind = QString::fromLatin1(paleo::workspace::DataItemKinds::kModelWell);
    missingWell.id = QStringLiteral("999999");
    QVERIFY(wellView->bindPrimary(missingWell).hasValue());
    QCOMPARE(wellView->primaryItem(), missingWell);

    // Direct hook contract check: loadWellData receives bound DataItemRef and updates title.
    WellComposite::WellCompositeViewHooks hookTest;
    paleo::workspace::DataItemRef observedRef;
    hookTest.loadWellData = [&observedRef](WellComposite::WellCompositePanel *panel,
                                           const paleo::workspace::DataItemRef &item) {
      observedRef = item;
      WellComposite::CurveData gr;
      gr.name = QStringLiteral("GR");
      gr.unit = QStringLiteral("API");
      gr.depths = {100.0f, 101.0f, 102.0f};
      gr.values = {50.0f, 65.0f, 70.0f};
      gr.minScale = 0.0f;
      gr.maxScale = 150.0f;
      (void)panel->loadLasCurves(QStringLiteral("Well-Hook-Test"), {gr});
    };
    WellComposite::WellCompositeView hookView(QStringLiteral("well_hook_test"), hookTest);
    QVERIFY(hookView.bindPrimary(missingWell).hasValue());
    QCOMPARE(observedRef, missingWell);
    QCOMPARE(hookView.title(), QStringLiteral("Well-Hook-Test"));
    for (const QString &id : leafIds) {
      QWidget *w = docs->documentContent(id);
      QVERIFY2(w && w->width() >= 400 && w->height() >= 300,
               qPrintable(QStringLiteral("pane %1 size=%2x%3")
                              .arg(id)
                              .arg(w ? w->width() : 0)
                              .arg(w ? w->height() : 0)));
    }

    // Focus a specific native DockHost view and verify context bar & outline host sync
    QVERIFY(docs->activateOpenView(joint3dId, {}));
    QCoreApplication::processEvents();
    auto *outline = win.findChild<ViewOutlineHost *>(QStringLiteral("viewOutlineHost"));
    QVERIFY(outline && !outline->isCompositePaneContext());

    // 状态栏只跟随聚焦窗格：非活跃 Map2D 窗格的读数不得覆盖当前视图读数；
    // 井视图隐藏的读数标签在同频道 MD 联动事件到来时应重新显示。
    auto *statusCtrl = win.findChild<WorkspaceStatusBarController *>();
    QVERIFY(statusCtrl);
    QVERIFY(docs->activateOpenView(jointSecId, {}));
    QCoreApplication::processEvents();
    QCOMPARE(statusCtrl->activeViewTypeId(),
             QString::fromLatin1(paleo::workspace::ViewTypeIds::kSeismicSection));
    auto *mapPane = qobject_cast<Map2DView *>(docs->documentContent(jointMapId));
    QVERIFY(mapPane);
    paleo::workspace::ViewLinkageEvent remoteCursor;
    remoteCursor.kind = paleo::workspace::LinkageEventKind::SpatialCursor;
    remoteCursor.channel = paleo::workspace::LinkageChannel::A;
    remoteCursor.originViewId = QStringLiteral("peer-map-status");
    remoteCursor.cursorVisible = true;
    remoteCursor.worldX = 765432.0;
    remoteCursor.worldY = 123456.0;
    mapPane->onLinkageEvent(remoteCursor);
    QVERIFY(!statusCtrl->viewMetricsLabel()->text().contains(QStringLiteral("765432")));

    QVERIFY(docs->activateOpenView(jointWellId, {}));
    QCoreApplication::processEvents();
    QCOMPARE(statusCtrl->activeViewTypeId(),
             QString::fromLatin1(paleo::workspace::ViewTypeIds::kWellComposite));
    QVERIFY(statusCtrl->viewMetricsLabel()->isHidden());
    paleo::workspace::ViewLinkageEvent mdEvent;
    mdEvent.kind = paleo::workspace::LinkageEventKind::SpatialCursor;
    mdEvent.channel = paleo::workspace::LinkageChannel::A;
    mdEvent.originViewId = QStringLiteral("peer-well-status");
    mdEvent.hasMdMeters = true;
    mdEvent.mdMeters = 1234.5;
    statusCtrl->updateFromLinkageEvent(mdEvent);
    QVERIFY(!statusCtrl->viewMetricsLabel()->isHidden());
    QVERIFY(statusCtrl->viewMetricsLabel()->text().contains(QStringLiteral("MD 1234.50 m")));
    QVERIFY(docs->activateOpenView(joint3dId, {}));
    QCoreApplication::processEvents();

    // Show inspector and left nav cleanly for rich composite screenshots
    shell->setSidebarVisible(true);
    win.openWorkspaceInspector();
    m_ctx->selection()->setSelection({QStringLiteral("A1")}, QStringLiteral("wellpanel"));
    QTest::qWait(80);
    captureIfRequested(win, QStringLiteral("v3b_light_composite_2x2.png"));

    win.commandDispatcher()->trigger(QStringLiteral("view.theme.dark"),
                                     win.commandDispatcher()->currentContext(),
                                     {{QStringLiteral("checked"), true}});
    captureIfRequested(win, QStringLiteral("v3b_dark_composite_2x2.png"));
  }

  void testCrosswellCompositeLiveViews() {
    QTemporaryDir project;
    QgisCanvasController canvas(m_ctx);
    PaleoMainWindow win(&canvas, m_ctx->projectSvc(), m_ctx->layerSvc(), m_ctx->toolSvc(),
                        m_ctx->selection());
    const auto closeProj = qScopeGuard([this] { m_ctx->projectSvc()->closeProject(); });
    win.resize(1440, 900);
    win.show();
    QVERIFY(m_ctx->projectSvc()->createProject(project.filePath(QStringLiteral("crosswell.qgz"))));
    win.openCompositePreset(QStringLiteral("preset.crosswell_stratigraphy"));
    QTest::qWait(80);

    auto *docs = win.workspaceDocuments();
    QVERIFY(docs);
    auto *mapView = qobject_cast<Map2DView *>(docs->documentContent(QStringLiteral("preset:preset.crosswell_stratigraphy:corr-map")));
    auto *secView = qobject_cast<WellSectionView *>(docs->documentContent(QStringLiteral("preset:preset.crosswell_stratigraphy:corr-section")));
    auto *wellView = qobject_cast<WellComposite::WellCompositeView *>(docs->documentContent(QStringLiteral("preset:preset.crosswell_stratigraphy:corr-well")));
    QVERIFY2(mapView && secView && wellView,
             "preset.crosswell_stratigraphy must open 3 real native DockHost IPaleoView panes with zero placeholders");
    QVERIFY(secView->panel() != nullptr);
    QCOMPARE(secView->viewTypeId(), QString::fromLatin1(paleo::workspace::ViewTypeIds::kWellSection));
    const QVariantMap saved = secView->saveViewState();
    QVERIFY(secView->restoreViewState(saved).hasValue());
  }

  void testDataTableViewContract() {
    paleo::workspace::ViewLinkageHub hub;
    DataTableViewHooks hooks;
    hooks.linkageHub = &hub;
    hooks.loadTable = [](const paleo::workspace::DataItemRef &) {
      TableDataPayload p;
      p.ok = true;
      p.title = QStringLiteral("Well Heads");
      p.selectionDomain = QStringLiteral("wellpanel");
      p.idColumn = 0;
      p.headers = {QStringLiteral("Well"), QStringLiteral("X")};
      p.rows = {{QStringLiteral("A2"), QStringLiteral("200.5")},
                {QStringLiteral("A1"), QStringLiteral("100.0")}};
      return p;
    };
    DataTableView view(QStringLiteral("table_test"), hooks);
    view.setLinkageChannel(paleo::workspace::LinkageChannel::A);
    paleo::workspace::DataItemRef ref;
    ref.kind = QString::fromLatin1(paleo::workspace::DataItemKinds::kCatalogAsset);
    ref.id = QStringLiteral("ast-wh");
    QVERIFY(view.bindPrimary(ref).hasValue());
    QCOMPARE(view.title(), QStringLiteral("Well Heads"));
    QCOMPARE(view.tableWidget()->rowCount(), 2);
    QVERIFY(view.statusReadout().primaryMetrics.contains(QStringLiteral("2")));

    paleo::workspace::ViewLinkageEvent sel;
    sel.kind = paleo::workspace::LinkageEventKind::SelectionSync;
    sel.channel = paleo::workspace::LinkageChannel::A;
    sel.originViewId = QStringLiteral("peer-map");
    sel.selectionDomain = QStringLiteral("wellpanel");
    sel.selectedIds = {QStringLiteral("A1")};
    view.onLinkageEvent(sel);
    QCOMPARE(view.tableWidget()->selectionModel()->selectedRows().size(), 1);

    // 多选回放：远端多个 ID 必须同时保留选中，不能被逐行 selectRow 清成最后一行。
    paleo::workspace::ViewLinkageEvent multi;
    multi.kind = paleo::workspace::LinkageEventKind::SelectionSync;
    multi.channel = paleo::workspace::LinkageChannel::A;
    multi.originViewId = QStringLiteral("peer-map");
    multi.selectionDomain = QStringLiteral("wellpanel");
    multi.selectedIds = {QStringLiteral("A1"), QStringLiteral("A2")};
    view.onLinkageEvent(multi);
    QCOMPARE(view.tableWidget()->selectionModel()->selectedRows().size(), 2);
    const QVariantMap st = view.saveViewState();
    QVERIFY(view.restoreViewState(st).hasValue());
  }

  void testImageOfficeAndStratigraphyViewsContract() {
    QTemporaryDir tmp;
    const QString pngPath = tmp.filePath(QStringLiteral("ref.png"));
    QImage sample(64, 32, QImage::Format_ARGB32);
    sample.fill(PaleoTheme::tokens().primary);
    QVERIFY(sample.save(pngPath));

    ImageRefViewHooks imgHooks;
    imgHooks.resolveImage = [pngPath](const paleo::workspace::DataItemRef &) {
      return ImageRefPayload{true, QStringLiteral("RefMap"), pngPath, {}};
    };
    ImageRefView imgView(QStringLiteral("img_test"), imgHooks);
    paleo::workspace::DataItemRef imgRef;
    imgRef.kind = QString::fromLatin1(paleo::workspace::DataItemKinds::kCatalogAsset);
    imgRef.id = QStringLiteral("ast-img");
    QVERIFY(imgView.bindPrimary(imgRef).hasValue());
    QCOMPARE(imgView.title(), QStringLiteral("RefMap"));
    QVERIFY(imgView.statusReadout().primaryMetrics.contains(QStringLiteral("64×32")));
    const QVariantMap imgState = imgView.saveViewState();
    QVERIFY(imgView.restoreViewState(imgState).hasValue());

    OfficeDocumentViewHooks offHooks;
    offHooks.resolveDocument = [](const paleo::workspace::DataItemRef &) {
      return OfficeDocumentPayload{false, QStringLiteral("Report"), {}, {}, {}, QStringLiteral("missing")};
    };
    OfficeDocumentView offView(QStringLiteral("office_test"), offHooks);
    QVERIFY(offView.bindPrimary(imgRef).hasValue());
    QCOMPARE(offView.title(), QStringLiteral("Report"));
    QVERIFY(offView.statusReadout().primaryMetrics.contains(QStringLiteral("missing")));

    StratigraphyCorrView stratView(QStringLiteral("strat_test"), {});
    QCOMPARE(stratView.viewTypeId(),
             QString::fromLatin1(paleo::workspace::ViewTypeIds::kStratigraphyCorr));
    QVERIFY(stratView.bindPrimary(imgRef).hasValue());
    QCOMPARE(stratView.primaryItem(), imgRef);
  }

  void map2DSourceSinkBindingNonPreemptiveAndWellCompositeFootprint() {
    using namespace paleo::workspace;
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    QgisProjectService projectSvc;
    QVERIFY(projectSvc.createProject(tmp.filePath(QStringLiteral("m2d_ss.qgz"))));
    const auto cleanupProj = qScopeGuard([&] { projectSvc.project()->clear(); });

    ViewLinkageHub hub;
    QgisCanvasController refCanvas;
    QgsMapCanvas *c = refCanvas.canvas();
    QVERIFY(c != nullptr);
    auto *activeTool = new QgsMapToolPan(c);
    refCanvas.setMapTool(activeTool);

    Map2DViewHooks mHooks;
    mHooks.projectSvc = &projectSvc;
    mHooks.referenceCanvasCtl = &refCanvas;
    mHooks.linkageHub = &hub;
    auto factory = createMap2DViewFactory(mHooks);
    bool hasPrimary = false;
    bool hasOverlay = false;
    for (const auto &b : factory->descriptor().bindings) {
      if (b.dataKind == QLatin1String(DataItemKinds::kCatalogAsset) &&
          b.assetType == QLatin1String("source_sink_system")) {
        if (b.role == ViewBindingRole::Primary) hasPrimary = true;
        if (b.role == ViewBindingRole::Overlay) hasOverlay = true;
      }
    }
    QVERIFY(hasPrimary && hasOverlay);

    ViewOpenRequest req;
    req.preferredViewTypeId = QString::fromLatin1(ViewTypeIds::kMap2D);
    req.primaryItem = {QString::fromLatin1(DataItemKinds::kCatalogAsset),
                       QStringLiteral("ss-asset-1"), {}, {}};
    req.linkageChannel = LinkageChannel::A;
    auto created = factory->createView(req, nullptr);
    QVERIFY(created && created.value());
    QCOMPARE(refCanvas.activeTool(), static_cast<QgsMapTool *>(activeTool));
    delete created.value()->widget();

    // WellCompositeView publishes well_anchor companion point and removes on destroy.
    SpatialCompanionLayerRegistry reg(&projectSvc);
    connect(&hub, &ViewLinkageHub::footprintUpserted,
            &reg, &SpatialCompanionLayerRegistry::upsertFootprint);
    connect(&hub, &ViewLinkageHub::footprintRemoved,
            &reg, &SpatialCompanionLayerRegistry::removeFootprint);

    QString anchorId;
    {
      WellComposite::WellCompositeViewHooks wHooks;
      wHooks.linkageHub = &hub;
      wHooks.resolveWellLocation = [](const DataItemRef &item, QString *wellId,
                                      QString *wellName, QPointF *pt, QString *crs) {
        if (item.id != QLatin1String("42")) return false;
        if (wellId) *wellId = QStringLiteral("ent-w42");
        if (wellName) *wellName = QStringLiteral("HZ-42");
        if (pt) *pt = QPointF(345.0, 678.0);
        if (crs) *crs = QStringLiteral("EPSG:4326");
        return true;
      };
      WellComposite::WellCompositeView wView(QStringLiteral("wc-test-42"), wHooks);
      DataItemRef wellRef{QString::fromLatin1(DataItemKinds::kModelWell),
                          QStringLiteral("42"), {}, {}};
      QVERIFY(wView.bindPrimary(wellRef).hasValue());
      anchorId = reg.companionLayerId(QStringLiteral("wc-test-42"),
                                      QStringLiteral("well_anchor"));
      QVERIFY(!anchorId.isEmpty());
      auto *vl = qobject_cast<QgsVectorLayer *>(projectSvc.project()->mapLayer(anchorId));
      QVERIFY(vl && vl->geometryType() == Qgis::GeometryType::Point &&
              vl->featureCount() == 1);
      QCOMPARE(vl->crs().authid(), QStringLiteral("EPSG:4326"));
      QgsFeature feat;
      QVERIFY(vl->getFeatures().nextFeature(feat));
      QCOMPARE(feat.attribute(QStringLiteral("wellId")).toString(), QStringLiteral("ent-w42"));
      QVERIFY(qAbs(feat.geometry().asPoint().x() - 345.0) < 1e-6);
      QVERIFY(qAbs(feat.geometry().asPoint().y() - 678.0) < 1e-6);
    }
    QVERIFY(projectSvc.project()->mapLayer(anchorId) == nullptr);
  }

  void workbenchChromeLifecycleAndStateSync() {
    using namespace paleo::chrome;
    using namespace paleo::workspace;

    bool cmdEnabled = false;
    WorkbenchCommandBridge bridge;
    bridge.queryState = [&cmdEnabled](const QString &) {
      paleo::command::CommandState st;
      st.enabled = cmdEnabled;
      st.reason = cmdEnabled ? QString() : QStringLiteral("disabled-reason");
      return st;
    };

    // L4-01 + L4-05: setLayoutPresets and repeated rebuildCommands leave no dangling/leaked QActions.
    WorkbenchTitleBar titleBar;
    titleBar.rebuildCommands(bridge);
    titleBar.setLayoutPresets({{QStringLiteral("preset.a"), QStringLiteral("Preset A")}});
    titleBar.syncCommandStates(bridge);
    const int afterPresetsActions = titleBar.findChildren<QAction *>().size();
    titleBar.rebuildCommands(bridge);
    QCOMPARE(titleBar.findChildren<QAction *>().size(), afterPresetsActions);

    // F8-8: 工程菜单底图镜像子菜单随重建回收，不得每次 rebuild 遗留一个 QMenu。
    {
      QMenu basemapSource;
      basemapSource.addAction(QStringLiteral("OSM"));
      titleBar.setOnlineBasemapMenu(&basemapSource);
      titleBar.rebuildCommands(bridge);
      const int menusAfterBasemap = titleBar.findChildren<QMenu *>().size();
      QVERIFY(menusAfterBasemap > 2);
      titleBar.rebuildCommands(bridge);
      titleBar.rebuildCommands(bridge);
      QCOMPARE(titleBar.findChildren<QMenu *>().size(), menusAfterBasemap);
    }

    // L4-03: syncCommandActionState restores original tooltip when re-enabled.
    QAction tipAct(QStringLiteral("Test"));
    tipAct.setProperty("paleoCommandId", QStringLiteral("edit.undo"));
    tipAct.setToolTip(QStringLiteral("base-tooltip"));
    cmdEnabled = false;
    syncCommandActionState(&tipAct, bridge);
    QCOMPARE(tipAct.toolTip(), QStringLiteral("disabled-reason"));
    cmdEnabled = true;
    syncCommandActionState(&tipAct, bridge);
    QCOMPARE(tipAct.toolTip(), QStringLiteral("base-tooltip"));

    // L4-04 + L4-05: setEditState respects viewTypeId and preserves isEditing(); rebuildCommands does not leak.
    WorkbenchContextToolbar ctxBar;
    ctxBar.rebuildCommands(bridge);
    const int ctxInitialActions = ctxBar.findChildren<QAction *>().size();
    ctxBar.rebuildCommands(bridge);
    QCOMPARE(ctxBar.findChildren<QAction *>().size(), ctxInitialActions);
    ctxBar.setViewContext(QStringLiteral("compose"), QString::fromLatin1(ViewTypeIds::kSeismic3D), true);
    ctxBar.setEditState(true, false);
    QVERIFY(ctxBar.isEditing());
    QVERIFY(!ctxBar.isEditToolsVisible());
    ctxBar.setViewContext(QStringLiteral("compose"), QString::fromLatin1(ViewTypeIds::kMap2D), true);
    QVERIFY(ctxBar.isEditing());
    QVERIFY(ctxBar.isEditToolsVisible());

    // L4-08: Map2DView context tool strip sync button stays bidirectionally synced.
    Map2DView mapView(QStringLiteral("map2d-sync-test"), Map2DViewHooks{});
    QWidget host;
    QWidget *strip = mapView.createContextToolWidget(&host);
    QVERIFY(strip != nullptr);
    auto *ctxSyncBtn = strip->findChild<QToolButton *>(QStringLiteral("map2dCtxSyncBtn"));
    QVERIFY(ctxSyncBtn != nullptr);
    QCOMPARE(ctxSyncBtn->isChecked(), mapView.syncViewport());
    mapView.setSyncViewport(false);
    QVERIFY(!ctxSyncBtn->isChecked());
    ctxSyncBtn->setChecked(true);
    QVERIFY(mapView.syncViewport());
  }
};

int main(int argc, char *argv[]) {
  if (qgetenv("QT_QPA_PLATFORM").isEmpty()) {
    qputenv("QT_QPA_PLATFORM", "offscreen");
  }
  static QTemporaryDir settingsDir;
  QSettings::setDefaultFormat(QSettings::IniFormat);
  QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, settingsDir.path());
  AppContext ctx(QStringLiteral("/usr"));
  if (!ctx.ready()) {
    qFatal("AppContext failed to initialize the QGIS runtime");
  }
  TestShellRedesignBudget tc(&ctx);
  return QTest::qExec(&tc, argc, argv);
}

#include "tst_shell_redesign_budget.moc"

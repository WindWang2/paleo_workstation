// 层：测试壳
#include <QtTest>

#include <QApplication>
#include <QComboBox>
#include <QDir>
#include <QListWidget>
#include <QMenu>
#include <QRegularExpression>
#include <QScopeGuard>
#include <QScrollArea>
#include <QSettings>
#include <QTemporaryDir>
#include <QToolButton>
#include <QTreeWidget>
#include <QUndoCommand>
#include <QUndoStack>

#include "app/appcontext.h"
#include "domain/seismic/seismicsectionobject.h"
#include "qgis/qgiscanvascontroller.h"
#include "qgis/qgisprojectservice.h"
#include "services/workspace/viewdescriptor.h"
#include "ui/chrome/windowframebridge.h"
#include "ui/chrome/workbenchcontexttoolbar.h"
#include "ui/chrome/workbenchinspector.h"
#include "ui/chrome/workbenchshell.h"
#include "ui/chrome/workbenchsidebar.h"
#include "ui/chrome/workbenchtitlebar.h"
#include "ui/crossplot/crossplotview.h"
#include "linkage/viewlinkagehub.h"
#include "services/previewdoc.h"
#include "ui/datapreview/dashboardview.h"
#include "ui/host/viewregistry.h"
#include "ui/pages/composepage.h"
#include "ui/pages/datagraphview.h"
#include "ui/paleomainwindow.h"
#include "ui/paleotheme.h"
#include "ui/seismic3d/seismic3dview.h"
#include "ui/seismic3d/seismic3dviewpanel.h"
#include "ui/seismicsection/seismicsectionview.h"
#include "ui/wellcomposite/wellcompositeview.h"
#include "ui/wellsection/fenceview.h"
#include "ui/wellsection/wellsectionview.h"
#include "ui/workspace/map2dview.h"
#include "ui/workspace/viewoutlinehost.h"
#include "ui/workspacedockdocuments.h"
#include "workflow/commanddispatcher.h"
#include "workflow/seismicsectionobjectcontroller.h"
#include "workflow/workspace/workspacesessionservice.h"

using namespace paleo::chrome;
using namespace paleo::workspace;

class TestWorkbenchP5Views : public QObject {
  Q_OBJECT
public:
  explicit TestWorkbenchP5Views(AppContext *ctx) : m_ctx(ctx) {}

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
    QTest::qWait(80);
    const QString outPath = QDir(dir).filePath(fileName);
    QVERIFY2(win.grab().save(outPath), qPrintable(outPath));
    qInfo() << "Saved P5 screenshot:" << outPath;
  }

  void attachMinimalWorkflows(PaleoMainWindow &win) {
    win.attachWorkflows(nullptr, nullptr, nullptr, nullptr, nullptr, nullptr,
                        nullptr, nullptr, nullptr, nullptr, nullptr);
  }

private slots:
  void initTestCase() { QVERIFY2(m_ctx->ready(), "AppContext failed to initialize QgisRuntime"); }
  void init() { resetEnvAndSettings(); }
  void cleanup() {
    QSettings(QStringLiteral("paleo"), QStringLiteral("paleo")).clear();
  }

  void batch1MappingComposeInspectorAndPresets() {
    QTemporaryDir project;
    QgisCanvasController canvas(m_ctx);
    PaleoMainWindow win(&canvas, m_ctx->projectSvc(), m_ctx->layerSvc(),
                        m_ctx->toolSvc(), m_ctx->selection());
    const auto closeProj = qScopeGuard([this] { m_ctx->projectSvc()->closeProject(); });
    attachMinimalWorkflows(win);
    QVERIFY(m_ctx->projectSvc()->createProject(project.filePath(QStringLiteral("b1.qgz"))));
    win.resize(1440, 900);
    win.show();
    win.showPage(QStringLiteral("compose"));
    QCoreApplication::processEvents();

    auto *shell = win.workbenchShell();
    QVERIFY(shell != nullptr);
    QVERIFY(shell->inspector()->findChild<QScrollArea *>(QStringLiteral("workbenchTaskScroll")) == nullptr);

    auto *layoutBtn = shell->titleBar()->findChild<QToolButton *>(QStringLiteral("workbenchLayoutButton"));
    QVERIFY(layoutBtn && layoutBtn->menu());
    QStringList presetTexts;
    for (QAction *a : layoutBtn->menu()->actions())
      if (!a->isSeparator() && !a->text().isEmpty())
        presetTexts << a->text();
    const auto builtins = WorkspaceSessionService::builtinPresets();
    for (const auto &p : builtins)
      QVERIFY2(presetTexts.contains(p.name), qPrintable(p.name));

    emit shell->inspector()->taskSelected(QStringLiteral("compose.thicknessChain"),
                                          QStringLiteral("生成等厚图"), true);
    QCoreApplication::processEvents();
    QVERIFY(shell->isInspectorVisible());
    auto *compose = win.findChild<ComposePage *>();
    QVERIFY(compose != nullptr);
    auto *rightHost = win.findChild<QWidget *>(QStringLiteral("rightPanelHost"));
    QVERIFY(rightHost != nullptr);
    QVERIFY2(rightHost->width() >= 250, qPrintable(QString::number(rightHost->width())));
    QVERIFY2(compose->width() >= 250 && compose->width() <= 340,
             qPrintable(QString::number(compose->width())));
    captureIfRequested(win, QStringLiteral("p5_light_batch1_compose_320.png"));

    shell->contextToolbar()->setEditState(true, false);
    QCoreApplication::processEvents();
    auto *ctxScroll = shell->contextToolbar()->findChild<QScrollArea *>(QStringLiteral("workbenchContextScroll"));
    auto *ctxLeft = shell->contextToolbar()->findChild<QWidget *>(QStringLiteral("workbenchContextLeftHost"));
    QVERIFY2(ctxLeft->width() <= ctxScroll->viewport()->width(),
             qPrintable(QStringLiteral("%1 > %2").arg(ctxLeft->width()).arg(ctxScroll->viewport()->width())));
    captureIfRequested(win, QStringLiteral("p5_light_batch1_edit_toolbar.png"));
    shell->contextToolbar()->setEditState(false, false);

    win.openCompositePreset(QStringLiteral("preset.paleo_multi_evidence"));
    QCoreApplication::processEvents();
    auto *docs = win.workspaceDocuments();
    QVERIFY(docs && docs->dockHost());
    bool foundMap = false;
    for (const QString &docId : docs->documentNames()) {
      if (auto *mv = qobject_cast<Map2DView *>(docs->documentContent(docId))) {
        foundMap = true;
        QVERIFY(!mv->isEmbeddedToolbarVisible());
      }
    }
    QVERIFY(foundMap);
    QVERIFY(shell->contextToolbar()->isViewToolsVisible());
    if (auto *subBar = shell->contextToolbar()->findChild<QWidget *>(QStringLiteral("subIntervalSelectorBar")))
      QVERIFY2(!subBar->property("paleo.wrapped").toBool(), "SubIntervalSelectorBar must stay single-row in context toolbar");

    win.commandDispatcher()->trigger(QStringLiteral("view.theme.dark"),
                                     win.commandDispatcher()->currentContext(),
                                     {{QStringLiteral("checked"), true}});
    QCoreApplication::processEvents();
    for (const char *listName : {"layoutLibraryList", "factorList"}) {
      auto *lw = compose->findChild<QListWidget *>(QLatin1String(listName));
      QVERIFY2(lw && lw->viewport(), listName);
      const QImage img = lw->viewport()->grab().toImage();
      QVERIFY(!img.isNull());
      const QColor c = img.pixelColor(img.width() / 2, img.height() / 2);
      QVERIFY2(c.lightness() < 80,
               qPrintable(QStringLiteral("%1 dark viewport expected dark, got %2 (L=%3)")
                              .arg(QLatin1String(listName), c.name()).arg(c.lightness())));
    }
    captureIfRequested(win, QStringLiteral("p5_dark_batch1_multi_evidence.png"));
  }

  void batch2SeismicViewsAndOutlineSync() {
    QTemporaryDir project;
    QgisCanvasController canvas(m_ctx);
    PaleoMainWindow win(&canvas, m_ctx->projectSvc(), m_ctx->layerSvc(),
                        m_ctx->toolSvc(), m_ctx->selection());
    const auto closeProj = qScopeGuard([this] { m_ctx->projectSvc()->closeProject(); });
    attachMinimalWorkflows(win);
    QVERIFY(m_ctx->projectSvc()->createProject(project.filePath(QStringLiteral("b2.qgz"))));
    win.resize(1440, 900);
    win.show();
    win.openCompositePreset(QStringLiteral("preset.well_seismic_joint"));
    QCoreApplication::processEvents();

    auto *docs = win.workspaceDocuments();
    QVERIFY(docs && docs->dockHost());
    auto *s3d = qobject_cast<seismic::Seismic3DView *>(
        docs->documentContent(QStringLiteral("preset:preset.well_seismic_joint:joint-3d")));
    QVERIFY(s3d != nullptr);
    QVERIFY(!s3d->isEmbeddedChromeVisible());
    captureIfRequested(win, QStringLiteral("p5_light_batch2_seismic_joint.png"));

    // Verify Seismic3DView context tools + outline sync + save/restore state
    QWidget ctxHost;
    QScopedPointer<QWidget> s3dTools(s3d->createContextToolWidget(&ctxHost));
    QVERIFY(s3dTools != nullptr);
    auto *ilBtn = s3dTools->findChild<QToolButton *>(QStringLiteral("s3dCtxIl"));
    QVERIFY(ilBtn != nullptr);
    const bool beforeIl = s3d->panel()->isSliceVisibleFromHost(seismic::SeismicSliceSlot::Inline);
    ilBtn->setChecked(!beforeIl);
    QCOMPARE(s3d->panel()->isSliceVisibleFromHost(seismic::SeismicSliceSlot::Inline), !beforeIl);

    auto *outlineHost = win.findChild<ViewOutlineHost *>();
    QVERIFY(outlineHost != nullptr);
    outlineHost->setActiveView(QString::fromLatin1(ViewTypeIds::kSeismic3D), QStringLiteral("三维地震"), true);
    QVERIFY(outlineHost->outlineTree()->topLevelItemCount() >= 5);

    QVariantMap s3dState = s3d->saveViewState();
    s3dState.insert(QStringLiteral("wellLabelsVisible"), false);
    QVERIFY(s3d->restoreViewState(s3dState).hasValue());
    QCOMPARE(s3d->panel()->wellLabelsVisible(), false);

    // Verify SeismicSectionView context tools + undo/redo + readOnly sync
    paleo::seismicobj::SeismicSectionObjectController secCtl;
    paleo::seismicobj::SeismicSectionObject sec;
    sec.id = QStringLiteral("sec-p5");
    sec.name = QStringLiteral("测线 L1");
    sec.lineCode = QStringLiteral("L1");
    sec.profile.traceCount = 32;
    QVERIFY(secCtl.createSection(sec).hasValue());
    seismic::SeismicSectionView secView(QStringLiteral("seismic_section:test"), &secCtl);
    secView.bindSectionId(sec.id);
    secView.setEmbeddedToolbarVisible(false);
    QVERIFY(!secView.isEmbeddedToolbarVisible());
    QScopedPointer<QWidget> secTools(secView.createContextToolWidget(&ctxHost));
    QVERIFY(secTools != nullptr);
    auto *ptBtn = secTools->findChild<QToolButton *>(QStringLiteral("ssvCtxPointMode"));
    auto *undoBtn = secTools->findChild<QToolButton *>(QStringLiteral("ssvCtxUndo"));
    QVERIFY(ptBtn && undoBtn);
    QVERIFY(!undoBtn->isEnabled());
    secView.undoStack()->push(new QUndoCommand(QStringLiteral("Add marker")));
    QVERIFY(undoBtn->isEnabled());
    secView.setReadOnly(true);
    QVERIFY(!ptBtn->isEnabled());
    QVERIFY(!undoBtn->isEnabled());
    secView.setReadOnly(false);
    QVERIFY(ptBtn->isEnabled());
    QVERIFY(undoBtn->isEnabled());

    QVariantMap secState = secView.saveViewState();
    secState.insert(QStringLiteral("colorMap"), 2);
    secState.insert(QStringLiteral("displayMode"), 1);
    QVERIFY(secView.restoreViewState(secState).hasValue());
    QCOMPARE(secView.saveViewState().value(QStringLiteral("colorMap")).toInt(), 2);
    QCOMPARE(secView.saveViewState().value(QStringLiteral("displayMode")).toInt(), 1);
  }

  void batch3WellAndStratigraphyWorkflow() {
    QTemporaryDir project;
    QgisCanvasController canvas(m_ctx);
    PaleoMainWindow win(&canvas, m_ctx->projectSvc(), m_ctx->layerSvc(),
                        m_ctx->toolSvc(), m_ctx->selection());
    const auto closeProj = qScopeGuard([this] { m_ctx->projectSvc()->closeProject(); });
    attachMinimalWorkflows(win);
    QVERIFY(m_ctx->projectSvc()->createProject(project.filePath(QStringLiteral("b3.qgz"))));
    win.resize(1440, 900);
    win.show();
    win.openCompositePreset(QStringLiteral("preset.crosswell_stratigraphy"));
    QCoreApplication::processEvents();

    auto *docs = win.workspaceDocuments();
    QVERIFY(docs && docs->dockHost());
    auto *wc = qobject_cast<WellComposite::WellCompositeView *>(
        docs->documentContent(QStringLiteral("preset:preset.crosswell_stratigraphy:corr-well")));
    auto *ws = qobject_cast<WellSectionView *>(
        docs->documentContent(QStringLiteral("preset:preset.crosswell_stratigraphy:corr-section")));
    QVERIFY(wc && ws);
    QVERIFY(!wc->isEmbeddedChromeVisible());
    QVERIFY(wc->findChild<QWidget *>(QStringLiteral("wellCompositeTopBar")) != nullptr);
    QVERIFY(!ws->isEmbeddedToolbarVisible());
    captureIfRequested(win, QStringLiteral("p5_light_batch3_crosswell.png"));

    QWidget ctxHost;
    QScopedPointer<QWidget> wcTools(wc->createContextToolWidget(&ctxHost));
    QScopedPointer<QWidget> wsTools(ws->createContextToolWidget(&ctxHost));
    QVERIFY(wcTools && wcTools->findChild<QComboBox *>(QStringLiteral("wcCtxScale")));
    QVERIFY(wsTools && wsTools->findChild<QToolButton *>(QStringLiteral("wsCtxWells")));

    QVariantMap wcState = wc->saveViewState();
    wcState.insert(QStringLiteral("wellName"), QStringLiteral("W-1"));
    wcState.insert(QStringLiteral("depthFeet"), true);
    QVERIFY(wc->restoreViewState(wcState).hasValue());
    QCOMPARE(wc->saveViewState().value(QStringLiteral("depthFeet")).toBool(), true);

    auto *outlineHost = win.findChild<ViewOutlineHost *>();
    QVERIFY(outlineHost != nullptr);
    outlineHost->setActiveView(QString::fromLatin1(ViewTypeIds::kWellSection), QStringLiteral("连井剖面"), true);
    QVERIFY(outlineHost->outlineTree()->topLevelItemCount() >= 2);

    win.showPage(QStringLiteral("correlation"));
    QCoreApplication::processEvents();
    QVERIFY(!win.workbenchShell()->contextToolbar()->isSpatialSlotVisible());
    auto *stratPlaceholder =
        win.findChild<QWidget *>(QStringLiteral("stratigraphyUnavailablePlaceholder"));
    QVERIFY2(stratPlaceholder && stratPlaceholder->isVisible() &&
                 stratPlaceholder->autoFillBackground(),
             "Correlation page must show opaque placeholder when workflow is null");
    captureIfRequested(win, QStringLiteral("p5_light_batch3_stratigraphy.png"));
  }

  void batch4FenceCrossplotGraphDashboardViews() {
    QTemporaryDir project;
    QgisCanvasController canvas(m_ctx);
    PaleoMainWindow win(&canvas, m_ctx->projectSvc(), m_ctx->layerSvc(),
                        m_ctx->toolSvc(), m_ctx->selection());
    const auto closeProj = qScopeGuard([this] { m_ctx->projectSvc()->closeProject(); });
    attachMinimalWorkflows(win);
    QVERIFY(m_ctx->projectSvc()->createProject(project.filePath(QStringLiteral("b4.qgz"))));
    win.resize(1440, 900);
    win.show();
    win.syncWorkspaceContextBar();
    QCoreApplication::processEvents();

    auto *reg = win.viewRegistry();
    auto *docs = win.findChild<WorkspaceDockDocuments *>();
    auto *shell = win.workbenchShell();
    QVERIFY(reg && docs && shell);
    if (!reg->factory(QString::fromLatin1(ViewTypeIds::kDashboard))) {
      DashboardViewHooks dashHooks;
      dashHooks.docService = m_ctx->previewDoc();
      dashHooks.linkageHub = win.linkageHub();
      (void)reg->registerFactory(createDashboardViewFactory(std::move(dashHooks)));
    }

    const QStringList viewTypes = {
        QString::fromLatin1(ViewTypeIds::kFence),
        QString::fromLatin1(ViewTypeIds::kCrossplot),
        QString::fromLatin1(ViewTypeIds::kDataGraph),
        QString::fromLatin1(ViewTypeIds::kDashboard),
    };
    for (const QString &vt : viewTypes) {
      ViewOpenRequest req;
      req.preferredViewTypeId = vt;
      const auto res = reg->createView(req, &win);
      QVERIFY2(res.hasValue() && res.value() && res.value()->widget(), qPrintable(vt));
      IPaleoView *v = res.value();
      QWidget *w = v->widget();
      QVERIFY2(!w->objectName().startsWith(QStringLiteral("viewHostPlaceholder.")), qPrintable(vt));
      const QString docId = vt + QStringLiteral(":p5");
      docs->adoptDocument(docId, w, v->title(), true);
      docs->setDocumentViewType(docId, vt);
      docs->openDocument(docId);
      QCoreApplication::processEvents();
      if (vt != QLatin1String(ViewTypeIds::kFence))
        QVERIFY2(!shell->contextToolbar()->isSpatialSlotVisible(), qPrintable(vt));
      if (vt == QLatin1String(ViewTypeIds::kDashboard)) {
        QVERIFY(shell->contextToolbar()->isViewToolsVisible());
        captureIfRequested(win, QStringLiteral("p5_light_batch4_dashboard.png"));
      } else if (vt == QLatin1String(ViewTypeIds::kCrossplot)) {
        captureIfRequested(win, QStringLiteral("p5_light_batch4_crossplot.png"));
      } else if (vt == QLatin1String(ViewTypeIds::kDataGraph)) {
        QVERIFY(shell->contextToolbar()->isViewToolsVisible());
        captureIfRequested(win, QStringLiteral("p5_light_batch4_datagraph.png"));
      } else if (vt == QLatin1String(ViewTypeIds::kFence)) {
        captureIfRequested(win, QStringLiteral("p5_light_batch4_fence.png"));
      }
    }
    // 批 2 回归断言：三大原单例停靠视图（seismic3dDock / wellSectionDock / seismicSectionDock）
    // 统一以 IPaleoView 形态进入原生 DockHost，关闭后归位原父对象且不成为孤儿顶层窗口。
    auto *wsDocs = win.workspaceDocuments();
    QVERIFY(wsDocs && wsDocs->isNativeDockMode());
    for (const QString &docId : {QStringLiteral("seismic3dDock"),
                                 QStringLiteral("wellSectionDock"),
                                 QStringLiteral("seismicSectionDock")}) {
      QVERIFY(wsDocs->openDocument(docId));
      QWidget *content = wsDocs->documentContent(docId);
      QVERIFY2(content && dynamic_cast<IPaleoView *>(content) != nullptr,
               qPrintable(docId + QStringLiteral(" must implement IPaleoView")));
      QVERIFY(wsDocs->closeDocument(docId, false));
      QVERIFY2(content->parentWidget() != nullptr,
               qPrintable(docId + QStringLiteral(" must return to homeParent on close")));
    }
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
  TestWorkbenchP5Views tc(&ctx);
  return QTest::qExec(&tc, argc, argv);
}

#include "tst_workbench_p5_views.moc"

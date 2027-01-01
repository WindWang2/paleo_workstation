// 层：视图
// PaleoMainWindow：#748 主窗口撤销组——QUndoGroup 按焦点切换各停靠面原生栈。
#include "paleomainwindow.h"
#include "paleomainwindow_impl.h"
#include "../qgis/qgiscanvascontroller.h"
#include "../qgis/qgisauxiliarylayerhelper.h"
#include "../qgis/qgisprojectservice.h"
#include "../qgis/spatialcompanionlayerregistry.h"
#include "notifications/paleonotify.h"
#include <QBoxLayout>
#include <QFileInfo>
#include <QStackedWidget>
#include <QStatusBar>
#include "datapreview/datapreviewtabs.h"
#include "edittools/editingtoolbar.h"
#include "edittools/undogrouprouter.h"
#include "host/shellhookregistry.h"
#include "host/viewregistry.h"
#include "linkage/selectioncontext.h"
#include "linkage/viewlinkagehub.h"
#include "workspace/builtinviewfactories.h"
#include "workspace/datatableview.h"
#include "workspace/imagerefview.h"
#include "workspace/map2dview.h"
#include "layers/layerpropertiesdialog.h"
#include "workspace/officedocumentview.h"
#include "workspace/workspaceviewloaders.h"
#include "wellcomposite/wellcompositeview.h"
#include "wellcomposite/derivedsink.h"
#include "wellsection/wellsectionpanel.h"
#include "wellsection/wellsectionview.h"
#include "wellsection/fencewidget.h"
#include "wellsection/fenceview.h"
#include "crossplot/crossplotview.h"
#include "pages/datagraphview.h"
#include "seismic3d/seismic3dview.h"
#include "seismic3d/seismic3dviewpanel.h"
#include "seismicsection/seismicsectionview.h"
#include "workflow/datagraphworkflow.h"
#include "workflow/wellsectionworkflow.h"
#include "workspace/viewoutlinehost.h"
#include "workspace/workspaceinspectorpanel.h"
#include "workspace/workspacestatusbar.h"
#include "workspace/compositeviewtab.h"
#include "ui/chrome/workbenchcontexttoolbar.h"
#include "ui/chrome/workbenchinspector.h"
#include "ui/chrome/workbenchshell.h"
#include "ui/docking/dockhost.h"
#include "ui/docking/shellwidgetregistry.h"
#include "workflow/documentsession.h"
#include "workflow/workspace/workspacesessionservice.h"
#include "workspacedockdocuments.h"
#include "workspacefocus.h"
#include "catalog/datacatalog_api.h"
#include "services/previewdoc.h"
#include "services/workspace/viewdescriptor.h"
#include "ui/paleotheme.h"
#include "services/paleotaskservice.h" // officeHooks.taskService（QPointer<PaleoTaskService>）赋值需要完整类型
#include <QLabel>
#include <QPushButton>
#include <QTreeWidget>
#include <QTreeWidgetItem>
#include "paleonotify.h"

namespace paleo::workspace_shell {
BuiltinViewCallbacks makeBuiltinViewCallbacks(
    PaleoMainWindow *window,
    WorkspaceDockDocuments *docs,
    std::function<bool(const QString &)> openPreviewDoc,
    std::function<void(const QString &, const QVariantMap &)> triggerCmd) {
  BuiltinViewCallbacks cb;
  cb.openInHost = [window, docs, openPreviewDoc = std::move(openPreviewDoc),
                   triggerCmd = std::move(triggerCmd)](
                      const paleo::workspace::ViewOpenRequest &req) -> bool {
    using namespace paleo::workspace;
    if (!window) return false;
    const QString &typeId = req.preferredViewTypeId;
    if (typeId == QLatin1String(ViewTypeIds::kMap2D)) {
      window->showPage(QStringLiteral("compose"));
      return true;
    }
    if (typeId == QLatin1String(ViewTypeIds::kSeismic3D)) {
      return docs && docs->openDocument(QStringLiteral("seismic3dDock"));
    }
    if (typeId == QLatin1String(ViewTypeIds::kSeismicSection)) {
      if (req.primaryItem.kind == QLatin1String(DataItemKinds::kSeismicSectionObject) && !req.primaryItem.id.isEmpty() && triggerCmd) {
        triggerCmd(QStringLiteral("view.openSeismicSectionTab"), QVariantMap{{QStringLiteral("sectionId"), req.primaryItem.id}}); return true;
      }
      return docs && docs->openDocument(QStringLiteral("seismicSectionDock"));
    }
    if (typeId == QLatin1String(ViewTypeIds::kWellSection)) {
      if (req.primaryItem.kind == QLatin1String(DataItemKinds::kWellSection) && !req.primaryItem.id.isEmpty() && triggerCmd) {
        triggerCmd(QStringLiteral("view.openWellSectionTab"), QVariantMap{{QStringLiteral("sectionId"), req.primaryItem.id}}); return true;
      }
      return docs && docs->openDocument(QStringLiteral("wellSectionDock"));
    }
    if (typeId == QLatin1String(ViewTypeIds::kStratigraphyCorr)) {
      window->showPage(QStringLiteral("correlation"));
      return true;
    }
    if (typeId == QLatin1String(ViewTypeIds::kWellComposite)) {
      if (openPreviewDoc && req.primaryItem.isValid() && openPreviewDoc(req.primaryItem.id)) {
        return true;
      }
      window->showPage(QStringLiteral("data"));
      return true;
    }
    if ((typeId == QLatin1String(ViewTypeIds::kTable) ||
         typeId == QLatin1String(ViewTypeIds::kOffice) ||
         typeId == QLatin1String(ViewTypeIds::kImageGeoref)) &&
        openPreviewDoc && req.primaryItem.isValid()) {
      return openPreviewDoc(req.primaryItem.id);
    }
    return false;
  };
  return cb;
}
} // namespace paleo::workspace_shell

namespace {

struct WorkspaceFactoryRefs {
  PaleoMainWindow *window = nullptr;
  WorkspaceDockDocuments *docs = nullptr;
  DataPreviewTabs *previewTabs = nullptr;
  QgisProjectService *projectSvc = nullptr;
  QgisCanvasController *canvasCtl = nullptr;
  SelectionContext *selection = nullptr;
  paleo::workspace::ViewLinkageHub *hub = nullptr;
  WellSectionPanel *wellSectionPanel = nullptr;
  seismic::SeismicTaskService *seismicTaskSvc = nullptr;
  seismic::Seismic3DViewPanel *seismic3dPanel = nullptr;
  PaleoTaskService *taskSvc = nullptr;
  std::function<bool()> isReadOnly;
  std::function<void(WellComposite::WellCompositeView *)> onWellViewCreated;
  std::function<void(WellComposite::WellCompositePanel *, const paleo::workspace::DataItemRef &)> loadWellData;
  std::function<TableDataPayload(const paleo::workspace::DataItemRef &)> loadTableData;
  std::function<ImageRefPayload(const paleo::workspace::DataItemRef &)> resolveImage;
  std::function<OfficeDocumentPayload(const paleo::workspace::DataItemRef &)> resolveDocument;
  std::function<bool(const QString &)> openPreviewDoc;
  std::function<void(const QString &, const QVariantMap &)> triggerCmd;
  std::function<void(const QStringList &, const QStringList &, const QStringList &)> onMapOverlayDropped;
  std::function<bool(const paleo::workspace::DataItemRef &, QString *, QString *, QPointF *, QString *)>
      resolveWellLocation;
  std::function<WellSectionFenceWidget *(QWidget *)> createFence;
  QPointer<DataGraphWorkflow> dataGraphWf;
  QPointer<PreviewDocService> previewDoc;
};

void registerWorkspaceViewFactories(paleo::workspace::ViewRegistry *registry,
                                    WorkspaceFactoryRefs refs) {
  using namespace paleo::workspace;
  if (!registry || registry->contains(QString::fromLatin1(ViewTypeIds::kMap2D))) { return; }
  const std::function<void(const QString &, const QVariantMap &)> triggerCmd = refs.triggerCmd;
  registerBuiltinViewFactories(
      registry,
      paleo::workspace_shell::makeBuiltinViewCallbacks(
          refs.window, refs.docs, std::move(refs.openPreviewDoc), std::move(refs.triggerCmd)));

  registry->unregisterFactory(QString::fromLatin1(ViewTypeIds::kMap2D));
  Map2DViewHooks mapHooks;
  mapHooks.projectSvc = refs.projectSvc;
  mapHooks.referenceCanvasCtl = refs.canvasCtl;
  mapHooks.linkageHub = refs.hub;
  mapHooks.onOverlayDropped = std::move(refs.onMapOverlayDropped);
  const QPointer<PaleoMainWindow> safeMapWin(refs.window); const auto dispatchCompanion = [safeMapWin, triggerCmd](const DataItemRef &ref, bool open) {
    if (!safeMapWin || !triggerCmd || ref.id.isEmpty()) return;
    const QVariantMap p{{QStringLiteral("sectionId"), ref.id}};
    if (ref.kind == QLatin1String(DataItemKinds::kSeismicSectionObject)) {
      triggerCmd(QStringLiteral("seismicSection.setActive"), p);
      triggerCmd(open ? QStringLiteral("view.openSeismicSectionTab") : QStringLiteral("view.focusOpenSeismicSectionTab"), p);
    } else if (ref.kind == QLatin1String(DataItemKinds::kWellSection))
      triggerCmd(open ? QStringLiteral("view.openWellSectionTab") : QStringLiteral("view.focusOpenWellSectionTab"), p);
  };
  mapHooks.onCompanionObjectClicked = [dispatchCompanion](const DataItemRef &r) { dispatchCompanion(r, false); };
  mapHooks.onCompanionObjectDoubleClicked = [dispatchCompanion](const DataItemRef &r) { dispatchCompanion(r, true); };
  mapHooks.onLayerPropertiesRequested = [safeMapWin](const QString &id) { if (auto *p = safeMapWin ? safeMapWin->layerPropertiesDialog() : nullptr) p->openLayerProperties(id); };
  mapHooks.onAttributeTableRequested = [safeMapWin](const QString &id) { if (safeMapWin) safeMapWin->showAttributeTable(id); };
  mapHooks.onNewSourceSinkLayerRequested = [triggerCmd](const QString &kind) {
    if (triggerCmd) triggerCmd(QStringLiteral("compose.sourcesink.new"), QVariantMap{{QStringLiteral("kind"), kind}});
  };
  (void)registry->registerFactory(createMap2DViewFactory(std::move(mapHooks)));

  registry->unregisterFactory(QString::fromLatin1(ViewTypeIds::kWellComposite));
  WellComposite::WellCompositeViewHooks wellHooks;
  wellHooks.selection = refs.selection;
  wellHooks.linkageHub = refs.hub;
  wellHooks.isReadOnly = std::move(refs.isReadOnly);
  wellHooks.loadWellData = std::move(refs.loadWellData);
  wellHooks.resolveWellLocation = std::move(refs.resolveWellLocation);
  wellHooks.onViewCreated = std::move(refs.onWellViewCreated);
  PaleoMainWindow *derivedWin = refs.window;
  wellHooks.watchDerivedSink = [derivedWin](WellComposite::WellCompositePanel *panel) {
    if (derivedWin && panel && derivedWin->wellCompositeDerivedSink())
      derivedWin->wellCompositeDerivedSink()->watchPanel(panel);
  };
  (void)registry->registerFactory(WellComposite::createWellCompositeViewFactory(std::move(wellHooks)));

  registry->unregisterFactory(QString::fromLatin1(ViewTypeIds::kWellSection));
  WellSectionViewHooks sectionHooks;
  sectionHooks.selection = refs.selection;
  sectionHooks.linkageHub = refs.hub;
  sectionHooks.loadSection = [safeMapWin](WellSectionPanel *p, const QString &sid) { return safeMapWin && safeMapWin->loadWellSectionIntoPanel(p, sid); };
  QPointer<WellSectionPanel> srcWellSection(refs.wellSectionPanel);
  sectionHooks.onViewCreated = [srcWellSection](WellSectionView *view) {
    if (!view || !view->panel() || !srcWellSection || !view->boundSectionId().isEmpty()) return;
    view->panel()->setProjectScope(srcWellSection->projectScope());
    if (const auto w = srcWellSection->wells(); !w.isEmpty()) view->panel()->setSection(w);
    view->publishCompanionFootprint();
  };
  (void)registry->registerFactory(createWellSectionViewFactory(std::move(sectionHooks)));

  registry->unregisterFactory(QString::fromLatin1(ViewTypeIds::kSeismic3D));
  seismic::Seismic3DViewHooks s3dHooks;
  s3dHooks.taskService = refs.seismicTaskSvc;
  s3dHooks.linkageHub = refs.hub;
  QPointer<seismic::Seismic3DViewPanel> src3d(refs.seismic3dPanel);
  s3dHooks.onViewCreated = [src3d](seismic::Seismic3DView *view) {
    if (!view || !view->panel() || !src3d) return;
    if (auto vol = src3d->volume()) view->panel()->setVolume(std::move(vol));
    view->publishCompanionFootprints();
  };
  (void)registry->registerFactory(seismic::createSeismic3DViewFactory(std::move(s3dHooks)));

  registry->unregisterFactory(QString::fromLatin1(ViewTypeIds::kTable));
  DataTableViewHooks tableHooks;
  tableHooks.linkageHub = refs.hub;
  tableHooks.loadTable = std::move(refs.loadTableData);
  (void)registry->registerFactory(createDataTableViewFactory(std::move(tableHooks)));

  registry->unregisterFactory(QString::fromLatin1(ViewTypeIds::kImageGeoref));
  ImageRefViewHooks imageHooks;
  imageHooks.linkageHub = refs.hub;
  imageHooks.resolveImage = std::move(refs.resolveImage);
  (void)registry->registerFactory(createImageRefViewFactory(std::move(imageHooks)));

  registry->unregisterFactory(QString::fromLatin1(ViewTypeIds::kOffice));
  OfficeDocumentViewHooks officeHooks;
  officeHooks.taskService = refs.taskSvc;
  officeHooks.linkageHub = refs.hub;
  officeHooks.resolveDocument = std::move(refs.resolveDocument);
  (void)registry->registerFactory(createOfficeDocumentViewFactory(std::move(officeHooks)));

  registry->unregisterFactory(QString::fromLatin1(ViewTypeIds::kFence));
  FenceViewHooks fenceHooks;
  fenceHooks.createFence = std::move(refs.createFence);
  fenceHooks.linkageHub = refs.hub;
  (void)registry->registerFactory(createFenceViewFactory(std::move(fenceHooks)));

  registry->unregisterFactory(QString::fromLatin1(ViewTypeIds::kCrossplot));
  paleo::crossplot::CrossplotViewHooks crossplotHooks;
  crossplotHooks.linkageHub = refs.hub;
  (void)registry->registerFactory(paleo::crossplot::createCrossplotViewFactory(std::move(crossplotHooks)));

  registry->unregisterFactory(QString::fromLatin1(ViewTypeIds::kDataGraph));
  DataGraphViewHooks graphHooks;
  graphHooks.workflow = refs.dataGraphWf;
  graphHooks.docService = refs.previewDoc;
  (void)registry->registerFactory(createDataGraphViewFactory(std::move(graphHooks)));

  // Dashboard view factory is registered by paleo_plugin_data_preview.
}

void hideEmbeddedViewChrome(QWidget *vw)
{
  if (auto *mv = qobject_cast<Map2DView *>(vw)) mv->setEmbeddedToolbarVisible(false);
  else if (auto *s3d = qobject_cast<seismic::Seismic3DView *>(vw)) s3d->setEmbeddedChromeVisible(false);
  else if (auto *ss = qobject_cast<seismic::SeismicSectionView *>(vw)) ss->setEmbeddedToolbarVisible(false);
  else if (auto *wc = qobject_cast<WellComposite::WellCompositeView *>(vw)) wc->setEmbeddedChromeVisible(false);
  else if (auto *ws = qobject_cast<WellSectionView *>(vw)) ws->setEmbeddedToolbarVisible(false);
}

void wireP5LiveOutlines(ViewOutlineHost *host,
                        WorkspaceDockDocuments *docs,
                        QPointer<seismic::Seismic3DViewPanel> fallback3d,
                        QPointer<WellSectionPanel> fallbackWs,
                        QObject *ctx)
{
  using namespace paleo::workspace;
  if (!host || host->property("paleo.p5OutlinesWired").toBool())
    return;
  host->setProperty("paleo.p5OutlinesWired", true);
  QPointer<WorkspaceDockDocuments> safeDocs(docs);
  const auto activePaneWidget = [safeDocs]() -> QWidget * {
    QWidget *cur = safeDocs ? safeDocs->currentDocumentContent() : nullptr;
    if (auto *comp = qobject_cast<CompositeViewTab *>(cur)) cur = comp->paneContent(comp->focusedPaneId());
    return cur;
  };
  const auto resolveActive3d = [activePaneWidget, fallback3d]() -> seismic::Seismic3DViewPanel * {
    auto *v = qobject_cast<seismic::Seismic3DView *>(activePaneWidget());
    return (v && v->panel()) ? v->panel() : fallback3d.data();
  };
  const auto resolveActiveWs = [activePaneWidget, fallbackWs]() -> WellSectionPanel * {
    auto *v = qobject_cast<WellSectionView *>(activePaneWidget());
    return (v && v->panel()) ? v->panel() : fallbackWs.data();
  };
  auto addChk = [](QTreeWidget *parent, const QString &label, const QString &key, bool checked) {
    auto *it = new QTreeWidgetItem(parent, QStringList{label});
    it->setData(0, Qt::UserRole + 1, key);
    it->setFlags((it->flags() & ~Qt::ItemIsEditable) | Qt::ItemIsUserCheckable);
    it->setCheckState(0, checked ? Qt::Checked : Qt::Unchecked);
  };
  host->registerLiveOutline(QString::fromLatin1(ViewTypeIds::kSeismic3D), [resolveActive3d, addChk](QTreeWidget *tree) {
    auto *p = resolveActive3d();
    if (!p) return;
    addChk(tree, PaleoMainWindow::tr("工区包围盒"), QStringLiteral("s3d:frame"), p->isFrameVisibleFromHost());
    addChk(tree, PaleoMainWindow::tr("纵测线切片 (IL %1)").arg(p->currentInline()), QStringLiteral("s3d:il"), p->isSliceVisibleFromHost(seismic::SeismicSliceSlot::Inline));
    addChk(tree, PaleoMainWindow::tr("横测线切片 (XL %1)").arg(p->currentCrossline()), QStringLiteral("s3d:xl"), p->isSliceVisibleFromHost(seismic::SeismicSliceSlot::Crossline));
    addChk(tree, PaleoMainWindow::tr("时间切片 (Z %1)").arg(p->currentTimeSample()), QStringLiteral("s3d:z"), p->isSliceVisibleFromHost(seismic::SeismicSliceSlot::Time));
    addChk(tree, PaleoMainWindow::tr("井位标注"), QStringLiteral("s3d:wells"), p->wellLabelsVisible());
    auto *hzGroup = new QTreeWidgetItem(tree, QStringList{PaleoMainWindow::tr("层位面 (%1)").arg(p->horizonNames().size())});
    for (const QString &hz : p->horizonNames()) {
      auto *c = new QTreeWidgetItem(hzGroup, QStringList{hz}); c->setData(0, Qt::UserRole + 1, QStringLiteral("s3d:hz:") + hz);
      c->setFlags((c->flags() & ~Qt::ItemIsEditable) | Qt::ItemIsUserCheckable);
      c->setCheckState(0, p->isHorizonVisible(hz) ? Qt::Checked : Qt::Unchecked);
    }
    hzGroup->setExpanded(true);
  });
  host->registerLiveOutline(QString::fromLatin1(ViewTypeIds::kWellSection), [resolveActiveWs](QTreeWidget *tree) {
    auto *p = resolveActiveWs();
    if (!p) return;
    const QString dom = p->depthDomain() == wellsection::DepthDomain::TVD ? QStringLiteral("TVD") : QStringLiteral("MD");
    const QString sp = p->spacingMode() == wellsection::SpacingMode::Proportional ? PaleoMainWindow::tr("比例") : PaleoMainWindow::tr("等距");
    auto *meta = new QTreeWidgetItem(tree, QStringList{PaleoMainWindow::tr("域 %1 · 井距 %2").arg(dom, sp)});
    meta->setFlags(meta->flags() & ~Qt::ItemIsEditable); meta->setExpanded(true);
    if (!p->flattenTop().isEmpty()) new QTreeWidgetItem(meta, QStringList{PaleoMainWindow::tr("拉平基准：%1").arg(p->flattenTop())});
    auto *wells = new QTreeWidgetItem(tree, QStringList{PaleoMainWindow::tr("井序 (%1)").arg(p->wells().size())});
    for (const auto &w : p->wells()) new QTreeWidgetItem(wells, QStringList{w.name.isEmpty() ? w.id : w.name});
    wells->setExpanded(true);
  });
  QObject::connect(host, &ViewOutlineHost::outlineItemCheckedChanged, ctx, [resolveActive3d](const QString &t, const QString &k, bool on) {
    if (t != QLatin1String(ViewTypeIds::kSeismic3D)) return;
    auto *p = resolveActive3d(); if (!p) return;
    if (k == QLatin1String("s3d:frame")) p->setFrameVisibleFromHost(on);
    else if (k == QLatin1String("s3d:il")) p->setSliceVisibleFromHost(seismic::SeismicSliceSlot::Inline, on);
    else if (k == QLatin1String("s3d:xl")) p->setSliceVisibleFromHost(seismic::SeismicSliceSlot::Crossline, on);
    else if (k == QLatin1String("s3d:z")) p->setSliceVisibleFromHost(seismic::SeismicSliceSlot::Time, on);
    else if (k == QLatin1String("s3d:wells")) p->setWellLabelsVisible(on);
    else if (k.startsWith(QLatin1String("s3d:hz:"))) p->setHorizonVisible(k.mid(7), on);
  });
}

} // namespace
#include <QPointer>
#include <QShortcut>
#include <QStatusBar>
#include <QUndoStack>
#include <QVBoxLayout>
#include "faults/faultmanagerpanel.h"
#include "layout/layoutundostack.h"
#include "layoutdesignershell.h"
#include "pages/datalist.h" // C-W3：数据列表局部撤销接入宿主写许可
#include "seismicsection/seismicsectiondockwidget.h"
#include <QApplication>

PaleoUndoGroupRouter *PaleoMainWindow::undoRouter()
{
  if (!m_impl->m_undoRouter)
  {
    m_impl->m_undoRouter = new PaleoUndoGroupRouter(this);
    m_impl->m_undoRouter->setCommandChrome(m_impl->m_workbenchShell);
    m_impl->m_undoRouter->setWritable(!m_impl->m_isProjectReadOnly);
    if (m_impl->m_projectSvc)
      connect(m_impl->m_projectSvc, &QgisProjectService::projectOpened, m_impl->m_undoRouter, [this] {
        m_impl->m_undoRouter->handleFocusChanged(QApplication::focusWidget());
      }, Qt::QueuedConnection);
    connect(m_impl->m_undoRouter, &PaleoUndoGroupRouter::targetChanged, this, [this] {
      if (m_impl->m_statusController && m_impl->m_undoRouter) {
        const auto step = m_impl->m_undoRouter->describe(true);
        m_impl->m_statusController->syncUndoStep(step.available, step.text);
      }
    });
  }
  return m_impl->m_undoRouter;
}

void PaleoMainWindow::bindUndoGroup(PaleoEditingToolbar *edit)
{
  if (!edit)
    return;
  auto *router = undoRouter();
  edit->setUndoRouter(router);
  if (!m_impl->m_canvasCtl || !m_impl->m_canvasCtl->canvasWidget())
    return;
  const QPointer<paleo::fault::FaultManagerPanel> fault(m_impl->m_faultPanel);
  const auto mapTarget = edit->canvasUndoTarget();
  const auto canvasTarget = [fault, mapTarget] {
    return fault && fault->cutDrawActive() ? fault->undoTarget() : mapTarget;
  };
  router->registerScope(m_impl->m_canvasCtl->canvasWidget(), nullptr, {
      [canvasTarget](bool undo) { return canvasTarget().describe(undo); },
      [canvasTarget](bool undo) { return canvasTarget().step(undo); }
  });
  if (fault)
    connect(fault, &paleo::fault::FaultManagerPanel::cutDrawToggled,
            router, &PaleoUndoGroupRouter::targetChanged, Qt::UniqueConnection);
}

void PaleoMainWindow::updateUndoProjectGate(bool readOnly)
{
  if (m_impl->m_undoRouter)
    m_impl->m_undoRouter->setWritable(!readOnly);
  if (m_impl->m_faultPanel)
    m_impl->m_faultPanel->setUndoReadOnly(readOnly);
  if (m_impl->m_seismicSectionDock)
    m_impl->m_seismicSectionDock->setInterpretationReadOnly(readOnly);
  // C-W3（#995）：数据列表局部撤销（按钮 + data.list.undo/redo 快捷键 + 程序
  // 直调）接入同一宿主写许可——此前面板只看栈可操作性，只读工程下局部
  // Ctrl+Z 仍会改目录。不清栈：历史保留，恢复可写后按原契约继续可用。
  for (auto *panel : paleo::docking::ShellWidgetRegistry::findAllIn<DataListPanel>(
           this, QStringLiteral("dataListPanel")))
    panel->setUndoReadOnly(readOnly);
  for (auto *shell : findChildren<PaleoLayoutDesignerShell *>())
    if (auto *undo = shell->undoStack())
      undo->setReadOnly(readOnly);
  if (m_impl->m_shellHooks)
    m_impl->m_shellHooks->runReadOnlyHooks(readOnly);
  if (m_impl->m_workbenchShell && m_impl->m_workbenchShell->contextToolbar()) {
    auto *ctxTb = m_impl->m_workbenchShell->contextToolbar();
    ctxTb->setEditState(ctxTb->isEditing(), readOnly);
  }
}

paleo::host::ShellHookRegistry *PaleoMainWindow::shellHooks()
{
  if (!m_impl->m_shellHooks)
    m_impl->m_shellHooks = std::make_unique<paleo::host::ShellHookRegistry>();
  return m_impl->m_shellHooks.get();
}

paleo::workspace::ViewRegistry *PaleoMainWindow::viewRegistry()
{
  if (!m_impl->m_viewRegistry)
    m_impl->m_viewRegistry = new paleo::workspace::ViewRegistry(this);
  return m_impl->m_viewRegistry.data();
}

paleo::workspace::ViewLinkageHub *PaleoMainWindow::linkageHub()
{
  if (!m_impl->m_linkageHub) {
    m_impl->m_linkageHub = new paleo::workspace::ViewLinkageHub(this);
    if (m_impl->m_selection)
      m_impl->m_linkageHub->attachSelectionContext(m_impl->m_selection);
    wireCompanionRegistry();
  }
  return m_impl->m_linkageHub.data();
}

void PaleoMainWindow::setCompanionLayerRegistry(SpatialCompanionLayerRegistry *registry)
{
  m_impl->m_companionRegistry = registry;
  wireCompanionRegistry();
}

void PaleoMainWindow::wireCompanionRegistry()
{
  if (!m_impl->m_companionRegistry || !m_impl->m_linkageHub) return;
  m_impl->m_companionRegistry->setCanvasController(m_impl->m_canvasCtl);
  connect(m_impl->m_linkageHub.data(), &paleo::workspace::ViewLinkageHub::footprintUpserted,
          m_impl->m_companionRegistry.data(), &SpatialCompanionLayerRegistry::upsertFootprint,
          Qt::UniqueConnection);
  connect(m_impl->m_linkageHub.data(), &paleo::workspace::ViewLinkageHub::footprintRemoved,
          m_impl->m_companionRegistry.data(), &SpatialCompanionLayerRegistry::removeFootprint,
          Qt::UniqueConnection);
  const auto hubKey = QVariant::fromValue<quintptr>(reinterpret_cast<quintptr>(m_impl->m_linkageHub.data()));
  if (m_impl->m_companionRegistry->property("paleo.companionChannelHub") != hubKey) {
    m_impl->m_companionRegistry->setProperty("paleo.companionChannelHub", hubKey);
    connect(m_impl->m_linkageHub.data(), &paleo::workspace::ViewLinkageHub::viewChannelChanged,
            m_impl->m_companionRegistry.data(),
            [reg = m_impl->m_companionRegistry](const QString &viewId, paleo::workspace::LinkageChannel ch) {
              if (reg && viewId == QLatin1String("surface.compose"))
                reg->setTargetChannel(ch);
            });
  }
  m_impl->m_companionRegistry->syncFromFootprints(m_impl->m_linkageHub->allFootprints());
}

namespace {
struct ActiveViewInfo {
  QString viewTypeId;
  QString viewLabel;
  bool showStrat = true;
  paleo::workspace::LinkageChannel defaultChannel = paleo::workspace::LinkageChannel::A;
};

ActiveViewInfo classifyActiveView(const QString &docId, const QString &surface, const QString &docType = {})
{
  using namespace paleo::workspace;
  const auto k = [](const char *s) { return QLatin1String(s); };
  if (docType == k(ViewTypeIds::kCrossplot) || docId == k("crossplot") || docId.startsWith(k("crossplot:")))
    return {QString::fromLatin1(ViewTypeIds::kCrossplot), PaleoMainWindow::tr("交会图"), false, LinkageChannel::None};
  if (docType == k(ViewTypeIds::kDataGraph) || docId == k("datagraph") || docId.startsWith(k("datagraph:")))
    return {QString::fromLatin1(ViewTypeIds::kDataGraph), PaleoMainWindow::tr("资料图谱"), false, LinkageChannel::None};
  if (docType == k(ViewTypeIds::kDashboard) || docId == k("dashboard") || docId.startsWith(k("dashboard:")))
    return {QString::fromLatin1(ViewTypeIds::kDashboard), PaleoMainWindow::tr("工区看板"), false, LinkageChannel::None};
  if (docType == k(ViewTypeIds::kFence) || docId == k("fence") || docId.startsWith(k("fence:")))
    return {QString::fromLatin1(ViewTypeIds::kFence), PaleoMainWindow::tr("栅状图"), true, LinkageChannel::A};
  if (docType == k(ViewTypeIds::kSeismicSection) || docId == k("seismicSectionDock") || docId.startsWith(k("seismic_section:")))
    return {QString::fromLatin1(ViewTypeIds::kSeismicSection), PaleoMainWindow::tr("地震剖面"), true, LinkageChannel::A};
  if (docType == k(ViewTypeIds::kSeismic3D) || docId == k("seismic3dDock"))
    return {QString::fromLatin1(ViewTypeIds::kSeismic3D), PaleoMainWindow::tr("三维地震"), true, LinkageChannel::A};
  if (docType == k(ViewTypeIds::kWellSection) || docId == k("wellSectionDock"))
    return {QString::fromLatin1(ViewTypeIds::kWellSection), PaleoMainWindow::tr("连井剖面"), true, LinkageChannel::A};
  if (docType == k(ViewTypeIds::kStratigraphyCorr))
    return {QString::fromLatin1(ViewTypeIds::kStratigraphyCorr), PaleoMainWindow::tr("地层对比"), false, LinkageChannel::A};
  if (docType == k(ViewTypeIds::kWellComposite))
    return {QString::fromLatin1(ViewTypeIds::kWellComposite), PaleoMainWindow::tr("单井柱状图"), true, LinkageChannel::A};
  if (docType == k(ViewTypeIds::kTable) || docType == k(ViewTypeIds::kOffice) || docType == k(ViewTypeIds::kImageGeoref))
    return {docType, PaleoMainWindow::tr("数据视图"), false, LinkageChannel::None};
  if (docId.startsWith(k("preview:"))) {
    if (docId == k("preview:project_dashboard") || docId.startsWith(k("preview:dashboard:")))
      return {QString::fromLatin1(ViewTypeIds::kDashboard), PaleoMainWindow::tr("工区看板"), false, LinkageChannel::None};
    if (docId == k("preview:graph") || docId.startsWith(k("preview:graph:")))
      return {QString::fromLatin1(ViewTypeIds::kDataGraph), PaleoMainWindow::tr("资料图谱"), false, LinkageChannel::None};
    if (docId == k("preview:survey_area") || docId == k("preview:survey_map") || docId.startsWith(k("preview:map:")))
      return {QString::fromLatin1(ViewTypeIds::kMap2D), PaleoMainWindow::tr("测区全景地图"), true, LinkageChannel::A};
    if (docId.startsWith(k("preview:model-well:")) || docId.startsWith(k("preview:well:")) || docId.startsWith(k("preview:well_log:")))
      return {QString::fromLatin1(ViewTypeIds::kWellComposite), PaleoMainWindow::tr("单井柱状图"), true, LinkageChannel::A};
    return {QString::fromLatin1(ViewTypeIds::kTable), PaleoMainWindow::tr("数据视图"), false, LinkageChannel::None};
  }
  if (surface == k("correlation"))
    return {QString::fromLatin1(ViewTypeIds::kStratigraphyCorr), PaleoMainWindow::tr("地层对比"), false, LinkageChannel::A};
  if (surface == k("data"))
    return {QString::fromLatin1(ViewTypeIds::kTable), PaleoMainWindow::tr("数据视图"), false, LinkageChannel::None};
  return {QString::fromLatin1(ViewTypeIds::kMap2D), QString(), true, LinkageChannel::A};
}
} // namespace

void PaleoMainWindow::syncWorkspaceContextBar()
{
  if (!m_impl->m_workbenchShell && !m_impl->m_workspaceDocuments)
    return;
  using namespace paleo::workspace;
  QString docId, surface, docType;
  if (m_impl->m_workspaceDocuments) {
    docId = m_impl->m_workspaceDocuments->currentDocumentId();
    surface = m_impl->m_workspaceDocuments->currentSurface();
    docType = m_impl->m_workspaceDocuments->documentViewType(docId);
  }
  const ActiveViewInfo info = classifyActiveView(docId, surface, docType);
  const QString viewTypeId = info.viewTypeId;
  const QString viewLabel = info.viewLabel;
  const bool showStrat = info.showStrat;
  const LinkageChannel defaultChannel = info.defaultChannel;

  QString activeInstanceId = docId.isEmpty() ? (surface.isEmpty() ? QStringLiteral("surface.compose") : QStringLiteral("surface.") + surface) : docId;
  if (m_impl->m_workspaceDocuments) {
    WorkspaceFactoryRefs refs;
    refs.window = this;
    refs.docs = m_impl->m_workspaceDocuments;
    refs.previewTabs = m_impl->m_previewTabs;
    refs.projectSvc = m_impl->m_projectSvc;
    refs.canvasCtl = m_impl->m_canvasCtl;
    refs.selection = m_impl->m_selection;
    refs.hub = linkageHub();
    refs.wellSectionPanel = m_impl->m_wellSectionPanel;
    refs.seismicTaskSvc = m_impl->m_seismicTaskSvc;
    refs.seismic3dPanel = m_impl->m_seismic3dPanel;
    refs.taskSvc = m_impl->m_taskSvc;
      refs.isReadOnly = [this] { return m_impl->m_isProjectReadOnly; };
    refs.onWellViewCreated = [this](WellComposite::WellCompositeView *view) {
      const QPointer<WellComposite::WellCompositeView> safeView(view);
      if (auto *hooks = shellHooks()) {
        hooks->addReadOnlyHook([safeView](bool readOnly) {
          if (safeView) safeView->setReadOnly(readOnly);
        });
      }
    };
    refs.loadWellData = [this](WellComposite::WellCompositePanel *panel, const DataItemRef &item) {
      paleo::workspace_shell::loadWellCompositeItem(panel, item, m_impl->m_previewDoc, m_impl->m_taskSvc, m_impl->m_documentSession);
    };
    refs.resolveWellLocation = [this](const DataItemRef &item, QString *wId, QString *wName, QPointF *pt, QString *crs) {
      const auto loc = paleo::workspace_shell::resolveWellAnchorLocation(item, m_impl->m_previewDoc);
      if (loc.valid) { if (wId) *wId = loc.wellId; if (wName) *wName = loc.wellName; if (pt) *pt = {loc.mapX, loc.mapY}; if (crs) *crs = loc.crs; }
      return loc.valid;
    };
    refs.loadTableData = [this](const DataItemRef &item) {
      return paleo::workspace_shell::loadTablePayload(item, m_impl->m_previewDoc);
    };
    refs.resolveImage = [this](const DataItemRef &item) {
      return paleo::workspace_shell::resolveImageRef(item, m_impl->m_previewDoc);
    };
    refs.resolveDocument = [this](const DataItemRef &item) {
      return paleo::workspace_shell::resolveOfficeDocument(item, m_impl->m_previewDoc);
    };
    refs.openPreviewDoc = [this](const QString &id) {
      return m_impl->m_previewTabs && m_impl->m_previewTabs->openDocumentById(id);
    };
    refs.triggerCmd = [this](const QString &cmd, const QVariantMap &args) {
      triggerCommand(cmd, args);
    };
    refs.onMapOverlayDropped = [this](const QStringList &assets,
                                      const QStringList &decls,
                                      const QStringList &files) {
      DataCatalog *cat = m_impl->m_previewDoc ? m_impl->m_previewDoc->catalog() : nullptr;
      const QString projDir = m_impl->m_projectSvc ? QFileInfo(m_impl->m_projectSvc->projectPath()).absolutePath() : QString();
      QStringList errs;
      const int added = QgisAuxiliaryLayerHelper::applyOverlayDrop(
          m_impl->m_projectSvc, m_impl->m_canvasCtl, m_impl->m_layerSvc, cat, projDir, assets, decls, files, true, &errs);
      if (!errs.isEmpty())
        PaleoNotify::warning(this, tr("拖放叠加辅助图层"), errs.join(QLatin1Char('\n')));
      if (added > 0 && statusBar())
        paleo::ui::PaleoNotify::statusHint(this, tr("已拖入并叠加 %1 个辅助参考图层").arg(added), 5000);
    };
    refs.dataGraphWf = m_impl->m_dataGraphWf;
    refs.previewDoc = m_impl->m_previewDoc;

    refs.createFence = [this](QWidget *parent) -> WellSectionFenceWidget * {
      if (!m_impl->m_wellSectionWorkflowFactory) return nullptr;
      WellSectionFenceWidget::Params params;
      params.catalog = m_impl->m_previewDoc ? m_impl->m_previewDoc->catalog() : nullptr;
      params.selection = m_impl->m_selection;
      params.tasks = m_impl->m_taskSvc;
      params.store = m_impl->m_wellSectionStore;
      params.faultStore = m_impl->m_wellSectionFaultStore;
      params.workflowFactory = m_impl->m_wellSectionWorkflowFactory;
      if (m_impl->m_wellSectionWf) {
        for (const auto &c : m_impl->m_wellSectionWf->wellChoices())
          params.choices.push_back({c.id, c.name, c.hasCoordinates, c.x, c.y, c.alignmentStatus, c.crs});
      }
      return new WellSectionFenceWidget(params, parent);
    };
    registerWorkspaceViewFactories(viewRegistry(), std::move(refs));
    if (QWidget *curWidget = m_impl->m_workspaceDocuments->currentDocumentContent()) {
      const QString propId = curWidget->property("paleo.viewInstanceId").toString();
      if (!propId.isEmpty()) activeInstanceId = propId;
    }
  }
  ViewLinkageHub *hub = linkageHub();
  if (hub && !hub->viewsInChannel(LinkageChannel::A).contains(activeInstanceId) &&
      !hub->viewsInChannel(LinkageChannel::B).contains(activeInstanceId) &&
      !hub->viewsInChannel(LinkageChannel::C).contains(activeInstanceId) &&
      !hub->viewsInChannel(LinkageChannel::None).contains(activeInstanceId)) {
    registerLinkageView(hub, activeInstanceId, defaultChannel);
  }
  const LinkageChannel activeChannel = hub ? hub->viewChannel(activeInstanceId) : defaultChannel;
  const int peerCount = (hub && activeChannel != LinkageChannel::None)
                            ? static_cast<int>(hub->viewsInChannel(activeChannel).size())
                            : 0;
  const QString effectiveLabel = viewLabel.isEmpty() ? tr("二维地图") : viewLabel;

  paleo::workspace::IPaleoView *activeView = nullptr;
  if (m_impl->m_workspaceDocuments) {
    QWidget *cur = m_impl->m_workspaceDocuments->currentDocumentContent();
    if (auto *comp = qobject_cast<CompositeViewTab *>(cur))
      cur = comp->paneContent(comp->focusedPaneId());
    activeView = dynamic_cast<IPaleoView *>(cur);
  }
  if (m_impl->m_workbenchShell) {
    m_impl->m_workbenchShell->contextToolbar()->setLinkageChannel(activeChannel);
    m_impl->m_workbenchShell->contextToolbar()->setLinkagePeerLabels(hub ? hub->peerViewsInChannel(activeInstanceId) : QStringList{});
    m_impl->m_workbenchShell->contextToolbar()->setViewContext(m_impl->m_currentPage, viewTypeId, showStrat);
    m_impl->m_workbenchShell->contextToolbar()->setActiveViewTools(viewTypeId, activeView);
    m_impl->m_workbenchShell->inspector()->setTitleText(effectiveLabel);
    m_impl->m_workbenchShell->inspector()->setOutlineTabVisible(viewTypeId != QLatin1String(ViewTypeIds::kMap2D));
  }

  wireP5LiveOutlines(m_impl->m_viewOutlineHost, m_impl->m_workspaceDocuments, m_impl->m_seismic3dPanel, m_impl->m_wellSectionPanel, this);
  bool syncedComposite = false;
  if (m_impl->m_workspaceDocuments) {
    if (auto *comp = qobject_cast<CompositeViewTab *>(m_impl->m_workspaceDocuments->currentDocumentContent())) {
      syncedComposite = true;
      const QString paneId = comp->focusedPaneId();
      if (!paneId.isEmpty() && m_impl->m_viewOutlineHost)
        m_impl->m_viewOutlineHost->setActiveView(viewTypeId, effectiveLabel, true);
    }
  }
  if (!syncedComposite && m_impl->m_viewOutlineHost)
    m_impl->m_viewOutlineHost->setActiveView(viewTypeId, effectiveLabel, false);
  if (m_impl->m_inspectorPanel)
    m_impl->m_inspectorPanel->setActiveViewContext(viewTypeId, effectiveLabel, activeInstanceId,
                                           activeChannel, peerCount, m_impl->m_isProjectReadOnly);

  if (m_impl->m_statusController) {
    m_impl->m_statusController->setActiveView(viewTypeId, activeInstanceId, activeChannel);
    if (!property("paleo.channelWired").toBool()) {
      setProperty("paleo.channelWired", true);
      const auto applyChannel = [this](LinkageChannel ch) {
        if (m_impl->m_workspaceDocuments) {
          if (auto *comp = qobject_cast<CompositeViewTab *>(m_impl->m_workspaceDocuments->currentDocumentContent())) {
            const QString focusedPane = comp->focusedPaneId();
            if (!focusedPane.isEmpty()) {
              comp->setPaneChannel(focusedPane, ch);
              return;
            }
          }
        }
        QString curDoc = m_impl->m_workspaceDocuments ? m_impl->m_workspaceDocuments->currentDocumentId() : QString();
        QString curSurf = m_impl->m_workspaceDocuments ? m_impl->m_workspaceDocuments->currentSurface() : QString();
        QString curId = curDoc.isEmpty() ? (curSurf.isEmpty() ? QStringLiteral("surface.compose") : QStringLiteral("surface.") + curSurf) : curDoc;
        if (m_impl->m_workspaceDocuments) {
          if (QWidget *curWidget = m_impl->m_workspaceDocuments->currentDocumentContent()) {
            const QString propId = curWidget->property("paleo.viewInstanceId").toString();
            if (!propId.isEmpty()) curId = propId;
            if (auto *ipView = dynamic_cast<IPaleoView *>(curWidget)) {
              ipView->setLinkageChannel(ch);
            }
          }
        }
        if (auto *h = linkageHub()) h->setViewChannel(curId, ch);
        if (m_impl->m_workbenchShell && m_impl->m_workbenchShell->contextToolbar())
          m_impl->m_workbenchShell->contextToolbar()->setLinkageChannel(ch);
        if (m_impl->m_statusController && m_impl->m_statusController->channelPill()) m_impl->m_statusController->channelPill()->setChannel(ch);
      };
      if (m_impl->m_workbenchShell && m_impl->m_workbenchShell->contextToolbar())
        connect(m_impl->m_workbenchShell->contextToolbar(), &paleo::chrome::WorkbenchContextToolbar::linkageChannelSelected, this, applyChannel);
      connect(m_impl->m_statusController, &WorkspaceStatusBarController::activeChannelSelected, this, applyChannel);
    }
  }
}

void PaleoMainWindow::openCompositePreset(const QString &presetId)
{
  using namespace paleo::workspace;
  const auto preset = WorkspaceSessionService::builtinPreset(presetId);
  if (!preset.has_value() || !m_impl->m_workspaceDocuments) return;
  const QString docId = QStringLiteral("composite:") + preset->id;
  if (m_impl->m_workspaceDocuments->isDocumentOpen(docId)) { m_impl->m_workspaceDocuments->openDocument(docId); return; }
  auto *tab = new CompositeViewTab(this);
  tab->loadLayout(preset->rootLayout, [this, tab](const ViewLayoutNode &leaf, QWidget *parent) -> QWidget * {
    if (viewRegistry()) {
      ViewOpenRequest req;
      req.preferredViewTypeId = leaf.viewTypeId;
      req.linkageChannel = leaf.linkageChannel;
      if (const auto created = viewRegistry()->createView(req, parent); created && created.value()) {
        IPaleoView *view = created.value();
        QWidget *vw = view->widget();
        if (vw && !vw->objectName().startsWith(QStringLiteral("viewHostPlaceholder."))) {
          vw->setProperty("paleo.viewInstanceId", view->viewInstanceId());
          if (m_impl->m_workbenchShell) hideEmbeddedViewChrome(vw);
          if (m_impl->m_widgetRegistry) {
            if (leaf.viewTypeId == QLatin1String(ViewTypeIds::kSeismicSection))
              m_impl->m_widgetRegistry->registerWidgetRole(QStringLiteral("seismicSectionView"), vw);
            else if (leaf.viewTypeId == QLatin1String(ViewTypeIds::kWellComposite))
              m_impl->m_widgetRegistry->registerWidgetRole(QStringLiteral("wellCompositePanel"), vw);
          }
          if (auto *stack = vw->findChild<QUndoStack *>()) undoRouter()->registerScope(vw, stack);
          const QString leafId = leaf.viewInstanceId;
          QPointer<QWidget> safeVw(vw);
          connect(tab, &CompositeViewTab::paneChannelChanged, vw,
                  [leafId, view, safeVw](const QString &changedId, LinkageChannel ch) {
                    if (safeVw && changedId == leafId) view->setLinkageChannel(ch);
                  });
          if (vw->metaObject()->indexOfSignal("statusReadoutChanged(paleo::workspace::ViewStatusReadout)") >= 0 &&
              m_impl->m_statusController) {
            connect(vw, SIGNAL(statusReadoutChanged(paleo::workspace::ViewStatusReadout)),
                    m_impl->m_statusController, SLOT(updateReadout(paleo::workspace::ViewStatusReadout)));
          }
          const bool ownsSelf = (dynamic_cast<QWidget *>(view) == vw);
          QObject::connect(vw, &QObject::destroyed, vw, [view, ownsSelf] { if (!ownsSelf) delete view; });
          return vw;
        }
        const bool ownsSelf = (dynamic_cast<QWidget *>(view) == vw);
        delete view;
        if (!ownsSelf) delete vw;
      }
    }
    auto *card = new QWidget(parent);
    auto *lay = new QVBoxLayout(card);
    const int pad = PaleoTheme::tokens().spacingMd;
    lay->setContentsMargins(pad, pad, pad, pad);
    lay->setSpacing(PaleoTheme::tokens().spacingXs);
    lay->addStretch(1);
    QString title = leaf.viewTypeId;
    if (viewRegistry()) {
      if (const auto fac = viewRegistry()->factory(leaf.viewTypeId)) {
        if (const auto desc = fac->descriptor(); !desc.displayName.isEmpty()) title = desc.displayName;
      }
    }
    auto *titleLbl = new QLabel(title, card);
    titleLbl->setAlignment(Qt::AlignCenter);
    PaleoTheme::styleSectionTitle(titleLbl);
    auto *subLbl = new QLabel(tr("该视图当前在独立主标签页中运行"), card);
    subLbl->setAlignment(Qt::AlignCenter);
    PaleoTheme::styleMutedCaption(subLbl);
    auto *openBtn = new QPushButton(tr("打开「%1」").arg(title), card);
    openBtn->setObjectName(QStringLiteral("compositeOpenHostView.") + leaf.viewTypeId);
    openBtn->setSizePolicy(QSizePolicy::Maximum, QSizePolicy::Fixed);
    const QString targetTypeId = leaf.viewTypeId;
    connect(openBtn, &QPushButton::clicked, this, [this, targetTypeId] {
      ViewOpenRequest req;
      req.preferredViewTypeId = targetTypeId;
      const auto cb = paleo::workspace_shell::makeBuiltinViewCallbacks(
          this, m_impl->m_workspaceDocuments,
          [this](const QString &id) { return m_impl->m_previewTabs && m_impl->m_previewTabs->openDocumentById(id); },
          [this](const QString &cmd, const QVariantMap &args) { triggerCommand(cmd, args); });
      if (cb.openInHost) (void)cb.openInHost(req);
    });
    lay->addWidget(titleLbl);
    lay->addWidget(subLbl);
    lay->addWidget(openBtn, 0, Qt::AlignHCenter);
    lay->addStretch(1);
    if (auto *hub = linkageHub())
      hub->registerView(leaf.viewInstanceId, leaf.linkageChannel,
                        ViewCapability::SupportsCursorSync | ViewCapability::SupportsStratigraphicContext, {});
    return card;
  });
  connect(tab, &CompositeViewTab::focusedPaneChanged, this,
          [this, tab](const QString &paneId, const QString &viewTypeId, const QString &title, LinkageChannel ch) {
    if (m_impl->m_workbenchShell) {
      const bool showSpatial =
          viewTypeId != QLatin1String(ViewTypeIds::kStratigraphyCorr) &&
          viewTypeId != QLatin1String(ViewTypeIds::kDashboard) &&
          viewTypeId != QLatin1String(ViewTypeIds::kDataGraph) &&
          viewTypeId != QLatin1String(ViewTypeIds::kCrossplot) &&
          viewTypeId != QLatin1String(ViewTypeIds::kTable) &&
          viewTypeId != QLatin1String(ViewTypeIds::kOffice) &&
          viewTypeId != QLatin1String(ViewTypeIds::kImageGeoref);
      auto *paneView = dynamic_cast<IPaleoView *>(tab->paneContent(paneId));
      m_impl->m_workbenchShell->contextToolbar()->setLinkageChannel(ch);
      m_impl->m_workbenchShell->contextToolbar()->setViewContext(m_impl->m_currentPage, viewTypeId, showSpatial);
      m_impl->m_workbenchShell->contextToolbar()->setActiveViewTools(viewTypeId, paneView);
      m_impl->m_workbenchShell->inspector()->setTitleText(title);
    }
    if (m_impl->m_viewOutlineHost)
      m_impl->m_viewOutlineHost->setActiveView(viewTypeId, title, true);
    QString hubId = paneId;
    if (QWidget *content = tab->paneContent(paneId)) {
      const QString propId = content->property("paleo.viewInstanceId").toString();
      if (!propId.isEmpty()) hubId = propId;
    }
    if (m_impl->m_inspectorPanel) {
      const int peers = (linkageHub() && ch != LinkageChannel::None)
                            ? static_cast<int>(linkageHub()->viewsInChannel(ch).size())
                            : 0;
      m_impl->m_inspectorPanel->setActiveViewContext(viewTypeId, title, hubId, ch, peers, m_impl->m_isProjectReadOnly);
    }
    if (m_impl->m_statusController)
      m_impl->m_statusController->setActiveView(viewTypeId, hubId, ch);
  });
  connect(tab, &CompositeViewTab::paneChannelChanged, this,
          [this, tab](const QString &paneId, LinkageChannel ch) {
    QString hubId = paneId;
    if (QWidget *content = tab->paneContent(paneId)) {
      const QString propId = content->property("paleo.viewInstanceId").toString();
      if (!propId.isEmpty()) hubId = propId;
    }
    if (auto *hub = linkageHub()) hub->setViewChannel(hubId, ch);
  });
  tab->setPaneCloseGuard([this](const QString &p, QWidget *w) { return resolveCompositePaneClose(p, w); });
  m_impl->m_workspaceDocuments->adoptDocument(docId, tab, QStringLiteral("⊞ ") + preset->name, true);
  m_impl->m_workspaceDocuments->setDocumentViewType(docId, QString::fromLatin1(ViewTypeIds::kComposite));
}

void PaleoMainWindow::setupWorkspaceDockHost(QWidget *hostParent, QBoxLayout *visualLayout)
{
  const bool legacyTabStack = qEnvironmentVariable("PALEO_LEGACY_TAB_STACK").trimmed() == QLatin1String("1");
  m_impl->m_dockHost = new paleo::docking::DockHost(hostParent);
  m_impl->m_dockHost->setWidgetRegistry(m_impl->m_widgetRegistry);
  m_impl->m_dockHost->setSingleWidgetTitleBarHidden(legacyTabStack);
  if (legacyTabStack) {
    m_impl->m_dockHost->addView(QStringLiteral("surface:workspace"), tr("工作区"),
                                m_impl->m_workspaceStack, {}, false, false, false, false);
  }
  visualLayout->addWidget(m_impl->m_dockHost, 1);
  if (m_impl->m_widgetRegistry)
    m_impl->m_widgetRegistry->registerWidget(QStringLiteral("workspaceDockHost"), m_impl->m_dockHost);
  if (!m_impl->m_workspaceDocuments) return;
  if (!legacyTabStack) {
    QWidget *canvasPane = m_impl->m_workspaceStack ? m_impl->m_workspaceStack->widget(0) : nullptr;
    if (m_impl->m_workspaceStack) m_impl->m_workspaceStack->hide();
    if (m_impl->m_visualizationTabs) m_impl->m_visualizationTabs->setVisible(false);
    m_impl->m_workspaceDocuments->setNativeDockMode(true);
    m_impl->m_workspaceDocuments->setDockHost(m_impl->m_dockHost);
    if (canvasPane)
      m_impl->m_workspaceDocuments->registerSurfaceWidget(QStringLiteral("compose"), canvasPane, tr("QGIS 视图"), false, true);
    if (m_impl->m_previewTabs)
      m_impl->m_workspaceDocuments->registerSurfaceWidget(QStringLiteral("data"), m_impl->m_previewTabs, tr("数据可视化"), true, true);
    m_impl->m_workspaceDocuments->setActiveViewTracker(activeViewTracker());
    m_impl->m_workspaceDocuments->activateOpenView(QString(), QStringLiteral("compose"));
  } else {
    m_impl->m_workspaceDocuments->setDockHost(m_impl->m_dockHost);
    m_impl->m_workspaceDocuments->setActiveViewTracker(activeViewTracker());
  }
}

void PaleoMainWindow::tearOffCurrentTab()
{
  if (!m_impl->m_workspaceDocuments) return;
  const bool native = m_impl->m_workspaceDocuments->isNativeDockMode();
  const QString viewId = native ? m_impl->m_workspaceDocuments->activeViewId()
                                : m_impl->m_workspaceDocuments->currentDocumentId();
  if (viewId.isEmpty()) {
    if (statusBar()) paleo::ui::PaleoNotify::statusHint(this, tr("当前固定视图不支持移至独立窗口"), 4000);
    return;
  }
  const bool ok = native ? m_impl->m_workspaceDocuments->floatView(viewId)
                         : m_impl->m_workspaceDocuments->floatDocument(viewId);
  if (!ok && statusBar())
    paleo::ui::PaleoNotify::statusHint(this, tr("当前标签页不支持移至独立窗口"), 4000);
}

void PaleoMainWindow::buildWorkspaceInspectorDock()
{
  m_impl->m_inspectorDock = new PaleoDockWidget(tr("检查器"), this);
  m_impl->m_inspectorDock->setObjectName(QStringLiteral("workspaceInspectorDock"));
  m_impl->m_inspectorPanel = new WorkspaceInspectorPanel(m_impl->m_inspectorDock);
  m_impl->m_inspectorDock->setWidget(m_impl->m_inspectorPanel);
  addDockWidget(Qt::RightDockWidgetArea, m_impl->m_inspectorDock);
  if (m_impl->m_rightDock) tabifyDockWidget(m_impl->m_rightDock, m_impl->m_inspectorDock);
  m_impl->m_inspectorDock->setUserWantsVisible(false);
  m_impl->m_inspectorDock->setProgrammaticVisible(false);

  connect(m_impl->m_inspectorPanel, &WorkspaceInspectorPanel::locateOnMapRequested, this, [this] { showPage(QStringLiteral("compose")); });
  connect(m_impl->m_inspectorPanel, &WorkspaceInspectorPanel::openDataGraphRequested, this, [this] { openDataGraph(); });

  if (m_impl->m_selection) {
    connect(m_impl->m_selection, &SelectionContext::activeHorizonChanged, this, [this](const QString &) { syncInspectorSelection(); });
    connect(m_impl->m_selection, &SelectionContext::activeUnitChanged, this, [this](const paleo::strat::UnitSelection &) { syncInspectorSelection(); });
    connect(m_impl->m_selection, &SelectionContext::selectionChanged, this, [this](const QStringList &, const QString &) { syncInspectorSelection(); });
    connect(m_impl->m_selection, &SelectionContext::targetChanged, this, [this](const SelectionTarget &, const QString &, quint64) { syncInspectorSelection(); });
  }
  syncInspectorSelection();

  bindCommand(QStringLiteral("view.focusOpenSeismicSectionTab"), [this](const QVariantMap &params) {
    const QString sectionId = params.value(QStringLiteral("sectionId")).toString().trimmed();
    if (!m_impl->m_workspaceDocuments || sectionId.isEmpty()) return;
    const QString docId = QStringLiteral("seismic_section:") + sectionId;
    if (m_impl->m_workspaceDocuments->isDocumentOpen(docId)) m_impl->m_workspaceDocuments->openDocument(docId);
  });
  bindCommand(QStringLiteral("view.openSeismicSectionSplit"), [this](const QVariantMap &params) {
    using namespace paleo::workspace;
    const QString sectionId = params.value(QStringLiteral("sectionId")).toString().trimmed();
    openCompositePreset(QString::fromLatin1(CompositePresetIds::kMapSeismicSplit));
    if (sectionId.isEmpty() || !m_impl->m_workspaceDocuments) return;
    if (auto *comp = qobject_cast<CompositeViewTab *>(m_impl->m_workspaceDocuments->currentDocumentContent())) {
      const DataItemRef item{QString::fromLatin1(DataItemKinds::kSeismicSectionObject), sectionId, {}, {}};
      for (const QString &leafId : comp->currentLayout().leafInstanceIds()) {
        if (auto *ipView = dynamic_cast<IPaleoView *>(comp->paneContent(leafId))) {
          if (ipView->viewTypeId() == QLatin1String(ViewTypeIds::kSeismicSection)) (void)ipView->bindPrimary(item);
        }
      }
    }
  });
  bindCommand(QStringLiteral("view.openSeismicSectionTab"), [this](const QVariantMap &params) {
    using namespace paleo::workspace;
    if (!m_impl->m_workspaceDocuments || !viewRegistry()) return;
    const QString sectionId = params.value(QStringLiteral("sectionId")).toString().trimmed();
    if (sectionId.isEmpty()) return;
    const QString docId = QStringLiteral("seismic_section:") + sectionId;
    if (m_impl->m_workspaceDocuments->isDocumentOpen(docId)) { m_impl->m_workspaceDocuments->openDocument(docId); return; }
    ViewOpenRequest req;
    req.preferredViewTypeId = QString::fromLatin1(ViewTypeIds::kSeismicSection);
    req.primaryItem = {QString::fromLatin1(DataItemKinds::kSeismicSectionObject), sectionId, {}, {}};
    req.linkageChannel = LinkageChannel::A;
    const auto created = viewRegistry()->createView(req, this);
    if (!created || !created.value() || !created.value()->widget()) return;
    IPaleoView *view = created.value();
    QWidget *vw = view->widget();
    if (auto *stack = vw->findChild<QUndoStack *>()) {
      undoRouter()->registerScope(vw, stack);
      connect(stack, &QUndoStack::cleanChanged, this, [this, docId](bool clean) {
        if (m_impl->m_workspaceDocuments) m_impl->m_workspaceDocuments->setDocumentDirty(docId, !clean);
      });
    }
    const QString tabTitle = view->title().isEmpty() ? tr("地震剖面") : view->title();
    vw->setProperty("paleo.viewInstanceId", view->viewInstanceId());
    if (m_impl->m_workbenchShell) hideEmbeddedViewChrome(vw);
    if (m_impl->m_widgetRegistry)
      m_impl->m_widgetRegistry->registerWidgetRole(QStringLiteral("seismicSectionView"), vw);
    const bool ownsSelf = (dynamic_cast<QWidget *>(view) == vw);
    QObject::connect(vw, &QObject::destroyed, vw, [view, ownsSelf] {
      if (!ownsSelf) delete view;
    });
    m_impl->m_workspaceDocuments->adoptDocument(docId, vw, tabTitle, true);
    m_impl->m_workspaceDocuments->setDocumentViewType(docId, QString::fromLatin1(ViewTypeIds::kSeismicSection));
    m_impl->m_workspaceDocuments->openDocument(docId);
  });
}

void PaleoMainWindow::openWorkspaceInspector()
{
  exitWorkspaceFocus(this);
  if (m_impl->m_workbenchShell) {
    m_impl->m_workbenchShell->setInspectorVisible(true);
    m_impl->m_workbenchShell->inspector()->setCurrentTab(paleo::chrome::WorkbenchInspector::PropertiesTab); return; }
  if (m_impl->m_inspectorDock) { m_impl->m_inspectorDock->show(); m_impl->m_inspectorDock->raise(); }
}

void PaleoMainWindow::syncInspectorSelection()
{
  if (!m_impl->m_inspectorPanel || !m_impl->m_selection)
    return;
  const SelectionTarget tgt = m_impl->m_selection->target();
  QString wellOrEntity = tgt.entityId;
  if (wellOrEntity.isEmpty() && !m_impl->m_selection->selectedIds().isEmpty())
    wellOrEntity = m_impl->m_selection->selectedIds().first();
  if (!wellOrEntity.isEmpty() && m_impl->m_previewDoc && m_impl->m_previewDoc->catalogQuery()) {
    const QString readable = m_impl->m_previewDoc->catalogQuery()->entityById(wellOrEntity).name;
    if (!readable.isEmpty() && readable != wellOrEntity)
      wellOrEntity = QStringLiteral("%1 (%2)").arg(readable, wellOrEntity);
  }
  m_impl->m_inspectorPanel->setGeologicalSelection(
      m_impl->m_selection->activeHorizon(), m_impl->m_selection->activeUnit().displayName, wellOrEntity, tgt.layerId);
}
void PaleoMainWindow::resetUndoFocus()
{
  if (m_impl->m_faultPanel) m_impl->m_faultPanel->cancelCutDraw();
  if (m_impl->m_undoRouter) m_impl->m_undoRouter->resetFocus();
}

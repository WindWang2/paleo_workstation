// 层：视图
// PaleoMainWindow：#748 主窗口撤销组——QUndoGroup 按焦点切换各停靠面原生栈。
#include "paleomainwindow.h"
#include "../qgis/qgiscanvascontroller.h"
#include "../qgis/qgisauxiliarylayerhelper.h"
#include "../qgis/qgisprojectservice.h"
#include "../qgis/spatialcompanionlayerregistry.h"
#include "notifications/paleonotify.h"
#include <QBoxLayout>
#include <QFileInfo>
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
#include "workspace/officedocumentview.h"
#include "workspace/stratigraphycorrview.h"
#include "workspace/workspaceviewloaders.h"
#include "wellcomposite/wellcompositeview.h"
#include "wellcomposite/derivedsink.h"
#include "wellsection/wellsectionpanel.h"
#include "wellsection/wellsectionview.h"
#include "seismic3d/seismic3dview.h"
#include "seismic3d/seismic3dviewpanel.h"
#include "workspace/viewoutlinehost.h"
#include "workspace/workspacecontextbar.h"
#include "workspace/workspaceinspectorpanel.h"
#include "workspace/workspacestatusbar.h"
#include "workspace/compositeviewtab.h"
#include "ui/chrome/workbenchcontexttoolbar.h"
#include "ui/chrome/workbenchinspector.h"
#include "ui/chrome/workbenchshell.h"
#include "ui/docking/dockhost.h"
#include "ui/docking/shellwidgetregistry.h"
#include "workflow/documentsession.h"
#include "workflow/stratigraphyworkflow.h"
#include "workflow/workspace/workspacesessionservice.h"
#include "workspacedockdocuments.h"
#include "workspacefocus.h"
#include "catalog/datacatalog_api.h"
#include "services/previewdoc.h"
#include "services/workspace/viewdescriptor.h"
#include "ui/paleotheme.h"
#include <QLabel>
#include <QPushButton>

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
      if (req.primaryItem.kind == QLatin1String(DataItemKinds::kSeismicSectionObject) &&
          !req.primaryItem.id.isEmpty() && triggerCmd) {
        triggerCmd(QStringLiteral("view.openSeismicSectionTab"),
                   QVariantMap{{QStringLiteral("sectionId"), req.primaryItem.id}});
        return true;
      }
      return docs && docs->openDocument(QStringLiteral("seismicSectionDock"));
    }
    if (typeId == QLatin1String(ViewTypeIds::kWellSection)) {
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
  StratigraphyWorkflow *stratigraphy = nullptr;
  std::function<bool()> isReadOnly;
  std::function<void(WellComposite::WellCompositeView *)> onWellViewCreated;
  std::function<void(WellComposite::WellCompositePanel *, const paleo::workspace::DataItemRef &)> loadWellData;
  std::function<TableDataPayload(const paleo::workspace::DataItemRef &)> loadTableData;
  std::function<ImageRefPayload(const paleo::workspace::DataItemRef &)> resolveImage;
  std::function<OfficeDocumentPayload(const paleo::workspace::DataItemRef &)> resolveDocument;
  std::function<bool(const QString &)> openPreviewDoc;
  std::function<void(const QString &, const QVariantMap &)> triggerCmd;
  std::function<void(const QStringList &, const QStringList &, const QStringList &)> onMapOverlayDropped;
  std::function<bool(const paleo::workspace::DataItemRef &, QString *, QString *, QPointF *)>
      resolveWellLocation;
};

void registerWorkspaceViewFactories(paleo::workspace::ViewRegistry *registry,
                                    WorkspaceFactoryRefs refs) {
  using namespace paleo::workspace;
  if (!registry || registry->contains(QString::fromLatin1(ViewTypeIds::kMap2D))) {
    return;
  }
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
  QPointer<WellSectionPanel> srcWellSection(refs.wellSectionPanel);
  sectionHooks.onViewCreated = [srcWellSection](WellSectionView *view) {
    if (!view || !view->panel() || !srcWellSection) return;
    view->panel()->setProjectScope(srcWellSection->projectScope());
    const auto currentWells = srcWellSection->wells();
    if (!currentWells.isEmpty()) view->panel()->setSection(currentWells);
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

  registry->unregisterFactory(QString::fromLatin1(ViewTypeIds::kStratigraphyCorr));
  StratigraphyCorrViewHooks stratHooks;
  stratHooks.workflow = refs.stratigraphy;
  stratHooks.linkageHub = refs.hub;
  (void)registry->registerFactory(createStratigraphyCorrViewFactory(std::move(stratHooks)));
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
  if (!m_undoRouter)
  {
    m_undoRouter = new PaleoUndoGroupRouter(this);
    m_undoRouter->setCommandChrome(ribbonBar());
    m_undoRouter->setWritable(!m_isProjectReadOnly);
    if (m_projectSvc)
      connect(m_projectSvc, &QgisProjectService::projectOpened, m_undoRouter, [this] {
        m_undoRouter->handleFocusChanged(QApplication::focusWidget());
      }, Qt::QueuedConnection);
    connect(m_undoRouter, &PaleoUndoGroupRouter::targetChanged, this, [this] {
      if (m_statusController && m_undoRouter) {
        const auto step = m_undoRouter->describe(true);
        m_statusController->syncUndoStep(step.available, step.text);
      }
    });
  }
  return m_undoRouter;
}

void PaleoMainWindow::bindUndoGroup(PaleoEditingToolbar *edit)
{
  if (!edit)
    return;
  auto *router = undoRouter();
  edit->setUndoRouter(router);
  if (!m_canvasCtl || !m_canvasCtl->canvasWidget())
    return;
  const QPointer<paleo::fault::FaultManagerPanel> fault(m_faultPanel);
  const auto mapTarget = edit->canvasUndoTarget();
  const auto canvasTarget = [fault, mapTarget] {
    return fault && fault->cutDrawActive() ? fault->undoTarget() : mapTarget;
  };
  router->registerScope(m_canvasCtl->canvasWidget(), nullptr, {
      [canvasTarget](bool undo) { return canvasTarget().describe(undo); },
      [canvasTarget](bool undo) { return canvasTarget().step(undo); }
  });
  if (fault)
    connect(fault, &paleo::fault::FaultManagerPanel::cutDrawToggled,
            router, &PaleoUndoGroupRouter::targetChanged, Qt::UniqueConnection);
}

void PaleoMainWindow::updateUndoProjectGate(bool readOnly)
{
  if (m_undoRouter)
    m_undoRouter->setWritable(!readOnly);
  if (m_faultPanel)
    m_faultPanel->setUndoReadOnly(readOnly);
  if (m_seismicSectionDock)
    m_seismicSectionDock->setInterpretationReadOnly(readOnly);
  // C-W3（#995）：数据列表局部撤销（按钮 + data.list.undo/redo 快捷键 + 程序
  // 直调）接入同一宿主写许可——此前面板只看栈可操作性，只读工程下局部
  // Ctrl+Z 仍会改目录。不清栈：历史保留，恢复可写后按原契约继续可用。
  for (auto *panel : paleo::docking::ShellWidgetRegistry::findAllIn<DataListPanel>(
           this, QStringLiteral("dataListPanel")))
    panel->setUndoReadOnly(readOnly);
  for (auto *shell : findChildren<PaleoLayoutDesignerShell *>())
    if (auto *undo = shell->undoStack())
      undo->setReadOnly(readOnly);
  if (m_shellHooks)
    m_shellHooks->runReadOnlyHooks(readOnly);
  if (m_workspaceContextBar)
    m_workspaceContextBar->setProjectReadOnly(readOnly);
}

paleo::host::ShellHookRegistry *PaleoMainWindow::shellHooks()
{
  if (!m_shellHooks)
    m_shellHooks = std::make_unique<paleo::host::ShellHookRegistry>();
  return m_shellHooks.get();
}

paleo::workspace::ViewRegistry *PaleoMainWindow::viewRegistry()
{
  if (!m_viewRegistry)
    m_viewRegistry = new paleo::workspace::ViewRegistry(this);
  return m_viewRegistry.data();
}

paleo::workspace::ViewLinkageHub *PaleoMainWindow::linkageHub()
{
  if (!m_linkageHub) {
    m_linkageHub = new paleo::workspace::ViewLinkageHub(this);
    if (m_selection)
      m_linkageHub->attachSelectionContext(m_selection);
    wireCompanionRegistry();
  }
  return m_linkageHub.data();
}

void PaleoMainWindow::setCompanionLayerRegistry(SpatialCompanionLayerRegistry *registry)
{
  m_companionRegistry = registry;
  wireCompanionRegistry();
}

void PaleoMainWindow::wireCompanionRegistry()
{
  if (!m_companionRegistry || !m_linkageHub)
    return;
  m_companionRegistry->setCanvasController(m_canvasCtl);
  connect(m_linkageHub.data(), &paleo::workspace::ViewLinkageHub::footprintUpserted,
          m_companionRegistry.data(), &SpatialCompanionLayerRegistry::upsertFootprint,
          Qt::UniqueConnection);
  connect(m_linkageHub.data(), &paleo::workspace::ViewLinkageHub::footprintRemoved,
          m_companionRegistry.data(), &SpatialCompanionLayerRegistry::removeFootprint,
          Qt::UniqueConnection);
  const auto hubKey = QVariant::fromValue<quintptr>(reinterpret_cast<quintptr>(m_linkageHub.data()));
  if (m_companionRegistry->property("paleo.companionChannelHub") != hubKey) {
    m_companionRegistry->setProperty("paleo.companionChannelHub", hubKey);
    connect(m_linkageHub.data(), &paleo::workspace::ViewLinkageHub::viewChannelChanged,
            m_companionRegistry.data(),
            [reg = m_companionRegistry](const QString &viewId, paleo::workspace::LinkageChannel ch) {
              if (reg && viewId == QLatin1String("surface.compose"))
                reg->setTargetChannel(ch);
            });
  }
  m_companionRegistry->syncFromFootprints(m_linkageHub->allFootprints());
}

namespace {
struct ActiveViewInfo {
  QString viewTypeId;
  QString viewLabel;
  bool showStrat = true;
  paleo::workspace::LinkageChannel defaultChannel = paleo::workspace::LinkageChannel::A;
};

ActiveViewInfo classifyActiveView(const QString &docId, const QString &surface)
{
  using namespace paleo::workspace;
  ActiveViewInfo info{QString::fromLatin1(ViewTypeIds::kMap2D), QString(), true, LinkageChannel::A};
  if (docId == QLatin1String("seismicSectionDock") || docId.startsWith(QLatin1String("seismic_section:"))) {
    info.viewTypeId = QString::fromLatin1(ViewTypeIds::kSeismicSection);
    info.viewLabel = PaleoMainWindow::tr("地震剖面");
  } else if (docId == QLatin1String("seismic3dDock")) {
    info.viewTypeId = QString::fromLatin1(ViewTypeIds::kSeismic3D);
    info.viewLabel = PaleoMainWindow::tr("三维地震");
  } else if (docId == QLatin1String("wellSectionDock")) {
    info.viewTypeId = QString::fromLatin1(ViewTypeIds::kWellSection);
    info.viewLabel = PaleoMainWindow::tr("连井剖面");
  } else if (docId == QLatin1String("fence") || docId.startsWith(QLatin1String("fence:"))) {
    info.viewTypeId = QString::fromLatin1(ViewTypeIds::kFence);
    info.viewLabel = PaleoMainWindow::tr("栅状图");
  } else if (docId.startsWith(QLatin1String("preview:"))) {
    if (docId == QLatin1String("preview:project_dashboard") || docId.startsWith(QLatin1String("preview:dashboard:"))) {
      info = {QString::fromLatin1(ViewTypeIds::kDashboard), PaleoMainWindow::tr("工区看板"), false, LinkageChannel::None};
    } else if (docId == QLatin1String("preview:graph") || docId.startsWith(QLatin1String("preview:graph:"))) {
      info = {QString::fromLatin1(ViewTypeIds::kDataGraph), PaleoMainWindow::tr("资料图谱"), false, LinkageChannel::None};
    } else if (docId == QLatin1String("preview:survey_area") ||
               docId == QLatin1String("preview:survey_map") ||
               docId.startsWith(QLatin1String("preview:map:"))) {
      info = {QString::fromLatin1(ViewTypeIds::kMap2D), PaleoMainWindow::tr("测区全景地图"), true, LinkageChannel::A};
    } else if (docId.startsWith(QLatin1String("preview:model-well:")) ||
               docId.startsWith(QLatin1String("preview:well:")) ||
               docId.startsWith(QLatin1String("preview:well_log:"))) {
      info = {QString::fromLatin1(ViewTypeIds::kWellComposite), PaleoMainWindow::tr("单井柱状图"), true, LinkageChannel::A};
    } else {
      info = {QString::fromLatin1(ViewTypeIds::kTable), PaleoMainWindow::tr("数据视图"), false, LinkageChannel::None};
    }
  } else if (surface == QLatin1String("correlation")) {
    info.viewTypeId = QString::fromLatin1(ViewTypeIds::kStratigraphyCorr);
    info.viewLabel = PaleoMainWindow::tr("地层对比");
  } else if (surface == QLatin1String("data")) {
    info = {QString::fromLatin1(ViewTypeIds::kTable), PaleoMainWindow::tr("数据视图"), false, LinkageChannel::None};
  }
  return info;
}
} // namespace

void PaleoMainWindow::syncWorkspaceContextBar()
{
  if (!m_workspaceContextBar)
    return;
  using namespace paleo::workspace;
  QString docId;
  QString surface;
  if (m_workspaceDocuments) {
    docId = m_workspaceDocuments->currentDocumentId();
    surface = m_workspaceDocuments->currentSurface();
  }
  const ActiveViewInfo info = classifyActiveView(docId, surface);
  const QString viewTypeId = info.viewTypeId;
  const QString viewLabel = info.viewLabel;
  const bool showStrat = info.showStrat;
  const LinkageChannel defaultChannel = info.defaultChannel;

  QString activeInstanceId = docId.isEmpty() ? (surface.isEmpty() ? QStringLiteral("surface.compose") : QStringLiteral("surface.") + surface) : docId;
  if (m_workspaceDocuments) {
    WorkspaceFactoryRefs refs;
    refs.window = this;
    refs.docs = m_workspaceDocuments;
    refs.previewTabs = m_previewTabs;
    refs.projectSvc = m_projectSvc;
    refs.canvasCtl = m_canvasCtl;
    refs.selection = m_selection;
    refs.hub = linkageHub();
    refs.wellSectionPanel = m_wellSectionPanel;
    refs.seismicTaskSvc = m_seismicTaskSvc;
    refs.seismic3dPanel = m_seismic3dPanel;
    refs.taskSvc = m_taskSvc;
    refs.stratigraphy = m_stratigraphy;
    refs.isReadOnly = [this] { return m_isProjectReadOnly; };
    refs.onWellViewCreated = [this](WellComposite::WellCompositeView *view) {
      const QPointer<WellComposite::WellCompositeView> safeView(view);
      if (auto *hooks = shellHooks()) {
        hooks->addReadOnlyHook([safeView](bool readOnly) {
          if (safeView) safeView->setReadOnly(readOnly);
        });
      }
    };
    refs.loadWellData = [this](WellComposite::WellCompositePanel *panel, const DataItemRef &item) {
      paleo::workspace_shell::loadWellCompositeItem(panel, item, m_previewDoc, m_taskSvc, m_documentSession);
    };
    refs.resolveWellLocation = [this](const DataItemRef &item, QString *wId, QString *wName, QPointF *pt) {
      const auto loc = paleo::workspace_shell::resolveWellAnchorLocation(item, m_previewDoc);
      if (loc.valid) { if (wId) *wId = loc.wellId; if (wName) *wName = loc.wellName; if (pt) *pt = {loc.mapX, loc.mapY}; }
      return loc.valid;
    };
    refs.loadTableData = [this](const DataItemRef &item) {
      return paleo::workspace_shell::loadTablePayload(item, m_previewDoc);
    };
    refs.resolveImage = [this](const DataItemRef &item) {
      return paleo::workspace_shell::resolveImageRef(item, m_previewDoc);
    };
    refs.resolveDocument = [this](const DataItemRef &item) {
      return paleo::workspace_shell::resolveOfficeDocument(item, m_previewDoc);
    };
    refs.openPreviewDoc = [this](const QString &id) {
      return m_previewTabs && m_previewTabs->openDocumentById(id);
    };
    refs.triggerCmd = [this](const QString &cmd, const QVariantMap &args) {
      triggerCommand(cmd, args);
    };
    refs.onMapOverlayDropped = [this](const QStringList &assets,
                                      const QStringList &decls,
                                      const QStringList &files) {
      DataCatalog *cat = m_previewDoc ? m_previewDoc->catalog() : nullptr;
      const QString projDir = m_projectSvc ? QFileInfo(m_projectSvc->projectPath()).absolutePath() : QString();
      QStringList errs;
      const int added = QgisAuxiliaryLayerHelper::applyOverlayDrop(
          m_projectSvc, m_canvasCtl, m_layerSvc, cat, projDir, assets, decls, files, true, &errs);
      if (!errs.isEmpty())
        PaleoNotify::warning(this, tr("拖放叠加辅助图层"), errs.join(QLatin1Char('\n')));
      if (added > 0 && statusBar())
        statusBar()->showMessage(tr("已拖入并叠加 %1 个辅助参考图层").arg(added), 5000);
    };
    registerWorkspaceViewFactories(viewRegistry(), std::move(refs));
    if (QWidget *curWidget = m_workspaceDocuments->currentDocumentContent()) {
      const QString propId = curWidget->property("paleo.viewInstanceId").toString();
      if (!propId.isEmpty()) activeInstanceId = propId;
    }
  }
  ViewLinkageHub *hub = linkageHub();
  if (hub && !hub->viewsInChannel(LinkageChannel::A).contains(activeInstanceId) &&
      !hub->viewsInChannel(LinkageChannel::B).contains(activeInstanceId) &&
      !hub->viewsInChannel(LinkageChannel::C).contains(activeInstanceId) &&
      !hub->viewsInChannel(LinkageChannel::None).contains(activeInstanceId)) {
    hub->registerView(activeInstanceId, defaultChannel, ViewCapability::SupportsStratigraphicContext, {});
  }
  const LinkageChannel activeChannel = hub ? hub->viewChannel(activeInstanceId) : defaultChannel;
  const int peerCount = (hub && activeChannel != LinkageChannel::None)
                            ? static_cast<int>(hub->viewsInChannel(activeChannel).size())
                            : 0;
  const QString effectiveLabel = viewLabel.isEmpty() ? tr("二维地图") : viewLabel;

  m_workspaceContextBar->setProjectReadOnly(m_isProjectReadOnly);
  m_workspaceContextBar->setLinkageChannel(activeChannel);
  m_workspaceContextBar->setActiveContext(viewTypeId, viewLabel, showStrat, false, nullptr);
  if (m_workbenchShell) {
    m_workbenchShell->contextToolbar()->setLinkageChannel(activeChannel);
    m_workbenchShell->contextToolbar()->setViewContext(m_currentPage, viewTypeId, showStrat);
    m_workbenchShell->inspector()->setTitleText(effectiveLabel);
  }

  bool syncedComposite = false;
  if (m_workspaceDocuments) {
    if (auto *comp = qobject_cast<CompositeViewTab *>(m_workspaceDocuments->currentDocumentContent())) {
      syncedComposite = true;
      const QString paneId = comp->focusedPaneId();
      if (!paneId.isEmpty() && m_viewOutlineHost)
        m_viewOutlineHost->setActiveView(viewTypeId, effectiveLabel, true);
    }
  }
  if (!syncedComposite && m_viewOutlineHost)
    m_viewOutlineHost->setActiveView(viewTypeId, effectiveLabel, false);
  if (m_inspectorPanel)
    m_inspectorPanel->setActiveViewContext(viewTypeId, effectiveLabel, activeInstanceId,
                                           activeChannel, peerCount, m_isProjectReadOnly);

  if (m_statusController) {
    m_statusController->setActiveView(viewTypeId, activeInstanceId, activeChannel);
    if (!m_workspaceContextBar->property("paleo.channelWired").toBool()) {
      m_workspaceContextBar->setProperty("paleo.channelWired", true);
      const auto applyChannel = [this](LinkageChannel ch) {
        if (m_workspaceDocuments) {
          if (auto *comp = qobject_cast<CompositeViewTab *>(m_workspaceDocuments->currentDocumentContent())) {
            const QString focusedPane = comp->focusedPaneId();
            if (!focusedPane.isEmpty()) {
              comp->setPaneChannel(focusedPane, ch);
              return;
            }
          }
        }
        QString curDoc = m_workspaceDocuments ? m_workspaceDocuments->currentDocumentId() : QString();
        QString curSurf = m_workspaceDocuments ? m_workspaceDocuments->currentSurface() : QString();
        QString curId = curDoc.isEmpty() ? (curSurf.isEmpty() ? QStringLiteral("surface.compose") : QStringLiteral("surface.") + curSurf) : curDoc;
        if (m_workspaceDocuments) {
          if (QWidget *curWidget = m_workspaceDocuments->currentDocumentContent()) {
            const QString propId = curWidget->property("paleo.viewInstanceId").toString();
            if (!propId.isEmpty()) curId = propId;
            if (auto *ipView = dynamic_cast<IPaleoView *>(curWidget)) {
              ipView->setLinkageChannel(ch);
            }
          }
        }
        if (auto *h = linkageHub())
          h->setViewChannel(curId, ch);
        if (m_workspaceContextBar)
          m_workspaceContextBar->setLinkageChannel(ch);
        if (m_statusController && m_statusController->channelPill())
          m_statusController->channelPill()->setChannel(ch);
      };
      connect(m_workspaceContextBar, &WorkspaceContextBar::linkageChannelSelected, this, applyChannel);
      connect(m_statusController, &WorkspaceStatusBarController::activeChannelSelected, this, applyChannel);
    }
  }
}

void PaleoMainWindow::openCompositePreset(const QString &presetId)
{
  using namespace paleo::workspace;
  const auto preset = WorkspaceSessionService::builtinPreset(presetId);
  if (!preset.has_value() || !m_workspaceDocuments)
    return;
  const QString docId = QStringLiteral("composite:") + preset->id;
  if (m_workspaceDocuments->isDocumentOpen(docId)) {
    m_workspaceDocuments->openDocument(docId);
    return;
  }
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
          if (m_widgetRegistry) {
            if (leaf.viewTypeId == QLatin1String(ViewTypeIds::kSeismicSection))
              m_widgetRegistry->registerWidgetRole(QStringLiteral("seismicSectionView"), vw);
            else if (leaf.viewTypeId == QLatin1String(ViewTypeIds::kWellComposite))
              m_widgetRegistry->registerWidgetRole(QStringLiteral("wellCompositePanel"), vw);
          }
          if (auto *stack = vw->findChild<QUndoStack *>()) {
            undoRouter()->registerScope(vw, stack);
          }
          const QString leafId = leaf.viewInstanceId;
          QPointer<QWidget> safeVw(vw);
          connect(tab, &CompositeViewTab::paneChannelChanged, vw,
                  [leafId, view, safeVw](const QString &changedId, LinkageChannel ch) {
                    if (safeVw && changedId == leafId) view->setLinkageChannel(ch);
                  });
          if (vw->metaObject()->indexOfSignal("statusReadoutChanged(paleo::workspace::ViewStatusReadout)") >= 0 &&
              m_statusController) {
            connect(vw, SIGNAL(statusReadoutChanged(paleo::workspace::ViewStatusReadout)),
                    m_statusController, SLOT(updateReadout(paleo::workspace::ViewStatusReadout)));
          }
          const bool ownsSelf = (dynamic_cast<QWidget *>(view) == vw);
          QObject::connect(vw, &QObject::destroyed, vw, [view, ownsSelf] {
            if (!ownsSelf) delete view;
          });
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
        const auto desc = fac->descriptor();
        if (!desc.displayName.isEmpty())
          title = desc.displayName;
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
          this, m_workspaceDocuments,
          [this](const QString &id) { return m_previewTabs && m_previewTabs->openDocumentById(id); },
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
    if (m_workspaceContextBar) {
      m_workspaceContextBar->setLinkageChannel(ch);
      m_workspaceContextBar->setActiveContext(viewTypeId, title, true, false, nullptr);
    }
    if (m_viewOutlineHost)
      m_viewOutlineHost->setActiveView(viewTypeId, title, true);
    QString hubId = paneId;
    if (QWidget *content = tab->paneContent(paneId)) {
      const QString propId = content->property("paleo.viewInstanceId").toString();
      if (!propId.isEmpty()) hubId = propId;
    }
    if (m_inspectorPanel) {
      const int peers = (linkageHub() && ch != LinkageChannel::None)
                            ? static_cast<int>(linkageHub()->viewsInChannel(ch).size())
                            : 0;
      m_inspectorPanel->setActiveViewContext(viewTypeId, title, hubId, ch, peers, m_isProjectReadOnly);
    }
    if (m_statusController)
      m_statusController->setActiveView(viewTypeId, hubId, ch);
  });
  connect(tab, &CompositeViewTab::paneChannelChanged, this,
          [this, tab](const QString &paneId, LinkageChannel ch) {
    QString hubId = paneId;
    if (QWidget *content = tab->paneContent(paneId)) {
      const QString propId = content->property("paleo.viewInstanceId").toString();
      if (!propId.isEmpty()) hubId = propId;
    }
    if (auto *hub = linkageHub())
      hub->setViewChannel(hubId, ch);
  });
  m_workspaceDocuments->adoptDocument(docId, tab, QStringLiteral("⊞ ") + preset->name, true);
  m_workspaceDocuments->setDocumentViewType(docId, QString::fromLatin1(ViewTypeIds::kComposite));
}

void PaleoMainWindow::setupWorkspaceDockHost(QWidget *hostParent, QBoxLayout *visualLayout)
{
  m_dockHost = new paleo::docking::DockHost(hostParent);
  m_dockHost->setWidgetRegistry(m_widgetRegistry);
  m_dockHost->setSingleWidgetTitleBarHidden(true);
  m_dockHost->addView(QStringLiteral("surface:workspace"), tr("工作区"),
                      m_workspaceStack, {}, false, false, false, false);
  visualLayout->addWidget(m_dockHost, 1);
  if (m_widgetRegistry)
    m_widgetRegistry->registerWidget(QStringLiteral("workspaceDockHost"), m_dockHost);
  if (m_workspaceDocuments)
    m_workspaceDocuments->setDockHost(m_dockHost);
}

void PaleoMainWindow::tearOffCurrentTab()
{
  if (!m_workspaceDocuments)
    return;
  const QString docId = m_workspaceDocuments->currentDocumentId();
  if (docId.isEmpty()) {
    if (statusBar())
      statusBar()->showMessage(tr("当前固定视图不支持移至独立窗口"), 4000);
    return;
  }
  if (!m_workspaceDocuments->floatDocument(docId)) {
    if (statusBar())
      statusBar()->showMessage(tr("当前标签页不支持移至独立窗口"), 4000);
  }
}

void PaleoMainWindow::buildWorkspaceInspectorDock()
{
  m_inspectorDock = new PaleoDockWidget(tr("检查器"), this);
  m_inspectorDock->setObjectName(QStringLiteral("workspaceInspectorDock"));
  m_inspectorPanel = new WorkspaceInspectorPanel(m_inspectorDock);
  m_inspectorDock->setWidget(m_inspectorPanel);
  addDockWidget(Qt::RightDockWidgetArea, m_inspectorDock);
  if (m_rightDock)
    tabifyDockWidget(m_rightDock, m_inspectorDock);
  m_inspectorDock->setUserWantsVisible(false);
  m_inspectorDock->setProgrammaticVisible(false);

  connect(m_inspectorPanel, &WorkspaceInspectorPanel::locateOnMapRequested, this,
          [this] { showPage(QStringLiteral("compose")); });
  connect(m_inspectorPanel, &WorkspaceInspectorPanel::openDataGraphRequested, this,
          [this] { openDataGraph(); });

  if (m_selection) {
    connect(m_selection, &SelectionContext::activeHorizonChanged, this,
            [this](const QString &) { syncInspectorSelection(); });
    connect(m_selection, &SelectionContext::activeUnitChanged, this,
            [this](const paleo::strat::UnitSelection &) { syncInspectorSelection(); });
    connect(m_selection, &SelectionContext::selectionChanged, this,
            [this](const QStringList &, const QString &) { syncInspectorSelection(); });
    connect(m_selection, &SelectionContext::targetChanged, this,
            [this](const SelectionTarget &, const QString &, quint64) { syncInspectorSelection(); });
  }
  syncInspectorSelection();

  bindCommand(QStringLiteral("view.openSeismicSectionTab"), [this](const QVariantMap &params) {
    using namespace paleo::workspace;
    if (!m_workspaceDocuments || !viewRegistry()) return;
    const QString sectionId = params.value(QStringLiteral("sectionId")).toString().trimmed();
    if (sectionId.isEmpty()) return;
    const QString docId = QStringLiteral("seismic_section:") + sectionId;
    if (m_workspaceDocuments->isDocumentOpen(docId)) {
      m_workspaceDocuments->openDocument(docId);
      return;
    }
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
        if (m_workspaceDocuments) m_workspaceDocuments->setDocumentDirty(docId, !clean);
      });
    }
    const QString tabTitle = view->title().isEmpty() ? tr("地震剖面") : view->title();
    vw->setProperty("paleo.viewInstanceId", view->viewInstanceId());
    if (m_widgetRegistry)
      m_widgetRegistry->registerWidgetRole(QStringLiteral("seismicSectionView"), vw);
    const bool ownsSelf = (dynamic_cast<QWidget *>(view) == vw);
    QObject::connect(vw, &QObject::destroyed, vw, [view, ownsSelf] {
      if (!ownsSelf) delete view;
    });
    m_workspaceDocuments->adoptDocument(docId, vw, tabTitle, true);
    m_workspaceDocuments->setDocumentViewType(docId, QString::fromLatin1(ViewTypeIds::kSeismicSection));
    m_workspaceDocuments->openDocument(docId);
  });
}

void PaleoMainWindow::openWorkspaceInspector()
{
  exitWorkspaceFocus(this);
  if (m_workbenchShell) {
    m_workbenchShell->setInspectorVisible(true);
    m_workbenchShell->inspector()->setCurrentTab(paleo::chrome::WorkbenchInspector::PropertiesTab);
    return;
  }
  if (m_inspectorDock) {
    m_inspectorDock->show();
    m_inspectorDock->raise();
  }
}

void PaleoMainWindow::syncInspectorSelection()
{
  if (!m_inspectorPanel || !m_selection)
    return;
  const SelectionTarget tgt = m_selection->target();
  QString wellOrEntity = tgt.entityId;
  if (wellOrEntity.isEmpty() && !m_selection->selectedIds().isEmpty())
    wellOrEntity = m_selection->selectedIds().first();
  if (!wellOrEntity.isEmpty() && m_previewDoc && m_previewDoc->catalogQuery()) {
    const QString readable = m_previewDoc->catalogQuery()->entityById(wellOrEntity).name;
    if (!readable.isEmpty() && readable != wellOrEntity)
      wellOrEntity = QStringLiteral("%1 (%2)").arg(readable, wellOrEntity);
  }
  m_inspectorPanel->setGeologicalSelection(
      m_selection->activeHorizon(),
      m_selection->activeUnit().displayName,
      wellOrEntity,
      tgt.layerId);
}

void PaleoMainWindow::resetUndoFocus()
{
  if (m_faultPanel)
    m_faultPanel->cancelCutDraw();
  if (m_undoRouter)
    m_undoRouter->resetFocus();
}

// 层：视图
// PaleoMainWindow：#748 主窗口撤销组——QUndoGroup 按焦点切换各停靠面原生栈。
#include "paleomainwindow.h"
#include "../qgis/qgiscanvascontroller.h"
#include "../qgis/qgisprojectservice.h"
#include "datapreview/datapreviewtabs.h"
#include "edittools/editingtoolbar.h"
#include "edittools/undogrouprouter.h"
#include "host/shellhookregistry.h"
#include "host/viewregistry.h"
#include "linkage/selectioncontext.h"
#include "linkage/viewlinkagehub.h"
#include "workspace/builtinviewfactories.h"
#include "workspace/map2dview.h"
#include "wellcomposite/wellcompositepanel.h"
#include "wellcomposite/wellcompositeview.h"
#include "wellsection/wellsectionpanel.h"
#include "wellsection/wellsectionview.h"
#include "seismic3d/seismic3dview.h"
#include "seismic3d/seismic3dviewpanel.h"
#include "workspace/viewoutlinehost.h"
#include "workspace/workspacecontextbar.h"
#include "workspace/workspaceinspectorpanel.h"
#include "workspace/workspacestatusbar.h"
#include "workspace/compositeviewtab.h"
#include "workspace/workspacefloatingwindow.h"
#include "workflow/documentsession.h"
#include "workflow/workspace/workspacesessionservice.h"
#include "workflow/xmlpreviewsession.h"
#include "workspacedockdocuments.h"
#include "workspacefocus.h"
#include "catalog/datacatalog_api.h"
#include "services/previewdoc.h"
#include "services/welllogset.h"
#include "services/workspace/viewdescriptor.h"
#include "ui/paleotheme.h"
#include <QCoreApplication>
#include <QFileInfo>
#include <QLabel>
#include <QPushButton>

namespace {

WellComposite::CurveData toWellCompositeCurve(const QString &name,
                                              const QString &unit,
                                              const QVector<double> &depths,
                                              const QVector<double> &values,
                                              int colorIndex) {
  const auto &t = PaleoTheme::tokens();
  const QColor palette[] = {t.primary, t.success, t.warning, t.error, t.primaryText, t.textMuted};
  WellComposite::CurveData cd;
  cd.name = name;
  cd.unit = unit;
  cd.color = palette[colorIndex >= 0 ? (colorIndex % 6) : 0];
  cd.depths.reserve(depths.size());
  for (double d : depths) {
    cd.depths.append(static_cast<float>(d));
  }
  cd.values.reserve(values.size());
  float valMin = 1e9f;
  float valMax = -1e9f;
  for (double v : values) {
    if (v <= -999.0 || v >= 99999.0) {
      cd.values.append(-9999.0f);
      continue;
    }
    const float fv = static_cast<float>(v);
    cd.values.append(fv);
    if (fv < valMin) valMin = fv;
    if (fv > valMax) valMax = fv;
  }
  cd.minScale = (valMin < valMax) ? valMin : 0.0f;
  cd.maxScale = (valMin < valMax) ? valMax : 100.0f;
  return cd;
}

XmlPreviewSession *prepareWellXmlSession(WellComposite::WellCompositePanel *panel,
                                         PaleoTaskService *taskSvc,
                                         paleo::document::DocumentSession *docSession,
                                         const QString &wellEntityId,
                                         const QString &sourcePath,
                                         const QString &wellName) {
  auto *session = panel->findChild<XmlPreviewSession *>(QStringLiteral("wellCompositeViewLoader"));
  if (!session) {
    session = new XmlPreviewSession(panel);
    session->setObjectName(QStringLiteral("wellCompositeViewLoader"));
  }
  QObject::disconnect(session, &XmlPreviewSession::ready, panel, nullptr);
  session->setTaskService(taskSvc);
  if (docSession && !wellEntityId.isEmpty()) {
    session->setDocumentSession(docSession, wellEntityId);
  }
  const QPointer<WellComposite::WellCompositePanel> safePanel(panel);
  QObject::connect(session, &XmlPreviewSession::ready, panel,
                   [safePanel, sourcePath, wellName](const XmlPreviewData &data) {
                     if (!safePanel) return;
                     if (data.chartOk) {
                       (void)safePanel->loadWellData(data.chart, sourcePath, false);
                       QStringList summary;
                       if (!data.interpretationSummary.isEmpty()) summary.append(data.interpretationSummary);
                       summary.append(data.chart.dataWarnings);
                       const QString text = summary.join(QLatin1Char('\n')).trimmed();
                       if (!text.isEmpty()) safePanel->setPreviewSummary(text);
                     } else {
                       if (!wellName.isEmpty()) safePanel->setWellName(wellName);
                       if (!data.chartError.isEmpty()) {
                         safePanel->setPreviewSummary(
                             QCoreApplication::translate("WellCompositeView", "井道图无法读取：%1")
                                 .arg(data.chartError));
                       }
                     }
                   });
  return session;
}

void loadLasAssetIntoPanel(WellComposite::WellCompositePanel *panel,
                           const QString &itemId,
                           const QString &absPath,
                           const QString &wellName,
                           const QString &indexBasis,
                           const QString &format,
                           PreviewDocService *previewDoc) {
  if (auto *oldConn = panel->findChild<QObject *>(QStringLiteral("wellCompositeLasConn"))) {
    delete oldConn;
  }
  const QString prevKey = panel->property("paleo.wellViewLasKey").toString();
  if (!prevKey.isEmpty()) {
    previewDoc->releaseLas(prevKey, panel);
  }
  const QString reqKey =
      QStringLiteral("wellview:%1:%2").arg(reinterpret_cast<quintptr>(panel)).arg(itemId);
  panel->setProperty("paleo.wellViewLasKey", reqKey);

  auto *connOwner = new QObject(panel);
  connOwner->setObjectName(QStringLiteral("wellCompositeLasConn"));
  const quint64 selfTag = PreviewDocService::consumerTag(panel);
  const QPointer<WellComposite::WellCompositePanel> safePanel(panel);

  QObject::connect(previewDoc, &PreviewDocService::lasReady, connOwner,
                   [safePanel, reqKey, selfTag, wellName, indexBasis, format](
                       const QString &key,
                       const QStringList &names,
                       const QList<LasCurve> &curves,
                       quint64 consumer) {
                     if (!safePanel || consumer != selfTag || key != reqKey) return;
                     if (curves.size() != names.size()) {
                       safePanel->setPreviewSummary(
                           QCoreApplication::translate("WellCompositeView",
                                                       "曲线装载失败：头/整份曲线数不一致"));
                       return;
                     }
                     WellCurveRef ref;
                     ref.indexBasis = indexBasis;
                     ref.format = format;
                     QVector<double> md;
                     QString error;
                     if (!WellLogSet::mdAxisInMetres(ref, curves, &md, &error)) {
                       safePanel->setPreviewSummary(error);
                       return;
                     }
                     QVector<WellComposite::CurveData> compCurves;
                     compCurves.reserve(names.size() > 1 ? names.size() - 1 : 0);
                     for (int i = 1; i < names.size(); ++i) {
                       compCurves.append(
                           toWellCompositeCurve(names.at(i), curves.at(i).unit, md, curves.at(i).values, i - 1));
                     }
                     (void)safePanel->loadLasCurves(wellName, compCurves);
                   });
  QObject::connect(previewDoc, &PreviewDocService::lasFailed, connOwner,
                   [safePanel, reqKey, selfTag](const QString &key, const QString &reason, quint64 consumer) {
                     if (!safePanel || consumer != selfTag || key != reqKey) return;
                     safePanel->setPreviewSummary(
                         QCoreApplication::translate("WellCompositeView", "曲线装载失败：%1").arg(reason));
                   });
  previewDoc->requestLas(reqKey, absPath, {}, panel);
}

void loadWellCompositeItem(WellComposite::WellCompositePanel *panel,
                           const paleo::workspace::DataItemRef &item,
                           PreviewDocService *previewDoc,
                           PaleoTaskService *taskSvc,
                           paleo::document::DocumentSession *docSession) {
  using namespace paleo::workspace;
  if (!panel || !item.isValid() || !previewDoc || !previewDoc->catalogQuery()) {
    return;
  }
  const CatalogQuery cat = previewDoc->catalogQuery();
  const QString projectDir = cat->projectDir();
  panel->setProjectName(projectDir);

  if (item.kind == QLatin1String(DataItemKinds::kModelWell)) {
    bool ok = false;
    const qlonglong modelWellId = item.id.toLongLong(&ok);
    if (!ok || modelWellId <= 0) return;
    const QString wellEntityId = previewDoc->entityIdForModelWell(modelWellId);
    QString wellName = !wellEntityId.isEmpty() ? cat->entityById(wellEntityId).name : QString();
    if (wellName.isEmpty()) {
      wellName = QCoreApplication::translate("WellCompositeView", "井 %1").arg(modelWellId);
    }
    panel->setWellName(wellName);
    auto *session = prepareWellXmlSession(panel, taskSvc, docSession, wellEntityId, QString(), wellName);
    session->openModelWell(projectDir, modelWellId, wellName);
    return;
  }
  if (item.kind != QLatin1String(DataItemKinds::kCatalogAsset)) {
    return;
  }
  const CatalogAsset asset = cat->assetById(item.id);
  if (asset.id.isEmpty()) return;
  const CatalogVersion currentVer = cat->currentVersion(item.id);
  const CatalogVersion version = item.versionId.isEmpty() ? currentVer : cat->versionById(item.versionId);
  if (version.id.isEmpty()) return;
  const QString absPath = previewDoc->absolutePathForVersion(version);
  if (absPath.isEmpty()) return;
  const QString wellEntityId = previewDoc->entityIdForAsset(item.id);
  QString wellName = !wellEntityId.isEmpty() ? cat->entityById(wellEntityId).name : QString();
  if (wellName.isEmpty()) wellName = asset.displayName;
  panel->setWellName(wellName);

  const bool isCurrent = item.versionId.isEmpty() || item.versionId == currentVer.id;
  const qlonglong modelSource =
      (isCurrent && version.stage == QLatin1String("RAW"))
          ? version.extra.value(QStringLiteral("areaModelSourceId")).toLongLong()
          : 0;
  const qlonglong modelWell =
      !wellEntityId.isEmpty()
          ? cat->entityById(wellEntityId).extra.value(QStringLiteral("areaModelWellId")).toLongLong()
          : 0;
  const QString fmt = asset.format.toLower();
  const bool isLas = (modelSource == 0) &&
                     (fmt == QLatin1String("las") ||
                      QFileInfo(absPath).suffix().compare(QLatin1String("las"), Qt::CaseInsensitive) == 0);
  if (isLas) {
    loadLasAssetIntoPanel(panel, item.id, absPath, wellName, QString(), fmt, previewDoc);
    return;
  }
  auto *session = prepareWellXmlSession(panel, taskSvc, docSession, wellEntityId, absPath, wellName);
  session->open(absPath, version.sha256, projectDir, modelSource, modelWell, cat->refusesWrites());
}

} // namespace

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
  std::function<bool()> isReadOnly;
  std::function<void(WellComposite::WellCompositeView *)> onWellViewCreated;
  std::function<void(WellComposite::WellCompositePanel *, const paleo::workspace::DataItemRef &)> loadWellData;
  std::function<bool(const QString &)> openPreviewDoc;
  std::function<void(const QString &, const QVariantMap &)> triggerCmd;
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
  (void)registry->registerFactory(createMap2DViewFactory(std::move(mapHooks)));

  registry->unregisterFactory(QString::fromLatin1(ViewTypeIds::kWellComposite));
  WellComposite::WellCompositeViewHooks wellHooks;
  wellHooks.selection = refs.selection;
  wellHooks.linkageHub = refs.hub;
  wellHooks.isReadOnly = std::move(refs.isReadOnly);
  wellHooks.loadWellData = std::move(refs.loadWellData);
  wellHooks.onViewCreated = std::move(refs.onWellViewCreated);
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
  };
  (void)registry->registerFactory(seismic::createSeismic3DViewFactory(std::move(s3dHooks)));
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
  for (auto *panel : findChildren<DataListPanel *>())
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
  }
  return m_linkageHub.data();
}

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
  QString viewTypeId = QString::fromLatin1(ViewTypeIds::kMap2D);
  QString viewLabel;
  bool showStrat = true;
  LinkageChannel defaultChannel = LinkageChannel::A;
  if (docId == QLatin1String("seismicSectionDock") || docId.startsWith(QLatin1String("seismic_section:"))) {
    viewTypeId = QString::fromLatin1(ViewTypeIds::kSeismicSection);
    viewLabel = tr("地震剖面");
  } else if (docId == QLatin1String("seismic3dDock")) {
    viewTypeId = QString::fromLatin1(ViewTypeIds::kSeismic3D);
    viewLabel = tr("三维地震");
  } else if (docId == QLatin1String("wellSectionDock")) {
    viewTypeId = QString::fromLatin1(ViewTypeIds::kWellSection);
    viewLabel = tr("连井剖面");
  } else if (docId == QLatin1String("fence") || docId.startsWith(QLatin1String("fence:"))) {
    viewTypeId = QString::fromLatin1(ViewTypeIds::kFence);
    viewLabel = tr("栅状图");
  } else if (docId.startsWith(QLatin1String("preview:"))) {
    if (docId == QLatin1String("preview:project_dashboard") || docId.startsWith(QLatin1String("preview:dashboard:"))) {
      viewTypeId = QString::fromLatin1(ViewTypeIds::kDashboard);
      viewLabel = tr("工区看板");
      showStrat = false;
      defaultChannel = LinkageChannel::None;
    } else if (docId == QLatin1String("preview:graph") || docId.startsWith(QLatin1String("preview:graph:"))) {
      viewTypeId = QString::fromLatin1(ViewTypeIds::kDataGraph);
      viewLabel = tr("资料图谱");
      showStrat = false;
      defaultChannel = LinkageChannel::None;
    } else if (docId.startsWith(QLatin1String("preview:model-well:")) ||
               docId.startsWith(QLatin1String("preview:well:")) ||
               docId.startsWith(QLatin1String("preview:well_log:"))) {
      viewTypeId = QString::fromLatin1(ViewTypeIds::kWellComposite);
      viewLabel = tr("单井柱状图");
      showStrat = true;
      defaultChannel = LinkageChannel::A;
    } else {
      viewTypeId = QString::fromLatin1(ViewTypeIds::kTable);
      viewLabel = tr("数据视图");
      showStrat = false;
      defaultChannel = LinkageChannel::None;
    }
  } else if (surface == QLatin1String("correlation")) {
    viewTypeId = QString::fromLatin1(ViewTypeIds::kStratigraphyCorr);
    viewLabel = tr("地层对比");
  } else if (surface == QLatin1String("data")) {
    viewTypeId = QString::fromLatin1(ViewTypeIds::kTable);
    viewLabel = tr("数据视图");
    showStrat = false;
    defaultChannel = LinkageChannel::None;
  } else if (surface.isEmpty() && docId.isEmpty()) {
    viewLabel.clear();
    showStrat = true;
  }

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
      loadWellCompositeItem(panel, item, m_previewDoc, m_taskSvc, m_documentSession);
    };
    refs.openPreviewDoc = [this](const QString &id) {
      return m_previewTabs && m_previewTabs->openDocumentById(id);
    };
    refs.triggerCmd = [this](const QString &cmd, const QVariantMap &args) {
      triggerCommand(cmd, args);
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
    PaleoTheme::applyThemedStyleSheet(titleLbl, [] { return PaleoTheme::sectionTitleStyleSheet(); });
    auto *subLbl = new QLabel(tr("该视图当前在独立主标签页中运行"), card);
    subLbl->setAlignment(Qt::AlignCenter);
    PaleoTheme::applyThemedStyleSheet(subLbl, [] { return PaleoTheme::mutedCaptionStyleSheet(); });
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
  QWidget *content = nullptr;
  QString title;
  if (!m_workspaceDocuments->detachDocument(docId, &content, &title) || !content) {
    if (statusBar())
      statusBar()->showMessage(tr("当前标签页不支持移至独立窗口"), 4000);
    return;
  }
  const auto ch = linkageHub() ? linkageHub()->viewChannel(docId) : paleo::workspace::LinkageChannel::A;
  auto *win = new WorkspaceFloatingWindow(docId, title, content, ch, nullptr);
  win->setAttribute(Qt::WA_DeleteOnClose, true);
  connect(win, &WorkspaceFloatingWindow::reattachRequested, this,
          [this](const QString &id, QWidget *returned, const QString &t) {
    if (m_workspaceDocuments && returned)
      m_workspaceDocuments->adoptDocument(id, returned, t, true);
  });
  connect(win, &WorkspaceFloatingWindow::channelChanged, this,
          [this](const QString &id, paleo::workspace::LinkageChannel c) {
    if (auto *hub = linkageHub())
      hub->setViewChannel(id, c);
  });
  win->show();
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

// 层：视图
// PaleoMainWindow：#748 主窗口撤销组——QUndoGroup 按焦点切换各停靠面原生栈。
#include "paleomainwindow.h"
#include "../qgis/qgiscanvascontroller.h"
#include "../qgis/qgisprojectservice.h"
#include "edittools/editingtoolbar.h"
#include "edittools/undogrouprouter.h"
#include "host/shellhookregistry.h"
#include "host/viewregistry.h"
#include "linkage/viewlinkagehub.h"
#include "workspace/workspacecontextbar.h"
#include "workspace/workspacestatusbar.h"
#include "workspacedockdocuments.h"
#include "services/workspace/viewdescriptor.h"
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
  if (docId == QLatin1String("seismicSectionDock")) {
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
    viewTypeId = QString::fromLatin1(ViewTypeIds::kWellComposite);
    viewLabel = tr("数据视图");
    showStrat = !docId.contains(QLatin1String("dashboard")) && !docId.contains(QLatin1String("graph"));
    if (!showStrat) defaultChannel = LinkageChannel::None;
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

  const QString activeInstanceId = docId.isEmpty() ? (surface.isEmpty() ? QStringLiteral("surface.compose") : QStringLiteral("surface.") + surface) : docId;
  ViewLinkageHub *hub = linkageHub();
  if (hub && !hub->viewsInChannel(LinkageChannel::A).contains(activeInstanceId) &&
      !hub->viewsInChannel(LinkageChannel::B).contains(activeInstanceId) &&
      !hub->viewsInChannel(LinkageChannel::C).contains(activeInstanceId) &&
      !hub->viewsInChannel(LinkageChannel::None).contains(activeInstanceId)) {
    hub->registerView(activeInstanceId, defaultChannel, ViewCapability::SupportsStratigraphicContext, {});
  }
  const LinkageChannel activeChannel = hub ? hub->viewChannel(activeInstanceId) : defaultChannel;

  m_workspaceContextBar->setProjectReadOnly(m_isProjectReadOnly);
  m_workspaceContextBar->setLinkageChannel(activeChannel);
  m_workspaceContextBar->setActiveContext(viewTypeId, viewLabel, showStrat, false, nullptr);

  if (m_statusController) {
    m_statusController->setActiveView(viewTypeId, activeInstanceId, activeChannel);
    if (!m_workspaceContextBar->property("paleo.channelWired").toBool()) {
      m_workspaceContextBar->setProperty("paleo.channelWired", true);
      const auto applyChannel = [this](LinkageChannel ch) {
        QString curDoc = m_workspaceDocuments ? m_workspaceDocuments->currentDocumentId() : QString();
        QString curSurf = m_workspaceDocuments ? m_workspaceDocuments->currentSurface() : QString();
        const QString curId = curDoc.isEmpty() ? (curSurf.isEmpty() ? QStringLiteral("surface.compose") : QStringLiteral("surface.") + curSurf) : curDoc;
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

void PaleoMainWindow::resetUndoFocus()
{
  if (m_faultPanel)
    m_faultPanel->cancelCutDraw();
  if (m_undoRouter)
    m_undoRouter->resetFocus();
}

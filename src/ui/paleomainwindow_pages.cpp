// 层：视图
// paleomainwindow_pages — 页切换域（方向 83 拆 TU）：showPage（六页/启动页/
// 原生地层对比页的中央面与 dock 显隐编排）、地层对比页进出时的 dock
// 保存/恢复、任务驱动的底栏自动露出。自本体移入，逻辑逐行保持。
#include "paleomainwindow.h"
#include "paleomainwindow_impl.h"
#include "ui/chrome/workbenchshell.h"
#include "ui/docking/shellwidgetregistry.h"
#include "workspacedockdocuments.h"
#include "workspacefocus.h"
#include "workspacelayoutscope.h"
#include "paleomainwindow_internal.h"

#include "../metadata/paleoprojectstore.h" // showStartup 只读态现取 store 真源（白名单六头）
#include "datapreview/datapreviewtabs.h" // m_previewTabs 的 findChild 需完整类型（上行转换）
#include "subintervalselectorbar.h" // 层段结果刷新窄出口需完整类型
#include "wellcomposite/derivedsink.h" // 井综合派生 sink 显式接线
#include "pages/pageshared.h" // kPageIds（页序表）
#include "../qgis/qgiscanvascontroller.h" // 非编辑页停用活动工具
#include "../qgis/qgislayerprofile.h" // applyPageProfile（页面档案）
#include "../qgis/qgisprojectservice.h" // 工程在场判定（startup 逃逸）
#include "../services/paleotaskservice.h" // PaleoTask::running/quiet
#include "../workflow/mappingworkbench.h" // 编图链三页测井基础图层保证在场

#include <QTabBar>
#include <QSignalBlocker>
#include <QDockWidget>
#include <QMainWindow>
#include <QStackedLayout>
#include <QStackedWidget>
#include <QTabWidget>
#include <QToolButton>

using paleo::mainwindow_internal::pageDockTitles;

namespace
{
// 页作用域的数字化工具面：编辑/编图工具只属于编图链三页
// （预测/约束/编图——PALEO_QGIS_PLAN §9 的物源线、相界编辑所在）。
// 数据管理页是纯数据面（预览+实体视图），验证页是检查面：
// 两页画布只作展示，编辑 dock 隐藏，且进入时停用活动画布工具。
const QStringList kEditingToolPages = {
  QStringLiteral("predict"),
  QStringLiteral("constraint"),
  QStringLiteral("compose"),
};
QString taskStageLabel(const QString &stage)
{
  static const QHash<QString, const char *> labels = {
    {QStringLiteral("scan"), QT_TRANSLATE_NOOP("PaleoMainWindow", "扫描")},
    {QStringLiteral("parse"), QT_TRANSLATE_NOOP("PaleoMainWindow", "解析")},
    {QStringLiteral("index"), QT_TRANSLATE_NOOP("PaleoMainWindow", "建立索引")},
    {QStringLiteral("decode"), QT_TRANSLATE_NOOP("PaleoMainWindow", "解码")},
    {QStringLiteral("hash"), QT_TRANSLATE_NOOP("PaleoMainWindow", "校验")},
    {QStringLiteral("build"), QT_TRANSLATE_NOOP("PaleoMainWindow", "构建")},
    {QStringLiteral("publish"), QT_TRANSLATE_NOOP("PaleoMainWindow", "发布")}
  };
  const auto label = labels.value(stage);
  return label ? PaleoMainWindow::tr(label) : stage;
}
} // namespace


void PaleoMainWindow::refreshSubIntervalProjectResults()
{
  if (m_impl->m_subIntervalSelectorBar) m_impl->m_subIntervalSelectorBar->refreshProjectResults();
}

void PaleoMainWindow::setWellCompositePanelConfigurator(
    const std::function<void(WellComposite::WellCompositePanel *)> &configurator)
{
  if (!m_impl->m_previewTabs) return;
  m_impl->m_previewTabs->setWellCompositePanelConfigurator(
      [this, configurator](WellComposite::WellCompositePanel *panel) {
        if (panel && m_impl->m_wellCompositeDerivedSink) m_impl->m_wellCompositeDerivedSink->watchPanel(panel);
        if (configurator) configurator(panel);
      });
}


namespace paleo::mainwindow_internal
{

void raiseTabifiedDock(QMainWindow *window, QDockWidget *dock)
{
  if (!dock)
    return;
  dock->raise();
  if (!window || !dock->visibleRegion().isEmpty())
    return;
  const QList<QDockWidget *> peers = window->tabifiedDockWidgets(dock);
  if (peers.isEmpty())
    return;
  // Qt 6 在嵌套单子项 QDockAreaLayoutInfo 下 raise() 可能不会切换内部 QTabBar；
  // 通过匹配标题与同槽对端页签兜底切换当前索引。
  for (QTabBar *bar : window->findChildren<QTabBar *>(QString(), Qt::FindDirectChildrenOnly))
  {
    if (!bar->objectName().isEmpty())
      continue;
    int dockIdx = -1;
    bool hasPeer = false;
    for (int i = 0; i < bar->count(); ++i)
    {
      const QString text = bar->tabText(i);
      if (text == dock->windowTitle())
        dockIdx = i;
      for (const QDockWidget *peer : peers)
        if (peer && text == peer->windowTitle())
          hasPeer = true;
    }
    if (dockIdx >= 0 && hasPeer)
    {
      bar->setCurrentIndex(dockIdx);
      return;
    }
  }
}

void applyPageDockPolicy(const QString &pageId, const PageDockState &s,
                         QMainWindow *window)
{
  if (auto *mw = qobject_cast<PaleoMainWindow *>(window); mw && mw->isWorkbenchShellActive()) {
    const auto hideManaged = [](PaleoDockWidget *d) { if (d) d->setProgrammaticVisible(false); };
    hideManaged(s.dataList);
    hideManaged(s.left);
    hideManaged(s.right);
    hideManaged(s.inspector);
    if (auto *agent = paleo::docking::ShellWidgetRegistry::findIn<QDockWidget>(
            window, QStringLiteral("aiAgentDock"))) {
      if (auto *pd = qobject_cast<PaleoDockWidget *>(agent)) pd->setProgrammaticVisible(false);
      else agent->hide();
    }
    if (s.wellSection)
      s.wellSection->setProgrammaticVisible(pageId != QLatin1String("data") &&
          s.wellSection->userWantsVisible() &&
          !s.wellSection->property("workspaceCentralDocument").toBool());
    for (auto *dock : paleo::docking::ShellWidgetRegistry::findAllIn<PaleoDockWidget>(
             window, QStringLiteral("mappingReference")))
      if (dock->property("paleo.mappingReference").toBool())
        dock->setProgrammaticVisible(kEditingToolPages.contains(pageId) && dock->userWantsVisible());
    return;
  }
  const bool inWorkspace = pageId != QLatin1String("startup");
  const bool allowDocks = inWorkspace && !s.previewMaximized;
  if (s.right)
    s.right->setProgrammaticVisible(allowDocks && s.right->userWantsVisible());
  if (s.inspector)
    s.inspector->setProgrammaticVisible(allowDocks && s.inspector->userWantsVisible());

  // 方案 B（DESIGN.md 2026-12-19）：左侧单一停靠槽位 [工区数据 | 视图内容]
  // 在所有工作区页面（含数据管理与地层对比）并存，切页不再强行隐藏另一页签；
  // 仅在二者可见时切换前置页签。
  if (s.dataList)
    s.dataList->setProgrammaticVisible(allowDocks && s.dataList->userWantsVisible());
  if (s.left)
    s.left->setProgrammaticVisible(allowDocks && s.left->userWantsVisible());
  if (allowDocks)
  {
    if (pageId == QLatin1String("data"))
    {
      if (s.dataList && s.dataList->isVisible())
        raiseTabifiedDock(window, s.dataList);
    }
    else if (s.left && s.left->isVisible())
    {
      raiseTabifiedDock(window, s.left);
    }
  }

  // 数据页面底部保留给预览与视图空间；离开数据页面后恢复用户期望的底栏状态。
  if (pageId == QLatin1String("data"))
  {
    if (s.wellSection)
      s.wellSection->setProgrammaticVisible(false);
  }
  else
  {
    if (s.wellSection && s.wellSection->userWantsVisible() && !s.wellSection->property("workspaceCentralDocument").toBool())
      s.wellSection->setProgrammaticVisible(true);
  }
  // 编图参考面板随地图工作区进出；保留关闭意愿，恢复布局也走同一规则。
  if (window)
    for (auto *dock : paleo::docking::ShellWidgetRegistry::findAllIn<PaleoDockWidget>(
             window, QStringLiteral("mappingReference")))
      if (dock->property("paleo.mappingReference").toBool())
        dock->setProgrammaticVisible(kEditingToolPages.contains(pageId) && dock->userWantsVisible());
}

bool inspectorPrecedesAgent(QMainWindow *window)
{
  auto *inspector = paleo::docking::ShellWidgetRegistry::findIn<QDockWidget>(
      window, QStringLiteral("pagePanelDock"));
  auto *agent = paleo::docking::ShellWidgetRegistry::findIn<QDockWidget>(
      window, QStringLiteral("aiAgentDock"));
  if (inspector && agent && inspector->isVisible() && agent->isVisible() &&
      window->tabifiedDockWidgets(inspector).contains(agent))
    return !inspector->visibleRegion().isEmpty();
  return window->property("inspectorBeforeAgent").toBool();
}

} // namespace paleo::mainwindow_internal

void PaleoMainWindow::showPage(const QString &pageId)
{
  WorkspaceLayoutScope ordinaryLayout(this);
  const int idx = paleo::pagesinternal::kPageIds.indexOf(pageId);
  if (idx < 0)
  {
    qWarning() << "PaleoMainWindow::showPage — unknown page id:" << pageId;
    return;
  }
  if (pageId != QLatin1String("data") && m_impl->m_previewMaximized)
    if (auto *button = m_impl->m_previewTabs->findChild<QToolButton *>(QStringLiteral("previewMaxButton")))
      button->setChecked(false);
  auto *agent = paleo::docking::ShellWidgetRegistry::findIn<QDockWidget>(
      this, QStringLiteral("aiAgentDock"));
  const bool agentInFront = agent && !agent->visibleRegion().isEmpty();
  const bool inspectorFirst = paleo::mainwindow_internal::inspectorPrecedesAgent(this);
  const bool leavingCorrelation = m_impl->m_currentPage == QLatin1String("correlation") &&
                                  pageId != m_impl->m_currentPage;
  m_impl->m_currentPage = pageId;
  bool toMap = true;
  if (m_impl->m_workspaceDocuments) {
    // W4（D6）：数据管理页没有固定面——中央区保持当前文档；当前是别的面或标签条为空时退回地图。
    const bool dataPage = pageId == QLatin1String("data");
    const QString current = m_impl->m_workspaceDocuments->currentSurface();
    toMap = !dataPage || m_impl->m_workspaceDocuments->count() == 0 ||
            (!current.isEmpty() && current != QLatin1String("compose"));
    const QString surface = pageId == QLatin1String("correlation") ? QStringLiteral("correlation")
                                                                   : QStringLiteral("compose");
    const QString title = surface == QLatin1String("correlation") ? tr("地层对比") : tr("QGIS 视图");
    if (toMap)
      m_impl->m_workspaceDocuments->showSurface(surface, dataPage ? QStringLiteral("compose") : pageId, title,
                                        tr("QGIS 视图"),
                                        m_impl->m_projectSvc && !m_impl->m_projectSvc->projectPath().isEmpty());
  }
  // 编图过程不必需预先填写解释说明（解释可后台自动生成，非阻断步骤）。

  // Scroll hosts isolate content hints; switching a page never resizes a dock.
  if (auto *host = findChild<QWidget *>(QStringLiteral("rightPanelHost")))
    if (auto *stack = qobject_cast<QStackedLayout *>(host->layout()))
      stack->setCurrentIndex(idx);
  if (m_impl->m_rightDock)
    m_impl->m_rightDock->setWindowTitle(pageDockTitles().at(idx));

  // ---- m2(D): 页面图层档案——切到编图页即应用该页档案（数据页 no-op）。
  // 档案表在 QgisLayerProfileService（predict/constraint/compose/validate）。
  applyCurrentPageProfile();

  // A workflow step implies the workspace: leave the startup page once a
  // project exists (with no project the startup page stays — nothing to show).
  if (m_impl->m_centerStack && m_impl->m_centerStack->currentIndex() == 0 && m_impl->m_projectSvc &&
      !m_impl->m_projectSvc->projectPath().isEmpty())
    m_impl->m_centerStack->setCurrentIndex(1);

  // 数据管理页是列表面（数据列表 + 中央预览文档），其余四页是画布面。井上
  // 图层状态不受影响——回到画布页照常看图。W4：数据页的中央区由文档类决定
  //（当前文档或地图），这里不再切到预览组件。
  const bool nativeDock = m_impl->m_workspaceDocuments && m_impl->m_workspaceDocuments->isNativeDockMode();
  if (!nativeDock && m_impl->m_workspaceStack &&
      (pageId != QLatin1String("data") || toMap ||
       (m_impl->m_workspaceDocuments && m_impl->m_workspaceDocuments->currentSurface() == QLatin1String("compose"))))
    m_impl->m_workspaceStack->setCurrentIndex(pageId == QLatin1String("correlation") ? 2 : 0);

  if (m_impl->m_projectSvc && !m_impl->m_projectSvc->projectPath().isEmpty() && kEditingToolPages.contains(pageId))
    prepareMappingReferenceDock();
  paleo::mainwindow_internal::applyPageDockPolicy(
      pageId, {m_impl->m_leftDock, m_impl->m_dataListDock, m_impl->m_wellSectionDock,
               m_impl->m_previewMaximized, m_impl->m_rightDock, m_impl->m_inspectorDock}, this);

  if (pageId == QLatin1String("correlation"))
  {
    m_impl->m_centerStack->setCurrentIndex(1); // 显示原生地层对比视图（停靠栏保留用户意愿，全屏专注统一走 F8）
    // Native correlation shares the current Paleo project. No external process.
  }
  else if (leavingCorrelation && (!m_impl->m_projectSvc || m_impl->m_projectSvc->projectPath().isEmpty()) &&
           m_impl->m_centerStack && m_impl->m_centerStack->currentIndex() != 0)
    m_impl->m_centerStack->setCurrentIndex(0);

  // 图层平台：页面档案——不同页面激活不同图层组（QgsMapThemeCollection，
  // data 页 no-op）。本函数前段 applyCurrentPageProfile() 已按 m_currentPage
  // 应用过同一档案（含 kPageIds 守卫）；此前这里再直调一次 = 每次切页双份
  // 摆树 + 双份画布刷新（profileApplied ×2），已删。

  // 编图链三页的图层列表必须带测井基础图层（存在才物化；2026-10-10 用户
  // 要求）。覆盖首预测落盘后与跨工程重开两种时机。
  if (m_impl->m_workbench && (pageId == QLatin1String("predict") ||
                      pageId == QLatin1String("constraint") ||
                      pageId == QLatin1String("compose")))
    m_impl->m_workbench->ensureWellBaseLayers();

  // 页作用域工具面：编辑命令组只在编图链三页的 ribbon 里。落到非编辑页
  // 时停用活动画布工具——各工具 deactivate() 统一发 abort 信号，约束捕获/
  // 编辑会话经 owner 的 abort 路径拆台（等价 §42.15 的 Esc）。
  if (!kEditingToolPages.contains(pageId) && m_impl->m_canvasCtl)
    m_impl->m_canvasCtl->deactivateTool();
  if (!m_impl->m_rightDock->isHidden() && tabifiedDockWidgets(m_impl->m_rightDock).contains(agent)) {
    if (inspectorFirst) m_impl->m_rightDock->raise();
    else if (agentInFront) agent->raise();
    setProperty("inspectorBeforeAgent", false);
  }
  if (m_impl->m_workbenchShell) {
    m_impl->m_workbenchShell->setStartupMode(false);
    m_impl->m_workbenchShell->selectModule(pageId);
    syncWorkspaceContextBar();
    syncWorkbenchShellState();
  }
}

void PaleoMainWindow::syncTaskStatus()
{
  auto *status = findChild<QToolButton *>(QStringLiteral("workspaceTaskStatus"));
  if (!status) return;
  QStringList details;
  QString stage;
  if (m_impl->m_taskSvc) {
    for (const PaleoTask *task : m_impl->m_taskSvc->tasks()) {
      if (!task->running() || task->quiet()) continue;
      const QString progress = task->stagePercent() >= 0
          ? tr("%1%").arg(task->stagePercent()) : QString();
      const QString step = (taskStageLabel(task->stage()) + QLatin1Char(' ') + progress).trimmed();
      if (details.isEmpty()) stage = step;
      details.append((task->title() + QLatin1Char(' ') + step).trimmed());
    }
  }
  QString text = details.isEmpty() ? tr("就绪") : tr("后台任务 %1").arg(details.size());
  if (!stage.isEmpty()) text += tr(" · %1").arg(status->fontMetrics().elidedText(
      stage, Qt::ElideRight, status->fontMetrics().horizontalAdvance(tr("正在处理数据 100%"))));
  status->setText(text);
  const QString tone = details.isEmpty() ? QStringLiteral("muted") : QString();
  if (status->property("statusTone").toString() != tone) {
    status->setProperty("statusTone", tone);
    if (status->style()) {
      status->style()->unpolish(status);
      status->style()->polish(status);
    }
  }
  status->setToolTip(details.isEmpty() ? tr("打开任务中心") : details.join(QLatin1Char('\n')));
  status->setAccessibleName(tr("任务中心 · %1").arg(text));
}

void PaleoMainWindow::showStartup()
{
  exitWorkspaceFocus(this);
  setProperty("inspectorBeforeAgent", paleo::mainwindow_internal::inspectorPrecedesAgent(this));
  // 只读工程（另一实例持锁打开）回起始页不得重置只读态——现取 store 真源，
  // 否则编辑工具条重新点亮、进入最终无法保存的编辑会话。
  setProjectReadOnly(m_impl->m_projectStore && m_impl->m_projectStore->isReadOnly());
  m_impl->m_currentPage = QStringLiteral("startup");
  if (m_impl->m_leftDock) m_impl->m_leftDock->setProgrammaticVisible(false);
  if (m_impl->m_rightDock) m_impl->m_rightDock->setProgrammaticVisible(false);
  if (m_impl->m_inspectorDock) m_impl->m_inspectorDock->setProgrammaticVisible(false);
  if (m_impl->m_dataListDock)
    m_impl->m_dataListDock->setProgrammaticVisible(false);
  if (m_impl->m_centerStack)
    m_impl->m_centerStack->setCurrentIndex(0);
  if (m_impl->m_workbenchShell) {
    m_impl->m_workbenchShell->setStartupMode(true);
    syncWorkbenchShellState();
  }
}

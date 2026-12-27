// 层：视图
// paleomainwindow_commands — UI 重设计 U1 的命令宿主域：统一 CommandDispatcher 的
// 创建与宿主上下文，以及工程级命令（文件菜单 / 快速访问 / 起始页 / 布局右键菜单 /
// Ctrl+1..N）的处理器。Ribbon 面板命令在 ribbonpanels.cpp 建动作的同一处绑定。
// 原先文件菜单经 findChild<QPushButton>()->click() 转调起始页/数据页按钮，现在
// 两个入口调同一条命令（处理器即原按钮的实现）。
#include "paleomainwindow.h"

#include "commandactionbinder.h"
#include "host/paleoshellhostadapter.h"
#include "ui/chrome/workbenchactivitybar.h"
#include "ui/chrome/workbenchcontexttoolbar.h"
#include "ui/chrome/workbenchinspector.h"
#include "ui/chrome/workbenchshell.h"
#include "ui/chrome/workbenchsidebar.h"
#include "ui/chrome/workbenchtitlebar.h"
#include "ui/docking/shellwidgetregistry.h"
#include "ui/edittools/editingtoolbar.h"
#include "ui/workspace/viewoutlinehost.h"
#include "ui/workspace/workspacecontextbar.h"
#include "ui/workspace/workspaceinspectorpanel.h"
#include "uienv_internal.h"
#include "dialogs/projectmapsettingsdialog.h"
#include "datapreview/datapreviewtabs.h"
#include "pages/pageshared.h"
#include "paleotheme.h"
#include "subintervalselectorbar.h"
#include "../workflow/commanddispatcher.h"
#include "../workflow/documentsession.h"
#include "../workflow/projectsetup.h"
#include "../workflow/workspace/workspacesessionservice.h"
#include "../linkage/selectioncontext.h"
#include "../qgis/qgiscanvascontroller.h"
#include "../qgis/qgisprojectservice.h"
#include "../qgis/onlinebasemap.h"

#include <QCoreApplication>
#include <QDockWidget>
#include <QFileDialog>
#include <QFileInfo>
#include <QMenu>
#include <QPointer>
#include <QScrollArea>
#include <QStackedLayout>
#include <QStackedWidget>
#include <QStatusBar>
#include <QTabWidget>
#include <QToolButton>

using paleo::command::CommandContext;
using paleo::command::CommandDispatcher;
using paleo::command::CommandState;
using paleo::ui_detail::isOffscreen;

CommandDispatcher *PaleoMainWindow::commandDispatcher()
{
  if (m_commands)
    return m_commands;
  m_commands = new CommandDispatcher(this);
  m_commands->setObjectName(QStringLiteral("paleoCommandDispatcher"));
  // 宿主上下文：Agent 不可伪造——callerScope 之外的字段只从这里来。
  m_commands->setContextProvider([this] {
    CommandContext ctx;
    ctx.documentId = m_documentSession ? m_documentSession->documentId() : QString();
    ctx.activeViewId = m_currentPage;
    ctx.horizon = m_selection ? m_selection->activeHorizon() : QString();
    ctx.callerScope = QStringLiteral("ui");
    return ctx;
  });
  m_commandBinder = new CommandActionBinder(m_commands, this);
  bindProjectCommands();
  return m_commands;
}

CommandActionBinder *PaleoMainWindow::commandBinder()
{
  commandDispatcher();
  return m_commandBinder;
}

void PaleoMainWindow::bindCommand(const QString &commandId, std::function<void(const QVariantMap &)> handler,
                                  std::function<QString()> disabledReason)
{
  CommandDispatcher::StateProvider state;
  if (disabledReason)
    state = [disabledReason](const CommandContext &) {
      CommandState st;
      st.reason = disabledReason();
      st.enabled = st.reason.isEmpty();
      return st;
    };
  commandDispatcher()->bind(
      commandId, [handler](const CommandContext &, const QVariantMap &params) { handler(params); }, state);
}

// 处理器型动作：处理器在分派器里，状态跟随动作本身（禁用 + tooltip 原因）——
// Ctrl+K / Agent 看到的可用性与 ribbon 按钮一致，不会把禁用的列成可用。
QAction *PaleoMainWindow::bindActionCommand(QAction *action, const QString &commandId,
                                            std::function<void(const QVariantMap &)> handler)
{
  bindCommand(commandId, std::move(handler), [a = QPointer<QAction>(action)]() -> QString {
    return !a || a->isEnabled() ? QString() : (a->toolTip().isEmpty() ? a->text() : a->toolTip());
  });
  return routeCommand(action, commandId);
}

QAction *PaleoMainWindow::routeCommand(QAction *action, const QString &commandId, const QVariantMap &params)
{
  return commandBinder()->route(action, commandId, params);
}

bool PaleoMainWindow::triggerCommand(const QString &commandId, const QVariantMap &params)
{
  CommandDispatcher *d = commandDispatcher();
  return d->trigger(commandId, d->currentContext(), params);
}

void PaleoMainWindow::promptOpenProject()
{
  if (isOffscreen() || !m_projectSvc)
    return;
  const QString p = QFileDialog::getOpenFileName(this, tr("打开工程"), QString(),
                                                 tr("Paleo 工程 (*.paleo);;QGIS 工程 (*.qgz *.qgs)"));
  if (p.isEmpty())
    return;
  // openPath checks unsaved changes once before starting the switch.
  openPath(p);
}

// PROJECT_FILE_DESIGN：从工区文件夹新建——选目录后
//   已有 project.paleo → 直接打开（幂等，不重建）；
//   已有 *.qgz → 打开收养（openProject 自动写 project.paleo）；
//   否则     → 在目录内建 <目录名>.qgz + project.paleo，再跑工区导入。
void PaleoMainWindow::promptNewProjectFromFolder()
{
  if (isOffscreen() || !m_projectSvc)
    return;
  const QString dir = QFileDialog::getExistingDirectory(this, tr("从工区文件夹新建工程"));
  if (dir.isEmpty())
    return;
  if (ProjectSetupWorkflow::containsProject(dir))
    openPath(dir); // 脏状态检查在 openPath 内（#282）
  else
    runNewProject(dir);
}

void PaleoMainWindow::applyOnlineBasemapPreset(const QString &presetId)
{
  for (auto *preview : findChildren<DataPreviewTabs *>())
    if (preview->applyBasemapToCurrentMap(presetId))
      return;
  if (!m_projectSvc || m_projectSvc->isOpening() || m_projectSvc->projectPath().isEmpty())
    return;
  QString error;
  auto *layer = paleo::onlinebasemap::addPresetToProject(m_projectSvc->project(), presetId, &error);
  if (!layer)
  {
    PaleoNotify::warning(this, tr("在线底图未加载"), error);
    return;
  }
  statusBar()->showMessage(tr("在线底图已加入图层树，正在按当前视图范围加载"), 5000);
  if (m_canvasCtl)
  {
    QPointer<PaleoMainWindow> guard(this);
    paleo::onlinebasemap::watchFailures(m_canvasCtl->canvas(), layer, 15000, [guard](const QString &message) {
      if (guard)
        guard->statusBar()->showMessage(message, 10000);
    });
  }
}

void PaleoMainWindow::bindProjectCommands()
{
  // 工程打开途中起始页三钮被置灰（paleomainwindow_status.cpp）；文件菜单入口同一状态。
  const auto notOpening = [this]() -> QString {
    return m_projectSvc && m_projectSvc->isOpening() ? tr("工程正在打开，请稍候") : QString();
  };
  const auto needProject = [this]() -> QString {
    if (!m_projectSvc || m_projectSvc->projectPath().isEmpty())
      return tr("请先打开工程");
    return m_projectSvc->isOpening() ? tr("工程正在打开，请稍候") : QString();
  };
  bindCommand(QStringLiteral("project.new"), [this](const QVariantMap &) {
    if (!isOffscreen() && m_projectSvc)
      runNewProject();
  }, notOpening);
  bindCommand(QStringLiteral("project.open"), [this](const QVariantMap &) { promptOpenProject(); }, notOpening);
  bindCommand(QStringLiteral("project.newFromFolder"),
              [this](const QVariantMap &) { promptNewProjectFromFolder(); }, notOpening);
  bindCommand(QStringLiteral("project.sources"), [this](const QVariantMap &) { runNewProject({}, true); },
              [this, needProject]() -> QString {
                const QString why = needProject();
                return why.isEmpty() && isProjectReadOnly() ? tr("工程处于只读模式") : why;
              });
  bindCommand(QStringLiteral("project.mapSettings"), [this](const QVariantMap &) {
    if (!m_projectSvc || m_projectSvc->projectPath().isEmpty())
      return;
    auto *dialog = new ProjectMapSettingsDialog(m_projectSvc->mapConfiguration(), this);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    const auto session = m_projectSvc->sessionId();
    connect(dialog, &ProjectMapSettingsDialog::saveRequested, this, [this, dialog, session] {
      QString error;
      if (session != m_projectSvc->sessionId())
        error = tr("工程已切换，请重新打开设置");
      else if (m_projectSvc->updateMapConfiguration(dialog->configuration(), &error))
      {
        dialog->accept();
        statusBar()->showMessage(tr("工程坐标与底图设置已保存"), 5000);
        return;
      }
      dialog->showError(error);
    });
    dialog->open();
  }, needProject);
  bindCommand(QStringLiteral("project.basemap.online"), [this](const QVariantMap &p) {
    applyOnlineBasemapPreset(p.value(QStringLiteral("presetId")).toString());
  });
  bindCommand(QStringLiteral("project.home"), [this](const QVariantMap &) { showStartup(); });
  bindCommand(QStringLiteral("app.quit"), [this](const QVariantMap &) { close(); });

  for (const QString &page : paleo::pagesinternal::kRibbonIds)
    bindCommand(QStringLiteral("view.stage.") + page, [this, page](const QVariantMap &) {
      if (m_workbenchShell) {
        const QString hostPage =
            page == QLatin1String("seismic") ? QStringLiteral("compose") : page;
        showPage(hostPage);
        m_workbenchShell->selectModule(page);
      }
    });

  // 布局右键菜单 / 「布局」按钮菜单（showPanelMenu 每次现建动作，按 commandId 路由）。
  bindCommand(QStringLiteral("view.errorHistory"), [this](const QVariantMap &) { showErrorHistory(); },
              [this]() -> QString { return m_errorHistoryPanelDock ? QString() : tr("错误历史面板未就绪"); });
  bindCommand(QStringLiteral("view.theme.dark"), [this](const QVariantMap &p) {
    setDarkThemeEnabled(CommandActionBinder::targetChecked(p, PaleoTheme::currentTheme() == PaleoTheme::Theme::Dark));
  });
  bindCommand(QStringLiteral("view.density.compact"), [this](const QVariantMap &p) {
    setCompactDensityEnabled(
        CommandActionBinder::targetChecked(p, PaleoTheme::currentDensity() == PaleoTheme::Density::Compact));
  });
}

// Ctrl+K：命令过滤器数据面（CommandRegistry 中带 Locator 入口的命令 + 当前状态/禁用原因）。
// 过滤器本体在 src/qgis/commandlocatorfilter（QGIS 封装层），由 attachShellSurfaces 注册。
QVector<CommandLocatorEntry> PaleoMainWindow::commandLocatorEntries()
{
  QVector<CommandLocatorEntry> out;
  CommandDispatcher *d = commandDispatcher();
  const CommandContext ctx = d->currentContext();
  for (const paleo::command::CommandSpec &spec :
       paleo::command::CommandRegistry::forSurface(paleo::command::SurfaceLocator))
  {
    CommandLocatorEntry e;
    e.commandId = spec.commandId;
    e.title = QCoreApplication::translate("PaleoCommands", spec.title);
    e.aliases = paleo::command::commandTitleAliases(spec);
    e.tooltip = QCoreApplication::translate("PaleoCommands", spec.tooltip);
    e.group = spec.ribbonGroup;
    const CommandState st = d->state(spec.commandId, ctx);
    e.enabled = st.enabled;
    e.reason = st.reason;
    out << e;
  }
  return out;
}

void PaleoMainWindow::triggerCommandFromLocator(const QString &commandId)
{
  CommandDispatcher *d = commandDispatcher();
  QString reason;
  if (!d->trigger(commandId, d->currentContext(), {}, &reason))
    statusBar()->showMessage(tr("命令不可用：%1").arg(reason), 6000);
}

namespace {

paleo::chrome::WorkbenchCommandBridge makeWorkbenchBridge(PaleoMainWindow *win)
{
  paleo::chrome::WorkbenchCommandBridge bridge;
  bridge.trigger = [win](const QString &id, const QVariantMap &params) {
    QString reason;
    CommandDispatcher *d = win->commandDispatcher();
    const bool ok = d->trigger(id, d->currentContext(), params, &reason);
    if (!ok && !reason.isEmpty() && win->statusBar())
      win->statusBar()->showMessage(reason, 4000);
    return ok;
  };
  bridge.queryState = [win](const QString &id) {
    CommandDispatcher *d = win->commandDispatcher();
    return d->state(id, d->currentContext());
  };
  bridge.isCommandVisible = [win](const QString &id) {
    if (auto *adapter = win->findChild<paleo::host::PaleoShellHostAdapter *>(
            QStringLiteral("paleoShellHostAdapter"), Qt::FindDirectChildrenOnly)) {
      if (const auto ov = adapter->explicitCommandVisibility(id); ov.has_value())
        return *ov;
    }
    const auto cp = paleo::command::CommandPlacementRegistry::placement(id);
    return cp.isValid() ? cp.initiallyVisible : true;
  };
  bridge.submenuFor = [win](const QString &id) -> QMenu * {
    if (id == QLatin1String("edit.capture.shape")) {
      if (auto *editTb = win->findChild<PaleoEditingToolbar *>(QStringLiteral("editingToolbar")))
        return editTb->shapeMenu();
    }
    return nullptr;
  };
  return bridge;
}

} // namespace

void PaleoMainWindow::installWorkbenchShellChrome()
{
  if (m_workbenchShell)
    return;
  setStyleSheet(QString());
  setContentsMargins(0, 0, 0, 0);

  m_workbenchShell = new paleo::chrome::WorkbenchShell(this, this);
  const auto docks = findChildren<QDockWidget *>(QString(), Qt::FindDirectChildrenOnly);
  for (QDockWidget *dock : docks) {
    if (auto *pd = qobject_cast<PaleoDockWidget *>(dock))
      pd->setProgrammaticVisible(false);
    else
      dock->hide();
  }

  if (m_workspaceContextBar)
    m_workspaceContextBar->setSuppressedByShell(true);
  if (m_centerStack)
    m_workbenchShell->setCenterWidget(m_centerStack);
  auto detachFromDock = [](QWidget *w) {
    if (!w) return;
    QWidget *p = w->parentWidget();
    while (p) {
      if (p->objectName() == QLatin1String("dockScrollHost")) {
        if (auto *sa = qobject_cast<QScrollArea *>(p)) {
          sa->takeWidget();
          return;
        }
      }
      if (auto *d = qobject_cast<QDockWidget *>(p)) {
        d->setWidget(nullptr);
        return;
      }
      p = p->parentWidget();
    }
  };
  if (m_dataListHost) {
    detachFromDock(m_dataListHost);
    m_workbenchShell->sidebar()->setDataListWidget(m_dataListHost);
  }
  if (m_viewOutlineHost) {
    detachFromDock(m_viewOutlineHost);
    m_workbenchShell->sidebar()->setOutlineWidget(m_viewOutlineHost);
  }
  if (m_inspectorPanel) {
    detachFromDock(m_inspectorPanel);
    m_workbenchShell->inspector()->setPropertiesWidget(m_inspectorPanel);
  }
  if (auto *rightHost = paleo::docking::ShellWidgetRegistry::findIn<QWidget>(
          this, QStringLiteral("rightPanelHost"))) {
    detachFromDock(rightHost);
    if (auto *ctxTabs = rightHost->findChild<QTabWidget *>(QStringLiteral("workspaceContextTabs"));
        ctxTabs && ctxTabs->count() <= 1) {
      if (ctxTabs->tabBar())
        ctxTabs->tabBar()->hide();
      ctxTabs->setDocumentMode(true);
    }
    m_workbenchShell->inspector()->setTaskParamsWidget(rightHost);
  }
  if (auto *agentHost = paleo::docking::ShellWidgetRegistry::findIn<QWidget>(
          this, QStringLiteral("aiAgentPanelHost"))) {
    detachFromDock(agentHost);
    m_workbenchShell->inspector()->setEvidenceWidget(agentHost);
  }
  if (auto *bottomTabs = paleo::docking::ShellWidgetRegistry::findIn<QWidget>(
          this, QStringLiteral("bottomTabs"))) {
    detachFromDock(bottomTabs);
    m_workbenchShell->setBottomWidget(bottomTabs);
  }
  if (m_subIntervalSelectorBar) {
    m_subIntervalSelectorBar->setAllowWrap(false);
    m_workbenchShell->contextToolbar()->setStratigraphicWidget(m_subIntervalSelectorBar);
  }

  if (QStatusBar *sb = statusBar()) {
    sb->setMinimumHeight(PaleoTheme::tokens().spacingLg);
    sb->setContentsMargins(0, 0, 0, 0);
    if (QLayout *sbl = sb->layout())
      sbl->setContentsMargins(0, 0, PaleoTheme::tokens().spacingXs, 0);
    PaleoTheme::styleSurfaceContainer(sb, PaleoTheme::SurfaceRole::SurfaceAlt, true);
  }
  {
    QList<QPair<QString, QString>> presets;
    for (const auto &p : paleo::workspace::WorkspaceSessionService::builtinPresets())
      presets.append({p.id, p.name});
    m_workbenchShell->titleBar()->setLayoutPresets(presets);
  }
  setCentralWidget(m_workbenchShell);
  m_workbenchShell->attachWindowFrame();

  if (m_widgetRegistry) {
    m_widgetRegistry->registerWidget(QStringLiteral("workbenchShell"), m_workbenchShell);
    m_widgetRegistry->registerWidget(QStringLiteral("workbenchTitleBar"), m_workbenchShell->titleBar());
    m_widgetRegistry->registerWidget(QStringLiteral("workbenchActivityBar"), m_workbenchShell->activityBar());
    m_widgetRegistry->registerWidget(QStringLiteral("workbenchContextToolbar"), m_workbenchShell->contextToolbar());
    m_widgetRegistry->registerWidget(QStringLiteral("workbenchSidebar"), m_workbenchShell->sidebar());
    m_widgetRegistry->registerWidget(QStringLiteral("workbenchInspector"), m_workbenchShell->inspector());
  }

  connect(m_workbenchShell, &paleo::chrome::WorkbenchShell::moduleSelected, this,
          [this](const QString &mod) {
            const QString hostPage =
                mod == QLatin1String("seismic") ? QStringLiteral("compose") : mod;
            showPage(hostPage);
            m_workbenchShell->selectModule(mod);
          });
  connect(m_workbenchShell, &paleo::chrome::WorkbenchShell::tasksCenterRequested, this,
          [this] { openTaskCenter(); });
  connect(m_workbenchShell, &paleo::chrome::WorkbenchShell::taskRouteRequested, this,
          [this](const QString &cmdId, const QString &) {
            QString targetPage;
            if (cmdId.startsWith(QLatin1String("predict.")))
              targetPage = QStringLiteral("predict");
            else if (cmdId.startsWith(QLatin1String("constraint.")) ||
                     cmdId.startsWith(QLatin1String("singlefactor.")))
              targetPage = QStringLiteral("constraint");
            else if (cmdId.startsWith(QLatin1String("compose.")))
              targetPage = QStringLiteral("compose");
            else if (cmdId.startsWith(QLatin1String("validate.")))
              targetPage = QStringLiteral("validate");
            if (targetPage.isEmpty())
              return;
            const int idx = paleo::pagesinternal::kPageIds.indexOf(targetPage);
            if (idx < 0)
              return;
            if (auto *host = paleo::docking::ShellWidgetRegistry::findIn<QWidget>(
                    this, QStringLiteral("rightPanelHost"))) {
              host->show();
              if (auto *ctxTabs = findChild<QTabWidget *>(QStringLiteral("workspaceContextTabs")))
                ctxTabs->setCurrentIndex(0);
              if (auto *stack = qobject_cast<QStackedLayout *>(host->layout());
                  stack && idx < stack->count()) {
                stack->setCurrentIndex(idx);
                if (auto *tabs = qobject_cast<QTabWidget *>(stack->widget(idx)))
                  tabs->setCurrentIndex(0);
              }
            }
          });
  connect(m_workbenchShell->titleBar(), &paleo::chrome::WorkbenchTitleBar::layoutPresetRequested,
          this, [this](const QString &presetId) { openCompositePreset(presetId); });
  connect(m_workbenchShell->titleBar(), &paleo::chrome::WorkbenchTitleBar::saveLayoutRequested,
          this, [this] { saveWindowState(); });
  connect(m_workbenchShell->titleBar(), &paleo::chrome::WorkbenchTitleBar::restoreLayoutRequested,
          this, [this] { restoreWindowState(); });
  connect(m_workbenchShell->titleBar(), &paleo::chrome::WorkbenchTitleBar::themeToggleRequested,
          this, [this] {
            setDarkThemeEnabled(PaleoTheme::currentTheme() != PaleoTheme::Theme::Dark);
          });
  connect(m_workbenchShell->titleBar(), &paleo::chrome::WorkbenchTitleBar::searchRequested,
          this, [this] { m_workbenchShell->titleBar()->setSearchFocus(); });
  connect(m_workbenchShell->contextToolbar(), &paleo::chrome::WorkbenchContextToolbar::editModeToggleRequested,
          this, [this] {
            const bool next = !m_workbenchShell->contextToolbar()->isEditing();
            m_workbenchShell->contextToolbar()->setEditState(next, m_isProjectReadOnly);
          });
  connect(m_workbenchShell->contextToolbar(), &paleo::chrome::WorkbenchContextToolbar::linkageChannelSelected,
          this, [this](paleo::workspace::LinkageChannel ch) {
            if (m_workspaceContextBar)
              m_workspaceContextBar->selectLinkageChannel(ch);
          });

  refreshWorkbenchShellCommands();
  syncWorkbenchShellState();
}

void PaleoMainWindow::syncWorkbenchShellState()
{
  if (!m_workbenchShell)
    return;
  QString name;
  if (m_projectSvc && !m_projectSvc->projectPath().isEmpty())
    name = QFileInfo(m_projectSvc->projectPath()).completeBaseName();
  m_workbenchShell->titleBar()->setProjectTitle(name, isWindowModified(), m_isProjectReadOnly);
  const bool editing = m_workbenchShell->contextToolbar()->isEditing();
  m_workbenchShell->contextToolbar()->setEditState(editing, m_isProjectReadOnly);
  m_workbenchShell->setStartupMode(m_currentPage == QLatin1String("startup") || m_currentPage.isEmpty());
}

void PaleoMainWindow::refreshWorkbenchShellCommands()
{
  if (!m_workbenchShell)
    return;
  if (auto *basemap = findChild<QMenu *>(QStringLiteral("onlineBasemapPresetsMenu")))
    m_workbenchShell->titleBar()->setOnlineBasemapMenu(basemap);
  if (auto *helpMenu = findChild<QMenu *>(QStringLiteral("helpMenu")))
    m_workbenchShell->activityBar()->setHelpMenu(helpMenu);
  if (auto *locator = findChild<QWidget *>(QStringLiteral("paleoLocator")))
    m_workbenchShell->titleBar()->embedLocatorWidget(locator);
  if (auto *editTb = findChild<PaleoEditingToolbar *>(QStringLiteral("editingToolbar"));
      editTb && !editTb->property("paleo.wbWired").toBool()) {
    editTb->setProperty("paleo.wbWired", true);
    connect(editTb, &PaleoEditingToolbar::editingStarted, this, [this](const QString &) {
      if (m_workbenchShell)
        m_workbenchShell->contextToolbar()->setEditState(true, m_isProjectReadOnly);
    });
    connect(editTb, &PaleoEditingToolbar::editingStopped, this, [this](const QString &, bool) {
      if (m_workbenchShell)
        m_workbenchShell->contextToolbar()->setEditState(false, m_isProjectReadOnly);
    });
  }
  const auto bridge = makeWorkbenchBridge(this);
  m_workbenchShell->rebuildCommands(bridge);
}

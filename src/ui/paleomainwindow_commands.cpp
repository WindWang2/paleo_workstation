// 层：视图
// paleomainwindow_commands — UI 重设计 U1 的命令宿主域：统一 CommandDispatcher 的
// 创建与宿主上下文，以及工程级命令（文件菜单 / 快速访问 / 起始页 / 布局右键菜单 /
// Ctrl+1..N）的处理器。上下文工具条命令在 chrome/contexttoolbaractions.cpp 建动作的同一处绑定。
// 原先文件菜单经 findChild<QPushButton>()->click() 转调起始页/数据页按钮，现在
// 两个入口调同一条命令（处理器即原按钮的实现）。
#include "paleomainwindow.h"
#include "qgis/onlinebasemap_canvas.h"
#include "paleomainwindow_impl.h"
#include "workspacedockdocuments.h"
#include "workspacedockdocuments_session.h"

#include "commandactionbinder.h"
#include "host/activeviewtracker.h"
#include "host/paleoshellhostadapter.h"
#include "linkage/viewlinkagehub.h"
#include "ui/chrome/workbenchactivitybar.h"
#include "ui/chrome/workbenchcontexttoolbar.h"
#include "ui/chrome/workbenchinspector.h"
#include "ui/chrome/workbenchshell.h"
#include "ui/chrome/workbenchsidebar.h"
#include "ui/chrome/workbenchtitlebar.h"
#include "ui/docking/shellwidgetregistry.h"
#include "ui/edittools/editingtoolbar.h"
#include "ui/paleoicons.h"
#include "ui/workspace/openviewspanel.h"
#include "ui/workspace/workspacelayoutpresets.h"
#include "ui/workspace/viewoutlinehost.h"
#include "ui/layers/layertreepanel.h"
#include "ui/layers/layerpropertiesdialog.h"
#include "ui/shortcuts/shortcutcatalog.h"
#include <QAction>
#include <QEvent>
#include <QHBoxLayout>
#include <QLabel>
#include <QSplitter>
#include <QToolButton>
#include <QVBoxLayout>
#include "ui/workspace/workspaceinspectorpanel.h"
#include "ui/workspace/workspacestatusbar.h"
#include "uienv_internal.h"
#include "dialogs/projectmapsettingsdialog.h"
#include "datapreview/datapreviewtabs.h"
#include "pages/datalist.h"
#include "pages/pageshared.h"
#include "paleotheme.h"
#include "subintervalselectorbar.h"
#include "workspacefocus.h"
#include "../workflow/commanddispatcher.h"
#include "../workflow/documentsession.h"
#include "../workflow/mappingworkbench.h"
#include "../workflow/projectsetup.h"
#include "../workflow/workspace/workspacesessionservice.h"
#include "../linkage/selectioncontext.h"
#include "../qgis/qgiscanvascontroller.h"
#include "../qgis/qgisnativelayerops.h"
#include <memory>
#include "../qgis/qgisprojectservice.h"
#include "../qgis/onlinebasemap.h"

#include <QCoreApplication>
#include <QDebug>
#include <QDockWidget>
#include "paleofiledialog.h"
#include <QFileInfo>
#include <QMenu>
#include <QSettings>
#include <QPointer>
#include <QScrollArea>
#include <QStackedLayout>
#include <QStackedWidget>
#include <QStatusBar>
#include <QTabWidget>
#include <QToolButton>
#include "paleonotify.h"

using paleo::command::CommandContext;
using paleo::command::CommandDispatcher;
using paleo::command::CommandState;
using paleo::ui_detail::isOffscreen;

CommandDispatcher *PaleoMainWindow::commandDispatcher()
{
  if (m_impl->m_commands)
    return m_impl->m_commands;
  m_impl->m_commands = new CommandDispatcher(this);
  m_impl->m_commands->setObjectName(QStringLiteral("paleoCommandDispatcher"));
  // 宿主上下文：Agent 不可伪造——callerScope 之外的字段只从这里来。
  m_impl->m_commands->setContextProvider([this] {
    CommandContext ctx;
    ctx.documentId = m_impl->m_documentSession ? m_impl->m_documentSession->documentId() : QString();
    const auto *tracker =
        (m_impl->m_workbenchShell && m_impl->m_workbenchShell->activeViewTracker())
            ? m_impl->m_workbenchShell->activeViewTracker()
            : findChild<paleo::workspace::ActiveViewTracker *>(
                  QStringLiteral("paleoActiveViewTracker"), Qt::FindDirectChildrenOnly);
    ctx.activeViewId = paleo::workspace::commandContextActiveViewId(tracker, m_impl->m_currentPage);
    ctx.horizon = m_impl->m_selection ? m_impl->m_selection->activeHorizon() : QString();
    ctx.callerScope = QStringLiteral("ui");
    return ctx;
  });
  m_impl->m_commandBinder = new CommandActionBinder(m_impl->m_commands, this);
  bindProjectCommands();
  return m_impl->m_commands;
}

paleo::workspace::ActiveViewTracker *PaleoMainWindow::activeViewTracker()
{
  if (m_impl->m_workbenchShell && m_impl->m_workbenchShell->activeViewTracker())
    return m_impl->m_workbenchShell->activeViewTracker();
  if (auto *existing = findChild<paleo::workspace::ActiveViewTracker *>(
          QStringLiteral("paleoActiveViewTracker"), Qt::FindDirectChildrenOnly)) {
    return existing;
  }
  auto *tracker = new paleo::workspace::ActiveViewTracker(this);
  tracker->setObjectName(QStringLiteral("paleoActiveViewTracker"));
  return tracker;
}

CommandActionBinder *PaleoMainWindow::commandBinder()
{
  commandDispatcher();
  return m_impl->m_commandBinder;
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
  QString error;
  commandDispatcher()->bind(
      commandId, [handler](const CommandContext &, const QVariantMap &params) { handler(params); }, state,
      &error);
  if (!error.isEmpty())
    qWarning().noquote() << "PaleoMainWindow::bindCommand:" << commandId << error;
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
  if (isOffscreen() || !m_impl->m_projectSvc)
    return;
  const QString p = PaleoFileDialog::getOpenFileName(this, tr("打开工程"), QString(),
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
  if (isOffscreen() || !m_impl->m_projectSvc)
    return;
  const QString dir = PaleoFileDialog::getExistingDirectory(this, tr("从工区文件夹新建工程"));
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
  if (!m_impl->m_projectSvc || m_impl->m_projectSvc->isOpening() || m_impl->m_projectSvc->projectPath().isEmpty())
    return;
  QString error;
  auto *layer = paleo::onlinebasemap::addPresetToProject(m_impl->m_projectSvc->project(), presetId, &error);
  if (!layer)
  {
    PaleoNotify::warning(this, tr("在线底图未加载"), error);
    return;
  }
  paleo::ui::PaleoNotify::statusHint(this, tr("在线底图已加入图层树，正在按当前视图范围加载"), 5000);
  if (m_impl->m_canvasCtl)
  {
    QPointer<PaleoMainWindow> guard(this);
    paleo::onlinebasemap::watchFailures(m_impl->m_canvasCtl->canvas(), layer, 15000, [guard](const QString &message) {
      if (guard)
        paleo::ui::PaleoNotify::statusHint(guard, message, 10000);
    });
  }
}

void PaleoMainWindow::bindProjectCommands()
{
  // 工程打开途中起始页三钮被置灰（paleomainwindow_status.cpp）；文件菜单入口同一状态。
  const auto notOpening = [this]() -> QString {
    return m_impl->m_projectSvc && m_impl->m_projectSvc->isOpening() ? tr("工程正在打开，请稍候") : QString();
  };
  const auto needProject = [this]() -> QString {
    if (!m_impl->m_projectSvc || m_impl->m_projectSvc->projectPath().isEmpty())
      return tr("请先打开工程");
    return m_impl->m_projectSvc->isOpening() ? tr("工程正在打开，请稍候") : QString();
  };
  bindCommand(QStringLiteral("project.new"), [this](const QVariantMap &) {
    if (!isOffscreen() && m_impl->m_projectSvc)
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
  const auto needWritable = [this, needProject]() -> QString {
    const QString why = needProject();
    return why.isEmpty() && isProjectReadOnly() ? tr("工程处于只读模式") : why;
  };
  bindCommand(QStringLiteral("compose.editPaleomap"),
              [this](const QVariantMap &p) {
                (void)openPaleogeographicMapForEditing(p.value(QStringLiteral("assetId")).toString());
              },
              needWritable);
  bindCommand(QStringLiteral("compose.overlayLayer"),
              [this](const QVariantMap &) { openReferenceOverlayDialog(); },
              needProject);
  bindCommand(QStringLiteral("compose.splitMap2D"),
              [this](const QVariantMap &p) {
                openSplitMap2DView(p.value(QStringLiteral("title")).toString());
              },
              needProject);
  bindCommand(QStringLiteral("compose.splitReferenceView"),
              [this](const QVariantMap &) { openReferenceSplitPicker(); },
              needProject);
  bindCommand(QStringLiteral("project.mapSettings"), [this](const QVariantMap &) {
    if (!m_impl->m_projectSvc || m_impl->m_projectSvc->projectPath().isEmpty())
      return;
    auto *dialog = new ProjectMapSettingsDialog(m_impl->m_projectSvc->mapConfiguration(), this);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    const auto session = m_impl->m_projectSvc->sessionId();
    connect(dialog, &ProjectMapSettingsDialog::saveRequested, this, [this, dialog, session] {
      QString error;
      if (session != m_impl->m_projectSvc->sessionId())
        error = tr("工程已切换，请重新打开设置");
      else if (m_impl->m_projectSvc->updateMapConfiguration(dialog->configuration(), &error))
      {
        dialog->accept();
        paleo::ui::PaleoNotify::statusHint(this, tr("工程坐标与底图设置已保存"), 5000);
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
    bindCommand(QStringLiteral("view.stage.") + page,
                [this, page](const QVariantMap &) { switchWorkbenchModuleContext(page); });

  // 布局右键菜单 / 「布局」按钮菜单（showPanelMenu 每次现建动作，按 commandId 路由）。
  bindCommand(QStringLiteral("view.errorHistory"), [this](const QVariantMap &) { showErrorHistory(); },
              [this]() -> QString {
      const bool ready = m_impl->m_errorHistoryPanel ||
          findChild<QWidget *>(QStringLiteral("errorHistoryPanel")) != nullptr;
      return ready ? QString() : tr("错误历史面板未就绪");
    });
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
    paleo::ui::PaleoNotify::statusHint(this, tr("命令不可用：%1").arg(reason), 6000);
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
      paleo::ui::PaleoNotify::statusHint(win, reason, 4000);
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

namespace {

class CornerButtonAnchor final : public QObject {
public:
  CornerButtonAnchor(QWidget *host, QWidget *btn, int margin)
      : QObject(btn), m_host(host), m_btn(btn), m_margin(margin) {
    if (m_host)
      m_host->installEventFilter(this);
    reposition();
  }
  void reposition() {
    if (!m_host || !m_btn)
      return;
    m_btn->adjustSize();
    const int x = qMax(m_margin, m_host->width() - m_btn->width() - m_margin);
    m_btn->move(x, m_margin);
    m_btn->raise();
  }

protected:
  bool eventFilter(QObject *watched, QEvent *event) override {
    if (watched == m_host && event &&
        (event->type() == QEvent::Resize || event->type() == QEvent::Show)) {
      reposition();
    }
    return QObject::eventFilter(watched, event);
  }

private:
  QPointer<QWidget> m_host;
  QPointer<QWidget> m_btn;
  int m_margin = 8;
};

void styleMapCornerPill(QToolButton *btn) {
  if (!btn)
    return;
  btn->setFont(PaleoTheme::bodyFont(PaleoTheme::tokens().labelPt));
  btn->setIconSize(QSize(14, 14));
  PaleoTheme::styleCompactBorderedButton(btn, false, false);
}

void installMainMapLayerDrawer(QWidget *canvasPane, QWidget *canvas,
                               LayerTreePanel *layerPanel,
                               LayerPropertiesDialog *layerProps,
                               const std::function<void()> &onDrawSection) {
  if (!canvasPane || !layerPanel || canvasPane->findChild<QWidget *>(QStringLiteral("mainMapLayerDrawer")))
    return;
  auto *lay = qobject_cast<QVBoxLayout *>(canvasPane->layout());
  if (!lay)
    return;
  QLayoutItem *existing = lay->takeAt(0);
  QWidget *mapContent = existing ? existing->widget() : nullptr;
  delete existing;

  const auto &t = PaleoTheme::tokens();
  auto *splitter = new QSplitter(Qt::Horizontal, canvasPane);
  splitter->setObjectName(QStringLiteral("mainMapLayerSplitter"));
  splitter->setChildrenCollapsible(false);
  splitter->setHandleWidth(t.spacingXs);

  auto *drawer = new QWidget(splitter);
  drawer->setObjectName(QStringLiteral("mainMapLayerDrawer"));
  drawer->setMinimumWidth(200);
  drawer->setMaximumWidth(360);
  PaleoTheme::styleSurfaceContainer(drawer, PaleoTheme::SurfaceRole::Surface);
  auto *dl = new QVBoxLayout(drawer);
  dl->setContentsMargins(0, 0, 0, 0);
  dl->setSpacing(0);

  auto *hdr = new QWidget(drawer);
  hdr->setObjectName(QStringLiteral("mainMapLayerDrawerHeader"));
  hdr->setFixedHeight(28);
  PaleoTheme::styleSurfaceContainer(hdr, PaleoTheme::SurfaceRole::Surface);
  auto *hl = new QHBoxLayout(hdr);
  hl->setContentsMargins(t.spacingSm, 0, t.spacingXs, 0);
  hl->setSpacing(t.spacingXs);
  auto *title = new QLabel(PaleoMainWindow::tr("图层"), hdr);
  QFont titleFont = PaleoTheme::bodyFont(t.titlePt);
  titleFont.setWeight(QFont::DemiBold);
  title->setFont(titleFont);
  hl->addWidget(title, 1);
  auto *drawerStyleBtn = new QToolButton(hdr);
  drawerStyleBtn->setObjectName(QStringLiteral("mainMapDrawerStyleBtn"));
  drawerStyleBtn->setAutoRaise(true);
  drawerStyleBtn->setText(PaleoMainWindow::tr("样式"));
  drawerStyleBtn->setToolTip(PaleoMainWindow::tr("展开或收起实时图层样式面板 (F7)"));
  hl->addWidget(drawerStyleBtn);
  auto *collapseBtn = new QToolButton(hdr);
  collapseBtn->setObjectName(QStringLiteral("mainMapLayersCollapseBtn"));
  collapseBtn->setAutoRaise(true);
  collapseBtn->setText(PaleoMainWindow::tr("收起"));
  collapseBtn->setToolTip(PaleoMainWindow::tr("折叠主地图的图层列表"));
  hl->addWidget(collapseBtn);
  dl->addWidget(hdr);

  layerPanel->setParent(drawer);
  dl->addWidget(layerPanel, 1);
  layerPanel->show();
  drawer->setVisible(false);

  auto *msgBar = QgisNativeLayerOps::attachCanvasMessageBar(
      canvas, QStringLiteral("mainMapMessageBar"));
  if (layerProps && msgBar)
    layerProps->setMessageBar(msgBar);

  auto *styleDrawer = new QWidget(splitter);
  styleDrawer->setObjectName(QStringLiteral("mainMapStyleDrawer"));
  styleDrawer->setMinimumWidth(260);
  styleDrawer->setMaximumWidth(420);
  PaleoTheme::styleSurfaceContainer(styleDrawer, PaleoTheme::SurfaceRole::Surface);
  auto *sl = new QVBoxLayout(styleDrawer);
  sl->setContentsMargins(0, 0, 0, 0);
  sl->setSpacing(0);
  auto closeStyleFn = std::make_shared<std::function<void()>>();
  auto *liveStyling = QgisNativeLayerOps::createLiveLayerStylingWidget(
      styleDrawer, canvas, layerPanel->treeViewWidget(), msgBar,
      QStringLiteral("mainMapLiveStylingWidget"), true,
      [layerProps](const QString &layerId) {
        if (layerProps)
          layerProps->openLayerProperties(layerId);
      },
      [closeStyleFn] {
        if (closeStyleFn && *closeStyleFn)
          (*closeStyleFn)();
      });
  sl->addWidget(liveStyling, 1);
  styleDrawer->setVisible(false);

  splitter->addWidget(drawer);
  if (mapContent) {
    mapContent->setParent(splitter);
    splitter->addWidget(mapContent);
  }
  splitter->addWidget(styleDrawer);
  splitter->setStretchFactor(0, 0);
  splitter->setStretchFactor(1, 1);
  splitter->setStretchFactor(2, 0);
  splitter->setSizes({220, 900, 300});
  lay->addWidget(splitter, 1);

  if (canvas) {
    auto *corner = new QWidget(canvas);
    corner->setObjectName(QStringLiteral("mainMapCornerActions"));
    corner->setAttribute(Qt::WA_TranslucentBackground);
    auto *cl = new QHBoxLayout(corner);
    cl->setContentsMargins(0, 0, 0, 0);
    cl->setSpacing(t.spacingXs);

    auto *drawBtn = new QToolButton(corner);
    drawBtn->setObjectName(QStringLiteral("mainMapDrawSectionBtn"));
    drawBtn->setIcon(PaleoIcons::qgisTheme(QStringLiteral("mActionAddPolyline.svg")));
    drawBtn->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    drawBtn->setText(PaleoMainWindow::tr("绘制剖面"));
    drawBtn->setToolTip(PaleoMainWindow::tr("在平面图上绘制地震剖面（左键选点自动吸附井口，右键/双击完成，Esc 取消）"));
    drawBtn->setCheckable(true);
    drawBtn->setAutoRaise(false);
    styleMapCornerPill(drawBtn);
    if (onDrawSection)
      QObject::connect(drawBtn, &QToolButton::clicked, canvas, [onDrawSection] { onDrawSection(); });
    cl->addWidget(drawBtn);

    auto *styleBtn = new QToolButton(corner);
    styleBtn->setObjectName(QStringLiteral("mainMapStyleToggleBtn"));
    styleBtn->setIcon(PaleoIcons::qgisTheme(QStringLiteral("mActionStyleManager.svg")));
    styleBtn->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    styleBtn->setText(PaleoMainWindow::tr("样式"));
    styleBtn->setToolTip(PaleoMainWindow::tr("展开或收起实时图层样式面板 (F7)"));
    styleBtn->setCheckable(true);
    styleBtn->setAutoRaise(false);
    styleMapCornerPill(styleBtn);
    cl->addWidget(styleBtn);

    auto *toggleBtn = new QToolButton(corner);
    toggleBtn->setObjectName(QStringLiteral("mainMapLayersToggleBtn"));
    toggleBtn->setIcon(PaleoIcons::qgisTheme(QStringLiteral("mActionShowAllLayers.svg")));
    toggleBtn->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    toggleBtn->setToolTip(PaleoMainWindow::tr("展开主地图的图层列表"));
    toggleBtn->setAutoRaise(false);
    toggleBtn->setText(PaleoMainWindow::tr("图层"));
    styleMapCornerPill(toggleBtn);
    cl->addWidget(toggleBtn);

    auto *anchor = new CornerButtonAnchor(canvas, corner, t.spacingSm);
    const auto setOpen = [drawer, toggleBtn, anchor](bool open) {
      drawer->setVisible(open);
      toggleBtn->setVisible(!open);
      anchor->reposition();
    };
    const auto setStyleOpen = [styleDrawer, styleBtn, anchor](bool open) {
      styleDrawer->setVisible(open);
      if (styleBtn) {
        QSignalBlocker b(styleBtn);
        styleBtn->setChecked(open);
      }
      anchor->reposition();
    };
    *closeStyleFn = [setStyleOpen] { setStyleOpen(false); };
    QObject::connect(toggleBtn, &QToolButton::clicked, drawer, [setOpen] { setOpen(true); });
    QObject::connect(collapseBtn, &QToolButton::clicked, drawer, [setOpen] { setOpen(false); });
    QObject::connect(styleBtn, &QToolButton::toggled, styleDrawer, setStyleOpen);
    QObject::connect(drawerStyleBtn, &QToolButton::clicked, styleDrawer,
                     [styleDrawer, setStyleOpen] { setStyleOpen(styleDrawer->isHidden()); });
    QObject::connect(layerPanel, &LayerTreePanel::liveStylingRequested,
                     styleDrawer, [setStyleOpen] { setStyleOpen(true); });
    auto *styleAct = new QAction(PaleoMainWindow::tr("实时图层样式面板"), canvasPane);
    styleAct->setObjectName(QStringLiteral("mainMapLiveStylingAction"));
    paleo::shortcuts::bindAction(QStringLiteral("layers.liveStyling"), styleAct);
    QObject::connect(styleAct, &QAction::triggered, styleDrawer,
                     [styleDrawer, setStyleOpen] { setStyleOpen(styleDrawer->isHidden()); });
    canvasPane->addAction(styleAct);
    setOpen(false);
    setStyleOpen(false);
  }
}

} // namespace

namespace {
void wireActiveViewTrackerToShell(PaleoMainWindow *win,
                                  paleo::chrome::WorkbenchShell *shell,
                                  ViewOutlineHost *outlineHost,
                                  WorkspaceInspectorPanel *inspectorPanel,
                                  WorkspaceStatusBarController *statusController)
{
  if (!win || !shell)
    return;
  if (auto *existing = win->findChild<paleo::workspace::ActiveViewTracker *>(
          QStringLiteral("paleoActiveViewTracker"), Qt::FindDirectChildrenOnly)) {
    shell->setActiveViewTracker(existing);
  }
  QObject::connect(
      shell, &paleo::chrome::WorkbenchShell::activeViewChanged, win,
      [win, outline = QPointer<ViewOutlineHost>(outlineHost),
       inspector = QPointer<WorkspaceInspectorPanel>(inspectorPanel),
       status = QPointer<WorkspaceStatusBarController>(statusController)](
          const QString &viewId, paleo::workspace::IPaleoView *view, const QString &) {
        if (!view && viewId.isEmpty()) {
          // 活跃视图被注销、销毁或显式清空：恢复到当前页的既有上下文，
          // 避免大纲、检查器、状态栏与上下文工具栏残留已关闭视图的信息。
          win->syncWorkspaceContextBar();
        } else if (!view) {
          auto *docs = win->workspaceDocuments();
          const bool knownWorkspaceView = docs && (viewId.startsWith(QLatin1String("surface:")) || docs->isDocumentOpen(viewId));
          if (knownWorkspaceView) {
            win->syncWorkspaceContextBar();
          } else {
            // 仅注册 QWidget 的传统面板：没有 IPaleoView 可读，清掉上一个视图留下的外围信息。
            if (outline)
              outline->setActiveView(QString(), QString(), false);
            if (inspector)
              inspector->setActiveViewContext(QString(), QString(), viewId,
                                              paleo::workspace::LinkageChannel::None, 0,
                                              win->isProjectReadOnly());
            if (status)
              status->setActiveView(QString(), viewId, paleo::workspace::LinkageChannel::None);
          }
        } else {
          const QString viewTypeId = view->viewTypeId();
          const QString title = view->title().isEmpty() ? PaleoMainWindow::tr("二维地图") : view->title();
          const QString instId = view->viewInstanceId().isEmpty() ? viewId : view->viewInstanceId();
          const auto ch = view->linkageChannel();
          if (outline)
            outline->setActiveView(viewTypeId, title, false);
          if (inspector) {
            const int peers =
                (win->linkageHub() && ch != paleo::workspace::LinkageChannel::None)
                    ? static_cast<int>(win->linkageHub()->viewsInChannel(ch).size())
                    : 0;
            inspector->setActiveViewContext(
                viewTypeId, title, instId, ch, peers, win->isProjectReadOnly());
          }
          if (status)
            status->setActiveView(viewTypeId, instId, ch);
        }
        win->refreshWorkbenchShellCommands();
      });
}
} // namespace

namespace {
void wireTitleBarLayoutControls(PaleoMainWindow *win,
                                paleo::chrome::WorkbenchTitleBar *tb,
                                std::function<void()> onRestoreDockLayout)
{
  if (!win || !tb) return;
  QList<QPair<QString, QString>> wsPresets;
  for (const auto &p : paleo::workspace::WorkspaceLayoutPresets::builtinPresets())
    wsPresets.append({p.id, p.name});
  tb->setWorkspaceLayoutPresets(wsPresets);
  QList<QPair<QString, QString>> presets;
  for (const auto &p : paleo::workspace::WorkspaceSessionService::builtinPresets())
    presets.append({p.id, p.name});
  tb->setLayoutPresets(presets);
  QObject::connect(tb, &paleo::chrome::WorkbenchTitleBar::workspaceLayoutPresetRequested, win,
                   [win](const QString &id) { win->applyWorkspaceLayoutPreset(id); });
  QObject::connect(tb, &paleo::chrome::WorkbenchTitleBar::layoutPresetRequested, win,
                   [win](const QString &id) { win->openCompositePreset(id); });
  QObject::connect(tb, &paleo::chrome::WorkbenchTitleBar::saveLayoutRequested, win,
                   [win] { win->saveWindowState(); });
  QObject::connect(tb, &paleo::chrome::WorkbenchTitleBar::restoreLayoutRequested, win,
                   [win, cb = std::move(onRestoreDockLayout)] { win->restoreWindowState(); if (cb) cb(); });
  QObject::connect(tb, &paleo::chrome::WorkbenchTitleBar::resetLayoutRequested, win,
                   [win] { win->resetWorkspaceLayout(); });
}
} // namespace

void PaleoMainWindow::installWorkbenchShellChrome()
{
  if (m_impl->m_workbenchShell)
    return;
  setStyleSheet(QString());
  setContentsMargins(0, 0, 0, 0);

  m_impl->m_workbenchShell = new paleo::chrome::WorkbenchShell(this, this);
  wireActiveViewTrackerToShell(this, m_impl->m_workbenchShell, m_impl->m_viewOutlineHost, m_impl->m_inspectorPanel, m_impl->m_statusController);
  const auto docks = findChildren<QDockWidget *>(QString(), Qt::FindDirectChildrenOnly);
  for (QDockWidget *dock : docks) {
    if (auto *pd = qobject_cast<PaleoDockWidget *>(dock))
      pd->setProgrammaticVisible(false);
    else
      dock->hide();
  }

  if (m_impl->m_centerStack)
    m_impl->m_workbenchShell->setCenterWidget(m_impl->m_centerStack);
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
  if (m_impl->m_dataListHost) {
    detachFromDock(m_impl->m_dataListHost);
    m_impl->m_workbenchShell->sidebar()->setDataListWidget(m_impl->m_dataListHost);
  }
  if (m_impl->m_openViewsPanel) {
    detachFromDock(m_impl->m_openViewsPanel);
    m_impl->m_openViewsPanel->setDocuments(m_impl->m_workspaceDocuments);
    m_impl->m_openViewsPanel->setLinkageHub(linkageHub());
    m_impl->m_workbenchShell->inspector()->setViewsWidget(m_impl->m_openViewsPanel);
  }
  if (m_impl->m_viewOutlineHost) {
    detachFromDock(m_impl->m_viewOutlineHost);
    m_impl->m_workbenchShell->inspector()->setOutlineWidget(m_impl->m_viewOutlineHost);
  }
  if (m_impl->m_layerPanel) {
    QWidget *canvasPane = m_impl->m_dockHost ? m_impl->m_dockHost->viewContent(QStringLiteral("surface:compose")) : nullptr;
    if (!canvasPane && m_impl->m_workspaceStack)
      canvasPane = m_impl->m_workspaceStack->findChild<QWidget *>(QStringLiteral("canvasPane"));
    installMainMapLayerDrawer(
        canvasPane, m_impl->m_canvasCtl ? m_impl->m_canvasCtl->canvasWidget() : nullptr,
        m_impl->m_layerPanel, m_impl->m_layerProps,
        [this] {
          if (auto *d = commandDispatcher())
            d->trigger(QStringLiteral("map.drawSeismicSection"), d->currentContext());
        });
  }
  if (m_impl->m_inspectorPanel) {
    detachFromDock(m_impl->m_inspectorPanel);
    m_impl->m_workbenchShell->inspector()->setInspectorProvider(m_impl->m_inspectorPanel);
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
    m_impl->m_workbenchShell->inspector()->setTaskParamsWidget(rightHost);
  }
  if (auto *agentHost = paleo::docking::ShellWidgetRegistry::findIn<QWidget>(
          this, QStringLiteral("aiAgentPanelHost"))) {
    detachFromDock(agentHost);
    m_impl->m_workbenchShell->inspector()->setEvidenceWidget(agentHost);
  }
  if (auto *bottomTabs = paleo::docking::ShellWidgetRegistry::findIn<QWidget>(
          this, QStringLiteral("bottomTabs"))) {
    detachFromDock(bottomTabs);
    m_impl->m_workbenchShell->setBottomWidget(bottomTabs);
  }
  if (m_impl->m_subIntervalSelectorBar) {
    m_impl->m_subIntervalSelectorBar->setAllowWrap(false);
    m_impl->m_workbenchShell->contextToolbar()->setStratigraphicWidget(m_impl->m_subIntervalSelectorBar);
  }
  if (QWidget *controls = workspaceFocusControls(this))
    m_impl->m_workbenchShell->contextToolbar()->setWorkspaceControlsWidget(controls);

  if (QStatusBar *sb = statusBar()) {
    sb->setMinimumHeight(PaleoTheme::tokens().spacingLg);
    sb->setContentsMargins(0, 0, 0, 0);
    if (QLayout *sbl = sb->layout())
      sbl->setContentsMargins(0, 0, PaleoTheme::tokens().spacingXs, 0);
    PaleoTheme::styleSurfaceContainer(sb, PaleoTheme::SurfaceRole::SurfaceAlt, true);
  }
  wireTitleBarLayoutControls(this, m_impl->m_workbenchShell->titleBar(), [this] {
    if (!m_impl->m_workspaceDocuments) return;
    QSettings s(QStringLiteral("paleo"), QStringLiteral("paleo"));
    const QString path = m_impl->m_projectSvc ? m_impl->m_projectSvc->projectPath() : QString();
    const QString projDl = m_impl->m_projectSvc
        ? m_impl->m_projectSvc->readProjectEntry(QStringLiteral("paleo"), QStringLiteral("workspaceDockLayoutV2"))
        : QString();
    m_impl->m_workspaceDocuments->restoreDockLayoutWithFallback(candidateDockLayouts(s, path, projDl));
  });
  setCentralWidget(m_impl->m_workbenchShell);
  m_impl->m_workbenchShell->attachWindowFrame();

  if (m_impl->m_widgetRegistry) {
    m_impl->m_widgetRegistry->registerWidget(QStringLiteral("workbenchShell"), m_impl->m_workbenchShell);
    m_impl->m_widgetRegistry->registerWidget(QStringLiteral("workbenchTitleBar"), m_impl->m_workbenchShell->titleBar());
    m_impl->m_widgetRegistry->registerWidget(QStringLiteral("workbenchActivityBar"), m_impl->m_workbenchShell->activityBar());
    m_impl->m_widgetRegistry->registerWidget(QStringLiteral("workbenchContextToolbar"), m_impl->m_workbenchShell->contextToolbar());
    m_impl->m_widgetRegistry->registerWidget(QStringLiteral("workbenchSidebar"), m_impl->m_workbenchShell->sidebar());
    m_impl->m_widgetRegistry->registerWidget(QStringLiteral("workbenchInspector"), m_impl->m_workbenchShell->inspector());
  }

  connect(m_impl->m_workbenchShell, &paleo::chrome::WorkbenchShell::moduleSelected, this,
          [this](const QString &mod) { switchWorkbenchModuleContext(mod); });
  connect(m_impl->m_workbenchShell, &paleo::chrome::WorkbenchShell::tasksCenterRequested, this,
          [this] { openTaskCenter(); });
  connect(m_impl->m_workbenchShell, &paleo::chrome::WorkbenchShell::taskRouteRequested, this,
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

  connect(m_impl->m_workbenchShell->titleBar(), &paleo::chrome::WorkbenchTitleBar::themeToggleRequested,
          this, [this] {
            setDarkThemeEnabled(PaleoTheme::currentTheme() != PaleoTheme::Theme::Dark);
          });
  connect(m_impl->m_workbenchShell->titleBar(), &paleo::chrome::WorkbenchTitleBar::searchRequested,
          this, [this] { m_impl->m_workbenchShell->titleBar()->setSearchFocus(); });
  // 编辑胶囊与「编辑模式」按钮走同一条命令 edit.mode：进入/退出真实编辑会话
  //（退出时同样询问保存/放弃）。胶囊状态只由 editingStarted/Stopped 与命令可用性回写，
  // 不再自行翻转，避免显示「编辑中」而图层并未进入编辑。
  connect(m_impl->m_workbenchShell->contextToolbar(), &paleo::chrome::WorkbenchContextToolbar::editModeToggleRequested,
          this, [this] {
            if (m_impl->m_isProjectReadOnly)
              return;
            QString reason;
            CommandDispatcher *d = commandDispatcher();
            const bool ok = d && d->trigger(QStringLiteral("edit.mode"), d->currentContext(), {}, &reason);
            if (!ok && !reason.isEmpty() && statusBar())
              paleo::ui::PaleoNotify::statusHint(this, reason, 4000);
            // 以真实编辑会话回写胶囊（命令被拒或用户在退出询问里选取消时，状态不变）。
            if (auto *editTb = findChild<PaleoEditingToolbar *>(QStringLiteral("editingToolbar")))
              m_impl->m_workbenchShell->contextToolbar()->setEditState(editTb->isEditing(), m_impl->m_isProjectReadOnly);
            m_impl->m_workbenchShell->syncCommandStates(makeWorkbenchBridge(this));
          });

  refreshWorkbenchShellCommands();
  syncWorkspaceContextBar();
  syncWorkbenchShellState();
}

void PaleoMainWindow::syncWorkbenchShellState()
{
  if (!m_impl->m_workbenchShell)
    return;
  QString name;
  if (m_impl->m_projectSvc && !m_impl->m_projectSvc->projectPath().isEmpty())
    name = QFileInfo(m_impl->m_projectSvc->projectPath()).completeBaseName();
  m_impl->m_workbenchShell->titleBar()->setProjectTitle(name, isWindowModified(), m_impl->m_isProjectReadOnly);
  // 胶囊/编辑态以编辑工具条的真实会话为准，不沿用工具条自己上一次的显示状态。
  auto *editTb = findChild<PaleoEditingToolbar *>(QStringLiteral("editingToolbar"));
  const bool editing = editTb ? editTb->isEditing()
                              : m_impl->m_workbenchShell->contextToolbar()->isEditing();
  m_impl->m_workbenchShell->contextToolbar()->setEditState(editing, m_impl->m_isProjectReadOnly);
  m_impl->m_workbenchShell->setStartupMode(m_impl->m_currentPage == QLatin1String("startup") || m_impl->m_currentPage.isEmpty());
}

void PaleoMainWindow::refreshWorkbenchShellCommands()
{
  if (!m_impl->m_workbenchShell)
    return;
  if (auto *basemap = findChild<QMenu *>(QStringLiteral("onlineBasemapPresetsMenu")))
    m_impl->m_workbenchShell->titleBar()->setOnlineBasemapMenu(basemap);
  if (auto *helpMenu = findChild<QMenu *>(QStringLiteral("helpMenu")))
    m_impl->m_workbenchShell->activityBar()->setHelpMenu(helpMenu);
  if (auto *locator = findChild<QWidget *>(QStringLiteral("paleoLocator")))
    m_impl->m_workbenchShell->titleBar()->embedLocatorWidget(locator);
  if (auto *editTb = findChild<PaleoEditingToolbar *>(QStringLiteral("editingToolbar"));
      editTb && !editTb->property("paleo.wbWired").toBool()) {
    editTb->setProperty("paleo.wbWired", true);
    connect(editTb, &PaleoEditingToolbar::editingStarted, this, [this](const QString &) {
      if (m_impl->m_workbenchShell)
        m_impl->m_workbenchShell->contextToolbar()->setEditState(true, m_impl->m_isProjectReadOnly);
    });
    connect(editTb, &PaleoEditingToolbar::editingStopped, this, [this](const QString &, bool) {
      if (m_impl->m_workbenchShell)
        m_impl->m_workbenchShell->contextToolbar()->setEditState(false, m_impl->m_isProjectReadOnly);
    });
  }
  const auto bridge = makeWorkbenchBridge(this);
  m_impl->m_workbenchShell->rebuildCommands(bridge);
}

void PaleoMainWindow::saveProjectDockLayout()
{
  if (!m_impl->m_workspaceDocuments || !m_impl->m_projectSvc || m_impl->m_projectSvc->projectPath().isEmpty())
    return;
  const QByteArray dl = m_impl->m_workspaceDocuments->saveDockLayout();
  const QString encoded = encodeProjectDockLayout(dl);
  if (encoded.isEmpty())
    m_impl->m_projectSvc->removeProjectEntry(QStringLiteral("paleo"), QStringLiteral("workspaceDockLayoutV2"));
  else
    m_impl->m_projectSvc->writeProjectEntry(QStringLiteral("paleo"), QStringLiteral("workspaceDockLayoutV2"), encoded);
}

void PaleoMainWindow::switchWorkbenchModuleContext(const QString &page) {
  const QString hostPage = page == QLatin1String("seismic") ? QStringLiteral("compose") : page;
  const bool hasProject = m_impl->m_projectSvc && !m_impl->m_projectSvc->projectPath().isEmpty();
  if (hasProject) {
    if (m_impl->m_centerStack && m_impl->m_centerStack->currentIndex() == 0)
      m_impl->m_centerStack->setCurrentIndex(1);
    if (m_impl->m_dockHost && m_impl->m_dockHost->viewIds().isEmpty() && m_impl->m_workspaceDocuments)
      m_impl->m_workspaceDocuments->showSurface(
          QStringLiteral("compose"), QStringLiteral("compose"), tr("QGIS 视图"), tr("QGIS 视图"), true);
  }
  if (const int idx = paleo::pagesinternal::kPageIds.indexOf(hostPage); idx >= 0) {
    m_impl->m_currentPage = hostPage;
    if (auto *host = findChild<QWidget *>(QStringLiteral("rightPanelHost")))
      if (auto *stack = qobject_cast<QStackedLayout *>(host->layout()); stack && idx < stack->count())
        stack->setCurrentIndex(idx);
    if (hostPage == QLatin1String("predict") || hostPage == QLatin1String("constraint") ||
        hostPage == QLatin1String("compose")) {
      applyCurrentPageProfile();
      if (hasProject) prepareMappingReferenceDock();
      if (m_impl->m_workbench) m_impl->m_workbench->ensureWellBaseLayers();
    } else if (m_impl->m_canvasCtl && m_impl->m_dockHost &&
               m_impl->m_dockHost->focusedViewId() == QLatin1String("surface:compose"))
      m_impl->m_canvasCtl->deactivateTool();
  }
  if (m_impl->m_workbenchShell) {
    if (hasProject) m_impl->m_workbenchShell->setStartupMode(false);
    m_impl->m_workbenchShell->selectModule(page);
    if (auto *dl = m_impl->m_dataListHost ? m_impl->m_dataListHost->findChild<DataListPanel *>() : nullptr)
      dl->focusModuleCategory(page);
    syncWorkbenchShellState();
  }
}
namespace {
paleo::workspace::WorkspaceLayoutPresets::ShellControls makeLayoutShellControls(
    PaleoMainWindow *win, paleo::chrome::WorkbenchShell *shell, WorkspaceDockDocuments *docs) {
  paleo::workspace::WorkspaceLayoutPresets::ShellControls ctl;
  ctl.setSidebarVisible = [shell](bool v) { if (shell) shell->setSidebarVisible(v); };
  ctl.setInspectorVisible = [shell](bool v) { if (shell) shell->setInspectorVisible(v); };
  ctl.setBottomVisible = [shell](bool v) { if (shell) shell->setBottomVisible(v); };
  ctl.ensureComposeSurface = [win] { if (win) win->showPage(QStringLiteral("compose")); };
  ctl.ensureDataSurface = [win, docs] {
    if (!docs) return;
    if (docs->dockHost() && docs->dockHost()->hasView(QStringLiteral("surface:data"))) {
      docs->activateOpenView(QString(), QStringLiteral("data"));
      return;
    }
    for (const auto &v : docs->openViews())
      if (v.id.startsWith(QLatin1String("preview:")) ||
          v.viewTypeId == QLatin1String(paleo::workspace::ViewTypeIds::kDashboard) ||
          v.viewTypeId == QLatin1String(paleo::workspace::ViewTypeIds::kTable)) return;
    if (win) if (auto *pt = win->findChild<DataPreviewTabs *>()) pt->openProjectDashboard();
  };
  return ctl;
}
} // namespace
void PaleoMainWindow::applyWorkspaceLayoutPreset(const QString &presetId) {
  if (!m_impl->m_workspaceDocuments) return;
  if (paleo::workspace::WorkspaceLayoutPresets::applyPreset(
          m_impl->m_workspaceDocuments, presetId,
          makeLayoutShellControls(this, m_impl->m_workbenchShell, m_impl->m_workspaceDocuments)))
    syncWorkspaceContextBar();
}
void PaleoMainWindow::resetWorkspaceLayout() {
  if (!m_impl->m_workspaceDocuments) return;
  if (paleo::workspace::WorkspaceLayoutPresets::resetDefaultLayout(
          m_impl->m_workspaceDocuments,
          makeLayoutShellControls(this, m_impl->m_workbenchShell, m_impl->m_workspaceDocuments)))
    syncWorkspaceContextBar();
}

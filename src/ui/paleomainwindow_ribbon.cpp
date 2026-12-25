// 层：视图
// paleomainwindow_ribbon — ribbon 骨架域（方向 83 拆 TU）：buildRibbon（页签/
// 文件菜单/右侧全局按钮组，自本体移入，页快捷键段在 paleomainwindow_shortcuts
// .cpp 的 registerPageShortcuts，调用点保持原行序）+ 面板菜单与右键入口 +
// categoryForPage 查找。
#include "paleomainwindow.h"
#include "ui/docking/shellwidgetregistry.h"
#include "workspacefocus.h"
#include <QSettings>
#include "paleomainwindow_internal.h"

#include "paleoicons.h"
#include "paleotheme.h"
#include "paleodockmanager.h" // showPanelMenu 的布局菜单出口
#include "paleoribbon.h"     // 滚动按钮命名 / 镜像重同步
#include "ribbonplacement.h" // P1：统一命令位置表 → SARibbon 过渡辅助
#include "commandactionbinder.h" // U1：文件菜单/任务/右键菜单动作 → 命令
#include "../workflow/commanddispatcher.h"
#include "ribboncollapse.h"  // #860 分组自适应折叠
#include "shortcuts/shortcutcatalog.h"
#include "pages/stratigraphypage.h"
#include "pages/predictpage.h"       // selectPredictionType（typed 页面接缝）
#include "pages/mappingworkbenchpage.h" // selectPredictionKind（同上）
#include "help/helpsurface.h" // 方向63 帮助面（菜单 + F1 总表挂主窗）
#include "pages/pageshared.h" // kPageIds（页签序）
#include "datapreview/datapreviewtabs.h" // mapConfigurationChanged 重开测区标签
#include "../qgis/qgiscanvascontroller.h" // mapConfigurationChanged → zoomToFullExtent
#include "../qgis/qgisprojectservice.h"
#include "../qgis/onlinebasemap.h"

#include "../qgis/qgisuiutils.h"

#include <QAction>
#include <QTabWidget>
#include <QContextMenuEvent>
#include <QHBoxLayout>
#include <QMenu>
#include <QPoint>
#include <QPointer>
#include <QPushButton>
#include <QShortcut>
#include <QStatusBar>
#include <QTimer>
#include <QToolButton>

using paleo::mainwindow_internal::pageLabels;

namespace {
// 网络底图预设：每个预设一颗动作，统一路由到 project.basemap.online（参数 presetId；
// 实现见 paleomainwindow_commands.cpp applyOnlineBasemapPreset）。
void addOnlineBasemapMenu(QMenu *fileMenu, QgisProjectService *projectService,
                          QgisCanvasController *canvasController, CommandActionBinder *binder)
{
  auto *menu = fileMenu->addMenu(QObject::tr("网络底图预设"));
  menu->setObjectName(QStringLiteral("onlineBasemapPresetsMenu"));
  menu->setToolTipsVisible(true);
  for (const auto &source : paleo::onlinebasemap::sources()) {
    auto *action = menu->addAction(source.title);
    action->setObjectName(QStringLiteral("onlineBasemapPreset.") + source.id);
    action->setToolTip(source.description + QLatin1Char('\n') + source.attribution +
                       QLatin1Char('\n') + source.termsUrl);
    binder->route(action, QStringLiteral("project.basemap.online"), {{QStringLiteral("presetId"), source.id}});
  }
  QObject::connect(fileMenu, &QMenu::aboutToShow, menu, [menu, projectService, canvasController] {
    QString reason;
    const bool ready = projectService && !projectService->isOpening() && !projectService->projectPath().isEmpty();
    const bool enabled = ready && canvasController &&
        paleo::onlinebasemap::canOverlay(canvasController->canvas(), &reason);
    menu->menuAction()->setEnabled(enabled);
    menu->setToolTip(ready ? reason : QObject::tr("请先打开工程并设置地理坐标配准"));
  });
}
bool initialCompactRibbon()
{
  const QSettings s(QStringLiteral("paleo"), QStringLiteral("paleo"));
  if (s.contains(QStringLiteral("windowDockIntent")) &&
      s.value(QStringLiteral("ui/layout/schemaVersion"), 0).toInt() < 2)
    return true;
  return s.value(QStringLiteral("ui/workspace/compactRibbon"), true).toBool();
}
} // namespace

void PaleoMainWindow::buildRibbon()
{
  SARibbonBar *bar = ribbonBar();
  if (!bar)
    return;
  // Compact shares the navigation row; ThreeRow keeps the expanded command groups intact.
  bar->setRibbonStyle(SARibbonBar::RibbonStyleCompactThreeRow);
  auto *quickAccess = bar->quickAccessBar();
  quickAccess->setIconSize(QSize(16, 16));
  // R6 #860：字换行让按钮按固定列宽折行（不再被长标签撑宽），组间距收紧；
  // 窄窗下的 Office 式「大→小→仅图标→下拉」逐组折叠见 ribboncollapse.h。
  bar->setPanelSpacing(PaleoTheme::tokens().spacingXs); // R7 #888：token，不写裸 px
  bar->setPanelToolButtonIconSize(QSize(16, 16), QSize(24, 24));
  bar->setEnableWordWrap(true);
  bar->setTabDoubleClickToMinimumMode(true); // 双击页签收起/展开 ribbon（Office 惯例）
  if (SARibbonTabBar *tabs = bar->ribbonTabBar())
  {
    tabs->setObjectName(QStringLiteral("workflowTabs"));
    tabs->setAccessibleName(tr("工作流步骤"));
    // T32 tab 溢出策略：超宽走滚动按钮（显式钉住防样式/平台漂移）。
    tabs->setUsesScrollButtons(true);
  }

  // ---- 五个工具选项卡独立于中央可视化视图 ----
  const QStringList ribbonIds = {"data", "correlation", "predict", "seismic", "compose"};
  const QStringList ribbonLabels = {tr("数据管理"), tr("地层对比"), tr("单井相分析"), tr("地震相分析"), tr("古地理编图")};
  for (int i = 0; i < ribbonIds.size(); ++i)
  {
    SARibbonCategory *cat = bar->addCategoryPage(ribbonLabels.at(i));
    cat->setObjectName(QStringLiteral("ribbonCategory.") + ribbonIds.at(i));
    cat->setProperty("paleo.pageId", ribbonIds.at(i));
  }
  // 「视图 / 分析任务」组：从 CommandPlacementRegistry 读位置/文案/图标/objectName。
  const auto addTask = [this](SARibbonPanel *panel, const QString &commandId,
                             const QString &page, const QString &type = {}) {
    auto *action = paleo::ui::ribbonplacement::createPlacedAction(commandId, panel);
    panel->addLargeAction(action);
    bindCommand(commandId, [this, page, type](const QVariantMap &) {
      if (page == QLatin1String("predict") || page == QLatin1String("constraint")) {
        exitWorkspaceFocus(this);
        m_rightDock->show();
      }
      showPage(page);
      if (!type.isEmpty() && m_predictPage)
        m_predictPage->selectPredictionType(type);
      if (!type.isEmpty() && m_mappingPredictPage)
        m_mappingPredictPage->selectPredictionKind(type == QLatin1String("well_log_facies") ? QStringLiteral("wells") : QStringLiteral("seismic_clusters"));
      if (auto *tabs = findChild<QTabWidget *>(QStringLiteral("workbenchTabs.") + page)) tabs->setCurrentIndex(0);
    });
    routeCommand(action, commandId);
  };
  addTask(categoryForPage("data")->addPanel(tr("视图")), "view.open.data", "data");
  addTask(categoryForPage("correlation")->addPanel(tr("视图")), "view.open.correlation", "correlation");
  // ---- 地层对比流程组：从 CommandPlacementRegistry 读取动作定义 ----
  if (auto *corr = categoryForPage("correlation"))
  {
    const auto pageCmd = [this](SARibbonPanel *panel, const QString &commandId, auto &&fn) {
      auto *action = paleo::ui::ribbonplacement::createPlacedAction(commandId, panel);
      panel->addLargeAction(action);
      bindCommand(commandId, [this, fn = std::forward<decltype(fn)>(fn)](const QVariantMap &) {
        if (!m_stratigraphyPage) return;
        showPage("correlation");
        fn();
      });
      routeCommand(action, commandId);
      return action;
    };
    auto *flow = corr->addPanel(tr("对比流程"));
    flow->setObjectName(QStringLiteral("ribbonPanel.correlation.flow"));
    pageCmd(flow, "stratigraphy.cluster", [this] { m_stratigraphyPage->cmdClusterWells(); });
    pageCmd(flow, "stratigraphy.framework", [this] { m_stratigraphyPage->cmdComputeFramework(); });
    pageCmd(flow, "stratigraphy.sequence", [this] { m_stratigraphyPage->cmdDivideSequences(); });
    pageCmd(flow, "stratigraphy.crosswell", [this] { m_stratigraphyPage->cmdRunCrosswellStep(); });

    auto *edit = corr->addPanel(tr("改接与编辑"));
    edit->setObjectName(QStringLiteral("ribbonPanel.correlation.edit"));
    auto *linkEditAction = paleo::ui::ribbonplacement::createPlacedAction(QStringLiteral("stratigraphy.linkEdit"), edit);
    linkEditAction->setCheckable(true);
    edit->addLargeAction(linkEditAction);
    bindCommand("stratigraphy.linkEdit", [this, linkEditAction](const QVariantMap &params) {
      if (!m_stratigraphyPage) return;
      showPage("correlation");
      const bool target = params.contains("checked")
          ? params.value("checked").toBool()
          : !m_stratigraphyPage->linkEditModeActive();
      m_stratigraphyPage->cmdSetLinkEditMode(target);
      linkEditAction->setChecked(m_stratigraphyPage->linkEditModeActive());
    });
    routeCommand(linkEditAction, "stratigraphy.linkEdit");
    pageCmd(edit, "stratigraphy.undoEdit", [this] { m_stratigraphyPage->cmdUndoEdit(); });
    pageCmd(edit, "stratigraphy.redoEdit", [this] { m_stratigraphyPage->cmdRedoEdit(); });
    pageCmd(edit, "stratigraphy.saveVersion", [this] { m_stratigraphyPage->cmdSaveVersion(); });

    auto *view = corr->addPanel(tr("视图与工具"));
    view->setObjectName(QStringLiteral("ribbonPanel.correlation.view"));
    pageCmd(view, "stratigraphy.loadWells", [this] { m_stratigraphyPage->cmdPressButton("loadCorrelationWells"); });
    pageCmd(view, "stratigraphy.fitAll", [this] { m_stratigraphyPage->cmdFitAll(); });
    pageCmd(view, "stratigraphy.resultsTable", [this] { m_stratigraphyPage->cmdPressButton("stratigraphyTableToggle"); });
    pageCmd(view, "stratigraphy.advanced", [this] { m_stratigraphyPage->cmdPressButton("stratigraphyAdvancedToggle"); });
    pageCmd(view, "stratigraphy.results", [this] { m_stratigraphyPage->cmdPressButton("stratigraphyResultsButton"); });
  }

  auto *wellTasks = categoryForPage("predict")->addPanel(tr("分析任务"));
  addTask(wellTasks, "view.open.wellPrediction", "predict", "well_log_facies");
  addTask(wellTasks, "view.open.singleFactor", "constraint");
  addTask(categoryForPage("seismic")->addPanel(tr("分析任务")), "view.open.seismicFacies",
          "predict", "seismic_facies");
  // W5 键盘可达 + 页循环快捷键（方向63 注册表）——paleomainwindow_shortcuts.cpp。
  registerPageShortcuts();
  connect(bar, &SARibbonBar::currentRibbonTabChanged, this, [this, bar](int idx) {
    SARibbonCategory *cat = bar->categoryByIndex(idx);
    const QString id = cat ? cat->property("paleo.pageId").toString() : QString();
    // Ribbon only selects commands. Visualization is activated by task actions.
    setProperty("paleo.ribbonPage", id);
  });

  // ---- 「文件」应用按钮：工程级动作。每项都是登记过的命令；起始页按钮是同一批
  // 命令的另一入口（U1：不再 findChild 起始页/数据页按钮再 click()）。----
  if (auto *appBtn = qobject_cast<QToolButton *>(bar->applicationButton()))
  {
    appBtn->setText(tr("文件"));
    appBtn->setAccessibleName(tr("文件菜单"));
    buildFileMenu(appBtn, quickAccess);
  }

  buildRibbonRightGroup(bar);
  bar->showMinimumModeButton();
  QAction *ribbonMode = bar->minimumModeAction();
  ribbonMode->setObjectName(QStringLiteral("ribbonDisplayMode"));
  auto *right = bar->rightButtonGroup();
  right->removeAction(ribbonMode);
  auto *modeButton = new QToolButton(right);
  modeButton->setDefaultAction(ribbonMode);
  modeButton->setAutoRaise(true);
  modeButton->setFocusPolicy(Qt::TabFocus);
  right->addWidget(modeButton);
  const auto syncRibbonMode = [this, bar, ribbonMode, modeButton] {
    ribbonMode->setText(bar->isMinimumMode() ? tr("展开功能区") : tr("折叠功能区"));
    modeButton->setArrowType(bar->isMinimumMode() ? Qt::DownArrow : Qt::UpArrow);
  };
  connect(bar, &SARibbonBar::ribbonModeChanged, this, syncRibbonMode);
  connect(bar, &SARibbonBar::ribbonModeChanged, this, [this, bar] {
    if (property("workspaceRibbonInitialized").toBool() && !property("workspaceFocused").toBool())
      QSettings(QStringLiteral("paleo"), QStringLiteral("paleo")).setValue(
          QStringLiteral("ui/workspace/compactRibbon"), bar->isMinimumMode());
  });
  bar->setMinimumMode(initialCompactRibbon());
  syncRibbonMode();
  if (auto *s = paleo::shortcuts::bindShortcut(QStringLiteral("main.workspace.inspector"), this))
    connect(s, &QShortcut::activated, this, [this] { openWorkspaceInspector(); });

  // vendor SARibbon 把命令钮设成 NoFocus：补 TabFocus + 聚焦滚入；滚动按钮
  // 是匿名图标件，命名一轮。两处都是幂等，attachWorkflows 后再补一轮。
  PaleoRibbon::makeKeyboardReachable(this);
  PaleoRibbon::nameScrollButtons(this);
  PaleoRibbon::enableAdaptiveCollapse(bar);
}

// 「文件」菜单（自 buildRibbon 拆出）：objectName/文案/顺序不变；每项路由到登记命令。
void PaleoMainWindow::buildFileMenu(QToolButton *appBtn, SARibbonQuickAccessBar *quickAccess)
{
  auto *menu = new SARibbonMenu(appBtn);
  menu->setObjectName(QStringLiteral("fileMenu"));
  const auto item = [this, menu](const char *commandId, const QString &fallbackText = {},
                                 const char *fallbackName = nullptr) {
    const QString cid = QLatin1String(commandId);
    const auto p = paleo::command::CommandPlacementRegistry::placement(cid);
    QAction *a = paleo::ui::ribbonplacement::createPlacedAction(cid, menu);
    if (!fallbackText.isEmpty()) a->setText(fallbackText);
    if (fallbackName) a->setObjectName(QLatin1String(fallbackName));
    else if (!p.actionObjectName.isEmpty()) a->setObjectName(p.actionObjectName);
    menu->addAction(a);
    return routeCommand(a, cid);
  };
  quickAccess->addAction(item("project.new"));
  quickAccess->addAction(item("project.open"));
  item("project.newFromFolder");
  attachProjectSetupAction(menu);
  menu->addSeparator()->setObjectName(QStringLiteral("fileMenuSaveAnchor"));
  auto *exportMap = item("compose.export.pdf", tr("导出工程地图／地质图…"), "fileExportGeologicalMap");
  exportMap->setEnabled(false);
  connect(menu, &QMenu::aboutToShow, this, [this, exportMap] {
    exportMap->setEnabled(m_projectSvc && !m_projectSvc->projectPath().isEmpty() && !m_projectSvc->isOpening() &&
        m_canvasCtl && m_canvasCtl->hasLayers());
  });
  auto *offline = item("data.import.offlineBasemap", tr("导入工程离线底图…"), "projectOfflineBasemapAction");
  offline->setIcon(QIcon());
  connect(menu, &QMenu::aboutToShow, this, [this, offline] {
    offline->setEnabled(commandDispatcher()
                            ->state(QStringLiteral("data.import.offlineBasemap"), commandDispatcher()->currentContext())
                            .enabled);
  });
  auto *mapSettings = item("project.mapSettings");
  connect(menu, &QMenu::aboutToShow, this, [this, mapSettings] {
    mapSettings->setEnabled(m_projectSvc && !m_projectSvc->projectPath().isEmpty() && !m_projectSvc->isOpening());
  });
  item("project.coordinateTools");
  if (m_projectSvc)
    connect(m_projectSvc, &QgisProjectService::mapConfigurationChanged, this, [this] {
      if (m_previewTabs) {
        bool surveyOpen = false;
        for (int i = 0; i < m_previewTabs->tabCount(); ++i)
          surveyOpen |= m_previewTabs->assetIdAt(i) == QLatin1String("survey_area");
        if (surveyOpen) { m_previewTabs->closeAssetTab(QStringLiteral("survey_area")); m_previewTabs->openSurveyArea(); }
      }
      if (m_canvasCtl) QTimer::singleShot(0, this, [this] { m_canvasCtl->zoomToFullExtent(); });
    });
  addOnlineBasemapMenu(menu, m_projectSvc, m_canvasCtl, commandBinder());
  item("project.home");
  menu->addSeparator();
  item("app.quit");
  appBtn->setMenu(menu);
  appBtn->setPopupMode(QToolButton::InstantPopup);
}

// 右侧全局按钮组（从 buildRibbon 拆出，守 file_budget 单函数 ≤200 行）。
void PaleoMainWindow::buildRibbonRightGroup(SARibbonBar *bar)
{
  // ---- 右侧全局按钮组：[搜索][处理算法][面板][Web 服务] ----
  // 搜索（QGIS locator 控件）与处理算法依赖服务，attachWorkflows 里补进来。
  SARibbonButtonGroupWidget *right = bar->rightButtonGroup();
  // 布局入口保留文字，窄窗由 TitleRowFitter 统一收为图标。
  right->setToolButtonStyle(Qt::ToolButtonIconOnly);
  right->setIconSize(QSize(16, 16));
  auto *locatorSlot = new QWidget(right);
  locatorSlot->setObjectName(QStringLiteral("locatorSlot"));
  auto *slotLay = new QHBoxLayout(locatorSlot);
  // SARibbon 原生标题行固定高度；纵向留白会裁切搜索文字，保持零内外留白。
  slotLay->setContentsMargins(0, 0, PaleoTheme::tokens().spacingSm, 0);
  right->addWidget(locatorSlot);

  auto *openAgent = new QAction(PaleoIcons::commandIcon(QStringLiteral("aiAssistant")), tr("AI Agent"), this);
  openAgent->setObjectName(QStringLiteral("openAiAgentAction"));
  openAgent->setEnabled(false);
  paleo::shortcuts::bindAction(QStringLiteral("main.agent.open"), openAgent);
  openAgent->setToolTip(tr("打开 AI Agent（%1）").arg(openAgent->shortcut().toString(QKeySequence::NativeText)));
  addAction(openAgent);
  auto *agentButton = new QToolButton(right);
  agentButton->setObjectName(QStringLiteral("aiAgentButton"));
  agentButton->setDefaultAction(openAgent);
  agentButton->setAccessibleName(openAgent->text());
  agentButton->setFocusPolicy(Qt::TabFocus);
  agentButton->setAutoRaise(true);
  agentButton->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
  right->addWidget(agentButton)->setProperty("paleo.keepInTitleRow", true);

  // 布局管理入口：右键 dock 标题栏使用同一菜单，包含显隐与布局命令。
  auto *panelsBtn = new QToolButton(right);
  panelsBtn->setObjectName(QStringLiteral("panelsMenuButton"));
  panelsBtn->setText(tr("布局"));
  panelsBtn->setAccessibleName(tr("布局与面板管理"));
  panelsBtn->setToolTip(panelsBtn->accessibleName());
  panelsBtn->setIcon(PaleoIcons::qgisTheme(QStringLiteral("mActionShowAllLayers.svg")));
  panelsBtn->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
  connect(panelsBtn, &QToolButton::clicked, this, [this, panelsBtn] {
    showPanelMenu(panelsBtn->mapToGlobal(QPoint(0, panelsBtn->height())));
  });
  right->addWidget(panelsBtn);

  // 方向63 帮助面骨架：「帮助」菜单（快捷键总表 / 这是什么？ / 关于）挂在右侧
  // 按钮组；F1、Shift+F1 动作挂在主窗上，菜单收起时同样生效。
  auto *help = new paleo::help::HelpSurface(this);
  help->setAboutDetails({tr("QGIS：%1").arg(paleo::qgis::qgisVersion())});
  auto *helpBtn = new QToolButton(right);
  helpBtn->setObjectName(QStringLiteral("helpMenuButton"));
  helpBtn->setText(tr("帮助"));
  helpBtn->setAccessibleName(tr("帮助菜单"));
  helpBtn->setToolTip(tr("快捷键总表、「这是什么？」与关于"));
  helpBtn->setIcon(PaleoIcons::qgisTheme(QStringLiteral("mActionHelpContents.svg")));
  helpBtn->setToolButtonStyle(Qt::ToolButtonIconOnly);
  helpBtn->setPopupMode(QToolButton::InstantPopup);
  helpBtn->setMenu(help->menu());
  right->addWidget(helpBtn);

  // Web 服务 dock 的 toggleViewAction：dock 标题栏 ✕ 关掉时按钮态跟随。
  if (auto *webDock = paleo::docking::ShellWidgetRegistry::findIn<QDockWidget>(
          this, QStringLiteral("webServiceDock")))
  {
    QAction *webAct = webDock->toggleViewAction();
    webAct->setIcon(PaleoIcons::qgisTheme(QStringLiteral("mActionAddWmsLayer.svg")));
    auto *webToggle = new QToolButton(right);
    webToggle->setDefaultAction(webAct);
    webToggle->setAutoRaise(true);
    webToggle->setObjectName(QStringLiteral("webServiceButton"));
    webToggle->setAccessibleName(tr("Web 服务面板"));
    right->addWidget(webToggle);
  }
}

SARibbonCategory *PaleoMainWindow::categoryForPage(const QString &pageId) const
{
  SARibbonBar *bar = ribbonBar();
  const QString id = pageId == QLatin1String("constraint") ? QStringLiteral("predict") :
                     pageId == QLatin1String("validate") ? QStringLiteral("compose") : pageId;
  return bar ? bar->categoryByObjectName(QStringLiteral("ribbonCategory.") + id) : nullptr;
}

void PaleoMainWindow::showPanelMenu(const QPoint &globalPos)
{
  // 每次现建，反映动态注册的面板与已保存的布局。
  if (QMenu *menu = m_dockManager->createMenu(this))
  {
    menu->setAttribute(Qt::WA_DeleteOnClose);
    menu->addSeparator();
    // 方向64：错误历史入口（主窗口无字面「视图」菜单，此菜单即视图入口）。
    if (m_errorHistoryPanelDock)
    {
      QAction *history = menu->addAction(tr("错误历史"));
      history->setObjectName(QStringLiteral("errorHistoryAction"));
      routeCommand(history, QStringLiteral("view.errorHistory"));
    }
    QAction *dark = menu->addAction(tr("深色模式"));
    dark->setObjectName(QStringLiteral("themeToggleAction"));
    dark->setCheckable(true);
    dark->setChecked(PaleoTheme::currentTheme() == PaleoTheme::Theme::Dark);
    routeCommand(dark, QStringLiteral("view.theme.dark")); // 带 checked 参数
    QAction *compact = menu->addAction(tr("紧凑密度"));
    compact->setObjectName(QStringLiteral("densityToggleAction"));
    compact->setCheckable(true);
    compact->setChecked(PaleoTheme::currentDensity() == PaleoTheme::Density::Compact);
    routeCommand(compact, QStringLiteral("view.density.compact"));
    menu->popup(globalPos);
  }
}

void PaleoMainWindow::contextMenuEvent(QContextMenuEvent *event)
{
  // 命中件祖先链上有 QDockWidget 且不落在其内容子树里（标题栏/边距）
  // → 弹面板管理菜单；dock 内容件（图层树、表格…）与画布各有自己的
  // 右键语义，一路放行。
  QWidget *hit = childAt(event->pos());
  if (!hit) // 停靠区空白边距
  {
    showPanelMenu(event->globalPos());
    return;
  }
  for (QWidget *w = hit; w; w = w->parentWidget())
  {
    if (auto *dock = qobject_cast<QDockWidget *>(w))
    {
      if (dock->widget() && dock->widget()->isAncestorOf(hit))
        break;
      showPanelMenu(event->globalPos());
      return;
    }
  }
  SARibbonMainWindow::contextMenuEvent(event);
}

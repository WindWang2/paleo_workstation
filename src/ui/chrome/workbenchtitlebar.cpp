// 层：视图
#include "workbenchtitlebar.h"

#include "ui/paleoicons.h"
#include "ui/paleotheme.h"

#include <QAction>
#include <algorithm>
#include <utility>
#include <QCoreApplication>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QToolButton>

namespace paleo::chrome {
namespace {

constexpr int kTitleBarHeight = 40;
constexpr int kSearchWidth = 360;
constexpr int kSearchHeight = 28;
constexpr int kIconPx = 16;

QToolButton *makeIconToolBtn(const QString &iconName, const QString &tip, QWidget *parent) {
  const auto &t = PaleoTheme::tokens();
  auto *b = new QToolButton(parent);
  b->setAutoRaise(true);
  b->setFixedSize(t.spacingLg, t.spacingLg);
  b->setIconSize(QSize(kIconPx, kIconPx));
  b->setIcon(PaleoIcons::shellIcon(iconName, kIconPx));
  b->setToolTip(tip);
  b->setAccessibleName(tip);
  b->setFocusPolicy(Qt::TabFocus);
  return b;
}

QToolButton *makeTextToolBtn(const QString &text,
                             const QString &iconName,
                             const QString &tip,
                             QWidget *parent) {
  const auto &t = PaleoTheme::tokens();
  auto *b = new QToolButton(parent);
  b->setAutoRaise(true);
  b->setText(text);
  b->setToolTip(tip);
  b->setAccessibleName(text);
  b->setFont(PaleoTheme::bodyFont(t.bodyPt));
  b->setFixedHeight(kSearchHeight);
  b->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
  b->setIcon(PaleoIcons::shellIcon(iconName, kIconPx));
  b->setIconSize(QSize(kIconPx, kIconPx));
  b->setFocusPolicy(Qt::TabFocus);
  return b;
}

} // namespace

WorkbenchTitleBar::WorkbenchTitleBar(QWidget *parent)
    : ChromePanel(Surface::SurfaceAlt, parent) {
  setObjectName(QStringLiteral("workbenchTitleBar"));
  setBorderEdges(Qt::BottomEdge);
  setFixedHeight(kTitleBarHeight);

  const auto &t = PaleoTheme::tokens();
  auto *h = new QHBoxLayout(this);
  h->setContentsMargins(t.spacingSm, 0, 0, 0);
  h->setSpacing(t.spacingXs);

  auto *mark = new ChromeAppMark(this);
  mark->setObjectName(QStringLiteral("workbenchAppMark"));
  h->addWidget(mark);

  m_projectBtn = new QToolButton(this);
  m_projectBtn->setObjectName(QStringLiteral("workbenchProjectButton"));
  m_projectBtn->setAutoRaise(true);
  m_projectBtn->setText(tr("Paleo Workbench"));
  m_projectBtn->setAccessibleName(tr("工程菜单"));
  m_projectBtn->setToolButtonStyle(Qt::ToolButtonTextOnly);
  m_projectBtn->setPopupMode(QToolButton::InstantPopup);
  QFont pf = PaleoTheme::bodyFont(t.bodyPt);
  pf.setWeight(QFont::Medium);
  m_projectBtn->setFont(pf);
  m_projectBtn->setFixedHeight(kSearchHeight);
  m_projectMenu = new QMenu(m_projectBtn);
  m_projectMenu->setObjectName(QStringLiteral("workbenchProjectMenu"));
  m_projectMenu->setToolTipsVisible(true);
  connect(m_projectMenu, &QMenu::aboutToShow, this, [this] { syncCommandStates(m_bridge); });
  m_projectBtn->setMenu(m_projectMenu);
  h->addWidget(m_projectBtn);

  m_unsavedLabel = new QLabel(tr("未保存"), this);
  m_unsavedLabel->setObjectName(QStringLiteral("workbenchUnsavedLabel"));
  m_unsavedLabel->setFont(PaleoTheme::bodyFont(t.labelPt));
  PaleoTheme::styleTextRole(m_unsavedLabel, PaleoTheme::TextRole::Warning);
  m_unsavedLabel->setVisible(false);
  h->addWidget(m_unsavedLabel);

  m_dragArea = new QWidget(this);
  m_dragArea->setObjectName(QStringLiteral("workbenchTitleDragArea"));
  m_dragArea->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
  h->addWidget(m_dragArea, 1);

  m_searchSlot = new QWidget(this);
  m_searchSlot->setObjectName(QStringLiteral("workbenchSearchSlot"));
  m_searchSlot->setFixedSize(kSearchWidth, kSearchHeight);
  m_searchLay = new QHBoxLayout(m_searchSlot);
  m_searchLay->setContentsMargins(0, 0, 0, 0);
  m_searchLay->setSpacing(0);
  m_searchPlaceholder = new QLineEdit(m_searchSlot);
  m_searchPlaceholder->setObjectName(QStringLiteral("workbenchSearchEdit"));
  m_searchPlaceholder->setPlaceholderText(tr("搜索命令、视图、任务…"));
  m_searchPlaceholder->setAccessibleName(tr("搜索命令、视图、任务"));
  m_searchPlaceholder->setFixedHeight(kSearchHeight);
  const QString kbdText = QStringLiteral("Ctrl+K");
  auto *kbdAction = new QAction(kbdText, m_searchPlaceholder);
  kbdAction->setEnabled(false);
  m_searchPlaceholder->addAction(kbdAction, QLineEdit::TrailingPosition);
  connect(m_searchPlaceholder, &QLineEdit::returnPressed, this, &WorkbenchTitleBar::searchRequested);
  m_searchLay->addWidget(m_searchPlaceholder);
  h->addWidget(m_searchSlot);

  auto *spacerRight = new QWidget(this);
  spacerRight->setObjectName(QStringLiteral("workbenchTitleDragAreaRight"));
  spacerRight->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
  h->addWidget(spacerRight, 1);

  m_quickLay = new QHBoxLayout;
  m_quickLay->setContentsMargins(0, 0, 0, 0);
  m_quickLay->setSpacing(t.spacingXs);
  h->addLayout(m_quickLay);

  h->addWidget(new ChromeDivider(Qt::Vertical, this));

  auto *viewsBtn = makeTextToolBtn(tr("视图"), QStringLiteral("misc/items-list"), tr("已打开视图"), this);
  viewsBtn->setObjectName(QStringLiteral("workbenchViewsButton"));
  connect(viewsBtn, &QToolButton::clicked, this, &WorkbenchTitleBar::viewsRequested);
  h->addWidget(viewsBtn);

  auto *inspBtn = makeTextToolBtn(tr("数据面板"), QStringLiteral("misc/task-soon"), tr("任务 / 属性 / 证据面板"), this);
  inspBtn->setObjectName(QStringLiteral("workbenchInspectorButton"));
  m_inspectorBtn = inspBtn;
  connect(inspBtn, &QToolButton::clicked, this, &WorkbenchTitleBar::inspectorRequested);
  h->addWidget(inspBtn);

  auto *tasksBtn = makeTextToolBtn(tr("任务"), QStringLiteral("misc/task"), tr("任务面板"), this);
  tasksBtn->setObjectName(QStringLiteral("workbenchTasksButton"));
  connect(tasksBtn, &QToolButton::clicked, this, &WorkbenchTitleBar::tasksRequested);
  h->addWidget(tasksBtn);

  auto *agentBtn = makeTextToolBtn(tr("Agent"), QStringLiteral("misc/stars"), tr("Agent 会话"), this);
  agentBtn->setObjectName(QStringLiteral("workbenchAgentButton"));
  connect(agentBtn, &QToolButton::clicked, this, &WorkbenchTitleBar::agentRequested);
  h->addWidget(agentBtn);

  m_layoutBtn = makeTextToolBtn(tr("布局"), QStringLiteral("misc/items-grid"), tr("布局与面板"), this);
  m_layoutBtn->setObjectName(QStringLiteral("workbenchLayoutButton"));
  m_layoutBtn->setPopupMode(QToolButton::InstantPopup);
  m_layoutMenu = new QMenu(m_layoutBtn);
  m_layoutMenu->setObjectName(QStringLiteral("workbenchLayoutMenu"));
  m_layoutMenu->setToolTipsVisible(true);
  connect(m_layoutMenu, &QMenu::aboutToShow, this, [this] { syncCommandStates(m_bridge); });
  m_layoutBtn->setMenu(m_layoutMenu);
  h->addWidget(m_layoutBtn);

  m_themeBtn = makeIconToolBtn(QStringLiteral("misc/moon"), tr("切换深浅主题"), this);
  m_themeBtn->setObjectName(QStringLiteral("workbenchThemeButton"));
  connect(m_themeBtn, &QToolButton::clicked, this, &WorkbenchTitleBar::themeToggleRequested);
  h->addWidget(m_themeBtn);

  m_minBtn = new ChromeSysButton(ChromeSysButton::Glyph::Minimize, this);
  m_minBtn->setObjectName(QStringLiteral("workbenchTitleMinButton"));
  m_minBtn->setToolTip(tr("最小化"));
  m_maxBtn = new ChromeSysButton(ChromeSysButton::Glyph::Maximize, this);
  m_maxBtn->setObjectName(QStringLiteral("workbenchTitleMaxButton"));
  m_maxBtn->setToolTip(tr("最大化"));
  m_closeBtn = new ChromeSysButton(ChromeSysButton::Glyph::Close, this);
  m_closeBtn->setObjectName(QStringLiteral("workbenchTitleCloseButton"));
  m_closeBtn->setToolTip(tr("关闭"));
  connect(m_minBtn, &QAbstractButton::clicked, this, &WorkbenchTitleBar::minimizeRequested);
  connect(m_maxBtn, &QAbstractButton::clicked, this, &WorkbenchTitleBar::maximizeToggleRequested);
  connect(m_closeBtn, &QAbstractButton::clicked, this, &WorkbenchTitleBar::closeRequested);
  h->addWidget(m_minBtn);
  h->addWidget(m_maxBtn);
  h->addWidget(m_closeBtn);
}

void WorkbenchTitleBar::rebuildCommands(const WorkbenchCommandBridge &bridge) {
  m_bridge = bridge;

  while (QLayoutItem *item = m_quickLay->takeAt(0)) {
    delete item->widget();
    delete item;
  }
  for (QAction *act : std::as_const(m_actions)) {
    if (act && act->parent() == this)
      delete act;
  }
  m_actions.clear();
  m_actionById.clear();

  // Quick actions: undo / redo / save (P4 plan §3).
  const QStringList quickIds = {
      QStringLiteral("edit.undo"),
      QStringLiteral("edit.redo"),
      QStringLiteral("project.save"),
  };
  for (const QString &id : quickIds) {
    const auto cp = paleo::command::CommandPlacementRegistry::placement(id);
    if (!cp.isValid())
      continue;
    QAction *act = makeCommandAction(cp, bridge, this);
    auto *btn = new QToolButton(this);
    btn->setDefaultAction(act);
    btn->setAutoRaise(true);
    btn->setFixedSize(PaleoTheme::tokens().spacingLg, PaleoTheme::tokens().spacingLg);
    btn->setIconSize(QSize(kIconPx, kIconPx));
    btn->setToolButtonStyle(Qt::ToolButtonIconOnly);
    btn->setFocusPolicy(Qt::TabFocus);
    m_quickLay->addWidget(btn);
    m_actions.append(act);
    m_actionById.insert(id, act);
  }

  populateProjectMenu(m_projectMenu, bridge);
  populateLayoutMenu(m_layoutMenu, bridge);
}

void WorkbenchTitleBar::populateProjectMenu(QMenu *menu, const WorkbenchCommandBridge &bridge) {
  menu->clear();
  // 重建时先回收上一次的底图镜像子菜单，避免随活动视图切换无界累积 QMenu。
  delete m_basemapMirrorMenu.data();
  m_basemapMirrorMenu = nullptr;
  const auto placements = paleo::command::CommandPlacementRegistry::forShellSurface(
      paleo::command::ShellProjectMenu);
  QString lastGroup;
  for (const auto &cp : placements) {
    if (!lastGroup.isEmpty() && cp.shellGroup != lastGroup)
      menu->addSeparator();
    lastGroup = cp.shellGroup;
    QAction *act = makeCommandAction(cp, bridge, menu);
    if (cp.commandId == QLatin1String("project.basemap.online") && m_basemapMenu) {
      // Mirror source actions instead of calling act->setMenu(m_basemapMenu),
      // which steals onlineBasemapPresetsMenu's menuAction away from fileMenu.
      auto *sub = new QMenu(act->text(), menu);
      m_basemapMirrorMenu = sub;
      sub->setToolTipsVisible(true);
      connect(sub, &QMenu::aboutToShow, sub, [this, sub] {
        sub->clear();
        if (!m_basemapMenu) return;
        for (QAction *src : m_basemapMenu->actions()) {
          if (src->isSeparator()) { sub->addSeparator(); continue; }
          QAction *proxy = sub->addAction(src->icon(), src->text());
          proxy->setToolTip(src->toolTip());
          proxy->setEnabled(src->isEnabled());
          connect(proxy, &QAction::triggered, sub, [s = QPointer<QAction>(src)] { if (s) s->trigger(); });
        }
      });
      act->setMenu(sub);
    }
    menu->addAction(act);
    m_actions.append(act);
    m_actionById.insert(cp.commandId, act);
  }
}

void WorkbenchTitleBar::setLayoutPresets(const QList<QPair<QString, QString>> &presets) {
  m_layoutPresets = presets;
  if (m_layoutMenu)
    populateLayoutMenu(m_layoutMenu, m_bridge);
}

void WorkbenchTitleBar::setWorkspaceLayoutPresets(const QList<QPair<QString, QString>> &presets) {
  m_workspaceLayoutPresets = presets;
  if (m_layoutMenu)
    populateLayoutMenu(m_layoutMenu, m_bridge);
}

void WorkbenchTitleBar::populateLayoutMenu(QMenu *menu, const WorkbenchCommandBridge &bridge) {
  for (auto it = m_actionById.begin(); it != m_actionById.end();) {
    if (!it.value() || it.value()->parent() == menu)
      it = m_actionById.erase(it);
    else
      ++it;
  }
  m_actions.erase(std::remove_if(m_actions.begin(), m_actions.end(),
                                 [menu](QAction *a) { return !a || a->parent() == menu; }),
                  m_actions.end());
  menu->clear();
  if (!m_workspaceLayoutPresets.isEmpty()) {
    for (const auto &p : m_workspaceLayoutPresets) {
      QAction *a = menu->addAction(p.second);
      a->setObjectName(QStringLiteral("workspaceLayoutPreset.") + p.first);
      connect(a, &QAction::triggered, this, [this, id = p.first] { emit workspaceLayoutPresetRequested(id); });
    }
    menu->addSeparator();
  }
  if (m_layoutPresets.isEmpty()) {
    const QList<QPair<QString, QString>> defaults = {
        {QStringLiteral("preset.well_seismic_joint"), tr("井震联合解释")},
        {QStringLiteral("preset.paleo_multi_evidence"), tr("古地理多证据编图")},
        {QStringLiteral("preset.crosswell_stratigraphy"), tr("连井地层对比")},
    };
    for (const auto &p : defaults) {
      QAction *a = menu->addAction(p.second);
      connect(a, &QAction::triggered, this, [this, id = p.first] { emit layoutPresetRequested(id); });
    }
  } else {
    for (const auto &p : m_layoutPresets) {
      QAction *a = menu->addAction(p.second);
      connect(a, &QAction::triggered, this, [this, id = p.first] { emit layoutPresetRequested(id); });
    }
  }
  menu->addSeparator();
  QAction *expandAct = menu->addAction(tr("展开当前复合视图为自由分屏"));
  expandAct->setObjectName(QStringLiteral("expandCompositeToNativeDockAction"));
  connect(expandAct, &QAction::triggered, this, &WorkbenchTitleBar::expandCompositeRequested);
  connect(menu->addAction(tr("记住当前布局")), &QAction::triggered,
          this, &WorkbenchTitleBar::saveLayoutRequested);
  connect(menu->addAction(tr("还原上次布局")), &QAction::triggered,
          this, &WorkbenchTitleBar::restoreLayoutRequested);
  QAction *resetAct = menu->addAction(tr("重置默认布局"));
  resetAct->setObjectName(QStringLiteral("resetWorkspaceLayoutAction"));
  connect(resetAct, &QAction::triggered, this, &WorkbenchTitleBar::resetLayoutRequested);
  menu->addSeparator();

  const auto toggles = paleo::command::CommandPlacementRegistry::forShellSurface(
      paleo::command::ShellPanelToggle);
  for (const auto &cp : toggles) {
    QAction *act = makeCommandAction(cp, bridge, menu);
    menu->addAction(act);
    m_actions.append(act);
    m_actionById.insert(cp.commandId, act);
  }

  menu->addSeparator();
  const auto titleItems = paleo::command::CommandPlacementRegistry::forShellSurface(
      paleo::command::ShellTitleBar);
  for (const auto &cp : titleItems) {
    if (m_actionById.contains(cp.commandId))
      continue;
    QAction *act = makeCommandAction(cp, bridge, menu);
    menu->addAction(act);
    m_actions.append(act);
    m_actionById.insert(cp.commandId, act);
  }
}

void WorkbenchTitleBar::syncCommandStates(const WorkbenchCommandBridge &bridge) {
  m_bridge = bridge;
  for (QAction *act : m_actions)
    syncCommandActionState(act, bridge);
}

void WorkbenchTitleBar::setActiveModule(const QString &moduleId) {
  if (!m_inspectorBtn)
    return;
  const QString mod = (moduleId == QLatin1String("constraint")) ? QStringLiteral("predict")
                      : (moduleId == QLatin1String("validate")) ? QStringLiteral("compose")
                      : moduleId.isEmpty()                      ? QStringLiteral("data")
                                                                  : moduleId;
  QString label = tr("数据面板");
  if (mod == QLatin1String("correlation")) label = tr("地层任务");
  else if (mod == QLatin1String("predict")) label = tr("单井任务");
  else if (mod == QLatin1String("seismic")) label = tr("地震任务");
  else if (mod == QLatin1String("compose")) label = tr("编图任务");
  m_inspectorBtn->setText(label);
  m_inspectorBtn->setToolTip(tr("展开/收起「%1」任务与属性面板").arg(label));
}

void WorkbenchTitleBar::setProjectTitle(const QString &projectName, bool modified, bool readOnly) {
  const QString base = projectName.isEmpty() ? tr("Paleo Workbench") : projectName;
  const QString suffix = readOnly ? tr(" [只读]") : QString();
  m_projectBtn->setText(base + suffix);
  m_unsavedLabel->setVisible(modified && !readOnly);
}

void WorkbenchTitleBar::embedLocatorWidget(QWidget *locator) {
  if (!locator || m_embeddedLocator == locator)
    return;
  if (m_searchPlaceholder)
    m_searchPlaceholder->hide();
  m_embeddedLocator = locator;
  locator->setParent(m_searchSlot);
  locator->setFixedHeight(kSearchHeight);
  locator->setMaximumWidth(kSearchWidth);
  m_searchLay->addWidget(locator, 1);
  locator->show();
}

void WorkbenchTitleBar::setOnlineBasemapMenu(QMenu *menu) {
  m_basemapMenu = menu;
}

void WorkbenchTitleBar::setSystemButtonsVisible(bool visible) {
  if (m_minBtn)
    m_minBtn->setVisible(visible);
  if (m_maxBtn)
    m_maxBtn->setVisible(visible);
  if (m_closeBtn)
    m_closeBtn->setVisible(visible);
}

void WorkbenchTitleBar::setWindowMaximized(bool maximized) {
  if (!m_maxBtn)
    return;
  m_maxBtn->setGlyph(maximized ? ChromeSysButton::Glyph::Restore
                               : ChromeSysButton::Glyph::Maximize);
  m_maxBtn->setToolTip(maximized ? tr("还原") : tr("最大化"));
}

void WorkbenchTitleBar::setSearchFocus() {
  if (m_embeddedLocator) {
    m_embeddedLocator->setFocus(Qt::ShortcutFocusReason);
    return;
  }
  if (m_searchPlaceholder)
    m_searchPlaceholder->setFocus(Qt::ShortcutFocusReason);
}

QList<QMenu *> WorkbenchTitleBar::hostedMenus() const {
  QList<QMenu *> out;
  if (m_projectMenu)
    out.append(m_projectMenu);
  if (m_layoutMenu)
    out.append(m_layoutMenu);
  return out;
}

} // namespace paleo::chrome

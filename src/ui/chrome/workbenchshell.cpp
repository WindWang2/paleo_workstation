// 层：视图
#include "workbenchshell.h"

#include "windowframebridge.h"
#include "workbenchactivitybar.h"
#include "workbenchcontexttoolbar.h"
#include "workbenchinspector.h"
#include "workbenchsidebar.h"
#include "workbenchtitlebar.h"

#include "ui/host/activeviewtracker.h"
#include "ui/host/ipaleoview.h"
#include "ui/paleotheme.h"

#include <QAction>
#include <QDockWidget>
#include <QEvent>
#include <QHBoxLayout>
#include <QSettings>
#include <QSplitter>
#include <QVBoxLayout>

namespace paleo::chrome {
namespace {

constexpr int kSidebarDefaultWidth = 264;
constexpr int kSidebarMinWidth = 180;
constexpr int kSidebarMaxWidth = 640;
constexpr int kInspectorDefaultWidth = 320;
constexpr int kInspectorMinWidth = 240;
constexpr int kInspectorMaxWidth = 680;
constexpr int kCenterDefaultWidth = 856;
constexpr int kCenterDefaultHeight = 640;
constexpr int kBottomDefaultHeight = 180;
constexpr int kMainSplitHandleWidth = 6;

} // namespace

ShellMode configuredShellMode() {
  return ShellMode::Workbench;
}

bool isWorkbenchShellEnabled() {
  return true;
}

WorkbenchShell::WorkbenchShell(QWidget *hostWindow, QWidget *parent)
    : QWidget(parent), m_hostWindow(hostWindow) {
  setObjectName(QStringLiteral("workbenchShell"));

  const auto &t = PaleoTheme::tokens();
  auto *root = new QVBoxLayout(this);
  root->setContentsMargins(0, 0, 0, 0);
  root->setSpacing(0);

  m_titleBar = new WorkbenchTitleBar(this);
  m_contextToolbar = new WorkbenchContextToolbar(this);
  root->addWidget(m_titleBar);
  root->addWidget(m_contextToolbar);

  auto *body = new QHBoxLayout;
  body->setContentsMargins(0, 0, 0, 0);
  body->setSpacing(0);

  m_activityBar = new WorkbenchActivityBar(this);
  body->addWidget(m_activityBar);

  m_hSplit = new QSplitter(Qt::Horizontal, this);
  m_hSplit->setObjectName(QStringLiteral("workbenchMainSplitter"));
  m_hSplit->setChildrenCollapsible(false);
  m_hSplit->setHandleWidth(kMainSplitHandleWidth);
  PaleoTheme::styleSubtleHoverSplitter(m_hSplit, QStringLiteral("workbenchMainSplitter"));

  m_sidebar = new WorkbenchSidebar(m_hSplit);
  m_hSplit->addWidget(m_sidebar);

  m_vSplit = new QSplitter(Qt::Vertical, m_hSplit);
  m_vSplit->setObjectName(QStringLiteral("workbenchCenterSplitter"));
  m_vSplit->setChildrenCollapsible(false);
  m_vSplit->setHandleWidth(t.spacingXs);

  m_centerHost = new QWidget(m_vSplit);
  m_centerHost->setObjectName(QStringLiteral("workbenchCenterHost"));
  m_centerLay = new QVBoxLayout(m_centerHost);
  m_centerLay->setContentsMargins(0, 0, 0, 0);
  m_centerLay->setSpacing(0);
  m_centerHSplit = new QSplitter(Qt::Horizontal, m_centerHost);
  m_centerHSplit->setObjectName(QStringLiteral("workbenchCenterToolSplitter"));
  m_centerHSplit->setChildrenCollapsible(false);
  m_centerHSplit->setHandleWidth(t.spacingXs);
  m_centerViewportHost = new QWidget(m_centerHSplit);
  m_centerViewportHost->setObjectName(QStringLiteral("workbenchCenterViewportHost"));
  m_centerViewportLay = new QVBoxLayout(m_centerViewportHost);
  m_centerViewportLay->setContentsMargins(0, 0, 0, 0);
  m_centerViewportLay->setSpacing(0);
  m_centerHSplit->addWidget(m_centerViewportHost);
  m_rightToolSplitter = new QSplitter(Qt::Vertical, m_centerHSplit);
  m_rightToolSplitter->setObjectName(QStringLiteral("workbenchRightToolSplitter"));
  m_rightToolSplitter->setChildrenCollapsible(false);
  m_rightToolSplitter->setHandleWidth(t.spacingXs);
  m_rightToolSplitter->setVisible(false);
  m_centerHSplit->addWidget(m_rightToolSplitter);
  m_centerHSplit->setStretchFactor(0, 1);
  m_centerHSplit->setStretchFactor(1, 0);
  m_centerLay->addWidget(m_centerHSplit, 1);
  m_vSplit->addWidget(m_centerHost);

  m_bottomHost = new QWidget(m_vSplit);
  m_bottomHost->setObjectName(QStringLiteral("workbenchBottomHost"));
  m_bottomLay = new QVBoxLayout(m_bottomHost);
  m_bottomLay->setContentsMargins(0, 0, 0, 0);
  m_bottomLay->setSpacing(0);
  m_bottomHost->setVisible(false);
  m_vSplit->addWidget(m_bottomHost);
  m_vSplit->setStretchFactor(0, 4);
  m_vSplit->setStretchFactor(1, 1);
  m_vSplit->setSizes({kCenterDefaultHeight, kBottomDefaultHeight});

  m_hSplit->addWidget(m_vSplit);

  m_inspector = new WorkbenchInspector(m_hSplit);
  m_inspector->setVisible(false);
  m_hSplit->addWidget(m_inspector);

  m_hSplit->setStretchFactor(0, 0);
  m_hSplit->setStretchFactor(1, 1);
  m_hSplit->setStretchFactor(2, 0);
  QSettings splitCfg(QStringLiteral("paleo"), QStringLiteral("paleo"));
  const int savedSide = splitCfg.contains(QStringLiteral("workbench/sidebarWidth"))
                            ? qBound(kSidebarMinWidth, splitCfg.value(QStringLiteral("workbench/sidebarWidth")).toInt(), kSidebarMaxWidth)
                            : kSidebarDefaultWidth;
  const int savedInsp = splitCfg.contains(QStringLiteral("workbench/inspectorWidth"))
                            ? qBound(kInspectorMinWidth, splitCfg.value(QStringLiteral("workbench/inspectorWidth")).toInt(), kInspectorMaxWidth)
                            : kInspectorDefaultWidth;
  m_hSplit->setSizes({savedSide, kCenterDefaultWidth, savedInsp});
  connect(m_hSplit, &QSplitter::splitterMoved, this, [this](int, int) {
    if (!m_hSplit) return;
    const auto sz = m_hSplit->sizes();
    if (sz.size() < 3) return;
    QSettings cfg(QStringLiteral("paleo"), QStringLiteral("paleo"));
    if (m_sidebar && !m_sidebar->isHidden() && sz[0] >= kSidebarMinWidth)
      cfg.setValue(QStringLiteral("workbench/sidebarWidth"), qBound(kSidebarMinWidth, sz[0], kSidebarMaxWidth));
    if (m_inspector && !m_inspector->isHidden() && sz[2] >= kInspectorMinWidth)
      cfg.setValue(QStringLiteral("workbench/inspectorWidth"), qBound(kInspectorMinWidth, sz[2], kInspectorMaxWidth));
  });

  body->addWidget(m_hSplit, 1);
  root->addLayout(body, 1);

  m_frameBridge = new WindowFrameBridge(m_hostWindow, this);
  if (m_hostWindow) {
    m_hostWindow->installEventFilter(this);
    connect(m_titleBar, &WorkbenchTitleBar::minimizeRequested, m_hostWindow, &QWidget::showMinimized);
    connect(m_titleBar, &WorkbenchTitleBar::maximizeToggleRequested, m_hostWindow, [this] {
      if (!m_hostWindow)
        return;
      if (m_hostWindow->isMaximized())
        m_hostWindow->showNormal();
      else
        m_hostWindow->showMaximized();
    });
    connect(m_titleBar, &WorkbenchTitleBar::closeRequested, m_hostWindow, &QWidget::close);
  }

  connect(m_activityBar, &WorkbenchActivityBar::moduleSelected, this, [this](const QString &mod) {
    selectModule(mod);
    emit moduleSelected(mod);
  });
  connect(m_activityBar, &WorkbenchActivityBar::sidebarToggleRequested, this, [this] {
    setSidebarVisible(!isSidebarVisible());
  });
  connect(m_sidebar, &WorkbenchSidebar::collapseRequested, this, [this] {
    setSidebarVisible(false);
  });
  connect(m_inspector, &WorkbenchInspector::closeRequested, this, [this] {
    setInspectorVisible(false);
  });
  connect(m_titleBar, &WorkbenchTitleBar::viewsRequested, this, [this] {
    if (isInspectorVisible() && m_inspector->currentTab() == WorkbenchInspector::ViewsTab) {
      setInspectorVisible(false);
    } else {
      setInspectorVisible(true);
      m_inspector->setCurrentTab(WorkbenchInspector::ViewsTab);
    }
  });
  connect(m_titleBar, &WorkbenchTitleBar::inspectorRequested, this, [this] {
    if (isInspectorVisible() && m_inspector->currentTab() == WorkbenchInspector::TaskTab) {
      setInspectorVisible(false);
    } else {
      setInspectorVisible(true);
      m_inspector->setCurrentTab(WorkbenchInspector::TaskTab);
    }
  });
  connect(m_titleBar, &WorkbenchTitleBar::tasksRequested, this,
          &WorkbenchShell::tasksCenterRequested);
  connect(m_titleBar, &WorkbenchTitleBar::agentRequested, this, [this] {
    setInspectorVisible(true);
    m_inspector->setCurrentTab(WorkbenchInspector::EvidenceTab);
  });
  connect(m_inspector, &WorkbenchInspector::taskSelected, this,
          [this](const QString &cmdId, const QString &title, bool openInsp) {
            emit taskRouteRequested(cmdId, title);
            m_inspector->setActiveTask(cmdId, title);
            if (openInsp) {
              setInspectorVisible(true);
              m_inspector->setCurrentTab(WorkbenchInspector::TaskTab);
            }
          });
  setActiveViewTracker(new paleo::workspace::ActiveViewTracker(this));
}

WorkbenchShell::~WorkbenchShell() = default;

paleo::workspace::ActiveViewTracker *WorkbenchShell::activeViewTracker() const {
  return m_activeViewTracker.data();
}

void WorkbenchShell::setActiveViewTracker(paleo::workspace::ActiveViewTracker *tracker) {
  if (m_activeViewTracker == tracker)
    return;
  QObject::disconnect(m_trackerActiveConn);
  paleo::workspace::ActiveViewTracker *previous = m_activeViewTracker.data();
  m_activeViewTracker = tracker;
  // 壳层自建且被替换掉的 tracker 不再驱动壳层，直接销毁以卸载其应用级事件过滤器与焦点连接，
  // 避免残留的旧 tracker 继续监听全局鼠标/焦点。外部传入的 tracker 不归壳层所有，不销毁。
  if (previous && previous != tracker && previous->parent() == this)
    delete previous;
  if (m_contextToolbar)
    m_contextToolbar->bindActiveViewTracker(tracker);
  if (!m_activeViewTracker)
    return;
  const auto syncInspector = [this](paleo::workspace::IPaleoView *view) {
    if (!m_inspector)
      return;
    if (!view) {
      // 活跃视图被清空，或激活的是仅注册 QWidget 的传统面板：恢复检查器默认标题，
      // 不保留上一个（可能已关闭）视图的标题。
      m_inspector->setTitleText(QString());
      m_inspector->setOutlineTabVisible(true);
      return;
    }
    const QString title = view->title();
    if (!title.isEmpty())
      m_inspector->setTitleText(title);
    m_inspector->setOutlineTabVisible(
        view->viewTypeId() != QLatin1String(paleo::workspace::ViewTypeIds::kMap2D));
  };
  m_trackerActiveConn = connect(
      m_activeViewTracker, &paleo::workspace::ActiveViewTracker::activeViewChanged, this,
      [this, syncInspector](const QString &viewId,
                            paleo::workspace::IPaleoView *view,
                            const QString &previousViewId) {
        syncInspector(view);
        emit activeViewChanged(viewId, view, previousViewId);
      });
  if (paleo::workspace::IPaleoView *current = m_activeViewTracker->activeView())
    syncInspector(current);
}

void WorkbenchShell::setCenterWidget(QWidget *widget) {
  if (m_centerWidget == widget)
    return;
  if (m_centerWidget) {
    m_centerViewportLay->removeWidget(m_centerWidget);
    m_centerWidget->hide();
  }
  m_centerWidget = widget;
  if (m_centerWidget) {
    m_centerWidget->setParent(m_centerViewportHost);
    m_centerViewportLay->addWidget(m_centerWidget, 1);
    m_centerWidget->show();
  }
}

void WorkbenchShell::addRightToolPanel(QWidget *panel) {
  if (!panel || !m_rightToolSplitter)
    return;
  for (const auto &existing : std::as_const(m_rightToolPanels)) {
    if (existing.data() == panel)
      return;
  }
  if (auto *dock = qobject_cast<QDockWidget *>(panel)) {
    dock->setFloating(false);
    dock->setFeatures(QDockWidget::DockWidgetClosable);
  }
  panel->setParent(m_rightToolSplitter);
  m_rightToolSplitter->addWidget(panel);
  panel->installEventFilter(this);
  m_rightToolPanels.append(panel);
  syncRightToolSplitter();
}

void WorkbenchShell::syncRightToolSplitter() {
  if (!m_rightToolSplitter)
    return;
  bool anyVisible = false;
  for (const auto &p : std::as_const(m_rightToolPanels)) {
    if (p && !p->isHidden()) {
      anyVisible = true;
      break;
    }
  }
  const bool show = !m_startupMode && anyVisible;
  m_rightToolSplitter->setVisible(show);
  if (show && !m_rightToolSplitterSized && m_centerHSplit) {
    m_rightToolSplitterSized = true;
    const int total = qMax(720, m_centerHSplit->width());
    const int toolW = 280;
    m_centerHSplit->setSizes({qMax(400, total - toolW), toolW});
  }
}

void WorkbenchShell::setBottomWidget(QWidget *widget) {
  if (m_bottomWidget == widget)
    return;
  if (m_bottomWidget) {
    m_bottomLay->removeWidget(m_bottomWidget);
    m_bottomWidget->hide();
  }
  m_bottomWidget = widget;
  if (m_bottomWidget) {
    m_bottomWidget->setParent(m_bottomHost);
    m_bottomLay->addWidget(m_bottomWidget, 1);
    m_bottomWidget->show();
  }
}

void WorkbenchShell::setBottomVisible(bool visible) {
  if (m_bottomHost)
    m_bottomHost->setVisible(visible);
  if (visible && m_bottomWidget)
    m_bottomWidget->show();
  if (visible && m_vSplit && m_vSplit->sizes().value(1) <= 0)
    m_vSplit->setSizes({kCenterDefaultHeight, kBottomDefaultHeight});
}

bool WorkbenchShell::isBottomVisible() const {
  return m_bottomHost && !m_bottomHost->isHidden();
}

void WorkbenchShell::setInspectorVisible(bool visible) {
  if (m_inspector)
    m_inspector->setVisible(visible);
}

bool WorkbenchShell::isInspectorVisible() const {
  return m_inspector && !m_inspector->isHidden();
}

void WorkbenchShell::setSidebarVisible(bool visible) {
  if (m_sidebar)
    m_sidebar->setVisible(visible);
  if (m_activityBar)
    m_activityBar->setSidebarExpanded(visible);
}

bool WorkbenchShell::isSidebarVisible() const {
  return m_sidebar && !m_sidebar->isHidden();
}

void WorkbenchShell::rebuildCommands(const WorkbenchCommandBridge &bridge) {
  m_titleBar->rebuildCommands(bridge);
  m_activityBar->rebuildCommands(bridge);
  m_contextToolbar->rebuildCommands(bridge);
  m_sidebar->rebuildCommands(bridge);
  m_inspector->rebuildCommands(bridge);
  m_frameBridge->refreshInteractiveWidgets();
}

void WorkbenchShell::syncCommandStates(const WorkbenchCommandBridge &bridge) {
  m_titleBar->syncCommandStates(bridge);
  m_contextToolbar->syncCommandStates(bridge);
  m_sidebar->syncCommandStates(bridge);
  m_inspector->syncCommandStates(bridge);
}

void WorkbenchShell::selectModule(const QString &moduleId) {
  m_activityBar->setActiveModule(moduleId);
  m_titleBar->setActiveModule(moduleId);
  m_sidebar->setActiveModule(moduleId);
  m_inspector->setActiveModule(moduleId);
  if (moduleId == QLatin1String("data") && !m_startupMode && !m_focusMode)
    setSidebarVisible(true);
  const bool showSpatial = moduleId != QLatin1String("correlation") &&
                           moduleId != QLatin1String("data");
  m_contextToolbar->setViewContext(m_activityBar->activeModule(), {}, showSpatial);
}

void WorkbenchShell::setStartupMode(bool startup) {
  if (m_startupMode == startup)
    return;
  m_startupMode = startup;
  if (startup) {
    m_contextToolbar->setVisible(false);
    setSidebarVisible(false);
    m_inspector->setVisible(false);
    m_bottomHost->setVisible(false);
    if (m_rightToolSplitter)
      m_rightToolSplitter->setVisible(false);
  } else {
    m_contextToolbar->setVisible(true);
    m_contextToolbar->setFocusMode(m_focusMode);
    if (!m_focusMode) {
      setSidebarVisible(true);
      syncRightToolSplitter();
    }
  }
}

void WorkbenchShell::setFocusMode(bool focused) {
  if (m_focusMode == focused)
    return;
  m_focusMode = focused;
  if (focused) {
    m_sidebarWasVisible = isSidebarVisible();
    m_inspectorWasVisible = isInspectorVisible();
    m_bottomWasVisible = isBottomVisible();
    m_activityBar->setVisible(false);
    m_contextToolbar->setVisible(!m_startupMode);
    m_contextToolbar->setFocusMode(true);
    setSidebarVisible(false);
    m_inspector->setVisible(false);
    m_bottomHost->setVisible(false);
  } else {
    m_activityBar->setVisible(true);
    m_contextToolbar->setVisible(!m_startupMode);
    m_contextToolbar->setFocusMode(false);
    setSidebarVisible(!m_startupMode && m_sidebarWasVisible);
    m_inspector->setVisible(!m_startupMode && m_inspectorWasVisible);
    m_bottomHost->setVisible(!m_startupMode && m_bottomWasVisible);
  }
}

void WorkbenchShell::attachWindowFrame() {
  const bool attached = m_frameBridge->attachTitleBar(
      m_titleBar, m_titleBar->minimizeButton(),
      m_titleBar->maximizeButton(), m_titleBar->closeButton());
  m_titleBar->setSystemButtonsVisible(attached);
  m_frameBridge->setDarkMode(PaleoTheme::currentTheme() == PaleoTheme::Theme::Dark);
}

void WorkbenchShell::applyTheme() {
  if (m_frameBridge) {
    m_frameBridge->setDarkMode(PaleoTheme::currentTheme() == PaleoTheme::Theme::Dark);
    m_frameBridge->refreshInteractiveWidgets();
  }
  const auto widgets = findChildren<QWidget *>();
  for (QWidget *w : widgets)
    w->update();
  update();
}

QSet<QString> WorkbenchShell::hostedCommandIds() const {
  QSet<QString> ids;
  const auto collect = [&ids](const QList<QAction *> &list) {
    for (const QAction *act : list) {
      const QString id = commandIdProperty(act);
      if (!id.isEmpty())
        ids.insert(id);
    }
  };
  collect(m_titleBar->surfaceActions());
  collect(m_activityBar->surfaceActions());
  collect(m_contextToolbar->surfaceActions());
  collect(m_sidebar->surfaceActions());
  collect(m_inspector->surfaceActions());
  return ids;
}

bool WorkbenchShell::eventFilter(QObject *watched, QEvent *event) {
  if (watched == m_hostWindow && event && event->type() == QEvent::WindowStateChange)
    m_titleBar->setWindowMaximized(m_hostWindow->isMaximized());
  if (event && (event->type() == QEvent::Show || event->type() == QEvent::Hide ||
                event->type() == QEvent::ShowToParent || event->type() == QEvent::HideToParent)) {
    for (const auto &p : std::as_const(m_rightToolPanels)) {
      if (p.data() == watched) {
        syncRightToolSplitter();
        break;
      }
    }
  }
  return QWidget::eventFilter(watched, event);
}

} // namespace paleo::chrome

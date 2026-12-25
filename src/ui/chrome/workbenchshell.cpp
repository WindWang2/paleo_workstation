// 层：视图
#include "workbenchshell.h"

#include "windowframebridge.h"
#include "workbenchactivitybar.h"
#include "workbenchcontexttoolbar.h"
#include "workbenchinspector.h"
#include "workbenchsidebar.h"
#include "workbenchtitlebar.h"

#include "ui/paleotheme.h"

#include <QAction>
#include <QEvent>
#include <QHBoxLayout>
#include <QSettings>
#include <QSplitter>
#include <QVBoxLayout>

namespace paleo::chrome {
namespace {

constexpr int kSidebarDefaultWidth = 240;
constexpr int kInspectorDefaultWidth = 320;
constexpr int kCenterDefaultWidth = 880;
constexpr int kCenterDefaultHeight = 640;
constexpr int kBottomDefaultHeight = 180;

std::optional<ShellMode> g_shellModeOverride;

bool isTruthyEnv(const QString &value) {
  const QString v = value.trimmed().toLower();
  return v == QLatin1String("1") || v == QLatin1String("true") ||
         v == QLatin1String("on") || v == QLatin1String("workbench") ||
         v == QLatin1String("new");
}

bool isFalsyEnv(const QString &value) {
  const QString v = value.trimmed().toLower();
  return v == QLatin1String("0") || v == QLatin1String("false") ||
         v == QLatin1String("off") || v == QLatin1String("classic") ||
         v == QLatin1String("ribbon");
}

} // namespace

ShellMode configuredShellMode() {
  if (g_shellModeOverride.has_value())
    return *g_shellModeOverride;
  if (qEnvironmentVariableIsSet("PALEO_WORKBENCH_SHELL")) {
    const QString env = qEnvironmentVariable("PALEO_WORKBENCH_SHELL");
    if (isTruthyEnv(env))
      return ShellMode::Workbench;
    if (isFalsyEnv(env))
      return ShellMode::ClassicRibbon;
  }
  const QSettings s(QStringLiteral("paleo"), QStringLiteral("paleo"));
  const QString mode = s.value(QStringLiteral("ui/shell/mode"),
                               QStringLiteral("classic")).toString().trimmed().toLower();
  return mode == QLatin1String("workbench") ? ShellMode::Workbench : ShellMode::ClassicRibbon;
}

bool isWorkbenchShellEnabled() {
  return configuredShellMode() == ShellMode::Workbench;
}

void setShellModeOverrideForTesting(std::optional<ShellMode> mode) {
  g_shellModeOverride = mode;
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
  m_hSplit->setHandleWidth(t.spacingXs);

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
  m_hSplit->setSizes({kSidebarDefaultWidth, kCenterDefaultWidth, kInspectorDefaultWidth});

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
  connect(m_inspector, &WorkbenchInspector::closeRequested, this, [this] {
    setInspectorVisible(false);
  });
  connect(m_titleBar, &WorkbenchTitleBar::tasksRequested, this, [this] {
    setInspectorVisible(true);
    m_inspector->setCurrentTab(WorkbenchInspector::TaskTab);
  });
  connect(m_titleBar, &WorkbenchTitleBar::agentRequested, this, [this] {
    setInspectorVisible(true);
    m_inspector->setCurrentTab(WorkbenchInspector::EvidenceTab);
  });
  connect(m_sidebar, &WorkbenchSidebar::taskSelected, this,
          [this](const QString &cmdId, const QString &title, bool openInsp) {
            emit taskRouteRequested(cmdId, title);
            m_inspector->setActiveTask(cmdId, title);
            if (openInsp) {
              setInspectorVisible(true);
              m_inspector->setCurrentTab(WorkbenchInspector::TaskTab);
            }
          });
}

WorkbenchShell::~WorkbenchShell() = default;

void WorkbenchShell::setCenterWidget(QWidget *widget) {
  if (m_centerWidget == widget)
    return;
  if (m_centerWidget) {
    m_centerLay->removeWidget(m_centerWidget);
    m_centerWidget->hide();
  }
  m_centerWidget = widget;
  if (m_centerWidget) {
    m_centerWidget->setParent(m_centerHost);
    m_centerLay->addWidget(m_centerWidget, 1);
    m_centerWidget->show();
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
}

bool WorkbenchShell::isSidebarVisible() const {
  return m_sidebar && !m_sidebar->isHidden();
}

void WorkbenchShell::rebuildCommands(const WorkbenchCommandBridge &bridge) {
  m_titleBar->rebuildCommands(bridge);
  m_activityBar->rebuildCommands(bridge);
  m_contextToolbar->rebuildCommands(bridge);
  m_sidebar->rebuildCommands(bridge);
  m_inspector->setCommandBridge(bridge);
  m_frameBridge->refreshInteractiveWidgets();
}

void WorkbenchShell::syncCommandStates(const WorkbenchCommandBridge &bridge) {
  m_titleBar->syncCommandStates(bridge);
  m_contextToolbar->syncCommandStates(bridge);
  m_sidebar->syncCommandStates(bridge);
  m_inspector->setCommandBridge(bridge);
}

void WorkbenchShell::selectModule(const QString &moduleId) {
  m_activityBar->setActiveModule(moduleId);
  m_sidebar->setActiveModule(moduleId);
  if (!m_startupMode && !m_focusMode)
    m_sidebar->setVisible(true);
  const bool showSpatial = moduleId != QLatin1String("correlation");
  m_contextToolbar->setViewContext(m_activityBar->activeModule(), {}, showSpatial);
}

void WorkbenchShell::setStartupMode(bool startup) {
  if (m_startupMode == startup)
    return;
  m_startupMode = startup;
  if (startup) {
    m_contextToolbar->setVisible(false);
    m_sidebar->setVisible(false);
    m_inspector->setVisible(false);
    m_bottomHost->setVisible(false);
  } else if (!m_focusMode) {
    m_contextToolbar->setVisible(true);
    m_sidebar->setVisible(true);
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
    m_contextToolbar->setVisible(false);
    m_sidebar->setVisible(false);
    m_inspector->setVisible(false);
    m_bottomHost->setVisible(false);
  } else {
    m_activityBar->setVisible(true);
    m_contextToolbar->setVisible(!m_startupMode);
    m_sidebar->setVisible(!m_startupMode && m_sidebarWasVisible);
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
  return ids;
}

bool WorkbenchShell::eventFilter(QObject *watched, QEvent *event) {
  if (watched == m_hostWindow && event && event->type() == QEvent::WindowStateChange)
    m_titleBar->setWindowMaximized(m_hostWindow->isMaximized());
  return QWidget::eventFilter(watched, event);
}

} // namespace paleo::chrome

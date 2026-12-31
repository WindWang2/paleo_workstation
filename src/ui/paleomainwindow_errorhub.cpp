// 层：视图
// paleomainwindow_errorhub — 错误呈现域（方向 64，方向 83 自成 TU）：错误历史
// dock（buildPageDocks 调用）、状态栏错误胶囊与 ErrorHub 计数同步
// （buildStatusBar 调用）、attachErrorHub/showErrorHistory 装配入口（自
// paleomainwindow_attach_shell.cpp 移入——ErrorHub 装配面独立可测）。
// ErrorHub 由 AppContext 持有并 installGlobal；这里只把呈现层与历史面板挂到
// 本窗口（视图层不持有服务生命周期）。
#include "paleomainwindow.h"
#include "paleomainwindow_impl.h"

#include "paleoicons.h" // 状态胶囊图标（方向 83 拆 TU 后 include 自带；MSVC 非 unity 链缺此头即 C2653）
#include "chrome/workbenchshell.h"
#include "docking/shellwidgetregistry.h"
#include "notifications/errorhistorypanel.h"
#include "notifications/notificationcenter.h"
#include "workspacedockdocuments.h"
#include "../services/errorhub.h"

#include <QFrame>
#include <QStatusBar>
#include <QTabWidget>
#include <QToolButton>
#include <QIcon>
#include <QStyle>

// 状态栏错误胶囊（点击唤出错误历史面板）+ ErrorHub 计数同步。原 buildShell
// 的两段（状态钮 960-975 / hub 同步 1013-1029）合并入本函数：两段间原有的
// 工程打开进度接线（buildStatusBar 尾段）涉及对象互不相同，连接序变化无
// 行为影响（记 ledger/PR body）。
void PaleoMainWindow::wireErrorHubStatus()
{
  auto *errorSep = new QFrame(this);
  errorSep->setObjectName(QStringLiteral("statusErrorSeparator"));
  errorSep->setProperty("statusSeparator", true);
  errorSep->setFixedSize(1, 12);
  errorSep->setVisible(false);
  statusBar()->addPermanentWidget(errorSep);

  // 错误历史状态栏诊断入口（统一单色矢量警告图标 + 语义色）
  m_impl->m_statusErrorBtn = new QToolButton(this);
  m_impl->m_statusErrorBtn->setObjectName(QStringLiteral("statusErrorHistoryButton"));
  QIcon errorIcon = PaleoIcons::shellIcon(QStringLiteral("misc/warning"), 14);
  if (errorIcon.isNull() || errorIcon.pixmap(14, 14).isNull())
    errorIcon = style()->standardIcon(QStyle::SP_MessageBoxWarning);
  m_impl->m_statusErrorBtn->setIcon(errorIcon);
  m_impl->m_statusErrorBtn->setIconSize(QSize(14, 14));
  m_impl->m_statusErrorBtn->setFixedHeight(20);
  m_impl->m_statusErrorBtn->setProperty("statusTone", QStringLiteral("warning"));
  m_impl->m_statusErrorBtn->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
  m_impl->m_statusErrorBtn->setAutoRaise(true);
  m_impl->m_statusErrorBtn->setCursor(Qt::PointingHandCursor);
  m_impl->m_statusErrorBtn->setVisible(false);
  connect(m_impl->m_statusErrorBtn, &QToolButton::clicked, this, &PaleoMainWindow::showErrorHistory);
  statusBar()->addPermanentWidget(m_impl->m_statusErrorBtn);

  // 方向76：徽标与错误历史同源，订阅全局 ErrorHub。未装配时 global()
  // 为空，徽标保持隐藏。计数是环形历史条数。
  if (ErrorHub *hub = ErrorHub::global()) {
    const auto syncErrorStatus = [this, hub, errorSep] {
      if (!m_impl->m_statusErrorBtn)
        return;
      const int count = hub->size();
      if (count <= 0) {
        errorSep->setVisible(false);
        m_impl->m_statusErrorBtn->setVisible(false);
      } else {
        errorSep->setVisible(true);
        m_impl->m_statusErrorBtn->setVisible(true);
        // R6 #860：带文字说明，不再只显示无标识的数字。
        m_impl->m_statusErrorBtn->setText(tr("%1 条错误/警告").arg(count));
        m_impl->m_statusErrorBtn->setToolTip(tr("错误与警告历史（共 %1 条记录），点击查看").arg(count));
      }
    };
    connect(hub, &ErrorHub::errorRaised, this,
            [syncErrorStatus](const ErrorHub::Entry &, bool) { syncErrorStatus(); });
    connect(hub, &ErrorHub::historyCleared, this, syncErrorStatus);
    syncErrorStatus();
  }
}

QAction *PaleoMainWindow::errorHistoryAction() const
{
  return m_impl->m_errorHistoryPanelDock ? m_impl->m_errorHistoryPanelDock->toggleViewAction() : nullptr;
}

// 方向64：错误呈现接线。幂等（已接则忽略）。
void PaleoMainWindow::attachErrorHub(ErrorHub *hub)
{
  if (!hub || m_impl->m_notifications)
    return;
  m_impl->m_notifications = new NotificationCenter(this, hub);
  m_impl->m_notifications->setStatusBar(statusBar());
  if (auto *bottomTabs = paleo::docking::ShellWidgetRegistry::findIn<QTabWidget>(
          this, QStringLiteral("bottomTabs"))) {
    auto *panel = new ErrorHistoryPanel(hub, bottomTabs);
    bottomTabs->addTab(panel, tr("错误历史"));
    return;
  }
  auto *panel = new ErrorHistoryPanel(hub, this);
  m_impl->m_errorHistoryPanelDock = new PaleoDockWidget(tr("错误历史"), this);
  m_impl->m_errorHistoryPanelDock->setObjectName(QStringLiteral("errorHistoryDock"));
  m_impl->m_errorHistoryPanelDock->setWidget(panel);
  addDockWidget(Qt::BottomDockWidgetArea, m_impl->m_errorHistoryPanelDock);
  m_impl->m_errorHistoryPanelDock->hide(); // 按需唤出（布局与面板菜单 / showErrorHistory）
  if (m_impl->m_workspaceDocuments)
    m_impl->m_workspaceDocuments->registerDockDocument(m_impl->m_errorHistoryPanelDock);
}

void PaleoMainWindow::showErrorHistory()
{
  if (auto *bottomTabs = paleo::docking::ShellWidgetRegistry::findIn<QTabWidget>(
          this, QStringLiteral("bottomTabs"))) {
    if (auto *panel = bottomTabs->findChild<ErrorHistoryPanel *>(
            QStringLiteral("errorHistoryPanel"))) {
      bottomTabs->setCurrentWidget(panel);
      if (m_impl->m_workbenchShell)
        m_impl->m_workbenchShell->setBottomVisible(true);
      return;
    }
  }
  if (!m_impl->m_errorHistoryPanelDock)
    return;
  if (m_impl->m_workspaceDocuments && m_impl->m_workspaceDocuments->isNativeDockMode()) {
    WorkspaceDockDocuments::open(this, m_impl->m_errorHistoryPanelDock);
    return;
  }
  m_impl->m_errorHistoryPanelDock->show();
  m_impl->m_errorHistoryPanelDock->raise();
  m_impl->m_errorHistoryPanelDock->activateWindow();
}

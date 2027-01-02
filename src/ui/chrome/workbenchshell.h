// 层：视图
#pragma once

#include "chromeprimitives.h"

#include <QMetaObject>
#include <QPointer>
#include <QSet>
#include <QString>

class QSplitter;
class QVBoxLayout;

namespace paleo::workspace {
class ActiveViewTracker;
class IPaleoView;
} // namespace paleo::workspace

namespace paleo::chrome {

class WindowFrameBridge;
class WorkbenchActivityBar;
class WorkbenchContextToolbar;
class WorkbenchInspector;
class WorkbenchSidebar;
class WorkbenchTitleBar;

enum class ShellMode { Workbench };

PALEO_UI_KIT_EXPORT ShellMode configuredShellMode();
PALEO_UI_KIT_EXPORT bool isWorkbenchShellEnabled();

class PALEO_UI_KIT_EXPORT WorkbenchShell final : public QWidget {
  Q_OBJECT
public:
  explicit WorkbenchShell(QWidget *hostWindow, QWidget *parent = nullptr);
  ~WorkbenchShell() override;

  WorkbenchTitleBar *titleBar() const { return m_titleBar; }
  WorkbenchContextToolbar *contextToolbar() const { return m_contextToolbar; }
  WorkbenchActivityBar *activityBar() const { return m_activityBar; }
  WorkbenchSidebar *sidebar() const { return m_sidebar; }
  WorkbenchInspector *inspector() const { return m_inspector; }
  WindowFrameBridge *frameBridge() const { return m_frameBridge; }
  paleo::workspace::ActiveViewTracker *activeViewTracker() const;
  void setActiveViewTracker(paleo::workspace::ActiveViewTracker *tracker);

  void setCenterWidget(QWidget *widget);
  void setBottomWidget(QWidget *widget);
  void addRightToolPanel(QWidget *panel);
  void setBottomVisible(bool visible);
  bool isBottomVisible() const;
  void setInspectorVisible(bool visible);
  bool isInspectorVisible() const;
  void setSidebarVisible(bool visible);
  bool isSidebarVisible() const;

  void rebuildCommands(const WorkbenchCommandBridge &bridge);
  void syncCommandStates(const WorkbenchCommandBridge &bridge);
  void selectModule(const QString &moduleId);
  void setStartupMode(bool startup);
  void setFocusMode(bool focused);
  bool isFocusMode() const { return m_focusMode; }
  void attachWindowFrame();
  void applyTheme();

  QSet<QString> hostedCommandIds() const;

signals:
  void moduleSelected(const QString &moduleId);
  void taskRouteRequested(const QString &commandId, const QString &title);
  void tasksCenterRequested();
  // 仅用户经标题栏「检查器」/检查器关闭按钮改变显隐时发射（程序化显隐不发）。
  void inspectorUserVisibilityChanged(bool visible);
  void activeViewChanged(const QString &viewId,
                         paleo::workspace::IPaleoView *view,
                         const QString &previousViewId);

protected:
  bool eventFilter(QObject *watched, QEvent *event) override;

private:
  void syncRightToolSplitter();

  QPointer<QWidget> m_hostWindow;
  QPointer<paleo::workspace::ActiveViewTracker> m_activeViewTracker;
  QMetaObject::Connection m_trackerActiveConn;
  WindowFrameBridge *m_frameBridge = nullptr;
  WorkbenchTitleBar *m_titleBar = nullptr;
  WorkbenchContextToolbar *m_contextToolbar = nullptr;
  WorkbenchActivityBar *m_activityBar = nullptr;
  WorkbenchSidebar *m_sidebar = nullptr;
  WorkbenchInspector *m_inspector = nullptr;
  QSplitter *m_hSplit = nullptr;
  QSplitter *m_vSplit = nullptr;
  QWidget *m_centerHost = nullptr;
  QVBoxLayout *m_centerLay = nullptr;
  QSplitter *m_centerHSplit = nullptr;
  QWidget *m_centerViewportHost = nullptr;
  QVBoxLayout *m_centerViewportLay = nullptr;
  QSplitter *m_rightToolSplitter = nullptr;
  QList<QPointer<QWidget>> m_rightToolPanels;
  bool m_rightToolSplitterSized = false;
  QWidget *m_bottomHost = nullptr;
  QVBoxLayout *m_bottomLay = nullptr;
  QPointer<QWidget> m_centerWidget;
  QPointer<QWidget> m_bottomWidget;
  bool m_startupMode = false;
  bool m_focusMode = false;
  bool m_sidebarWasVisible = true;
  bool m_inspectorWasVisible = false;
  bool m_bottomWasVisible = false;
};

} // namespace paleo::chrome

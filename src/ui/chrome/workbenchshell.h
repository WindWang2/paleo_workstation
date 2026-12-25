// 层：视图
#pragma once

#include "chromeprimitives.h"

#include <QPointer>
#include <QSet>
#include <QString>

#include <optional>

class QSplitter;
class QVBoxLayout;

namespace paleo::chrome {

class WindowFrameBridge;
class WorkbenchActivityBar;
class WorkbenchContextToolbar;
class WorkbenchInspector;
class WorkbenchSidebar;
class WorkbenchTitleBar;

enum class ShellMode { ClassicRibbon, Workbench };

PALEO_UI_KIT_EXPORT ShellMode configuredShellMode();
PALEO_UI_KIT_EXPORT bool isWorkbenchShellEnabled();
PALEO_UI_KIT_EXPORT void setShellModeOverrideForTesting(std::optional<ShellMode> mode);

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

  void setCenterWidget(QWidget *widget);
  void setBottomWidget(QWidget *widget);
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

protected:
  bool eventFilter(QObject *watched, QEvent *event) override;

private:
  QPointer<QWidget> m_hostWindow;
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

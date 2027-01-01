// 层：视图
#pragma once

#include "chromeprimitives.h"

#include <QHash>
#include <QList>
#include <QPointer>
#include <QString>

class QAction;
class QLabel;
class QLineEdit;
class QMenu;
class QToolButton;
class QHBoxLayout;

namespace paleo::chrome {

class PALEO_UI_KIT_EXPORT WorkbenchTitleBar final : public ChromePanel {
  Q_OBJECT
public:
  explicit WorkbenchTitleBar(QWidget *parent = nullptr);

  void rebuildCommands(const WorkbenchCommandBridge &bridge);
  void syncCommandStates(const WorkbenchCommandBridge &bridge);

  void setProjectTitle(const QString &projectName, bool modified, bool readOnly);
  void setActiveModule(const QString &moduleId);
  void setLayoutPresets(const QList<QPair<QString, QString>> &presets);
  void setWorkspaceLayoutPresets(const QList<QPair<QString, QString>> &presets);
  void embedLocatorWidget(QWidget *locator);
  void setOnlineBasemapMenu(QMenu *menu);
  void setSystemButtonsVisible(bool visible);
  void setWindowMaximized(bool maximized);
  void setSearchFocus();

  QWidget *dragArea() const { return m_dragArea; }
  QAbstractButton *minimizeButton() const { return m_minBtn; }
  QAbstractButton *maximizeButton() const { return m_maxBtn; }
  QAbstractButton *closeButton() const { return m_closeBtn; }
  QList<QAction *> surfaceActions() const { return m_actions; }
  QList<QMenu *> hostedMenus() const;

signals:
  void viewsRequested();
  void inspectorRequested();
  void tasksRequested();
  void agentRequested();
  void layoutPresetRequested(const QString &presetId);
  void workspaceLayoutPresetRequested(const QString &presetId);
  void expandCompositeRequested();
  void saveLayoutRequested();
  void restoreLayoutRequested();
  void resetLayoutRequested();
  void themeToggleRequested();
  void searchRequested();
  void minimizeRequested();
  void maximizeToggleRequested();
  void closeRequested();

private:
  void populateProjectMenu(QMenu *menu, const WorkbenchCommandBridge &bridge);
  void populateLayoutMenu(QMenu *menu, const WorkbenchCommandBridge &bridge);

  QToolButton *m_projectBtn = nullptr;
  QMenu *m_projectMenu = nullptr;
  QPointer<QMenu> m_basemapMenu;
  QPointer<QMenu> m_basemapMirrorMenu;
  QLabel *m_unsavedLabel = nullptr;
  QWidget *m_dragArea = nullptr;
  QWidget *m_searchSlot = nullptr;
  QHBoxLayout *m_searchLay = nullptr;
  QLineEdit *m_searchPlaceholder = nullptr;
  QPointer<QWidget> m_embeddedLocator;
  QHBoxLayout *m_quickLay = nullptr;
  QToolButton *m_layoutBtn = nullptr;
  QToolButton *m_inspectorBtn = nullptr;
  QMenu *m_layoutMenu = nullptr;
  QToolButton *m_themeBtn = nullptr;
  ChromeSysButton *m_minBtn = nullptr;
  ChromeSysButton *m_maxBtn = nullptr;
  ChromeSysButton *m_closeBtn = nullptr;
  QList<QAction *> m_actions;
  QHash<QString, QAction *> m_actionById;
  QList<QPair<QString, QString>> m_layoutPresets;
  QList<QPair<QString, QString>> m_workspaceLayoutPresets;
  WorkbenchCommandBridge m_bridge;
};

} // namespace paleo::chrome

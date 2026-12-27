// 层：视图
#pragma once

#include "chromeprimitives.h"

#include <QHash>
#include <QList>
#include <QString>

class QAction;
class QButtonGroup;
class QMenu;

namespace paleo::chrome {

class PALEO_UI_KIT_EXPORT WorkbenchActivityBar final : public ChromePanel {
  Q_OBJECT
public:
  explicit WorkbenchActivityBar(QWidget *parent = nullptr);

  void rebuildCommands(const WorkbenchCommandBridge &bridge);
  void setActiveModule(const QString &moduleId);
  QString activeModule() const { return m_activeModule; }
  void setHelpMenu(QMenu *menu);
  void setSidebarExpanded(bool expanded);
  QList<QAction *> surfaceActions() const { return m_actions; }

signals:
  void moduleSelected(const QString &moduleId);
  void sidebarToggleRequested();
  void settingsRequested();
  void helpRequested();

private:
  QButtonGroup *m_group = nullptr;
  QHash<QString, QAbstractButton *> m_buttons;
  QHash<QString, QAction *> m_commandActions;
  QList<QAction *> m_actions;
  QAbstractButton *m_sidebarToggleBtn = nullptr;
  QAbstractButton *m_helpBtn = nullptr;
  QMenu *m_helpMenu = nullptr;
  QString m_activeModule = QStringLiteral("data");
  WorkbenchCommandBridge m_bridge;
};

} // namespace paleo::chrome

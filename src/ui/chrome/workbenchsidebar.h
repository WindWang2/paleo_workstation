// 层：视图
#pragma once

#include "chromeprimitives.h"

#include <QHash>
#include <QList>
#include <QPointer>
#include <QString>

class QAction;
class QHBoxLayout;
class QLabel;
class QListWidgetItem;
class QMenu;
class QStackedWidget;
class QToolButton;
class QVBoxLayout;

namespace paleo::chrome {

class PALEO_UI_KIT_EXPORT WorkbenchSidebar final : public ChromePanel {
  Q_OBJECT
public:
  explicit WorkbenchSidebar(QWidget *parent = nullptr);

  void rebuildCommands(const WorkbenchCommandBridge &bridge);
  void syncCommandStates(const WorkbenchCommandBridge &bridge);
  void setActiveModule(const QString &moduleId);
  QString activeModule() const { return m_activeModule; }

  void setDataListWidget(QWidget *widget);
  void setViewsWidget(QWidget *widget);
  void setOutlineWidget(QWidget *widget) { setViewsWidget(widget); }
  QList<QAction *> surfaceActions() const { return m_actions; }

signals:
  void taskSelected(const QString &commandId, const QString &title, bool openInspector);

private:
  int moduleIndex(const QString &moduleId) const;
  void rebuildHeaderActions(const WorkbenchCommandBridge &bridge);
  void rebuildModulePages(const WorkbenchCommandBridge &bridge);
  void applyTaskItemState(QListWidgetItem *item);

  QLabel *m_titleLabel = nullptr;
  QWidget *m_headerActionsHost = nullptr;
  QHBoxLayout *m_headerActionsLay = nullptr;
  QToolButton *m_importBtn = nullptr;
  QMenu *m_importMenu = nullptr;
  QStackedWidget *m_moduleStack = nullptr;
  QWidget *m_dataListSlot = nullptr;
  QVBoxLayout *m_dataListLay = nullptr;
  QVBoxLayout *m_viewsLay = nullptr;
  QPointer<QWidget> m_dataListWidget;
  QPointer<QWidget> m_viewsWidget;
  QHash<QString, QWidget *> m_pages;
  QHash<QString, QVBoxLayout *> m_taskListLays;
  QList<QListWidgetItem *> m_taskItems;
  QList<QAction *> m_actions;
  QList<QAction *> m_dataListActions;
  WorkbenchCommandBridge m_bridge;
  QString m_activeModule = QStringLiteral("data");
};

} // namespace paleo::chrome

// 层：视图
#pragma once

#include "chromeprimitives.h"

#include <QList>
#include <QPointer>
#include <QString>

class QAction;
class QHBoxLayout;
class QLabel;
class QMenu;
class QToolButton;
class QVBoxLayout;

namespace paleo::chrome {

// 常驻左侧「工区数据」侧栏：在所有工作流模块下都可直接访问，支持一键收起/展开。
class PALEO_UI_KIT_EXPORT WorkbenchSidebar final : public ChromePanel {
  Q_OBJECT
public:
  explicit WorkbenchSidebar(QWidget *parent = nullptr);

  void rebuildCommands(const WorkbenchCommandBridge &bridge);
  void syncCommandStates(const WorkbenchCommandBridge &bridge);
  void setActiveModule(const QString &moduleId);
  QString activeModule() const { return m_activeModule; }

  void setDataListWidget(QWidget *widget);
  QList<QAction *> surfaceActions() const { return m_actions; }

signals:
  void collapseRequested();

private:
  void rebuildHeaderActions(const WorkbenchCommandBridge &bridge);

  QLabel *m_titleLabel = nullptr;
  QWidget *m_headerActionsHost = nullptr;
  QHBoxLayout *m_headerActionsLay = nullptr;
  QToolButton *m_importBtn = nullptr;
  QMenu *m_importMenu = nullptr;
  QToolButton *m_collapseBtn = nullptr;
  QWidget *m_dataListSlot = nullptr;
  QVBoxLayout *m_dataListLay = nullptr;
  QPointer<QWidget> m_dataListWidget;
  QList<QAction *> m_actions;
  QList<QAction *> m_dataListActions;
  WorkbenchCommandBridge m_bridge;
  QString m_activeModule = QStringLiteral("data");
};

} // namespace paleo::chrome

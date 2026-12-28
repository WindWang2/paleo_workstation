// 层：视图
#pragma once

#include "chromeprimitives.h"

#include <QHash>
#include <QList>
#include <QPointer>
#include <QString>

class QAction;
class QLabel;
class QListWidgetItem;
class QPushButton;
class QStackedWidget;
class QTabWidget;
class QVBoxLayout;

namespace paleo::chrome {

class PALEO_UI_KIT_EXPORT IInspectorProvider {
public:
  virtual ~IInspectorProvider();
  virtual QWidget *inspectorWidget() = 0;
  virtual QString title() const = 0;
};

class PALEO_UI_KIT_EXPORT WorkbenchInspector final : public ChromePanel {
  Q_OBJECT
public:
  enum TabIndex {
    ViewsTab = 0,
    TaskTab = 1,
    PropertiesTab = 2,
    EvidenceTab = 3,
    OutlineTab = 4
  };

  explicit WorkbenchInspector(QWidget *parent = nullptr);

  void setTitleText(const QString &title);
  void setCurrentTab(TabIndex tab);
  TabIndex currentTab() const;

  void setViewsWidget(QWidget *widget);
  void setPropertiesWidget(QWidget *widget);
  void setInspectorProvider(IInspectorProvider *provider);
  IInspectorProvider *inspectorProvider() const { return m_inspectorProvider; }
  void setTaskParamsWidget(QWidget *widget);
  void setEvidenceWidget(QWidget *widget);
  void setOutlineWidget(QWidget *widget);
  void setOutlineTabVisible(bool visible);
  void setActiveModule(const QString &moduleId);
  QString activeModule() const { return m_activeModule; }
  void rebuildCommands(const WorkbenchCommandBridge &bridge);
  void syncCommandStates(const WorkbenchCommandBridge &bridge);
  void setActiveTask(const QString &commandId, const QString &title);
  void setCommandBridge(const WorkbenchCommandBridge &bridge);
  void syncTaskButtonState();

  QPushButton *runButton() const { return m_runBtn; }
  QList<QAction *> surfaceActions() const { return m_actions; }

protected:
  bool eventFilter(QObject *watched, QEvent *event) override;

signals:
  void closeRequested();
  void taskSelected(const QString &commandId, const QString &title, bool openInspector);
  void taskRunRequested(const QString &commandId);

private:
  int moduleIndex(const QString &moduleId) const;
  void rebuildTaskLists(const WorkbenchCommandBridge &bridge);
  void applyTaskItemState(QListWidgetItem *item);
  void syncTaskParamsGeometry();
  QLabel *m_titleLabel = nullptr;
  QTabWidget *m_tabs = nullptr;
  QVBoxLayout *m_viewsLay = nullptr;
  QVBoxLayout *m_propsLay = nullptr;
  QStackedWidget *m_taskStack = nullptr;
  QHash<QString, QVBoxLayout *> m_taskListLays;
  QHash<QString, QWidget *> m_taskPages;
  QList<QListWidgetItem *> m_taskItems;
  QList<QAction *> m_actions;
  QWidget *m_taskHost = nullptr;
  QVBoxLayout *m_taskLay = nullptr;
  QVBoxLayout *m_evidenceLay = nullptr;
  QVBoxLayout *m_outlineLay = nullptr;
  QLabel *m_taskTitleLabel = nullptr;
  QPushButton *m_runBtn = nullptr;
  QString m_activeModule = QStringLiteral("data");
  QString m_activeTaskCommandId;
  WorkbenchCommandBridge m_bridge;
  QPointer<QWidget> m_viewsWidget;
  QPointer<QWidget> m_propsWidget;
  IInspectorProvider *m_inspectorProvider = nullptr;
  QPointer<QWidget> m_taskParamsWidget;
  QPointer<QWidget> m_evidenceWidget;
  QPointer<QWidget> m_outlineWidget;
};

} // namespace paleo::chrome

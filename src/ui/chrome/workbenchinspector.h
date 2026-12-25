// 层：视图
#pragma once

#include "chromeprimitives.h"

#include <QPointer>
#include <QString>

class QLabel;
class QPushButton;
class QScrollArea;
class QTabWidget;
class QVBoxLayout;

namespace paleo::chrome {

class PALEO_UI_KIT_EXPORT WorkbenchInspector final : public ChromePanel {
  Q_OBJECT
public:
  enum TabIndex {
    PropertiesTab = 0,
    TaskTab = 1,
    EvidenceTab = 2
  };

  explicit WorkbenchInspector(QWidget *parent = nullptr);

  void setTitleText(const QString &title);
  void setCurrentTab(TabIndex tab);
  TabIndex currentTab() const;

  void setPropertiesWidget(QWidget *widget);
  void setTaskParamsWidget(QWidget *widget);
  void setEvidenceWidget(QWidget *widget);
  void setActiveTask(const QString &commandId, const QString &title);
  void setCommandBridge(const WorkbenchCommandBridge &bridge);
  void syncTaskButtonState();

  QPushButton *runButton() const { return m_runBtn; }

signals:
  void closeRequested();
  void taskRunRequested(const QString &commandId);

protected:
  bool eventFilter(QObject *watched, QEvent *event) override;

private:
  void syncTaskParamsSize();

  QLabel *m_titleLabel = nullptr;
  QTabWidget *m_tabs = nullptr;
  QVBoxLayout *m_propsLay = nullptr;
  QScrollArea *m_taskScroll = nullptr;
  QVBoxLayout *m_evidenceLay = nullptr;
  QLabel *m_taskTitleLabel = nullptr;
  QPushButton *m_runBtn = nullptr;
  QString m_activeTaskCommandId;
  WorkbenchCommandBridge m_bridge;
  QPointer<QWidget> m_propsWidget;
  QPointer<QWidget> m_taskParamsWidget;
  QPointer<QWidget> m_evidenceWidget;
  bool m_syncingTaskSize = false;
};

} // namespace paleo::chrome

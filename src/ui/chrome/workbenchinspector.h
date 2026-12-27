// 层：视图
#pragma once

#include "chromeprimitives.h"

#include <QPointer>
#include <QString>

class QLabel;
class QPushButton;
class QTabWidget;
class QVBoxLayout;

namespace paleo::chrome {

class PALEO_UI_KIT_EXPORT WorkbenchInspector final : public ChromePanel {
  Q_OBJECT
public:
  enum TabIndex {
    PropertiesTab = 0,
    TaskTab = 1,
    EvidenceTab = 2,
    OutlineTab = 3
  };

  explicit WorkbenchInspector(QWidget *parent = nullptr);

  void setTitleText(const QString &title);
  void setCurrentTab(TabIndex tab);
  TabIndex currentTab() const;

  void setPropertiesWidget(QWidget *widget);
  void setTaskParamsWidget(QWidget *widget);
  void setEvidenceWidget(QWidget *widget);
  void setOutlineWidget(QWidget *widget);
  void setOutlineTabVisible(bool visible);
  void setActiveTask(const QString &commandId, const QString &title);
  void setCommandBridge(const WorkbenchCommandBridge &bridge);
  void syncTaskButtonState();

  QPushButton *runButton() const { return m_runBtn; }

protected:
  bool eventFilter(QObject *watched, QEvent *event) override;

signals:
  void closeRequested();
  void taskRunRequested(const QString &commandId);

private:
  void syncTaskParamsGeometry();
  QLabel *m_titleLabel = nullptr;
  QTabWidget *m_tabs = nullptr;
  QVBoxLayout *m_propsLay = nullptr;
  QWidget *m_taskHost = nullptr;
  QVBoxLayout *m_taskLay = nullptr;
  QVBoxLayout *m_evidenceLay = nullptr;
  QVBoxLayout *m_outlineLay = nullptr;
  QLabel *m_taskTitleLabel = nullptr;
  QPushButton *m_runBtn = nullptr;
  QString m_activeTaskCommandId;
  WorkbenchCommandBridge m_bridge;
  QPointer<QWidget> m_propsWidget;
  QPointer<QWidget> m_taskParamsWidget;
  QPointer<QWidget> m_evidenceWidget;
  QPointer<QWidget> m_outlineWidget;
};

} // namespace paleo::chrome

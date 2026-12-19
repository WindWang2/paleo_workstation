// 层：视图
#pragma once
#include "domain/paleoexport.h"

#include <QDockWidget>

// 受管 dock：区分用户显隐意愿与程序性显隐，供壳/工作区恢复共用。
class PALEO_DOMAIN_UI_WELLS_EXPORT PaleoDockWidget : public QDockWidget
{
  Q_OBJECT
public:
  using QDockWidget::QDockWidget;

  bool userWantsVisible() const { return m_userWantsVisible; }
  void setUserWantsVisible(bool v) { m_userWantsVisible = v; }

  void setProgrammaticVisible(bool v)
  {
    m_programmatic = true;
    setVisible(v);
    m_programmatic = false;
  }

  void setVisible(bool visible) override
  {
    if (!m_programmatic && m_userWantsVisible != visible) {
      m_userWantsVisible = visible;
      emit userVisibilityChanged(visible);
    }
    QDockWidget::setVisible(visible);
  }

signals:
  void userVisibilityChanged(bool visible);

private:
  bool m_programmatic = false;
  bool m_userWantsVisible = true;
};

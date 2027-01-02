// 层：视图
#pragma once

#include "domain/paleoexport.h"

#include <QString>
#include <QWidget>
#include <limits>

class QToolButton;

namespace WellComposite
{

struct WellHeaderInfo
{
  QString wellName;
  double x = std::numeric_limits<double>::quiet_NaN();
  double y = std::numeric_limits<double>::quiet_NaN();
  double minDepth = 0.0;
  double maxDepth = 0.0;
  QString scaleRatio;
  QString templateTitle;
  int curveCount = 0;
  int formationCount = 0;
  int trackCount = 0;
  int visibleTrackCount = 0;
  bool depthFeet = false;
  bool referenceWell = false;
};

// ResForm Vista 风格可折叠工程井头框（水平 Ignored，绝不顶宽分屏）
class PALEO_DOMAIN_UI_WELLS_EXPORT WellHeaderBanner : public QWidget
{
  Q_OBJECT
public:
  explicit WellHeaderBanner(QWidget *parent = nullptr);

  void setInfo(const WellHeaderInfo &info);
  WellHeaderInfo info() const { return m_info; }

  void setCollapsed(bool collapsed);
  bool isCollapsed() const { return m_collapsed; }

signals:
  void collapsedChanged(bool collapsed);

protected:
  void paintEvent(QPaintEvent *event) override;
  void resizeEvent(QResizeEvent *event) override;

private:
  void updateHeightAndButton();

  WellHeaderInfo m_info;
  bool m_collapsed = false;
  QToolButton *m_btnToggle = nullptr;
};

} // namespace WellComposite

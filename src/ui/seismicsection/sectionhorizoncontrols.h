// 层：视图
#pragma once
#include "domain/seismic/sectionhorizons.h"
#include <QToolButton>

namespace seismic {
class SectionHorizonButton : public QToolButton {
public:
  explicit SectionHorizonButton(QWidget *parent=nullptr):QToolButton(parent){
    setObjectName(QStringLiteral("sectionHorizonToggle"));
    setText(QObject::tr("地震层位"));setAccessibleName(QObject::tr("叠加地震层位"));
    setCheckable(true);setAutoRaise(true);setOverlayStatus({});
  }
  void setOverlayStatus(const SectionHorizons& overlay){
    QString text=QObject::tr("显示已解释的地震层位，并在方案关联的顶底界之间填充层间色带。");
    text+=QLatin1Char('\n');
    text+=overlay.curves.empty()?QObject::tr("当前剖面没有可叠加层位。"):QObject::tr("当前剖面：%1 条界线。").arg(overlay.curves.size());
    if(!overlay.warnings.isEmpty())text+=QLatin1Char('\n')+overlay.warnings.join(QLatin1Char('\n'));
    setToolTip(text);
  }
};
}

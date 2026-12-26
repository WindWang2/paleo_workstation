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
    setCheckable(true);setAutoRaise(true);
    setAttribute(Qt::WA_AlwaysShowToolTips);setOverlayStatus({});
  }
  void setOverlayStatus(const SectionHorizons& overlay,bool vertical=true){
    if(!vertical){
      setToolTip(QObject::tr("水平时间切片不支持叠加地震层位。"));
      return;
    }
    QString text=QObject::tr("显示已解释的地震层位，并在方案关联的顶底界之间填充层间色带。");
    text+=QLatin1Char('\n');
    const size_t primary=overlay.primaryCount();
    const size_t secondary=overlay.secondaryCount();
    if(overlay.curves.empty())
      text+=QObject::tr("当前剖面没有可叠加层位。");
    else if(secondary>0)
      text+=QObject::tr("当前剖面：一级 %1 条 / 二级 %2 条。").arg(primary).arg(secondary);
    else
      text+=QObject::tr("当前剖面：%1 条界线。").arg(primary);
    if(!overlay.warnings.isEmpty())text+=QLatin1Char('\n')+overlay.warnings.join(QLatin1Char('\n'));
    setToolTip(text);
  }
};
class SecondaryHorizonButton : public QToolButton {
public:
  explicit SecondaryHorizonButton(QWidget *parent=nullptr):QToolButton(parent){
    setObjectName(QStringLiteral("secondaryHorizonToggle"));
    setText(QObject::tr("二级层位"));setAccessibleName(QObject::tr("叠加二级地震层位"));
    setCheckable(true);setAutoRaise(true);
    setAttribute(Qt::WA_AlwaysShowToolTips);setOverlayStatus({});
  }
  void setOverlayStatus(const SectionHorizons& overlay,bool vertical=true){
    if(!vertical){
      setToolTip(QObject::tr("水平时间切片不支持叠加二级地震层位。"));
      return;
    }
    const size_t secondary=overlay.secondaryCount();
    QString text=secondary>0
        ?QObject::tr("显示或隐藏二级地震层位（虚线细线，当前剖面 %1 条）。").arg(secondary)
        :QObject::tr("按需加载并叠加二级地震层位（虚线细线）；若当前剖面无二级层位数据则保持为空。");
    if(!overlay.warnings.isEmpty())text+=QLatin1Char('\n')+overlay.warnings.join(QLatin1Char('\n'));
    setToolTip(text);
  }
};
}

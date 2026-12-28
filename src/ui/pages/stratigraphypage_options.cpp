// 层：视图
#include "stratigraphypage.h"
#include "stratigraphy_constants.h"
#include "../../workflow/stratigraphyworkflow.h"
#include <QDialog>
#include <QFormLayout>
#include <QDialogButtonBox>
#include <QLineEdit>
#include <QCheckBox>
#include "../paleoprompt.h"
#include <QListWidget>
void StratigraphyPage::showConventions() {
 const auto current=m_workflow->conventions();QDialog dialog(this);dialog.setWindowTitle(tr("地层对比项目约定"));
 auto *form=new QFormLayout(&dialog);
 auto *depthType=new QLineEdit(current.depthType,&dialog);depthType->setPlaceholderText(tr("未知留空；例如 MD"));
 auto *depthUnit=new QLineEdit(current.depthUnit,&dialog);depthUnit->setPlaceholderText(tr("未知留空；例如 m"));
 auto *timeUnit=new QLineEdit(current.timeUnit,&dialog);timeUnit->setPlaceholderText(tr("未知留空；例如 ms"));
 auto *evidence=new QLineEdit(current.evidence,&dialog);
 auto *provisional=new QCheckBox(tr("允许生成临时对齐候选，仍须人工复核"),&dialog);provisional->setChecked(current.provisional);
 form->addRow(tr("已核实深度类型"),depthType);form->addRow(tr("已核实深度单位"),depthUnit);form->addRow(tr("已核实时间单位"),timeUnit);
 form->addRow(tr("依据"),evidence);form->addRow(provisional);
 auto *buttons=new QDialogButtonBox(QDialogButtonBox::Ok|QDialogButtonBox::Cancel,&dialog);form->addRow(buttons);
 connect(buttons,&QDialogButtonBox::accepted,&dialog,&QDialog::accept);connect(buttons,&QDialogButtonBox::rejected,&dialog,&QDialog::reject);
 if(dialog.exec()==QDialog::Accepted)m_workflow->setConventions({depthType->text().trimmed(),depthUnit->text().trimmed(),timeUnit->text().trimmed(),evidence->text().trimmed(),provisional->isChecked()});
}
void StratigraphyPage::chooseResource() {
 // P1：先做前置检查，再打开唯一一个表单（原先先连弹两个选择框，之后才提示选井）。
 const auto *well=m_wells?m_wells->currentItem():nullptr;
 const bool hasWell=well!=nullptr;
 const auto wellId=hasWell?well->data(Qt::UserRole).toLongLong():0;
 QStringList labels={tr("GR 曲线"),tr("时深关系"),tr("井轨迹"),tr("人工四级旋回"),tr("人工三级旋回"),tr("地层道")};
 QStringList kinds={"curves","time_depth","trajectories","manual4","manual3","formation"};
 for(const char *role:paleo::stratigraphy_ui::kRegionalBoundaries){
  labels.append(tr("%1 层位面").arg(QLatin1String(role)));
  kinds.append(QLatin1String(role));
 }
 const int wellTypeCount=6;
 if(!hasWell){
  // 未选井时井资料不可用：只列区域层位面，并在页面状态栏说明原因，不再让用户填完选择框才被告知。
  labels=labels.mid(wellTypeCount);
  kinds=kinds.mid(wellTypeCount);
  setStatus(tr("未在左侧井列表选中井：本次只能选择区域层位面；井资料请先选中一口井"));
 }
 if(labels.isEmpty()){
  setStatus(tr("请先在左侧井列表选中一口井，再选择该井的资料"));
  return;
 }
 const auto kindFor=[wellTypeCount,hasWell](int index){
  const int logical=hasWell?index:index+wellTypeCount;
  return logical>=6?QStringLiteral("horizons"):logical>=3?QStringLiteral("intervals"):QString();
 };
 const auto choicesFor=[&](int index){
  const int logical=hasWell?index:index+wellTypeCount;
  QString kind=kindFor(index);
  if(kind.isEmpty())kind=kinds[index];
  QStringList choices{tr("自动优选")};
  const auto resources=m_workflow->resources(logical>=6?0:wellId,kind);
  for(const auto &resource:resources)choices.append(QString::number(resource.id)+" · "+resource.name);
  return choices;
 };
 auto typeField=PaleoPrompt::Field::makeItem(QStringLiteral("type"),tr("资料类型"),labels,0);
 auto resourceField=PaleoPrompt::Field::makeItem(QStringLiteral("resource"),tr("明确指定本次使用的资料"),choicesFor(0),0);
 resourceField.dependsOn=QStringLiteral("type");
 resourceField.itemsFor=choicesFor;
 PaleoPrompt::FormOptions opt;
 opt.acceptText=tr("应用");
 if(!hasWell)opt.subtitle=tr("未选中井，仅可选择区域层位面");
 const auto form=PaleoPrompt::getForm(this,tr("选择输入资料"),{typeField,resourceField},opt);
 if(!form)return;
 const int index=form->itemIndex(QStringLiteral("type"));
 if(index<0||index>=kinds.size())return;
 const int logical=hasWell?index:index+wellTypeCount;
 const QString kind=logical>=6?QStringLiteral("horizons"):logical>=3?QStringLiteral("intervals"):kinds[index];
 const auto resources=m_workflow->resources(logical>=6?0:wellId,kind);
 const int selected=form->itemIndex(QStringLiteral("resource"));
 if(selected>=0)m_workflow->chooseResource(wellId,kinds[index],selected?resources.value(selected-1).id:0);
}

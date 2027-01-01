// 层：视图
#include "stratigraphypage.h"
#include "../paleotheme_tokens.h"
#include "stratigraphy_constants.h"
#include "../notifications/paleonotify.h"
#include "../shortcuts/shortcutcatalog.h"
#include <QShortcut>
#include "../../workflow/stratigraphyworkflow.h"
#include "stratigraphysectionview.h"
#include <paleo_data/interpretation.h>
#include <QBoxLayout>
#include <QFormLayout>
#include <QPushButton>
#include <QComboBox>
#include <QLineEdit>
#include <QDoubleSpinBox>
#include <QCheckBox>
#include <QLabel>
#include "../paleoprompt.h"
#include <QSignalBlocker>
#include <QTableWidget>
void StratigraphyPage::buildActions(QBoxLayout* layout) {
 // ribbon 承载全部命令：按钮行收进不可见容器——对象保留作命令实现
 auto* rowHolder=new QWidget(this);rowHolder->setVisible(false);
 auto* row=new QHBoxLayout(rowHolder);

 const auto button=[this,row](const QString& text,const char* name,const auto& fn){
  auto* b=new QPushButton(text,this);
  b->setObjectName(QLatin1String(name));
  row->addWidget(b);
  connect(b,&QPushButton::clicked,this,fn);
  return b;
 };
 auto* load=button(tr("加载井道图"),"loadCorrelationWells",[this]{if(confirmReplace())m_workflow->loadWells(selectedWells());});
 // Web 对齐引导式流程（workspace 六步的原生映射）：主行即流程顺序——
 // ①井群聚类（确定哪些井可连）→ ②大层框架（区域界面）→ ③框架内层序
 // （统一模板 / Web 层序复现）→ ④多井连井 → 人工改接 → 保存。
 auto* cluster=button(tr("①井群聚类…"),"webClustering",[this]{showClustering();});
cluster->setToolTip(tr("第一步：按相似性把井分组——同组的井才可以连井对比。 依据可选人工旋回+GR+PACE 混合、人工旋回、GR 形态或 PACE。"));
 auto* horizons=button(tr("②大层框架"),"autoResolveBoundaries",[this]{startHorizons();});
 horizons->setToolTip(tr("第二步：计算区域界面（T70/T72/T73/T80），建立大层框架。"));
 auto* divide=button(tr("③划分层序"),"autoDivideCycles",[this]{showSequenceDialog();});
 divide->setToolTip(tr("第三步：按统一模板在框架内划分旋回层序。"));
 auto* webseq=button(tr("③Web 层序"),"webSequence",[this]{
  const auto ids=selectedWells();
  if(ids.isEmpty()){setStatus(tr("请先勾选参与层序复现的井"));return;}
  const auto reference=ids.contains(m_selectedWell)?m_selectedWell:ids.first();
  m_workflow->runWebSequence(ids,reference);
 });
 webseq->setToolTip(tr("第三步（Web 复现口径）：锚点分段编排+小波路径重选的层序划分。"));
 auto* webcross=button(tr("④多井连井"),"webCrosswell",[this]{showCrosswellDialog();});
 webcross->setToolTip(tr("第四步：自动生成井间连接（L3/L4 多层级+MST 井序），结果持久化。"));
 auto* save=button(tr("保存分层版本"),"saveInterpretation",[this]{m_workflow->setViewOptions({{"flatten",m_flatten->currentData().toString()},{"segmentScope",m_scope->currentData().toString()}});m_workflow->save();});
 auto* undo=button(tr("撤销"),"undoInterpretation",[this]{m_workflow->undo();});
 auto* redo=button(tr("重做"),"redoInterpretation",[this]{m_workflow->redo();});
 button(tr("全图"),"fitFormation",[this]{fitFormation();});
 // crosswell-links/v1 人工改接模态开关：开启后剖面 overlay 捕获鼠标——
 // 井道间拖画新建手动连接、拖动既有连接横向弯折（controlOffset）、
 // 右键连接删除/重置弯折；退出恢复面板交互。
 auto* linkEdit=button(tr("连井编辑"),"crosswellLinkEditMode",[this](bool checked){m_section->setLinkEditMode(checked);});
 linkEdit->setCheckable(true);
 linkEdit->setToolTip(tr("开启后在剖面上拖画人工连接：从一口井道拖入相邻井道创建连接；\n拖动既有连接横向弯折；右键连接删除或重置弯折。退出恢复界线编辑。"));
 auto* list=button(tr("界线列表"),"stratigraphyTableToggle",[this](bool shown){if(m_results)m_results->setVisible(shown);});list->setCheckable(true);
 // #869：页内键盘撤销/重做（键序登记在 ShortcutCatalog stratigraphy.*；按钮禁用时 click 无效）。
 connect(paleo::shortcuts::bindShortcut(QStringLiteral("stratigraphy.undo"),this),&QShortcut::activated,undo,&QPushButton::click);
 connect(paleo::shortcuts::bindShortcut(QStringLiteral("stratigraphy.redo"),this),&QShortcut::activated,redo,&QPushButton::click);
 auto* advanced=button(tr("更多设置与历史"),"stratigraphyAdvancedToggle",[this](bool checked){
  if(auto* w=findChild<QWidget*>(QStringLiteral("stratigraphyAdvanced"))) {
   w->setVisible(checked);
   if(checked)refreshVersions();
  }
 });
 advanced->setCheckable(true);
 button(tr("计算结果…"),"stratigraphyResultsButton",[this]{showResults();});
 auto* cancel=button(tr("取消计算"),"cancelStratigraphy",[this]{m_workflow->cancel();});cancel->hide();
 row->addStretch();
 const auto update=[this,load,horizons,divide,save,undo,redo]{
  const bool enabled=m_workflow->canEdit();
  load->setEnabled(!m_workflow->isRunning());
  for(auto* b:{horizons,divide,save})b->setEnabled(enabled);
  undo->setEnabled(m_workflow->canUndo());
  redo->setEnabled(m_workflow->canRedo());
 };
 connect(m_workflow,&StratigraphyWorkflow::changed,this,update);
 connect(m_workflow,&StratigraphyWorkflow::busyChanged,this,[update,cancel](bool busy){update();cancel->setVisible(busy);});update();
}

// ---- ribbon 命令面实现（与按钮行共享同一代码路径） ----
void StratigraphyPage::cmdPressButton(const QString& objectName) {
 if(auto* b=findChild<QPushButton*>(objectName))b->click();
}
void StratigraphyPage::cmdDivideSequences() {
 showSequenceDialog();
}
void StratigraphyPage::cmdRunWebSequenceStep() {
 const auto ids=selectedWells();
 if(ids.isEmpty()){setStatus(tr("请先勾选参与层序复现的井"));return;}
 const auto reference=ids.contains(m_selectedWell)?m_selectedWell:ids.first();
 m_workflow->runWebSequence(ids,reference);
}
void StratigraphyPage::cmdRunCrosswellStep() {
 showCrosswellDialog();
}
void StratigraphyPage::cmdSaveVersion() {
 m_workflow->setViewOptions({{"flatten",m_flatten->currentData().toString()},{"segmentScope",m_scope->currentData().toString()}});
 m_workflow->save();
}
void StratigraphyPage::cmdUndoEdit() { m_workflow->undo(); }
void StratigraphyPage::cmdRedoEdit() { m_workflow->redo(); }
void StratigraphyPage::cmdSetLinkEditMode(bool on) {
 if(!m_section)return;
 m_section->setLinkEditMode(on);
 if(auto* b=findChild<QPushButton*>(QStringLiteral("crosswellLinkEditMode")))
  if(b->isChecked()!=on)b->setChecked(on); // 同步页内开关的视觉态（clicked 不随编程态触发）
}
bool StratigraphyPage::linkEditModeActive() const {
 return m_section?m_section->linkEditMode():false;
}

void StratigraphyPage::buildEditor(QBoxLayout* layout) {
 const auto& t=PaleoTheme::tokens();
 auto* editor=new QWidget(this);editor->setObjectName(QStringLiteral("stratigraphyEditor"));
 auto* form=new QFormLayout(editor);
 form->setContentsMargins(t.spacingXs,t.spacingXs,t.spacingXs,t.spacingXs);
 form->setHorizontalSpacing(t.spacingXs);
 form->setVerticalSpacing(t.spacingXs);
 m_name=new QLineEdit(editor);m_name->setObjectName(QStringLiteral("boundaryName"));
 m_depth=new QDoubleSpinBox(editor);m_depth->setObjectName(QStringLiteral("boundaryMd"));m_depth->setRange(-100000,100000);m_depth->setDecimals(3);m_depth->setSuffix(tr(" m"));
 m_lock=new QCheckBox(tr("人工保护"),editor);m_lock->setObjectName(QStringLiteral("protectBoundary"));
 m_level=new QComboBox(editor);m_level->setObjectName(QStringLiteral("cycleLevel"));m_level->addItem(tr("三级旋回"),3);m_level->addItem(tr("四级旋回"),4);
 m_direction=new QComboBox(editor);m_direction->setObjectName(QStringLiteral("cycleDirection"));m_direction->addItem(tr("方向待定"),0);m_direction->addItem(tr("正旋回"),1);m_direction->addItem(tr("反旋回"),-1);
 form->addRow(tr("界线／旋回名称"),m_name);form->addRow(tr("界线 MD"),m_depth);form->addRow(m_lock);
 auto* boundaryRole=new QComboBox(editor);boundaryRole->setObjectName(QStringLiteral("newBoundaryRole"));
 boundaryRole->addItem(tr("内部旋回界线"),QString());
 for(const char* role:paleo::stratigraphy_ui::kRegionalBoundaries)
  boundaryRole->addItem(tr("区域界面 %1").arg(QLatin1String(role)),QLatin1String(role));
 form->addRow(tr("新增界线类型"),boundaryRole);
 const auto mkBtn=[this,editor](const QString& text,const char* name,const QString& tip,const auto& fn){
  auto* b=new QPushButton(text,editor);
  b->setObjectName(QLatin1String(name));
  if(!tip.isEmpty())
   b->setToolTip(tip);
  connect(b,&QPushButton::clicked,this,fn);
  return b;
 };
 const auto addPair=[form,&t](QPushButton* a,QPushButton* b){
  auto* r=new QHBoxLayout;r->setContentsMargins(0,0,0,0);r->setSpacing(t.spacingXs);
  r->addWidget(a,1);r->addWidget(b,1);form->addRow(r);
 };
 auto* applyBnd=mkBtn(tr("应用界线"),"applyBoundary",tr("应用当前界线名称、深度与保护状态"),[this]{if(!m_selectedCycle&&!m_selectedObject.isEmpty())m_workflow->editBoundary(m_selectedWell,m_selectedObject,m_depth->value(),m_name->text(),m_lock->isChecked());});
 auto* addBnd=mkBtn(tr("新增界线"),"addBoundary",tr("按当前 MD 与类型新增界线"),[this,boundaryRole]{
  m_workflow->addBoundary(m_selectedWell,m_depth->value(),m_name->text(),boundaryRole->currentData().toString());
 });
 addPair(applyBnd,addBnd);
 auto* confirmBnd=mkBtn(tr("采用候选"),"confirmBoundary",tr("确认／采用候选界线"),[this]{if(!m_selectedCycle&&!m_selectedObject.isEmpty())m_workflow->confirmBoundary(m_selectedWell,m_selectedObject);});
 auto* removeBnd=mkBtn(tr("删除合并"),"removeBoundary",tr("删除界线并合并相邻旋回"),[this]{
  if(m_selectedCycle||m_selectedObject.isEmpty())return;
  // #868：破坏性确认走统一出口，默认键=否（回车不误删）。
  if(PaleoNotify::ask(this,tr("合并相邻旋回"),tr("删除此内部界面并合并相邻两个四级旋回？其他旋回和三级边界保持不变。"),PaleoNotify::AskButtons::YesNo,PaleoNotify::AskDefault::Reject,PaleoNotify::AskIcon::Warning))m_workflow->removeBoundary(m_selectedWell,m_selectedObject);
 });
 addPair(confirmBnd,removeBnd);
 form->addRow(tr("旋回级别"),m_level);form->addRow(tr("旋回方向"),m_direction);
 auto* applyCyc=mkBtn(tr("应用旋回"),"applyCycle",tr("应用旋回级别与方向属性"),[this]{if(m_selectedCycle)m_workflow->editCycle(m_selectedWell,m_selectedObject,m_name->text(),m_level->currentData().toInt(),m_direction->currentData().toInt());});
 auto* editHier=mkBtn(tr("三级组合…"),"editHierarchy",tr("编辑三级旋回组合关系"),[this]{showHierarchy();});
 addPair(applyCyc,editHier);
 m_source=new QLabel(editor);m_source->setObjectName(QStringLiteral("selectionSource"));m_source->setWordWrap(true);m_source->setTextFormat(Qt::PlainText);m_source->setTextInteractionFlags(Qt::TextSelectableByMouse);form->addRow(m_source);
 const auto syncEditor=[this,editor]{
  const bool on=m_workflow->canEdit();
  editor->setEnabled(on);
  if(on)
   editor->setToolTip(tr("编辑选中界线的名称、深度和旋回，或按当前深度新增界线"));
  else if(m_workflow->isRunning())
   editor->setToolTip(tr("地层对比正在计算，请等待结束或取消后再试"));
  else
   editor->setToolTip(tr("当前不能编辑地层对比：工程未打开或为只读"));
 };
 connect(m_workflow,&StratigraphyWorkflow::changed,editor,syncEditor);
 connect(m_workflow,&StratigraphyWorkflow::busyChanged,editor,[syncEditor](bool){syncEditor();});
 syncEditor();
 layout->addWidget(editor,1);
}
void StratigraphyPage::buildAdvanced(QBoxLayout* layout) {
 auto* widget=new QWidget(this);widget->setObjectName(QStringLiteral("stratigraphyAdvanced"));auto* box=new QVBoxLayout(widget);
 auto* row=new QHBoxLayout;box->addLayout(row);
 const auto button=[this,row](const QString& text,const char* name,const auto& fn){
  auto* b=new QPushButton(text,this);
  b->setObjectName(QLatin1String(name));
  row->addWidget(b);
  connect(b,&QPushButton::clicked,this,fn);
  return b;
 };
 button(tr("项目约定…"),"stratigraphyConventions",[this]{showConventions();});button(tr("选择输入资料…"),"stratigraphyInputs",[this]{chooseResource();});
 button(tr("坐标与时深…"),"stratigraphyGeometry",[this]{showGeometry();});
 button(tr("算法参数…"),"algorithmParameters",[this]{showAlgorithms();});button(tr("资料与计算诊断…"),"stratigraphyDiagnostics",[this]{showDiagnostics();});
 button(tr("井序…"),"stratigraphyWellOrder",[this]{showWellOrder();});
 button(tr("应用分层到工程"),"activateStratigraphy",[this]{m_workflow->activateClassification(m_selectedWell);});
 m_flatten=new QComboBox(widget);m_flatten->setObjectName(QStringLiteral("flattenDatum"));m_flatten->addItem(tr("真实 MD"),QString());
 for(const char* r:paleo::stratigraphy_ui::kRegionalBoundaries)
  m_flatten->addItem(tr("拉平 %1").arg(QLatin1String(r)),QLatin1String(r));
 row->addWidget(m_flatten);
 connect(m_flatten,&QComboBox::currentIndexChanged,this,[this]{if(m_section&&!m_reloadPreview){m_section->setDatumMarker(m_flatten->currentData().toString());fitFormation();}m_workflow->setViewOptions({{"flatten",m_flatten->currentData().toString()}});});
 auto* second=new QHBoxLayout;box->addLayout(second);m_scope=new QComboBox(widget);m_scope->setObjectName(QStringLiteral("segmentScope"));m_scope->addItem(tr("全部段"),QString());
 for(const char* r:paleo::stratigraphy_ui::kSegmentScopes)m_scope->addItem(QLatin1String(r),QLatin1String(r));second->addWidget(m_scope);
 connect(m_scope,&QComboBox::currentIndexChanged,this,[this]{m_workflow->setViewOptions({{"segmentScope",m_scope->currentData().toString()}});});
 auto* derive=new QPushButton(tr("重算所选段曲线"),widget);derive->setObjectName(QStringLiteral("calculateCurves"));second->addWidget(derive);connect(derive,&QPushButton::clicked,this,[this]{m_workflow->derive(m_scope->currentData().toString());});
 m_template=new QComboBox(widget);m_template->setObjectName(QStringLiteral("referenceTemplate"));second->addWidget(m_template,1);
 auto* propagate=new QPushButton(tr("各井各段模板传播…"),widget);second->addWidget(propagate);connect(propagate,&QPushButton::clicked,this,[this]{showAssignments();});
 auto* extract=new QPushButton(tr("保存人工标准模板…"),widget);second->addWidget(extract);connect(extract,&QPushButton::clicked,this,[this]{
  // P1：模板名称与容差原先连弹两个原生输入框，合并为一个表单。
  auto toleranceField=PaleoPrompt::Field::makeReal(QStringLiteral("tolerance"),tr("模板提取容差 / m（0 为严格一致，不移动原井端点）"),0,0,20,2,tr(" m"));
  PaleoPrompt::FormOptions opt;opt.acceptText=tr("保存");
  const auto form=PaleoPrompt::getForm(this,tr("人工标准模板"),{PaleoPrompt::Field::makeText(QStringLiteral("name"),tr("模板名称")),toleranceField},opt);
  if(form)m_workflow->makeTemplate(m_selectedWell,form->text(QStringLiteral("name")),form->real(QStringLiteral("tolerance")));
 });
 auto* history=new QHBoxLayout;box->addLayout(history);m_saved=new QComboBox(widget);m_saved->setObjectName(QStringLiteral("savedInterpretation"));m_revision=new QComboBox(widget);m_revision->setObjectName(QStringLiteral("interpretationRevision"));history->addWidget(m_saved,1);history->addWidget(m_revision,1);
 auto* read=new QPushButton(tr("读取所选版本"),widget);read->setObjectName(QStringLiteral("readInterpretation"));history->addWidget(read);
 connect(m_saved,&QComboBox::currentIndexChanged,this,&StratigraphyPage::refreshRevisions);
 connect(read,&QPushButton::clicked,this,[this]{if(confirmReplace())m_workflow->loadVersion(m_saved->currentData().toString(),m_revision->currentData().toString());});
 buildRangeControls(box);layout->addWidget(widget);widget->hide();
}
void StratigraphyPage::refreshRevisions() {
 QSignalBlocker blocker(m_revision);m_revision->clear();const auto id=m_saved->currentData().toString();
 if (id.isEmpty()) return;
 for(const auto& v:m_workflow->versions(id))m_revision->addItem(v.name+QStringLiteral(" · ")+v.id.left(8),v.id);
 const auto& doc=m_workflow->document();const QString revision=QString::fromStdString(doc.id)==id?QString::fromStdString(doc.revision):m_saved->currentData(Qt::UserRole+1).toString();
 const int at=m_revision->findData(revision);if(at>=0)m_revision->setCurrentIndex(at);
}
void StratigraphyPage::refreshVersions() {
 QSignalBlocker blocker(m_saved);const auto selected=m_saved->currentData();m_saved->clear();
 for(const auto& v:m_workflow->versions()){m_saved->addItem(v.name,v.id);m_saved->setItemData(m_saved->count()-1,v.head,Qt::UserRole+1);}
 const auto& doc=m_workflow->document();int at=m_saved->findData(QString::fromStdString(doc.id));if(at<0)at=m_saved->findData(selected);if(at>=0)m_saved->setCurrentIndex(at);refreshRevisions();
 QSignalBlocker templates(m_template);const auto key=m_template->currentData();m_template->clear();
 for(const auto& t:m_workflow->templates())m_template->addItem(t.name,t.id);
 at=m_template->findData(key);if(at>=0)m_template->setCurrentIndex(at);
}

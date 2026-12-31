// 层：视图
#include "stratigraphypage.h"
#include "stratigraphysectionview.h"
#include "../../domain/wellsection.h"
#include "../../workflow/stratigraphyworkflow.h"
#include "../paleotheme_tokens.h"
#include <QBoxLayout>
#include <QListWidget>
#include <QTableWidget>
#include <QHeaderView>
#include <QLabel>
#include <QSplitter>
#include <QShowEvent>
#include <QMenu>
#include <QToolButton>
#include <QSignalBlocker>
#include <QSet>
#include <QComboBox>
#include <QLineEdit>
#include <QDoubleSpinBox>
#include <QCheckBox>
#include "../notifications/paleonotify.h"
#include <QPushButton>
#include <QTimer>
#include <QJsonArray>
#include <QJsonDocument>
#include <paleo_data/interpretation.h>
#include <algorithm>
#include <cmath>
StratigraphyPage::StratigraphyPage(StratigraphyWorkflow* workflow,QWidget* parent)
 :QWidget(parent),m_workflow(workflow) {
 setObjectName(QStringLiteral("stratigraphyPage"));
 auto* layout=new QVBoxLayout(this);const auto& t=PaleoTheme::tokens();
 layout->setContentsMargins(t.spacingXs,t.spacingXs,t.spacingXs,t.spacingXs);
 layout->setSpacing(t.spacingXs);
 buildActions(layout);buildAdvanced(layout);
 auto* statusRow=new QHBoxLayout;
 statusRow->setContentsMargins(0,0,0,0);
 statusRow->setSpacing(t.spacingXs);
 m_status=new QLabel(tr("加载井道图，计算区域界面并划分旋回；单击井道拾取深度，选中界线可拖动或编辑。"),this);
 m_status->setObjectName(QStringLiteral("stratigraphyStatus"));m_status->setWordWrap(false);m_status->setMinimumWidth(0);m_status->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
 m_status->setToolTip(m_status->text());
 m_status->setTextFormat(Qt::PlainText);
 m_status->setTextInteractionFlags(Qt::TextSelectableByMouse);
 statusRow->addWidget(m_status,1);
 auto* toggleWellsBtn=new QToolButton(this);
 toggleWellsBtn->setObjectName(QStringLiteral("stratigraphyToggleWells"));
 toggleWellsBtn->setText(tr("井列表"));
 toggleWellsBtn->setCheckable(true);
 toggleWellsBtn->setChecked(true);
 toggleWellsBtn->setAutoRaise(true);
 auto* toggleEditorBtn=new QToolButton(this);
 toggleEditorBtn->setObjectName(QStringLiteral("stratigraphyToggleEditor"));
 toggleEditorBtn->setText(tr("属性栏"));
 toggleEditorBtn->setCheckable(true);
 toggleEditorBtn->setChecked(true);
 toggleEditorBtn->setAutoRaise(true);
 statusRow->addWidget(toggleWellsBtn);
 statusRow->addWidget(toggleEditorBtn);
 layout->addLayout(statusRow);
 auto* bodySplit=new QSplitter(Qt::Horizontal,this);
 bodySplit->setObjectName(QStringLiteral("stratigraphyBodySplit"));
 bodySplit->setChildrenCollapsible(true);
 auto* body=new QHBoxLayout;
 body->setContentsMargins(0,0,0,0);
 body->setSpacing(0);
 // 井列表面板：选择辅助行（全选/反选/按聚类分组选）+ 列表本体——聚类着色后
 // 按组选井加载是主流程（Web：同色的井才可以连）。
 auto* wellPanel=new QWidget(bodySplit);
 wellPanel->setMinimumWidth(140);
 auto* wellLayout=new QVBoxLayout(wellPanel);
 wellLayout->setContentsMargins(0,0,0,0);
 wellLayout->setSpacing(t.spacingXs);
 auto* selRow=new QHBoxLayout;
 selRow->setSpacing(t.spacingXs);
 auto* allBtn=new QToolButton(wellPanel);allBtn->setText(tr("全选"));allBtn->setObjectName(QStringLiteral("stratigraphySelectAll"));
 auto* invBtn=new QToolButton(wellPanel);invBtn->setText(tr("反选"));invBtn->setObjectName(QStringLiteral("stratigraphySelectInvert"));
 auto* grpBtn=new QToolButton(wellPanel);grpBtn->setText(tr("按分组选择"));grpBtn->setObjectName(QStringLiteral("stratigraphySelectGroup"));
 grpBtn->setPopupMode(QToolButton::InstantPopup);
 m_groupMenu=new QMenu(grpBtn);grpBtn->setMenu(m_groupMenu);
 selRow->addWidget(allBtn);selRow->addWidget(invBtn);selRow->addWidget(grpBtn);selRow->addStretch(1);
 wellLayout->addLayout(selRow);
 m_wells=new QListWidget(wellPanel);
 m_wells->setObjectName(QStringLiteral("stratigraphyWells"));m_wells->setAccessibleName(tr("参与对比的井"));
 wellLayout->addWidget(m_wells,1);
 bodySplit->addWidget(wellPanel);
 const auto setAllChecked=[this](Qt::CheckState state){for(int i=0;i<m_wells->count();++i)m_wells->item(i)->setCheckState(state);};
 connect(allBtn,&QToolButton::clicked,this,[setAllChecked](){setAllChecked(Qt::Checked);});
 connect(invBtn,&QToolButton::clicked,this,[this](){for(int i=0;i<m_wells->count();++i){auto* it=m_wells->item(i);it->setCheckState(it->checkState()==Qt::Checked?Qt::Unchecked:Qt::Checked);}});
 connect(m_groupMenu,&QMenu::triggered,this,[this](QAction* action){
  const int group=action->data().toInt();
  for(int i=0;i<m_wells->count();++i){auto* it=m_wells->item(i);
   const bool inGroup=m_clusterGroups.value(it->data(Qt::UserRole).toLongLong(),-1)==group;
   it->setCheckState(inGroup?Qt::Checked:Qt::Unchecked);}
 });
 auto* splitter=new QSplitter(Qt::Vertical,this);
 splitter->setObjectName(QStringLiteral("stratigraphySplit"));
 m_section=new StratigraphySectionView(splitter);
 m_section->setObjectName(QStringLiteral("stratigraphySection"));
 m_section->setToolTip(tr("单击井道拾取 MD，拖动界线修改解释；带 * 的派生曲线需重算相应段。"));
 m_section->setDragRangeCallback([this](qlonglong well,const QString& id){
  return m_workflow->boundaryDragRange(well,id);
 });
 splitter->addWidget(m_section);
 connect(m_section,&StratigraphySectionView::depthPicked,this,[this](qlonglong well,double md){
  clearSelection();m_selectedWell=well;m_depth->setValue(md);m_name->clear();
  m_source->setText(tr("已拾取 MD %1 m；填写名称后新增内部界线。区域段须有明确的顶底界面。").arg(md,0,'f',3));
 });
 connect(m_section,&StratigraphySectionView::boundarySelected,this,[this](qlonglong well,const QString& id){
  selectObject(well,id,false);
 });
 connect(m_section,&StratigraphySectionView::cycleSelected,this,[this](qlonglong well,const QString& id){
  selectObject(well,id,true);
 });
 connect(m_section,&StratigraphySectionView::boundaryMoved,this,
   [this](qlonglong well,const QString& id,double md,bool freePlacement){
    if(m_refreshing)return;
    m_workflow->moveBoundaryWithSnap(well,id,md,freePlacement);
    refreshPreview();
   });
 connect(m_section,&StratigraphySectionView::wellSelected,this,[this](qlonglong well){
  m_selectedWell=well;
 });
 connect(m_section,&StratigraphySectionView::wellOrderChanged,this,[this](const QList<qlonglong>& order){
  if(m_workflow->canEdit())m_workflow->reorderWells(order);
 });
 connect(m_section,&StratigraphySectionView::templateMnemonicsChanged,this,[this]{
  m_reloadPreview=true;refreshPreview();
 });
 connect(m_section,&StratigraphySectionView::fitRequested,this,[this]{fitFormation();});
connect(m_section,&StratigraphySectionView::loadWellsRequested,this,[this]{cmdPressButton(QStringLiteral("loadCorrelationWells"));});
 connect(m_section,&StratigraphySectionView::displayDepthRangeChanged,this,
   [this](double top,double bottom){
    if(!m_rangeTop||!m_rangeBottom)return;
    const QSignalBlocker bTop(m_rangeTop);const QSignalBlocker bBot(m_rangeBottom);
    m_rangeTop->setValue(top);m_rangeBottom->setValue(bottom);
   });
 wireSectionLinks();
 m_results=new QTableWidget(0,8,splitter);m_results->setObjectName(QStringLiteral("stratigraphyResults"));
 m_results->setAccessibleName(tr("地层划分结果"));m_results->setSelectionBehavior(QAbstractItemView::SelectRows);
 m_results->setHorizontalHeaderLabels({tr("井"),tr("界面／旋回"),tr("级别"),tr("顶深 MD（m）"),tr("底深 MD（m）"),tr("来源／方向"),tr("状态"),tr("置信度")});
 m_results->horizontalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);m_results->horizontalHeader()->setStretchLastSection(true);
 m_results->setEditTriggers(QAbstractItemView::NoEditTriggers);splitter->addWidget(m_results);m_results->hide();splitter->setStretchFactor(0,3);splitter->setStretchFactor(1,1);
 bodySplit->addWidget(splitter);
 buildEditor(body);
 if(auto* editor=findChild<QWidget*>(QStringLiteral("stratigraphyEditor"))){
  body->removeWidget(editor);
  editor->setParent(bodySplit);
  editor->setMinimumWidth(190);
  bodySplit->addWidget(editor);
  connect(toggleEditorBtn,&QToolButton::toggled,editor,[bodySplit,editor](bool on){
   editor->setVisible(on);
   auto sizes=bodySplit->sizes();
   if(on&&sizes.size()==3&&sizes[2]==0){sizes[2]=210;bodySplit->setSizes(sizes);}
  });
 }
 connect(toggleWellsBtn,&QToolButton::toggled,wellPanel,[bodySplit,wellPanel](bool on){
  wellPanel->setVisible(on);
  // 若左栏曾被拖拽折叠到 0 宽，按钮重新勾选时恢复一个可用宽度。
  auto sizes=bodySplit->sizes();
  if(on&&sizes.size()==3&&sizes[0]==0){sizes[0]=180;bodySplit->setSizes(sizes);}
 });
 bodySplit->setStretchFactor(0,0);
 bodySplit->setStretchFactor(1,1);
 bodySplit->setStretchFactor(2,0);
 bodySplit->setSizes({180,760,210});
 // 拖拽 QSplitter 折叠/展开侧栏时，同步顶栏「井列表」「属性栏」按钮的勾选态。
 connect(bodySplit,&QSplitter::splitterMoved,this,[bodySplit,toggleWellsBtn,toggleEditorBtn](int,int){
  const auto sizes=bodySplit->sizes();
  if(sizes.size()<3) return;
  {const QSignalBlocker b(toggleWellsBtn);toggleWellsBtn->setChecked(sizes[0]>0&&!bodySplit->widget(0)->isHidden());}
  {const QSignalBlocker b(toggleEditorBtn);toggleEditorBtn->setChecked(sizes[2]>0&&!bodySplit->widget(2)->isHidden());}
 });
 body->addWidget(bodySplit,1);
 layout->addLayout(body,1);
 connect(workflow,&StratigraphyWorkflow::documentReplaced,this,[this]{m_reloadPreview=true;clearSelection();const auto view=QJsonDocument::fromJson(QByteArray::fromStdString(m_workflow->document().viewStateJson)).object();m_flatten->setCurrentIndex(std::max(0,m_flatten->findData(view["flatten"].toString())));m_scope->setCurrentIndex(std::max(0,m_scope->findData(view["segmentScope"].toString())));});
 connect(workflow,&StratigraphyWorkflow::changed,this,&StratigraphyPage::refresh);
 connect(workflow,&StratigraphyWorkflow::statusChanged,this,&StratigraphyPage::setStatus);
 connect(workflow,&StratigraphyWorkflow::webResultReady,this,[this](const QJsonObject& payload){
  if(payload.value("kind").toString()==QStringLiteral("crosswell"))
   QTimer::singleShot(0,this,[this,payload]{showWebCrosswell(payload);});
 });
 connect(workflow,&StratigraphyWorkflow::crosswellCompleted,this,[this](const QJsonObject& payload){
  if(!m_openCrosswellReportOnFinish)return;
  m_openCrosswellReportOnFinish=false;
  QTimer::singleShot(0,this,[this,payload]{showWebCrosswell(payload);});
 });
 connect(workflow,&StratigraphyWorkflow::busyChanged,this,[this](bool busy){
  m_wells->setEnabled(!busy);
  if(m_section)m_section->setEditable(m_workflow->canEdit());
 });
 connect(workflow,&StratigraphyWorkflow::boundarySelected,this,[this](qlonglong well,const QString& id){selectObject(well,id);});
 connect(m_wells,&QListWidget::currentItemChanged,this,[this](QListWidgetItem* item){if(item){m_selectedWell=item->data(Qt::UserRole).toLongLong();m_selectedObject.clear();}});
 connect(m_wells,&QListWidget::itemChanged,this,[this]{
  updateAvailability();
  if(m_refreshing)return;
  QStringList ids;for(int i=0;i<m_wells->count();++i)if(m_wells->item(i)->checkState()==Qt::Checked)ids.append(QString::number(m_wells->item(i)->data(Qt::UserRole).toLongLong()));
  m_workflow->setViewOptions({{"checkedWells",ids.join(',')}});
 });
 connect(m_scope,&QComboBox::currentIndexChanged,this,[this]{updateAvailability();});
 connect(m_results,&QTableWidget::cellClicked,this,[this](int row,int){const auto rows=m_workflow->rows();if(row<rows.size())selectObject(rows[row].wellId,rows[row].id,rows[row].cycle);});
 refresh();
}
void StratigraphyPage::setStatus(const QString& message){m_status->setToolTip(message);m_status->setText(message.simplified());}
void StratigraphyPage::noteNotEditable(){
 if(m_workflow->isRunning())setStatus(tr("地层对比正在计算，请等待结束或取消后再试"));
 else setStatus(tr("当前不能编辑地层对比：工程未打开或为只读"));
}
void StratigraphyPage::applyClusterColors() {
 if(!m_wells||!m_workflow)return;
 // 井按相似聚类着色（对齐 Web workspace「井按相似聚类着色」）：同组同色——
 // 哪些井可连一目了然。色板复用领域层 zoneColor，无硬编码色字面量。
 QHash<qlonglong,int> groups;
 const auto& document=m_workflow->document();
 for(const auto& clustering:document.clusterings)if(clustering.id==document.activeClusteringId)
  for(const auto& member:clustering.members)groups[qlonglong(member.wellId)]=member.group;
 m_clusterGroups=groups;
 if(m_groupMenu){
  m_groupMenu->clear();
  QHash<int,int> counts;
  for(auto it=groups.constBegin();it!=groups.constEnd();++it)counts[it.value()]++;
  QList<int> sorted=counts.keys();std::sort(sorted.begin(),sorted.end());
  for(int group:sorted){
   auto* action=m_groupMenu->addAction(tr("组 %1（%2 口）——仅选中本组").arg(group+1).arg(counts.value(group)));
   action->setData(group);
  }
  if(sorted.isEmpty())m_groupMenu->addAction(tr("（尚未保存聚类分组）"))->setEnabled(false);
 }
 const QSignalBlocker colorBlock(m_wells); // 着色不是用户勾选，不触发持久化回环
 for(int i=0;i<m_wells->count();++i){
  auto* item=m_wells->item(i);
  const auto found=groups.constFind(item->data(Qt::UserRole).toLongLong());
  if(found==groups.constEnd()){item->setBackground(QBrush());item->setToolTip(QString());continue;}
  const int group=found.value();
  QColor tint=wellsection::zoneColor(group);
  tint.setAlpha(90);
  item->setBackground(tint);
  item->setToolTip(tr("相似聚类 组 %1——同组的井才可以连井对比").arg(group+1));
 }
}
QList<qlonglong> StratigraphyPage::selectedWells() const {
 if(!m_wells)return {};
 QList<qlonglong> ids;for(int i=0;i<m_wells->count();++i)if(m_wells->item(i)->checkState()==Qt::Checked)ids.append(m_wells->item(i)->data(Qt::UserRole).toLongLong());return ids;
}
bool StratigraphyPage::confirmReplace(){return !m_workflow->hasUnsavedChanges()||PaleoNotify::ask(this,tr("未保存的解释"),tr("当前方案有未保存修改，是否放弃并加载所选井或版本？"),PaleoNotify::AskButtons::DiscardCancel,PaleoNotify::AskDefault::Reject);} // #868
void StratigraphyPage::clearSelection(){m_selectedWell=0;m_selectedObject.clear();m_selectedCycle=false;if(m_name)m_name->clear();if(m_depth)m_depth->setValue(0);if(m_lock)m_lock->setChecked(false);if(m_source){m_source->clear();m_source->setToolTip({});}highlightSelection();}
void StratigraphyPage::selectObject(qlonglong well,const QString& id,bool cycle) {
 clearSelection();m_selectedWell=well;m_selectedObject=id;m_selectedCycle=cycle;
 for(const auto& row:m_workflow->rows())if(row.wellId==well&&row.id==id&&row.cycle==cycle) {
  m_name->setText(row.name);m_depth->setValue(row.top);m_lock->setChecked(row.locked);
  if(cycle){m_level->setCurrentIndex(m_level->findData(row.level.toInt()));m_direction->setCurrentIndex(m_direction->findData(row.direction));}
  QString evidenceText=tr("%1 / %2\n来源：%3 · %4\n初始深度：%5 m").arg(row.well,row.name,row.source,row.status).arg(row.original,0,'f',3);
  const auto evidence=QJsonDocument::fromJson(row.evidence.toUtf8()).object();
  if(evidence.contains("confidence"))
   evidenceText+=tr("\n置信度：%1（非概率）").arg(evidence.value("confidence").toDouble(),0,'f',3);
  const auto alternatives=evidence.value("alternatives").toArray();
  for(const auto& value:alternatives){
   const auto candidate=value.toObject();
   evidenceText+=tr("\n候选：%1 m · 证据 %2（非概率）")
     .arg(candidate.value("depth").toDouble(),0,'f',3)
     .arg(candidate.value("probability").toDouble(),0,'f',3);
  }
   m_source->setText(evidenceText);m_source->setToolTip(row.evidence);break;
 }
 highlightSelection();
}
void StratigraphyPage::refresh() {
 if (!isVisible()) {
  m_refreshPending = true;
  // Release the old project's plots and checked local well IDs even while hidden.
  if (m_reloadPreview && m_workflow->wells().isEmpty() && m_workflow->document().wells.empty()) {
   const QSignalBlocker blocker(m_wells);
   m_wells->clear();
   m_section->clearWells();
   m_results->setRowCount(0);
  }
  return;
 }
 m_refreshPending = false;
 m_refreshing=true;const auto wells=m_workflow->wells();
 QList<qlonglong> previous;QSet<qlonglong> checked;for(int i=0;i<m_wells->count();++i){auto* item=m_wells->item(i);const auto id=item->data(Qt::UserRole).toLongLong();previous.append(id);if(item->checkState()==Qt::Checked)checked.insert(id);}
 QList<qlonglong> current;for(const auto& w:wells)current.append(w.id);
 if(current!=previous){
  // 工作井组语义（对齐 Web workspace）：checked=在组内参与每一步。
  // 勾选集持久化在文档 viewState；首次（无持久状态）默认全选——
  // Web 的组内井默认全部参与，排除才取消勾选。
  QSet<qlonglong> persist;bool hasPersist=false;
  const auto viewObj=QJsonDocument::fromJson(QByteArray::fromStdString(m_workflow->document().viewStateJson)).object();
  const auto stored=viewObj["checkedWells"].toString();
  if(viewObj.contains("checkedWells")){hasPersist=true;for(const auto& part:stored.split(',',Qt::SkipEmptyParts))persist.insert(part.toLongLong());}
  QSignalBlocker blocker(m_wells);m_wells->clear();
  for(const auto& well:wells){auto* item=new QListWidgetItem(well.name,m_wells);item->setData(Qt::UserRole,well.id);
   const bool on=hasPersist?persist.contains(well.id):(checked.isEmpty()||checked.contains(well.id));
   item->setCheckState(on?Qt::Checked:Qt::Unchecked);}
 }
 applyClusterColors();
 const auto rows=m_workflow->rows();QSignalBlocker tableBlock(m_results);m_results->setRowCount(rows.size());
 for(int i=0;i<rows.size();++i){const auto& r=rows[i];const QString direction=r.direction==1?tr("正旋回"):r.direction==-1?tr("反旋回"):tr("方向待定");
   const auto evidence=QJsonDocument::fromJson(r.evidence.toUtf8()).object();const double confidence=evidence.value("confidence").toDouble(-1.0);
   const QString confidenceText=confidence>=0?QString::number(confidence,'f',3):QStringLiteral("—");
  const QStringList cells={r.well,r.name,r.level,QString::number(r.top,'f',3),
   QString::number(r.bottom,'f',3),r.cycle?direction:r.source,
   r.status+(r.locked?tr(" · 保护"):QString()),confidenceText};
  for(int c=0;c<cells.size();++c)m_results->setItem(i,c,new QTableWidgetItem(cells[c]));
 }
 if (m_saved->isVisible()) refreshVersions();
 updateAvailability();refreshPreview();m_refreshing=false;
 if(!m_selectedObject.isEmpty()){const auto id=m_selectedObject;const auto well=m_selectedWell;const bool cycle=m_selectedCycle;selectObject(well,id,cycle);}
}
void StratigraphyPage::showEvent(QShowEvent* event){
 QWidget::showEvent(event);m_workflow->refreshWells();
 // refreshWells normally emits changed, but a closed project or active task may skip it.
 if (m_refreshPending) refresh();
 if(!property("initialSplitApplied").toBool()) {
  setProperty("initialSplitApplied",true);
  QTimer::singleShot(0,this,[this]{
   const auto view=QJsonDocument::fromJson(QByteArray::fromStdString(m_workflow->document().viewStateJson)).object();
   if(view["top"].isDouble()&&view["bottom"].toDouble()>view["top"].toDouble())m_section->setDisplayDepthRange(view["top"].toDouble(),view["bottom"].toDouble());else fitFormation();
  });
 }
}
void StratigraphyPage::updateAvailability(){
 if(auto* b=findChild<QPushButton*>(QStringLiteral("autoDivideCycles")))
  b->setEnabled(m_workflow->canEdit());
}
void StratigraphyPage::highlightSelection(){
 if(!m_section)return;
 if(m_selectedWell<=0||m_selectedObject.isEmpty()){
  m_section->setSelectionHighlight(m_selectedWell,{});
  return;
 }
 for(const auto& row:m_workflow->rows()){
  if(row.wellId==m_selectedWell&&row.id==m_selectedObject&&row.cycle==m_selectedCycle){
   if(m_selectedCycle)
    m_section->setSelectionHighlight(m_selectedWell,{},row.top,row.bottom,row.id);
   else
    m_section->setSelectionHighlight(m_selectedWell,row.id);
   return;
  }
 }
 m_section->setSelectionHighlight(m_selectedWell,{});
}

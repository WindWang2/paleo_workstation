// 层：视图
#include "stratigraphypage.h"
#include "../../workflow/stratigraphyworkflow.h"
#include "../../workflow/stratigraphysectionlinks.h"
#include "../wellcomposite/multiwellview.h"
#include "../paleotheme.h"
#include <paleo_data/interpretation.h>
#include <QMenu>
#include "../wellcomposite/wellcompositecanvas.h"
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QLabel>
#include <QLineEdit>
#include <QJsonDocument>
#include <QTimer>
#include <algorithm>

void StratigraphyPage::connectPreview(WellComposite::WellCompositePanel *panel, qlonglong well) {
 using WellComposite::WellCompositeCanvas;
 connect(panel->canvas(),&WellCompositeCanvas::depthClicked,this,[this,well](double md){
  clearSelection();m_selectedWell=well;m_depth->setValue(md);m_name->clear();
  m_source->setText(tr("已拾取 MD %1 m；填写名称后新增内部界线。区域段须有明确的顶底界面。").arg(md,0,'f',3));
 });
 const auto select=[this,well](const QString& label){selectObject(well,m_markerIds.value(QString::number(well)+QLatin1Char('/')+label));};
 connect(panel->canvas(),&WellCompositeCanvas::markerSelected,this,select);
 connect(panel->canvas(),&WellCompositeCanvas::markerContextMenuRequested,this,[select](const QString& label,double){select(label);});
 connect(panel,&WellComposite::WellCompositePanel::boundaryDepthEdited,this,[this,well](const QString& label,double md,bool freePlacement){
  if(m_refreshing)return;
  const auto id=m_markerIds.value(QString::number(well)+QLatin1Char('/')+label);if(id.isEmpty())return;
  m_workflow->moveBoundaryWithSnap(well,id,md,freePlacement);
  refreshPreview(); // 拒绝越界等非法编辑时也立即回显工作流中的合法位置。
 });
}

void StratigraphyPage::refreshPreview() {
 using namespace WellComposite;
 const bool replaced=m_reloadPreview;const auto previousRange=m_section->displayDepthRange();
 m_section->setLinkScroll(false);
 if(replaced) {
  m_reloadPreview=false;m_section->clearPanels();int slot=0;
  QStringList previewWarnings;
  for(const auto& well:m_workflow->document().wells) {
   ComprehensiveWellData data;QString error;bool baseLoaded=true;
   if(!m_workflow->previewWellData(well.wellId,&data,&error,&baseLoaded)){setStatus(tr("井道预览装载失败：%1").arg(error));continue;}
   // #827：基础模型失败但解释版本还有派生曲线时，装载返回 true；必须显式提示，
   // 否则用户只看到「少了几条道」的正常界面。
   if(!baseLoaded) previewWarnings<<tr("井道 %1：基础模型读取失败（%2），当前仅显示解释派生曲线。")
       .arg(data.wellName.isEmpty()?QString::number(well.wellId):data.wellName,error);
   auto* panel=new WellCompositePanel(m_section,WellCompositePanel::PredictionScope::Comparison);panel->setProperty("wellId",qlonglong(well.wellId));
   panel->setObjectName(QStringLiteral("stratigraphyWell_%1").arg(well.wellId));
   panel->loadWellData(data);
   // #880：不再把道总宽钉成 panel 最小宽——井柱画布自带水平滚动条，窄预览区可挤窄对照。
   connectPreview(panel,well.wellId);m_section->setPanel(slot++,panel);
  }
  if(!previewWarnings.isEmpty()) setStatus(previewWarnings.join(QStringLiteral("\n")));
 }
 m_markerIds.clear();const auto rows=m_workflow->rows();const auto tracks=m_workflow->tracks();
 for(int i=0;i<m_section->slotCount();++i)if(auto* panel=m_section->panelAt(i)) {
  const auto well=panel->property("wellId").toLongLong();QVector<DepthTools::MarkerLine> markers;QHash<QString,int> names;
  for(const auto& row:rows)if(row.wellId==well&&!row.cycle)++names[row.name];
  for(const auto& row:rows)if(row.wellId==well&&!row.cycle) {
   const QString label=(row.role=="T70"||row.role=="T72"||row.role=="T73"||row.role=="T80")?row.role:(names[row.name]>1?row.name+QStringLiteral(" [%1]").arg(row.id):row.name);
   markers.append({row.top,label});m_markerIds[QString::number(well)+QLatin1Char('/')+label]=row.id;
  }
  panel->canvas()->setMarkerLines(markers);panel->setBoundaryAnnotationMode(true,m_workflow->canEdit());
   panel->canvas()->setMarkerDragRangeCallback([this,well](const QString& label){
    const auto id=m_markerIds.value(QString::number(well)+QLatin1Char('/')+label);
    return id.isEmpty()?QPair<double,double>{}:m_workflow->boundaryDragRange(well,id);
   });
  // 只更新已有曲线的显示数据，人工改线时保留预览的道顺序、宽度和显隐状态。
  for(const auto& base:panel->canvas()->tracks())if(auto curve=std::dynamic_pointer_cast<CurveTrack>(base)) {
   auto values=curve->curves();
   for(auto& value:values)for(const auto& track:tracks)if(track.wellId==well&&
       (value.name==track.mnemonic||value.name+" *"==track.mnemonic||track.mnemonic+" *"==value.name)) {
    value.name=track.mnemonic;value.depths=track.depths;value.values=track.values;break;
   }
   curve->setCurves(values);
  }
 }
 // stratigraphy-web/crosswell-links/v1 consumption: resolve the persistent
 // document links of every adjacent well pair into overlay display geometry.
 // Pairs without persistent links keep the legacy same-name fallback inside
 // the overlay; manual/confirmed/dangling styling is decided there.
 {
  QVector<CorrelationLinkSet> sets;
  qlonglong previousWell=0;bool havePrevious=false;
  for(int i=0;i<m_section->slotCount();++i)if(auto* panel=m_section->panelAt(i)) {
   const qlonglong well=panel->property("wellId").toLongLong();
   if(well&&havePrevious) {
    const auto resolved=paleo::stratigraphy_web::resolveSectionLinks(
        m_workflow->document(),previousWell,well);
    if(!resolved.empty()) {
     CorrelationLinkSet set;set.leftWellId=previousWell;set.rightWellId=well;
     for(const auto& link:resolved) {
      CorrelationLinkDisplay row;
      row.leftMd=link.leftMd;row.rightMd=link.rightMd;row.name=link.name;
      row.status=link.status;row.source=link.source;row.level=link.level;
      row.controlOffset=link.controlOffset;row.dangling=link.dangling;row.linkId=link.linkId;
      set.links.append(row);
     }
     sets.append(set);
    }
   }
   if(well){previousWell=well;havePrevious=true;}
  }
  m_section->setCorrelationLinkSets(sets);
 }
 // 连井编辑手势接线（一次性）：拖画新建/弯折调整/右键菜单。
 if(!m_section->property("linkGesturesWired").toBool()) {
  m_section->setProperty("linkGesturesWired",true);
  // 端点捕捉：落点深度 4 像素容差内存在界线对象则引用对象，否则自由深度。
  const auto snap=[this](qlonglong well,double md,QString* objectId)->double {
   double best=md;QString bestId;double bestDist=qQNaN();
   for(const auto& row:m_workflow->rows())if(row.wellId==well&&!row.cycle) {
    const double dist=std::abs(row.top-md);
    if(!std::isfinite(bestDist)||dist<bestDist){bestDist=dist;best=row.top;bestId=row.id;}
   }
   // 容差按首块面板约 4 像素折算深度；拿不到面板退化为 1m。
   double tolerance=1.0;
   for(int i=0;i<m_section->slotCount();++i)if(auto* panel=m_section->panelAt(i)) {
    auto* canvas=panel->canvas();
    const double span=canvas->visibleBottomDepth()-canvas->visibleTopDepth();
    const int height=canvas->depthViewport()?canvas->depthViewport()->height():0;
    if(span>0&&height>0){tolerance=span/qMax(1,height)*4.0;break;}
   }
   if(!bestId.isEmpty()&&bestDist<=tolerance){*objectId=bestId;return best;}
   objectId->clear();return md;
  };
  connect(m_section,&WellComposite::MultiWellView::manualLinkDragged,this,
          [this,snap](qlonglong lw,double ld,qlonglong rw,double rd){
   QString leftObject,rightObject;
   const double leftDepth=snap(lw,ld,&leftObject);
   const double rightDepth=snap(rw,rd,&rightObject);
   m_workflow->addManualLink(lw,leftObject,leftDepth,rw,rightObject,rightDepth);
  });
  connect(m_section,&WellComposite::MultiWellView::linkBendDragged,this,
          [this](const QString& linkId,double offset){m_workflow->setLinkControlOffset(linkId,offset);});
  connect(m_section,&WellComposite::MultiWellView::linkMenuRequested,this,
          [this](const QString& linkId,const QPoint& globalPos){
   QString objectId,status;double offset=0.0;bool found=false;
   for(const auto& link:m_workflow->document().links)if(link.id==linkId.toStdString()) {
    objectId=QString::fromStdString(link.id);status=QString::fromStdString(link.status);
    offset=link.controlOffset;found=true;break;
   }
   if(!found)return;
   QMenu menu(this);
   auto* remove=menu.addAction(tr("删除连接"));
   QAction* reset=nullptr;
   if(std::abs(offset)>1e-9)reset=menu.addAction(tr("重置弯折"));
   auto* chosen=menu.exec(globalPos);
   if(chosen==remove)m_workflow->removeLink(linkId);
   else if(reset&&chosen==reset)m_workflow->setLinkControlOffset(linkId,0.0);
  });
 }
 m_section->setDatumMarker(m_flatten->currentData().toString());
 m_section->setLinkScroll(true);
 if(replaced) {
  QTimer::singleShot(0,this,[this]{
   const auto view=QJsonDocument::fromJson(QByteArray::fromStdString(m_workflow->document().viewStateJson)).object();
   if(view["top"].isDouble()&&view["bottom"].toDouble()>view["top"].toDouble())m_section->setDisplayDepthRange(view["top"].toDouble(),view["bottom"].toDouble());else fitFormation();
  });
 }else m_section->setDisplayDepthRange(previousRange.first,previousRange.second);
 const auto range=m_section->displayDepthRange();m_rangeTop->setValue(range.first);m_rangeBottom->setValue(range.second);
}

// 层：功能
#include "stratigraphyworkflow_state.h"
#include "stratigraphywebworkflow.h"
#include "stratigraphygeometry.h"
#include "../io/areamodel.h"
#include "../io/lasalias.h"
#include "catalog/wellavailability.h"
#include "catalog/areawellprojection.h"
#include "../services/paleotaskservice.h"
#include "../services/wellreadiness.h"
#include <paleo_stratigraphy/quick_workflow.h>
#include <paleo_stratigraphy/time_depth_selection.h>
#include <QDateTime>
#include <QUuid>
#include <QPointer>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonArray>
#include <QFile>
#include <QSaveFile>
#include <QDir>
#include "../domain/arearules.h"
#include "../domain/wellnumeric.h"
#include <algorithm>
#include <cmath>
using namespace paleo::data;
using namespace paleo::stratigraphy;
namespace { QString text(const std::string &s) { return QString::fromUtf8(s); }
void require(bool ok, const std::string &error) { if(!ok) throw std::runtime_error(error); }
template<class T> void checkPlan(const T &plan) {
 if (plan.ready()) return;
 std::string errors;
 for (const auto &issue:plan.issues) if(issue.blocking) errors+=issue.message+"\n";
 throw std::runtime_error(errors.empty()?"资料或模板尚未确认":errors);
}

bool listProjectInterpretations(DataService &service, const std::string &path, bool readOnly,
                                std::vector<InterpretationSummary> &versions, std::string &error) {
 if(service.listInterpretations(versions,error))return true;
 if(readOnly || error.find("no such table: interpretations")==std::string::npos)return false;
 // The pre-interpretation schema lacks both tables. A surviving revision table
 // without its parent indicates damage: report the original catalog error.
 std::vector<InterpretationRevisionSummary> revisions;
 std::string revisionError;
 if(service.listInterpretationRevisions({},revisions,revisionError) ||
    revisionError.find("no such table: interpretation_revisions")==std::string::npos)return false;
 return service.openProject(path,error) && service.listInterpretations(versions,error);
}

bool cachedCurveWells(const QString &project, QList<StratigraphyWell> &wells) {
 QVector<CatalogEntity> rows;
 if(!cachedAreaWellRows(project,rows))return false;
 wells.clear();
 for(const auto &row:rows) {
  if(row.extra.value("wellHasCurveData").toBool())
   wells.append({row.extra.value("areaModelWellId").toLongLong(),row.name});
 }
 // Match DataService::listWells (SQLite BINARY order on UTF-8 names).
 std::sort(wells.begin(),wells.end(),[](const auto &a,const auto &b){return a.name.toUtf8()<b.name.toUtf8();});
 return true;
}

bool captureReadOnlyPreviewSnapshot(const DataService &service,
                                    const CorrelationInputRequest &request,
                                    CorrelationInputSnapshot &result,
                                    std::string &error,
                                    const CancelCheck &cancelled) {
 result={};
 CorrelationInputSnapshot snapshot;
 long long totalValues=0;
 for(const auto &selection:request.wells) {
  if(cancelled&&cancelled()){error="操作已取消";return false;}
  CorrelationWellInput input;
  input.wellId=selection.wellId;
  input.curveId=selection.curveId;
  input.processed=selection.processed;
  if(!service.readWellInfo(selection.wellId,input.well,error,false))return false;
  CurveWindowResult window;
  CurveReadOptions opts;
  opts.cancelled=cancelled;
  opts.maxSamples=std::min(1000000LL,16000000-totalValues);
  if(!service.readCurveDepthWindow(selection.curveId,request.firstDepth,request.lastDepth,
                                   selection.processed,window,error,opts))return false;
  input.depthInfo=window.depthInfo;
  auto slice=std::move(window.curve);
  totalValues+=static_cast<long long>(slice.depths.size());
  if(totalValues>16000000){error="输入曲线超过本次1600万样点预算，请缩小井组或深度区间";return false;}
  if(slice.depths.empty()){error="所选曲线在请求区间没有样点";return false;}
  input.logTvdValues=std::move(window.tvdValues);
  input.logTvdssValues=std::move(window.tvdssValues);
  input.rawLogValues=slice.rawValues;
  input.sourceQuality=slice.quality;
  input.log.id="source-curve-"+std::to_string(slice.curveId);
  input.log.name=slice.name;
  input.log.kind="SOURCE_LOG";
  input.log.unit=slice.unit;
  input.log.axisKind=input.depthInfo.depthType;
  input.log.axisUnit=input.depthInfo.depthUnit;
  input.log.axis=slice.depths;
  input.log.values=slice.values;
  input.log.quality.resize(slice.values.size(),0);
  for(size_t i=0;i<input.log.values.size();++i) {
   if(!std::isfinite(input.log.axis[i])){error="输入曲线含无效深度；请先核对源资料";return false;}
   if((slice.quality[i]&1)||!std::isfinite(input.log.values[i])) {
    input.log.values[i]=Missing;
    input.log.quality[i]=1;
   }
  }
  if(input.depthInfo.depthType.empty()||input.depthInfo.depthUnit.empty())
   input.warnings.push_back("曲线深度类型或单位尚未确认");
  input.warnings.push_back("当前工程为只读模式，仅预览井曲线（未写入输入快照）");
  snapshot.wells.push_back(std::move(input));
 }
 result=std::move(snapshot);
 return true;
}

}
StratigraphyWorkflow::StratigraphyWorkflow(PaleoTaskService *tasks,QObject *parent)
 :QObject(parent),d(std::make_unique<State>()) { d->tasks=tasks; bindWebWorkflow(); }
StratigraphyWorkflow::~StratigraphyWorkflow() { if(d->task) d->task->requestCancel(); }
void StratigraphyWorkflow::setTaskService(PaleoTaskService *tasks) { d->tasks=tasks; bindWebWorkflow(); }
void StratigraphyWorkflow::setProject(const QString &project,bool readOnly) {
 ++d->generation; if(d->task) d->task->requestCancel(); d->task=nullptr;
 if(d->web) d->web->setProject(project,project.isEmpty()?QString():project+QStringLiteral("/artifacts/metadata/project.sqlite"),readOnly);
 d->project=project;d->path=project.isEmpty()?QString():paleo::area_model::directory(project);
 d->readOnly=readOnly; d->revision=d->savedRevision=d->nextRevision=0; d->dirty=false;d->wells.clear(); d->document={};d->history.clear();d->future.clear();d->preferred={};
 d->documentError.clear();
 if(!d->path.isEmpty()) {
  DataService service;std::string error;std::vector<WellSummary> wells;
  const auto path=d->path.toStdString();
  const bool opened=service.openProjectReadOnly(path,error);
  const bool cached=opened && cachedCurveWells(project,d->wells);
  if(opened && (cached || service.listWells(wells,error))) {
   QHash<qlonglong,WellDataAvailability> support;QString supportError;
   if(!cached && readWellDataAvailability(service,support,&supportError,&wells)) {
    // 井道预览和人工地层划分只需要曲线；井震计算在执行时校验时深。
    for(const auto &w:wells)if(support.value(w.id).curves)d->wells.append({w.id,text(w.name)});
   } else if(!cached) emit statusChanged(supportError);
   std::vector<InterpretationSummary> versions;
   if(!listProjectInterpretations(service,path,readOnly,versions,error)) {
    d->documentError=tr("解释方案列表读取失败：%1").arg(text(error));emit statusChanged(d->documentError);
   } else if(!versions.empty()) {
    // #828：最新修订读取失败必须如实报错——readInterpretationRevision() 失败会
    // 先把 document 清空，静默当作「没有解释」会让用户以为工程里没有版本，
    // 随后重新加载井再保存还会盖掉原修订。
    std::string detail;
    if(!service.readInterpretationRevision(versions.back().id,{},d->document,detail)) {
     d->document={};
     d->documentError=tr("解释版本读取失败（%1 · %2）：%3")
         .arg(text(versions.back().name),text(versions.back().revision),text(detail));
     emit statusChanged(d->documentError);
    }
   }
  } else emit statusChanged(text(error));
 }
 emit busyChanged(false);emit documentReplaced();emit changed();
}
QString StratigraphyWorkflow::documentLoadError() const {return d->documentError;}
QList<StratigraphyWell> StratigraphyWorkflow::wells() const {return d->wells;}
bool StratigraphyWorkflow::canEdit() const {return !d->path.isEmpty()&&!d->readOnly&&!d->task&&!isWebRunning();}
void StratigraphyWorkflow::refreshWells() {
 if(isRunning()||d->path.isEmpty())return;
 if(cachedCurveWells(d->project,d->wells)){emit changed();return;}
 DataService service;std::string error;std::vector<WellSummary> wells;
 if(!service.openProjectReadOnly(d->path.toStdString(),error)||!service.listWells(wells,error)){emit statusChanged(text(error));return;}
 QHash<qlonglong,WellDataAvailability> support;QString supportError;
 if(!readWellDataAvailability(service,support,&supportError,&wells)){emit statusChanged(supportError);return;}
 d->wells.clear();for(const auto &well:wells)if(support.value(well.id).curves)d->wells.append({well.id,text(well.name)});emit changed();
}
QList<StratigraphyTrack> StratigraphyWorkflow::tracks() const {
 QList<StratigraphyTrack> result;
 if (d->document.wells.empty()) return result;
 const auto policy=conventions();
 for(const auto &w:d->document.wells) {
  const auto append=[&](const InterpretationSeries &s,bool raw=false){
   const QString basis=raw?(w.input.depthInfo.depthType.empty()?policy.depthType:text(w.input.depthInfo.depthType)):text(s.axisKind);
   if(basis!="MD"||s.axis.size()!=s.values.size())return;
   QString unit=raw?text(w.input.depthInfo.depthUnit):text(s.axisUnit);if(unit.isEmpty())unit=raw?policy.depthUnit:text(s.axisUnit);
   const auto scale=paleo::wellnumeric::depthScaleToMetres(unit);if(!scale)return;
   StratigraphyTrack track;track.wellId=w.wellId;track.name=text(w.name);track.mnemonic=text(s.name)+(s.segmentId.empty()?QString():QStringLiteral(" [")+text(s.segmentId)+"]")+(s.status=="stale"?QStringLiteral(" *"):QString());
   for(size_t i=0;i<s.axis.size();++i){track.depths.append(float(s.axis[i]*(*scale)));track.values.append(i<s.quality.size()&&(s.quality[i]&5)?qQNaN():float(s.values[i]));}
   result.append(std::move(track));
  };append(w.input.log,true);for(const auto &s:w.series)append(s);
 }
 return result;
}
QList<StratigraphyRow> StratigraphyWorkflow::rows() const {
 QList<StratigraphyRow> result;
 for(const auto &w:d->document.wells) {
  for(const auto &b:w.boundaries) result.append({w.wellId,text(w.input.well.wellName),text(b.id),text(b.name),tr("界面"),text(b.status),b.md,b.md,false,b.locked,0,text(b.source),text(b.evidenceJson),{},{},b.originalMd,text(b.role)});
  for(const auto &c:w.cycles) {
   const auto top=std::find_if(w.boundaries.begin(),w.boundaries.end(),[&](const auto &b){return b.id==c.topBoundaryId;});
   const auto bottom=std::find_if(w.boundaries.begin(),w.boundaries.end(),[&](const auto &b){return b.id==c.bottomBoundaryId;});
   if(top!=w.boundaries.end()&&bottom!=w.boundaries.end()) result.append({w.wellId,text(w.input.well.wellName),text(c.id),text(c.name),QString::number(c.level),text(c.status),top->md,bottom->md,true,false,c.direction,text(c.source),{},text(c.segmentId),text(c.parentId),top->md});
  }
 }
 return result;
}
void StratigraphyWorkflow::calculate(const QList<qlonglong>& wells,bool subdivide,const QString& segment){if(subdivide&&!canSubdivide(wells,segment)){emit statusChanged(tr("勾选井须与已加载井一致，并具有所选段的有效顶底界面"));return;}runCalculation(wells,subdivide?1:0,segment);}
void StratigraphyWorkflow::loadWells(const QList<qlonglong>& wells){runCalculation(wells,2);}
void StratigraphyWorkflow::derive(const QString& segment){runCalculation({},3,segment);}
void StratigraphyWorkflow::propagate(const QList<StratigraphyAssignment>& assignments,const QString& segment){runCalculation({},4,segment,assignments);}
void StratigraphyWorkflow::runCalculation(const QList<qlonglong> &wells,int mode,const QString& segment,const QList<StratigraphyAssignment>& assignments) {
 if(isRunning()){emit statusChanged(tr("当前任务正在运行，请稍候完成"));return;}
 if(!d->tasks||d->path.isEmpty()){emit statusChanged(tr("请先打开工程"));return;}
 if(d->readOnly&&mode!=2){emit statusChanged(tr("当前工程为只读模式，无法执行计算或修改；仍可点击「加载井道图」预览曲线"));return;}
 if(wells.isEmpty()&&mode<3){emit statusChanged(tr("请先在左侧勾选至少一口井"));return;}
 const auto path=d->path.toStdString();const auto generation=d->generation;const bool readOnlyPreview=(d->readOnly&&mode==2);
 auto result=std::make_shared<InterpretationDocument>(d->document);const auto preferred=d->preferred;
 auto *task=d->tasks->start(tr("地层对比"),[path,wells,mode,segment,assignments,result,preferred,readOnlyPreview](PaleoTask *task)->QString {
  try {
   DataService service;std::string error;
   require(readOnlyPreview?service.openProjectReadOnly(path,error):service.openProject(path,error),error);
   const auto g=paleo::stratigraphy_native::geometry(service,result->viewStateJson);const CancelCheck cancel=[task]{return task->cancelRequested();};
   if(mode==2) {
    CorrelationInputRequest preview;
    // Loading a well chart is a preview operation; ambiguous or absent GR
    // must not prevent displaying the other available tracks. Calculations
    // still resolve and validate GR independently in mode 0.
    for(const auto id:wells){
     CorrelationWellSelection input;input.wellId=id;
     std::vector<DataEntry> curves;require(service.listData("curves",id,curves,error),error);
     auto usable=std::find_if(curves.begin(),curves.end(),[](const auto& curve){
      return curve.count>0&&LasAliasMap::shared().canonicalCurve(QString::fromStdString(curve.name))==QLatin1String("GR");
     });
     if(usable==curves.end())usable=std::find_if(curves.begin(),curves.end(),[](const auto& curve){return curve.count>0;});
     if(usable==curves.end())throw std::runtime_error("所选井没有可读取的曲线");
     input.curveId=usable->id;
     const auto chosen=std::find_if(preferred.wells.begin(),preferred.wells.end(),[id](const auto& well){return well.wellId==id;});
     if(chosen!=preferred.wells.end()&&std::any_of(curves.begin(),curves.end(),[&](const auto& curve){return curve.id==chosen->curveId&&curve.count>0;}))input.curveId=chosen->curveId;
     preview.wells.push_back(input);
    }
    CorrelationInputSnapshot snapshot;
    if(readOnlyPreview)
     require(captureReadOnlyPreviewSnapshot(service,preview,snapshot,error,cancel),error);
    else
     require(service.captureCorrelationInputs(preview,snapshot,error,cancel),error);
    InterpretationDocument loaded;loaded.id=QUuid::createUuid().toString(QUuid::WithoutBraces).toStdString();
    loaded.name="地层对比";loaded.created=QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs).toStdString();
    loaded.profile=result->profile;loaded.viewStateJson=result->viewStateJson;loaded.snapshot=std::move(snapshot);loaded.projectId=loaded.snapshot.projectId;
    for(const auto& input:loaded.snapshot.wells){WellInterpretation w;w.wellId=input.wellId;w.name=input.well.wellName;w.input=input;for(const auto& warn:input.warnings)if(std::find(w.warnings.begin(),w.warnings.end(),warn)==w.warnings.end())w.warnings.push_back(warn);loaded.wells.push_back(std::move(w));}
    *result=std::move(loaded);
   } else if(mode>=3) {
    if(result->wells.empty())throw std::runtime_error("请先加载井资料");
    if(mode==3)*result=deriveForSegments(*result,g,cancel,{},segment.toStdString());
    if(mode==4) {
     std::vector<TemplateAssignment> templateAssignments;
     for(const auto& row:assignments) {
      const auto key=row.key.split('|');if(key.size()!=2)continue;
      InterpretationTemplate t;require(service.readReferenceTemplate(key[0].toStdString(),key[1].toStdString(),t,error),error);
      templateAssignments.push_back({row.well,row.segment.toStdString(),t});
     }
     *result=propagateTemplates(*result,templateAssignments,g,cancel,{},segment.toStdString());
    }
   } else if(mode==0) {
    std::vector<long long> selected(wells.begin(),wells.end());
    auto plan=planQuickInputs(service,selected,preferred);
    for(const auto& issue:plan.issues)if(issue.blocking&&issue.field!="timeDepth"&&issue.field!="coordinates"&&issue.field!="trajectory")throw std::runtime_error(issue.message);
    for(auto& row:plan.request.wells){const auto explicitSource=std::find_if(preferred.wells.begin(),preferred.wells.end(),[&](const auto& w){return w.wellId==row.wellId;});if(explicitSource==preferred.wells.end()||!explicitSource->timeDepthId)row.timeDepthId=0;}
    auto selection=selectTimeDepthCandidates(service,plan.request,g,cancel,result->wells);checkPlan(selection);
    CorrelationInputSnapshot snapshot;require(service.captureCorrelationInputs(selection.request,snapshot,error,cancel),error);
    const bool same=result->wells.size()==selected.size()&&std::all_of(result->wells.begin(),result->wells.end(),[&](const auto &well){return std::find(selected.begin(),selected.end(),well.wellId)!=selected.end();});
    InterpretationDocument doc=same?*result:InterpretationDocument{};
    if(!same){doc.profile=result->profile;doc.templates=result->templates;doc.activeTemplateId=result->activeTemplateId;doc.viewStateJson=result->viewStateJson;}
    if(!same)doc.id=QUuid::createUuid().toString(QUuid::WithoutBraces).toStdString();
    doc.name="地层对比";doc.created=QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs).toStdString();
    const bool changed=doc.snapshot.fingerprint!=snapshot.fingerprint;
    doc.snapshot=std::move(snapshot);doc.projectId=doc.snapshot.projectId;
    for(auto &well:doc.wells)for(const auto &input:doc.snapshot.wells)if(well.wellId==input.wellId) {
      well.input=input;if(changed){for(auto &series:well.series)series.status="stale";for(auto &cycle:well.cycles)cycle.status="review";}
    }
    *result=calculateHorizons(doc,g,cancel);
    for(const auto &issue:selection.issues)for(auto &well:result->wells)
     if((!issue.wellId||issue.wellId==well.wellId)&&std::find(well.warnings.begin(),well.warnings.end(),issue.message)==well.warnings.end())well.warnings.push_back(issue.message);
    for(auto& well:result->wells)for(auto& boundary:well.boundaries){auto evidence=QJsonDocument::fromJson(QByteArray::fromStdString(boundary.evidenceJson)).object();evidence["timeDepthResourceId"]=QString::number(well.input.timeDepthId);boundary.evidenceJson=QJsonDocument(evidence).toJson(QJsonDocument::Compact).toStdString();}
    if(!result->runs.empty()) {
     auto parameters=QJsonDocument::fromJson(QByteArray::fromStdString(result->runs.back().parametersJson)).object();
     parameters["timeDepthSelection"]=QJsonDocument::fromJson(QByteArray::fromStdString(selection.auditJson)).object();
     result->runs.back().parametersJson=QJsonDocument(parameters).toJson(QJsonDocument::Compact).toStdString();
    }
   } else {
    if(result->wells.empty())throw std::runtime_error("请先计算区域界面");
    auto discovery=discoverQuickReferences(service,g,cancel,2.0);
    std::vector<InterpretationTemplate> stored;require(service.listReferenceTemplates(stored,error),error);
    stored.insert(stored.end(),discovery.templates.begin(),discovery.templates.end());
    for(const auto &candidate:stored)
     if(std::none_of(result->templates.begin(),result->templates.end(),[&](const auto &t){return t.id==candidate.id&&t.version==candidate.version;}))result->templates.push_back(candidate);
    auto plan=planQuickTemplates(*result,g,0,segment.toStdString(),2.0,discovery.manualReferences);checkPlan(plan);
    for(const auto &reference:plan.manualReferences)for(auto &well:result->wells)
     if(well.wellId==reference.wellId&&well.cycles.empty()&&
        std::any_of(plan.segmentPlans.begin(),plan.segmentPlans.end(),[&](const auto &segment){return segment.referenceWellId==reference.wellId;})&&
        std::none_of(well.boundaries.begin(),well.boundaries.end(),[](const auto &boundary){return boundary.locked||boundary.source=="manual";})) {
      auto computed=well.boundaries;well.boundaries=reference.boundaries;well.cycles=reference.cycles;
      for(auto &boundary:computed){boundary.role="candidate:"+boundary.role;boundary.name+=" 地震计算候选";boundary.id+="-reference-candidate";well.boundaries.push_back(boundary);}
     }
    for(const auto &candidate:plan.candidates)
     if(std::none_of(result->templates.begin(),result->templates.end(),[&](const auto &t){return t.id==candidate.id&&t.version==candidate.version;}))result->templates.push_back(candidate);
    auto view=QJsonDocument::fromJson(QByteArray::fromStdString(result->viewStateJson)).object();
    view["uniformTemplatePlan"]=QJsonDocument::fromJson(QByteArray::fromStdString(plan.recommendationJson)).object();
    result->viewStateJson=QJsonDocument(view).toJson(QJsonDocument::Compact).toStdString();
    for(const auto &issue:plan.issues)for(auto &well:result->wells)
     if((!issue.wellId||issue.wellId==well.wellId)&&std::find(well.warnings.begin(),well.warnings.end(),issue.message)==well.warnings.end())well.warnings.push_back(issue.message);
    *result=deriveForSegments(*result,g,cancel,{},segment.toStdString());
    *result=propagateTemplates(*result,plan.assignments,g,cancel,{},segment.toStdString());
    if(!result->runs.empty()) {
     auto parameters=QJsonDocument::fromJson(QByteArray::fromStdString(result->runs.back().parametersJson)).object();
     parameters["uniformTemplatePlan"]=QJsonDocument::fromJson(QByteArray::fromStdString(plan.recommendationJson)).object();
     result->runs.back().parametersJson=QJsonDocument(parameters).toJson(QJsonDocument::Compact).toStdString();
    }
   }
   return {};
  }catch(const std::exception &e){return QString::fromUtf8(e.what());}
 });d->task=task;emit busyChanged(true);
 emit statusChanged(mode==2?tr("正在加载 %1 口井道图…").arg(wells.size()):tr("正在执行地层对比计算…"));
 connect(task,&PaleoTask::finished,this,[this,task,result,generation,mode,readOnlyPreview] {
  if(generation!=d->generation)return;d->task=nullptr;emit busyChanged(false);
  if(task->state()!=PaleoTask::State::Succeeded){emit statusChanged(task->errorText());return;}
  d->history.clear();d->future.clear();d->document=std::move(*result);if(readOnlyPreview)d->markSaved();else d->advanceRevision();emit documentReplaced();QStringList diagnostics;
  for(const auto &w:d->document.wells)for(const auto &message:w.warnings)diagnostics.append(text(message));
  diagnostics.removeDuplicates();emit changed();
  emit statusChanged(mode==2?tr("已加载 %1 口井，可直接进行 MD 地层对比与界线编辑。资料诊断在“更多设置与历史”中查看。").arg(d->document.wells.size())
      :diagnostics.isEmpty()?tr("计算完成，请复核并保存分层版本"):tr("计算完成，请复核结果；详细资料与计算诊断在“更多设置与历史”中查看。"));
 });
}
void StratigraphyWorkflow::save() {
 if(d->readOnly||isRunning()||d->document.wells.empty())return;
 DataService service;std::string error;InterpretationCommitResult result;
 for(const auto& well:d->document.wells){const auto issues=validateInterpretation(well);if(!issues.empty()){emit statusChanged(QString::fromStdString(issues.front()));return;}}
 InterpretationCommitOptions options;options.expectedHeadRevision=d->document.revision;
 options.idempotencyKey=QUuid::createUuid().toString(QUuid::WithoutBraces).toStdString();
 if(!service.openProject(d->path.toStdString(),error)||!service.commitInterpretation(d->document,options,result,error)) {emit statusChanged(text(error));return;}
 d->document.parentRevision=d->document.revision;d->document.id=result.interpretationId;d->document.revision=result.revision;d->markSaved();emit changed();
 emit statusChanged(tr("分层版本已保存到工区数据服务"));emit saved();
}
void StratigraphyWorkflow::activateClassification(qlonglong wellId) {
 if(d->readOnly||isRunning()||d->dirty||d->document.revision.empty()) {emit statusChanged(tr("请先保存分层版本"));return;}
 const auto it=std::find_if(d->document.wells.begin(),d->document.wells.end(),[&](const auto &well){return well.wellId==wellId;});
 if(it==d->document.wells.end())return;
 auto boundaries=it->boundaries;
 boundaries.erase(std::remove_if(boundaries.begin(),boundaries.end(),[](const auto &b){return !std::isfinite(b.md);}),boundaries.end());
 std::sort(boundaries.begin(),boundaries.end(),[](const auto &a,const auto &b){return a.md<b.md;});
 QStringList names;for(const auto &b:boundaries) {
  const QString name=text(b.name).trimmed();
  if(!std::isfinite(b.md)||b.role.starts_with("candidate:")||b.status=="stale"||name.isEmpty()||
     (b.role=="cycle"&&b.status!="confirmed")||b.role=="observed_limit")continue;
  if(!names.contains(name))names.append(name);
 }
 if(names.size()<2){emit statusChanged(tr("至少需要两个有效地层界面"));return;}
 const QString path=AreaRules::configFilePath(d->project);QJsonObject configuration;QFile input(path);
 if(input.exists()) {
  if(!input.open(QIODevice::ReadOnly)){emit statusChanged(input.errorString());return;}
  QJsonParseError error;const auto json=QJsonDocument::fromJson(input.readAll(),&error);
  if(error.error!=QJsonParseError::NoError||!json.isObject()){emit statusChanged(tr("工程参数文件无效，未写入"));return;}
  configuration=json.object();input.close();
 }
 configuration["sequence_boundaries"]=QJsonArray::fromStringList(names);
 if(!names.contains(configuration.value("target_horizon").toString()))configuration["target_horizon"]=names.first();
 const QString target=configuration.value("target_horizon").toString();
 if(names.isEmpty()||target.trimmed().isEmpty()||!names.contains(target)){
  emit statusChanged(tr("工程参数校验失败：地层界面名称或目标层位无效，未写入"));return;
 }
 const QByteArray payload=QJsonDocument(configuration).toJson();
 QSaveFile output(path);
 output.setDirectWriteFallback(false);
 if(!output.open(QIODevice::WriteOnly)){emit statusChanged(output.errorString().isEmpty()?tr("工程参数写入失败"):output.errorString());return;}
 if(output.write(payload)!=payload.size()){
  const QString why=output.errorString();
  output.cancelWriting();
  emit statusChanged(why.isEmpty()?tr("工程参数写入不完整"):why);
  return;
 }
 if(!output.commit()){emit statusChanged(output.errorString().isEmpty()?tr("工程参数写入失败"):output.errorString());return;}
 AreaRules::setProjectDir(d->project);emit classificationChanged(names);
 emit statusChanged(tr("已将所选井的地层界面应用到当前工程，分层版本与原始资料均可追溯"));
}
QList<StratigraphyResource> StratigraphyWorkflow::resources(qlonglong well,const QString &kind) const {
 QList<StratigraphyResource> result;DataService service;std::string error;std::vector<DataEntry> entries;
 if(!service.openProjectReadOnly(d->path.toStdString(),error)||!service.listData(kind.toStdString(),well,entries,error))return result;
 for(const auto &entry:entries)result.append({entry.id,text(entry.name)});return result;
}
void StratigraphyWorkflow::chooseResource(qlonglong well,const QString &kind,qlonglong id) {
 if(d->task||d->readOnly)return;
 if(kind=="T70"||kind=="T72"||kind=="T73"||kind=="T80") {
  auto &h=d->preferred.horizons;const auto role=kind.toStdString();
  h.erase(std::remove_if(h.begin(),h.end(),[&](const auto &x){return x.role==role;}),h.end());
  if(id)h.push_back({id,role});return;
 }
 auto &wells=d->preferred.wells;
 auto it=std::find_if(wells.begin(),wells.end(),[&](const auto &w){return w.wellId==well;});
 if(it==wells.end()){CorrelationWellSelection selection;selection.wellId=well;wells.push_back(selection);it=std::prev(wells.end());}
 if(kind=="curves")it->curveId=id;
 else if(kind=="time_depth")it->timeDepthId=id;
 else if(kind=="trajectories")it->trajectoryId=id;
 else if(kind=="manual4")it->intervalTrackId=id;
 else if(kind=="manual3")it->manualLevel3TrackId=id;
 else if(kind=="formation")it->formationTrackId=id;
}
StratigraphyConventions StratigraphyWorkflow::conventions() const {
 DataService service;std::string error;CorrelationProjectConventions value;
 if(service.openProjectReadOnly(d->path.toStdString(),error))service.readCorrelationProjectConventions(value,error);
 return {text(value.depthType),text(value.depthUnit),text(value.timeUnit),text(value.evidence),value.allowProvisionalAlignment};
}
void StratigraphyWorkflow::setConventions(const StratigraphyConventions &value) {
 if(d->readOnly||d->task)return;
 DataService service;std::string error;CorrelationProjectConventions policy;
 policy.depthType=value.depthType.toStdString();policy.depthUnit=value.depthUnit.toStdString();
 policy.timeUnit=value.timeUnit.toStdString();policy.evidence=value.evidence.toStdString();policy.allowProvisionalAlignment=value.provisional;
 if(!service.openProject(d->path.toStdString(),error)||!service.saveCorrelationProjectConventions(policy,error))emit statusChanged(text(error));
 else emit statusChanged(tr("项目约定已保存，原始数值与单位声明保持来源记录"));
}

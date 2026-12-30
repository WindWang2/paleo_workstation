// 层：视图
#include "paleomainwindow.h"
#include "paleomainwindow_impl.h"
#include "../services/previewdoc.h"
#include "paleotheme_tokens.h"
#include "common/screenfit.h"
#include "workflow/documentsession.h"
#include "workflow/sectionworkbench.h"
#include "seismicsection/timedepthalignmentdialog.h"
#include "../catalog/datacatalog_api.h"
#include "services/paleotaskservice.h"

#include "services/timedepthalignment.h"
#include <QApplication>
#include <QComboBox>
#include "common/layouthelpers.h"
#include "paleodialog.h"
#include <QFileInfo>
#include <QFormLayout>
#include <QGroupBox>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QStatusBar>
#include <QUuid>
#include <QVBoxLayout>
#include <memory>
#include "paleonotify.h"

void PaleoMainWindow::showTimeDepthAlignment(const QStringList &ids){
  if(!m_impl->m_sectionWorkbench)return;
  QString error;auto options=m_impl->m_sectionWorkbench->timeDepthAlignmentOptions(ids,&error);
  const bool interpretationAvailable=m_impl->m_documentSession && !m_impl->m_documentSession->readOnly();
  if(!error.isEmpty() && !interpretationAvailable){paleo::ui::PaleoNotify::statusHint(this, error,15000);return;}
  options.insert("interpretationAvailable",interpretationAvailable);
  auto *parent=QApplication::activeModalWidget();
  TimeDepthAlignmentDialog dialog(options,parent?parent:this);
  if(!error.isEmpty())dialog.setMessage(error);
  connect(&dialog,&TimeDepthAlignmentDialog::interpretationRequested,this,[this,&dialog,ids] {
    dialog.reject();showInterpretationSelection(ids);
  });
  connect(&dialog,&TimeDepthAlignmentDialog::saveRequested,this,[this,&dialog](const QVariantMap &selection){
    QString detail;if(!m_impl->m_sectionWorkbench->saveTimeDepthAlignment(selection,&detail)){dialog.setMessage(detail);return;}
    dialog.accept();
    paleo::ui::PaleoNotify::statusHint(this, detail.isEmpty()?tr("时深来源与地震时间基准已保存，正在刷新连井数据"):detail,15000);
    // 口径已变：井上按旧口径物化的地震层位道随之重建（完成提示接替上面这条）。
    startSeismicStratigraphyRefresh(detail);
  });
  dialog.exec();
}

void PaleoMainWindow::startSeismicStratigraphyRefresh(const QString &note){
  // 工程路径与可写性在 GUI 线程取定；重建本身只依赖路径，可在池线程执行。
  const CatalogQuery catalog=m_impl->m_previewDoc?m_impl->m_previewDoc->catalogQuery():CatalogQuery();
  const QString prefix=note.isEmpty()?QString():note+QStringLiteral("；");
  const auto blocked=[this,prefix](const QString &why){
    const QString text=prefix+tr("地震层位道未重建：%1").arg(why);
    paleo::ui::PaleoNotify::statusHint(this, text,15000);
    setProperty("paleo.stratigraphyRefreshBlocked",text);
  };
  if(!catalog){blocked(tr("工程目录不可用"));return;}
  if(catalog->refusesWrites()){blocked(tr("工程目录不可写"));return;}
  const QString projectDir=catalog->projectDir();
  if(projectDir.isEmpty()||!QFileInfo::exists(areaModelDirectory(projectDir)+QStringLiteral("/data.sqlite"))){
    blocked(tr("缺少工区模型 data.sqlite"));return;
  }
  setProperty("paleo.stratigraphyRefreshBlocked",QVariant());
  // 重建只能串行：A 发布后，若 B 仍读旧 head 会被版本检查拒绝，留下 A 的旧口径。
  // 新请求合并为一次后续重建，且使用当时的最新优选/口径；换工程则取消旧任务。
  if(m_impl->m_seismicRefreshTask){
    m_impl->m_seismicRefreshQueued=true;m_impl->m_seismicRefreshNote=note;
    if(m_impl->m_seismicRefreshProjectDir!=projectDir)m_impl->m_seismicRefreshTask->requestCancel();
    return;
  }
  m_impl->m_seismicRefreshProjectDir=projectDir;m_impl->m_seismicRefreshNote=note;
  // 重建要扫全部层位点，放任务服务；summary 经 shared_ptr 从池线程交回 GUI 线程。
  auto summary=std::make_shared<QVariantMap>();
  const auto work=[projectDir,summary](PaleoTask *task)->QString{
    task->reportDetail(QObject::tr("按已确认的时深口径重建井上地震层位道"));
    QString error;
    if(paleo::refreshSeismicStratigraphyTracks(projectDir,&error,[task]{return task&&task->cancelRequested();},summary.get()))
      return QString();
    return error;
  };
  const auto done=[this,summary,note](bool ok,const QString &error){
    const QString prefix=note.isEmpty()?QString():note+QStringLiteral("；");
    if(ok){
      const int wells=summary->value("matchedWells").toInt();
      const int hints=summary->value("warnings").toStringList().size();
      paleo::ui::PaleoNotify::statusHint(this, prefix+(hints
          ?tr("地震层位道已按确认的时深口径重建：%1 口井，%2 条层位/时深提示见日志；已打开的井道图需重新打开").arg(wells).arg(hints)
          :tr("地震层位道已按确认的时深口径重建：%1 口井；已打开的井道图需重新打开").arg(wells)),15000);
    } else paleo::ui::PaleoNotify::statusHint(this, prefix+tr("地震层位道未重建：%1").arg(error),15000);
  };
  if(!m_impl->m_taskSvc){QString error;done(paleo::refreshSeismicStratigraphyTracks(projectDir,&error,{},summary.get()),error);return;}
  auto *task=m_impl->m_taskSvc->start(tr("重建地震层位道"),work,QString(),false);
  m_impl->m_seismicRefreshTask=task;
  connect(task,&PaleoTask::finished,this,[this,task,done]{
    m_impl->m_seismicRefreshTask=nullptr;
    done(task->state()==PaleoTask::State::Succeeded,task->errorText());
    if(m_impl->m_seismicRefreshQueued){
      m_impl->m_seismicRefreshQueued=false;
      const QString nextNote=m_impl->m_seismicRefreshNote;m_impl->m_seismicRefreshNote.clear();
      startSeismicStratigraphyRefresh(nextNote);
    }
  });
}

namespace {
using namespace paleo::document;
void addChoices(QComboBox *box,const QVariantList &rows,const QString &dataKey) {
  for(const auto &value:rows) {
    const auto row=value.toMap();
    box->addItem(row.value("label").toString(),dataKey.isEmpty()?value:row.value(dataKey));
  }
}
bool parseObject(const QVariant &value,ModelObjectRef &ref,QString *error) {
  return modelObjectRefFromJson(QJsonObject::fromVariantMap(value.toMap()),ref,error);
}
void setPinnedChoice(QComboBox *box,const QVariant &value,const QString &missing) {
  int index=box->findData(value);
  if(index<0){index=box->count();box->addItem(missing,value);}
  box->setCurrentIndex(index);
}
struct ExactTimeDepthFields {
  QGroupBox *box;
  QLineEdit *mdReference,*timeReference;
  QComboBox *unit,*type,*sign;
  explicit ExactTimeDepthFields(QWidget *parent)
      :box(new QGroupBox(QObject::tr("确认所选时深关系的物理口径"),parent)),
       mdReference(new QLineEdit(box)),timeReference(new QLineEdit(box)),
       unit(new QComboBox(box)),type(new QComboBox(box)),sign(new QComboBox(box)) {
    box->setCheckable(true);box->setChecked(false);
    auto *form=new QFormLayout(box);
    unit->addItem(QObject::tr("请选择"));unit->addItem("ms","ms");unit->addItem("s","s");
    type->addItem(QObject::tr("请选择"));type->addItem("TWT","TWT");type->addItem("OWT","OWT");
    sign->addItem(QObject::tr("请选择"));sign->addItem(QObject::tr("原值向下为正"),false);
    sign->addItem(QObject::tr("原值取反"),true);
    form->addRow(QObject::tr("MD 起算面"),mdReference);
    form->addRow(QObject::tr("时间单位"),unit);
    form->addRow(QObject::tr("时间类型"),type);
    form->addRow(QObject::tr("时间零点"),timeReference);
    form->addRow(QObject::tr("正方向"),sign);
  }
  QVariantMap values() const {
    if(box->isHidden() || !box->isChecked())return {};
    return {{"mdReference",mdReference->text().trimmed()},{"unit",unit->currentData()},
            {"type",type->currentData()},{"reference",timeReference->text().trimmed()},
            {"negate",sign->currentData()}};
  }
};
}

void PaleoMainWindow::showInterpretationSelection(const QStringList &ids) {
  setProperty("paleo.stratigraphyRefreshBlocked",QVariant());
  const QPointer<DocumentSession> document=m_impl->m_documentSession;
  if(!document || document->readOnly())return;
  QString error;
  const auto options=document->interpretationOptions(ids,&error);
  if(!error.isEmpty()){paleo::ui::PaleoNotify::statusHint(this, error,15000);return;}
  const auto epoch=document->epoch();
  const auto active=document->interpretationSelection();
  PaleoDialog dialog(QApplication::activeModalWidget()?QApplication::activeModalWidget():this);
  dialog.setHeaderTitle(tr("文档解释上下文"));
  dialog.setObjectName("documentInterpretationDialog");
  dialog.setPreferredSize(680,460);
  auto *layout=dialog.contentLayout();
  auto *note=new QLabel(tr("井道图、连井剖面和编图共享此方案修订。可为每口井保存所选时深关系或分层道。"),&dialog);
  note->setWordWrap(true);layout->addWidget(note);
  auto *form=new QFormLayout;paleo::ui::configureFormLayout(form);layout->addLayout(form);
  auto *scheme=new QComboBox(&dialog),*volume=new QComboBox(&dialog),*well=new QComboBox(&dialog),*relation=new QComboBox(&dialog);
  scheme->setObjectName("interpretationScheme");volume->setObjectName("interpretationVolume");
  well->setObjectName("interpretationWell");relation->setObjectName("interpretationRelation");
  scheme->addItem(tr("未固定分层方案"));
  volume->addItem(tr("未固定目标地震体"));
  addChoices(scheme,options.value("schemes").toList(),{});
  addChoices(volume,options.value("volumes").toList(),"object");
  addChoices(well,options.value("wells").toList(),"id");
  if(active.context) {
    if(!active.context->schemeId.isEmpty()) {
      for(int i=1;i<scheme->count();++i) {
        const auto row=scheme->itemData(i).toMap();
        if(row.value("id").toString()==active.context->schemeId && row.value("revision").toString()==active.context->schemeRevision) {
          scheme->setCurrentIndex(i);break;
        }
      }
      if(scheme->currentIndex()==0)setPinnedChoice(scheme,QVariantMap{{"id",active.context->schemeId},{"revision",active.context->schemeRevision}},
          tr("原方案修订已失效"));
    }
    if(active.context->targetVolume)setPinnedChoice(volume,modelObjectRefJson(*active.context->targetVolume).toVariantMap(),tr("原目标地震体修订已失效"));
  }
  form->addRow(tr("分层方案修订"),scheme);form->addRow(tr("目标地震体修订"),volume);
  form->addRow(tr("井"),well);form->addRow(tr("井关系对象"),relation);
  const ExactTimeDepthFields semantics(&dialog);layout->addWidget(semantics.box);
  auto *message=new QLabel(&dialog);message->setWordWrap(true);layout->addWidget(message);
  const auto fillRelations=[document,well,relation,message] {
    relation->clear();relation->addItem(QObject::tr("只保存上下文"));
    QString detail;
    if(document) {
      const auto rows=document->interpretationRelationOptions(well->currentData().toString(),&detail);
      for(const auto &value:rows) {
        const auto row=value.toMap();
        relation->addItem((row.value("timeDepth").toBool()?QObject::tr("时深 · "):QObject::tr("分层 · "))+row.value("label").toString(),
                          row.value("object"));
      }
    }
    message->setText(detail);
  };
  connect(relation,&QComboBox::currentIndexChanged,&dialog,[relation,semantics] {
    ModelObjectRef ref;
    semantics.box->setVisible(parseObject(relation->currentData(),ref,nullptr) && ref.kind==ObjectKind::TimeDepth);
  });
  connect(well,&QComboBox::currentIndexChanged,&dialog,fillRelations);
  fillRelations();
  auto *saveBtn=dialog.setAcceptButton(tr("保存"));
  saveBtn->disconnect(&dialog);
  auto *cancelBtn=dialog.setRejectButton(tr("取消"));
  QPushButton *resetBtn=nullptr;
  if(active.context || !active.error.isEmpty()) {
    resetBtn=new QPushButton(tr("使用工程默认解释"),&dialog);
    dialog.addFooterLeadingWidget(resetBtn);
    connect(resetBtn,&QPushButton::clicked,&dialog,[&] {
      QString detail;
      if(document && document->epoch()==epoch && document->clearInterpretation(&detail))dialog.accept();
      else message->setText(detail);
    });
  }
  const auto setFooterEnabled=[saveBtn,cancelBtn,resetBtn](bool on) {
    if(saveBtn)saveBtn->setEnabled(on);
    if(cancelBtn)cancelBtn->setEnabled(on);
    if(resetBtn)resetBtn->setEnabled(on);
  };
  QString pendingId;
  connect(document,&DocumentSession::commandFinished,&dialog,[&](const SourceCommandResult &result) {
    if(pendingId.isEmpty() || pendingId!=result.operationId)return;
    pendingId.clear();setFooterEnabled(true);
    // 只要逐井时深优选已经写入模型，就必须重建：包括只切换关系、以及口径已保存
    // 但后续 Catalog/解释提交失败的 partial commit。否则旧道会继续使用旧表或旧口径。
    const bool preferenceCommitted=result.details.value("timeDepthPreferenceCommitted").toBool();
    if(result.ok)dialog.accept();
    else message->setText(result.error);
    if(preferenceCommitted)startSeismicStratigraphyRefresh();
  });
  connect(document,&DocumentSession::sessionChanged,&dialog,&QDialog::reject);
  connect(saveBtn,&QPushButton::clicked,&dialog,[&] {
    if(!document || document->epoch()!=epoch)return;
    QString detail;
    auto context=active.context.value_or(InterpretationContext{});
    context.documentId=document->documentId();context.modelStoreId="area-model";context.purpose=RelationPurpose::WellTie;
    const auto row=scheme->currentData().toMap();
    if(context.schemeId!=row.value("id").toString() || context.schemeRevision!=row.value("revision").toString()) {
      context.intervalId.clear();context.subIntervalId.clear();context.aggregate=false;
    }
    context.schemeId=row.value("id").toString();context.schemeRevision=row.value("revision").toString();
    context.targetVolume.reset();
    ModelObjectRef ref;
    if(volume->currentIndex()>0) {
      if(!parseObject(volume->currentData(),ref,&detail)){message->setText(detail);return;}
      context.targetVolume=ref;
    }
    if(relation->currentIndex()<=0) {
      if(document->selectInterpretation(context,&detail))dialog.accept();
      else message->setText(detail);
      return;
    }
    if(!parseObject(relation->currentData(),ref,&detail)){message->setText(detail);return;}
    auto command=document->chooseRelationCommand(context,well->currentData().toString(),ref,semantics.values(),&detail);
    if(!detail.isEmpty()){message->setText(detail);return;}
    command.operationId=QUuid::createUuid().toString(QUuid::WithoutBraces);pendingId=command.operationId;
    const auto result=document->execute(command);
    if(result.pending){setFooterEnabled(false);message->setText(tr("正在核验所选关系与对象修订…"));}
    else {pendingId.clear();message->setText(result.error);}
  });
  if(dialog.exec()==QDialog::Accepted){
    const QString blocked=property("paleo.stratigraphyRefreshBlocked").toString();
    setProperty("paleo.stratigraphyRefreshBlocked",QVariant());
    paleo::ui::PaleoNotify::statusHint(this, blocked.isEmpty()?tr("文档解释选择已保存")
        :tr("文档解释选择已保存；%1").arg(blocked),15000);
  }
}

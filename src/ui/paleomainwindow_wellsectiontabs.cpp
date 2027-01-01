// 层：视图
// paleomainwindow_wellsectiontabs — 独立连井剖面标签域：按 sectionId 的编辑
// 落库核心、标签装配/恢复、脏标签关闭否决与会话宿主接线（#1650/#1660；
// 自 paleomainwindow_wellsection.cpp 拆分，file-budget 闸）。
#include "paleomainwindow.h"
#include "paleomainwindow_impl.h"
#include "workspacedockdocuments.h"

#include "catalog/datacatalog.h"
#include "qgis/qgisprojectservice.h"
#include "metadata/wellsectionstore.h"
#include "notifications/paleonotify.h"
#include "wellsection/wellsectionpanel.h"
#include "wellsection/wellsectionview.h"
#include "workflow/wellsectionworkflow.h"
#include "../workflow/mappingworkbench.h"
#include "domain/faultset.h"
#include "metadata/faultsetstore.h"
#include "wellsection/fencewidget.h"
#include "../services/previewdoc.h"
#include "../qgis/qgisuiutils.h"

#include <QPointer>
#include <QSet>

namespace {
// 与 paleomainwindow_wellsection.cpp 同口径的纯转换（两 TU 各自匿名命名空间，
// 互不依赖；改动时必须同步）。
QVector<WellSectionPanel::WellChoice> toChoices(const QVector<WellSectionWorkflow::WellChoice> &choices)
{
  QVector<WellSectionPanel::WellChoice> out;
  out.reserve(choices.size());
  for (const auto &choice : choices)
    out.push_back({choice.id, choice.name, choice.hasCoordinates, choice.x, choice.y, choice.alignmentStatus, choice.crs});
  return out;
}

QVector<metadata::WellSectionLinkOverride>
toStoreOverrides(const QVector<wellsection::LinkOverride> &in) {
  QVector<metadata::WellSectionLinkOverride> out;
  out.reserve(in.size());
  for (const wellsection::LinkOverride &o : in)
    out.push_back({o.leftWellId, o.rightWellId, o.topName, o.connected});
  return out;
}

QVector<wellsection::LinkOverride>
fromStoreOverrides(const QVector<metadata::WellSectionLinkOverride> &in) {
  QVector<wellsection::LinkOverride> out;
  out.reserve(in.size());
  for (const metadata::WellSectionLinkOverride &o : in)
    out.push_back({o.leftWellId, o.rightWellId, o.topName, o.connected});
  return out;
}
} // namespace

void PaleoMainWindow::pushLithoSelectionsToPrediction()
{
  // #213：预测服务按这张表取岩性；无 workbench/服务（未接编图链）时静默跳过。
  auto *service = m_impl->m_workbench ? m_impl->m_workbench->wellPredictionService() : nullptr;
  if (!service)
    return;
  service->setLithoAssetSelections(m_impl->m_wellSectionWf ? m_impl->m_wellSectionWf->lithoAssetSelections()
                                                   : QHash<QString, QString>{});
}

void PaleoMainWindow::clearWellSectionStores()
{
  if (m_impl->m_wellSectionWf) {
    m_impl->m_wellSectionWf->setFaultSetStore(nullptr);
    m_impl->m_wellSectionWf->setLithoAssetSelections({});
  }
  pushLithoSelectionsToPrediction(); // 选择表已清空：预测回落默认仲裁
  if (m_impl->m_wellSectionFence) m_impl->m_wellSectionFence->setStore(nullptr, nullptr);
  m_impl->m_wellSectionStore = nullptr;      // #973 第二批：非拥有，只摘指针不删库
  m_impl->m_wellSectionFaultStore = nullptr;
  if (m_impl->m_wellSectionPanel)
    m_impl->m_wellSectionPanel->setFaultsAvailable(false, tr("工程内无断层解释"));
}

void PaleoMainWindow::wireWellSectionDocumentHost(WorkspaceDockDocuments::Host &host)
{
  // #1660：动态 well_section:<id> 标签进会话清单但无固定工厂——恢复校验节
  // 档案后走 openWellSectionTab 重开；#1650：保存失败的脏标签关闭前三选一。
  const auto isWellSectionDoc = [](const QString &id) {
    return id.startsWith(QLatin1String("well_section:"));
  };
  const auto canOpen0 = host.canOpenDocument;
  const auto open0 = host.openDocument;
  const auto close0 = host.mayClose;
  host.canOpenDocument = [this, isWellSectionDoc, canOpen0](const QString &id) {
    if (isWellSectionDoc(id))
      return canRestoreWellSectionTab(id.mid(QStringLiteral("well_section:").size()));
    return canOpen0 ? canOpen0(id) : false;
  };
  host.openDocument = [this, isWellSectionDoc, open0](const QString &id) {
    if (isWellSectionDoc(id))
      return openWellSectionTabDocument(id);
    return open0 ? open0(id) : false;
  };
  host.mayClose = [this, isWellSectionDoc, close0](const QString &id) {
    if (isWellSectionDoc(id))
      return resolveWellSectionTabClose(id);
    return close0 ? close0(id) : true;
  };
}

// #1650：落库核心按 panel + sectionId 泛化——独立命名剖面标签与默认 dock
// 共用同一写入路径；脏标管理归各调用方（dock 用 m_wellSectionEditsDirty，
// 标签用视图自身 dirty）。失败一律日志 + 通知，不静默。
paleo::VoidResult PaleoMainWindow::writeWellSectionEdits(WellSectionPanel *panel,
                                                          const QString &sectionId)
{
  auto fail = [this](const QString &why) {
    paleo::qgis::logMessage(tr("连井剖面编辑保存失败：%1").arg(why),
                            QStringLiteral("Paleo"));
    PaleoNotify::warning(this, tr("连井剖面保存失败"),
                         why.isEmpty() ? tr("井序或连线改接未能写入。") : why);
    return paleo::VoidResult::error(QStringLiteral("wellsection.save_failed"), why);
  };
  if (!m_impl->m_wellSectionStore)
    return fail(tr("连井剖面存储未绑定"));
  if (!panel)
    return fail(tr("连井剖面面板不可用"));
  QString err;
  const metadata::WellSectionRecord rec = m_impl->m_wellSectionStore->save(
      sectionId, panel->wellIds(),
      toStoreOverrides(panel->linkOverrides()),
      panel->depthDomain(), panel->spacingMode(),
      &err);
  if (!rec.valid())
    return fail(err);
  refreshWellSectionDataTreeAndFootprints();
  return paleo::VoidResult::ok({});
}

bool PaleoMainWindow::resolveWellSectionTabClose(const QString &docId)
{
  const QString prefix = QStringLiteral("well_section:");
  if (!docId.startsWith(prefix))
    return true;
  const QString sid = docId.mid(prefix.size());
  WellSectionView *view =
      m_impl->m_workspaceDocuments
          ? qobject_cast<WellSectionView *>(m_impl->m_workspaceDocuments->documentContent(docId))
          : nullptr;
  if (!view) {
    for (WellSectionView *v : findChildren<WellSectionView *>())
      if (v && v->boundSectionId() == sid) { view = v; break; }
  }
  if (!view || !view->isDirty())
    return true;
  // 编辑即时落库，脏标只在保存失败后出现——关闭前三选一：重试写回、
  // 放弃或取消（取消 = 保留标签）。与 dock 链 #1388 同口径：放弃不再
  // 追问，失败重试仍失败则继续留脏。
  const auto choice =
      m_impl->m_wellSectionSaveAsk
          ? m_impl->m_wellSectionSaveAsk(tr("连井剖面尚未保存"),
                                 tr("剖面「%1」的井序、连线改接或深度域未能写入磁盘。关闭标签前是否重试保存？").arg(sid))
          : PaleoNotify::askSaveDiscard(
                this, PaleoNotify::AskIcon::Warning, tr("连井剖面尚未保存"),
                tr("剖面「%1」的井序、连线改接或深度域未能写入磁盘。关闭标签前是否重试保存？").arg(sid),
                tr("保存"), tr("放弃"), tr("取消"));
  if (choice == PaleoNotify::SaveChoice::Cancel)
    return false;
  if (choice == PaleoNotify::SaveChoice::Save)
  {
    if (!writeWellSectionEdits(view->panel(), sid).hasValue())
      return false;
    view->setEditsDirty(false);
    if (m_impl->m_workspaceDocuments)
      m_impl->m_workspaceDocuments->setDocumentDirty(docId, false);
  }
  return true;
}

bool PaleoMainWindow::canRestoreWellSectionTab(const QString &sectionId) const
{
  const QString sid = sectionId.trimmed();
  if (sid.isEmpty() || !m_impl->m_wellSectionStore)
    return false;
  const metadata::WellSectionRecord rec = m_impl->m_wellSectionStore->load(sid);
  return rec.valid() && !rec.wellIds.isEmpty();
}

bool PaleoMainWindow::openWellSectionTabDocument(const QString &docId)
{
  const QString prefix = QStringLiteral("well_section:");
  if (!docId.startsWith(prefix) || !m_impl->m_workspaceDocuments)
    return false;
  const QString sid = docId.mid(prefix.size());
  if (!canRestoreWellSectionTab(sid))
    return false;
  openWellSectionTab(sid);
  return m_impl->m_workspaceDocuments->isDocumentOpen(docId);
}

bool PaleoMainWindow::loadWellSectionIntoPanel(WellSectionPanel *panel, const QString &sectionId)
{
  if (!panel || sectionId.trimmed().isEmpty() || !m_impl->m_previewDoc || !m_impl->m_previewDoc->catalog() || !m_impl->m_wellSectionWorkflowFactory)
    return false;
  auto *wf = panel->findChild<WellSectionWorkflow *>(QStringLiteral("tabWellSectionWorkflow"));
  if (!wf) {
    wf = m_impl->m_wellSectionWorkflowFactory(m_impl->m_previewDoc->catalog(), panel);
    wf->setObjectName(QStringLiteral("tabWellSectionWorkflow"));
    wf->setTaskService(m_impl->m_taskSvc); wf->setSeismicTaskService(m_impl->m_seismicTaskSvc);
    wf->setSectionWorkbench(m_impl->m_sectionWorkbench); wf->setFaultSetStore(m_impl->m_wellSectionFaultStore);
  }
  if (!panel->property("paleo.wellSectionWfWired").toBool()) {
    panel->setProperty("paleo.wellSectionWfWired", true);
    const QPointer<WellSectionPanel> sp(panel); const QPointer<WellSectionWorkflow> sw(wf);
    // #1650：独立标签的用户编辑（井序/改接/深度域/井距）按绑定 sectionId
    // 即时写回——此前只接取数链，编辑看似生效却永不落库，关闭即静默丢失。
    // 程序化恢复不发这四个信号（与主 dock 同一面板类同一契约），不会回写。
    const QString sid = sectionId.trimmed();
    const auto saveTabEdits = [this, sp, sid] {
      if (!sp)
        return;
      if (!m_impl->m_wellSectionStore)
        return; // 无工程库：编辑仅驻内存（与主面板同口径）
      // 触发时取当前绑定 id：接线只在首次装配发生一次，若视图之后重绑定
      // 另一节，写回目标必须跟随新 id，否则静默写进旧节档案。
      auto *wsView = qobject_cast<WellSectionView *>(sp->parentWidget());
      const QString targetId = (wsView && !wsView->boundSectionId().isEmpty())
                                   ? wsView->boundSectionId() : sid;
      const bool ok = writeWellSectionEdits(sp, targetId).hasValue();
      if (wsView)
        wsView->setEditsDirty(!ok);
      if (m_impl->m_workspaceDocuments)
        m_impl->m_workspaceDocuments->setDocumentDirty(QStringLiteral("well_section:") + targetId, !ok);
    };
    connect(panel, &WellSectionPanel::wellIdsChanged, this,
            [saveTabEdits](const QStringList &) { saveTabEdits(); });
    connect(panel, &WellSectionPanel::linkOverridesChanged, this,
            [saveTabEdits](const QVector<wellsection::LinkOverride> &) { saveTabEdits(); });
    connect(panel, &WellSectionPanel::depthDomainChanged, this,
            [saveTabEdits](wellsection::DepthDomain) { saveTabEdits(); });
    connect(panel, &WellSectionPanel::spacingModeChanged, this,
            [saveTabEdits](wellsection::SpacingMode) { saveTabEdits(); });
    connect(panel, &WellSectionPanel::dataRequested, wf, [sp, sw](const QStringList &ids, const QStringList &mn) {
      if (sp && sw) { sp->setBusy(true); sw->request(ids, mn); }
    });
    connect(panel, &WellSectionPanel::faultsRequested, wf, [sp, sw] {
      if (!sp || !sw) return;
      const auto fp = sw->faultProjection(sp->wells()); sp->setFaultTraces(fp.traces, fp.status);
    });
    connect(wf, &WellSectionWorkflow::sectionReady, panel, [sp, sw](int gen, const QVector<wellsection::Well> &wells, const QStringList &w) {
      if (!sp || !sw || gen != sw->currentGeneration()) return;
      sp->setBusy(false); sp->setWarnings(w); sp->setSection(wells);
      if (auto *wsView = qobject_cast<WellSectionView *>(sp->parentWidget())) wsView->publishCompanionFootprint();
    });
  }
  panel->setProjectScope((m_impl->m_projectSvc && !m_impl->m_projectSvc->projectPath().isEmpty())
                             ? m_impl->m_projectSvc->projectPath() : m_impl->m_previewDoc->catalog()->catalogPath());
  const auto choices = toChoices(wf->wellChoices());
  panel->setWellChoices(choices);
  QVector<WellSectionPanel::TopsSourceChoice> topsChoices;
  for (const auto &tc : wf->topsSourceChoices({})) topsChoices.push_back({tc.assetId, tc.label});
  panel->setTopsSourceChoices(topsChoices); wf->setTopsSource(panel->topsSource());
  if (!m_impl->m_wellSectionStore) return false;
  QString err;
  const metadata::WellSectionRecord rec = m_impl->m_wellSectionStore->load(sectionId.trimmed(), &err);
  if (!rec.valid() || rec.wellIds.isEmpty()) return false;
  panel->setDepthDomain(rec.depthDomain);
  if (rec.spacing.has_value()) panel->setSpacingMode(*rec.spacing);
  panel->setLinkOverrides(fromStoreOverrides(rec.linkOverrides));
  QSet<QString> existing;
  for (const auto &c : choices) existing.insert(c.id);
  QStringList ids;
  for (const QString &id : rec.wellIds) if (existing.contains(id)) ids << id;
  if (ids.isEmpty()) return false;
  panel->setWellIds(ids);
  return true;
}

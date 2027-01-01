// 层：视图
// paleomainwindow_wellsection — 连井剖面 dock/面板的壳层编排：workflow
// 取数（连井剖面）+ SeismicTaskService 井间缝 + catalog 变更去抖刷新 +
// 逐工区井集持久化。
#include "paleomainwindow.h"
#include "paleomainwindow_impl.h"
#include "../services/previewdoc.h"
#include "workspacedockdocuments.h"
#include "windowsizing_internal.h"

#include "catalog/datacatalog.h"
#include "dialogs/depthanchordialog.h"
#include "domain/faultset.h"
#include "domain/wellsection.h"
#include "linkage/seismicmaplink.h"
#include "linkage/viewlinkagehub.h"
#include "qgis/qgiscanvascontroller.h"
#include "qgis/wellsectionmapband.h"
#include "metadata/faultsetstore.h"
#include "metadata/paleoprojectstore.h"
#include "metadata/wellsectionstore.h"
#include "seismicsection/seismicsectiondockwidget.h"
#include "qgis/qgisprojectservice.h"

#include "services/seismictaskservice.h"
#include "domain/fspathutils.h"
#include "wellsection/fencewidget.h"
#include "wellsection/wellsectionpanel.h"
#include "wellsection/wellsectionview.h"
#include "pages/datalist.h"
#include "workspace/compositeviewtab.h"
#include "workspace/map2dview.h"
#include "host/viewregistry.h"
#include "notifications/paleonotify.h"
#include "workflow/sectionworkbench.h"
#include "workflow/wellattachmentops.h"
#include "workflow/wellsectionworkflow.h"
#include "../workflow/mappingworkbench.h" // #213：推岩性选择表给测井预测服务

#include "paleoprompt.h"
#include <QStatusBar>
#include <QTimer>
#include "../qgis/qgisuiutils.h"
#include "paleonotify.h"

namespace {
void reportWellSection(PaleoMainWindow *window, const QString &title,
                       const QString &text, bool info)
{
  paleo::qgis::logMessage(text, QStringLiteral("Paleo"));
  if (!window)
    return;
  if (window->statusBar())
    paleo::ui::PaleoNotify::statusHint(window, text, 15000);
  if (!window->isVisible())
    return;
  if (info)
    PaleoNotify::information(window, title, text);
  else
    PaleoNotify::warning(window, title, text);
}

void syncDockWellSectionFootprint(paleo::workspace::ViewLinkageHub *hub,
                                  WellSectionPanel *panel,
                                  WellSectionMapBand *band)
{
  using namespace paleo::workspace;
  if (!panel) return;
  QVector<QPair<double, double>> path;
  QVector<QPointF> pts;
  QStringList wellIds;
  for (const wellsection::Well &w : panel->wells()) {
    if (w.hasCoordinates() && std::isfinite(w.x) && std::isfinite(w.y)) {
      path.push_back({w.x, w.y});
      pts.append(QPointF(w.x, w.y));
      wellIds.append(w.id);
    }
  }
  if (!hub) {
    if (band) band->setSectionPath(path);
    return;
  }
  if (band) band->setCompanionLayerMode(true);
  const QString viewId = QStringLiteral("wellSectionDock");
  if (pts.size() < 2) {
    hub->removeFootprint(viewId, QStringLiteral("well_section_line"));
    return;
  }
  LinkageChannel ch = hub->viewChannel(viewId);
  if (ch == LinkageChannel::None) ch = LinkageChannel::A;
  SpatialCompanionFootprint fp;
  fp.viewInstanceId = viewId;
  fp.footprintId = QStringLiteral("well_section_line");
  fp.title = PaleoMainWindow::tr("连井剖面");
  fp.sourceViewType = QString::fromLatin1(ViewTypeIds::kWellSection);
  fp.objectRef = {QString::fromLatin1(DataItemKinds::kWellSection), QStringLiteral("default"), {}, {}};
  fp.objectKey = fp.objectRef.toCanonicalKey();
  fp.visualState = CompanionVisualState::Active;
  fp.channel = ch;
  fp.geometryKind = CompanionGeometryKind::Polyline;
  fp.strokeWidthMm = 0.9;
  fp.dashed = false;
  fp.snappable = true;
  CompanionFeature feat;
  feat.featureKey = QStringLiteral("default");
  feat.label = fp.title;
  feat.vertices = std::move(pts);
  feat.role = QStringLiteral("well_section_line");
  feat.attributes.insert(QStringLiteral("wellIds"), wellIds.join(QLatin1Char(',')));
  feat.attributes.insert(QStringLiteral("paleo_object_kind"), fp.objectRef.kind);
  feat.attributes.insert(QStringLiteral("paleo_object_id"), fp.objectRef.id);
  fp.features.append(std::move(feat));
  hub->publishFootprint(fp);
}

void syncStandaloneFenceFootprint(paleo::workspace::ViewLinkageHub *hub, WellSectionFenceWidget *fence)
{
  using namespace paleo::workspace;
  if (!hub) return;
  const QString viewId = QStringLiteral("fenceDock"), fpId = QStringLiteral("fence_lines");
  if (!fence) { hub->removeFootprint(viewId, fpId); return; }
  const DataItemRef objRef{QString::fromLatin1(DataItemKinds::kWellSection), QStringLiteral("fence"), {}, {}};
  SpatialCompanionFootprint fp;
  fp.viewInstanceId = viewId; fp.footprintId = fpId; fp.title = PaleoMainWindow::tr("栅状图");
  fp.sourceViewType = QString::fromLatin1(ViewTypeIds::kFence);
  fp.objectRef = objRef; fp.objectKey = objRef.toCanonicalKey();
  fp.visualState = CompanionVisualState::Active; fp.channel = LinkageChannel::A;
  fp.geometryKind = CompanionGeometryKind::Polyline; fp.strokeWidthMm = 0.9; fp.snappable = true;
  for (const auto &path : fence->sectionPaths()) {
    if (path.points.size() < 2) continue;
    CompanionFeature feat;
    feat.featureKey = path.sectionId; feat.label = path.title; feat.vertices = path.points;
    feat.role = QStringLiteral("fence_line");
    feat.attributes.insert(QStringLiteral("sectionId"), path.sectionId);
    feat.attributes.insert(QStringLiteral("wellIds"), path.wellIds.join(QLatin1Char(',')));
    feat.attributes.insert(QStringLiteral("paleo_object_kind"), objRef.kind);
    feat.attributes.insert(QStringLiteral("paleo_object_id"), objRef.id);
    fp.features.append(std::move(feat));
  }
  if (fp.features.isEmpty()) hub->removeFootprint(viewId, fpId);
  else hub->publishFootprint(fp);
}

void wireStandaloneFenceFootprint(PaleoMainWindow *win, WellSectionFenceWidget *fence, WellSectionFenceWidget **slot)
{
  *slot = fence;
  const QPointer<WellSectionFenceWidget> sf(fence);
  QObject::connect(fence, &WellSectionFenceWidget::sectionsChanged, win, [win, sf] { syncStandaloneFenceFootprint(win->linkageHub(), sf.data()); });
  QObject::connect(fence, &QObject::destroyed, win, [win, slot] {
    *slot = nullptr;
    if (auto *h = win->linkageHub()) h->clearViewFootprints(QStringLiteral("fenceDock"));
  });
  syncStandaloneFenceFootprint(win->linkageHub(), fence);
}

void wireWellSectionDockFootprintLifecycle(PaleoMainWindow *win, PaleoDockWidget *dock,
                                           WellSectionPanel *panel, WellSectionMapBand *band,
                                           const std::function<void()> &refreshDataTreeAndFootprints,
                                           WorkspaceDockDocuments *docs)
{
  if (!win || !dock) return;
  const QPointer<WellSectionPanel> safePanel(panel);
  const QPointer<WellSectionMapBand> safeBand(band);
  const auto clearDockFootprint = [win, safeBand] {
    if (auto *hub = win->linkageHub())
      hub->clearViewFootprints(QStringLiteral("wellSectionDock"));
    if (safeBand)
      safeBand->setSectionPath({});
  };
  QObject::connect(dock, &QDockWidget::visibilityChanged, win,
                   [win, safePanel, safeBand, clearDockFootprint, refreshDataTreeAndFootprints](bool visible) {
                     if (visible) syncDockWellSectionFootprint(win->linkageHub(), safePanel.data(), safeBand.data());
                     else clearDockFootprint();
                     if (refreshDataTreeAndFootprints)
                       refreshDataTreeAndFootprints();
                   });
  QObject::connect(dock, &QObject::destroyed, win, clearDockFootprint);
  if (!docs) return;
  // 原生 DockHost 中原 dock 始终隐藏：活动足迹随文档打开/激活发布，随文档关闭清除。
  const auto published = std::make_shared<bool>(false);
  const auto syncNative = [win, docs, safePanel, safeBand, published, refreshDataTreeAndFootprints](bool activated) {
    if (!docs->isNativeDockMode() || !docs->isDocumentOpen(QStringLiteral("wellSectionDock"))) return;
    const bool first = !*published;
    if (!activated && !first) return;
    *published = true;
    syncDockWellSectionFootprint(win->linkageHub(), safePanel.data(), safeBand.data());
    if (first && refreshDataTreeAndFootprints) refreshDataTreeAndFootprints();
  };
  QObject::connect(docs, &WorkspaceDockDocuments::currentChanged, win, [syncNative](const QString &id) {
    if (id == QLatin1String("wellSectionDock")) syncNative(true);
  });
  QObject::connect(docs, &WorkspaceDockDocuments::openViewsChanged, win, [syncNative] { syncNative(false); });
  QObject::connect(docs, &WorkspaceDockDocuments::documentClosed, win,
                   [docs, published, clearDockFootprint](const QString &id) {
                     if (!docs->isNativeDockMode() || id != QLatin1String("wellSectionDock")) return;
                     *published = false;
                     clearDockFootprint();
                   });
}
} // namespace

#include <functional>
#include <memory>
#include <cmath>
#include <limits>

namespace {
// 连井剖面编辑产物在 project.sqlite 的节 id（单剖面 dock）。
constexpr char kSectionId[] = "default";

QVector<WellSectionPanel::WellChoice> toChoices(const QVector<WellSectionWorkflow::WellChoice> &choices)
{
  QVector<WellSectionPanel::WellChoice> out;
  out.reserve(choices.size());
  for (const auto &choice : choices)
    out.push_back({choice.id, choice.name, choice.hasCoordinates, choice.x, choice.y, choice.alignmentStatus, choice.crs});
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

WellSectionFenceWidget *createFence(DataCatalog *catalog, SelectionContext *selection,
                                   PaleoTaskService *tasks, metadata::WellSectionStore *store,
                                   FaultSetStore *faultStore,
                                   const QVector<WellSectionPanel::WellChoice> &choices,
                                   const std::function<WellSectionWorkflow *(DataCatalog *, QObject *)> &workflowFactory,
                                   WellSectionPanel *panel,
                                   const std::function<void()> &saveSectionEdits,
                                   QWidget *parent)
{
  WellSectionFenceWidget::Params params;
  params.catalog = catalog;
  params.selection = selection;
  params.tasks = tasks;
  params.store = store;
  params.faultStore = faultStore;
  params.workflowFactory = workflowFactory;
  params.choices = choices;
  auto *fence = new WellSectionFenceWidget(params, parent);
  QObject::connect(fence, &WellSectionFenceWidget::depthDomainChanged, panel,
                   [panel, saveSectionEdits](wellsection::DepthDomain domain) {
                     panel->setDepthDomain(domain);
                     saveSectionEdits();
                   });
  QObject::connect(fence, &WellSectionFenceWidget::spacingModeChanged, panel,
                   [panel](wellsection::SpacingMode mode) { panel->setSpacingMode(mode); });
  return fence;
}
} // namespace

bool PaleoMainWindow::bindWellSectionStores(PaleoProjectStore *store, QString *boundPath)
{
  if (!store || store->metaDbPath().isEmpty() || !m_impl->m_sharedWellSectionStore ||
      !m_impl->m_sharedWellSectionFaultStore) {
    clearWellSectionStores(); boundPath->clear(); return false;
  }
  // #973 第二批：两库由组装根（AppContext 值成员）随 projectOpened 重绑并打开，
  // 主窗只接非拥有指针，不再自建；值成员地址稳定，重绑不悬空消费方指针。
  m_impl->m_wellSectionStore = m_impl->m_sharedWellSectionStore;
  m_impl->m_wellSectionFaultStore = m_impl->m_sharedWellSectionFaultStore;
  QString error;
  // 打开校验保持旧语义（open 幂等）：库打不开即绑定失败，不把失败读成「无存档」。
  if (!m_impl->m_wellSectionStore->open(&error) || !m_impl->m_wellSectionFaultStore->open(&error)) {
    paleo::qgis::logMessage(tr("连井剖面编辑库打开失败：%1").arg(error), QStringLiteral("Paleo"));
    clearWellSectionStores(); boundPath->clear(); return false;
  }
  *boundPath = store->metaDbPath();
  m_impl->m_wellSectionWf->setFaultSetStore(m_impl->m_wellSectionFaultStore);
  paleo::fault::FaultSet probe;
  const bool has = m_impl->m_wellSectionFaultStore->load(probe, &error) && probe.faultCount() > 0;
  m_impl->m_wellSectionPanel->setFaultsAvailable(has, has ? QString() : tr("工程内无断层解释"));
  if (m_impl->m_wellSectionBand)
    paleo::qgis::setBandWellLayerByPaleoId(m_impl->m_wellSectionBand, QStringLiteral("wells"),
                                           QStringLiteral("id"));
  if (m_impl->m_wellSectionFence) m_impl->m_wellSectionFence->setStore(m_impl->m_wellSectionStore, m_impl->m_wellSectionFaultStore);
  // #213：剖面页的解释岩性资产选择（含整表恢复）→ 推给测井预测服务，预测输入
  // 的岩性与界面展示同源。连接只需建一次；恢复路径由
  // setLithoAssetSelections 的逐条广播触发（本函数先于恢复调用）。
  if (m_impl->m_wellSectionWf && !m_impl->m_lithoSyncConnected) {
    m_impl->m_lithoSyncConnected = true;
    connect(m_impl->m_wellSectionWf, &WellSectionWorkflow::lithoSelectionChanged, this,
            [this] { pushLithoSelectionsToPrediction(); });
  }
  return true;
}

void PaleoMainWindow::attachWellSection(PaleoTaskService *taskSvc,
                                        PaleoProjectStore *store)
{
  if (!m_impl->m_wellSectionPanel || !m_impl->m_previewDoc || !m_impl->m_previewDoc->catalog())
    return;
  auto *panel = m_impl->m_wellSectionPanel;
  if (!m_impl->m_wellSectionWorkflowFactory) {
    PaleoNotify::warning(this, tr("连井剖面"), tr("连井剖面编排工厂未注入"));
    return;
  }
  auto *wf = m_impl->m_wellSectionWorkflowFactory(m_impl->m_previewDoc->catalog(), this);
  m_impl->m_wellSectionWf = wf; wf->setTaskService(taskSvc);
  wf->setSeismicTaskService(m_impl->m_seismicTaskSvc); wf->setSectionWorkbench(m_impl->m_sectionWorkbench);
  connect(panel,&WellSectionPanel::timeDepthSettingsRequested,this,&PaleoMainWindow::showTimeDepthAlignment);
  // 剖面编辑产物落库（井序 + 连线改接 + 深度域 + 井间距；每次落盘版本 +1
  // ——Oracle #2）。深度域/间距进剖面状态（方向 69/98 工程级 round-trip）：
  // 用户域/井距动作与井序/改接同一保存钩子。无工程库（store 空/未开工程）
  // 时编辑仅驻内存。

  const auto boundPath = std::make_shared<QString>(); const auto sessionClosed = std::make_shared<bool>(false);
  const auto bindStores = [this, store, boundPath, sessionClosed] {
    if (*sessionClosed) { clearWellSectionStores(); boundPath->clear(); return false; }
    return bindWellSectionStores(store, boundPath.get());
  };
  bindStores();
  connect(panel, &WellSectionPanel::faultsRequested, this,
          [wf, panel, this] {
            // 每次请求现读 store（最近落盘的断层解释即时可见）。
            const WellSectionWorkflow::FaultProjection fp =
                wf->faultProjection(panel->wells());
            panel->setFaultTraces(fp.traces, fp.status);
          });

  // 三处一致性：主面板的用户域/井距动作 → 打开中的栅状图各剖面同步；
  // 反向（fence 内动作 → 主面板）在 fence 创建处接线。
  connect(panel, &WellSectionPanel::depthDomainChanged, this,
          [this](wellsection::DepthDomain domain) {
            if (m_impl->m_wellSectionFence)
              m_impl->m_wellSectionFence->setDepthDomain(domain);
          });
  connect(panel, &WellSectionPanel::spacingModeChanged, this,
          [this](wellsection::SpacingMode mode) {
            if (m_impl->m_wellSectionFence)
              m_impl->m_wellSectionFence->setSpacingMode(mode);
          });

  // #128：结果按 workflow 的当前世代过滤（wf->currentGeneration()），不记
  // request() 的返回值——同步/早退路径在返回前就已 emit，旧实现把那一次
  // 结果当陈旧丢掉（面板卡在忙碌、地震缝状态不显示）。
  auto catalogPath =
      std::make_shared<QString>(m_impl->m_previewDoc->catalog()->catalogPath());

  // 井集/连线改接/深度域持久化：用户改动才写（程序化恢复不发这些信号）。
  const auto saveSectionEdits = [this] { saveWellSectionEdits(); };
  connect(panel, &WellSectionPanel::wellIdsChanged, this,
          [saveSectionEdits](const QStringList &) { saveSectionEdits(); });
  connect(panel, &WellSectionPanel::linkOverridesChanged, this,
          [saveSectionEdits](const QVector<wellsection::LinkOverride> &) {
            saveSectionEdits();
          });
  connect(panel, &WellSectionPanel::depthDomainChanged, this,
          [saveSectionEdits](wellsection::DepthDomain) {
            saveSectionEdits();
          });
  // 井间距同为剖面状态（方向 98）：用户动作与域/井序同一保存钩子。
  connect(panel, &WellSectionPanel::spacingModeChanged, this,
          [saveSectionEdits](wellsection::SpacingMode) {
            saveSectionEdits();
          });

  connect(panel, &WellSectionPanel::dataRequested, this,
          [wf, panel](const QStringList &ids, const QStringList &mnemonics) {
            panel->setBusy(true);
            wf->request(ids, mnemonics);
          });

  // 分层来源切换：面板菜单点选（已写 QSettings）→ workflow 选择 + 重取。
  // 井集空时只记选择——下一场景恢复/选井请求自然带上。
  const auto toTopsChoices =
      [](const QVector<WellSectionWorkflow::TopsSourceChoice> &in) {
        QVector<WellSectionPanel::TopsSourceChoice> out;
        out.reserve(in.size());
        for (const auto &c : in)
          out.push_back({c.assetId, c.label});
        return out;
      };
  connect(panel, &WellSectionPanel::topsSourceChanged, this,
          [wf, panel](const QString &assetId) {
            wf->setTopsSource(assetId);
            if (!panel->wellIds().isEmpty())
            {
              panel->setBusy(true);
              wf->request(panel->wellIds(),
                          panel->sectionTemplate().mnemonics());
            }
          });
  connect(wf, &WellSectionWorkflow::sectionReady, this,
          [wf, panel](int gen, const QVector<wellsection::Well> &wells,
                      const QStringList &warnings) {
            if (gen != wf->currentGeneration())
              return; // 陈旧世代丢弃
            panel->setBusy(false);
            panel->setSection(wells);
            panel->setWarnings(warnings);
            panel->setMnemonicChoices(wf->availableMnemonics(panel->wellIds()));
            for (const QString &w : warnings)
              paleo::qgis::logMessage(w, QStringLiteral("Paleo"));
          });

  connect(panel, &WellSectionPanel::seismicRequested, this,
          [this, wf, panel] {
            const auto volume=m_impl->m_sectionLink?m_impl->m_sectionLink->activeVolume():nullptr;
            const auto src=wf->seismicSource(volume?paleo::fromFsPath(volume->Path()):QString());
            wf->requestSeismic(panel->wells(), src);
          });
  connect(wf, &WellSectionWorkflow::seismicReady, this,
          [wf, panel](int gen, const wellsection::SeismicStrip &strip) {
            if (gen != wf->currentSeismicGeneration())
              return;
            panel->setSeismicStrip(strip);
          });

  // 地震可用性：初始一次 + 剖面体变更跟随（禁用按钮带原因，§35）。
  const auto syncSeismic = [this, wf, panel] {
    const auto volume=m_impl->m_sectionLink?m_impl->m_sectionLink->activeVolume():nullptr;
    const auto source=wf->seismicSource(volume?paleo::fromFsPath(volume->Path()):QString());
    panel->setSeismicAvailable(!source.path.isEmpty(),source.status);
  };
  syncSeismic();
  if (m_impl->m_sectionLink)
    connect(m_impl->m_sectionLink, &SeismicMapLink::sectionVolumeChanged, panel,
            [syncSeismic](std::shared_ptr<const seismic::SgyVolume>) {
              syncSeismic();
            });

  // catalog 变更：300ms 去抖 → 刷新井选项；换工区 → 重绑编辑库并按
  // 落库行恢复井序/连线改接；同工区数据变化 → 有井即重取。
  auto *debounce = new QTimer(this);
  debounce->setSingleShot(true);
  debounce->setInterval(300);
  const auto restoreWells = [this, wf, panel, bindStores](const QVector<WellSectionPanel::WellChoice> &choices) {
    QStringList saved;
    QVector<wellsection::LinkOverride> overrides;
    if (bindStores() && m_impl->m_wellSectionStore)
    {
      QString err;
      const metadata::WellSectionRecord rec =
          m_impl->m_wellSectionStore->load(QString::fromLatin1(kSectionId), &err);
      saved = rec.wellIds;
      overrides = fromStoreOverrides(rec.linkOverrides);
      // 深度域是剖面状态（方向 69）：仅库中有记录（version>0）才以工程级
      // 覆盖面板；无记录时保留面板现状——应用级 QSettings 偏好就是缺省，
      // 不得被 store 缺省 MD 静默盖回（R1-3 M1）。程序化 setter 不发信号、
      // 不重发数据请求之外的持久化钩子；此时面板井集已清（setDepthDomain
      // 不触发在途请求）。井间距同口径（方向 98）：行里存过才回读，缺档
      //（旧库行）保持面板现状。
      if (rec.valid())
      {
        panel->setDepthDomain(rec.depthDomain);
        if (rec.spacing.has_value())
          panel->setSpacingMode(*rec.spacing);
      }
      // 解释来源选择整表灌入（方向 98）：无行 = 全默认取最新；选择失效
      //（资产删链）由消费侧回落 + 告警。
      QString selErr;
      wf->setLithoAssetSelections(
          m_impl->m_wellSectionStore->loadInterpretationSelections(&selErr));
      if (!selErr.isEmpty())
        reportWellSection(this, tr("解释岩性来源"),
                          tr("解释岩性来源读回失败：%1").arg(selErr),
                          /*info=*/false);
    }
    QSet<QString> existing;
    for (const auto &c : choices)
      existing.insert(c.id);
    QStringList ids;
    for (const QString &id : saved)
      if (existing.contains(id))
        ids << id;
    panel->setLinkOverrides(overrides);
    if (ids.isEmpty())
    {
      // 新工程无存档：旧工程井集滞留显示会与空改接集混合——显式清空
      //（不发数据请求/忙碌闪动）。
      if (!panel->wellIds().isEmpty())
        panel->setSection({});
      return;
    }
    panel->setWellIds(ids);
  };
  connect(debounce, &QTimer::timeout, this,
          [this, wf, panel, catalogPath, restoreWells,
           toTopsChoices, syncSeismic] {
            syncSeismic();
            const auto freshChoices = toChoices(wf->wellChoices());
            panel->setWellChoices(freshChoices);
            const QString path = m_impl->m_previewDoc->catalog()->catalogPath();
            const bool catalogChanged = path != *catalogPath;
            if (catalogChanged)
            {
              // #124 + UIV-D01：工区身份变了——先作废在途代、按新工区隔离
              // 偏好，再喂候选并恢复井集。
              *catalogPath = path;
              wf->cancel();
              wf->setTopsSource(QString());
              panel->setBusy(false); panel->setWarnings({}); panel->setSection({});
              panel->setProjectScope(path);
            }
            // 分层来源候选随 catalog 链接刷新；面板侧对失效选择自动回落
            // 默认——同步 workflow 保持一致。
            panel->setTopsSourceChoices(toTopsChoices(wf->topsSourceChoices({}))); wf->setTopsSource(panel->topsSource());
            if (m_impl->m_wellSectionFence) // 栅格井选项随 catalog 刷新
              m_impl->m_wellSectionFence->setChoices(freshChoices);
            if (catalogChanged)
              restoreWells(freshChoices);
            else if (!panel->wellIds().isEmpty())
            {
              panel->setBusy(true);
              wf->request(panel->wellIds(), panel->sectionTemplate().mnemonics());
            }
          });
  connect(m_impl->m_previewDoc->catalog(), &DataCatalog::changed, debounce,
          qOverload<>(&QTimer::start));
  if (m_impl->m_sectionWorkbench)
    connect(m_impl->m_sectionWorkbench, &SectionWorkbench::alignmentsChanged, debounce,
            qOverload<>(&QTimer::start));

  // 剖面-平面联动：剖面线位高亮（井序连线）+ 点名反向闪烁。线位随
  // 井集/井序/取数回填刷新；闪烁经 well 层 fid 解析。
  if (m_impl->m_canvasCtl && !m_impl->m_wellSectionBand)
  {
    m_impl->m_wellSectionBand = new WellSectionMapBand(m_impl->m_canvasCtl->canvas(), this);
    bindStores(); // 首次解析井位层（band 就位后）
  }
  WellSectionMapBand *const band = m_impl->m_wellSectionBand;
  const auto syncBand = [this, panel, band] {
    syncDockWellSectionFootprint(linkageHub(), panel, band);
  };
  connect(panel, &WellSectionPanel::wellIdsChanged, this,
          [syncBand](const QStringList &) { syncBand(); });
  connect(panel, &WellSectionPanel::wellClicked, this, [band](const QString &id) {
    if (band)
      band->flashWell(id);
  });
  wireWellSectionDockFootprintLifecycle(this, m_impl->m_wellSectionDock, panel, band, [this] { refreshWellSectionDataTreeAndFootprints(); }, m_impl->m_workspaceDocuments);
  // 图片锚双击（方向 79）：预览 + 深度输入 → catalog 就地更新（updateVersionExtra
  // 通道，审计进 #history）；changed() 的防抖重载链让剖面随新锚深重摆。
  connect(panel, &WellSectionPanel::imageAnchorEditRequested, this,
          [this, panel](const QString &wellId, const QString &assetId, double curDepth) {
            auto *cat = m_impl->m_previewDoc ? m_impl->m_previewDoc->catalog() : nullptr;
            if (!cat)
              return;
            const CatalogVersion v = cat->currentVersion(assetId);
            if (v.id.isEmpty())
              return;
            PaleoDepthAnchorDialog::Context ctx;
            ctx.wellName = cat->entityById(wellId).name;
            ctx.fileName = v.fileName.isEmpty()
                               ? cat->assetById(assetId).displayName
                               : v.fileName;
            ctx.hasAnchor = curDepth > 0.0 && std::isfinite(curDepth);
            ctx.currentDepth = curDepth;
            ctx.anchorSource =
                v.extra.value(QLatin1String("depthMd#source")).toString();
            ctx.imagePath = m_impl->m_previewDoc->absolutePathForVersion(v);
            PaleoDepthAnchorDialog::Result res;
            if (!PaleoDepthAnchorDialog::prompt(panel, ctx, &res))
              return;
            paleo::WellAttachmentOps ops(cat);
            paleo::DepthInputStatus st = paleo::DepthInputStatus::Ok;
            QString err;
            if (!ops.setDepthAnchor(
                    v.id, res.clear ? QString() : QString::number(res.depth),
                    &st, &err))
              reportWellSection(this, tr("深度锚未保存"),
                                err.isEmpty() ? tr("图片深度锚未能写入") : err, false);
          });
  // 解释岩性来源（方向 98 多解释显式选择）：枚举该井解释资产（版本降序）
  // → 选择对话框（首项 = 默认取最新，当前选择预选）→ workflow 选择 + 工程
  // 库落表 + 重取剖面（多份时题注/告警点名消费与落选来源）。无解释资产
  // 如实提示（岩屑/GR 推断兜底是正常态），不开对话框。
  connect(panel, &WellSectionPanel::lithoSourceEditRequested, this,
          [this, wf, panel](const QString &wellId) {
            if (wellId.isEmpty())
              return;
            const auto choices = wf->lithoSourceChoices(wellId);
            if (choices.isEmpty())
            {
              reportWellSection(
                  this, tr("解释岩性来源"),
                  tr("井 %1 无解释岩性资产（岩屑/GR 推断兜底是正常态）").arg(wellId),
                  /*info=*/true);
              return;
            }
            const QString def = tr("默认（最新版本）");
            QStringList items;
            items << def;
            const QString current = wf->lithoAssetSelections().value(wellId);
            int selected = 0;
            for (int i = 0; i < choices.size(); ++i)
            {
              items << choices.at(i).label;
              if (choices.at(i).assetId == current)
                selected = i + 1;
            }
            PaleoPrompt::ItemOptions opt;
            opt.current = selected;
            const auto choice = PaleoPrompt::getItem(panel, tr("解释岩性来源"), tr("消费的解释资产："), items, opt);
            if (!choice)
              return;
            const int idx = items.indexOf(*choice);
            const QString assetId =
                idx <= 0 ? QString() : choices.at(idx - 1).assetId;
            if (m_impl->m_wellSectionStore) {
              QString storeErr;
              if (!m_impl->m_wellSectionStore->saveInterpretationSelection(wellId, assetId, &storeErr)) {
                reportWellSection(this, tr("解释岩性来源"),
                                  tr("解释岩性来源保存失败：%1").arg(storeErr),
                                  false);
                return;
              }
            }
            wf->setLithoAssetSelection(wellId, assetId);
            panel->setBusy(true);
            wf->request(panel->wellIds(),
                        panel->sectionTemplate().mnemonics());
          });

  // sectionReady 回填后井位才可读——同步进现有回填槽。
  connect(wf, &WellSectionWorkflow::sectionReady, this,
          [syncBand](int, const QVector<wellsection::Well> &,
                     const QStringList &) { syncBand(); });

  // 栅状图（fence）：面板入口 → 中央文档；工厂只建内容，标签生命周期归文档类。
  connect(panel, &WellSectionPanel::fenceRequested, this, [this] {
    if (m_impl->m_workspaceDocuments)
      m_impl->m_workspaceDocuments->openDocument(QStringLiteral("fence"));
  });
  if (m_impl->m_workspaceDocuments) {
    m_impl->m_workspaceDocuments->registerDocument(
        QStringLiteral("fence"), [this, wf, taskSvc, panel, saveSectionEdits]() -> QWidget * {
          auto *fence = createFence(m_impl->m_previewDoc ? m_impl->m_previewDoc->catalog() : nullptr,
                                    m_impl->m_selection, taskSvc, m_impl->m_wellSectionStore,
                                    m_impl->m_wellSectionFaultStore,
                                    toChoices(wf->wellChoices()), m_impl->m_wellSectionWorkflowFactory, panel,
                                    saveSectionEdits, this);
          if (!fence)
            return nullptr;
          wireStandaloneFenceFootprint(this, fence, &m_impl->m_wellSectionFence);
          return fence;
        });
  }
  // #124：工程即将切换——作废在途取数/井间缝（迟到结果按世代丢弃）并清空
  // 面板。新工程在 projectOpened 恢复，catalog 去抖仍负责后续数据刷新；
  // 恢复为空时面板保持空，不再残留上一工程的井。
  if (m_impl->m_projectSvc) {
    connect(m_impl->m_projectSvc, &QgisProjectService::projectAboutToClose, panel,
            [this, wf, panel, sessionClosed, boundPath] {
      *sessionClosed = true;
      wf->cancel();
      wf->setTopsSource(QString());
      panel->setBusy(false); panel->setWarnings({}); panel->setSection({});
      panel->setProjectScope(QString()); // UIV-D01：先丢掉上一工程的 ast-N
      m_impl->m_wellSectionEditsDirty = false;
      clearWellSectionStores();
      boundPath->clear();
    });
    // AppContext 已先绑定工程元数据库；不依赖 catalogPath 是否变化或 300ms 去抖。
    connect(m_impl->m_projectSvc, &QgisProjectService::projectOpened, panel,
            [this, wf, panel, sessionClosed, catalogPath, restoreWells, toTopsChoices] {
      *sessionClosed = false;
      *catalogPath = m_impl->m_previewDoc->catalog()->catalogPath();
      const QString scope = (m_impl->m_projectSvc && !m_impl->m_projectSvc->projectPath().isEmpty())
                                ? m_impl->m_projectSvc->projectPath()
                                : *catalogPath;
      panel->setProjectScope(scope);
      const auto choices = toChoices(wf->wellChoices());
      panel->setWellChoices(choices);
      // 先喂候选并同步 workflow，再 restoreWells / dataRequested，避免带着
      // 上一工程的 ast-N 去取本工程的分层（UIV-D01）。
      panel->setTopsSourceChoices(toTopsChoices(wf->topsSourceChoices({}))); wf->setTopsSource(panel->topsSource());
      restoreWells(choices);
    });
  }

  // 初始装配同恢复路径。分层来源：先喂候选（面板对失效 id 自动回落
  // 默认），再按面板当前有效值同步 workflow——恢复口径单源在面板。
  const auto initialChoices = toChoices(wf->wellChoices());
  if (m_impl->m_projectSvc && !m_impl->m_projectSvc->projectPath().isEmpty())
    panel->setProjectScope(m_impl->m_projectSvc->projectPath());
  else if (m_impl->m_previewDoc && m_impl->m_previewDoc->catalog())
    panel->setProjectScope(m_impl->m_previewDoc->catalog()->catalogPath());
  panel->setWellChoices(initialChoices);
  panel->setTopsSourceChoices(toTopsChoices(wf->topsSourceChoices({}))); wf->setTopsSource(panel->topsSource());
  restoreWells(initialChoices);

  wireWellSectionDataTreeAndCommands(debounce);
}

bool PaleoMainWindow::saveWellSectionEdits(QString *error)
{
  if (!m_impl->m_wellSectionStore && !m_impl->m_wellSectionEditsDirty)
    return true; // 无工程库且从未失败：编辑仅驻内存（既有契约）
  const paleo::VoidResult written =
      writeWellSectionEdits(m_impl->m_wellSectionPanel, QString::fromLatin1(kSectionId));
  if (!written.hasValue())
  {
    m_impl->m_wellSectionEditsDirty = true;
    if (error)
      *error = written.message();
    return false;
  }
  m_impl->m_wellSectionEditsDirty = false;
  return true;
}

bool PaleoMainWindow::resolveWellSectionEdits(bool *discardChosen)
{
  auto askChoice = [this]() {
    return m_impl->m_wellSectionSaveAsk
               ? m_impl->m_wellSectionSaveAsk(
                     tr("连井剖面尚未保存"),
                     tr("井序、连线改接或深度域未能写入磁盘。关闭或切换工程前是否重试保存？"))
               : PaleoNotify::askSaveDiscard(
                     this, PaleoNotify::AskIcon::Warning, tr("连井剖面尚未保存"),
                     tr("井序、连线改接或深度域未能写入磁盘。关闭或切换工程前是否重试保存？"),
                     tr("保存"), tr("放弃"), tr("取消"));
  };
  // #1388：放弃不在此清脏标——maybeSaveProject 链后续任一步（地层对比在跑/
  // 工程保存取消）中止关闭时编辑不得静默丢失；链全通过由调用方落清。
  if (m_impl->m_wellSectionEditsDirty) {
    const auto choice = askChoice();
    if (choice == PaleoNotify::SaveChoice::Cancel)
      return false;
    if (choice == PaleoNotify::SaveChoice::Save) {
      QString err;
      if (!saveWellSectionEdits(&err))
        return false;
    } else if (discardChosen) {
      *discardChosen = true;
    }
  }
  if (!m_impl->m_workspaceDocuments)
    return true;
  const QString wsPrefix = QStringLiteral("well_section:");
  const QString compPrefix = QStringLiteral("composite:");
  auto resolveView = [&](WellSectionView *view, const QString &docId, const QString &fallbackSid) {
    if (!view || !view->isDirty())
      return true;
    const auto choice = askChoice();
    if (choice == PaleoNotify::SaveChoice::Cancel)
      return false;
    if (choice == PaleoNotify::SaveChoice::Save) {
      const QString sid = !view->boundSectionId().isEmpty()
                              ? view->boundSectionId()
                              : (!fallbackSid.isEmpty() ? fallbackSid : QString::fromLatin1(kSectionId));
      if (!writeWellSectionEdits(view->panel(), sid).hasValue())
        return false;
      view->setEditsDirty(false);
      if (!docId.isEmpty())
        m_impl->m_workspaceDocuments->setDocumentDirty(docId, false);
    } else if (discardChosen) {
      *discardChosen = true;
    }
    return true;
  };
  for (const QString &docId : m_impl->m_workspaceDocuments->documentNames()) {
    QWidget *content = m_impl->m_workspaceDocuments->documentContent(docId);
    if (docId.startsWith(wsPrefix)) {
      if (!resolveView(qobject_cast<WellSectionView *>(content), docId, docId.mid(wsPrefix.size())))
        return false;
    } else if (docId.startsWith(compPrefix)) {
      if (auto *tab = qobject_cast<CompositeViewTab *>(content)) {
        for (const QString &paneId : tab->currentLayout().leafInstanceIds()) {
          auto *wsView = qobject_cast<WellSectionView *>(tab->paneContent(paneId));
          if (!resolveView(wsView, QString(), QString()))
            return false;
        }
      }
    }
  }
  return true;
}

void PaleoMainWindow::applyWellSectionEditDiscards()
{
  m_impl->m_wellSectionEditsDirty = false;
  if (!m_impl->m_workspaceDocuments)
    return;
  const QString wsPrefix = QStringLiteral("well_section:");
  const QString compPrefix = QStringLiteral("composite:");
  for (const QString &docId : m_impl->m_workspaceDocuments->documentNames()) {
    QWidget *content = m_impl->m_workspaceDocuments->documentContent(docId);
    if (docId.startsWith(wsPrefix)) {
      if (auto *v = qobject_cast<WellSectionView *>(content))
        v->setEditsDirty(false);
      m_impl->m_workspaceDocuments->setDocumentDirty(docId, false);
    } else if (docId.startsWith(compPrefix)) {
      if (auto *tab = qobject_cast<CompositeViewTab *>(content)) {
        for (const QString &paneId : tab->currentLayout().leafInstanceIds()) {
          if (auto *v = qobject_cast<WellSectionView *>(tab->paneContent(paneId)))
            v->setEditsDirty(false);
        }
      }
    }
  }
}

void PaleoMainWindow::refreshWellSectionDataTreeAndFootprints()
{
  using namespace paleo::workspace;
  QVector<DataListPanel::WellSectionNavEntry> entries;
  QHash<QString, WellSectionWorkflow::WellChoice> choiceById;
  if (m_impl->m_wellSectionWf) for (const auto &c : m_impl->m_wellSectionWf->wellChoices()) choiceById.insert(c.id, c);
  QSet<QString> openSectionIds;
  for (WellSectionView *v : findChildren<WellSectionView *>())
    if (v && !v->boundSectionId().isEmpty()) openSectionIds.insert(v->boundSectionId());
  if ((m_impl->m_wellSectionDock && m_impl->m_wellSectionDock->isVisible()) ||
      (m_impl->m_workspaceDocuments && m_impl->m_workspaceDocuments->isDocumentOpen(QStringLiteral("wellSectionDock"))))
    openSectionIds.insert(QStringLiteral("default"));

  auto *hub = linkageHub();
  QSet<QString> nextPublishedIds;
  if (m_impl->m_wellSectionStore) {
    for (const QString &secId : m_impl->m_wellSectionStore->sectionIds()) {
      if (secId.trimmed().isEmpty()) continue;
      const metadata::WellSectionRecord rec = m_impl->m_wellSectionStore->load(secId);
      if (!rec.valid() || rec.wellIds.isEmpty()) continue;
      DataListPanel::WellSectionNavEntry entry;
      entry.sectionId = secId;
      entry.displayName = (secId == QLatin1String("default")) ? tr("默认连井剖面") : secId;
      entry.wellIds = rec.wellIds;
      QVector<QPointF> pts; QStringList validWellIds;
      for (const QString &wid : rec.wellIds) {
        const auto it = choiceById.constFind(wid);
        if (it != choiceById.cend()) {
          entry.wellNames << (it->name.isEmpty() ? wid : it->name);
          if (it->hasCoordinates && std::isfinite(it->x) && std::isfinite(it->y)) {
            pts.append(QPointF(it->x, it->y)); validWellIds.append(wid);
          }
        } else { entry.wellNames << wid; }
      }
      entry.hasPlanarCoords = (pts.size() >= 2);
      entry.visibleOnMap = m_impl->m_wellSectionMapVisible.value(secId, true);
      entries.append(entry);
      if (hub && entry.hasPlanarCoords && entry.visibleOnMap && !openSectionIds.contains(secId)) {
        SpatialCompanionFootprint fp;
        fp.viewInstanceId = QStringLiteral("object.well_section:") + secId;
        fp.footprintId = QStringLiteral("well_section_line");
        fp.title = entry.displayName;
        fp.sourceViewType = QString::fromLatin1(ViewTypeIds::kWellSection);
        fp.objectRef = {QString::fromLatin1(DataItemKinds::kWellSection), secId, {}, {}};
        fp.objectKey = fp.objectRef.toCanonicalKey();
        fp.visualState = CompanionVisualState::ReferenceVisible;
        fp.channel = LinkageChannel::A;
        fp.geometryKind = CompanionGeometryKind::Polyline;
        fp.strokeWidthMm = 0.6; fp.dashed = true; fp.snappable = true;
        CompanionFeature feat;
        feat.featureKey = secId; feat.label = entry.displayName; feat.vertices = std::move(pts);
        feat.role = QStringLiteral("well_section_line");
        feat.attributes.insert(QStringLiteral("wellIds"), validWellIds.join(QLatin1Char(',')));
        feat.attributes.insert(QStringLiteral("paleo_object_kind"), fp.objectRef.kind);
        feat.attributes.insert(QStringLiteral("paleo_object_id"), fp.objectRef.id);
        fp.features.append(std::move(feat));
        hub->publishFootprint(fp);
        nextPublishedIds.insert(secId);
      }
    }
  }
  if (hub) {
    for (const QString &oldId : std::as_const(m_impl->m_publishedWellSectionObjIds))
      if (!nextPublishedIds.contains(oldId))
        hub->clearViewFootprints(QStringLiteral("object.well_section:") + oldId);
  }
  m_impl->m_publishedWellSectionObjIds = nextPublishedIds;
  if (auto *dataList = findChild<DataListPanel *>()) dataList->setWellSections(entries);
}

void PaleoMainWindow::syncWellSectionViewVisualStates(const QString &activeSectionId)
{
  using namespace paleo::workspace;
  for (WellSectionView *v : findChildren<WellSectionView *>()) {
    if (!v || v->boundSectionId().isEmpty()) continue;
    const bool active = activeSectionId.isEmpty()
                            ? (m_impl->m_workspaceDocuments && m_impl->m_workspaceDocuments->currentDocumentContent() == v)
                            : (v->boundSectionId() == activeSectionId);
    v->setCompanionVisualState(active ? CompanionVisualState::Active : CompanionVisualState::OpenInactive);
  }
}

void PaleoMainWindow::ensureWellSectionVisibleOnMaps(const QString &sectionId)
{
  if (!m_impl->m_wellSectionStore || !m_impl->m_wellSectionWf || sectionId.trimmed().isEmpty()) return;
  const metadata::WellSectionRecord rec = m_impl->m_wellSectionStore->load(sectionId.trimmed());
  if (!rec.valid() || rec.wellIds.isEmpty()) return;
  QHash<QString, WellSectionWorkflow::WellChoice> choiceById;
  for (const auto &c : m_impl->m_wellSectionWf->wellChoices()) choiceById.insert(c.id, c);
  double minX = std::numeric_limits<double>::infinity(), minY = minX;
  double maxX = -std::numeric_limits<double>::infinity(), maxY = maxX;
  int coordCount = 0;
  for (const QString &wid : rec.wellIds) {
    const auto it = choiceById.constFind(wid);
    if (it != choiceById.cend() && it->hasCoordinates && std::isfinite(it->x) && std::isfinite(it->y)) {
      minX = qMin(minX, it->x); minY = qMin(minY, it->y);
      maxX = qMax(maxX, it->x); maxY = qMax(maxY, it->y); ++coordCount;
    }
  }
  if (coordCount < 2) return;
  if (m_impl->m_wellSectionBand) m_impl->m_wellSectionBand->ensureBoundsVisibleIfOutside(minX, minY, maxX, maxY);
  for (Map2DView *mv : findChildren<Map2DView *>()) {
    if (!mv || !mv->isVisible() || mv->linkageChannel() != paleo::workspace::LinkageChannel::A || !mv->host()) continue;
    mv->ensureExtentVisible(minX, minY, maxX, maxY, QString());
  }
}

void PaleoMainWindow::focusOpenWellSectionTab(const QString &sectionId)
{
  if (!m_impl->m_workspaceDocuments || sectionId.trimmed().isEmpty()) return;
  const QString id = sectionId.trimmed();
  if (id == QLatin1String("fence") && m_impl->m_workspaceDocuments->isDocumentOpen(QStringLiteral("fence"))) {
    m_impl->m_workspaceDocuments->openDocument(QStringLiteral("fence")); return;
  }
  const QString docId = QStringLiteral("well_section:") + id;
  if (m_impl->m_workspaceDocuments->isDocumentOpen(docId)) {
    m_impl->m_workspaceDocuments->openDocument(docId); syncWellSectionViewVisualStates(id); return;
  }
  if (id == QLatin1String("default") && m_impl->m_workspaceDocuments->isDocumentOpen(QStringLiteral("wellSectionDock")))
    m_impl->m_workspaceDocuments->openDocument(QStringLiteral("wellSectionDock"));
}

void PaleoMainWindow::openWellSectionTab(const QString &sectionId)
{
  using namespace paleo::workspace;
  if (!m_impl->m_workspaceDocuments || !viewRegistry() || sectionId.trimmed().isEmpty()) return;
  const QString id = sectionId.trimmed();
  if (id == QLatin1String("fence")) { m_impl->m_workspaceDocuments->openDocument(QStringLiteral("fence")); return; }
  const QString docId = QStringLiteral("well_section:") + id;
  if (m_impl->m_workspaceDocuments->isDocumentOpen(docId)) {
    m_impl->m_workspaceDocuments->openDocument(docId); syncWellSectionViewVisualStates(id);
    ensureWellSectionVisibleOnMaps(id); return;
  }
  if (id == QLatin1String("default") && m_impl->m_workspaceDocuments->isDocumentOpen(QStringLiteral("wellSectionDock"))) {
    m_impl->m_workspaceDocuments->openDocument(QStringLiteral("wellSectionDock"));
    syncWellSectionViewVisualStates(); ensureWellSectionVisibleOnMaps(id); return;
  }
  ViewOpenRequest req;
  req.preferredViewTypeId = QString::fromLatin1(ViewTypeIds::kWellSection);
  req.primaryItem = {QString::fromLatin1(DataItemKinds::kWellSection), id, {}, {}};
  req.linkageChannel = LinkageChannel::A;
  const auto created = viewRegistry()->createView(req, this);
  if (!created || !created.value() || !created.value()->widget()) return;
  IPaleoView *view = created.value(); QWidget *vw = view->widget();
  const QString tabTitle = view->title().isEmpty() ? tr("连井剖面") : view->title();
  vw->setProperty("paleo.viewInstanceId", view->viewInstanceId());
  if (m_impl->m_workbenchShell) if (auto *ws = qobject_cast<WellSectionView *>(vw)) ws->setEmbeddedToolbarVisible(false);
  const bool ownsSelf = (dynamic_cast<QWidget *>(view) == vw);
  QObject::connect(vw, &QObject::destroyed, vw, [view, ownsSelf] {
    if (!ownsSelf) delete view;
  });
  m_impl->m_workspaceDocuments->adoptDocument(docId, vw, tabTitle, true);
  m_impl->m_workspaceDocuments->setDocumentViewType(docId, QString::fromLatin1(ViewTypeIds::kWellSection));
  m_impl->m_workspaceDocuments->openDocument(docId);
  syncWellSectionViewVisualStates(id); refreshWellSectionDataTreeAndFootprints();
  ensureWellSectionVisibleOnMaps(id);
}

void PaleoMainWindow::wireWellSectionDataTreeAndCommands(QTimer *debounce)
{
  bindCommand(QStringLiteral("view.focusOpenWellSectionTab"), [this](const QVariantMap &p) { focusOpenWellSectionTab(p.value(QStringLiteral("sectionId")).toString().trimmed()); });
  bindCommand(QStringLiteral("view.openWellSectionTab"), [this](const QVariantMap &p) { openWellSectionTab(p.value(QStringLiteral("sectionId")).toString().trimmed()); });
  if (auto *dl = findChild<DataListPanel *>()) {
    if (!m_impl->m_wellSectionDataListWired) {
      m_impl->m_wellSectionDataListWired = true;
      connect(dl, &DataListPanel::wellSectionActivated, this, [this](const QString &id) { openWellSectionTab(id); });
      connect(dl, &DataListPanel::wellSectionLocateRequested, this, [this](const QString &id) { ensureWellSectionVisibleOnMaps(id); showPage(QStringLiteral("compose")); });
      connect(dl, &DataListPanel::wellSectionOpenModeRequested, this, [this](const QString &id, const QString &mode) {
        if (mode == QLatin1String("fence")) { openWellSectionTab(QStringLiteral("fence")); return; }
        openWellSectionTab(id);
        if (mode == QLatin1String("split") && m_impl->m_workspaceDocuments)
          (void)m_impl->m_workspaceDocuments->splitDocument(QStringLiteral("well_section:") + id.trimmed(), paleo::docking::DockSide::Right);
      });
      connect(dl, &DataListPanel::wellSectionToggleMapVisibleRequested, this, [this](const QString &id, bool vis) {
        if (!id.isEmpty()) { m_impl->m_wellSectionMapVisible.insert(id, vis); refreshWellSectionDataTreeAndFootprints(); }
      });
    }
  }
  if (m_impl->m_projectSvc && m_impl->m_wellSectionPanel) {
    connect(m_impl->m_projectSvc, &QgisProjectService::projectOpened, m_impl->m_wellSectionPanel, [this] { refreshWellSectionDataTreeAndFootprints(); });
    connect(m_impl->m_projectSvc, &QgisProjectService::projectAboutToClose, m_impl->m_wellSectionPanel,
            [this] { m_impl->m_wellSectionMapVisible.clear(); refreshWellSectionDataTreeAndFootprints(); });
  }
  if (m_impl->m_workspaceDocuments) {
    if (m_impl->m_wellSectionDock) m_impl->m_workspaceDocuments->registerDockDocument(m_impl->m_wellSectionDock);
    connect(m_impl->m_workspaceDocuments, &WorkspaceDockDocuments::currentChanged, this, [this](const QString &) { syncWellSectionViewVisualStates(); });
    connect(m_impl->m_workspaceDocuments, &WorkspaceDockDocuments::documentClosed, this, [this](const QString &docId) {
      if (docId == QLatin1String("wellSectionDock") || docId.startsWith(QLatin1String("well_section:"))) {
        refreshWellSectionDataTreeAndFootprints(); syncWellSectionViewVisualStates();
      }
    });
  }
  if (debounce) connect(debounce, &QTimer::timeout, this, [this] { refreshWellSectionDataTreeAndFootprints(); });
  refreshWellSectionDataTreeAndFootprints();
}

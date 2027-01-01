// 层：组装根
#include "crossplotcontroller.h"
#include "appcontext.h"
#include "io/dataimportservice.h"
#include "linkage/selectioncontext.h"
#include "qgis/crossplotmaplink.h"
#include "qgis/qgiscanvascontroller.h"
#include "qgis/qgislayerservice.h"
#include "qgis/qgisprojectservice.h"
#include "services/faciestraining.h"
#include "catalog/datacatalog.h"
#include "ui/chrome/workbenchshell.h"
#include "ui/crossplot/crossplotpanel.h"
#include "ui/docking/shellwidgetregistry.h"
#include "ui/paleomainwindow.h"
#include "workflow/faciesclassify.h"
#include "ui/shortcuts/shortcutcatalog.h"
#include <QAction>
#include <QFileInfo>
#include <QTabWidget>
#include <QTimer>
#include <memory>
#include <qgslayertreeview.h>
namespace paleo::crossplot {
CrossplotController::CrossplotController(AppContext *ctx,
                                         PaleoMainWindow *window)
    : QObject(window), m_context(ctx) {
  auto *tabs = paleo::docking::ShellWidgetRegistry::findIn<QTabWidget>(
      window, QStringLiteral("bottomTabs"));
  // #418：tabs 查找失败时 nullptr 父对象的面板永不回收——挂到 window 名下
  // 兜底（仍不进 tab 树，但随主窗口销毁不泄漏）。
  m_panel = new CrossplotPanel(tabs ? static_cast<QWidget *>(tabs)
                                    : static_cast<QWidget *>(window));
  if (tabs) {
    const int idx = tabs->addTab(m_panel, tr("交会相分类"));
    tabs->setTabVisible(idx, false);
  }
  m_workflow = new FaciesClassifyWorkflow(ctx->taskSvc(), ctx->store(),
                                          ctx->layerSvc(), this);
  m_map = new CrossplotMapLink(ctx->canvasCtl()->canvas(), this);
  auto *action = new QAction(tr("交会相分类"), window);
  action->setObjectName(QStringLiteral("openCrossplot"));
  paleo::shortcuts::bindAction(QStringLiteral("main.crossplot.open"), action); // 方向63 登记
  window->addAction(action);
  connect(action, &QAction::triggered, this, [window, tabs, this] {
    if (auto *shell = window->workbenchShell())
      shell->setBottomVisible(true);
    if (tabs) {
      if (const int idx = tabs->indexOf(m_panel); idx >= 0) tabs->setTabVisible(idx, true);
      tabs->setCurrentWidget(m_panel);
    }
    scheduleSourceRefresh(/*interactive=*/true);
  });
  if (tabs)
    connect(tabs, &QTabWidget::currentChanged, this, [this, tabs] {
      if (tabs->currentWidget() == m_panel)
        scheduleSourceRefresh(/*interactive=*/true);
    });
  auto *catalog = ctx->importSvc()->catalog();
  connect(catalog, &DataCatalog::changed, this, [this] {
    if (m_refreshPending)
      return;
    m_refreshPending = true;
    QTimer::singleShot(150, this, [this] {
      m_refreshPending = false;
      // A-W6：退出排空期（drainTasks 泵事件）不再提交清单任务。
      if (m_context->previewsQuiesced())
        return;
      scheduleSourceRefresh(/*interactive=*/m_panel->isVisible());
    });
  });
  connect(ctx->projectSvc(), &QgisProjectService::projectOpened, this,
          [this, catalog](const QString &path) {
            if (m_loadTask)
              m_loadTask->requestCancel();
            if (m_sourceTask)
              m_sourceTask->requestCancel();
            ++m_generation;
            ++m_sourceEpoch; // 旧工程的清单任务结果一律作废
            m_sourceTask = nullptr;
            m_sourceRefreshPending = false;
            m_loadTask = nullptr;
            m_panel->setBusy(false);
            // 旧工程通道清单与选中项立即清空：刷新任务完成前旧 SourceSpec
            // （含旧工程 LAS 绝对路径）不得被 load() 读入新工程。
            m_sources.clear();
            m_panel->setSources({});
            m_workflow->setCatalog(catalog, QFileInfo(path).absolutePath());
            m_frame = {};
            m_panel->setFrame(m_frame);
            m_panel->setDimensions({});
            m_panel->setClassified(false);
            // 换工程：训练态整体重置（setCatalog→clear 不清训练集，这里显式
            // 记陈旧），质量区与摘要由 setDimensions/refreshTrainingState 清。
            m_trainedMethod = -1;
            m_selection = {}; // 旧样本选区行号作废（与 load/project 对齐）
            m_panel->setModelTrained(false);
            refreshTrainingState();
            m_map->clear();
            // projectOpened 是同步槽链（92% 进度停摆现场）：通道清单解析
            // 挪出关键路径——统一进共享任务服务的低优先级预热。
            scheduleSourceRefresh(/*interactive=*/false);
          });
  // 关闭工程：同步清空旧通道清单，并作废在途清单/样本任务。任务终态经
  // 排队的 applyFinish 送达：若关闭后没有新工程打开（projectOpened 不再
  // 推进代号），已成功但尚未送达的旧任务回包会把旧工程清单重新写回，
  // 且 catalog 关闭路径不关、isOpen() 拦不住——因此这里同步推进两个代号、
  // 丢弃任务指针与合并的待处理刷新。
  const auto clearSources = [this] {
    if (m_loadTask)
      m_loadTask->requestCancel();
    if (m_sourceTask)
      m_sourceTask->requestCancel();
    ++m_generation;
    ++m_sourceEpoch;
    m_loadTask = nullptr;
    m_sourceTask = nullptr;
    m_sourceRefreshPending = false;
    m_sources.clear();
    m_panel->setSources({});
    m_panel->setBusy(false);
  };
  connect(ctx->projectSvc(), &QgisProjectService::projectAboutToClose, this, clearSources);
  connect(ctx->projectSvc(), &QgisProjectService::projectClosed, this, clearSources);
  connect(m_panel, &CrossplotPanel::samplesRequested, this,
          &CrossplotController::load);
  connect(m_panel, &CrossplotPanel::axesRequested, this,
          &CrossplotController::project);
  connect(m_panel, &CrossplotPanel::lassoRequested, this,
          &CrossplotController::select);
  connect(m_panel, &CrossplotPanel::pointRequested, this,
          &CrossplotController::locate);
  connect(m_panel, &CrossplotPanel::classifyRequested, m_workflow,
          &FaciesClassifyWorkflow::classify);
  connect(m_panel, &CrossplotPanel::cancelRequested, this, [this] {
    if (m_loadTask)
      m_loadTask->requestCancel();
    m_workflow->cancel();
  });
  connect(m_panel, &CrossplotPanel::assignLabelRequested, this,
          [this](const QString &className) {
            // 选区行号来源 = select() 落定的当前 Selection.indices；无选区
            // （未套索/已切轴/未读样本）时只提示，不发空标注。
            if (m_selection.indices.isEmpty()) {
              m_panel->setMessage(tr("先在图上框选样本"));
              return;
            }
            m_workflow->assignTrainingLabel(m_selection.indices, className);
          });
  connect(m_panel, &CrossplotPanel::clearTrainingRequested, this,
          [this] { m_workflow->clearTraining(); });
  connect(m_panel, &CrossplotPanel::trainRequested, this, [this] {
    ClassificationOptions o = m_panel->options();
    o.selection.clear(); // 训练用全学习集；selection 只服务约束分类
    m_workflow->train(o);
  });
  connect(m_panel, &CrossplotPanel::methodChanged, this, [this] {
    // 方法切换：训练态按新方法重算（validate 下限与方法是绑定的）；已训练态
    // 按「模型方法 == 当前选择」刷新（LDA 模型不喂 QDA/kNN 推理）。
    const int current = int(m_panel->options().method);
    const bool matches = m_trainedMethod >= 0 && m_trainedMethod == current;
    m_panel->setModelTrained(matches);
    // 质量区：切回已训练方法 → 回填该次训练的 CV 质量；否则清空（旧方法的
    // 混淆矩阵不挂到新方法上）。m_trainedMethod == -1（陈旧/已清）时一切
    // 方法都不回填——报告与模型已失配。
    m_panel->setTrainingQuality(matches ? m_lastReport : QVariantMap{});
    refreshTrainingState();
  });
  connect(m_panel, &CrossplotPanel::paramsChanged, this,
          [this] { refreshTrainingState(); });
  connect(m_workflow, &FaciesClassifyWorkflow::trainingChanged, this, [this] {
    // 标注变更 / 清空 = 模型陈旧或作废（与 workflow classify 门禁同语义：
    // trainingDirty 即要求重训）。零标注初始态也经此落下禁用原因。
    m_trainedMethod = -1;
    m_panel->setModelTrained(false);
    m_panel->setTrainingQuality({}); // 陈旧/作废模型的旧混淆矩阵不得残留
    refreshTrainingState();
  });
  connect(m_workflow, &FaciesClassifyWorkflow::trainingReady, this,
          [this](const QVariantMap &report) {
            m_trainedMethod = report.value("supervisedMethod").toInt();
            m_lastReport = report; // 方法来回切换时质量区回填的缓存
            m_panel->setTrainingQuality(report);
            m_panel->setModelTrained(true);
            m_panel->setMessage(
                tr("训练完成：%1 折交叉验证；可在同方法下推理并写回工程。")
                    .arg(report.value("folds").toInt()));
          });
  connect(m_panel, &CrossplotPanel::writeRequested, this, [this] {
    m_workflow->write(m_context->selection()->activeHorizon());
  });
  connect(m_workflow, &FaciesClassifyWorkflow::busyChanged, m_panel,
          &CrossplotPanel::setBusy);
  connect(m_workflow, &FaciesClassifyWorkflow::progressChanged, m_panel,
          &CrossplotPanel::setProgress);
  connect(m_workflow, &FaciesClassifyWorkflow::failed, m_panel,
          &CrossplotPanel::setMessage);
  connect(m_workflow, &FaciesClassifyWorkflow::classificationReady, this,
          [this](const Classification &r) {
            m_panel->setClassified(true, r.counts);
            project(m_panel->axes());
            m_panel->setMessage(
                tr("分类完成；类别统计与置信度已计算。可写回工程。"));
          });
  connect(m_workflow, &FaciesClassifyWorkflow::productReady, this,
          [this](const FaciesProduct &p) {
            m_panel->setMessage(
                tr("分类成果已登记：%1。栅格可在智能编图中作为先验相图矢量化。")
                    .arg(p.path));
            // 伴生层上图决策：productReady 只 instantiate 主分类图
            // （p.layerId）；置信度 / 低置信掩膜两件已在 write() 内 declare
            // 进图层树（02_Prediction 组），交由用户按需手动开启——不替用户
            // 决定默认可见层，避免一次写回铺开三图层。
            if (!p.layerId.isEmpty()) {
              QString error;
              m_context->layerSvc()->instantiate(p.layerId, &error);
              if (!error.isEmpty())
                m_panel->setMessage(error);
            }
          });
  if (!ctx->projectSvc()->projectPath().isEmpty())
    m_workflow->setCatalog(
        catalog, QFileInfo(ctx->projectSvc()->projectPath()).absolutePath());
  refreshTrainingState(); // 首启训练态：禁用原因由控制器单一出处下发
  scheduleSourceRefresh(/*interactive=*/false);
}

// 交会通道清单要 wellCurveIndex 全井扫表头：外链 SpreadsheetML 是整本解析，
// 几十个文件分钟级——不能在工程打开（projectOpened 同步槽）或控制器构造
// 的 GUI 关键路径上同步做，也不再走未登记的 QtConcurrent 全局池（#961）。
// 这里统一进共享 PaleoTaskService 的 Document scope 任务：任务中心可见、
// 工程切换按会话取消、退出排空覆盖；面板可见用交互优先级。在途时新请求
// 合并为「最新待处理」（≤1 份）——在途任务完成后补一轮最新快照（表头已
// 落 WellLogSet 头缓存，补一轮不重复整本解析）。
void CrossplotController::scheduleSourceRefresh(bool interactive) {
  if (m_context->previewsQuiesced())
    return; // A-W6：退出排空期不再提交（迟到请求以真实原因拒绝/丢弃）
  if (m_context->projectSvc()->projectPath().isEmpty()) {
    // 工程已关闭（catalog 仍保持打开）：关闭后迟到的 catalog 合并刷新、
    // tab 激活等入口不得把旧工程清单重新装回面板。
    m_sources.clear();
    m_panel->setSources({});
    return;
  }
  if (m_sourceTask && m_sourceTask->running()) {
    // 有界合并：在途 + 最新待处理各一；同快照在途读取由激活方附着复用。
    m_sourceRefreshPending = true;
    return;
  }
  startSourceRefresh(interactive);
}

void CrossplotController::startSourceRefresh(bool interactive) {
  const auto path = m_context->projectSvc()->projectPath();
  auto *catalog = m_context->importSvc() ? m_context->importSvc()->catalog()
                                         : nullptr;
  const auto snap =
      CrossplotSources::snapshotCatalog(catalog, QFileInfo(path).absolutePath(),
                                        m_context->layerSvc()->declared());
  if (!snap.valid) {
    // catalog 缺席/未开工程：清空即如实（与旧同步口径一致），不起任务。
    m_sources.clear();
    m_panel->setSources({});
    return;
  }
  const quint64 epoch = m_sourceEpoch;
  const bool visible = interactive || m_panel->isVisible();
  auto result = std::make_shared<CrossplotSources::InventoryOutcome>();
  auto *task = m_context->taskSvc()->start(
      tr("交会通道清单刷新"),
      [snap, result](PaleoTask *t) {
        cluster::Control ctl{
            [t] { return t && t->cancelRequested(); },
            [t](double p) { t->reportBytes(qint64(p * 1000), 1000); }};
        *result = CrossplotSources::buildInventory(snap, ctl);
        return QString();
      },
      QString(), visible ? PaleoTask::Priority::Normal
                         : PaleoTask::Priority::Low,
      /*quiet=*/!visible);
  m_sourceTask = task;
  // 可见刷新的进度/取消反馈走任务中心（非 quiet）+ 面板消息；不占
  // setBusy——那是样本抽取的忙态，清单一轮刷新不得翻转它。
  if (visible)
    m_panel->setMessage(tr("正在刷新通道清单…"));
  connect(task, &PaleoTask::finished, this,
          [this, task, result, epoch, snap, visible] {
            if (m_sourceTask.data() != task)
              return; // 已被新工程/新一轮接管（旧任务的迟到回包不作数）
            m_sourceTask = nullptr;
            auto *cat = m_context->importSvc() ? m_context->importSvc()->catalog()
                                               : nullptr;
            const bool stillCurrent =
                epoch == m_sourceEpoch && cat && cat->isOpen() &&
                cat->mutationSeq() == snap.catalogMutationSeq;
            if (stillCurrent &&
                task->state() == PaleoTask::State::Succeeded) {
              m_sources = result->sources;
              QVector<SourceChoice> choices;
              for (const auto &s : m_sources)
                choices << s.choice;
              m_panel->setSources(choices);
              if (result->filesFailed > 0)
                m_panel->setMessage(tr("部分井源不可读：%1 个文件缺失或表头"
                                       "解析失败，已跳过。")
                                        .arg(result->filesFailed));
              else if (visible)
                m_panel->setMessage(QString());
            } else if (task->state() == PaleoTask::State::Failed) {
              m_panel->setMessage(task->errorText().isEmpty()
                                      ? tr("通道清单刷新失败")
                                      : task->errorText());
            }
            if (m_sourceRefreshPending) {
              m_sourceRefreshPending = false;
              scheduleSourceRefresh(/*interactive=*/m_panel->isVisible());
            }
          });
}
void CrossplotController::refreshTrainingState() {
  // 摘要区始终与 workflow 对齐（无样本/零标注 → 「未标注」）。
  m_panel->setTrainingSummary(m_workflow->trainingSummary());
  ClassificationOptions o = m_panel->options();
  o.selection.clear(); // 校验只看训练集与样本，selection 不参与
  const auto samples = m_workflow->samples();
  if (!samples) {
    m_panel->setTrainingState(false, tr("请先读取至少两个通道"));
    return;
  }
  if (!isSupervisedClassifier(o.method)) {
    m_panel->setTrainingState(
        false, tr("请选择监督分类方法（LDA / QDA / kNN）再训练"));
    return;
  }
  // 零标注首启：labels 为空（换样本已清）时给可操作提示，不让validate 的
  // 「行数不一致」误导用户以为数据坏了。
  if (m_workflow->trainingSet().labels.empty()) {
    m_panel->setTrainingState(
        false, tr("尚无标注样本——先用套索选区并赋予类名"));
    return;
  }
  const auto precondition = FaciesTrainingService::validateTrainingSet(
      *samples, m_workflow->trainingSet(), o);
  if (precondition.ok)
    // 放行也带 tooltip：失衡/小类 warnings 摘要（按钮可用，提示不阻断）。
    m_panel->setTrainingState(
        true,
        precondition.warnings.isEmpty()
            ? QString()
            : tr("可以训练（注意：%1）")
                  .arg(precondition.warnings.join(tr("；"))));
  else
    m_panel->setTrainingState(false, precondition.error);
}
void CrossplotController::load(const QStringList &ids) {
  QVector<SourceSpec> specs;
  for (const auto &id : ids) {
    auto it =
        std::find_if(m_sources.begin(), m_sources.end(),
                     [&](const SourceSpec &s) { return s.choice.id == id; });
    if (it != m_sources.end())
      specs << *it;
  }
  if (specs.size() < 2) {
    m_panel->setMessage(
        tr("请选择至少两个通道；井曲线来自同一口井，SATR 配时间层位。"));
    return;
  }
  if (m_loadTask)
    m_loadTask->requestCancel();
  m_workflow->clear();
  m_map->clear();
  m_selection = {};     // 旧样本的选区行号全部作废
  m_trainedMethod = -1; // workflow->clear 不清训练集，控制器显式记陈旧
  m_panel->setModelTrained(false);
  const auto generation = ++m_generation;
  auto result = std::make_shared<SampleResult>();
  m_panel->setClassified(false);
  m_panel->setDimensions({});
  m_panel->setFrame({});
  m_panel->setSelection({}, {});
  // 面板展示重置之后才刷训练态：setDimensions 会清摘要区，refreshTrainingState
  // 若先跑，「未标注」摘要会被随后的 setDimensions 抹掉（轮 3 Medium-1 同款
  // 顺序问题，起始段一并修）。
  refreshTrainingState(); // 样本已空：训练按钮禁用 + 摘要回落「未标注」
  m_panel->setBusy(true);
  auto *task = m_context->taskSvc()->start(
      tr("交会样本抽取"), [specs, result](PaleoTask *t) {
        cluster::Control ctl{
            [t] { return t->cancelRequested(); },
            [t](double p) { t->reportBytes(qint64(p * 1000), 1000); }};
        *result = CrossplotSources::load(specs, ctl);
        return result->cancelled ? QString() : result->error;
      });
  m_loadTask = task;
  connect(task, &PaleoTask::changed, this, [this, task, generation] {
    if (generation == m_generation)
      m_panel->setProgress(task->percent());
  });
  connect(task, &PaleoTask::finished, this, [this, task, result, generation] {
    if (generation != m_generation)
      return;
    m_loadTask = nullptr;
    m_panel->setBusy(false);
    if (!result->ok || task->state() != PaleoTask::State::Succeeded) {
      m_panel->setMessage(
          task->state() == PaleoTask::State::Cancelled
              ? tr("抽样已取消")
              : (result->error.isEmpty() ? task->errorText() : result->error));
      return;
    }
    auto samples = std::make_shared<SampleSet>(std::move(result->samples));
    // 先推面板维度、后落 workflow 样本：setSamples → clearTraining →
    // trainingChanged → refreshTrainingState 下发「未标注」摘要，若被随后
    // 的 setDimensions（清摘要区）盖掉就丢了（轮 3 Medium-1）。轮 1
    // Medium-2 的根因修（setSamples 内部先落样本再 clearTraining）不受
    // 对调影响——回调里 samples 已就绪。
    m_panel->setDimensions(samples->names);
    m_workflow->setSamples(samples);
    project(m_panel->axes());
    m_panel->setMessage(
        tr("有效样本 %1，联合缺失剔除 %2；类别是未解释的簇编号。")
            .arg(samples->rows())
            .arg(samples->rejected));
  });
}
void CrossplotController::project(const Axes &a) {
  const auto samples = m_workflow->samples();
  if (!samples)
    return;
  m_frame = CrossplotSamples::project(*samples, a,
                                      m_workflow->classification().labels);
  m_panel->setFrame(m_frame);
  m_panel->setSelection({}, samples->names);
  m_selection = {}; // 换轴即重投影，旧选区高亮与行号一并作废
  m_map->clear();
}
void CrossplotController::select(const QVector<QPointF> &vertices) {
  const auto samples = m_workflow->samples();
  if (!samples)
    return;
  const auto selection = CrossplotSamples::select(*samples, m_frame, vertices);
  m_selection = selection; // assignLabelRequested 的行号来源
  m_panel->setSelection(selection, samples->names);
  m_context->selection()->setSelection(selection.wellIds,
                                       QStringLiteral("crossplot"));
  QString error;
  if (!m_map->highlight(*samples, selection.indices, &error) &&
      !error.isEmpty())
    m_panel->setMessage(error);
  if (!samples->sourceLayerIds.isEmpty())
    if (auto *tree = paleo::docking::ShellWidgetRegistry::findIn<QgsLayerTreeView>(
            qobject_cast<QWidget *>(parent()), QStringLiteral("layerTreeView")))
      tree->setCurrentLayer(
          m_context->layerSvc()->instantiate(samples->sourceLayerIds.first()));
}
void CrossplotController::locate(QPointF point) {
  const auto samples = m_workflow->samples();
  if (!samples)
    return;
  const int index = CrossplotSamples::nearest(m_frame, point, .02);
  if (index < 0)
    return;
  QString error;
  if (!m_map->locate(*samples, index, &error)) {
    m_panel->setMessage(error);
    return;
  }
  const auto &loc = samples->locations[index];
  if (!loc.wellId.isEmpty())
    m_context->selection()->setSelection({loc.wellId},
                                         QStringLiteral("crossplot"));
  m_panel->setMessage(
      loc.wellId.isEmpty()
          ? tr("已定位像元 %1").arg(loc.pixel)
          : tr("已定位 %1，深度 %2").arg(loc.wellId).arg(loc.depth));
}
} // namespace paleo::crossplot

// 层：视图
// paleomainwindow_attach_constraint — 约束与单因素页接线（W4 拆分段）
#include "paleomainwindow.h"
#include "paleomainwindow_impl.h"
#include "../services/previewdoc.h"
#include "../linkage/unitselectionbridge.h"
#include "../linkage/selectioncontext.h"

#include "../qgis/qgiscanvascontroller.h"
#include "../qgis/qgisprojectservice.h"
#include "../qgis/qgislayerservice.h"
#include "../qgis/qgislayerprofile.h"
#include "../qgis/qgisstyleservice.h"
#include "../qgis/layervocabulary.h"
#include "../metadata/layermanifest.h"
#include "../workflow/workflows.h"
#include "../workflow/constraintfactorjobs_internal.h" // #1101 结束时再读临时路径
#include "../workflow/constraintjobs.h" // #558：job 族完整定义（原内嵌 workflows.h）
#include "../workflow/mappingworkbench.h"
#include "pages/mappingworkbenchpage.h"
#include "../services/paleotaskservice.h"
#include "../catalog/catalog_ids.h"
#include "../catalog/realizationset.h"
#include "../workflow/realizationworkflow.h"
#include "realization/realizationpanel.h"
#include "pages/pagepanels.h"
#include "constraintdrawcontroller.h"
#include "typedconstraintdrawcontroller.h"
#include "edittools/editingtoolbar.h"

#include <qgsmapcanvas.h>
#include <qgsproject.h>
#include <qgsmaplayer.h>
#include <qgsvectorlayer.h>
#include <qgslayertree.h>
#include <qgslayertreelayer.h>
#include <qgsmessagelog.h>
#include <qgsadvanceddigitizingdockwidget.h>

#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include "paleofiledialog.h"
#include <QLabel>
#include <QSignalBlocker>
#include <QStatusBar>
#include <QTableWidget>
#include <QVariant>
#include <QUndoStack>
#include <functional>
#include <memory>
#include "paleonotify.h"

namespace {
struct AnalysisRun
{
  paleo::strat::AnalysisBinding bind;
  QVariantMap params;
};
AnalysisRun makeAnalysisRun(SelectionContext *selection, const QString &pageHorizon,
                            const QVariantMap &params)
{
  // pageHorizon 只喂界面编辑 legacy（constraints.<top>）；analysisKey 只认 UnitSelection。
  AnalysisRun r;
  r.bind = paleo::strat::bindAnalysis(selection, pageHorizon);
  r.params = r.bind.enrich(params);
  r.params.insert(QStringLiteral("constraintHorizon"), r.bind.constraintHorizon);
  return r;
}

void runConstraintPageIdw(ConstraintWorkflow *constraint,
                          ConstraintPage *constraintPage,
                          SelectionContext *selection,
                          QgisLayerService *layerSvc,
                          PaleoTask *factorTask,
                          const QString &pageHorizon)
{
  const auto fail = [constraintPage](const QString &msg) {
    constraintPage->showStatus(msg);
    QgsMessageLog::logMessage(msg, QStringLiteral("Paleo"), Qgis::MessageLevel::Warning);
  };
  if (constraint->factorBusy() || (factorTask && factorTask->running())) {
    fail(PaleoMainWindow::tr("已有单因素计算在进行"));
    return;
  }
  // 兼容 IDW 也只认 UnitSelection；pageHorizon/combo 不可驱动分析键。
  const auto bind = paleo::strat::bindAnalysis(selection, pageHorizon);
  if (!bind.hasUnit || bind.analysisKey.isEmpty())
  {
    fail(PaleoMainWindow::tr("分析须先在顶部层段选择器选择分析范围"));
    return;
  }
  const QString editHorizon =
      !bind.constraintHorizon.isEmpty() ? bind.constraintHorizon : bind.analysisKey;

  const ConstraintPage::LegacyIdwParameters idw = constraintPage->legacyIdwParameters();
  const QString field = idw.field;
  const double cellSize = idw.cellSize;

  QString pointsId;
  if (!layerSvc)
  {
    fail(PaleoMainWindow::tr("图层服务未就绪"));
    return;
  }
  QVector<LayerDeclaration> decls;
  QString readErr;
  if (!layerSvc->tryDeclared(&decls, &readErr))
  {
    fail(readErr.isEmpty() ? PaleoMainWindow::tr("无法读取图层清单") : readErr);
    return;
  }
  QString agnostic;
  for (const LayerDeclaration &d : decls)
  {
    if (d.type.compare(QStringLiteral("vector"), Qt::CaseInsensitive) != 0)
      continue;
    if (!d.layerId.startsWith(QStringLiteral("wells")))
      continue;
    if (d.horizon == editHorizon || d.horizon == bind.analysisKey)
    {
      pointsId = d.layerId;
      break;
    }
    if (agnostic.isEmpty() && d.horizon.isEmpty())
      agnostic = d.layerId;
  }
  if (pointsId.isEmpty())
    pointsId = agnostic;
  if (pointsId.isEmpty())
  {
    fail(PaleoMainWindow::tr("层位 %1 没有井点图层").arg(editHorizon));
    return;
  }

  QString err;
  // P3：向分析入口转发完整单元上下文（冻结的 UnitSelection + 分析键 + 约束
  // 界面键）——引擎据此做 DS 实体核验并统一派生成果/约束双键，不再只收键。
  QVariantMap idwParams = bind.enrich(QVariantMap());
  idwParams.insert(QStringLiteral("constraintHorizon"),
                   !bind.constraintHorizon.isEmpty() ? bind.constraintHorizon : bind.analysisKey);
  // 成果键用 analysisKey（稳定 IntervalId）；井点匹配可用父单元上界面。
  if (!constraint->runConstraintIDW(bind.analysisKey, pointsId, field, cellSize, &err, idwParams))
    fail(err.isEmpty() ? PaleoMainWindow::tr("约束插值失败") : err);
}

void wireConstraintUnitRefresh(ConstraintPage *constraintPage, SelectionContext *selection)
{
  if (!selection)
    return;
  constraintPage->setProperty("paleo.selection",
                              QVariant::fromValue(static_cast<QObject *>(selection)));
  // 层段与界限独立选择，按 activeUnitChanged 刷新分析状态。
  QObject::connect(selection, &SelectionContext::activeUnitChanged, constraintPage,
                   [constraintPage](const paleo::strat::UnitSelection &) {
                     constraintPage->refreshAnalysisUnit();
                   });
  QObject::connect(selection, &SelectionContext::analysisHorizonIdentitiesChanged, constraintPage, &ConstraintPage::refreshAnalysisUnit);
  constraintPage->refreshAnalysisUnit();
}

void reportCaptureFailed(ConstraintPage *page, const QString &err)
{
  if (page)
    page->showStatus(err);
  QgsMessageLog::logMessage(err, QStringLiteral("Paleo"), Qgis::MessageLevel::Warning);
}

void noteConstraintEditFailed(ConstraintPage *page, const QString &msg)
{
  QgsMessageLog::logMessage(msg, QStringLiteral("Paleo"), Qgis::MessageLevel::Warning);
  if (page)
    page->showStatus(msg);
}

void noteConstraintDeleteFailed(ConstraintPage *page, const QString &err)
{
  const QString msg = err.isEmpty() ? PaleoMainWindow::tr("删除约束失败") : err;
  noteConstraintEditFailed(page, msg);
  if (page)
    page->refreshConstraintList();
}

// 因素表勾选在发信号前已经改过。失败时拨回，并在页面状态说明原因。
void rejectFactorVisibility(ConstraintPage *page, const QString &layerId, bool visible,
                            const QString &detail)
{
  if (detail.isEmpty())
    return;
  const QString msg = PaleoMainWindow::tr("单因素%1失败：%2")
                          .arg(visible ? PaleoMainWindow::tr("上图") : PaleoMainWindow::tr("下图"), detail);
  QgsMessageLog::logMessage(msg, QStringLiteral("Paleo"), Qgis::MessageLevel::Warning);
  if (!page)
    return;
  if (auto *table = page->findChild<QTableWidget *>(QStringLiteral("factorTable")))
  {
    const QVariantMap generated = page->property("paleo.page.factorgen").toMap();
    const QSignalBlocker block(table);
    for (int r = 0; r < table->rowCount(); ++r)
    {
      QTableWidgetItem *item = table->item(r, 0);
      if (!item)
        continue;
      if (generated.value(item->data(Qt::UserRole).toString()).toString() != layerId)
        continue;
      item->setCheckState(visible ? Qt::Unchecked : Qt::Checked);
      break;
    }
  }
  page->showStatus(msg);
}

} // namespace


// ---------------------------------------------------------------------------
// 约束页接线：绘制捕获 + IDW 插值（W4 拆分段）
// ---------------------------------------------------------------------------
void PaleoMainWindow::attachConstraintDrawController(ConstraintPage *constraintPage,
                                                    ConstraintWorkflow *constraint)
{
  if (!m_impl->m_canvasCtl)
    return;
  auto *drawCtl = new ConstraintDrawController(m_impl->m_canvasCtl, constraint, this);
  connect(constraintPage, &ConstraintPage::drawConstraintRequested, drawCtl,
          [drawCtl](const QString &horizon, const QString &shape, int faciesCode) {
            drawCtl->startCapture(horizon, shape, faciesCode);
          });
  connect(drawCtl, &ConstraintDrawController::captureFailed, this,
          [constraintPage](const QString &err) { reportCaptureFailed(constraintPage, err); });
  connect(drawCtl, &ConstraintDrawController::captureFinished, this,
          [this](const QString &horizon, const QString &) { showDrawnConstraintLines(horizon); });
}

void PaleoMainWindow::showDrawnConstraintLines(const QString &horizon)
{
  if (horizon.isEmpty() || !m_impl->m_layerSvc)
    return;
  const QString layerId = QStringLiteral("constraints.%1").arg(horizon);
  if (!revealDeclaredLayer(layerId, false))
    return;
  if (m_impl->m_workbench)
    m_impl->m_workbench->styleLayer(layerId);
  else if (auto *vector = qobject_cast<QgsVectorLayer *>(m_impl->m_layerSvc->layer(layerId)))
    QgisStyleService::applyConstraintLayerStyle(vector);
  const QString lineViewId =
      QStringLiteral("%1%2.line").arg(PaleoLayerVocabulary::kConstraintGeometryViewPrefix, horizon);
  if (!m_impl->m_layerSvc->declaration(lineViewId).layerId.isEmpty())
    revealDeclaredLayer(lineViewId, false);
  if (auto *vector = qobject_cast<QgsVectorLayer *>(m_impl->m_layerSvc->layer(layerId)))
    vector->triggerRepaint();
  if (m_impl->m_canvasCtl)
  {
    if (QgsMapCanvas *canvas = m_impl->m_canvasCtl->canvas())
    {
      if (QgsMapLayer *layer = m_impl->m_layerSvc->layer(layerId))
        canvas->setCurrentLayer(layer);
      canvas->refresh();
    }
  }
  if (m_impl->m_profileSvc)
    m_impl->m_profileSvc->captureCurrentAsTheme(QgisLayerProfileService::pageThemeName(currentPage()));
}

void PaleoMainWindow::attachConstraintMapSelection(ConstraintPage *constraintPage)
{
  connect(constraintPage, &ConstraintPage::constraintSelectionChanged, this,
          [this](const QString &horizon, const QStringList &ids) {
    if (!m_impl->m_layerSvc)
      return;
    auto *layer = qobject_cast<QgsVectorLayer *>(m_impl->m_layerSvc->instantiate(QStringLiteral("constraints.%1").arg(horizon)));
    if (!layer)
      return;
    QgsFeatureIds selection;
    QgsFeature feature;
    auto features = layer->getFeatures();
    while (features.nextFeature(feature))
      if (ids.contains(feature.attribute(QStringLiteral("id")).toString()))
        selection.insert(feature.id());
    layer->selectByIds(selection);
  });
  connect(constraintPage, &ConstraintPage::constraintLocateRequested, this,
          [this](const QString &horizon, const QString &id) {
    if (!m_impl->m_layerSvc || !m_impl->m_canvasCtl || !m_impl->m_canvasCtl->canvas())
      return;
    auto *layer = qobject_cast<QgsVectorLayer *>(m_impl->m_layerSvc->instantiate(QStringLiteral("constraints.%1").arg(horizon)));
    if (!layer)
      return;
    QgsFeatureIds selection;
    QgsFeature feature;
    auto features = layer->getFeatures();
    while (features.nextFeature(feature))
      if (feature.attribute(QStringLiteral("id")).toString() == id)
        selection.insert(feature.id());
    if (selection.isEmpty())
      return;
    layer->selectByIds(selection);
    m_impl->m_canvasCtl->canvas()->zoomToSelected(layer);
    m_impl->m_canvasCtl->canvas()->refresh();
  });
}

void PaleoMainWindow::setRealizationWorkflow(RealizationWorkflow *workflow)
{
  // #973 批4：workflow 归组装根，壳接线只在本 setter 打一次。重复注入先摘
  // 旧实例发往本窗的全部接线再重接（防御双连；生产/测试装配只调一次）。
  if (m_impl->m_realizationWf == workflow)
    return;
  if (m_impl->m_realizationWf)
    m_impl->m_realizationWf->disconnect(this);
  m_impl->m_realizationWf = workflow;
  if (!m_impl->m_realizationWf)
    return;

  // 注入发生在 projectOpened 之后时立即按当前工程补绑；attachConstraintPage
  // 内的 projectOpened 接线仍负责后续换工程重绑。taskSvc 由组装根注入。
  DataCatalog *cat = m_impl->m_previewDoc ? m_impl->m_previewDoc->catalog() : nullptr;
  const QString projectDir =
      m_impl->m_projectSvc ? QFileInfo(m_impl->m_projectSvc->projectPath()).absolutePath() : QString();
  m_impl->m_realizationWf->bind(cat, projectDir, m_impl->m_layerSvc);

  connect(m_impl->m_realizationWf, &RealizationWorkflow::busyChanged, this,
          [this](bool busy) {
            if (auto *rsPanel = findChild<RealizationPanel *>(QStringLiteral("realizationPanel")))
              rsPanel->setBusy(busy);
          });
  // 异步 commit 失败（staging/复制/登记）经 errorOccurred 上状态栏，不静默吞掉。
  connect(m_impl->m_realizationWf, &RealizationWorkflow::errorOccurred, this,
          [this](const QString &text) { paleo::ui::PaleoNotify::statusHint(this, text, 8000); });
  // 派生/差值成功 → 直接上图反馈（统计亮均值面，图签口径词同源）。
  connect(m_impl->m_realizationWf, &RealizationWorkflow::realizationStatsDerived, this,
          [this](const QString &setId, const QStringList &tokens) {
            if (tokens.contains(paleo::realization::kStatMean))
              showRealizationStat(setId, paleo::realization::kStatMean);
          });
  connect(m_impl->m_realizationWf, &RealizationWorkflow::realizationDiffReady, this,
          [this](const QString &, const QString &, const QString &layerId) {
            showRealizationLayer(
                layerId,
                paleo::realization::statisticDisplayLabel(
                    paleo::realization::kStatMeanDiff),
                QString());
          });
}

void PaleoMainWindow::attachConstraintPage(ConstraintPage *constraintPage,
                                           ConstraintWorkflow *constraint)
{
  if (constraint && constraintPage)
  {
    // 分析就绪读 UnitSelection；页内 horizonCombo 仅 legacy，不可驱动分析。
    wireConstraintUnitRefresh(constraintPage, m_impl->m_selection);
    connect(constraint, &ConstraintWorkflow::wellAttributeTableRequested, this, &PaleoMainWindow::showAttributeTable);
    connect(constraintPage, &ConstraintPage::maintainWellFactorsRequested, this,
            [this, constraint, constraintPage](const QString &horizon) {
              QString error;
              if (!constraint->maintainWellFactors(horizon, &error))
                paleo::ui::PaleoNotify::statusHint(this, error);
            });
    // 约束页端到端: 绘制请求 → 画布上的捕获工具 → workflow 提交 (§42).
    attachConstraintDrawController(constraintPage, constraint);
    connect(constraintPage, &ConstraintPage::runIdwRequested, this,
            [this, constraint, constraintPage](const QString &pageHorizon) {
              runConstraintPageIdw(constraint, constraintPage, m_impl->m_selection, m_impl->m_layerSvc,
                                   m_impl->m_factorTask, pageHorizon);
            });

    // ---- m2(B): 单因素图页（deliverable 2）接线——三入口的类型化捕获。----
    // 状态列刷新：页面监听 layerDeclared/factorGenerated（含重开工程重读）。
    if (m_impl->m_layerSvc)
      constraintPage->bindLayerService(m_impl->m_layerSvc);
    connect(constraintPage, &ConstraintPage::taskCenterRequested, this,
            &PaleoMainWindow::openTaskCenter);
    connect(constraintPage, &ConstraintPage::constraintImportRequested, this,
            [this, constraintPage](const QString &horizon, const QString &role) {
              if (!m_impl->m_workbench) {
                paleo::ui::PaleoNotify::statusHint(this, tr("约束导入服务未就绪"));
                return;
              }
              const auto path = PaleoFileDialog::getOpenFileName(
                  this, role == QLatin1String("barrier") ? tr("导入间隔线") : tr("导入方向线"), {},
                  tr("矢量文件 (*.gpkg *.geojson *.json *.shp)"));
              if (path.isEmpty())
                return;
              QString error;
              if (!m_impl->m_workbench->startConstraintImport(horizon, path, role, &error))
                paleo::ui::PaleoNotify::statusHint(this, error, 15000);
              constraintPage->refreshConstraintList();
              constraintPage->refreshFactorResults();
            });
    connect(constraintPage, &ConstraintPage::factorResultRequested, this,
            [this](const QString &versionId, const QString &action) {
              if (!m_impl->m_workbench)
                return;
              if (action == QLatin1String("graph")) {
                const auto version = m_impl->m_workbench->versionForLayer(QStringLiteral("product.") + versionId);
                if (version.id.isEmpty())
                  paleo::ui::PaleoNotify::statusHint(this, tr("找不到该成果的版本，无法追溯数据来源"), 8000);
                else openDataGraph(version.assetId, version.id);
                return;
              }
              QString error;
              const auto id = m_impl->m_workbench->layerForVersion(versionId, &error);
              if (id.isEmpty()) {
                paleo::ui::PaleoNotify::statusHint(this, error, 15000);
                return;
              }
              const auto declaration = m_impl->m_workbench->declaration(id);
              if (action == QLatin1String("compose")) {
                showPage(QStringLiteral("compose"));
                for (auto *page : findChildren<MappingWorkbenchPage *>())
                  if (page->mode() == QLatin1String("compose")) {
                    page->setHorizon(declaration.horizon);
                    page->refresh();
                    page->selectEvidenceSource(id);
                    page->showMessage(tr("已将此版本设为编图证据来源。请选择目标编辑图件及要素，填写说明后添加证据。"));
                  }
              } else {
                for (auto *page : findChildren<MappingWorkbenchPage *>()) {
                  if (page->mode() == QLatin1String("constraint")) {
                    page->setHorizon(declaration.horizon);
                    page->refresh();
                    page->selectLayer(id);
                    page->requestCommand(QStringLiteral("show"),
                                         {{"layer", id}, {"horizon", declaration.horizon}});
                    break;
                  }
                }
              }
            });
    connect(constraintPage, &ConstraintPage::extractWellFactorsRequested, this,
            [this, constraint, constraintPage](const QString &factorId, const QString &horizon,
                                         const QVariantMap &params) {
              QString error;
              const auto run = makeAnalysisRun(m_impl->m_selection, horizon, params);
              if (!run.bind.hasUnit || run.bind.analysisKey.isEmpty())
              {
                constraintPage->showStatus(tr("分析须先在顶部层段选择器选择分析范围"));
                return;
              }
              if (!constraint->startWellFactorExtraction(run.bind.constraintHorizon, factorId, run.params, &error))
                constraintPage->showStatus(error);
            });
    connect(constraint, &ConstraintWorkflow::factorJobStateChanged,
            constraintPage, &ConstraintPage::setRunBusy);
    connect(constraint, &ConstraintWorkflow::factorJobProgress, constraintPage,
            [constraintPage](int percent, const QString &stage) {
              constraintPage->noteRunStage(stage == "hash"      ? tr("校验成果")
                                           : stage == "publish" ? tr("保存成果")
                                           : stage == "parse" ? tr("读取资料")
                                                                : tr("计算"),
                                           percent);
            });
    connect(constraint, &ConstraintWorkflow::factorJobFailed, constraintPage,
            [constraintPage](const QString &error) {
              constraintPage->setProperty("paleo.page.runoutcome", error);
              constraintPage->showStatus(error);
            });
    connect(constraint, &ConstraintWorkflow::factorJobCancelled, constraintPage, [constraintPage] {
      const auto message = tr("任务已取消或输入已变更；已保存的成果仍可引用。");
      constraintPage->setProperty("paleo.page.runoutcome", message);
      constraintPage->showStatus(message);
    });
    connect(
        constraintPage, &ConstraintPage::generateFactorRequested, this,
        [this, constraint, constraintPage](const QString &factorId,
                                           const QString &horizon,
                                           const QVariantMap &params) {
          QString error;
          const auto run = makeAnalysisRun(m_impl->m_selection, horizon, params);
          if (!run.bind.hasUnit || run.bind.analysisKey.isEmpty())
          {
            constraintPage->showStatus(tr("分析须先在顶部层段选择器选择分析范围"));
            return;
          }
          bool ready = !(m_impl->m_factorTask && m_impl->m_factorTask->running()) && !constraint->factorBusy()
                       && constraint->saveConstraintEdits(run.bind.constraintHorizon, &error);
          // Freeze editable constraints as a managed input version before any surface calculation.
          if (ready && m_impl->m_workbench && !constraint->loadConstraints(run.bind.constraintHorizon).isEmpty())
            ready = !m_impl->m_workbench->snapshotConstraints(run.bind.constraintHorizon, {}, &error).isEmpty();
          if (!ready || !constraint->generateFactor(run.bind.analysisKey, factorId, run.params, &error)) {
            constraintPage->showStatus(error.isEmpty()
                                  ? tr("已有单因素任务，请在任务中心查看进度")
                                  : error);
          }
        });
    connect(constraintPage, &ConstraintPage::runCancelRequested, this,
            [this, constraint] {
              constraint->cancelFactorTask();
              if (m_impl->m_factorTask && m_impl->m_factorTask->running())
                m_impl->m_factorTask->requestCancel();
            });
    // 等值线（§12 GIS LineString）：horizon 从 factor layerId 前缀取（"factor.<h>.<fid>"）。
    connect(constraint, &ConstraintWorkflow::contoursGenerated, this,
            [this](const QString &, const QString &, const QString &layerId) {
              revealDeclaredLayer(layerId, true);
            });
    connect(constraint, &ConstraintWorkflow::cartographicWorkGenerated, this,
            [this](const QString &, const QString &, const QString &layerId) {
              revealDeclaredLayer(layerId, true);
            });
    connect(constraint, &ConstraintWorkflow::interpretiveContoursGenerated, this,
            [this](const QString &, const QString &, const QString &layerId) {
              revealDeclaredLayer(layerId, true);
            });
    // 等值线 / 解释性等值线：GDAL 提线和制图核在任务线程，图层打开与登记留在界面线程。
    // #481 P3-6：解释性/分析等值线两个 handler 的任务化三段式骨架原本逐字
    // 重复（~85 行×2，dropTemp 守卫口径曾各自漂移）——提取共享 runner：
    // 可变项（任务名/失败文案/首阶段进度/compute/publish/清理路径）经参数
    // 注入；忙检与 prepare 参数各异，留在各 handler。状态机、守卫与清理
    // 顺序原样搬移（行为守恒）。
    const auto runContourTaskJob =
        [this, constraint, constraintPage](
            const QString &title, const QString &failText,
            const QString &stageText, int stagePercent,
            const std::function<QStringList()> &tempPaths,
            const std::function<QString(PaleoTask *)> &compute,
            const std::function<bool(QString *)> &publish,
            const std::function<void(const QString &)> &fail) {
          constraintPage->setRunBusy(true);
          constraintPage->noteRunStage(stageText, stagePercent);
          PaleoTask *task = m_impl->m_taskSvc->start(title, compute, QString(),
                                             PaleoTask::Priority::High, true);
          m_impl->m_factorTask = task;
          connect(task, &PaleoTask::finished, this,
                  [this, constraintPage, failText, tempPaths, publish, fail, task] {
                    const auto clearTask = [this, task] {
                      if (m_impl->m_factorTask == task)
                        m_impl->m_factorTask.clear();
                    };
                    // #1101：结束时再读作业路径。prepare 尚未赋值，按值捕获会漏删。
                    // 删除仍只认 paleo-sf- 目录名前缀。
                    const auto dropTemps = [tempPaths] {
                      for (const QString &p : tempPaths ? tempPaths() : QStringList())
                        PaleoWorkflowDiscardFactorTempTree(p);
                    };
                    if (!constraintPage)
                    {
                      dropTemps();
                      clearTask();
                      return;
                    }
                    if (task->state() == PaleoTask::State::Cancelled ||
                        task->state() != PaleoTask::State::Succeeded)
                    {
                      dropTemps();
                      constraintPage->setRunBusy(false);
                      if (task->state() == PaleoTask::State::Cancelled)
                      {
                        constraintPage->showStatus(tr("已取消"));
                      }
                      else
                        fail(task->errorText().isEmpty() ? failText : task->errorText());
                      clearTask();
                      return;
                    }
                    constraintPage->noteRunStage(tr("正在保存"), 95);
                    QString pubErr;
                    const bool published = publish(&pubErr);
                    constraintPage->setRunBusy(false);
                    if (!published)
                    {
                      dropTemps();
                      fail(pubErr.isEmpty() ? failText : pubErr);
                    }
                    else
                      constraintPage->noteRunStage(tr("正在保存"), 100);
                    clearTask();
                  });
        };
    connect(constraintPage, &ConstraintPage::interpretiveContourRequested, this,
            [this, constraint, constraintPage,
             runContourTaskJob](const QString &factorLayerId, const QVector<double> &levels) {
              const QString horizon = factorLayerId.startsWith(QStringLiteral("factor."))
                  ? factorLayerId.mid(QStringLiteral("factor.").size()).section(QLatin1Char('.'), 0, 0) : QString();
              const QString constraintHorizon = paleo::strat::bindAnalysis(m_impl->m_selection, horizon).constraintHorizon;
              const auto fail = [constraintPage](const QString &msg) {
                constraintPage->showStatus(msg);
                constraintPage->setFactorContourHint(msg);
                QgsMessageLog::logMessage(msg, QStringLiteral("Paleo"), Qgis::MessageLevel::Warning);
              };
              if (!m_impl->m_taskSvc)
              {
                constraintPage->setRunBusy(true);
                QString err;
                const bool ok =
                    constraint->generateInterpretiveContours(horizon, factorLayerId, levels, &err, true,
                                                             constraintHorizon);
                constraintPage->setRunBusy(false);
                if (!ok)
                  fail(err.isEmpty() ? tr("解释性等值线生成失败") : err);
                return;
              }
              if (constraint->factorBusy() ||
                  (m_impl->m_factorTask && m_impl->m_factorTask->running())) {
                fail(tr("已有单因素计算在进行"));
                return;
              }
              auto job = std::make_shared<ConstraintWorkflow::InterpretiveContourJob>();
              QString prepErr;
              if (!constraint->prepareInterpretiveContourJob(horizon, factorLayerId, levels, true, job.get(),
                                                             &prepErr, constraintHorizon))
              {
                fail(prepErr.isEmpty() ? tr("解释性等值线生成失败") : prepErr);
                return;
              }
              runContourTaskJob(
                  tr("解释性等值线 %1").arg(horizon),
                  tr("解释性等值线生成失败"),
                  tr("正在准备"), 5,
                  [job] { return factorTempPathsAtCleanup(job->workPath, job->contourPath); },
                  [job](PaleoTask *running) -> QString {
                    const bool ok =
                        ConstraintWorkflow::computeInterpretiveContourJob(
                            job.get(),
                            [running] { return running->cancelRequested(); });
                    if (running->cancelRequested())
                      return QStringLiteral("已取消");
                    if (!ok)
                      return job->error.isEmpty() ? QObject::tr("解释性等值线生成失败") : job->error;
                    return QString();
                  },
                  [constraint, job](QString *err) {
                    return constraint->publishInterpretiveContourJob(*job, err);
                  },
                  fail);
            });
    connect(constraintPage, &ConstraintPage::contourRequested, this,
            [this, constraint, constraintPage,
             runContourTaskJob](const QString &factorLayerId, double interval,
                               const QString &contourMethod) {
              const QString horizon = factorLayerId.startsWith(QStringLiteral("factor."))
                                         ? factorLayerId.mid(QStringLiteral("factor.").size())
                                              .section(QLatin1Char('.'), 0, 0)
                                         : QString();
              const auto fail = [constraintPage](const QString &msg) {
                constraintPage->showStatus(msg);
                constraintPage->setFactorContourHint(msg);
                QgsMessageLog::logMessage(msg, QStringLiteral("Paleo"), Qgis::MessageLevel::Warning);
              };
              if (!m_impl->m_taskSvc)
              {
                constraintPage->setRunBusy(true);
                QString err;
                const bool ok = constraint->generateContours(horizon, factorLayerId, interval, &err,
                                                             contourMethod);
                constraintPage->setRunBusy(false);
                if (!ok)
                  fail(err.isEmpty() ? tr("等值线生成失败") : err);
                return;
              }
              if (constraint->factorBusy() ||
                  (m_impl->m_factorTask && m_impl->m_factorTask->running())) {
                fail(tr("已有单因素计算在进行"));
                return;
              }
              auto job = std::make_shared<ConstraintWorkflow::AnalysisContourJob>();
              QString prepErr;
              if (!constraint->prepareAnalysisContourJob(horizon, factorLayerId, interval, {}, false,
                                                         job.get(), &prepErr, contourMethod))
              {
                fail(prepErr.isEmpty() ? tr("等值线生成失败") : prepErr);
                return;
              }
              runContourTaskJob(
                  tr("等值线 %1").arg(horizon),
                  tr("等值线生成失败"),
                  tr("正在生成等值线"), 10,
                  [job] { return factorTempPathsAtCleanup(job->outputPath); },
                  [job](PaleoTask *running) -> QString {
                    const bool ok =
                        ConstraintWorkflow::computeAnalysisContourJob(
                            job.get(),
                            [running] { return running->cancelRequested(); });
                    if (running->cancelRequested())
                      return QStringLiteral("已取消");
                    if (!ok)
                      return job->error.isEmpty() ? QObject::tr("等值线生成失败") : job->error;
                    return QString();
                  },
                  [constraint, job](QString *err) {
                    return constraint->publishAnalysisContourJob(*job, err);
                  },
                  fail);
            });
    // 互斥上图：visible=true → instantiate + 图层树勾选该层，04_SingleFactor 组
    // 其它已实例化层取消勾选；false 只取消该层（业务上同时只看一张单因素图）。
    connect(constraintPage, &ConstraintPage::factorVisibilityRequested, this,
            [this, constraintPage](const QString &layerId, bool visible) {
              if (!m_impl->m_layerSvc || layerId.isEmpty())
                return rejectFactorVisibility(constraintPage, layerId, visible,
                                              layerId.isEmpty() ? tr("未指定图层") : tr("图层服务未就绪"));
              QgsProject *proj = m_impl->m_projectSvc ? m_impl->m_projectSvc->project() : nullptr;
              QgsLayerTree *treeRoot = proj ? proj->layerTreeRoot() : nullptr;
              if (!treeRoot)
                return rejectFactorVisibility(constraintPage, layerId, visible, tr("工程图层树不可用"));
              const auto setNodeChecked = [this, treeRoot](const QString &id, bool checked) {
                QgsMapLayer *layer = m_impl->m_layerSvc->layer(id); // 只拨已实例化层
                if (!layer)
                  return;
                if (QgsLayerTreeLayer *node = treeRoot->findLayer(layer->id()))
                  node->setItemVisibilityChecked(checked);
              };
              if (visible)
              {
                QString err;
                QgsMapLayer *layer = m_impl->m_layerSvc->instantiate(layerId, &err);
                if (!layer)
                {
                  rejectFactorVisibility(constraintPage, layerId, true, err.isEmpty() ? layerId : err);
                  return;
                }
                // 组内互斥：04_SingleFactor（含 Contours 子组，按前缀）先全下。
                QVector<LayerDeclaration> decls;
                if (m_impl->m_layerSvc->tryDeclared(&decls))
                {
                  for (const LayerDeclaration &d : decls)
                  {
                    if (d.layerId == layerId)
                      continue;
                    if (d.group == QLatin1String("04_SingleFactor") ||
                        d.group.startsWith(QLatin1String("04_SingleFactor/")))
                      setNodeChecked(d.layerId, false);
                  }
                }
                // 显示走 parent-recursive：互斥下勾把组三态拨成部分/全关后，
                // 普通勾选子层不恢复祖先组——图「上了」却看不见（V3/V8 同款）。
                if (QgsLayerTreeLayer *node = treeRoot->findLayer(layer->id()))
                  node->setItemVisibilityCheckedParentRecursive(true);
              }
              else
              {
                setNodeChecked(layerId, false);
              }
              // 回写页主题：切页/换层位会按 page:* 主题回放树态；程序化拨
              // 勾选后不回写，用户切走再回来即被旧主题静默回滚（预测页
              // 显示结果同款场景已回写——此处对齐，消除不对称）。
              if (m_impl->m_profileSvc)
                m_impl->m_profileSvc->captureCurrentAsTheme(
                    QgisLayerProfileService::pageThemeName(currentPage()));
            });
    // 类型化约束线五入口（五种 Semantic 各一按钮）：类型化捕获工具
    //（type 列落地质类型词表）。CAD dock 复用编辑条那只（方向23 收敛四处懒建）。
    if (m_impl->m_canvasCtl)
    {
      auto *typedCtl = new TypedConstraintDrawController(m_impl->m_canvasCtl, constraint, this);
      if (auto *dock = findChild<QgsAdvancedDigitizingDockWidget *>(
               QStringLiteral("paleo-editing-cad-dock")))
        typedCtl->shareCadDock(dock);
      connect(constraintPage, &ConstraintPage::drawTypedConstraintRequested, typedCtl,
              [typedCtl, constraintPage](const QString &horizon, const QString &shape,
                         const QString &constraintType, int faciesCode) {
                typedCtl->startCapture(horizon, shape, constraintType, faciesCode, constraintPage->newConstraintLineParams(constraintType));
              });
      connect(typedCtl, &TypedConstraintDrawController::captureFailed, this,
              [constraintPage](const QString &err) {
                reportCaptureFailed(constraintPage, err);
              });
      connect(typedCtl, &TypedConstraintDrawController::captureFinished, this,
              [this](const QString &horizon, const QString &, const QString &) {
                showDrawnConstraintLines(horizon);
              });
    }
    attachConstraintMapSelection(constraintPage);
    const auto beginConstraintEdit = [this, constraintPage](const QString &horizon) -> QgsVectorLayer * {
      if (!m_impl->m_layerSvc)
        return nullptr;
      auto *layer = qobject_cast<QgsVectorLayer *>(m_impl->m_layerSvc->instantiate(QStringLiteral("constraints.%1").arg(horizon)));
      auto *toolbar = findChild<PaleoEditingToolbar *>(QStringLiteral("editingToolbar"));
      if (!layer || !toolbar)
        return nullptr;
      toolbar->refreshFromProject();
      toolbar->setCurrentLayer(layer);
      if (toolbar->currentLayer() != layer || !toolbar->startEditing())
        return nullptr;
      connect(layer->undoStack(), &QUndoStack::indexChanged, constraintPage,
              &ConstraintPage::refreshConstraintList, Qt::UniqueConnection);
      connect(toolbar, &PaleoEditingToolbar::editingStopped, constraintPage,
              &ConstraintPage::refreshConstraintList, Qt::UniqueConnection);
      return layer;
    };
    // 修改已有约束时由编辑工具栏接管原生撤销会话，拒绝时带回原因。
    constraint->setDrawSessionStarter(
        [self = QPointer<QObject>(this), page = QPointer<ConstraintPage>(constraintPage), beginConstraintEdit, this](
            const QString &horizon, QString *error) {
          if (!self || !page)
            return false;
          QString refused;
          QMetaObject::Connection refusal;
          if (auto *toolbar = findChild<PaleoEditingToolbar *>(QStringLiteral("editingToolbar")))
            refusal = connect(toolbar, &PaleoEditingToolbar::editRefused, self,
                              [&refused](const QString &reason) { refused = reason; });
          const bool ok = beginConstraintEdit(horizon) != nullptr;
          disconnect(refusal);
          if (!ok && error)
            *error = refused.isEmpty() ? tr("编辑工具栏未能开启约束编辑会话") : refused;
          return ok;
        });
    connect(constraintPage, &ConstraintPage::constraintParametersRequested, this,
            [constraint, constraintPage, beginConstraintEdit](const QString &horizon, const QStringList &ids, const QVariantMap &patch) {
      QString error;
      const bool ok = beginConstraintEdit(horizon) && constraint->updateConstraintLines(ids, patch, &error);
      if (!ok)
        constraintPage->showStatus(error.isEmpty() ? tr("约束编辑不可用，请检查编辑会话与资产状态") : error);
    });
    // ---- 方向23：已绘约束线编辑面 ----
    // 删除：store 落盘删除 + 已实例化的 constraints.<horizon> 图层重载。
    connect(constraintPage, &ConstraintPage::constraintDeleteRequested, this,
            [this, constraint, constraintPage, beginConstraintEdit](const QString &horizon, const QString &id) {
              if (!beginConstraintEdit(horizon))
              {
                constraintPage->showStatus(tr("约束编辑不可用，请检查编辑会话与资产状态"));
                return;
              }
              QString err;
              if (!constraint->removeConstraint(id, &err))
              {
                // 失败不删条目；说明原因并重读，避免看起来像按钮没反应。
                noteConstraintDeleteFailed(constraintPage, err);
                return;
              }
              if (m_impl->m_layerSvc)
              {
                const QString layerId = QStringLiteral("constraints.%1").arg(horizon);
                if (auto *layer = m_impl->m_layerSvc->instantiate(layerId))
                {
                  if (auto *vl = qobject_cast<QgsVectorLayer *>(layer))
                  {
                    if (!vl->isEditable())
                      vl->reload();
                    vl->triggerRepaint();
                  }
                }
              }
              constraintPage->refreshConstraintList();
            });
    // 语义切换：走 updateConstraintLine 同一持久化通道（type 列 + params_json）。
    connect(constraintPage, &ConstraintPage::constraintSemanticChangeRequested, this,
            [this, constraint, constraintPage, beginConstraintEdit](const QString &horizon, const QString &id, const QString &semantic) {
              if (!beginConstraintEdit(horizon))
              {
                constraintPage->showStatus(tr("约束编辑不可用，请检查编辑会话与资产状态"));
                return;
              }
              QString err;
              // 成功由 constraintLineUpdated 重读列表；这里只补失败说明。
              if (!constraint->switchConstraintSemantic(id, semantic, &err))
                noteConstraintEditFailed(constraintPage,
                    err.isEmpty() ? tr("切换约束语义失败") : err);
            });
    // 顶点编辑：约束表是可写 GPKG（非派生只读），直接进编辑会话 + 顶点工具，
    // 撤销/重做走编辑条的原生 undo 栈；提交后约束页重读列表。
    connect(constraintPage, &ConstraintPage::editConstraintVerticesRequested, this,
            [this, beginConstraintEdit, constraintPage](const QString &horizon) {
      auto *layer = beginConstraintEdit(horizon);
      auto *toolbar = findChild<PaleoEditingToolbar *>(QStringLiteral("editingToolbar"));
      if (!layer || !toolbar)
      {
        constraintPage->showStatus(tr("约束编辑不可用，请检查编辑会话与资产状态"));
        return;
      }
      if (layer->selectedFeatureCount() == 0)
        layer->selectAll();
      toolbar->actionVertexEdit()->trigger();
      connect(toolbar, &PaleoEditingToolbar::editingStopped, constraintPage,
              &ConstraintPage::refreshConstraintList, Qt::UniqueConnection);
    });
  }

  // ---- 方向 47：realization 集合面板接线（独立于约束 workflow——集合是
  // SGS 副产物，查看/派生/差值不依赖约束捕获通道）----------------------------
  if (constraintPage)
  {
    auto *rsPanel = constraintPage->findChild<RealizationPanel *>(
        QStringLiteral("realizationPanel"));
    if (rsPanel)
    {
      // catalog 换绑：工程打开后 catalog/projectDir 才就绪；接线时已在场则
      // 立即换绑。bind 幂等（成员寻址按调用时刻状态查询）。taskSvc 由组装根注入。
      const auto rebindRealization = [this, rsPanel] {
        DataCatalog *cat = m_impl->m_previewDoc ? m_impl->m_previewDoc->catalog() : nullptr;
        const QString projectDir =
            m_impl->m_projectSvc ? QFileInfo(m_impl->m_projectSvc->projectPath()).absolutePath() : QString();
        if (m_impl->m_realizationWf)
          m_impl->m_realizationWf->bind(cat, projectDir, m_impl->m_layerSvc);
        rsPanel->bindCatalog(cat);
      };
      if (m_impl->m_projectSvc)
        connect(m_impl->m_projectSvc, &QgisProjectService::projectOpened, this,
                rebindRealization);
      rebindRealization();

      const auto realizationMissing = [this] {
        paleo::ui::PaleoNotify::statusHint(this, tr("不确定性集合服务未注入，无法执行集合计算"), 8000);
      };
      connect(rsPanel, &RealizationPanel::statusMessage, this,
              [this](const QString &text) { paleo::ui::PaleoNotify::statusHint(this, text, 8000); });
      connect(rsPanel, &RealizationPanel::memberShowRequested, this,
              [this](const QString &setId, int index) {
                showRealizationMember(setId, index);
              });
      connect(rsPanel, &RealizationPanel::statShowRequested, this,
              [this](const QString &setId, const QString &token) {
                showRealizationStat(setId, token);
              });
      // 派生/差值走异步三段式（#227：取数/计算/写盘在任务池，主线程只贴结果；面板置 busy 防连点重跑）。
      connect(rsPanel, &RealizationPanel::deriveStatsRequested, this,
              [this, rsPanel, realizationMissing](const QString &setId) {
                if (!m_impl->m_realizationWf)
                {
                  realizationMissing();
                  return;
                }
                rsPanel->setBusy(true);
                QString err;
                PaleoTask *task = m_impl->m_realizationWf->deriveAllStatisticsAsync(setId, &err);
                if (!task) // L-13：busy 只提示不回退同步重跑（GUI 冻结+与在飞任务同算→同 token 双版本）
                {
                  const bool busy = m_impl->m_realizationWf->isBusy();
                  if (busy || !m_impl->m_realizationWf->deriveAllStatistics(setId, &err))
                    paleo::ui::PaleoNotify::statusHint(this, busy ? tr("正在进行计算，请稍候") : err.isEmpty() ? tr("统计派生失败") : err, 8000);
                  rsPanel->setBusy(false);
                }
              });
      connect(rsPanel, &RealizationPanel::diffRequested, this,
              [this, rsPanel, realizationMissing](const QString &setIdA, const QString &setIdB) {
                if (!m_impl->m_realizationWf)
                {
                  realizationMissing();
                  return;
                }
                rsPanel->setBusy(true);
                QString err;
                PaleoTask *task = m_impl->m_realizationWf->differenceOfMeansAsync(setIdA, setIdB, &err);
                if (!task) // L-13：同上，busy 只提示不回退同步重跑
                {
                  const bool busy = m_impl->m_realizationWf->isBusy();
                  if (busy || !m_impl->m_realizationWf->differenceOfMeans(setIdA, setIdB, &err))
                    paleo::ui::PaleoNotify::statusHint(this, busy ? tr("正在进行计算，请稍候") : err.isEmpty() ? tr("集合差值失败") : err, 8000);
                  rsPanel->setBusy(false);
                }
              });
    }
  }
}

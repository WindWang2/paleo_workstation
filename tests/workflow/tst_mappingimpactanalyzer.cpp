// 层：测试壳
// #978 批 3：影响分析/受控重算/版本对比组件的窄依赖契约。
// 直接实例化 MappingImpactAnalyzer，不建 MappingWorkbench/QgisLayerService/
// ConstraintWorkflow：组件边界源码闸；未绑定/缺 hook 失败闭合；同步报告落盘；
// 重算计划与 startCompose hook 参数；worker/owner opener 分工、异步单槽互斥、
// catalog 销毁/重绑取消/过期与组件析构不悬垂。
#include <QtTest>
#include "../support/paleo_qtest_batch.h"
#include <QFile>
#include <QPointer>
#include <QRegularExpression>
#include <QScopeGuard>
#include <QSemaphore>
#include <QSignalSpy>
#include <QTemporaryDir>

#include <atomic>
#include <memory>

#include "../src/catalog/datacatalog.h"
#include "../src/services/paleotaskservice.h"
#include "../src/workflow/mappingimpactanalyzer.h"

namespace {

bool openProject(QTemporaryDir &dir, DataCatalog &catalog, QString *error) {
  return catalog.open(dir.path(), error);
}

bool addAsset(DataCatalog &catalog, const QString &id, QString *error) {
  CatalogAsset asset;
  asset.id = id;
  asset.type = QStringLiteral("raster");
  asset.format = QStringLiteral("tif");
  asset.displayName = id;
  return catalog.addAsset(asset, error);
}

bool addVersion(DataCatalog &catalog, const QString &id, const QString &assetId,
                int number, const QVariantMap &extra, QString *error,
                const QStringList &parentVersionIds = {},
                const QString &projectDir = {}) {
  CatalogVersion version;
  version.id = id;
  version.assetId = assetId;
  version.stage = QStringLiteral("DERIVED");
  version.versionNumber = number;
  version.managed = false;
  if (!projectDir.isEmpty()) {
    // 空文件足够让 compute 走到 opener：fake opener 不读内容，返回 null 后
    // 用例验证的是「走哪条打开面」与失败闭合，而不是真实栅格重放。
    const QString path = QDir(projectDir).filePath(id + QStringLiteral(".tif"));
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly))
      return false;
    file.close();
    version.path = path;
  } else {
    version.path = QStringLiteral("/nonexistent/%1.tif").arg(id);
  }
  version.fileName = QStringLiteral("%1.tif").arg(id);
  version.parentVersionIds = parentVersionIds;
  version.extra = extra;
  return catalog.addVersion(version, error);
}

// 同一输入资产的两版：before(v1) / after(v2)。影响分析的版本对解析与
// recomputePlan 的 current_version 对照只需要 catalog 元数据，不需要真实栅格。
bool addInputPair(DataCatalog &catalog, const QString &assetId,
                  const QString &beforeId, const QString &afterId,
                  QString *error, const QString &projectDir = {}) {
  return addAsset(catalog, assetId, error) &&
         addVersion(catalog, beforeId, assetId, 1, {}, error, {}, projectDir) &&
         addVersion(catalog, afterId, assetId, 2, {}, error, {}, projectDir);
}

bool addThirdInputVersion(DataCatalog &catalog, const QString &assetId,
                          const QString &thirdId, QString *error) {
  return addVersion(catalog, thirdId, assetId, 3, {}, error);
}

// 受控重算目标：composed_facies 元数据冻结了 ordered_inputs。target 自身只作
// catalog 事实，测试不启动真实 compose，也不打开任何 Qgs 图层。
bool addComposeTarget(DataCatalog &catalog, const QString &targetAsset,
                      const QString &targetId, const QString &beforeId,
                      QString *error) {
  if (!addAsset(catalog, targetAsset, error))
    return false;
  const QVariantList orderedInputs{QVariantMap{
      {QStringLiteral("layer_id"), QStringLiteral("factor.sand")},
      {QStringLiteral("version_id"), beforeId},
      {QStringLiteral("priority"), 1}}};
  const QVariantMap extra{
      {QStringLiteral("kind"), QStringLiteral("composed_facies")},
      {QStringLiteral("horizon"), QStringLiteral("D61")},
      {QStringLiteral("ordered_inputs"), orderedInputs},
      {QStringLiteral("algorithm_parameters"),
       QVariantMap{{QStringLiteral("method"), QStringLiteral("frequency")}}}};
  return addVersion(catalog, targetId, targetAsset, 1, extra, error,
                    {beforeId});
}

struct ComposeCallState {
  int calls = 0;
  QString horizon;
  QStringList layerIds;
  QVariantMap params;
  QString error;
  bool result = true;
};

MappingImpactAnalyzer::Hooks basicHooks(const QString &versionForLayerId,
                                        const CatalogVersion &versionForLayer,
                                        const QString &composedLayerId,
                                        const QString &composedVersionId,
                                        const std::shared_ptr<ComposeCallState> &composeState) {
  MappingImpactAnalyzer::Hooks hooks;
  hooks.versionForLayer = [versionForLayerId, versionForLayer](const QString &layerId) {
    return layerId == versionForLayerId ? versionForLayer : CatalogVersion{};
  };
  hooks.composedAncestorVersion = [composedLayerId, composedVersionId](const QString &layerId) {
    return layerId == composedLayerId ? composedVersionId : QString();
  };
  hooks.ownerLayer = [](const CatalogVersion &) { return std::shared_ptr<QObject>(); };
  hooks.openVersionLayer = [](const QString &, const CatalogVersion &) {
    return std::shared_ptr<QObject>();
  };
  hooks.startCompose = [composeState](const QString &horizon, const QStringList &layerIds,
                                      const QVariantMap &params, QString *error) {
    ++composeState->calls;
    composeState->horizon = horizon;
    composeState->layerIds = layerIds;
    composeState->params = params;
    if (!composeState->result && error)
      *error = composeState->error;
    return composeState->result;
  };
  return hooks;
}

struct WorkerBlocker {
  explicit WorkerBlocker(PaleoTaskService &tasks) {
    blocker = tasks.start(
        QStringLiteral("blocking-task"),
        [this](PaleoTask *) {
          entered.store(true);
          gate.acquire();
          return QString();
        },
        QString(), true);
  }
  void release() { gate.release(); }

  QSemaphore gate;
  std::atomic_bool entered{false};
  QPointer<PaleoTask> blocker;
};

} // namespace

class TestMappingImpactAnalyzer : public QObject {
  Q_OBJECT
private slots:
  void unboundProjectFailsClosed() {
    MappingImpactAnalyzer analyzer;
    analyzer.setHooks(basicHooks(QString(), {}, QString(), QString(),
                                 std::make_shared<ComposeCallState>()));
    QString error;
    QVERIFY(analyzer.analyzeImpact({{QStringLiteral("kind"),
                                     QStringLiteral("input_version")}},
                                   &error)
                .isEmpty());
    QVERIFY(error.contains(QStringLiteral("请先打开工程")));

    error.clear();
    QVERIFY(!analyzer.startImpactAnalysis(QStringLiteral("layer"), QStringLiteral("D61"),
                                          &error, nullptr));
    QVERIFY(error.contains(QStringLiteral("请先打开工程")));

    error.clear();
    QVERIFY(analyzer.recomputePlan({}, &error).isEmpty());
    QVERIFY(error.contains(QStringLiteral("请先打开工程再生成重算计划")));

    error.clear();
    QVERIFY(analyzer.executeRecompute({}, &error, false).isEmpty());
    QVERIFY(error.contains(QStringLiteral("请先打开工程再执行重算")));

    error.clear();
    QVERIFY(analyzer.compareVersions(QStringLiteral("old"), QStringLiteral("new"),
                                     &error)
                .isEmpty());
    QVERIFY(error.contains(QStringLiteral("目录未绑定")));

    error.clear();
    QVERIFY(!analyzer.startVersionCompare(QStringLiteral("layer"), &error, nullptr));
    QVERIFY(error.contains(QStringLiteral("请先打开工程再对比")));

    error.clear();
    QVERIFY(analyzer.analyzeLayerVersionImpact(QStringLiteral("layer"),
                                               QStringLiteral("D61"), &error)
                .isEmpty());
    QVERIFY(error.contains(QStringLiteral("请先打开工程再分析影响")));

    error.clear();
    QVERIFY(analyzer.compareWithRecomputeSource(QStringLiteral("layer"), &error).isEmpty());
    QVERIFY(error.contains(QStringLiteral("请先打开工程再对比")));
    QVERIFY(!analyzer.impactAnalysisBusy());
    QVERIFY(!analyzer.versionCompareBusy());
  }

  void componentBoundaryKeepsHeavyHostsAndQgsOut() {
    // 窄依赖契约的机械面：组件头/编排 TU 不反向包含 Workbench、图层服务或
    // 约束工作流，也不直接出现 Qgs 类型。注释允许讨论 Qgs 债面；这里剥掉
    // 行注释后扫代码/token。生产 worker factory 必须是无捕获 lambda，
    // owner LRU 只允许出现在 ownerLayer hook 上。
    const QString root = QStringLiteral(PALEO_SOURCE_DIR);
    const auto readSource = [&root](const QString &rel) {
      QFile file(root + QLatin1Char('/') + rel);
      if (!file.open(QIODevice::ReadOnly))
        return QString();
      return QString::fromUtf8(file.readAll());
    };
    const auto withoutComments = [](const QString &text) {
      QStringList out;
      for (const QString &line : text.split(QLatin1Char('\n'))) {
        if (line.trimmed().startsWith(QStringLiteral("//")))
          continue;
        const int comment = line.indexOf(QStringLiteral("//"));
        out << (comment >= 0 ? line.left(comment) : line);
      }
      return out.join(QLatin1Char('\n'));
    };
    const QRegularExpression qgsSymbol(QStringLiteral("\\bQgs[A-Za-z0-9_]*"));
    for (const char *rel : {"src/workflow/mappingimpactanalyzer.h",
                            "src/workflow/mappingimpactanalyzer.cpp"}) {
      const QString text = readSource(QLatin1String(rel));
      QVERIFY2(!text.isEmpty(), rel);
      QVERIFY2(!text.contains(QStringLiteral("mappingworkbench.h")), rel);
      QVERIFY2(!text.contains(QStringLiteral("qgislayerservice"), Qt::CaseInsensitive), rel);
      QVERIFY2(!text.contains(QStringLiteral("maplayerstore"), Qt::CaseInsensitive), rel);
      QVERIFY2(!text.contains(QStringLiteral("constraintworkflow"), Qt::CaseInsensitive), rel);
      QVERIFY2(!withoutComments(text).contains(qgsSymbol), rel);
    }
    const QString impactTu = readSource(QStringLiteral("src/workflow/mappingworkbench_impact.cpp"));
    QVERIFY(!impactTu.isEmpty());
    QVERIFY2(impactTu.contains(QStringLiteral("hooks.ownerLayer = [this]")),
             "owner LRU 必须显式注入 ownerLayer hook");
    QVERIFY2(impactTu.contains(QStringLiteral("hooks.openVersionLayer = []")),
             "worker factory 必须保持无捕获，不得隐式带走宿主 this");
  }

  void syncAnalyzeImpactWithoutDownstreamWritesReport() {
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    DataCatalog catalog;
    QString error;
    QVERIFY2(openProject(dir, catalog, &error), qPrintable(error));
    QVERIFY2(addInputPair(catalog, QStringLiteral("asset.input"),
                          QStringLiteral("input.before"), QStringLiteral("input.after"),
                          &error),
             qPrintable(error));

    MappingImpactAnalyzer analyzer;
    analyzer.setHooks(basicHooks(QString(), {}, QString(), QString(),
                                 std::make_shared<ComposeCallState>()));
    analyzer.bind(&catalog, dir.path());
    const QVariantMap report = analyzer.analyzeImpact(
        {{QStringLiteral("kind"), QStringLiteral("input_version")},
         {QStringLiteral("before_version_id"), QStringLiteral("input.before")},
         {QStringLiteral("after_version_id"), QStringLiteral("input.after")},
         {QStringLiteral("horizon"), QStringLiteral("D61")}},
        &error);
    QVERIFY2(!report.isEmpty(), qPrintable(error));
    QCOMPARE(report.value(QStringLiteral("status")).toString(), QStringLiteral("no_impact"));
    QCOMPARE(report.value(QStringLiteral("analysis_method")).toString(),
             QStringLiteral("deterministic_cell_replay"));
    const QString reportPath = report.value(QStringLiteral("report_path")).toString();
    QVERIFY(reportPath.startsWith(QDir::cleanPath(dir.path() + QStringLiteral("/artifacts/reports/"))) ||
            reportPath.startsWith(dir.path() + QStringLiteral("/artifacts/reports/")));
    QVERIFY(QFile::exists(reportPath));
  }

  void staleCommitTakesPrecedenceOverWorkerFailure() {
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    DataCatalog catalog;
    QString error;
    QVERIFY2(openProject(dir, catalog, &error), qPrintable(error));
    QVERIFY2(addInputPair(catalog, QStringLiteral("asset.input"),
                          QStringLiteral("input.before"), QStringLiteral("input.after"),
                          &error),
             qPrintable(error));

    MappingImpactAnalyzer analyzer;
    analyzer.setHooks(basicHooks(QString(), {}, QString(), QString(),
                                 std::make_shared<ComposeCallState>()));
    analyzer.bind(&catalog, dir.path());
    MappingImpactAnalyzer::ImpactJob job;
    QVERIFY2(analyzer.prepareImpactJob(
                 {{QStringLiteral("kind"), QStringLiteral("input_version")},
                  {QStringLiteral("before_version_id"), QStringLiteral("input.before")},
                  {QStringLiteral("after_version_id"), QStringLiteral("input.after")}},
                 QString(), job, &error),
             qPrintable(error));
    job.error = QStringLiteral("worker failed before rebind");

    // 模拟 finished 已排队、rebind 先到的窄窗：即使是同一 catalog/project，
    // generation 前进后旧作业也必须先按工程切换丢弃，不得回投 worker 失败串。
    analyzer.bind(&catalog, dir.path());
    QSignalSpy readySpy(&analyzer, &MappingImpactAnalyzer::impactAnalysisReady);
    error.clear();
    QVERIFY(!analyzer.commitImpact(job, &error));
    QVERIFY(error.contains(QStringLiteral("工程已切换")));
    QVERIFY(!error.contains(QStringLiteral("worker failed")));
    QCOMPARE(readySpy.size(), 1);
    QVERIFY(readySpy.at(0).at(0).toMap().isEmpty());
    QVERIFY(readySpy.at(0).at(1).toString().contains(QStringLiteral("工程已切换")));
  }

  void recomputePlanAndExecuteUseStartComposeHookThenRejectStaleBinding() {
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    DataCatalog catalog;
    QString error;
    QVERIFY2(openProject(dir, catalog, &error), qPrintable(error));
    QVERIFY2(addInputPair(catalog, QStringLiteral("asset.input"),
                          QStringLiteral("input.before"), QStringLiteral("input.after"),
                          &error),
             qPrintable(error));
    QVERIFY2(addComposeTarget(catalog, QStringLiteral("asset.composed"),
                              QStringLiteral("composed.old"), QStringLiteral("input.before"),
                              &error),
             qPrintable(error));

    const auto composeState = std::make_shared<ComposeCallState>();
    MappingImpactAnalyzer analyzer;
    analyzer.setHooks(basicHooks(QString(), {}, QString(), QString(), composeState));
    analyzer.bind(&catalog, dir.path());

    const QVariantMap impact{
        {QStringLiteral("kind"), QStringLiteral("input_version")},
        {QStringLiteral("source_before_version"), QStringLiteral("input.before")},
        {QStringLiteral("source_after_version"), QStringLiteral("input.after")},
        {QStringLiteral("report_path"), QStringLiteral("impact-report.json")},
        {QStringLiteral("analyzed_at"), QStringLiteral("2026-12-13T00:00:00Z")},
        {QStringLiteral("determined"),
         QVariantList{
             QVariantMap{
                 {QStringLiteral("product_version"), QStringLiteral("composed.old")},
                 {QStringLiteral("changed_cells"), 7},
                 {QStringLiteral("affected_features"),
                  QVariantList{
                      QVariantMap{
                          {QStringLiteral("feature_uid"), QStringLiteral("uid-1")},
                          {QStringLiteral("review_status"), QStringLiteral("Confirmed")},
                          {QStringLiteral("product_version"), QStringLiteral("composed.old")},
                          {QStringLiteral("kind"), QStringLiteral("facies_polygons")},
                      },
                  },
                 },
             },
         },
        },
    };
    const QVariantMap plan = analyzer.recomputePlan(impact, &error);
    QVERIFY2(!plan.isEmpty(), qPrintable(error));
    QCOMPARE(plan.value(QStringLiteral("status")).toString(), QStringLiteral("ok"));
    const QVariantList entries = plan.value(QStringLiteral("entries")).toList();
    QCOMPARE(entries.size(), 1);
    const QVariantMap entry = entries.constFirst().toMap();
    QCOMPARE(entry.value(QStringLiteral("mode")).toString(), QStringLiteral("local_rerun"));
    QCOMPARE(entry.value(QStringLiteral("execution_scope")).toString(),
             QStringLiteral("full_grid"));
    QCOMPARE(entry.value(QStringLiteral("inputs_changed")).toInt(), 1);
    const QVariantMap input = entry.value(QStringLiteral("inputs")).toList().constFirst().toMap();
    QCOMPARE(input.value(QStringLiteral("frozen_version")).toString(),
             QStringLiteral("input.before"));
    QCOMPARE(input.value(QStringLiteral("current_version")).toString(),
             QStringLiteral("input.after"));
    QCOMPARE(input.value(QStringLiteral("rerun_layer_id")).toString(),
             QStringLiteral("product.input.after"));
    const QVariantMap protection = entry.value(QStringLiteral("protection")).toMap();
    QCOMPARE(protection.value(QStringLiteral("confirmed_features")).toInt(), 1);
    QCOMPARE(protection.value(QStringLiteral("scope")).toString(), QStringLiteral("affected"));

    const QVariantMap result = analyzer.executeRecompute(plan, &error, false);
    QVERIFY2(!result.isEmpty(), qPrintable(error));
    QCOMPARE(composeState->calls, 1);
    QCOMPARE(composeState->horizon, QStringLiteral("D61"));
    QCOMPARE(composeState->layerIds, QStringList{QStringLiteral("product.input.after")});
    const QVariantMap provenance =
        composeState->params.value(QStringLiteral("recompute")).toMap();
    QCOMPARE(provenance.value(QStringLiteral("recompute_of")).toString(),
             QStringLiteral("composed.old"));
    QCOMPARE(provenance.value(QStringLiteral("source_before_version")).toString(),
             QStringLiteral("input.before"));
    QCOMPARE(provenance.value(QStringLiteral("source_after_version")).toString(),
             QStringLiteral("input.after"));
    const QVariantMap row = result.value(QStringLiteral("results")).toList().constFirst().toMap();
    QCOMPARE(row.value(QStringLiteral("ok")).toBool(), true);

    // compose 能力不是组件隐式 fallback：缺 startCompose hook 时行级如实失败，
    // 不伪造执行，也不改写顶层 error 把部分失败伪装成计划级失败。
    MappingImpactAnalyzer hookless;
    hookless.bind(&catalog, dir.path());
    QString hooklessError;
    const QVariantMap hooklessResult = hookless.executeRecompute(plan, &hooklessError, false);
    QVERIFY(!hooklessResult.isEmpty());
    const QVariantMap hooklessRow =
        hooklessResult.value(QStringLiteral("results")).toList().constFirst().toMap();
    QCOMPARE(hooklessRow.value(QStringLiteral("ok")).toBool(), false);
    QVERIFY(hooklessRow.value(QStringLiteral("error")).toString().contains(
        QStringLiteral("综合编图工作流未绑定")));
    QCOMPARE(composeState->calls, 1);

    // 输入资产再前进后，原计划绑定即过期：不得再次启动 compose。
    QVERIFY2(addThirdInputVersion(catalog, QStringLiteral("asset.input"),
                                  QStringLiteral("input.third"), &error),
             qPrintable(error));
    error.clear();
    QVERIFY(analyzer.executeRecompute(plan, &error, false).isEmpty());
    QVERIFY(error.contains(QStringLiteral("影响报告已过期")));
    QCOMPARE(composeState->calls, 1);
  }

  void asyncImpactBusyRebindCancelsAndRecoversOnNewProject() {
    QTemporaryDir dirA;
    QTemporaryDir dirB;
    QVERIFY(dirA.isValid() && dirB.isValid());
    DataCatalog catalogA;
    DataCatalog catalogB;
    QString error;
    QVERIFY2(openProject(dirA, catalogA, &error), qPrintable(error));
    QVERIFY2(openProject(dirB, catalogB, &error), qPrintable(error));
    for (DataCatalog *catalog : {&catalogA, &catalogB}) {
      QVERIFY2(addInputPair(*catalog, QStringLiteral("asset.input"),
                            QStringLiteral("input.before"), QStringLiteral("input.after"),
                            &error,
                            catalog == &catalogA ? dirA.path() : dirB.path()),
               qPrintable(error));
      QVERIFY2(addComposeTarget(*catalog, QStringLiteral("asset.composed"),
                                QStringLiteral("composed.old"), QStringLiteral("input.before"),
                                &error),
               qPrintable(error));
    }
    const CatalogVersion after = catalogA.versionById(QStringLiteral("input.after"));
    QVERIFY(!after.id.isEmpty());

    PaleoTaskService tasks;
    tasks.setMaxWorkerThreads(1);
    WorkerBlocker blocker(tasks);
    QVERIFY(blocker.blocker);
    auto releaseGate = qScopeGuard([&blocker] { blocker.release(); });
    QTRY_VERIFY_WITH_TIMEOUT(blocker.entered.load(), 10000);

    MappingImpactAnalyzer analyzer;
    std::atomic_int ownerCalls{0};
    std::atomic_int workerCalls{0};
    auto hooks = basicHooks(QStringLiteral("layer.input"), after,
                            QString(), QString(),
                            std::make_shared<ComposeCallState>());
    hooks.ownerLayer = [&ownerCalls](const CatalogVersion &) {
      ++ownerCalls;
      return std::shared_ptr<QObject>();
    };
    hooks.openVersionLayer = [&workerCalls](const QString &, const CatalogVersion &) {
      ++workerCalls;
      return std::shared_ptr<QObject>();
    };
    analyzer.setHooks(hooks);
    analyzer.bind(&catalogA, dirA.path());
    QSignalSpy readySpy(&analyzer, &MappingImpactAnalyzer::impactAnalysisReady);
    QVERIFY2(analyzer.startImpactAnalysis(QStringLiteral("layer.input"),
                                          QStringLiteral("D61"), &error, &tasks),
             qPrintable(error));
    QCOMPARE(tasks.tasks().size(), 2);
    QPointer<PaleoTask> firstTask = tasks.tasks().last();
    QVERIFY(firstTask && firstTask != blocker.blocker);
    QVERIFY(analyzer.impactAnalysisBusy());

    error.clear();
    QVERIFY(!analyzer.startImpactAnalysis(QStringLiteral("layer.input"),
                                          QStringLiteral("D61"), &error, &tasks));
    QVERIFY(error.contains(QStringLiteral("已有影响分析任务")));

    analyzer.bind(&catalogB, dirB.path());
    blocker.release();
    releaseGate.dismiss();
    QVERIFY(!firstTask.isNull());
    QTRY_VERIFY_WITH_TIMEOUT(firstTask->isFinished(), 10000);
    QCOMPARE(firstTask->state(), PaleoTask::State::Cancelled);
    QTRY_VERIFY_WITH_TIMEOUT(readySpy.size() == 1, 10000);
    QVERIFY(readySpy.at(0).at(0).toMap().isEmpty());
    QVERIFY(!readySpy.at(0).at(1).toString().isEmpty());
    QTRY_VERIFY_WITH_TIMEOUT(!analyzer.impactAnalysisBusy(), 10000);

    // 新工程上下文可恢复：无下游候选的空报告也是成功终态，且报告写到 dirB。
    error.clear();
    QVERIFY2(analyzer.startImpactAnalysis(QStringLiteral("layer.input"),
                                          QStringLiteral("D61"), &error, &tasks),
             qPrintable(error));
    QTRY_VERIFY_WITH_TIMEOUT(readySpy.size() == 2, 10000);
    const QVariantMap report = readySpy.at(1).at(0).toMap();
    QVERIFY2(!report.isEmpty(), qPrintable(readySpy.at(1).at(1).toString()));
    QVERIFY(readySpy.at(1).at(1).toString().isEmpty());
    QVERIFY(report.value(QStringLiteral("report_path")).toString().contains(
        QDir::cleanPath(dirB.path())));
    QVERIFY(workerCalls.load() > 0);   // 有下游候选时 worker 经独立 factory 打开。
    QCOMPARE(ownerCalls.load(), 0);    // owner LRU 只允许同步路径使用。
  }

  void versionCompareBusyMutexAndRebindCancel() {
    QTemporaryDir dirA;
    QTemporaryDir dirB;
    QVERIFY(dirA.isValid() && dirB.isValid());
    DataCatalog catalogA;
    DataCatalog catalogB;
    QString error;
    QVERIFY2(openProject(dirA, catalogA, &error), qPrintable(error));
    QVERIFY2(openProject(dirB, catalogB, &error), qPrintable(error));
    for (DataCatalog *catalog : {&catalogA, &catalogB}) {
      QVERIFY2(addAsset(*catalog, QStringLiteral("asset.old"), &error), qPrintable(error));
      QVERIFY2(addAsset(*catalog, QStringLiteral("asset.new"), &error), qPrintable(error));
      QVERIFY2(addVersion(*catalog, QStringLiteral("compare.old"),
                          QStringLiteral("asset.old"), 1, {}, &error),
               qPrintable(error));
      QVERIFY2(addVersion(*catalog, QStringLiteral("compare.new"),
                          QStringLiteral("asset.new"), 1,
                          {{QStringLiteral("recompute_provenance"),
                            QVariantMap{{QStringLiteral("recompute_of"),
                                         QStringLiteral("compare.old")}}}},
                          &error),
               qPrintable(error));
    }

    PaleoTaskService tasks;
    tasks.setMaxWorkerThreads(1);
    WorkerBlocker blocker(tasks);
    QVERIFY(blocker.blocker);
    auto releaseGate = qScopeGuard([&blocker] { blocker.release(); });
    QTRY_VERIFY_WITH_TIMEOUT(blocker.entered.load(), 10000);

    MappingImpactAnalyzer analyzer;
    analyzer.setHooks(basicHooks(QString(), {}, QStringLiteral("layer.compare"),
                                 QStringLiteral("compare.new"),
                                 std::make_shared<ComposeCallState>()));
    analyzer.bind(&catalogA, dirA.path());
    QSignalSpy compareSpy(&analyzer, &MappingImpactAnalyzer::versionCompareReady);
    QVERIFY2(analyzer.startVersionCompare(QStringLiteral("layer.compare"), &error, &tasks),
             qPrintable(error));
    QCOMPARE(tasks.tasks().size(), 2);
    QPointer<PaleoTask> compareTask = tasks.tasks().last();
    QVERIFY(compareTask && compareTask != blocker.blocker);
    QVERIFY(analyzer.versionCompareBusy());

    error.clear();
    QVERIFY(!analyzer.startVersionCompare(QStringLiteral("layer.compare"), &error, &tasks));
    QVERIFY(error.contains(QStringLiteral("已有版本对比任务")));

    analyzer.bind(&catalogB, dirB.path());
    blocker.release();
    releaseGate.dismiss();
    QVERIFY(!compareTask.isNull());
    QTRY_VERIFY_WITH_TIMEOUT(compareTask->isFinished(), 10000);
    QCOMPARE(compareTask->state(), PaleoTask::State::Cancelled);
    QTRY_VERIFY_WITH_TIMEOUT(compareSpy.size() == 1, 10000);
    QVERIFY(compareSpy.at(0).at(0).toMap().isEmpty());
    QVERIFY(!compareSpy.at(0).at(1).toString().isEmpty());
    QTRY_VERIFY_WITH_TIMEOUT(!analyzer.versionCompareBusy(), 10000);
  }

  void catalogDestructionMakesQueuedCommitStale() {
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    PaleoTaskService tasks;
    tasks.setMaxWorkerThreads(1);
    WorkerBlocker blocker(tasks);
    QVERIFY(blocker.blocker);
    auto releaseGate = qScopeGuard([&blocker] { blocker.release(); });
    QTRY_VERIFY_WITH_TIMEOUT(blocker.entered.load(), 10000);

    MappingImpactAnalyzer analyzer;
    QSignalSpy readySpy(&analyzer, &MappingImpactAnalyzer::impactAnalysisReady);
    QPointer<PaleoTask> impactTask;
    {
      DataCatalog catalog;
      QString error;
      QVERIFY2(openProject(dir, catalog, &error), qPrintable(error));
      QVERIFY2(addInputPair(catalog, QStringLiteral("asset.input"),
                            QStringLiteral("input.before"), QStringLiteral("input.after"),
                            &error),
               qPrintable(error));
      const CatalogVersion after = catalog.versionById(QStringLiteral("input.after"));
      QVERIFY(!after.id.isEmpty());
      analyzer.setHooks(basicHooks(QStringLiteral("layer.input"), after,
                                   QString(), QString(),
                                   std::make_shared<ComposeCallState>()));
      analyzer.bind(&catalog, dir.path());
      QVERIFY2(analyzer.startImpactAnalysis(QStringLiteral("layer.input"),
                                            QStringLiteral("D61"), &error, &tasks),
               qPrintable(error));
      QCOMPARE(tasks.tasks().size(), 2);
      impactTask = tasks.tasks().last();
      QVERIFY(impactTask && impactTask != blocker.blocker);
    } // catalog 销毁但 analyzer 不再显式 rebind：两个 CatalogQuery 都必须自动回空。

    blocker.release();
    releaseGate.dismiss();
    QVERIFY(!impactTask.isNull());
    QTRY_VERIFY_WITH_TIMEOUT(impactTask->isFinished(), 10000);
    QTRY_VERIFY_WITH_TIMEOUT(readySpy.size() == 1, 10000);
    QVERIFY(readySpy.at(0).at(0).toMap().isEmpty());
    QVERIFY(readySpy.at(0).at(1).toString().contains(QStringLiteral("工程已切换")));
    QTRY_VERIFY_WITH_TIMEOUT(!analyzer.impactAnalysisBusy(), 10000);
  }

  void destructionWithQueuedJobsCancelsWithoutDanglingRunner() {
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    DataCatalog catalog;
    QString error;
    QVERIFY2(openProject(dir, catalog, &error), qPrintable(error));
    QVERIFY2(addInputPair(catalog, QStringLiteral("asset.input"),
                          QStringLiteral("input.before"), QStringLiteral("input.after"),
                          &error),
             qPrintable(error));
    const CatalogVersion after = catalog.versionById(QStringLiteral("input.after"));
    QVERIFY(!after.id.isEmpty());

    PaleoTaskService tasks;
    tasks.setMaxWorkerThreads(1);
    WorkerBlocker blocker(tasks);
    QVERIFY(blocker.blocker);
    auto releaseGate = qScopeGuard([&blocker] { blocker.release(); });
    QTRY_VERIFY_WITH_TIMEOUT(blocker.entered.load(), 10000);

    QPointer<PaleoTask> impactTask;
    {
      auto analyzer = std::make_unique<MappingImpactAnalyzer>();
      analyzer->setHooks(basicHooks(QStringLiteral("layer.input"), after,
                                    QString(), QString(),
                                    std::make_shared<ComposeCallState>()));
      analyzer->bind(&catalog, dir.path());
      QVERIFY2(analyzer->startImpactAnalysis(QStringLiteral("layer.input"),
                                             QStringLiteral("D61"), &error, &tasks),
               qPrintable(error));
      QCOMPARE(tasks.tasks().size(), 2);
      impactTask = tasks.tasks().last();
      QVERIFY(impactTask && impactTask != blocker.blocker);
    } // 析构请求取消并让 JobRunner generation 过期；worker 未捕获裸组件。

    blocker.release();
    releaseGate.dismiss();
    QVERIFY(!impactTask.isNull());
    QTRY_VERIFY_WITH_TIMEOUT(impactTask->isFinished(), 10000);
    QCOMPARE(impactTask->state(), PaleoTask::State::Cancelled);
  }
};

PALEO_QTEST_MAIN(TestMappingImpactAnalyzer)
#include "tst_mappingimpactanalyzer.moc"

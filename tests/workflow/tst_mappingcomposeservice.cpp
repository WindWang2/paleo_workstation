// 层：测试壳
// 窄依赖测试：#978 批 4 综合编图组件契约。验证 prepare 冻结、commit 谱系/回执、
// 同步局部失败语义、异步单槽互斥、rebind/析构取消与输出清理；worker 地图代数经
// compute hook 注入，测试不启动 QGIS、不实例化地图图层。
#include "../src/workflow/mappingcomposeservice.h"
#include "../src/catalog/datacatalog.h"
#include "../src/domain/faciescatalog.h"
#include "../src/services/paleotaskservice.h"

#include <QtTest>
#include "../support/paleo_qtest_batch.h"
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QPointer>
#include <QRegularExpression>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QThread>

#include <atomic>
#include <memory>

#ifndef PALEO_SOURCE_DIR
#define PALEO_SOURCE_DIR "."
#endif

namespace {

QString repoFile(const char *relativePath) {
  QFile file(QString::fromUtf8(PALEO_SOURCE_DIR) + QLatin1Char('/') +
             QString::fromUtf8(relativePath));
  if (!file.open(QIODevice::ReadOnly)) return {};
  return QString::fromUtf8(file.readAll());
}

bool openProject(QTemporaryDir &dir, DataCatalog &catalog, QString *error) {
  return catalog.open(dir.path(), error);
}

bool addAsset(DataCatalog &catalog, const QString &id, QString *error,
              const QString &type = QStringLiteral("raster")) {
  CatalogAsset asset;
  asset.id = id;
  asset.type = type;
  asset.format = QStringLiteral("tif");
  asset.displayName = id;
  return catalog.addAsset(asset, error);
}

bool addVersion(DataCatalog &catalog, const QString &id, const QString &assetId,
                int number, const QVariantMap &extra, QString *error,
                const QStringList &parentVersionIds = {}) {
  CatalogVersion version;
  version.id = id;
  version.assetId = assetId;
  version.stage = QStringLiteral("DERIVED");
  version.versionNumber = number;
  version.managed = false;
  version.path = QStringLiteral("/nonexistent/%1.tif").arg(id);
  version.fileName = QStringLiteral("%1.tif").arg(id);
  version.parentVersionIds = parentVersionIds;
  version.extra = extra;
  return catalog.addVersion(version, error);
}

bool addComposeCatalogFixture(DataCatalog &catalog, QString *error) {
  if (!addAsset(catalog, QStringLiteral("asset.input"), error) ||
      !addAsset(catalog, QStringLiteral("asset.input2"), error) ||
      !addAsset(catalog, QStringLiteral("asset.schema"), error,
                QStringLiteral("facies_schema")))
    return false;
  const QVariantMap inputExtra{
      {QStringLiteral("kind"), QStringLiteral("single_factor_raster")},
      {QStringLiteral("factor_id"), QStringLiteral("sandthick")},
      {QStringLiteral("horizon"), QStringLiteral("D61")}};
  return addVersion(catalog, QStringLiteral("input.v1"),
                    QStringLiteral("asset.input"), 1, inputExtra, error) &&
         addVersion(catalog, QStringLiteral("input.v2"),
                    QStringLiteral("asset.input2"), 1, inputExtra, error) &&
         addVersion(catalog, QStringLiteral("schema.v1"),
                    QStringLiteral("asset.schema"), 1, {}, error);
}

struct ComposeHookState {
  std::atomic_int readyCalls{0};
  std::atomic_int inputSnapshotCalls{0};
  std::atomic_int saveFaciesCalls{0};
  std::atomic_int computeCalls{0};
  std::atomic_int recordCalls{0};
  std::atomic_int polygonizeCalls{0};
  std::atomic_int startPolygonizeCalls{0};

  std::atomic_bool computeBlocks{false};
  std::atomic_bool computeEntered{false};
  bool computeResult = true;
  bool createOutput = true;
  bool fillReceipt = true;
  QString computeError;
  QString computeOutputPath;

  QString ensureVersion = QStringLiteral("input.v1");
  QString schemaVersion = QStringLiteral("schema.v1");
  QString inputProvider = QStringLiteral("gdal");
  QString inputCrs = QStringLiteral("test-crs");

  QString recordPath;
  QString recordHorizon;
  QString recordTitle;
  QStringList recordParents;
  QVariantMap recordExtra;
  DerivedFileFingerprint recordFingerprint;
  QString recordProductId = QStringLiteral("product.fake");
  bool recordSucceeds = true;
  QString recordError = QStringLiteral("record failed");

  QString polygonizeResult = QStringLiteral("polygon.fake");
  QString polygonizeError = QStringLiteral("polygonize failed");
  QString polygonizeInput;
  QString startPolygonizeInput;
  bool startPolygonizeResult = true;
  QString startPolygonizeError = QStringLiteral("start polygonize failed");
};

LayerDeclaration declarationFor(const QString &id) {
  LayerDeclaration declaration;
  declaration.layerId = id;
  declaration.horizon = QStringLiteral("D61");
  declaration.type = QStringLiteral("raster");
  declaration.source = QStringLiteral("/nonexistent/%1.tif").arg(id);
  declaration.group = QStringLiteral("06_Facies");
  declaration.title = id;
  return declaration;
}

MappingComposeService::Hooks basicHooks(const std::shared_ptr<ComposeHookState> &state) {
  MappingComposeService::Hooks hooks;
  hooks.ready = [state](const QString &horizon, QString *error) {
    ++state->readyCalls;
    if (horizon == QStringLiteral("D61")) return true;
    if (error) *error = QStringLiteral("horizon not ready");
    return false;
  };
  hooks.facies = [](const QString &) { return FaciesCatalog::defaults().mid(0, 7); };
  hooks.saveFacies = [state](const QString &, const QVariantList &, QString *) {
    ++state->saveFaciesCalls;
    return true;
  };
  hooks.schemaVersion = [state](const QString &) { return state->schemaVersion; };
  hooks.declaration = [](const QString &id) { return declarationFor(id); };
  hooks.inputSnapshot = [state](const QString &, MappingComposeService::InputSnapshot *out,
                                QString *) {
    ++state->inputSnapshotCalls;
    if (!out) return false;
    out->provider = state->inputProvider;
    out->crsWkt = state->inputCrs;
    return true;
  };
  hooks.ensureInputVersion = [state](const QString &layerId, QString *) {
    return layerId == QLatin1String("prediction.two")
               ? QStringLiteral("input.v2")
               : state->ensureVersion;
  };
  hooks.compute = [state](MappingComposeService::ComposeJob &job,
                          const std::function<bool()> &cancel,
                          const std::function<void(double)> &progress) {
    ++state->computeCalls;
    state->computeEntered = true;
    if (progress) progress(35.0);
    while (state->computeBlocks.load()) {
      if (cancel && cancel()) {
        job.error = QStringLiteral("已取消");
        return false;
      }
      QThread::msleep(5);
    }
    if (cancel && cancel()) {
      job.error = QStringLiteral("已取消");
      return false;
    }
    state->computeOutputPath = job.outputPath;
    if (state->createOutput) {
      QFile output(job.outputPath);
      if (!output.open(QIODevice::WriteOnly)) {
        job.error = QStringLiteral("fake output open failed");
        return false;
      }
      output.write("fake compose output");
      output.close();
    }
    if (state->fillReceipt) {
      job.receipt.winningCells = {7};
      job.receipt.decidedCells = 7;
      job.receipt.totalCells = 8;
      job.receipt.cols = 2;
      job.receipt.rows = 4;
      job.receipt.xMin = 1.0;
      job.receipt.yMin = 2.0;
      job.receipt.xMax = 3.0;
      job.receipt.yMax = 4.0;
      job.fingerprint.path = job.outputPath;
      job.fingerprint.sha256 = QStringLiteral("fake-sha256");
      job.fingerprint.size = 19;
      job.fingerprint.modified = QDateTime::fromMSecsSinceEpoch(123456789);
    }
    if (!state->computeError.isEmpty()) job.error = state->computeError;
    return state->computeResult;
  };
  hooks.record = [state](const QString &path, const QString &horizon,
                         const QString &title, const QStringList &parents,
                         const QVariantMap &extra,
                         const DerivedFileFingerprint &fingerprint, QString *error) {
    ++state->recordCalls;
    state->recordPath = path;
    state->recordHorizon = horizon;
    state->recordTitle = title;
    state->recordParents = parents;
    state->recordExtra = extra;
    state->recordFingerprint = fingerprint;
    if (!state->recordSucceeds) {
      if (error) *error = state->recordError;
      return QString();
    }
    // 生产 record hook 在指纹校验后把 staging 文件 rename 到受管产物路径。
    // fake hook 复现这个所有权转移，避免把发布成功误测成 staging 泄漏。
    if (QFile::exists(path)) {
      const QString published = path + QStringLiteral(".published");
      QFile::remove(published);
      QFile::rename(path, published);
    }
    return state->recordProductId;
  };
  hooks.polygonize = [state](const QString &layerId, QString *error) {
    ++state->polygonizeCalls;
    state->polygonizeInput = layerId;
    if (state->polygonizeResult.isEmpty() && error)
      *error = state->polygonizeError;
    return state->polygonizeResult;
  };
  hooks.startPolygonize = [state](const QString &layerId, QString *error) {
    ++state->startPolygonizeCalls;
    state->startPolygonizeInput = layerId;
    if (!state->startPolygonizeResult && error)
      *error = state->startPolygonizeError;
    return state->startPolygonizeResult;
  };
  return hooks;
}

bool bindComposeFixture(MappingComposeService *service, QTemporaryDir &dir,
                        DataCatalog &catalog,
                        const std::shared_ptr<ComposeHookState> &state,
                        QString *error) {
  if (!openProject(dir, catalog, error) || !addComposeCatalogFixture(catalog, error))
    return false;
  service->setHooks(basicHooks(state));
  service->bind(&catalog, dir.path());
  return true;
}

} // namespace

class TestMappingComposeService : public QObject {
  Q_OBJECT
private slots:
  void componentBoundaryKeepsHeavyHostsOut() {
    const QString header = repoFile("src/workflow/mappingcomposeservice.h");
    const QString implementation = repoFile("src/workflow/mappingcomposeservice.cpp");
    QVERIFY2(!header.isEmpty() && !implementation.isEmpty(), "component sources unreadable");
    for (const QString &text : {header, implementation}) {
      QVERIFY(!text.contains(QStringLiteral("#include \"mappingworkbench.h\"")));
      QVERIFY(!text.contains(QStringLiteral("../qgis/qgislayerservice.h")));
      QVERIFY(!text.contains(QStringLiteral("../qgis/qgisprojectservice.h")));
      QVERIFY(!text.contains(QStringLiteral("QtWidgets")));
    }
    // QGIS/GDAL 地图代数仍留在既有债面 TU；组件编排面不得成为新的直连面。
    QVERIFY(!implementation.contains(QRegularExpression(QStringLiteral("\\bQgs[A-Za-z0-9_]*"))));
    QVERIFY(!header.contains(QRegularExpression(QStringLiteral("\\bQgs[A-Za-z0-9_]*"))));
    QVERIFY(implementation.contains(
        QRegularExpression(QStringLiteral(R"(cb\.compute\s*=\s*\[compute\])"))));
    QVERIFY(!implementation.contains(
        QRegularExpression(QStringLiteral(R"(cb\.compute\s*=\s*\[[^\]]*\bthis\b[^\]]*\])"))));

    const QString debtAdapter = repoFile("src/workflow/mappingworkbench_compose.cpp");
    QVERIFY(debtAdapter.contains(QStringLiteral("MappingComposeService::computeCompose")));
    QVERIFY(debtAdapter.contains(QStringLiteral("paleo::qgis::composeRasterFromSources")));
    QVERIFY(!debtAdapter.contains(QStringLiteral("#include <qgs")));
    QVERIFY(!debtAdapter.contains(QRegularExpression(QStringLiteral("\\bQgs[A-Za-z0-9_]*"))));
    QVERIFY(!debtAdapter.contains(QStringLiteral("wireComposeService")));
    QVERIFY(!debtAdapter.contains(QStringLiteral("publishFactorAlias")));

    // 宿主 hook 装配留在无 Qgs 符号的 façade 适配 TU；外部 qgs*.h 只许留在
    // 上面的既有债面计算 TU。repo qgis/ 封装头通道本身不是散布违规。
    const QString hostAdapter = repoFile("src/workflow/mappingworkbench_composeadapter.cpp");
    QVERIFY(hostAdapter.contains(QStringLiteral("void MappingWorkbench::wireComposeService")));
    QVERIFY(hostAdapter.contains(
        QRegularExpression(QStringLiteral(R"(hooks\.compute\s*=\s*\[\s*\])"))));
    QVERIFY(hostAdapter.contains(QStringLiteral("instantiateRuntimeInfo")));
    QVERIFY(hostAdapter.contains(QStringLiteral("void MappingWorkbench::publishFactorAlias")));
    QVERIFY(!hostAdapter.contains(QStringLiteral("#include <qgs")));
    QVERIFY(!hostAdapter.contains(QStringLiteral("qobject_cast<Qgs")));
  }

  void unboundAndMissingHooksFailClosed() {
    const auto state = std::make_shared<ComposeHookState>();
    MappingComposeService service;
    service.setHooks(basicHooks(state));
    QString error;
    QVERIFY(service.compose(QStringLiteral("D61"), {QStringLiteral("factor.one")}, {}, &error).isEmpty());
    QVERIFY(error.contains(QStringLiteral("请先打开可写工程")));
    error.clear();
    QVERIFY(!service.startCompose(QStringLiteral("D61"), {QStringLiteral("factor.one")}, {}, &error, nullptr));
    QVERIFY(error.contains(QStringLiteral("请先打开可写工程")));
    QVERIFY(!service.busy());

    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    DataCatalog catalog;
    QVERIFY2(openProject(dir, catalog, &error), qPrintable(error));
    MappingComposeService missingHooks;
    missingHooks.bind(&catalog, dir.path());
    error.clear();
    QVERIFY(missingHooks.compose(QStringLiteral("D61"), {QStringLiteral("factor.one")}, {}, &error).isEmpty());
    QVERIFY(error.contains(QStringLiteral("综合编图工作流未绑定")));
    error.clear();
    QVERIFY(!missingHooks.startCompose(QStringLiteral("D61"), {QStringLiteral("factor.one")}, {}, &error, nullptr));
    QVERIFY(error.contains(QStringLiteral("综合编图工作流未绑定")));
  }

  void prepareFreezesOrderedInputsAndSchema() {
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    DataCatalog catalog;
    QString error;
    MappingComposeService service;
    const auto state = std::make_shared<ComposeHookState>();
    QVERIFY2(bindComposeFixture(&service, dir, catalog, state, &error), qPrintable(error));

    MappingComposeService::ComposeJob job;
    QVERIFY2(service.prepareCompose(QStringLiteral("D61"), {QStringLiteral("factor.one")},
                                    {{QStringLiteral("decision_note"), QStringLiteral("ordered fixture")}},
                                    job, &error),
             qPrintable(error));
    QCOMPARE(job.ids, QStringList{QStringLiteral("factor.one")});
    QCOMPARE(job.parents, (QStringList{QStringLiteral("input.v1"), QStringLiteral("schema.v1")}));
    QCOMPARE(job.facies.size(), 7);
    QCOMPARE(state->saveFaciesCalls.load(), 0);
    QCOMPARE(state->inputSnapshotCalls.load(), 1);
    QVERIFY(job.dir.startsWith(QDir::cleanPath(dir.path())));
    QVERIFY(job.outputPath.endsWith(QStringLiteral(".tif")));
    QVERIFY(job.outputPath.contains(QStringLiteral("/artifacts/staging/")));
    QCOMPARE(job.params.value(QStringLiteral("crs")).toString(), DataCatalog::localGridCrsWkt());
    QCOMPARE(job.params.value(QStringLiteral("decision_note")).toString(), QStringLiteral("ordered fixture"));

    QCOMPARE(job.sources.size(), 1);
    const QVariantMap frozen = job.sources.first().toMap();
    QCOMPARE(frozen.value(QStringLiteral("source")).toString(), declarationFor(QStringLiteral("factor.one")).source);
    QCOMPARE(frozen.value(QStringLiteral("type")).toString(), QStringLiteral("raster"));
    QCOMPARE(frozen.value(QStringLiteral("provider")).toString(), QStringLiteral("gdal"));
    QCOMPARE(frozen.value(QStringLiteral("crs")).toString(), QStringLiteral("test-crs"));
    QCOMPARE(frozen.value(QStringLiteral("continuous")).toBool(), true);

    const QVariantList ordered = job.params.value(QStringLiteral("ordered_inputs")).toList();
    QCOMPARE(ordered.size(), 1);
    QCOMPARE(ordered.first().toMap().value(QStringLiteral("version_id")).toString(),
             QStringLiteral("input.v1"));
    QCOMPARE(ordered.first().toMap().value(QStringLiteral("priority")).toInt(), 1);
  }

  void prepareRejectsDuplicateWrongHorizonAndFaciesMismatch() {
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    DataCatalog catalog;
    QString error;
    MappingComposeService service;
    const auto state = std::make_shared<ComposeHookState>();
    QVERIFY2(bindComposeFixture(&service, dir, catalog, state, &error), qPrintable(error));

    MappingComposeService::ComposeJob duplicate;
    QVERIFY(!service.prepareCompose(QStringLiteral("D61"),
                                    {QStringLiteral("factor.one"), QStringLiteral("factor.one")},
                                    {}, duplicate, &error));
    QVERIFY(error.contains(QStringLiteral("重复")));

    error.clear();
    MappingComposeService::ComposeJob wrongHorizon;
    QVERIFY(!service.prepareCompose(QStringLiteral("D62"), {QStringLiteral("factor.one")},
                                    {}, wrongHorizon, &error));
    QVERIFY(error.contains(QStringLiteral("horizon not ready")));

    // 非连续输入携带项目相 schema 时，prepare 必须发现 schema 漂移而不是把
    // 错分类静默烧进快照。
    error.clear();
    QVERIFY2(catalog.removeAsset(QStringLiteral("asset.input"), &error), qPrintable(error));
    QVERIFY2(addAsset(catalog, QStringLiteral("asset.input"), &error), qPrintable(error));
    const QVariantMap categoricalExtra{
        {QStringLiteral("kind"), QStringLiteral("facies_prediction")},
        {QStringLiteral("horizon"), QStringLiteral("D61")},
        {QStringLiteral("facies"), FaciesCatalog::defaults().mid(0, 2)}};
    QVERIFY2(addVersion(catalog, QStringLiteral("input.v1"), QStringLiteral("asset.input"),
                        2, categoricalExtra, &error),
             qPrintable(error));
    MappingComposeService::ComposeJob mismatch;
    QVERIFY(!service.prepareCompose(QStringLiteral("D61"), {QStringLiteral("prediction.one")},
                                    {}, mismatch, &error));
    QVERIFY(error.contains(QStringLiteral("输入三级相分类与当前层位定义不同")));
  }

  void syncComposePublishesReceiptGridProvenanceAndPolygonizes() {
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    DataCatalog catalog;
    QString error;
    MappingComposeService service;
    const auto state = std::make_shared<ComposeHookState>();
    QVERIFY2(bindComposeFixture(&service, dir, catalog, state, &error), qPrintable(error));

    const QVariantMap recompute{{QStringLiteral("recompute_of"), QStringLiteral("composed.old")},
                                {QStringLiteral("impact_run_id"), QStringLiteral("run.1")}};
    const QVariantMap params{{QStringLiteral("decision_note"), QStringLiteral("sync fixture")},
                             {QStringLiteral("recompute"), recompute}};
    const QString polygon = service.compose(QStringLiteral("D61"), {QStringLiteral("factor.one")},
                                            params, &error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QCOMPARE(polygon, QStringLiteral("polygon.fake"));
    QCOMPARE(state->computeCalls.load(), 1);
    QCOMPARE(state->recordCalls.load(), 1);
    QCOMPARE(state->polygonizeCalls.load(), 1);
    QCOMPARE(state->polygonizeInput, QStringLiteral("product.fake"));
    QCOMPARE(state->recordHorizon, QStringLiteral("D61"));
    QCOMPARE(state->recordTitle, QStringLiteral("D61 综合相图"));
    QCOMPARE(state->recordParents, (QStringList{QStringLiteral("input.v1"), QStringLiteral("schema.v1")}));
    QCOMPARE(state->recordFingerprint.sha256, QStringLiteral("fake-sha256"));

    const QVariantMap extra = state->recordExtra;
    QCOMPARE(extra.value(QStringLiteral("recompute_provenance")).toMap(), recompute);
    const QVariantMap storedParams = extra.value(QStringLiteral("algorithm_parameters")).toMap();
    QVERIFY(!storedParams.contains(QStringLiteral("recompute")));
    QCOMPARE(storedParams.value(QStringLiteral("decision_note")).toString(), QStringLiteral("sync fixture"));
    QVERIFY(storedParams.contains(QStringLiteral("ordered_inputs")));
    QCOMPARE(extra.value(QStringLiteral("crs")).toString(), DataCatalog::localGridCrsWkt());
    const QVariantMap grid = extra.value(QStringLiteral("compose_grid")).toMap();
    QCOMPARE(grid.value(QStringLiteral("cols")).toInt(), 2);
    QCOMPARE(grid.value(QStringLiteral("rows")).toInt(), 4);
    const QVariantMap receipt = extra.value(QStringLiteral("compose_receipts")).toMap();
    QCOMPARE(receipt.value(QStringLiteral("decided_cells")).toLongLong(), 7);
    QCOMPARE(receipt.value(QStringLiteral("total_cells")).toLongLong(), 8);
    const QVariantList receiptInputs = receipt.value(QStringLiteral("inputs")).toList();
    QCOMPARE(receiptInputs.size(), 1);
    QCOMPARE(receiptInputs.first().toMap().value(QStringLiteral("won_cells")).toLongLong(), 7);
    QCOMPARE(receiptInputs.first().toMap().value(QStringLiteral("version_id")).toString(),
             QStringLiteral("input.v1"));
    QVERIFY(!state->computeOutputPath.isEmpty());
    QVERIFY(!QFile::exists(state->computeOutputPath));
  }

  void syncComposePolygonizeFailureIsPartialFailureAfterSuccessfulCommit() {
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    DataCatalog catalog;
    QString error;
    MappingComposeService service;
    const auto state = std::make_shared<ComposeHookState>();
    QVERIFY2(bindComposeFixture(&service, dir, catalog, state, &error), qPrintable(error));
    state->polygonizeResult.clear();
    state->polygonizeError = QStringLiteral("manual polygonize exploded");

    const QString polygon = service.compose(QStringLiteral("D61"), {QStringLiteral("factor.one")},
                                            {}, &error);
    QVERIFY(polygon.isEmpty());
    QCOMPARE(state->recordCalls.load(), 1); // 编图版本已经登记，不能整次改判失败。
    QVERIFY(error.contains(QStringLiteral("综合相图已生成（product.fake）")));
    QVERIFY(error.contains(QStringLiteral("自动转面失败")));
    QVERIFY(error.contains(QStringLiteral("manual polygonize exploded")));
  }

  void commitRejectsStaleProjectBeforeRecordingWorkerFailure() {
    QTemporaryDir dirA;
    QTemporaryDir dirB;
    QVERIFY(dirA.isValid() && dirB.isValid());
    DataCatalog catalogA;
    DataCatalog catalogB;
    QString error;
    QVERIFY2(openProject(dirA, catalogA, &error), qPrintable(error));
    QVERIFY2(openProject(dirB, catalogB, &error), qPrintable(error));
    QVERIFY2(addComposeCatalogFixture(catalogA, &error), qPrintable(error));
    QVERIFY2(addComposeCatalogFixture(catalogB, &error), qPrintable(error));

    MappingComposeService service;
    const auto state = std::make_shared<ComposeHookState>();
    service.setHooks(basicHooks(state));
    service.bind(&catalogA, dirA.path());
    MappingComposeService::ComposeJob job;
    QVERIFY2(service.prepareCompose(QStringLiteral("D61"), {QStringLiteral("factor.one")},
                                    {}, job, &error),
             qPrintable(error));
    job.error = QStringLiteral("worker exploded");

    service.bind(&catalogB, dirB.path());
    error.clear();
    QVERIFY(!service.commitCompose(job, &error));
    QVERIFY(error.contains(QStringLiteral("工程已切换")));
    QVERIFY(!error.contains(QStringLiteral("worker exploded")));
    QCOMPARE(state->recordCalls.load(), 0);
  }

  void commitRequiresLiveInputVersions() {
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    DataCatalog catalog;
    QString error;
    MappingComposeService service;
    const auto state = std::make_shared<ComposeHookState>();
    QVERIFY2(bindComposeFixture(&service, dir, catalog, state, &error), qPrintable(error));

    MappingComposeService::ComposeJob job;
    QVERIFY2(service.prepareCompose(QStringLiteral("D61"), {QStringLiteral("factor.one")},
                                    {}, job, &error),
             qPrintable(error));
    job.fingerprint.path = job.outputPath;
    job.fingerprint.sha256 = QStringLiteral("fake-sha256");
    job.fingerprint.size = 17;
    job.parents = {QStringLiteral("missing.version"), QStringLiteral("schema.v1")};
    QVERIFY(!service.commitCompose(job, &error));
    QVERIFY(error.contains(QStringLiteral("输入已删除，综合编图结果已丢弃")));
    QCOMPARE(state->recordCalls.load(), 0);
  }

  void asyncComposeBusyMutexRebindCancelsAndProjectCanRecover() {
    QTemporaryDir dirA;
    QTemporaryDir dirB;
    QVERIFY(dirA.isValid() && dirB.isValid());
    DataCatalog catalogA;
    DataCatalog catalogB;
    QString error;
    QVERIFY2(openProject(dirA, catalogA, &error), qPrintable(error));
    QVERIFY2(openProject(dirB, catalogB, &error), qPrintable(error));
    QVERIFY2(addComposeCatalogFixture(catalogA, &error), qPrintable(error));
    QVERIFY2(addComposeCatalogFixture(catalogB, &error), qPrintable(error));

    PaleoTaskService tasks;
    tasks.setMaxWorkerThreads(1);
    MappingComposeService service;
    const auto state = std::make_shared<ComposeHookState>();
    state->computeBlocks = true;
    service.setHooks(basicHooks(state));
    service.bind(&catalogA, dirA.path());
    QSignalSpy errorSpy(&service, &MappingComposeService::errorOccurred);

    QVERIFY2(service.startCompose(QStringLiteral("D61"), {QStringLiteral("factor.one")},
                                  {}, &error, &tasks),
             qPrintable(error));
    QTRY_VERIFY_WITH_TIMEOUT(state->computeEntered.load(), 10000);
    QCOMPARE(tasks.tasks().size(), 1);
    QPointer<PaleoTask> firstTask = tasks.tasks().last();
    QVERIFY(firstTask);
    QVERIFY(service.busy());

    error.clear();
    QVERIFY(!service.startCompose(QStringLiteral("D61"), {QStringLiteral("factor.one")},
                                  {}, &error, &tasks));
    QVERIFY(error.contains(QStringLiteral("已有综合编图任务")));

    service.bind(&catalogB, dirB.path());
    QVERIFY(!firstTask.isNull());
    QTRY_VERIFY_WITH_TIMEOUT(firstTask->isFinished(), 10000);
    QCOMPARE(firstTask->state(), PaleoTask::State::Cancelled);
    QCOMPARE(state->recordCalls.load(), 0);
    QCOMPARE(errorSpy.size(), 0); // 取消/陈旧不入 commit，不报用户错误。
    QTRY_VERIFY_WITH_TIMEOUT(!service.busy(), 10000);

    // 新工程绑定后可恢复：同一代组件仍接受新任务，且 publish 走 owner commit。
    state->computeBlocks = false;
    error.clear();
    QVERIFY2(service.startCompose(QStringLiteral("D61"), {QStringLiteral("factor.one")},
                                  {}, &error, &tasks),
             qPrintable(error));
    QTRY_VERIFY_WITH_TIMEOUT(state->recordCalls.load() == 1, 10000);
    QCOMPARE(errorSpy.size(), 0);
    QCOMPARE(state->startPolygonizeCalls.load(), 1);
  }

  void asyncWorkerFailureEmitsErrorAndCleanupRemovesOutput() {
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    DataCatalog catalog;
    QString error;
    PaleoTaskService tasks;
    tasks.setMaxWorkerThreads(1);
    MappingComposeService service;
    const auto state = std::make_shared<ComposeHookState>();
    state->computeResult = false;
    state->computeError = QStringLiteral("worker exploded");
    QVERIFY2(bindComposeFixture(&service, dir, catalog, state, &error), qPrintable(error));

    QSignalSpy errorSpy(&service, &MappingComposeService::errorOccurred);
    QVERIFY2(service.startCompose(QStringLiteral("D61"), {QStringLiteral("factor.one")},
                                  {}, &error, &tasks),
             qPrintable(error));
    QTRY_VERIFY_WITH_TIMEOUT(errorSpy.size() == 1, 10000);
    QVERIFY(errorSpy.at(0).at(0).toString().contains(QStringLiteral("worker exploded")));
    QCOMPARE(state->recordCalls.load(), 0);
    QVERIFY(!state->computeOutputPath.isEmpty());
    QTRY_VERIFY_WITH_TIMEOUT(!QFile::exists(state->computeOutputPath), 10000);
    QTRY_VERIFY_WITH_TIMEOUT(!service.busy(), 10000);
  }

  void asyncCommitSuccessPolygonizeStartFailureIsOnlyPartialError() {
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    DataCatalog catalog;
    QString error;
    PaleoTaskService tasks;
    tasks.setMaxWorkerThreads(1);
    MappingComposeService service;
    const auto state = std::make_shared<ComposeHookState>();
    state->startPolygonizeResult = false;
    QVERIFY2(bindComposeFixture(&service, dir, catalog, state, &error), qPrintable(error));

    QSignalSpy errorSpy(&service, &MappingComposeService::errorOccurred);
    QVERIFY2(service.startCompose(QStringLiteral("D61"), {QStringLiteral("factor.one")},
                                  {}, &error, &tasks),
             qPrintable(error));
    QTRY_VERIFY_WITH_TIMEOUT(errorSpy.size() == 1, 10000);
    QCOMPARE(state->recordCalls.load(), 1); // commit 仍算成功，只是下游转面未启动。
    QCOMPARE(state->startPolygonizeCalls.load(), 1);
    QCOMPARE(state->startPolygonizeInput, QStringLiteral("product.fake"));
    const QString message = errorSpy.at(0).at(0).toString();
    QVERIFY(message.contains(QStringLiteral("综合相图已生成（product.fake）")));
    QVERIFY(message.contains(QStringLiteral("自动转面未启动")));
    QVERIFY(message.contains(QStringLiteral("start polygonize failed")));
    QVERIFY(!QFile::exists(state->computeOutputPath));
  }

  void asyncCatalogDestructionMakesCommitStaleWithoutRecord() {
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    PaleoTaskService tasks;
    tasks.setMaxWorkerThreads(1);
    MappingComposeService service;
    const auto state = std::make_shared<ComposeHookState>();
    state->computeBlocks = true;
    service.setHooks(basicHooks(state));
    QSignalSpy errorSpy(&service, &MappingComposeService::errorOccurred);
    QPointer<PaleoTask> task;
    {
      DataCatalog catalog;
      QString error;
      QVERIFY2(openProject(dir, catalog, &error), qPrintable(error));
      QVERIFY2(addComposeCatalogFixture(catalog, &error), qPrintable(error));
      service.bind(&catalog, dir.path());
      QVERIFY2(service.startCompose(QStringLiteral("D61"), {QStringLiteral("factor.one")},
                                    {}, &error, &tasks),
               qPrintable(error));
      QTRY_VERIFY_WITH_TIMEOUT(state->computeEntered.load(), 10000);
      QCOMPARE(tasks.tasks().size(), 1);
      task = tasks.tasks().last();
      QVERIFY(task);
    } // catalog 销毁：commit 必须经 CatalogQuery weak 边界判过期，不写旧工程。

    state->computeBlocks = false;
    QVERIFY(!task.isNull());
    QTRY_VERIFY_WITH_TIMEOUT(task->isFinished(), 10000);
    QTRY_VERIFY_WITH_TIMEOUT(errorSpy.size() == 1, 10000);
    QVERIFY(errorSpy.at(0).at(0).toString().contains(QStringLiteral("工程已切换")));
    QCOMPARE(state->recordCalls.load(), 0);
    QVERIFY(!QFile::exists(state->computeOutputPath));
  }

  void destructionWithQueuedJobCancelsWithoutDanglingRunner() {
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    DataCatalog catalog;
    QString error;
    QVERIFY2(openProject(dir, catalog, &error), qPrintable(error));
    QVERIFY2(addComposeCatalogFixture(catalog, &error), qPrintable(error));
    PaleoTaskService tasks;
    tasks.setMaxWorkerThreads(1);
    const auto state = std::make_shared<ComposeHookState>();
    state->computeBlocks = true;
    QPointer<PaleoTask> task;
    {
      auto service = std::make_unique<MappingComposeService>();
      service->setHooks(basicHooks(state));
      service->bind(&catalog, dir.path());
      QVERIFY2(service->startCompose(QStringLiteral("D61"), {QStringLiteral("factor.one")},
                                   {}, &error, &tasks),
               qPrintable(error));
      QTRY_VERIFY_WITH_TIMEOUT(state->computeEntered.load(), 10000);
      QCOMPARE(tasks.tasks().size(), 1);
      task = tasks.tasks().last();
      QVERIFY(task);
    } // 析构请求取消；worker 捕获的是 compute hook 值，不捕获裸组件。

    QVERIFY(!task.isNull());
    QTRY_VERIFY_WITH_TIMEOUT(task->isFinished(), 10000);
    QCOMPARE(task->state(), PaleoTask::State::Cancelled);
    QCOMPARE(state->recordCalls.load(), 0);
  }
};

PALEO_QTEST_MAIN(TestMappingComposeService)
#include "tst_mappingcomposeservice.moc"

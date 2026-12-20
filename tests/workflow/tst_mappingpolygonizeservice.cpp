// 层：测试壳
// 窄依赖测试：#978 批 6 相栅格转面组件契约。验证 prepare 冻结、commit 谱系/
// raw cluster 元数据、同步失败清理、异步单槽互斥、rebind/析构取消与工程销毁
// 过期；worker 地图代数经 compute hook 注入，测试不启动 QGIS、不实例化地图图层。
#include "../src/workflow/mappingpolygonizeservice.h"
#include "../src/catalog/datacatalog.h"
#include "../src/services/paleotaskservice.h"
#include "../src/services/synctaskexecutor.h"

#include <QtTest>
#include "../support/paleo_qtest_batch.h"
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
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

paleo::VoidResult okVoid() {
  return paleo::VoidResult::ok(paleo::Unit{});
}

template <typename T>
paleo::Result<T> valueFailure(const QString &message) {
  return paleo::Result<T>::error(QStringLiteral("mapping_polygonize_failed"), message);
}

paleo::VoidResult voidFailure(const QString &message) {
  return paleo::VoidResult::error(QStringLiteral("mapping_polygonize_failed"), message);
}

bool legacyBool(const paleo::VoidResult &result, QString *error) {
  if (!result && error)
    *error = result.message();
  return result.hasValue();
}

bool prepareLegacy(MappingPolygonizeService &service, const QString &layerId,
                   MappingPolygonizeService::PolygonizeJob *job, QString *error) {
  return legacyBool(service.preparePolygonize(layerId, job), error);
}

bool commitLegacy(MappingPolygonizeService &service,
                  MappingPolygonizeService::PolygonizeJob &job, QString *error) {
  return legacyBool(service.commitPolygonize(job), error);
}

QString polygonizeLegacy(MappingPolygonizeService &service, const QString &layerId,
                         QString *error) {
  const auto result = service.polygonize(layerId);
  if (!result) {
    if (error)
      *error = result.message();
    return {};
  }
  return result.value();
}

bool startLegacy(MappingPolygonizeService &service, const QString &layerId,
                 QString *error, PaleoTaskService *tasks) {
  return legacyBool(service.startPolygonize(layerId, tasks), error);
}

QVariantList testSchema() {
  return QVariantList{
      QVariantMap{{"code", 1}, {"name", QStringLiteral("河道")},
                  {"color", QStringLiteral("#aa0000")}},
      QVariantMap{{"code", 2}, {"name", QStringLiteral("席状砂")},
                  {"color", QStringLiteral("#00aa00")}},
      QVariantMap{{"code", 3}, {"name", QStringLiteral("泥岩")},
                  {"color", QStringLiteral("#0000aa")}}};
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
                const QVariantMap &extra, const QString &path, QString *error,
                const QString &sha256 = {}) {
  CatalogVersion version;
  version.id = id;
  version.assetId = assetId;
  version.stage = QStringLiteral("DERIVED");
  version.versionNumber = 1;
  version.managed = false;
  version.path = path;
  version.fileName = QFileInfo(path).fileName();
  version.sha256 = sha256;
  version.extra = extra;
  return catalog.addVersion(version, error);
}

bool addPolygonizeCatalogFixture(DataCatalog &catalog, const QString &projectDir,
                                 QString *error) {
  if (!addAsset(catalog, QStringLiteral("asset.input"), error) ||
      !addAsset(catalog, QStringLiteral("asset.raw"), error) ||
      !addAsset(catalog, QStringLiteral("asset.factor"), error) ||
      !addAsset(catalog, QStringLiteral("asset.cartographic"), error))
    return false;
  const QVariantMap inputExtra{
      {QStringLiteral("kind"), QStringLiteral("seismic_prediction")},
      {QStringLiteral("horizon"), QStringLiteral("D61")},
      {QStringLiteral("facies"), testSchema()},
      {QStringLiteral("thresholds"), QVariantList{10.0, 20.0}},
      {QStringLiteral("mock"), false}};
  const QVariantMap rawExtra{
      {QStringLiteral("kind"), QStringLiteral("seismic_clusters")},
      {QStringLiteral("horizon"), QStringLiteral("D61")},
      {QStringLiteral("cluster_ids"), QVariantList{1, 2, 3}},
      {QStringLiteral("unitSelection"), QVariantMap{{"key", QStringLiteral("unit-1")}}}};
  const QVariantMap factorExtra{
      {QStringLiteral("kind"), QStringLiteral("single_factor_raster")},
      {QStringLiteral("horizon"), QStringLiteral("D61")},
      {QStringLiteral("thresholds"), QVariantList{10.0, 20.0}}};
  const QVariantMap cartographicExtra{
      {QStringLiteral("kind"), QStringLiteral("single_factor_cartographic_work")},
      {QStringLiteral("horizon"), QStringLiteral("D61")}};
  return addVersion(catalog, QStringLiteral("input.v1"), QStringLiteral("asset.input"),
                    inputExtra, projectDir + QStringLiteral("/input.tif"), error) &&
         addVersion(catalog, QStringLiteral("raw.v1"), QStringLiteral("asset.raw"),
                    rawExtra, projectDir + QStringLiteral("/raw-clusters.tif"), error,
                    QStringLiteral("raw-cluster-sha")) &&
         addVersion(catalog, QStringLiteral("factor.v1"), QStringLiteral("asset.factor"),
                    factorExtra, projectDir + QStringLiteral("/factor.tif"), error) &&
         addVersion(catalog, QStringLiteral("cartographic.v1"),
                    QStringLiteral("asset.cartographic"), cartographicExtra,
                    projectDir + QStringLiteral("/cartographic.tif"), error);
}

struct HookState {
  std::atomic_int readyCalls{0};
  std::atomic_int snapshotCalls{0};
  std::atomic_int ensureCalls{0};
  std::atomic_int faciesCalls{0};
  std::atomic_int computeCalls{0};
  std::atomic_int recordCalls{0};

  std::atomic_bool computeBlocks{false};
  std::atomic_bool computeEntered{false};
  bool computeResult = true;
  bool createOutput = true;
  bool createSidecars = false;
  QString computeError;
  QString computeOutputPath;

  QString declarationType = QStringLiteral("raster");
  QString declarationHorizon = QStringLiteral("D61");
  QString snapshotUri = QStringLiteral("/frozen/input.tif");
  QString snapshotCrs = QStringLiteral("test-crs");

  QString recordPath;
  QString recordHorizon;
  QString recordKind;
  QString recordTitle;
  QString recordSuffix;
  QStringList recordParents;
  QVariantMap recordExtra;
  DerivedFileFingerprint recordFingerprint;
  QString recordProductId = QStringLiteral("product.fake");
  bool recordSucceeds = true;
  QString recordError = QStringLiteral("record failed");
};

LayerDeclaration declarationFor(const QString &id, const HookState &state) {
  LayerDeclaration declaration;
  declaration.layerId = id;
  declaration.horizon = state.declarationHorizon;
  declaration.type = state.declarationType;
  declaration.source = QStringLiteral("/declared/%1.tif").arg(id);
  declaration.group = QStringLiteral("02_Prediction");
  declaration.title = id == QLatin1String("raw.one")
                          ? QStringLiteral("聚类栅格")
                          : QStringLiteral("预测栅格");
  return declaration;
}

MappingPolygonizeService::Hooks basicHooks(const std::shared_ptr<HookState> &state) {
  MappingPolygonizeService::Hooks hooks;
  hooks.ready = [state](const QString &horizon) {
    ++state->readyCalls;
    if (horizon == QStringLiteral("D61")) return okVoid();
    return voidFailure(QStringLiteral("horizon not ready"));
  };
  hooks.declaration = [state](const QString &id) {
    return declarationFor(id, *state);
  };
  hooks.rasterSnapshot = [state](const QString &)
      -> paleo::Result<MappingPolygonizeService::RasterSnapshot> {
    ++state->snapshotCalls;
    MappingPolygonizeService::RasterSnapshot snapshot;
    snapshot.sourceUri = state->snapshotUri;
    snapshot.crsWkt = state->snapshotCrs;
    return paleo::Result<MappingPolygonizeService::RasterSnapshot>::ok(snapshot);
  };
  hooks.facies = [state](const QString &) {
    ++state->faciesCalls;
    return testSchema();
  };
  hooks.ensureInputVersion = [state](const QString &layerId) {
    ++state->ensureCalls;
    if (layerId == QLatin1String("raw.one"))
      return paleo::Result<QString>::ok(QStringLiteral("raw.v1"));
    if (layerId == QLatin1String("factor.one"))
      return paleo::Result<QString>::ok(QStringLiteral("factor.v1"));
    if (layerId == QLatin1String("cartographic.one"))
      return paleo::Result<QString>::ok(QStringLiteral("cartographic.v1"));
    return paleo::Result<QString>::ok(QStringLiteral("input.v1"));
  };
  hooks.compute = [state](MappingPolygonizeService::PolygonizeJob &job,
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
      output.write("fake polygon output");
      output.close();
      if (state->createSidecars) {
        for (const char *suffix : {"-wal", "-shm", "-journal"}) {
          QFile sidecar(job.outputPath + QString::fromLatin1(suffix));
          if (!sidecar.open(QIODevice::WriteOnly)) {
            job.error = QStringLiteral("fake sidecar open failed");
            return false;
          }
          sidecar.write("sidecar");
        }
      }
    }
    job.provenance = QVariantMap{{QStringLiteral("smooth"), 1},
                                 {QStringLiteral("min_cells"), 4}};
    job.fingerprint.path = job.outputPath;
    job.fingerprint.sha256 = QStringLiteral("fake-output-sha");
    job.fingerprint.size = 19;
    job.fingerprint.modified = QDateTime::fromMSecsSinceEpoch(123456789);
    if (!state->computeError.isEmpty()) job.error = state->computeError;
    return state->computeResult;
  };
  hooks.record = [state](const QString &path, const QString &horizon,
                         const QString &kind, const QString &title,
                         const QStringList &parents, const QVariantMap &extra,
                         const QString &suffix,
                         const DerivedFileFingerprint &fingerprint) {
    ++state->recordCalls;
    state->recordPath = path;
    state->recordHorizon = horizon;
    state->recordKind = kind;
    state->recordTitle = title;
    state->recordParents = parents;
    state->recordExtra = extra;
    state->recordSuffix = suffix;
    state->recordFingerprint = fingerprint;
    if (!state->recordSucceeds)
      return valueFailure<QString>(state->recordError);
    // 生产 record hook 在指纹校验后把 staging 文件 rename 到受管产物路径。
    // fake hook 复现这个所有权转移，避免把发布成功误测成 staging 泄漏。
    if (QFile::exists(path)) {
      const QString published = path + QStringLiteral(".published");
      QFile::remove(published);
      QFile::rename(path, published);
    }
    return paleo::Result<QString>::ok(state->recordProductId);
  };
  return hooks;
}

bool bindPolygonizeFixture(MappingPolygonizeService *service, QTemporaryDir &dir,
                           DataCatalog &catalog,
                           const std::shared_ptr<HookState> &state,
                           QString *error) {
  if (!openProject(dir, catalog, error) ||
      !addPolygonizeCatalogFixture(catalog, dir.path(), error))
    return false;
  service->setHooks(basicHooks(state));
  service->bind(&catalog, dir.path());
  return true;
}

} // namespace

class TestMappingPolygonizeService : public QObject {
  Q_OBJECT
private slots:
  void componentBoundaryKeepsHeavyHostsOut() {
    const QString header = repoFile("src/workflow/mappingpolygonizeservice.h");
    const QString implementation = repoFile("src/workflow/mappingpolygonizeservice.cpp");
    QVERIFY2(!header.isEmpty() && !implementation.isEmpty(), "component sources unreadable");
    for (const QString &text : {header, implementation}) {
      QVERIFY(!text.contains(QStringLiteral("#include \"mappingworkbench.h\"")));
      QVERIFY(!text.contains(QStringLiteral("../qgis/qgislayerservice.h")));
      QVERIFY(!text.contains(QStringLiteral("../qgis/qgisprojectservice.h")));
      QVERIFY(!text.contains(QStringLiteral("QtWidgets")));
      QVERIFY(!text.contains(QRegularExpression(QStringLiteral("\\bQgs[A-Za-z0-9_]*"))));
    }
    QVERIFY(implementation.contains(QStringLiteral("cb.compute = [compute]")));
    QVERIFY(!implementation.contains(QStringLiteral("cb.compute = [this]")));

    const QString debtCompute = repoFile("src/workflow/mappingworkbench_polygonize.cpp");
    QVERIFY(debtCompute.contains(QStringLiteral("MappingPolygonizeService::computePolygonize")));
    QVERIFY(debtCompute.contains(QStringLiteral("paleo::qgis::runFaciesPolygonize")));
    QVERIFY(!debtCompute.contains(QStringLiteral("#include <qgs")));
    QVERIFY(!debtCompute.contains(QRegularExpression(QStringLiteral("\\bQgs[A-Za-z0-9_]*"))));
    QVERIFY(!debtCompute.contains(QStringLiteral("preparePolygonize")));
    QVERIFY(!debtCompute.contains(QStringLiteral("wirePolygonizeService")));

    const QString hostAdapter = repoFile("src/workflow/mappingworkbench_polygonizeadapter.cpp");
    QVERIFY(hostAdapter.contains(QStringLiteral("void MappingWorkbench::wirePolygonizeService")));
    QVERIFY(hostAdapter.contains(QStringLiteral("instantiateRuntimeInfo")));
    QVERIFY(!header.contains(QStringLiteral("QString *error")));
    QVERIFY(hostAdapter.contains(QStringLiteral("hooks.compute = [processing]")));
    QVERIFY(!hostAdapter.contains(QStringLiteral("#include <qgs")));
    QVERIFY(!hostAdapter.contains(QStringLiteral("qobject_cast<Qgs")));
  }

  void unboundAndMissingHooksFailClosed() {
    const auto state = std::make_shared<HookState>();
    MappingPolygonizeService service;
    service.setHooks(basicHooks(state));
    QString error;
    const auto unbound = service.polygonize(QStringLiteral("prediction.one"));
    QVERIFY(!unbound);
    QCOMPARE(unbound.code(), QStringLiteral("catalog_not_open"));
    QCOMPARE(unbound.context().value(QStringLiteral("operation")).toString(),
             QStringLiteral("preparePolygonize"));
    QCOMPARE(unbound.context().value(QStringLiteral("stage")).toString(),
             QStringLiteral("catalog"));
    error = unbound.message();
    QVERIFY(error.contains(QStringLiteral("请先打开可写工程")));
    QVERIFY(!service.busy());

    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    DataCatalog catalog;
    QVERIFY2(openProject(dir, catalog, &error), qPrintable(error));
    QVERIFY2(addPolygonizeCatalogFixture(catalog, dir.path(), &error), qPrintable(error));
    MappingPolygonizeService missingHooks;
    missingHooks.bind(&catalog, dir.path());
    MappingPolygonizeService::PolygonizeJob missingJob;
    const auto missingPrepare = missingHooks.preparePolygonize(
        QStringLiteral("prediction.one"), &missingJob);
    QVERIFY(!missingPrepare);
    QCOMPARE(missingPrepare.code(), QStringLiteral("mapping_polygonize_unavailable"));
    QCOMPARE(missingPrepare.context().value(QStringLiteral("stage")).toString(),
             QStringLiteral("hooks"));
    error.clear();
    QVERIFY(polygonizeLegacy(missingHooks, QStringLiteral("prediction.one"), &error).isEmpty());
    QVERIFY(error.contains(QStringLiteral("相栅格转面工作流未绑定")));
    error.clear();
    QVERIFY(!startLegacy(missingHooks, QStringLiteral("prediction.one"), &error, nullptr));
    QVERIFY(error.contains(paleo::tasks::missingExecutor().message));

    // prepare 只需要自己的五个查询 hook；record/compute 分别是 commit/worker
    // 能力，不提前把三段式第一段误判成未绑定。
    MappingPolygonizeService prepareOnly;
    auto hooks = basicHooks(state);
    hooks.record = nullptr;
    hooks.compute = nullptr;
    prepareOnly.setHooks(hooks);
    prepareOnly.bind(&catalog, dir.path());
    MappingPolygonizeService::PolygonizeJob job;
    error.clear();
    QVERIFY2(prepareLegacy(prepareOnly, QStringLiteral("prediction.one"), &job, &error),
             qPrintable(error));
    const auto missingCompute = prepareOnly.polygonize(QStringLiteral("prediction.one"));
    QVERIFY(!missingCompute);
    QCOMPARE(missingCompute.code(), QStringLiteral("mapping_polygonize_unavailable"));
    QCOMPARE(missingCompute.context().value(QStringLiteral("stage")).toString(),
             QStringLiteral("hooks"));
    const auto missingRecord = prepareOnly.commitPolygonize(job);
    QVERIFY(!missingRecord);
    QCOMPARE(missingRecord.code(), QStringLiteral("mapping_polygonize_unavailable"));
    QCOMPARE(missingRecord.context().value(QStringLiteral("stage")).toString(),
             QStringLiteral("hooks"));
  }

  void hostHookFailureCodeAndContextPropagate() {
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    DataCatalog catalog;
    QString error;
    QVERIFY2(openProject(dir, catalog, &error), qPrintable(error));
    QVERIFY2(addPolygonizeCatalogFixture(catalog, dir.path(), &error), qPrintable(error));
    const auto state = std::make_shared<HookState>();
    auto hooks = basicHooks(state);
    hooks.ready = [](const QString &) {
      return paleo::VoidResult::error(
          QStringLiteral("custom_ready_failed"), QStringLiteral("ready exploded"),
          QVariantMap{{QStringLiteral("operation"), QStringLiteral("preparePolygonize")},
                      {QStringLiteral("stage"), QStringLiteral("ready")},
                      {QStringLiteral("probe"), 7}});
    };
    MappingPolygonizeService service;
    service.setHooks(hooks);
    service.bind(&catalog, dir.path());

    MappingPolygonizeService::PolygonizeJob job;
    const auto result = service.preparePolygonize(QStringLiteral("prediction.one"), &job);
    QVERIFY(!result);
    QCOMPARE(result.code(), QStringLiteral("custom_ready_failed"));
    QCOMPARE(result.message(), QStringLiteral("ready exploded"));
    QCOMPARE(result.context().value(QStringLiteral("probe")).toInt(), 7);
    QCOMPARE(state->snapshotCalls.load(), 0);
  }

  void prepareFreezesRasterInputAndValueRanges() {
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    DataCatalog catalog;
    QString error;
    MappingPolygonizeService service;
    const auto state = std::make_shared<HookState>();
    QVERIFY2(bindPolygonizeFixture(&service, dir, catalog, state, &error), qPrintable(error));

    MappingPolygonizeService::PolygonizeJob job;
    QVERIFY2(prepareLegacy(service, QStringLiteral("prediction.one"), &job, &error),
             qPrintable(error));
    QCOMPARE(job.sourceLayerId, QStringLiteral("prediction.one"));
    QCOMPARE(job.horizon, QStringLiteral("D61"));
    QCOMPARE(job.title, QStringLiteral("预测栅格"));
    QCOMPARE(job.rasterUri, QStringLiteral("/frozen/input.tif"));
    QCOMPARE(job.crsWkt, QStringLiteral("test-crs"));
    QCOMPARE(job.parent, QStringLiteral("input.v1"));
    QVERIFY(!job.rawClusters);
    QCOMPARE(job.facies.size(), 3);
    QVERIFY(job.outputPath.contains(QStringLiteral("/artifacts/staging/")));
    QVERIFY(job.outputPath.endsWith(QStringLiteral(".gpkg")));
    QVERIFY(job.catalog);
    QCOMPARE(job.generation, quint64(1));
    QCOMPARE(state->snapshotCalls.load(), 1);
    QCOMPARE(state->ensureCalls.load(), 1);
    QCOMPARE(state->faciesCalls.load(), 1); // 旧实现的 value(key, facies(...)) 会先求回退值；保持该调用口径。

    const QJsonObject ranges = QJsonDocument::fromJson(job.valueRanges.toUtf8()).object();
    QVERIFY(ranges.contains(QStringLiteral("1")));
    QVERIFY(ranges.value(QStringLiteral("1")).toArray().first().isNull());
    QCOMPARE(ranges.value(QStringLiteral("1")).toArray().at(1).toDouble(), 10.0);
    QCOMPARE(ranges.value(QStringLiteral("2")).toArray().at(0).toDouble(), 10.0);
    QCOMPARE(ranges.value(QStringLiteral("2")).toArray().at(1).toDouble(), 20.0);
    QCOMPARE(ranges.value(QStringLiteral("3")).toArray().at(0).toDouble(), 20.0);
    QVERIFY(ranges.value(QStringLiteral("3")).toArray().at(1).isNull());
  }

  void prepareRejectsVectorContinuousAndCartographicInputs() {
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    DataCatalog catalog;
    QString error;
    MappingPolygonizeService service;
    const auto state = std::make_shared<HookState>();
    QVERIFY2(bindPolygonizeFixture(&service, dir, catalog, state, &error), qPrintable(error));

    state->declarationType = QStringLiteral("vector");
    MappingPolygonizeService::PolygonizeJob job;
    const auto vectorInput = service.preparePolygonize(QStringLiteral("prediction.one"), &job);
    QVERIFY(!vectorInput);
    QCOMPARE(vectorInput.code(), QStringLiteral("mapping_polygonize_invalid_argument"));
    QCOMPARE(vectorInput.context().value(QStringLiteral("stage")).toString(),
             QStringLiteral("declaration"));
    error = vectorInput.message();
    QVERIFY(error.contains(QStringLiteral("栅格转面需要选择相栅格")));

    state->declarationType = QStringLiteral("raster");
    error.clear();
    QVERIFY(!prepareLegacy(service, QStringLiteral("factor.one"), &job, &error));
    QVERIFY(error.contains(QStringLiteral("连续单因素须先按阈值分相")));

    error.clear();
    QVERIFY(!prepareLegacy(service, QStringLiteral("cartographic.one"), &job, &error));
    QVERIFY(error.contains(QStringLiteral("解释性制图工作场不能参与分相或转面")));
  }

  void prepareRawClusterUsesRegisteredBytesAndSha() {
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    DataCatalog catalog;
    QString error;
    MappingPolygonizeService service;
    const auto state = std::make_shared<HookState>();
    QVERIFY2(bindPolygonizeFixture(&service, dir, catalog, state, &error), qPrintable(error));

    MappingPolygonizeService::PolygonizeJob job;
    QVERIFY2(prepareLegacy(service, QStringLiteral("raw.one"), &job, &error),
             qPrintable(error));
    QVERIFY(job.rawClusters);
    QCOMPARE(job.rasterUri, dir.path() + QStringLiteral("/raw-clusters.tif"));
    QCOMPARE(job.rawClusterSha256, QStringLiteral("raw-cluster-sha"));
    QVERIFY(job.facies.isEmpty());
  }

  void syncPolygonizePublishesFaciesPolygonsAndCleansStaging() {
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    DataCatalog catalog;
    QString error;
    MappingPolygonizeService service;
    const auto state = std::make_shared<HookState>();
    QVERIFY2(bindPolygonizeFixture(&service, dir, catalog, state, &error), qPrintable(error));

    const QString product = polygonizeLegacy(service, QStringLiteral("prediction.one"), &error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QCOMPARE(product, QStringLiteral("product.fake"));
    QCOMPARE(state->computeCalls.load(), 1);
    QCOMPARE(state->recordCalls.load(), 1);
    QCOMPARE(state->recordKind, QStringLiteral("facies_polygons"));
    QCOMPARE(state->recordTitle, QStringLiteral("预测栅格 相面"));
    QCOMPARE(state->recordSuffix, QStringLiteral("|layername=facies_polygons"));
    QCOMPARE(state->recordParents, QStringList{QStringLiteral("input.v1")});
    QCOMPARE(state->recordFingerprint.sha256, QStringLiteral("fake-output-sha"));
    const QVariantMap extra = state->recordExtra;
    QCOMPARE(extra.value(QStringLiteral("method")).toString(),
             QStringLiteral("paleo:paleo_facies_polygonize"));
    QCOMPARE(extra.value(QStringLiteral("source_layer")).toString(),
             QStringLiteral("prediction.one"));
    QCOMPARE(extra.value(QStringLiteral("prediction_family")).toString(),
             QStringLiteral("seismic"));
    QCOMPARE(extra.value(QStringLiteral("source_prediction_version")).toString(),
             QStringLiteral("input.v1"));
    QVERIFY(extra.value(QStringLiteral("polygonize_provenance")).toMap().contains(QStringLiteral("smooth")));
    QVERIFY(!state->computeOutputPath.isEmpty());
    QVERIFY(!QFile::exists(state->computeOutputPath));
  }

  void syncRawClusterPublishesClusterPatchMetadata() {
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    DataCatalog catalog;
    QString error;
    MappingPolygonizeService service;
    const auto state = std::make_shared<HookState>();
    QVERIFY2(bindPolygonizeFixture(&service, dir, catalog, state, &error), qPrintable(error));

    const QString product = polygonizeLegacy(service, QStringLiteral("raw.one"), &error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QCOMPARE(product, QStringLiteral("product.fake"));
    QCOMPARE(state->recordKind, QStringLiteral("seismic_cluster_patches"));
    QCOMPARE(state->recordTitle, QStringLiteral("聚类栅格 · 聚类面"));
    QCOMPARE(state->recordSuffix, QStringLiteral("|layername=cluster_patches"));
    const QVariantMap extra = state->recordExtra;
    QCOMPARE(extra.value(QStringLiteral("cluster_raster_version")).toString(),
             QStringLiteral("raw.v1"));
    QCOMPARE(extra.value(QStringLiteral("cluster_ids")).toList().size(), 3);
    QCOMPARE(extra.value(QStringLiteral("method")).toString(),
             QStringLiteral("four-connected-grid-patches"));
    QCOMPARE(extra.value(QStringLiteral("unitSelection")).toMap().value(QStringLiteral("key")).toString(),
             QStringLiteral("unit-1"));
  }

  void syncComputeFailureReturnsErrorAndRemovesStaging() {
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    DataCatalog catalog;
    QString error;
    MappingPolygonizeService service;
    const auto state = std::make_shared<HookState>();
    state->computeResult = false;
    state->computeError = QStringLiteral("worker exploded");
    state->createSidecars = true;
    QVERIFY2(bindPolygonizeFixture(&service, dir, catalog, state, &error), qPrintable(error));

    QVERIFY(polygonizeLegacy(service, QStringLiteral("prediction.one"), &error).isEmpty());
    QVERIFY(error.contains(QStringLiteral("worker exploded")));
    QCOMPARE(state->recordCalls.load(), 0);
    QVERIFY(!state->computeOutputPath.isEmpty());
    QVERIFY(!QFile::exists(state->computeOutputPath));
    for (const char *suffix : {"-wal", "-shm", "-journal"})
      QVERIFY(!QFile::exists(state->computeOutputPath + QString::fromLatin1(suffix)));
  }

  void syncRecordFailureReturnsStructuredErrorAndRemovesStaging() {
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    DataCatalog catalog;
    QString error;
    MappingPolygonizeService service;
    const auto state = std::make_shared<HookState>();
    state->recordSucceeds = false;
    state->recordError = QStringLiteral("record exploded");
    QVERIFY2(bindPolygonizeFixture(&service, dir, catalog, state, &error), qPrintable(error));

    const auto result = service.polygonize(QStringLiteral("prediction.one"));
    QVERIFY(!result);
    QCOMPARE(result.code(), QStringLiteral("mapping_polygonize_failed"));
    QCOMPARE(result.message(), QStringLiteral("record exploded"));
    QCOMPARE(state->recordCalls.load(), 1);
    QVERIFY(!state->computeOutputPath.isEmpty());
    QVERIFY(!QFile::exists(state->computeOutputPath));
  }

  void commitRejectsStaleProjectBeforeRecording() {
    QTemporaryDir dirA;
    QTemporaryDir dirB;
    QVERIFY(dirA.isValid() && dirB.isValid());
    DataCatalog catalogA;
    DataCatalog catalogB;
    QString error;
    QVERIFY2(openProject(dirA, catalogA, &error), qPrintable(error));
    QVERIFY2(openProject(dirB, catalogB, &error), qPrintable(error));
    QVERIFY2(addPolygonizeCatalogFixture(catalogA, dirA.path(), &error), qPrintable(error));
    QVERIFY2(addPolygonizeCatalogFixture(catalogB, dirB.path(), &error), qPrintable(error));

    MappingPolygonizeService service;
    const auto state = std::make_shared<HookState>();
    service.setHooks(basicHooks(state));
    service.bind(&catalogA, dirA.path());
    MappingPolygonizeService::PolygonizeJob job;
    QVERIFY2(prepareLegacy(service, QStringLiteral("prediction.one"), &job, &error),
             qPrintable(error));
    job.error = QStringLiteral("worker exploded");

    service.bind(&catalogB, dirB.path());
    error.clear();
    const auto stale = service.commitPolygonize(job);
    QVERIFY(!stale);
    QCOMPARE(stale.code(), QStringLiteral("mapping_polygonize_conflict"));
    error = stale.message();
    QVERIFY(error.contains(QStringLiteral("工程已切换")));
    QVERIFY(!error.contains(QStringLiteral("worker exploded")));
    QCOMPARE(state->recordCalls.load(), 0);
  }

  void asyncBusyMutexRebindCancelsAndProjectCanRecover() {
    QTemporaryDir dirA;
    QTemporaryDir dirB;
    QVERIFY(dirA.isValid() && dirB.isValid());
    DataCatalog catalogA;
    DataCatalog catalogB;
    QString error;
    QVERIFY2(openProject(dirA, catalogA, &error), qPrintable(error));
    QVERIFY2(openProject(dirB, catalogB, &error), qPrintable(error));
    QVERIFY2(addPolygonizeCatalogFixture(catalogA, dirA.path(), &error), qPrintable(error));
    QVERIFY2(addPolygonizeCatalogFixture(catalogB, dirB.path(), &error), qPrintable(error));

    PaleoTaskService tasks;
    tasks.setMaxWorkerThreads(1);
    MappingPolygonizeService service;
    const auto state = std::make_shared<HookState>();
    state->computeBlocks = true;
    service.setHooks(basicHooks(state));
    service.bind(&catalogA, dirA.path());
    QSignalSpy finishedSpy(&service, &MappingPolygonizeService::polygonizeFinished);

    QVERIFY2(startLegacy(service, QStringLiteral("prediction.one"), &error, &tasks),
             qPrintable(error));
    QTRY_VERIFY_WITH_TIMEOUT(state->computeEntered.load(), 10000);
    QCOMPARE(tasks.tasks().size(), 1);
    QPointer<PaleoTask> firstTask = tasks.tasks().last();
    QVERIFY(firstTask);
    QVERIFY(service.busy());

    error.clear();
    const auto busyResult = service.startPolygonize(QStringLiteral("prediction.one"), &tasks);
    QVERIFY(!busyResult);
    QCOMPARE(busyResult.code(), QStringLiteral("mapping_polygonize_conflict"));
    error = busyResult.message();
    QVERIFY(error.contains(QStringLiteral("已有相栅格转面任务")));

    service.bind(&catalogB, dirB.path());
    QVERIFY(!firstTask.isNull());
    QTRY_VERIFY_WITH_TIMEOUT(firstTask->isFinished(), 10000);
    QCOMPARE(firstTask->state(), PaleoTask::State::Cancelled);
    QCOMPARE(state->recordCalls.load(), 0);
    QTRY_VERIFY_WITH_TIMEOUT(!service.busy(), 10000);
    QTRY_VERIFY_WITH_TIMEOUT(finishedSpy.size() == 1, 10000);
    QCOMPARE(finishedSpy.at(0).at(3).toBool(), true);

    state->computeBlocks = false;
    error.clear();
    QVERIFY2(startLegacy(service, QStringLiteral("prediction.one"), &error, &tasks),
             qPrintable(error));
    QTRY_VERIFY_WITH_TIMEOUT(state->recordCalls.load() == 1, 10000);
    QTRY_VERIFY_WITH_TIMEOUT(finishedSpy.size() == 2, 10000);
    QCOMPARE(finishedSpy.at(1).at(1).toString(), QStringLiteral("product.fake"));
    QCOMPARE(finishedSpy.at(1).at(3).toBool(), false);
  }

  void asyncWorkerFailureEmitsFinishedAndCleansOutput() {
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    DataCatalog catalog;
    QString error;
    PaleoTaskService tasks;
    tasks.setMaxWorkerThreads(1);
    MappingPolygonizeService service;
    const auto state = std::make_shared<HookState>();
    state->computeResult = false;
    state->computeError = QStringLiteral("worker exploded");
    QVERIFY2(bindPolygonizeFixture(&service, dir, catalog, state, &error), qPrintable(error));

    QSignalSpy finishedSpy(&service, &MappingPolygonizeService::polygonizeFinished);
    QVERIFY2(startLegacy(service, QStringLiteral("prediction.one"), &error, &tasks),
             qPrintable(error));
    QTRY_VERIFY_WITH_TIMEOUT(finishedSpy.size() == 1, 10000);
    QCOMPARE(finishedSpy.at(0).at(1).toString(), QString());
    QVERIFY(finishedSpy.at(0).at(2).toString().contains(QStringLiteral("worker exploded")));
    QCOMPARE(finishedSpy.at(0).at(3).toBool(), false);
    QCOMPARE(state->recordCalls.load(), 0);
    QVERIFY(!state->computeOutputPath.isEmpty());
    QTRY_VERIFY_WITH_TIMEOUT(!QFile::exists(state->computeOutputPath), 10000);
    QTRY_VERIFY_WITH_TIMEOUT(!service.busy(), 10000);
  }

  void asyncCatalogDestructionMakesCommitStaleWithoutRecord() {
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    PaleoTaskService tasks;
    tasks.setMaxWorkerThreads(1);
    MappingPolygonizeService service;
    const auto state = std::make_shared<HookState>();
    state->computeBlocks = true;
    service.setHooks(basicHooks(state));
    QSignalSpy finishedSpy(&service, &MappingPolygonizeService::polygonizeFinished);
    QPointer<PaleoTask> task;
    {
      DataCatalog catalog;
      QString error;
      QVERIFY2(openProject(dir, catalog, &error), qPrintable(error));
      QVERIFY2(addPolygonizeCatalogFixture(catalog, dir.path(), &error), qPrintable(error));
      service.bind(&catalog, dir.path());
      QVERIFY2(startLegacy(service, QStringLiteral("prediction.one"), &error, &tasks),
               qPrintable(error));
      QTRY_VERIFY_WITH_TIMEOUT(state->computeEntered.load(), 10000);
      QCOMPARE(tasks.tasks().size(), 1);
      task = tasks.tasks().last();
      QVERIFY(task);
    } // catalog 销毁：commit 必须经 CatalogQuery weak 边界判过期，不写旧工程。

    state->computeBlocks = false;
    QVERIFY(!task.isNull());
    QTRY_VERIFY_WITH_TIMEOUT(task->isFinished(), 10000);
    QTRY_VERIFY_WITH_TIMEOUT(finishedSpy.size() == 1, 10000);
    QVERIFY(finishedSpy.at(0).at(2).toString().contains(QStringLiteral("工程已切换")));
    QCOMPARE(state->recordCalls.load(), 0);
    QVERIFY(!QFile::exists(state->computeOutputPath));
  }

  void destructionWithQueuedJobCancelsWithoutDanglingRunner() {
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    DataCatalog catalog;
    QString error;
    QVERIFY2(openProject(dir, catalog, &error), qPrintable(error));
    QVERIFY2(addPolygonizeCatalogFixture(catalog, dir.path(), &error), qPrintable(error));
    PaleoTaskService tasks;
    tasks.setMaxWorkerThreads(1);
    const auto state = std::make_shared<HookState>();
    state->computeBlocks = true;
    QPointer<PaleoTask> task;
    {
      auto service = std::make_unique<MappingPolygonizeService>();
      service->setHooks(basicHooks(state));
      service->bind(&catalog, dir.path());
      QVERIFY2(startLegacy(*service, QStringLiteral("prediction.one"), &error, &tasks),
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

PALEO_QTEST_MAIN(TestMappingPolygonizeService)
#include "tst_mappingpolygonizeservice.moc"

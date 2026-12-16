// 层：测试壳
// G08/X9 + #978：证据反向索引同步组件的窄依赖契约。
// 直接实例化 MappingEvidenceIndexSync（不建 MappingWorkbench/QGIS 图层服务）：
// 无工程拒绝失败闭合；无任务服务时同步内联、终态信号与 fresh 元数据一致；
// 重绑工程必须重置 sidecar/修订状态，不得把旧工程反查行带到新工程；
// 目录销毁不得把「空句柄 == 空句柄」误判成同一工程；排队任务的重绑取消
// 与组件析构不悬垂、不回投旧终态。
#include <QtTest>
#include "../support/paleo_qtest_batch.h"
#include <QFile>
#include <QJsonDocument>
#include <QPointer>
#include <QScopeGuard>
#include <QSemaphore>
#include <QSignalSpy>
#include <QTemporaryDir>

#include <atomic>
#include <memory>

#include <gdal.h>
#include <ogr_api.h>

#include "../src/catalog/datacatalog.h"
#include "../src/services/paleotaskservice.h"
#include "../src/workflow/mappingevidenceindexsync.h"

namespace {

QString encodeJson(const QVariant &value) {
  return QString::fromUtf8(
      QJsonDocument::fromVariant(value).toJson(QJsonDocument::Compact));
}

// OGR 手写最小成果 GPKG：字段面与证据索引读取面一致。几何内容不参与断言，
// 但保留合法多边形以免把「容器/图层有效」与「属性解析」两类失败混在一起。
bool writeEvidenceGpkg(const QString &path) {
  QFile::remove(path);
  QFile::remove(path + QStringLiteral("-wal"));
  QFile::remove(path + QStringLiteral("-shm"));
  GDALDriverH driver = GDALGetDriverByName("GPKG");
  if (!driver)
    return false;
  GDALDatasetH ds = GDALCreate(driver, path.toUtf8().constData(), 0, 0, 0,
                               GDT_Unknown, nullptr);
  if (!ds)
    return false;
  OGRLayerH layer = GDALDatasetCreateLayer(
      ds, "facies_polygons", nullptr, wkbPolygon, nullptr);
  if (!layer) {
    GDALClose(ds);
    return false;
  }
  bool ok = true;
  const auto addStringField = [&layer, &ok](const char *name) {
    OGRFieldDefnH field = OGR_Fld_Create(name, OFTString);
    ok = OGR_L_CreateField(layer, field, true) == OGRERR_NONE && ok;
    OGR_Fld_Destroy(field);
  };
  addStringField("paleo_feature_uid");
  addStringField("facies_evidence");
  addStringField("paleo_interpretation");
  {
    OGRFieldDefnH field = OGR_Fld_Create("paleo_identity_review", OFTInteger);
    OGR_Fld_SetSubType(field, OFSTBoolean);
    ok = OGR_L_CreateField(layer, field, true) == OGRERR_NONE && ok;
    OGR_Fld_Destroy(field);
  }

  QVariantMap record;
  record.insert(QStringLiteral("id"), QStringLiteral("ev-contra"));
  record.insert(QStringLiteral("text"), QStringLiteral("amplitude contradicts shoreface"));
  record.insert(QStringLiteral("role"), QStringLiteral("CONTRADICTED_BY"));
  record.insert(QStringLiteral("type"), QStringLiteral("seismic"));
  record.insert(QStringLiteral("verification"), QStringLiteral("Unverified"));
  record.insert(QStringLiteral("revision"), 1);
  QVariantList records;
  records << record;

  OGRFeatureDefnH defn = OGR_L_GetLayerDefn(layer);
  OGRFeatureH feature = OGR_F_Create(defn);
  OGRGeometryH ring = OGR_G_CreateGeometry(wkbLinearRing);
  OGR_G_AddPoint_2D(ring, 0, 0);
  OGR_G_AddPoint_2D(ring, 5, 0);
  OGR_G_AddPoint_2D(ring, 5, 5);
  OGR_G_AddPoint_2D(ring, 0, 5);
  OGR_G_AddPoint_2D(ring, 0, 0);
  OGRGeometryH polygon = OGR_G_CreateGeometry(wkbPolygon);
  ok = OGR_G_AddGeometry(polygon, ring) == OGRERR_NONE && ok;
  OGR_F_SetGeometry(feature, polygon);
  OGR_F_SetFieldString(
      feature, OGR_FD_GetFieldIndex(defn, "paleo_feature_uid"), "uid-a");
  const QByteArray evidence = encodeJson(records).toUtf8();
  OGR_F_SetFieldString(feature,
                       OGR_FD_GetFieldIndex(defn, "facies_evidence"),
                       evidence.constData());
  OGR_F_SetFieldString(
      feature, OGR_FD_GetFieldIndex(defn, "paleo_interpretation"), "");
  OGR_F_SetFieldInteger(
      feature, OGR_FD_GetFieldIndex(defn, "paleo_identity_review"), 0);
  ok = OGR_L_CreateFeature(layer, feature) == OGRERR_NONE && ok;
  OGR_F_Destroy(feature);
  OGR_G_DestroyGeometry(ring);
  OGR_G_DestroyGeometry(polygon);
  GDALClose(ds);
  return ok;
}

// 登记一个索引同步会扫描的矢量成果版本（外链绝对路径；extra 与工作台 record()
// 的最小必要面一致）。
bool addMappingVersion(DataCatalog *catalog, const QString &filePath,
                       QString *error) {
  CatalogAsset asset;
  asset.id = QStringLiteral("asset-v1");
  asset.type = QStringLiteral("map_product");
  asset.format = QStringLiteral("gpkg");
  asset.displayName = QStringLiteral("result.gpkg");
  if (!catalog->addAsset(asset, error))
    return false;
  CatalogVersion version;
  version.id = QStringLiteral("ver-v1");
  version.assetId = asset.id;
  version.stage = QStringLiteral("OUTPUT");
  version.versionNumber = 1;
  version.managed = false;
  version.path = filePath;
  version.extra.insert(QStringLiteral("mapping_product"), true);
  version.extra.insert(QStringLiteral("layer_type"), QStringLiteral("vector"));
  version.extra.insert(QStringLiteral("kind"), QStringLiteral("facies_polygons"));
  version.extra.insert(QStringLiteral("horizon"), QStringLiteral("D61"));
  version.extra.insert(QStringLiteral("layer_id"), QStringLiteral("product.ver-v1"));
  version.extra.insert(QStringLiteral("title"), QStringLiteral("沉积相图 v1"));
  version.extra.insert(QStringLiteral("source_suffix"),
                       QStringLiteral("|layername=facies_polygons"));
  return catalog->addVersion(version, error);
}

// 打开目录并放入一条带反驳证据的矢量成果版本。多个用例共用同一最小事实，
// 差异只留在任务调度/绑定生命周期断言里。
bool prepareCatalogWithEvidence(QTemporaryDir &dir, DataCatalog &catalog,
                                QString *error) {
  if (!catalog.open(dir.path(), error))
    return false;
  const QString gpkg = dir.filePath(QStringLiteral("result.gpkg"));
  if (!writeEvidenceGpkg(gpkg)) {
    if (error)
      *error = QStringLiteral("failed to write evidence fixture gpkg");
    return false;
  }
  return addMappingVersion(&catalog, gpkg, error);
}

} // namespace

class TestMappingEvidenceIndexSync : public QObject {
  Q_OBJECT
private slots:
  void initTestCase() { GDALAllRegister(); }

  void unboundProjectFailsClosed() {
    MappingEvidenceIndexSync sync;
    QString error;
    QVariantMap meta;
    const auto rows = sync.reverseQuery(QStringLiteral("contradicted"),
                                        QStringLiteral("D61"), &error, &meta,
                                        nullptr);
    QVERIFY(rows.isEmpty());
    QVERIFY(error.contains(QStringLiteral("请先打开工程")));
    QVERIFY(meta.isEmpty());

    error.clear();
    QVERIFY(!sync.startSync(&error, nullptr));
    QVERIFY(error.contains(QStringLiteral("请先打开工程")));
  }

  void inlineSyncPublishesRowsAndFreshMeta() {
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    DataCatalog catalog;
    QString error;
    QVERIFY2(prepareCatalogWithEvidence(dir, catalog, &error), qPrintable(error));

    MappingEvidenceIndexSync sync;
    sync.bind(&catalog, dir.path());
    QSignalSpy synced(&sync, &MappingEvidenceIndexSync::synced);
    QVERIFY2(sync.startSync(&error, nullptr), qPrintable(error));
    QCOMPARE(synced.count(), 1);
    const auto state = synced.takeFirst().first().toMap();
    QCOMPARE(state.value(QStringLiteral("index_state")).toString(),
             QStringLiteral("fresh"));
    QCOMPARE(state.value(QStringLiteral("catalog_revision")).toInt(),
             catalog.catalogRevision());

    QVariantMap meta;
    const auto rows = sync.reverseQuery(QStringLiteral("contradicted"),
                                        QStringLiteral("D61"), &error, &meta,
                                        nullptr);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QCOMPARE(meta.value(QStringLiteral("index_state")).toString(),
             QStringLiteral("fresh"));
    QCOMPARE(meta.value(QStringLiteral("total")).toInt(), 1);
    QCOMPARE(meta.value(QStringLiteral("shown")).toInt(), 1);
    QCOMPARE(rows.size(), 1);
    const auto row = rows.first().toMap();
    QCOMPARE(row.value(QStringLiteral("feature_uid")).toString(),
             QStringLiteral("uid-a"));
    QCOMPARE(row.value(QStringLiteral("evidence_id")).toString(),
             QStringLiteral("ev-contra"));
    QCOMPARE(row.value(QStringLiteral("version_id")).toString(),
             QStringLiteral("ver-v1"));
    QVERIFY(row.value(QStringLiteral("is_current_version")).toBool());
    QVERIFY(row.value(QStringLiteral("hit_reason")).toString().contains(
        QStringLiteral("反驳关联")));

    error.clear();
    meta.clear();
    QVERIFY(sync.reverseQuery(QStringLiteral("not-a-query"), QString(), &error,
                              &meta, nullptr).isEmpty());
    QVERIFY(error.contains(QStringLiteral("未知的检索类型")));
    QCOMPARE(meta.value(QStringLiteral("index_state")).toString(),
             QStringLiteral("fresh"));
  }

  void bindRebindsProjectAndDropsOldRows() {
    QTemporaryDir dirA;
    QTemporaryDir dirB;
    QVERIFY(dirA.isValid() && dirB.isValid());
    DataCatalog catalogA;
    DataCatalog catalogB;
    QString error;
    QVERIFY2(prepareCatalogWithEvidence(dirA, catalogA, &error), qPrintable(error));
    QVERIFY2(catalogB.open(dirB.path(), &error), qPrintable(error));

    MappingEvidenceIndexSync sync;
    sync.bind(&catalogA, dirA.path());
    QVariantMap meta;
    const auto before = sync.reverseQuery(QStringLiteral("contradicted"),
                                          QStringLiteral("D61"), &error, &meta,
                                          nullptr);
    QCOMPARE(before.size(), 1);
    QCOMPARE(meta.value(QStringLiteral("index_state")).toString(),
             QStringLiteral("fresh"));

    sync.bind(&catalogB, dirB.path());
    error.clear();
    meta.clear();
    const auto after = sync.reverseQuery(QStringLiteral("contradicted"),
                                         QStringLiteral("D61"), &error, &meta,
                                         nullptr);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QVERIFY(after.isEmpty());
    QCOMPARE(meta.value(QStringLiteral("index_state")).toString(),
             QStringLiteral("fresh"));
    QCOMPARE(meta.value(QStringLiteral("total")).toInt(), 0);
  }

  // 队列中的同步尚未进 worker 时重绑工程：取消/陈旧终态不得发射旧工程
  // fresh；新目录随后必须按自己的 catalog 修订独立收敛。
  void queuedSyncRebindDropsOldProjectAndRecovers() {
    QTemporaryDir dirA;
    QTemporaryDir dirB;
    QVERIFY(dirA.isValid() && dirB.isValid());
    DataCatalog catalogA;
    DataCatalog catalogB;
    QString error;
    QVERIFY2(prepareCatalogWithEvidence(dirA, catalogA, &error), qPrintable(error));
    QVERIFY2(catalogB.open(dirB.path(), &error), qPrintable(error));

    PaleoTaskService tasks;
    tasks.setMaxWorkerThreads(1);
    QSemaphore gate;
    auto releaseGate = qScopeGuard([&gate] { gate.release(); });
    std::atomic_bool blockerEntered{false};
    PaleoTask *blocker = tasks.start(
        QStringLiteral("blocking-task"),
        [&gate, &blockerEntered](PaleoTask *) {
          blockerEntered.store(true);
          gate.acquire();
          return QString();
        },
        QString(), true);
    QVERIFY(blocker);
    QTRY_VERIFY_WITH_TIMEOUT(blockerEntered.load(), 10000);

    MappingEvidenceIndexSync sync;
    sync.bind(&catalogA, dirA.path());
    QSignalSpy synced(&sync, &MappingEvidenceIndexSync::synced);
    QVERIFY2(sync.startSync(&error, &tasks), qPrintable(error));
    QCOMPARE(tasks.tasks().size(), 2);
    PaleoTask *indexTask = tasks.tasks().last();
    QVERIFY(indexTask && indexTask != blocker);

    // 旧工程任务还排在被占满的单线程池里。重绑必须同时请求取消并重置
    // sidecar/修订状态；终态投递后只允许按新工程重新开始。
    sync.bind(&catalogB, dirB.path());
    gate.release();
    releaseGate.dismiss();
    QTRY_VERIFY_WITH_TIMEOUT(blocker->isFinished(), 10000);
    QTRY_VERIFY_WITH_TIMEOUT(indexTask->isFinished(), 10000);
    QCOMPARE(indexTask->state(), PaleoTask::State::Cancelled);
    QVERIFY(synced.isEmpty());

    QVariantList rows;
    QString state;
    for (int i = 0; i < 250 && state != QStringLiteral("fresh"); ++i) {
      QVariantMap meta;
      rows = sync.reverseQuery(QStringLiteral("contradicted"),
                               QStringLiteral("D61"), &error, &meta, &tasks);
      state = meta.value(QStringLiteral("index_state")).toString();
      if (state != QStringLiteral("fresh"))
        QTest::qWait(40);
    }
    QCOMPARE(state, QStringLiteral("fresh"));
    QVERIFY(rows.isEmpty());
  }

  // 目录对象在排队同步提交前销毁：两个 QPointer 句柄会同时回空，commit 不能
  // 把「空 == 空」误判成同一工程；结果作废且不发射旧工程终态。
  void catalogDestructionBeforeCommitDropsResult() {
    QTemporaryDir dir;
    QVERIFY(dir.isValid());

    PaleoTaskService tasks;
    tasks.setMaxWorkerThreads(1);
    QSemaphore gate;
    auto releaseGate = qScopeGuard([&gate] { gate.release(); });
    std::atomic_bool blockerEntered{false};
    PaleoTask *blocker = tasks.start(
        QStringLiteral("blocking-task"),
        [&gate, &blockerEntered](PaleoTask *) {
          blockerEntered.store(true);
          gate.acquire();
          return QString();
        },
        QString(), true);
    QVERIFY(blocker);
    QTRY_VERIFY_WITH_TIMEOUT(blockerEntered.load(), 10000);

    MappingEvidenceIndexSync sync;
    QSignalSpy synced(&sync, &MappingEvidenceIndexSync::synced);
    QPointer<PaleoTask> indexTask;
    {
      DataCatalog catalog;
      QString error;
      QVERIFY2(prepareCatalogWithEvidence(dir, catalog, &error), qPrintable(error));
      sync.bind(&catalog, dir.path());
      QVERIFY2(sync.startSync(&error, &tasks), qPrintable(error));
      QCOMPARE(tasks.tasks().size(), 2);
      indexTask = tasks.tasks().last();
      QVERIFY(indexTask && indexTask != blocker);
    } // catalog 先于 worker/commit 销毁；成果 GPKG 与索引目录仍留在 dir。

    gate.release();
    releaseGate.dismiss();
    QTRY_VERIFY_WITH_TIMEOUT(blocker->isFinished(), 10000);
    QVERIFY(!indexTask.isNull());
    QTRY_COMPARE_WITH_TIMEOUT(indexTask->state(), PaleoTask::State::Failed, 10000);
    QVERIFY(indexTask->errorText().contains(QStringLiteral("工程已切换")));
    QVERIFY(synced.isEmpty());
  }

  // 组件析构时后台任务仍在队列：JobRunner 的 shared-state 防线不得悬垂；
  // 任务出队后按取消终态结束，不再回投已销毁组件。
  void destructionWithQueuedSyncCancelsWithoutDanglingRunner() {
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    DataCatalog catalog;
    QString error;
    QVERIFY2(prepareCatalogWithEvidence(dir, catalog, &error), qPrintable(error));

    PaleoTaskService tasks;
    tasks.setMaxWorkerThreads(1);
    QSemaphore gate;
    auto releaseGate = qScopeGuard([&gate] { gate.release(); });
    std::atomic_bool blockerEntered{false};
    PaleoTask *blocker = tasks.start(
        QStringLiteral("blocking-task"),
        [&gate, &blockerEntered](PaleoTask *) {
          blockerEntered.store(true);
          gate.acquire();
          return QString();
        },
        QString(), true);
    QVERIFY(blocker);
    QTRY_VERIFY_WITH_TIMEOUT(blockerEntered.load(), 10000);

    QPointer<PaleoTask> indexTask;
    {
      auto sync = std::make_unique<MappingEvidenceIndexSync>();
      sync->bind(&catalog, dir.path());
      QVERIFY2(sync->startSync(&error, &tasks), qPrintable(error));
      QCOMPARE(tasks.tasks().size(), 2);
      indexTask = tasks.tasks().last();
      QVERIFY(indexTask && indexTask != blocker);
    } // 析构请求取消并让旧 generation 过期；worker 未捕获裸 runner。

    gate.release();
    releaseGate.dismiss();
    QTRY_VERIFY_WITH_TIMEOUT(blocker->isFinished(), 10000);
    QVERIFY(!indexTask.isNull());
    QTRY_VERIFY_WITH_TIMEOUT(indexTask->isFinished(), 10000);
    QCOMPARE(indexTask->state(), PaleoTask::State::Cancelled);
  }
};

PALEO_QTEST_MAIN(TestMappingEvidenceIndexSync)
#include "tst_mappingevidenceindexsync.moc"

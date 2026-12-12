// #978：约束导入作业组件的窄依赖契约。直接实例化 MappingConstraintImportJob，
// 不建 MappingWorkbench/QgisLayerService/ConstraintWorkflow：未绑定失败闭合；
// 同步 legacy 不携带 fingerprint；异步 legacy 携带 fingerprint 且单槽互斥；
// 重绑工程取消/作废旧任务，不回调旧 publish；组件析构不让 queued worker 悬垂。
#include <QtTest>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QPointer>
#include <QScopeGuard>
#include <QSemaphore>
#include <QSignalSpy>
#include <QTemporaryDir>

#include <atomic>
#include <memory>

#include <gdal.h>
#include <qgsapplication.h>

#include "../src/catalog/datacatalog.h"
#include "../src/services/paleotaskservice.h"
#include "../src/workflow/constraintimport.h"
#include "../src/workflow/mappingconstraintimportjob.h"

namespace {

QString fixtureDirections() {
  return QFileInfo(QString::fromUtf8(__FILE__)).dir().filePath(
      QStringLiteral("fixtures/singlefactor/structural_synthetic/directions.shp"));
}

bool openProject(QTemporaryDir &dir, DataCatalog &catalog, QString *error) {
  return catalog.open(dir.path(), error);
}

struct HookState {
  int readyCalls = 0;
  int publishCalls = 0;
  bool failPublish = false;
  QString publishError;
  MappingConstraintImportJob::PublishInput input;
};

void consumeStagedInput(const QString &path) {
  // 与生产 record() 的成功路径同口径：fingerprint 输入 rename 走；非 fingerprint
  // 输入复制/登记后丢弃 staging 原文件。测试 hook 不真建 catalog 版本，只接管并清掉输入。
  for (const QString &candidate :
       {path, path + QStringLiteral("-wal"), path + QStringLiteral("-shm"),
        path + QStringLiteral("-journal"), path + QStringLiteral(".aux.xml")})
    QFile::remove(candidate);
}

MappingConstraintImportJob::Hooks hooksFor(const std::shared_ptr<HookState> &state) {
  MappingConstraintImportJob::Hooks hooks;
  hooks.ready = [state](const QString &horizon, QString *error) {
    ++state->readyCalls;
    if (horizon == QLatin1String("D61"))
      return true;
    if (error)
      *error = QStringLiteral("unexpected horizon");
    return false;
  };
  hooks.publish = [state](const MappingConstraintImportJob::PublishInput &input,
                          QString *error) {
    ++state->publishCalls;
    state->input = input;
    if (state->failPublish) {
      if (error)
        *error = state->publishError.isEmpty()
                     ? QStringLiteral("publish failed by test")
                     : state->publishError;
      return false;
    }
    consumeStagedInput(input.managedPath);
    return true;
  };
  return hooks;
}

void bindFixtureProject(MappingConstraintImportJob &job, DataCatalog &catalog,
                        const QString &projectDir,
                        const std::shared_ptr<HookState> &state) {
  job.setHooks(hooksFor(state));
  job.bind(&catalog, projectDir);
}

bool copyShapefileSet(const QString &sourceShp, const QString &targetBase,
                      QString *error) {
  const QFileInfo sourceInfo(sourceShp);
  for (const QString &ext : {QStringLiteral("shp"), QStringLiteral("shx"),
                             QStringLiteral("dbf"), QStringLiteral("prj"),
                             QStringLiteral("cpg")}) {
    const QString source =
        sourceInfo.dir().filePath(sourceInfo.completeBaseName() + QLatin1Char('.') + ext);
    const QString target = targetBase + QLatin1Char('.') + ext;
    if (!QFile::copy(source, target)) {
      if (error)
        *error = QStringLiteral("copy failed: %1").arg(source);
      return false;
    }
  }
  return true;
}

bool writeTextFile(const QString &path, const QByteArray &text) {
  QFile file(path);
  if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate))
    return false;
  return file.write(text) == text.size();
}

} // namespace

class TestMappingConstraintImportJob : public QObject {
  Q_OBJECT
private slots:
  void unboundProjectFailsClosed() {
    MappingConstraintImportJob job;
    job.setHooks(hooksFor(std::make_shared<HookState>()));
    QString error;
    QVERIFY(!job.importConstraints(QStringLiteral("D61"), fixtureDirections(),
                                   QStringLiteral("auto"), &error));
    QVERIFY(error.contains(QStringLiteral("请先打开可写工程")));

    error.clear();
    QVERIFY(!job.start(QStringLiteral("D61"), fixtureDirections(),
                       QStringLiteral("auto"), &error, nullptr));
    QVERIFY(error.contains(QStringLiteral("请先打开可写工程")));
  }

  void inlineImportPublishesRecordsWithoutFingerprint() {
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    DataCatalog catalog;
    QString error;
    QVERIFY2(openProject(dir, catalog, &error), qPrintable(error));

    const auto state = std::make_shared<HookState>();
    MappingConstraintImportJob job;
    bindFixtureProject(job, catalog, dir.path(), state);
    paleo::ConstraintImportFailure failure = paleo::ConstraintImportFailure::RoleUndetermined;
    QVERIFY2(job.importConstraints(QStringLiteral("D61"), fixtureDirections(),
                                   QStringLiteral("auto"), &error, &failure),
             qPrintable(error));
    QCOMPARE(failure, paleo::ConstraintImportFailure::None);
    QCOMPARE(state->readyCalls, 1);
    QCOMPARE(state->publishCalls, 1);
    QCOMPARE(state->input.horizon, QStringLiteral("D61"));
    QCOMPARE(state->input.sourcePath, fixtureDirections());
    QCOMPARE(state->input.records.size(), 4);
    QCOMPARE(state->input.records.first().type, QStringLiteral("direction_line"));
    QVERIFY(!state->input.hasFingerprint);
    QVERIFY(state->input.importMeta.contains(QStringLiteral("crs_verified")));
    QVERIFY(state->input.managedPath.startsWith(
        QDir::cleanPath(dir.path() + QStringLiteral("/artifacts/staging/"))));
    // publish hook 接管输入后，staging 原文件必须能 rename/remove；
    // Windows 上 OGR 迭代器连接不得把 GPKG 继续锁住。
    QVERIFY(!QFile::exists(state->input.managedPath));
  }

  void startWithoutTaskServiceUsesInlinePath() {
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    DataCatalog catalog;
    QString error;
    QVERIFY2(openProject(dir, catalog, &error), qPrintable(error));

    const auto state = std::make_shared<HookState>();
    MappingConstraintImportJob job;
    bindFixtureProject(job, catalog, dir.path(), state);
    QVERIFY2(job.start(QStringLiteral("D61"), fixtureDirections(),
                       QStringLiteral("auto"), &error, nullptr),
             qPrintable(error));
    QCOMPARE(state->publishCalls, 1);
    QCOMPARE(state->readyCalls, 1); // start 的 inline 退化不重复 prepare/ready
    QVERIFY(!state->input.hasFingerprint);
    QCOMPARE(state->input.records.size(), 4);
  }

  void invalidInputRoleAndCrsDoNotPublish() {
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    DataCatalog catalog;
    QString error;
    QVERIFY2(openProject(dir, catalog, &error), qPrintable(error));

    const auto state = std::make_shared<HookState>();
    MappingConstraintImportJob job;
    bindFixtureProject(job, catalog, dir.path(), state);

    const QString missing = dir.filePath(QStringLiteral("missing.shp"));
    QVERIFY(!job.importConstraints(QStringLiteral("D61"), missing,
                                   QStringLiteral("auto"), &error));
    QVERIFY(error.contains(QStringLiteral("请选择有效的线矢量文件")));
    QCOMPARE(state->publishCalls, 0);

    error.clear();
    paleo::ConstraintImportFailure failure = paleo::ConstraintImportFailure::None;
    const QString undetermined = QFileInfo(fixtureDirections()).dir().filePath(
        QStringLiteral("boundary.shp"));
    QVERIFY(!job.importConstraints(QStringLiteral("D61"), undetermined,
                                   QStringLiteral("auto"), &error, &failure));
    QCOMPARE(failure, paleo::ConstraintImportFailure::RoleUndetermined);
    QVERIFY(error.contains(QStringLiteral("无法判断约束线类型")));
    QCOMPARE(state->publishCalls, 0);

    error.clear();
    QVERIFY(!job.importConstraints(QStringLiteral("D61"), fixtureDirections(),
                                   QStringLiteral("bogus"), &error));
    QVERIFY(error.contains(QStringLiteral("未知约束线角色")));
    QCOMPARE(state->publishCalls, 0);

    // 同一几何换成 geographic CRS 也必须先在坐标门拒绝：不得复制进 staging、
    // 更不得借「用户导入了文件」静默把角度坐标当工程米制网格发布。
    const QString wgsBase = dir.filePath(QStringLiteral("directions_wgs84"));
    QVERIFY2(copyShapefileSet(fixtureDirections(), wgsBase, &error), qPrintable(error));
    QVERIFY(writeTextFile(
        wgsBase + QStringLiteral(".prj"),
        QByteArrayLiteral("GEOGCS[\"WGS 84\",DATUM[\"WGS_1984\",SPHEROID[\"WGS 84\",6378137,298.257223563]],PRIMEM[\"Greenwich\",0],UNIT[\"degree\",0.0174532925199433]]")));
    error.clear();
    QVERIFY(!job.importConstraints(QStringLiteral("D61"), wgsBase + QStringLiteral(".shp"),
                                   QStringLiteral("direction"), &error));
    QVERIFY(error.contains(QStringLiteral("局部米制坐标")));
    QCOMPARE(state->publishCalls, 0);
  }

  void asyncInvalidInputFailsTaskWithoutPublish() {
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    DataCatalog catalog;
    QString error;
    QVERIFY2(openProject(dir, catalog, &error), qPrintable(error));

    PaleoTaskService tasks;
    const auto state = std::make_shared<HookState>();
    MappingConstraintImportJob job;
    bindFixtureProject(job, catalog, dir.path(), state);
    QSignalSpy failedSpy(&job, &MappingConstraintImportJob::importFailed);
    QVERIFY2(job.start(QStringLiteral("D61"), dir.filePath(QStringLiteral("missing.shp")),
                       QStringLiteral("auto"), &error, &tasks),
             qPrintable(error));
    QCOMPARE(tasks.tasks().size(), 1);
    QPointer<PaleoTask> importTask = tasks.tasks().constFirst();
    QVERIFY(importTask);

    QTRY_VERIFY_WITH_TIMEOUT(failedSpy.size() == 1, 10000);
    QCOMPARE(failedSpy.at(0).at(0).toString(),
             QStringLiteral("请选择有效的线矢量文件"));
    QCOMPARE(importTask->state(), PaleoTask::State::Failed);
    QCOMPARE(importTask->errorText(), QStringLiteral("请选择有效的线矢量文件"));
    QCOMPARE(state->publishCalls, 0);
  }

  void asyncImportPublishesFingerprintAndRejectsBusy() {
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    DataCatalog catalog;
    QString error;
    QVERIFY2(openProject(dir, catalog, &error), qPrintable(error));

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

    const auto state = std::make_shared<HookState>();
    MappingConstraintImportJob job;
    bindFixtureProject(job, catalog, dir.path(), state);
    QVERIFY2(job.start(QStringLiteral("D61"), fixtureDirections(),
                       QStringLiteral("auto"), &error, &tasks),
             qPrintable(error));
    QCOMPARE(tasks.tasks().size(), 2);
    QPointer<PaleoTask> importTask = tasks.tasks().last();
    QVERIFY(importTask && importTask != blocker);
    QVERIFY(job.busy());

    error.clear();
    QVERIFY(!job.start(QStringLiteral("D61"), fixtureDirections(),
                       QStringLiteral("auto"), &error, &tasks));
    QVERIFY(error.contains(QStringLiteral("已有约束导入任务")));

    gate.release();
    releaseGate.dismiss();
    QTRY_VERIFY_WITH_TIMEOUT(state->publishCalls == 1, 10000);
    QVERIFY(!importTask.isNull());
    QTRY_VERIFY_WITH_TIMEOUT(importTask->isFinished(), 10000);
    QCOMPARE(importTask->state(), PaleoTask::State::Succeeded);
    QVERIFY(state->input.hasFingerprint);
    QCOMPARE(state->input.fingerprint.sha256.size(), 64);
    QCOMPARE(state->input.records.size(), 4);
    QVERIFY(!QFile::exists(state->input.managedPath));
  }

  void queuedImportRebindDropsOldPublishAndRecovers() {
    QTemporaryDir dirA;
    QTemporaryDir dirB;
    QVERIFY(dirA.isValid() && dirB.isValid());
    DataCatalog catalogA;
    DataCatalog catalogB;
    QString error;
    QVERIFY2(openProject(dirA, catalogA, &error), qPrintable(error));
    QVERIFY2(openProject(dirB, catalogB, &error), qPrintable(error));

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

    const auto state = std::make_shared<HookState>();
    MappingConstraintImportJob job;
    bindFixtureProject(job, catalogA, dirA.path(), state);
    QVERIFY2(job.start(QStringLiteral("D61"), fixtureDirections(),
                       QStringLiteral("auto"), &error, &tasks),
             qPrintable(error));
    QCOMPARE(tasks.tasks().size(), 2);
    QPointer<PaleoTask> importTask = tasks.tasks().last();
    QVERIFY(importTask && importTask != blocker);

    job.bind(&catalogB, dirB.path());
    gate.release();
    releaseGate.dismiss();
    QTRY_VERIFY_WITH_TIMEOUT(blocker->isFinished(), 10000);
    QVERIFY(!importTask.isNull());
    QTRY_VERIFY_WITH_TIMEOUT(importTask->isFinished(), 10000);
    QCOMPARE(importTask->state(), PaleoTask::State::Cancelled);
    QCOMPARE(state->publishCalls, 0);

    QVERIFY2(job.start(QStringLiteral("D61"), fixtureDirections(),
                       QStringLiteral("auto"), &error, &tasks),
             qPrintable(error));
    QTRY_VERIFY_WITH_TIMEOUT(state->publishCalls == 1, 10000);
    QVERIFY(state->input.managedPath.startsWith(
        QDir::cleanPath(dirB.path() + QStringLiteral("/artifacts/staging/"))));
  }

  void queuedImportCommitContextLossDropsPublish() {
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    DataCatalog catalog;
    QString error;
    QVERIFY2(openProject(dir, catalog, &error), qPrintable(error));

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

    const auto state = std::make_shared<HookState>();
    std::atomic_bool commitContextValid{true};
    MappingConstraintImportJob job;
    auto hooks = hooksFor(state);
    hooks.commitContextValid = [&commitContextValid] { return commitContextValid.load(); };
    job.setHooks(hooks);
    job.bind(&catalog, dir.path());
    QSignalSpy failedSpy(&job, &MappingConstraintImportJob::importFailed);
    QVERIFY2(job.start(QStringLiteral("D61"), fixtureDirections(),
                       QStringLiteral("auto"), &error, &tasks),
             qPrintable(error));
    QCOMPARE(tasks.tasks().size(), 2);
    QPointer<PaleoTask> importTask = tasks.tasks().last();
    QVERIFY(importTask && importTask != blocker);

    // ConstraintWorkflow 在 commit 前解体：与旧 finished 槽一样静默 discard，
    // 不把「成功 worker」半成品发布进已经没有宿主约束上下文的工程。
    commitContextValid.store(false);
    gate.release();
    releaseGate.dismiss();
    QTRY_VERIFY_WITH_TIMEOUT(blocker->isFinished(), 10000);
    QVERIFY(!importTask.isNull());
    QTRY_VERIFY_WITH_TIMEOUT(importTask->isFinished(), 10000);
    QCOMPARE(importTask->state(), PaleoTask::State::Cancelled);
    QCOMPARE(state->publishCalls, 0);
    QCOMPARE(failedSpy.size(), 0);
  }

  void destructionWithQueuedImportCancelsWithoutDanglingRunner() {
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    DataCatalog catalog;
    QString error;
    QVERIFY2(openProject(dir, catalog, &error), qPrintable(error));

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

    const auto state = std::make_shared<HookState>();
    QPointer<PaleoTask> importTask;
    {
      auto job = std::make_unique<MappingConstraintImportJob>();
      bindFixtureProject(*job, catalog, dir.path(), state);
      QVERIFY2(job->start(QStringLiteral("D61"), fixtureDirections(),
                          QStringLiteral("auto"), &error, &tasks),
               qPrintable(error));
      QCOMPARE(tasks.tasks().size(), 2);
      importTask = tasks.tasks().last();
      QVERIFY(importTask && importTask != blocker);
    } // 析构请求取消并让 JobRunner generation 过期；commit 不得回投组件。

    gate.release();
    releaseGate.dismiss();
    QTRY_VERIFY_WITH_TIMEOUT(blocker->isFinished(), 10000);
    QVERIFY(!importTask.isNull());
    QTRY_VERIFY_WITH_TIMEOUT(importTask->isFinished(), 10000);
    QCOMPARE(importTask->state(), PaleoTask::State::Cancelled);
    QCOMPARE(state->publishCalls, 0);
  }

  void publishFailureReturnsErrorAndCleansStaging() {
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    DataCatalog catalog;
    QString error;
    QVERIFY2(openProject(dir, catalog, &error), qPrintable(error));

    const auto state = std::make_shared<HookState>();
    state->failPublish = true;
    state->publishError = QStringLiteral("publish failed by test");
    MappingConstraintImportJob job;
    bindFixtureProject(job, catalog, dir.path(), state);
    QVERIFY(!job.importConstraints(QStringLiteral("D61"), fixtureDirections(),
                                   QStringLiteral("auto"), &error));
    QCOMPARE(error, QStringLiteral("publish failed by test"));
    QCOMPARE(state->publishCalls, 1);
    QVERIFY(!QFile::exists(state->input.managedPath));
  }

  void asyncPublishFailureMarksTaskBeforeErrorSignal() {
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    DataCatalog catalog;
    QString error;
    QVERIFY2(openProject(dir, catalog, &error), qPrintable(error));

    PaleoTaskService tasks;
    const auto state = std::make_shared<HookState>();
    state->failPublish = true;
    state->publishError = QStringLiteral("publish failed by test");
    MappingConstraintImportJob job;
    bindFixtureProject(job, catalog, dir.path(), state);
    QSignalSpy failedSpy(&job, &MappingConstraintImportJob::importFailed);
    QVERIFY2(job.start(QStringLiteral("D61"), fixtureDirections(),
                       QStringLiteral("auto"), &error, &tasks),
             qPrintable(error));
    QCOMPARE(tasks.tasks().size(), 1);
    QPointer<PaleoTask> importTask = tasks.tasks().constFirst();
    QVERIFY(importTask);

    QTRY_VERIFY_WITH_TIMEOUT(failedSpy.size() == 1, 10000);
    QCOMPARE(failedSpy.at(0).at(0).toString(),
             QStringLiteral("publish failed by test"));
    // 旧 finished 槽先 failPublication 再 errorOccurred；组件化后该观察顺序不变。
    QCOMPARE(importTask->state(), PaleoTask::State::Failed);
    QCOMPARE(importTask->errorText(), QStringLiteral("publish failed by test"));
    QCOMPARE(state->publishCalls, 1);
    QVERIFY(!QFile::exists(state->input.managedPath));
  }
};

int main(int argc, char **argv) {
  QgsApplication app(argc, argv, true);
  app.setPrefixPath(qEnvironmentVariable("QGIS_PREFIX_PATH"), true);
  app.initQgis();
  GDALAllRegister();
  TestMappingConstraintImportJob test;
  const int result = QTest::qExec(&test, argc, argv);
  QgsApplication::exitQgis();
  return result;
}
#include "tst_mappingconstraintimportjob.moc"

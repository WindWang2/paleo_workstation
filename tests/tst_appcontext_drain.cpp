// tst_appcontext_drain — review M1 回归：drainTasks 超时（worker 不轮询取消）
// 时 ~AppContext 不得析构服务（worker 闭包持其裸指针）；泄漏优于 UAF。
#include <QtTest>
#include <QTemporaryDir>
#include <QDir>
#include <QPointer>
#include <QSemaphore>
#include <memory>

#include "../src/app/appcontext.h"
#include "../src/services/paleotaskservice.h"
#include "../src/catalog/datacatalog.h"
#include "../src/qgis/qgisprojectservice.h"
#include "../src/io/dataimportservice.h"
#include "../src/workflow/realizationworkflow.h" // #973 批4：任务服务注入断言需要完整类型

class TestAppContextDrain : public QObject
{
  Q_OBJECT
private slots:
  void stuckWorkerKeepsServicesAlive();
  void serviceGraphBuildsWithoutMainWindow();
  void projectSwitchingRebindsWithoutMainWindow();
};

void TestAppContextDrain::serviceGraphBuildsWithoutMainWindow()
{
  AppContext ctx(QStringLiteral("/usr"));
  QVERIFY2(ctx.ready(), "AppContext failed to bring up QgisRuntime");
  // #973：业务依赖图由组装根独立构建，不依赖 PaleoMainWindow。
  QVERIFY(ctx.projectSvc());
  QVERIFY(ctx.layerSvc());
  QVERIFY(ctx.processingSvc());
  QVERIFY(ctx.editingSvc());
  QVERIFY(ctx.store());
  QVERIFY(ctx.manifest());
  QVERIFY(ctx.importSvc());
  QVERIFY(ctx.taskSvc());
  QVERIFY(ctx.previewDoc());
  QVERIFY(ctx.seismicTaskSvc());
  QVERIFY(ctx.petroPhysSvc());
  QVERIFY(ctx.storageGovernance());
  QVERIFY(ctx.wellSectionStore());
  QVERIFY(ctx.wellSectionFaultStore());
  QVERIFY(ctx.predictionWf());
  QVERIFY(ctx.constraintWf());
  QVERIFY(ctx.compositionWf());
  QVERIFY(ctx.validationWf());
  QVERIFY(ctx.griddingWf()); // #973 批2：网格化/面运算共享编排由组装根持有
  QVERIFY(ctx.registrationWf()); // #973 批3：临时配准编排由组装根持有
  QVERIFY(ctx.realizationWf()); // #973 批4：realization 集合编排由组装根持有
  QCOMPARE(ctx.realizationWf()->taskService(), ctx.taskSvc()); // 任务服务由组装根注入，不再靠视图 rebind 补针
  QVERIFY(ctx.pythonEnvSvc()); // #973 MAMCL 批：外部 Python 环境底座由组装根持有
  QVERIFY(ctx.mamclTool()); // #973 MAMCL 批：MAMCL 编排由组装根持有
  QVERIFY(ctx.mappingWorkbench());
  QVERIFY(ctx.versionStore());
  QVERIFY(ctx.versionCtl());
}

// #973 验收：工程切换在组装根层即可验证——catalog 同一实例随工程重开，
// 路径换绑不依赖 PaleoMainWindow。
void TestAppContextDrain::projectSwitchingRebindsWithoutMainWindow()
{
  AppContext ctx(QStringLiteral("/usr"));
  QVERIFY2(ctx.ready(), "AppContext failed to bring up QgisRuntime");
  DataCatalog *catalog = ctx.importSvc()->catalog();
  QVERIFY(catalog);
  QTemporaryDir dirA, dirB;
  QVERIFY(dirA.isValid() && dirB.isValid());
  const QString qgzA = dirA.filePath(QStringLiteral("a.qgz"));
  const QString qgzB = dirB.filePath(QStringLiteral("b.qgz"));

  QVERIFY2(ctx.projectSvc()->createProject(qgzA), "create project A");
  QTRY_VERIFY_WITH_TIMEOUT(catalog->isOpen(), 5000);
  const QString pathA = catalog->catalogPath();
  QVERIFY2(pathA.startsWith(QDir::cleanPath(dirA.path())), qPrintable(pathA));

  QVERIFY2(ctx.projectSvc()->createProject(qgzB), "switch to project B");
  QTRY_VERIFY_WITH_TIMEOUT(catalog->isOpen() &&
                           catalog->catalogPath().startsWith(QDir::cleanPath(dirB.path())), 5000);
  QCOMPARE(ctx.projectSvc()->projectPath(), qgzB);

  QVERIFY2(ctx.projectSvc()->openProject(qgzA), "switch back to project A");
  QTRY_VERIFY_WITH_TIMEOUT(catalog->isOpen() &&
                           catalog->catalogPath().startsWith(QDir::cleanPath(dirA.path())), 5000);
  QCOMPARE(ctx.projectSvc()->projectPath(), qgzA);
}

void TestAppContextDrain::stuckWorkerKeepsServicesAlive()
{
  auto *ctx = new AppContext(QStringLiteral("/usr"));
  QVERIFY2(ctx->ready(), "AppContext failed to bring up QgisRuntime");
  QPointer<PaleoTaskService> svc = ctx->taskSvc();
  QVERIFY(svc);
  auto gate = std::make_shared<QSemaphore>(0);
  auto entered = std::make_shared<QSemaphore>(0);
  svc->start(QStringLiteral("uncooperative"), [gate, entered](PaleoTask *) {
    entered->release();
    gate->acquire(); // 模拟不轮询取消的长 GDAL 调用
    return QString();
  });
  QVERIFY(entered->tryAcquire(1, 5000));
  QThreadPool *pool = svc->workerPool();
  delete ctx; // drainTasks 10 s 超时 → 必须不拆除服务
  QVERIFY2(svc, "task service destroyed under a running worker (UAF)");
  QCOMPARE(pool->activeThreadCount(), 1);
  gate->release();
  QVERIFY(pool->waitForDone(5000));
}

int main(int argc, char *argv[])
{
  if (qgetenv("QT_QPA_PLATFORM").isEmpty())
    qputenv("QT_QPA_PLATFORM", "offscreen");
  TestAppContextDrain tc;
  return QTest::qExec(&tc, argc, argv);
}
#include "tst_appcontext_drain.moc"

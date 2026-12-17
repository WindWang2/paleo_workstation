// 层：测试壳
// #975：同步测试执行器与生产执行器在只读、忙、取消、失败上逐字段一致。
// 空执行器立即返回同一结构化拒绝，不调用工作。
#include <QtTest>
#include "../support/paleo_qtest_batch.h"
#include <QThread>

#include "../../src/services/synctaskexecutor.h"

class TestSyncTaskExecutor : public QObject {
  Q_OBJECT
private slots:
  void readonlyBusyCancelAndFailureMatch();
  void missingExecutorDoesNotRun();
  void sessionGuardRejectsDocumentTaskAfterSessionChange();
};

#define CHECK_SAME_VERDICT(production, sync) \
  do { \
    QCOMPARE((production).stage, (sync).stage); \
    QCOMPARE((production).message, (sync).message); \
    QCOMPARE((production).state, (sync).state); \
    QCOMPARE((production).ran, (sync).ran); \
    QCOMPARE((production).accepted, (sync).accepted); \
  } while (0)

void TestSyncTaskExecutor::readonlyBusyCancelAndFailureMatch() {
  PaleoTaskService production;
  paleo::tasks::SyncTaskExecutor sync;
  const QString failure = QStringLiteral("解码失败");

  const auto readOnly = paleo::tasks::verdictFor(production, paleo::tasks::Gate::ReadOnly);
  const auto readOnlySync = paleo::tasks::verdictFor(sync, paleo::tasks::Gate::ReadOnly);
  CHECK_SAME_VERDICT(readOnly, readOnlySync);
  QCOMPARE(readOnly.stage, QStringLiteral("readonly"));
  QCOMPARE(readOnly.message, QStringLiteral("工程不可写，任务已拒绝"));
  QCOMPARE(readOnly.state, -1);
  QVERIFY(!readOnly.ran);
  QVERIFY(!readOnly.accepted);
  QCOMPARE(production.runningCount(), 0);

  const auto busy = paleo::tasks::verdictFor(production, paleo::tasks::Gate::Busy);
  const auto busySync = paleo::tasks::verdictFor(sync, paleo::tasks::Gate::Busy);
  CHECK_SAME_VERDICT(busy, busySync);
  QCOMPARE(busy.stage, QStringLiteral("busy"));
  QCOMPARE(busy.message, QStringLiteral("已有任务在进行，请等待完成或在任务中心取消"));
  QCOMPARE(busy.state, -1);
  QVERIFY(!busy.ran);
  QVERIFY(!busy.accepted);

  const auto cancelled = paleo::tasks::verdictFor(production, paleo::tasks::Gate::Cancel);
  const auto cancelledSync = paleo::tasks::verdictFor(sync, paleo::tasks::Gate::Cancel);
  CHECK_SAME_VERDICT(cancelled, cancelledSync);
  QCOMPARE(cancelled.stage, QStringLiteral("cancel"));
  QVERIFY(cancelled.message.isEmpty());
  QCOMPARE(cancelled.state, int(PaleoTask::State::Cancelled));
  QVERIFY(!cancelled.ran);
  QVERIFY(!cancelled.accepted);

  QThread *productionThread = nullptr;
  QThread *syncThread = nullptr;
  const auto failed = paleo::tasks::verdictFor(production, paleo::tasks::Gate::Failure, failure,
                                               &productionThread);
  const auto failedSync = paleo::tasks::verdictFor(sync, paleo::tasks::Gate::Failure, failure,
                                                   &syncThread);
  CHECK_SAME_VERDICT(failed, failedSync);
  QCOMPARE(failed.stage, QStringLiteral("failure"));
  QCOMPARE(failed.message, failure);
  QCOMPARE(failed.state, int(PaleoTask::State::Failed));
  QVERIFY(failed.ran);
  QVERIFY(!failed.accepted);
  QVERIFY(productionThread);
  QVERIFY(productionThread != QThread::currentThread());
  QCOMPARE(syncThread, QThread::currentThread());

  const auto threw = paleo::tasks::verdictFor(production, paleo::tasks::Gate::FailureException);
  const auto threwSync = paleo::tasks::verdictFor(sync, paleo::tasks::Gate::FailureException);
  CHECK_SAME_VERDICT(threw, threwSync);
  QCOMPARE(threw.stage, QStringLiteral("failure"));
  QCOMPARE(threw.message, QString::fromLocal8Bit("boom"));
  QCOMPARE(threw.state, int(PaleoTask::State::Failed));
  QVERIFY(threw.ran);
  QVERIFY(!threw.accepted);
}

void TestSyncTaskExecutor::sessionGuardRejectsDocumentTaskAfterSessionChange() {
  PaleoTaskService service;
  auto *document = service.start(
      QStringLiteral("document"), [](PaleoTask *) { return QString(); }, QString(), true);
  auto *application = service.startApplication(
      QStringLiteral("application"), [](PaleoTask *) { return QString(); });
  QVERIFY(document);
  QVERIFY(application);
  QVERIFY(document->belongsToSession(&service));
  QVERIFY(application->belongsToSession(&service));
  service.beginNewSession();
  QVERIFY(!document->belongsToSession(&service));
  QVERIFY(application->belongsToSession(&service));
  QVERIFY(document->belongsToSession(nullptr));
}

void TestSyncTaskExecutor::missingExecutorDoesNotRun() {
  const auto refused = paleo::tasks::missingExecutor();
  QCOMPARE(refused.stage, QStringLiteral("executor"));
  QCOMPARE(refused.message, QStringLiteral("没有任务服务，已拒绝在当前线程执行"));
  QCOMPARE(refused.state, -1);
  QVERIFY(!refused.ran);
  QVERIFY(!refused.accepted);
}

PALEO_QTEST_GUILESS_MAIN(TestSyncTaskExecutor)
#include "tst_synctaskexecutor.moc"

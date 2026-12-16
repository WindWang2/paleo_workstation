// 层：测试壳
#include "../vdbexchangeworkflow_testfixture.h"
#include "../support/paleo_qtest_batch.h"
#include <QTimer>

class TestVdbExchangeWorkflowLifecycle : public QObject {
  Q_OBJECT
private slots:
  void capturedGuardDiesWithWorkflow();
  void destructorWaitsForTrackedInteractiveJob();
  void destructorCancelsOwnJobAndKeepsSharedEngine();
  void projectCloseDoesNotStopSharedEngine();
  void failedResultReconcilesRecordAfterGenerationChange();
  void synchronousCallbackCanDeleteWorkflow();
};

void TestVdbExchangeWorkflowLifecycle::capturedGuardDiesWithWorkflow() {
  ImportProject project;
  PaleoTaskService tasks;
  VdbEngine engine;
  VdbTransferStore store;
  ProjectDataFacade facade;
  FolderImportWorkflow importer(&project.service, &tasks);
  facade.setCatalog(project.service.catalog(), project.directory.path());
  store.open(project.service.catalog());
  auto workflow = std::make_unique<FakeWorkflow>(&engine, &importer, &tasks, &store);
  workflow->setProject(&facade, project.service.catalog());
  workflow->captureImport = true;
  VdbDownloadRequest req; req.resources = {resource("r1", "VDB_1")};
  workflow->records.insert("r1", wire("VDB_1", "A1"));
  QVERIFY(workflow->downloadAndImport(req) > 0);
  QTRY_VERIFY(workflow->capturedGuard);
  const auto guard = workflow->capturedGuard;
  QTimer::singleShot(0, workflow.get(), [done = workflow->capturedImportDone] {
    done({}, QStringLiteral("cancelled"), true);
  });
  workflow.reset();
  QVERIFY(!guard());
}

void TestVdbExchangeWorkflowLifecycle::destructorWaitsForTrackedInteractiveJob() {
  ImportProject project;
  PaleoTaskService tasks;
  VdbEngine engine;
  VdbTransferStore store;
  ProjectDataFacade facade;
  FolderImportWorkflow importer(&project.service, &tasks);
  auto workflow = std::make_unique<FakeWorkflow>(&engine, &importer, &tasks, &store);
  workflow->deferInteractive = true;
  std::atomic_bool called{false};
  workflow->loadCatalog([&](const VdbCatalogSnapshot &, const VdbError &) { called.store(true); });
  QCOMPARE(workflow->deferredInteractiveJobs.size(), 1);
  QTimer::singleShot(0, workflow.get(), [done = workflow->deferredInteractiveJobs.front()] { done(); });
  workflow.reset();
  QVERIFY(called.load());
}

void TestVdbExchangeWorkflowLifecycle::destructorCancelsOwnJobAndKeepsSharedEngine() {
  ImportProject project;
  PaleoTaskService tasks;
  VdbEngine engine;
  VdbTransferStore store;
  ProjectDataFacade facade;
  FolderImportWorkflow importer(&project.service, &tasks);
  facade.setCatalog(project.service.catalog(), project.directory.path());
  store.open(project.service.catalog());
  auto workflow = std::make_unique<FakeWorkflow>(&engine, &importer, &tasks, &store);
  workflow->setProject(&facade, project.service.catalog());
  workflow->deferTransfer = true;
  VdbDownloadRequest req; req.resources = {resource("r1", "VDB_1")};
  workflow->records.insert("r1", wire("VDB_1", "A1"));
  const qint64 ownJob = workflow->downloadAndImport(req);
  QVERIFY(ownJob != 0);
  QCOMPARE(workflow->deferredTransfers.size(), 1);
  QTimer::singleShot(0, workflow.get(), [done = workflow->deferredTransfers.front()] { done({}); });
  std::atomic_bool entered{false}, release{false}, secondRan{false};
  QElapsedTimer clock; clock.start();
  engine.post(VdbLane::Interactive, [&](VdbGateway &, const VdbJobContext &) {
    entered.store(true);
    while (!release.load() && clock.elapsed() < 500) QThread::msleep(1);
    return VdbError{};
  });
  QTRY_VERIFY(entered.load());
  workflow.reset();
  release.store(true);
  engine.post(VdbLane::Interactive, [&](VdbGateway &, const VdbJobContext &) {
    secondRan.store(true);
    return VdbError{};
  });
  QTRY_VERIFY_WITH_TIMEOUT(secondRan.load(), 3000);
}

void TestVdbExchangeWorkflowLifecycle::projectCloseDoesNotStopSharedEngine() {
  Harness h;
  std::atomic_bool entered{false}, release{false}, secondRan{false};
  QElapsedTimer clock; clock.start();
  h.engine.post(VdbLane::Interactive, [&](VdbGateway &, const VdbJobContext &) {
    entered.store(true);
    while (!release.load() && clock.elapsed() < 500) QThread::msleep(1);
    return VdbError{};
  });
  QTRY_VERIFY(entered.load());
  h.workflow.projectAboutToClose();
  h.engine.post(VdbLane::Interactive, [&](VdbGateway &, const VdbJobContext &) {
    secondRan.store(true);
    return VdbError{};
  });
  release.store(true);
  QTRY_VERIFY_WITH_TIMEOUT(secondRan.load(), 3000);
}

void TestVdbExchangeWorkflowLifecycle::failedResultReconcilesRecordAfterGenerationChange() {
  Harness h;
  VdbDownloadRequest req; req.resources = {resource("r1", "VDB_1")};
  h.workflow.requestError = {VdbErrorKind::Network, "request failed"};
  QSignalSpy finished(&h.workflow, &VdbExchangeWorkflow::downloadFinished);
  QVERIFY(h.workflow.downloadAndImport(req) > 0);
  h.workflow.setProject(&h.facade, h.project.service.catalog());
  QVERIFY(finished.wait(30000));
  const auto rows = qvariant_cast<QVector<VdbDownloadResult>>(finished.first().at(1));
  QCOMPARE(rows.size(), 1); QCOMPARE(rows.front().outcome, VdbDownloadOutcome::Failed);
  const auto *transfer = h.store.find(rows.front().transferId);
  QVERIFY(transfer); QCOMPARE(transfer->stage, VdbTransferStage::Failed);
  QCOMPARE(transfer->errorType, QString("Network"));
}

void TestVdbExchangeWorkflowLifecycle::synchronousCallbackCanDeleteWorkflow() {
  ImportProject project;
  PaleoTaskService tasks;
  VdbEngine engine;
  VdbTransferStore store;
  ProjectDataFacade facade;
  FolderImportWorkflow importer(&project.service, &tasks);
  auto workflow = std::make_unique<FakeWorkflow>(&engine, &importer, &tasks, &store);
  bool called = false;
  workflow->loadCatalog([&](const VdbCatalogSnapshot &, const VdbError &) {
    called = true;
    workflow.reset();
  });
  QVERIFY(called);
}

PALEO_QTEST_GUILESS_MAIN(TestVdbExchangeWorkflowLifecycle)
#include "tst_vdbexchangeworkflow_lifecycle.moc"

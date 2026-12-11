// 层：测试壳
#include "vdbexchangeworkflow_testfixture.h"
#include <QSemaphore>
#include <QTimer>

class TestVdbExchangeWorkflow : public QObject {
  Q_OBJECT
private slots:
  void initTestCase() { qRegisterMetaType<QVector<VdbDownloadResult>>(); }
  void downloadImportsFiveDatasets();
  void identicalContentIsAlreadyInProject();
  void conversionFailureIsRecorded();
  void cancelKeepsFinishedRows();
  void doubleClickStartsOneJob();
  void projectCloseCancelsTransfer();
  void noProjectReportsFailure();
  void wellDataNeedsAnExistingWell();
  void projectMetadataIsPublished();
  void gatewayErrorsKeepTheirKinds_data();
  void gatewayErrorsKeepTheirKinds();
  void postJobRejectionSettlesEveryResource();
  void completionErrorSettlesPositiveJob();
  void cancelledCompletionSettlesMissingRecords();
  void oldGenerationCannotDedupOrImportIntoNewProject();
  void importGuardPreventsCrossProjectCommit();
};
void TestVdbExchangeWorkflow::downloadImportsFiveDatasets() {
  Harness h;
  QVERIFY(h.store.isOpen());
  const auto req = request();
  for (const auto &item : req.resources) h.workflow.records.insert(item.resourceId, wire(item.typeCode, "A1"));
  const auto results = run(h.workflow, req);
  QCOMPARE(results.size(), 5);
  for (const auto &row : results) QCOMPARE(row.outcome, VdbDownloadOutcome::Imported);
  const auto wells = h.facade.wells();
  QCOMPARE(wells.size(), 1);
  QCOMPARE(wells.front().name, QString("A1"));
  QVERIFY(!h.facade.topsFor(wells.front().id).isEmpty());
  QVERIFY(!h.facade.tdTableFor(wells.front().id).isEmpty());
  QVERIFY(h.facade.trajectoryFor(wells.front().id).has_value());
  const auto assets = h.project.service.catalog()->assets();
  QCOMPARE(assets.size(), 5);
  for (const auto &asset : assets) {
    const auto version = h.project.service.catalog()->currentVersion(asset.id);
    const auto vdb = version.extra.value("vdb").toMap();
    QVERIFY(vdb.contains("typeCode")); QVERIFY(vdb.contains("resourceId"));
    QVERIFY(vdb.contains("sha256")); QVERIFY(vdb.contains("uploadLogId"));
    QVERIFY(vdb.contains("wellboreName"));
  }
}
void TestVdbExchangeWorkflow::identicalContentIsAlreadyInProject() {
  Harness h;
  const auto req = request();
  for (const auto &item : req.resources) h.workflow.records.insert(item.resourceId, wire(item.typeCode, "A1"));
  QCOMPARE(run(h.workflow, req).size(), 5);
  QStringList versions;
  for (const auto &asset : h.project.service.catalog()->assets())
    versions << h.project.service.catalog()->currentVersion(asset.id).id;
  const auto again = run(h.workflow, req);
  QCOMPARE(again.size(), 5);
  for (const auto &row : again) QCOMPARE(row.outcome, VdbDownloadOutcome::AlreadyInProject);
  QStringList after;
  for (const auto &asset : h.project.service.catalog()->assets())
    after << h.project.service.catalog()->currentVersion(asset.id).id;
  QCOMPARE(after, versions);
}
void TestVdbExchangeWorkflow::conversionFailureIsRecorded() {
  Harness h;
  const auto req = request();
  for (const auto &item : req.resources) h.workflow.records.insert(item.resourceId, wire(item.typeCode, "A1"));
  h.workflow.failure = "r3";
  const auto results = run(h.workflow, req);
  QCOMPARE(results.size(), 5);
  for (const auto &row : results) {
    if (row.resourceId == "r3") {
      QCOMPARE(row.outcome, VdbDownloadOutcome::Failed);
      const auto *transfer = h.store.find(row.transferId);
      QVERIFY(transfer); QCOMPARE(transfer->errorType, QString("PlatformFailure"));
      QCOMPARE(transfer->errorText, QString("platform said no"));
    } else QCOMPARE(row.outcome, VdbDownloadOutcome::Imported);
  }
}
void TestVdbExchangeWorkflow::cancelKeepsFinishedRows() {
  Harness h;
  const auto req = request();
  for (const auto &item : req.resources) h.workflow.records.insert(item.resourceId, wire(item.typeCode, "A1"));
  h.workflow.onDownload = [&](const QString &id) { if (id == "r3") h.workflow.activeTask->requestCancel(); };
  const auto results = run(h.workflow, req);
  QCOMPARE(results.size(), 5);
  QCOMPARE(results[0].outcome, VdbDownloadOutcome::Imported);
  QCOMPARE(results[1].outcome, VdbDownloadOutcome::Cancelled);
  const auto *transfer = h.store.find(results[1].transferId);
  QVERIFY(transfer); QCOMPARE(transfer->stage, VdbTransferStage::Cancelled);
}
void TestVdbExchangeWorkflow::doubleClickStartsOneJob() {
  Harness h;
  VdbDownloadRequest req;
  req.resources = {resource("r1", "VDB_1")};
  h.workflow.records.insert("r1", wire("VDB_1", "A1"));
  QSignalSpy finished(&h.workflow, &VdbExchangeWorkflow::downloadFinished);
  const qint64 first = h.workflow.downloadAndImport(req);
  const qint64 second = h.workflow.downloadAndImport(req);
  QVERIFY(first != 0); QCOMPARE(first, second); QCOMPARE(h.tasks.tasks().size(), 1);
  QVERIFY(finished.wait(30000));
  const auto rows = qvariant_cast<QVector<VdbDownloadResult>>(finished.first().at(1));
  QCOMPARE(rows.size(), 1); QCOMPARE(rows.front().outcome, VdbDownloadOutcome::Imported);
  QCOMPARE(h.tasks.tasks().size(), 1);
}
void TestVdbExchangeWorkflow::projectCloseCancelsTransfer() {
  Harness h;
  VdbDownloadRequest req;
  req.resources = {resource("r1", "VDB_1"), resource("r3", "VDB_3")};
  for (const auto &item : req.resources) h.workflow.records.insert(item.resourceId, wire(item.typeCode, "A1"));
  h.workflow.onDownload = [&](const QString &id) {
    if (id != "r3") return;
    QCoreApplication::processEvents();
    const auto records = h.store.records();
    if (!records.isEmpty()) h.store.update(records.first().id, [](VdbTransferRecord &record) {
      record.stage = VdbTransferStage::Imported; record.assetId = "already-done";
    });
    h.workflow.projectAboutToClose();
  };
  const auto results = run(h.workflow, req);
  QCOMPARE(results.size(), 2);
  QCOMPARE(results[1].outcome, VdbDownloadOutcome::Cancelled);
  QVERIFY(!h.store.isOpen());
  const auto records = h.store.records();
  QCOMPARE(records.size(), 2);
  QCOMPARE(records[0].stage, VdbTransferStage::Imported);
  QCOMPARE(records[0].assetId, QString("already-done"));
  QCOMPARE(records[1].stage, VdbTransferStage::Cancelled);
}
void TestVdbExchangeWorkflow::noProjectReportsFailure() {
  Harness h;
  h.workflow.setProject(nullptr, nullptr);
  QSignalSpy finished(&h.workflow, &VdbExchangeWorkflow::downloadFinished);
  QCOMPARE(h.workflow.downloadAndImport({}), qint64(0));
  QVERIFY(finished.wait(3000));
  const auto rows = qvariant_cast<QVector<VdbDownloadResult>>(finished.first().at(1));
  QCOMPARE(rows.size(), 1);
  QCOMPARE(rows.front().outcome, VdbDownloadOutcome::Failed);
  QVERIFY(rows.front().message.contains(QStringLiteral("没有打开的工程")));
}
void TestVdbExchangeWorkflow::wellDataNeedsAnExistingWell() {
  Harness h;
  VdbDownloadRequest req;
  req.resources = {resource("r3", "VDB_3")};
  h.workflow.records.insert("r3", wire("VDB_3", "A1"));
  auto rows = run(h.workflow, req);
  QCOMPARE(rows.size(), 1); QCOMPARE(rows.front().outcome, VdbDownloadOutcome::Failed);
  QVERIFY(rows.front().message.contains(QStringLiteral("工程里没有井 A1，先下载它的井头信息")));
  req.resources = {resource("r1", "VDB_1"), resource("r3", "VDB_3")};
  h.workflow.records.insert("r1", wire("VDB_1", "A1"));
  rows = run(h.workflow, req);
  QCOMPARE(rows.size(), 2);
  for (const auto &row : rows) QCOMPARE(row.outcome, VdbDownloadOutcome::Imported);
}
void TestVdbExchangeWorkflow::projectMetadataIsPublished() {
  Harness h;
  QSignalSpy changed(&h.workflow, &VdbExchangeWorkflow::projectChanged);
  h.workflow.setProject(&h.facade, h.project.service.catalog(), true, "EPSG:32650");
  QCOMPARE(changed.size(), 1);
  QVERIFY(h.workflow.projectHasGeoreference());
  QCOMPARE(h.workflow.projectCrs(), QString("EPSG:32650"));
}

void TestVdbExchangeWorkflow::gatewayErrorsKeepTheirKinds_data() {
  QTest::addColumn<int>("stage");
  QTest::newRow("request") << 0;
  QTest::newRow("status") << 1;
  QTest::newRow("download") << 2;
}
void TestVdbExchangeWorkflow::gatewayErrorsKeepTheirKinds() {
  QFETCH(int, stage);
  Harness h;
  VdbDownloadRequest req; req.resources = {resource("r1", "VDB_1")};
  h.workflow.records.insert("r1", wire("VDB_1", "A1"));
  QString expected;
  if (stage == 0) { h.workflow.requestError = {VdbErrorKind::Network, "request failed"}; expected = "Network"; }
  if (stage == 1) { h.workflow.statusError = {VdbErrorKind::Limit, "status limited"}; expected = "Limit"; }
  if (stage == 2) { h.workflow.downloadError = {VdbErrorKind::LocalFile, "disk failed"}; expected = "LocalFile"; }
  const auto rows = run(h.workflow, req);
  QCOMPARE(rows.size(), 1); QCOMPARE(rows.front().outcome, VdbDownloadOutcome::Failed);
  const auto *transfer = h.store.find(rows.front().transferId);
  QVERIFY(transfer); QCOMPARE(transfer->errorType, expected);
}
void TestVdbExchangeWorkflow::postJobRejectionSettlesEveryResource() {
  Harness h;
  VdbDownloadRequest req; req.resources = {resource("r1", "VDB_1"), resource("r3", "VDB_3")};
  h.workflow.records.insert("r1", wire("VDB_1", "A1"));
  h.workflow.records.insert("r3", wire("VDB_3", "A1"));
  h.workflow.rejectJobs = true;
  QSignalSpy finished(&h.workflow, &VdbExchangeWorkflow::downloadFinished);
  QCOMPARE(h.workflow.downloadAndImport(req), qint64(0));
  if (finished.isEmpty()) QVERIFY(finished.wait(3000));
  QCOMPARE(finished.size(), 1);
  const auto rows = qvariant_cast<QVector<VdbDownloadResult>>(finished.first().at(1));
  QCOMPARE(rows.size(), 2);
  for (const auto &row : rows) QCOMPARE(row.outcome, VdbDownloadOutcome::Failed);
  QCOMPARE(h.tasks.tasks().size(), 1);
  QTRY_COMPARE(h.tasks.tasks().front()->state(), PaleoTask::State::Failed);
  for (const auto &transfer : h.store.records()) QCOMPARE(transfer.stage, VdbTransferStage::Failed);
}
void TestVdbExchangeWorkflow::cancelledCompletionSettlesMissingRecords() {
  Harness h;
  VdbDownloadRequest req; req.resources = {resource("r1", "VDB_1")};
  h.workflow.cancelWithoutRun = true;
  QSignalSpy finished(&h.workflow, &VdbExchangeWorkflow::downloadFinished);
  QVERIFY(h.workflow.downloadAndImport(req) > 0);
  QVERIFY(finished.wait(30000));
  const auto rows = qvariant_cast<QVector<VdbDownloadResult>>(finished.first().at(1));
  QCOMPARE(rows.size(), 1); QCOMPARE(rows.front().outcome, VdbDownloadOutcome::Cancelled);
  const auto *transfer = h.store.find(rows.front().transferId);
  QVERIFY(transfer); QCOMPARE(transfer->stage, VdbTransferStage::Cancelled);
}






void TestVdbExchangeWorkflow::completionErrorSettlesPositiveJob() {
  Harness h;
  VdbDownloadRequest req; req.resources = {resource("r1", "VDB_1"), resource("r3", "VDB_3")};
  h.workflow.records.insert("r1", wire("VDB_1", "A1"));
  h.workflow.records.insert("r3", wire("VDB_3", "A1"));
  h.workflow.completionError = {VdbErrorKind::Configuration, "engine rejected completion"};
  QSignalSpy finished(&h.workflow, &VdbExchangeWorkflow::downloadFinished);
  const qint64 id = h.workflow.downloadAndImport(req);
  QVERIFY(id > 0);
  QVERIFY(finished.wait(30000));
  const auto rows = qvariant_cast<QVector<VdbDownloadResult>>(finished.first().at(1));
  QCOMPARE(rows.size(), 2);
  for (const auto &row : rows) {
    QCOMPARE(row.outcome, VdbDownloadOutcome::Failed);
    const auto *transfer = h.store.find(row.transferId);
    QVERIFY(transfer); QCOMPARE(transfer->stage, VdbTransferStage::Failed);
    QCOMPARE(transfer->errorType, QString("Configuration"));
  }
  QCOMPARE(h.tasks.tasks().size(), 1);
  QTRY_COMPARE(h.tasks.tasks().front()->state(), PaleoTask::State::Failed);
}









void TestVdbExchangeWorkflow::oldGenerationCannotDedupOrImportIntoNewProject() {
  QTemporaryDir next;
  QVERIFY(next.isValid());
  Harness h;
  ProjectDataFacade nextFacade;
  VdbDownloadRequest req; req.resources = {resource("r1", "VDB_1")};
  h.workflow.records.insert("r1", wire("VDB_1", "A1"));
  h.workflow.deferTransfer = true;
  const qint64 oldJob = h.workflow.downloadAndImport(req);
  h.workflow.projectAboutToClose();
  h.project.service.setProjectDir(next.path());
  nextFacade.setCatalog(h.project.service.catalog(), next.path());
  h.workflow.setProject(&nextFacade, h.project.service.catalog());
  h.store.open(h.project.service.catalog(), nullptr);
  const qint64 newJob = h.workflow.downloadAndImport(req);
  QVERIFY(oldJob != 0); QVERIFY(newJob != 0); QVERIFY(oldJob != newJob);
  QCOMPARE(h.workflow.deferredTransfers.size(), 2);
  h.workflow.deferredTransfers[0]({});
  QCoreApplication::processEvents();
  QVERIFY(h.project.service.catalog()->assets().isEmpty());
  h.workflow.deferredTransfers[1]({});
  QTRY_COMPARE(h.project.service.catalog()->assets().size(), 1);
}

void TestVdbExchangeWorkflow::importGuardPreventsCrossProjectCommit() {
  ImportProject next;
  Harness h;
  ProjectDataFacade nextFacade;
  nextFacade.setCatalog(next.service.catalog(), next.directory.path());
  h.workflow.captureImport = true;
  VdbDownloadRequest req; req.resources = {resource("r1", "VDB_1")};
  h.workflow.records.insert("r1", wire("VDB_1", "A1"));
  QVERIFY(h.workflow.downloadAndImport(req) > 0);
  QTRY_VERIFY(h.workflow.capturedGuard);
  QTRY_VERIFY(h.workflow.capturedImportDone);
  QVERIFY(h.workflow.capturedGuard());
  h.workflow.setProject(&nextFacade, next.service.catalog());
  QVERIFY(!h.workflow.capturedGuard());
  h.workflow.capturedImportDone({}, QStringLiteral("cancelled"), true);
  QCoreApplication::processEvents();
  QVERIFY(h.project.service.catalog()->assets().isEmpty());
  QVERIFY(next.service.catalog()->assets().isEmpty());
}





QTEST_GUILESS_MAIN(TestVdbExchangeWorkflow)
#include "tst_vdbexchangeworkflow.moc"

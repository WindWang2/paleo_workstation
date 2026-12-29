// 层：测试壳
#include "../vdbexchangeworkflow_testfixture.h"
#include "../support/paleo_qtest_batch.h"
#include <QMutex>
#include <QMutexLocker>
#include <QSemaphore>
#include <QThread>

#include <atomic>
#include <cmath>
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
  void aLogResourceIsBoundByTheWellInItsHeader();
  void wellsAreRecognisedTheWayTheImporterDoes();
  void aWellHeadTableTellsTheImporterItsCoordinateSystem();
  void projectMetadataIsPublished();
  void gatewayErrorsKeepTheirKinds_data();
  void gatewayErrorsKeepTheirKinds();
  void postJobRejectionSettlesEveryResource();
  void completionErrorSettlesPositiveJob();
  void cancelledCompletionSettlesMissingRecords();
  void oldGenerationCannotDedupOrImportIntoNewProject();
  void importGuardPreventsCrossProjectCommit();
  void targetCrsConvertsARowThatDeclaresItsOwnCoordinateSystem();
  void targetCrsWithoutAnySourceCrsFailsInsteadOfPassingThrough();
  void autoProjectCrsTransformsDownloadAndResolvesWireWkt();
  void concurrentDownloadRunsWorkersInParallel();
  void downloadProgressAndPreviewDownloads();
  void vdb1RequestsWgs84AndSanitizesOverPrecisionOrMeterLatLon();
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

// 平台上测井资源的名字是曲线集的名字，不是井名（本机模拟器的夹具叫 “SYN-01 standard gamma”，LAS 头里写的是
// WELL. SYN-01）。井身份取 LAS 头的 WELL——与导入器同一条绑定规则（LasParser::readWellInfo）。
void TestVdbExchangeWorkflow::aLogResourceIsBoundByTheWellInItsHeader() {
  Harness h;
  auto req = request();
  for (const auto &item : req.resources) h.workflow.records.insert(item.resourceId, wire(item.typeCode, "A1"));
  auto &log = req.resources.last();
  QCOMPARE(log.typeCode, QString("VDB_5"));
  log.resourceName = "A1 standard gamma";
  auto rows = run(h.workflow, req);
  QCOMPARE(rows.size(), 5);
  QCOMPARE(rows.last().outcome, VdbDownloadOutcome::Imported);
  QVERIFY(!rows.last().wellId.isEmpty()); // 认得出是哪口井的曲线

  // 头里的井名工程里没有、这一批里也没有它的井头：照旧拦下，点名的是头里的井，不是资源名。
  Harness other;
  other.workflow.logBytes = "~Version Information\nVERS. 2.0:\nWRAP. NO:\n~Well\nWELL. B9 : WELL\n"
                            "~Curve\nDEPT.M :\nGR.API :\n~A DEPT GR\n100.0 50.0\n101.0 51.0\n";
  VdbDownloadRequest alone;
  alone.resources = {resource("r5", "VDB_5")};
  alone.resources.last().resourceName = "B9 curves";
  rows = run(other.workflow, alone);
  QCOMPARE(rows.size(), 1);
  QCOMPARE(rows.front().outcome, VdbDownloadOutcome::Failed);
  QVERIFY(rows.front().message.contains(QStringLiteral("工程里没有井 B9，先下载它的井头信息")));
}

// 认井与导入器同一条规矩。分层、井斜、时深在导入器里按归一化之后的名字比（DataCatalog::normalizeWellName：
// 去掉空格、连字符、下划线，不分大小写），导入前的绑定检查也照此——井名只差在写法上的（A-1 / A1）不再被
// 「工程里没有井」拦下。测井紧一步：导入器只在井名逐字相同（不分大小写）时把曲线归到已有井，写法不同的
// 要用户显式选井（ensureWell），这里替不了它——原样交过去，报的是导入器那条准确的原因。
void TestVdbExchangeWorkflow::wellsAreRecognisedTheWayTheImporterDoes() {
  const auto lasHeader = [](const QString &well) {
    return QByteArray("~Version Information\nVERS. 2.0:\nWRAP. NO:\n~Well\nWELL. ") + well.toUtf8() +
           " : WELL\n~Curve\nDEPT.M :\nGR.API :\n~A DEPT GR\n100.0 50.0\n101.0 51.0\n";
  };
  VdbDownloadRequest withHead; // 井头 A1，加一项井名写法不同的数据
  withHead.resources = {resource("r1", "VDB_1"), resource("r3", "VDB_3"), resource("r5", "VDB_5")};
  const auto stage = [](Harness &h, const VdbDownloadRequest &request) {
    for (const auto &item : request.resources)
      h.workflow.records.insert(item.resourceId, wire(item.typeCode, "A1"));
  };
  { // 这一批里带着井头（A1），分层记录里的井名是 A-1
    Harness h;
    stage(h, withHead);
    h.workflow.records.insert("r3", wire("VDB_3", "A-1"));
    const auto rows = run(h.workflow, withHead);
    QCOMPARE(rows.size(), 3);
    QCOMPARE(rows[1].outcome, VdbDownloadOutcome::Imported);
    QVERIFY(!rows[1].wellId.isEmpty());
  }
  { // 井早先就在工程里（A-1），后来单独下它的分层（记录里写 A1）
    Harness h;
    VdbDownloadRequest headOnly;
    headOnly.resources = {resource("r1", "VDB_1")};
    h.workflow.records.insert("r1", wire("VDB_1", "A-1"));
    const auto heads = run(h.workflow, headOnly);
    QCOMPARE(heads.size(), 1);
    QVERIFY2(heads.front().outcome == VdbDownloadOutcome::Imported, qPrintable(heads.front().message));
    VdbDownloadRequest topsOnly;
    topsOnly.resources = {resource("r3", "VDB_3")};
    h.workflow.records.insert("r3", wire("VDB_3", "A1"));
    const auto rows = run(h.workflow, topsOnly);
    QCOMPARE(rows.size(), 1);
    QVERIFY2(rows.front().outcome == VdbDownloadOutcome::Imported, qPrintable(rows.front().message));
    QVERIFY(!rows.front().wellId.isEmpty());
  }
  { // 测井：头里的井名只差大小写（a1 / A1），导入器照收
    Harness h;
    stage(h, withHead);
    h.workflow.logBytes = lasHeader("a1");
    const auto rows = run(h.workflow, withHead);
    QCOMPARE(rows.size(), 3);
    QVERIFY2(rows.last().outcome == VdbDownloadOutcome::Imported, qPrintable(rows.last().message));
    QVERIFY(!rows.last().wellId.isEmpty());
  }
  { // 测井：头里的井名只差分隔符（A 1 / A1），导入器要求显式选井——照它的原话报，不是「工程里没有井」
    Harness h;
    stage(h, withHead);
    h.workflow.logBytes = lasHeader("A 1");
    const auto rows = run(h.workflow, withHead);
    QCOMPARE(rows.size(), 3);
    QCOMPARE(rows.last().outcome, VdbDownloadOutcome::Failed);
    QVERIFY2(rows.last().message.contains(QStringLiteral("规范化后相同")), qPrintable(rows.last().message));
  }
}

// 走到导入这一步就拦下（不真导入），交出编排交给导入器的表映射。
bool captureMapping(FakeWorkflow &workflow, const VdbDownloadRequest &request, QVariantMap *mapping) {
  QSignalSpy finished(&workflow, &VdbExchangeWorkflow::downloadFinished);
  workflow.captureImport = true;
  const qint64 id = workflow.downloadAndImport(request);
  for (int waited = 0; id > 0 && !workflow.capturedImportDone && waited < 30000; waited += 10) QTest::qWait(10);
  const bool captured = static_cast<bool>(workflow.capturedImportDone);
  if (captured) *mapping = workflow.capturedMappings.value(workflow.capturedPaths.first());
  if (workflow.capturedImportDone) workflow.capturedImportDone({}, QString(), false); // 让这一单收尾
  for (int waited = 0; captured && finished.isEmpty() && waited < 30000; waited += 10) QTest::qWait(10);
  return captured;
}

// 一行只有经纬度、没声明坐标系的井头。
QVector<VdbWireRecord> geographicHead(const QString &well) {
  return {record({{"Well_Name", VdbWireValue::fromString(well)},
                  {"Wellbore_Name", VdbWireValue::fromString("WB1")},
                  {"Longitude", VdbWireValue::fromNumber(117.5)},
                  {"Latitude", VdbWireValue::fromNumber(37.1)},
                  {"KB", VdbWireValue::fromNumber(30)},
                  {"Drilled_MD", VdbWireValue::fromNumber(1200)}})};
}

// 工程有坐标系时，导入器要求井口表声明坐标系（#664 的硬闸：空的来源不进有坐标系的工程）。VDB 的井头表是编排
// 现写的、没有表头，坐标系只能随表交给导入器：“沿用来源”时是来源坐标系（行自己的声明 → 经纬度行按 EPSG:4326
// → 资源行的坐标系，与换算时逐行的取法一致），选了目标坐标系时就是目标坐标系。
void TestVdbExchangeWorkflow::aWellHeadTableTellsTheImporterItsCoordinateSystem() {
  const auto georeferenced = [](Harness &h) {
    PaleoGeoreference reference;
    reference.kind = QStringLiteral("crs");
    reference.sourceCrs = QStringLiteral("EPSG:32650");
    h.project.service.setGeoreference(reference);
  };
  VdbDownloadRequest req;
  req.resources = {resource("r1", "VDB_1")};
  auto declared = wire("VDB_1", "A1");
  declared.first().set("Horizontal_coordinate_system", VdbWireValue::fromString("EPSG:32650"));

  { // 沿用来源，行自己声明了坐标系
    Harness h;
    georeferenced(h);
    h.workflow.records.insert("r1", declared);
    const auto rows = run(h.workflow, req);
    QCOMPARE(rows.size(), 1);
    QVERIFY2(rows.front().outcome == VdbDownloadOutcome::Imported, qPrintable(rows.front().message));
  }
  { // 沿用来源，行没声明、资源行给了坐标系：表映射里带着它
    Harness h;
    georeferenced(h);
    auto fromResource = req;
    fromResource.resources.first().crs = "EPSG:32650";
    h.workflow.records.insert("r1", wire("VDB_1", "A1"));
    QVariantMap mapping;
    QVERIFY(captureMapping(h.workflow, fromResource, &mapping));
    QCOMPARE(mapping.value("crs").toString(), QString("EPSG:32650"));
  }
  { // 行是经纬度、没声明坐标系：与换算时逐行的取法一致，按 EPSG:4326
    Harness h;
    georeferenced(h);
    h.workflow.records.insert("r1", geographicHead("A1"));
    QVariantMap mapping;
    QVERIFY(captureMapping(h.workflow, req, &mapping));
    QCOMPARE(mapping.value("crs").toString(), QString("EPSG:4326"));
  }
  { // 各行声明的坐标系不一样：一张没有表头的表说不出两种坐标系，不给（有坐标系的工程里照旧由导入器的硬闸拦下）
    Harness h;
    georeferenced(h);
    auto other = wire("VDB_1", "A2");
    other.first().set("Horizontal_coordinate_system", VdbWireValue::fromString("EPSG:4326"));
    auto mixed = declared;
    mixed += other;
    h.workflow.records.insert("r1", mixed);
    QVariantMap mapping;
    QVERIFY(captureMapping(h.workflow, req, &mapping));
    QVERIFY(!mapping.contains("crs"));
  }
  { // 换算到了目标坐标系：表里的坐标是目标坐标系的，交给导入器的也是它
    Harness h;
    h.workflow.records.insert("r1", declared);
    auto converted = req;
    converted.crs = "EPSG:4326";
    QVariantMap mapping;
    QVERIFY(captureMapping(h.workflow, converted, &mapping));
    QCOMPARE(mapping.value("crs").toString(), QString("EPSG:4326"));
  }
  { // 换算过、工程又有坐标系：一路导得进去
    Harness h;
    georeferenced(h);
    h.workflow.records.insert("r1", declared);
    auto converted = req;
    converted.crs = "EPSG:4326";
    const auto rows = run(h.workflow, converted);
    QCOMPARE(rows.size(), 1);
    QVERIFY2(rows.front().outcome == VdbDownloadOutcome::Imported, qPrintable(rows.front().message));
  }
  { // 工程没有坐标系：坐标原样进工程，坐标系记在版本上（导入器据此核对这个坐标系它认得）
    Harness h;
    h.workflow.records.insert("r1", declared);
    const auto rows = run(h.workflow, req);
    QCOMPARE(rows.size(), 1);
    QVERIFY2(rows.front().outcome == VdbDownloadOutcome::Imported, qPrintable(rows.front().message));
    const auto version = h.project.service.catalog()->currentVersion(rows.front().assetId);
    QCOMPARE(version.extra.value("wellCoordinatesCrs").toString(), QString("EPSG:32650"));
  }
  { // 哪里都没声明：不替导入器编一个坐标系，照旧是导入器的硬闸拦下
    Harness h;
    georeferenced(h);
    h.workflow.records.insert("r1", wire("VDB_1", "A1"));
    const auto rows = run(h.workflow, req);
    QCOMPARE(rows.size(), 1);
    QCOMPARE(rows.front().outcome, VdbDownloadOutcome::Failed);
    QVERIFY2(rows.front().message.contains(QStringLiteral("井点坐标系未知")), qPrintable(rows.front().message));
  }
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
  h.store.open(h.project.service.catalog());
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





// 选了“工程坐标系”：行自己声明了坐标系就照声明换算；资源行没带坐标系（crs 为空）也要换（设计 §6.4）。
void TestVdbExchangeWorkflow::targetCrsConvertsARowThatDeclaresItsOwnCoordinateSystem() {
  Harness h;
  h.workflow.captureImport = true; // 暂存表留在手里：直接看换算结果
  auto head = wire("VDB_1", "A1").first();
  head.set("Horizontal_coordinate_system", VdbWireValue::fromString("EPSG:32650"));
  h.workflow.records.insert("r1", {head});
  VdbDownloadRequest req;
  req.crs = "EPSG:4326";
  req.resources = {resource("r1", "VDB_1")}; // 资源行的 crs 是空的
  QSignalSpy finished(&h.workflow, &VdbExchangeWorkflow::downloadFinished);
  QVERIFY(h.workflow.downloadAndImport(req) > 0);
  QTRY_VERIFY(h.workflow.capturedImportDone);
  QString table;
  for (const QString &path : h.workflow.capturedPaths)
    if (path.endsWith(QStringLiteral(".dat"))) table = path;
  QVERIFY(!table.isEmpty());
  QFile file(table);
  QVERIFY(file.open(QIODevice::ReadOnly));
  const QStringList cells =
      QString::fromUtf8(file.readAll()).split(QLatin1Char('\n')).first().split(QLatin1Char('\t'));
  QVERIFY(cells.size() >= 3);
  // EPSG:32650 的中央经线是 117°E：X 正好 500000，换算后经度就是 117；纬度落在 37° 附近。
  QVERIFY2(std::abs(cells[1].toDouble() - 117.0) < 0.0001, qPrintable(cells.join(QLatin1Char('|'))));
  QVERIFY(cells[2].toDouble() > 36.5 && cells[2].toDouble() < 37.5);
  h.workflow.capturedImportDone({}, QString(), false); // 假导入不回行：收不到行就停在导入这一步
  QTRY_COMPARE(finished.size(), 1);
  const auto results = qvariant_cast<QVector<VdbDownloadResult>>(finished.first().at(1));
  QCOMPARE(results.size(), 1);
  QCOMPARE(results.front().errorType, QString("Import")); // 换算过了：失败点不在 Conversion
}

// 目标坐标系选了、却没有任何来源可依据：这一项按失败收场并写明原因，不能悄悄按原坐标进工程
// （传输记录会把它记成工程坐标系）。
void TestVdbExchangeWorkflow::targetCrsWithoutAnySourceCrsFailsInsteadOfPassingThrough() {
  Harness h;
  h.workflow.records.insert("r1", wire("VDB_1", "A1")); // X/Y 投影坐标，没声明坐标系
  VdbDownloadRequest req;
  req.crs = "EPSG:32650";
  req.resources = {resource("r1", "VDB_1")};
  const auto results = run(h.workflow, req);
  QCOMPARE(results.size(), 1);
  QCOMPARE(results.front().outcome, VdbDownloadOutcome::Failed);
  const auto *transfer = h.store.find(results.front().transferId);
  QVERIFY(transfer);
  QCOMPARE(transfer->errorType, QString("Conversion"));
  QVERIFY(results.front().message.contains(QStringLiteral("坐标系")));
  QVERIFY(h.facade.wells().isEmpty());
}

void TestVdbExchangeWorkflow::autoProjectCrsTransformsDownloadAndResolvesWireWkt() {
  struct AutoCrsFake : public FakeWorkflow {
    using FakeWorkflow::FakeWorkflow;
    QString resolvedWkt;
    QString resolveWireCrs(VdbGateway &, const QString &crs, QHash<QString, QString> *) override {
      if (crs == QLatin1String("EPSG:4326")) {
        resolvedWkt = QStringLiteral("GEOGCS[\"WGS 84\",AUTHORITY[\"EPSG\",\"4326\"]]");
        return resolvedWkt;
      }
      return crs;
    }
  };
  BasicHarness<AutoCrsFake> h;
  h.workflow.setProject(&h.facade, h.project.service.catalog(), true, QStringLiteral("EPSG:4326"));
  h.workflow.captureImport = true;
  auto head = wire("VDB_1", "A1").first();
  head.set("Horizontal_coordinate_system", VdbWireValue::fromString("32650"));
  h.workflow.records.insert("r1", {head});
  QSignalSpy batchSpy(&h.workflow, &VdbExchangeWorkflow::downloadBatchProgress);
  VdbDownloadRequest req; // 故意留空 req.crs：由工程 CRS 自动驱动
  req.resources = {resource("r1", "VDB_1")};
  QSignalSpy finished(&h.workflow, &VdbExchangeWorkflow::downloadFinished);
  QVERIFY(h.workflow.downloadAndImport(req) > 0);
  QTRY_VERIFY(h.workflow.capturedImportDone);
  QCOMPARE(h.workflow.lastRequestedCrs, h.workflow.resolvedWkt);
  QVERIFY(!batchSpy.isEmpty());
  QString table;
  for (const QString &path : h.workflow.capturedPaths)
    if (path.endsWith(QStringLiteral(".dat"))) table = path;
  QVERIFY(!table.isEmpty());
  QFile file(table);
  QVERIFY(file.open(QIODevice::ReadOnly));
  const QStringList cells =
      QString::fromUtf8(file.readAll()).split(QLatin1Char('\n')).first().split(QLatin1Char('\t'));
  QVERIFY(cells.size() >= 3);
  QVERIFY2(std::abs(cells[1].toDouble() - 117.0) < 0.0001, qPrintable(cells.join(QLatin1Char('|'))));
  QVERIFY(cells[2].toDouble() > 36.5 && cells[2].toDouble() < 37.5);
  h.workflow.capturedImportDone({}, QString(), false);
  QTRY_COMPARE(finished.size(), 1);
  // 工程有 CRS，但返回数据没有任何来源 CRS → fail-closed 拒收
  h.workflow.captureImport = false;
  auto noCrsHead = wire("VDB_1", "B2").first();
  h.workflow.records.insert("r2", {noCrsHead});
  VdbDownloadRequest missingSrc;
  missingSrc.resources = {resource("r2", "VDB_1")};
  const auto failed = run(h.workflow, missingSrc);
  QCOMPARE(failed.size(), 1);
  QCOMPARE(failed.first().outcome, VdbDownloadOutcome::Failed);
  QCOMPARE(failed.first().errorType, QStringLiteral("Conversion"));
}

void TestVdbExchangeWorkflow::concurrentDownloadRunsWorkersInParallel() {
  struct ParallelDownloadFake : public FakeWorkflow {
    using FakeWorkflow::FakeWorkflow;
    std::atomic<int> inFlight{0}, peak{0};
    QMutex mutex;
    int transferConcurrency() const override { return 4; }
    VdbError download(VdbGateway &, const QString &fileId, const QString &destination,
                      VdbDownloadReceipt *receipt) override {
      const int cur = ++inFlight;
      int prev = peak.load();
      while (cur > prev && !peak.compare_exchange_weak(prev, cur)) {}
      QThread::msleep(120);
      const QString id = fileId.mid(5);
      QFile file(destination);
      if (!file.open(QIODevice::WriteOnly)) { --inFlight; return {VdbErrorKind::LocalFile, file.errorString()}; }
      file.write("payload");
      receipt->bytes = 7; receipt->sha256 = "sha-" + id;
      { QMutexLocker lock(&mutex); pathResource.insert(destination, id); }
      --inFlight;
      return {};
    }
    paleo::VoidResult decodeRecords(const QString &, const QString &path, QVector<VdbWireRecord> *out) override {
      QString id;
      { QMutexLocker lock(&mutex); id = pathResource.value(path); }
      *out = records.value(id);
      return out->isEmpty() ? paleo::VoidResult::error(QStringLiteral("vdb_unavailable"), QStringLiteral("empty"))
                            : paleo::VoidResult::ok(paleo::Unit{});
    }
  };
  BasicHarness<ParallelDownloadFake> h;
  VdbDownloadRequest req;
  for (int i = 1; i <= 4; ++i) {
    const QString id = QStringLiteral("p%1").arg(i);
    auto r = resource(id, "VDB_1");
    r.resourceName = QStringLiteral("Well-%1").arg(i);
    req.resources.append(r);
    h.workflow.records.insert(id, wire("VDB_1", QStringLiteral("P%1").arg(i)));
  }
  QSignalSpy batchSpy(&h.workflow, &VdbExchangeWorkflow::downloadBatchProgress);
  const auto results = run(h.workflow, req);
  QCOMPARE(results.size(), 4);
  for (const auto &res : results) QCOMPARE(res.outcome, VdbDownloadOutcome::Imported);
  QVERIFY2(h.workflow.peak.load() >= 2, qPrintable(QStringLiteral("expected parallel downloads, peak=%1").arg(h.workflow.peak.load())));
  bool sawConcurrency4 = false;
  for (const auto &args : batchSpy) {
    const auto snap = args.first().value<VdbBatchProgressSnapshot>();
    if (snap.concurrency == 4) sawConcurrency4 = true;
  }
  QVERIFY(sawConcurrency4);
}

void TestVdbExchangeWorkflow::downloadProgressAndPreviewDownloads() {
  Harness h;
  auto r1 = resource("r1", "VDB_1");
  r1.resourceName = QStringLiteral("WellHeadA");
  auto r2 = resource("r2", "VDB_5");
  r2.resourceName = QStringLiteral("LogA.las");
  h.workflow.records.insert("r1", wire("VDB_1", "A1"));
  h.workflow.logResources.insert("r2");

  QSignalSpy progSpy(&h.workflow, &VdbExchangeWorkflow::downloadProgress);
  VdbDownloadRequest req;
  req.packageId = QStringLiteral("pkg-1");
  req.crs = QStringLiteral("4326");
  req.resources = {r1, r2};
  const auto results = run(h.workflow, req);
  QCOMPARE(results.size(), 2);
  QVERIFY(!progSpy.isEmpty());
  QCOMPARE(h.workflow.lastRequestedCrs, QStringLiteral("EPSG:4326"));
  QCOMPARE(h.workflow.lastRequestedCrsByType.value(r1.typeId), QStringLiteral("EPSG:4326"));
  QCOMPARE(h.workflow.lastRequestedCrsByType.value(r2.typeId), QString());

  // Preview non-destructively fetches & formats downloaded payloads
  QVector<VdbPreviewFile> files;
  VdbError previewErr;
  h.workflow.previewDownloads({QStringLiteral("pkg-1"), QStringLiteral("4326"), {r1, r2}},
                              [&](const QVector<VdbPreviewFile> &f, const VdbError &e) {
                                files = f; previewErr = e;
                              });
  QTRY_COMPARE(files.size(), 2);
  QVERIFY(!previewErr.has());
  QVERIFY(files.at(0).ok);
  QCOMPARE(files.at(0).id, QStringLiteral("r1"));
  QVERIFY(files.at(1).ok);
  QVERIFY(files.at(1).content.contains(QStringLiteral("~Version")));
}

void TestVdbExchangeWorkflow::vdb1RequestsWgs84AndSanitizesOverPrecisionOrMeterLatLon() {
  struct RealCodecFake : public FakeWorkflow {
    using FakeWorkflow::FakeWorkflow;
    QByteArray payload;
    QString lastResolvedInput;
    QString resolveWireCrs(VdbGateway &, const QString &crs, QHash<QString, QString> *) override {
      lastResolvedInput = crs;
      return crs == QLatin1String("EPSG:4326")
          ? QStringLiteral("GEOGCS[\"WGS 84\",AUTHORITY[\"EPSG\",\"4326\"]]")
          : crs;
    }
    VdbError download(VdbGateway &, const QString &fileId, const QString &destination,
                      VdbDownloadReceipt *receipt) override {
      QFile file(destination);
      if (!file.open(QIODevice::WriteOnly)) return {VdbErrorKind::LocalFile, file.errorString()};
      file.write(payload);
      receipt->bytes = payload.size();
      receipt->sha256 = QStringLiteral("sha-") + fileId;
      return {};
    }
    paleo::VoidResult decodeRecords(const QString &typeCode, const QString &path,
                                    QVector<VdbWireRecord> *out) override {
      return VdbGateway::decode(typeCode, path, out);
    }
  };

  // 1) 工程坐标系为 EPSG:32650：向平台统一请求 EPSG:4326；
  //    服务端返回 9 位小数 UTM 米值在 Lat/Lon 且带合法 X/Y → 清洗后按 X/Y 顺利入库。
  {
    BasicHarness<RealCodecFake> h;
    h.workflow.setProject(&h.facade, h.project.service.catalog(), true, QStringLiteral("EPSG:32650"));
    h.workflow.payload = QByteArray(
        R"([{"Well_Name":"HZ19-1-1A","Horizontal_coordinate_system":"EPSG:32650","X":303512.5,"Y":2361325.3,"Longitude":303512.524029214,"Latitude":2361325.301177317,"KB":0}])");
    VdbDownloadRequest req;
    req.resources = {resource("r1", "VDB_1")};
    const auto results = run(h.workflow, req);
    QCOMPARE(results.size(), 1);
    QVERIFY2(results.first().outcome == VdbDownloadOutcome::Imported, qPrintable(results.first().message));
    QCOMPARE(h.workflow.lastResolvedInput, QStringLiteral("EPSG:4326"));
    QCOMPARE(h.workflow.lastRequestedCrs, QStringLiteral("GEOGCS[\"WGS 84\",AUTHORITY[\"EPSG\",\"4326\"]]"));
    QCOMPARE(h.facade.wells().size(), 1);
    QCOMPARE(h.facade.wells().first().name, QStringLiteral("HZ19-1-1A"));
  }

  // 2) 服务端返回 9 位小数合法 WGS84 经纬度 → 归整到 6 位小数通过解码并本地转换到 EPSG:32650。
  {
    BasicHarness<RealCodecFake> h;
    h.workflow.setProject(&h.facade, h.project.service.catalog(), true, QStringLiteral("EPSG:32650"));
    h.workflow.captureImport = true;
    h.workflow.payload = QByteArray(
        R"([{"Well_Name":"HZ19-GEO","Horizontal_coordinate_system":"EPSG:4326","Longitude":115.105292483,"Latitude":21.343302179,"KB":0}])");
    VdbDownloadRequest req;
    req.resources = {resource("r2", "VDB_1")};
    QSignalSpy finished(&h.workflow, &VdbExchangeWorkflow::downloadFinished);
    QVERIFY(h.workflow.downloadAndImport(req) > 0);
    QTRY_VERIFY(h.workflow.capturedImportDone);
    QString table;
    for (const QString &p : h.workflow.capturedPaths)
      if (p.endsWith(QStringLiteral(".dat"))) table = p;
    QVERIFY(!table.isEmpty());
    QFile f(table);
    QVERIFY(f.open(QIODevice::ReadOnly));
    const QStringList cells = QString::fromUtf8(f.readAll()).split('\n').first().split('\t');
    QVERIFY(cells.size() >= 3);
    QVERIFY2(std::abs(cells[1].toDouble() - 303512.5) < 2.0, qPrintable(cells.join('|')));
    QVERIFY2(std::abs(cells[2].toDouble() - 2361325.3) < 2.0, qPrintable(cells.join('|')));
    h.workflow.capturedImportDone({}, QString(), false);
    QTRY_COMPARE(finished.size(), 1);
  }

  // 3) 服务端返回越界经纬度且缺 X/Y → 报清晰的范围错误而非 VdbFieldPrecision。
  {
    BasicHarness<RealCodecFake> h;
    h.workflow.setProject(&h.facade, h.project.service.catalog(), true, QStringLiteral("EPSG:32650"));
    h.workflow.payload = QByteArray(
        R"([{"Well_Name":"HZ19-BAD","Horizontal_coordinate_system":"EPSG:4326","Longitude":303512.524029214,"Latitude":2361325.301177317}])");
    VdbDownloadRequest req;
    req.resources = {resource("r3", "VDB_1")};
    const auto results = run(h.workflow, req);
    QCOMPARE(results.size(), 1);
    QCOMPARE(results.first().outcome, VdbDownloadOutcome::Failed);
    QVERIFY2(results.first().message.contains(QStringLiteral("超出经纬度范围")), qPrintable(results.first().message));
  }
}

PALEO_QTEST_GUILESS_MAIN(TestVdbExchangeWorkflow)
#include "tst_vdbexchangeworkflow.moc"

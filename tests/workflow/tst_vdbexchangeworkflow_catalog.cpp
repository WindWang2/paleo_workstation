// 层：测试壳
#include "../vdbexchangeworkflow_testfixture.h"
#include "../support/paleo_qtest_batch.h"
#include <QTimer>

namespace {
// 资源页落点：平台给的总数由测试定，查询原样记录下来。
class PageWorkflow final : public FakeWorkflow {
public:
  using FakeWorkflow::FakeWorkflow;
  qint64 total = -1;
  int pageCalls = 0;
  QVector<VdbResourceQuery> queries;
  VdbLastSelection remembered;
  int saves = 0;
protected:
  VdbError resourcePage(VdbGateway &, const VdbResourceQuery &query, QVector<VdbResource> *out,
                        qint64 *totalOut) override {
    ++pageCalls;
    queries.append(query);
    VdbResource row;
    row.resourceId = "r-" + query.bot;
    row.typeCode = "VDB_1";
    *out = {row};
    if (totalOut) *totalOut = total;
    return {};
  }
  void saveLastSelection(const VdbLastSelection &last) override {
    remembered = last;
    ++saves;
  }
};
} // namespace

class TestVdbExchangeWorkflowCatalog : public QObject {
  Q_OBJECT
private slots:
  void settingsValidationDoesNotMutateActiveConnection();
  void settingsCommitWaitsForDone();
  void catalogObjectsMergesAllBots();
  void loadResourcesRejectsEmptyQuery_data();
  void loadResourcesRejectsEmptyQuery();
  void loadResourcesReportsTotal();
  void rememberLastSelectionGoesThroughTheSeam();
  void lateCatalogCallbacksAreDroppedAfterDestruction();
  void catalogPostJobRejectionReportsConfiguration();
  void catalogCarriesDirectDeliveryChoices();
  void catalogCarriesTheUploadSideDatasets();
  void videoParityCatalogQueriesForwardParameters();
};

void TestVdbExchangeWorkflowCatalog::settingsValidationDoesNotMutateActiveConnection() {
  Harness h;
  const auto before = h.workflow.settings();
  const auto restore = qScopeGuard([before] { saveVdbConnectionSettings(before); });
  QSignalSpy changed(&h.workflow, &VdbExchangeWorkflow::settingsChanged);
  const auto active = validSettings("candidate-a");
  h.workflow.setGatewaySettings(active);
  h.workflow.applySettings(active, true, {});
  QCOMPARE(h.workflow.settings().software, active.software);
  QCOMPARE(changed.size(), 1);
  const auto gatewayBefore = h.workflow.gatewaySettings();
  h.workflow.applySettings(validSettings("candidate-b"), false, {});
  QCOMPARE(h.workflow.settings().software, active.software);
  QCOMPARE(h.workflow.gatewaySettings().software, gatewayBefore.software);
  QCOMPARE(changed.size(), 1);
  h.workflow.catalogError = {VdbErrorKind::Authentication, "denied"};
  h.workflow.applySettings(validSettings("candidate-c"), false, {});
  QCOMPARE(h.workflow.settings().software, active.software);
  QCOMPARE(h.workflow.gatewaySettings().software, gatewayBefore.software);
  QCOMPARE(changed.size(), 1);
}

void TestVdbExchangeWorkflowCatalog::settingsCommitWaitsForDone() {
  Harness h;
  const auto before = h.workflow.settings();
  const auto restore = qScopeGuard([before] { saveVdbConnectionSettings(before); });
  const auto active = validSettings("active");
  const auto candidate = validSettings("candidate");
  h.workflow.setGatewaySettings(active);
  h.workflow.applySettings(active, true, {});
  const auto gatewayBefore = h.workflow.gatewaySettings();
  h.workflow.deferInteractiveDone = true;
  QSignalSpy changed(&h.workflow, &VdbExchangeWorkflow::settingsChanged);
  h.workflow.applySettings(candidate, true, {});
  QCOMPARE(h.workflow.settings().software, active.software);
  QCOMPARE(h.workflow.gatewaySettings().software, gatewayBefore.software);
  QCOMPARE(changed.size(), 0);
  QCOMPARE(h.workflow.deferredInteractiveJobs.size(), 1);
  h.workflow.deferredInteractiveJobs.front()();
  QCOMPARE(h.workflow.settings().software, candidate.software);
  QCOMPARE(changed.size(), 1);
}

void TestVdbExchangeWorkflowCatalog::catalogObjectsMergesAllBots() {
  Harness h;
  VdbCatalogSnapshot snapshot;
  VdbError error;
  const qint64 id = h.workflow.loadCatalog([&](const VdbCatalogSnapshot &value, const VdbError &failure) {
    snapshot = value; error = failure;
  });
  QVERIFY(id > 0);
  QVERIFY(!error.has());
  QCOMPARE(snapshot.objects.size(), 2);
  QStringList ids;
  for (const auto &choice : snapshot.objects) ids << choice.id;
  QCOMPARE(ids, QStringList({"well", "wellbore"}));
}

void TestVdbExchangeWorkflowCatalog::loadResourcesRejectsEmptyQuery_data() {
  QTest::addColumn<QString>("bot");
  QTest::addColumn<QStringList>("typeIds");
  QTest::newRow("bot") << "  " << QStringList{"type-1"};
  QTest::newRow("types") << "well" << QStringList{};
}

void TestVdbExchangeWorkflowCatalog::loadResourcesRejectsEmptyQuery() {
  QFETCH(QString, bot);
  QFETCH(QStringList, typeIds);
  Harness h;
  VdbResourceQuery query;
  query.bot = bot;
  query.typeIds = typeIds;
  const int before = h.workflow.interactivePosts;
  bool called = false;
  VdbError error;
  QCOMPARE(h.workflow.loadResources(query, [&](const QVector<VdbResource> &, qint64, const VdbError &value) {
    called = true; error = value;
  }), qint64(0));
  QVERIFY(called);
  QCOMPARE(error.kind, VdbErrorKind::InvalidInput);
  QCOMPARE(h.workflow.interactivePosts, before);
}

void TestVdbExchangeWorkflowCatalog::loadResourcesReportsTotal() {
  ImportProject project;
  PaleoTaskService tasks;
  VdbEngine engine;
  VdbTransferStore store;
  FolderImportWorkflow importer(&project.service, &tasks);
  PageWorkflow workflow(&engine, &importer, &tasks, &store);
  VdbResourceQuery query;
  query.bot = "well"; query.typeIds = {"type-1"}; query.current = 2; query.size = 100;
  QVector<VdbResource> rows;
  qint64 total = 0;
  VdbError error;
  QVERIFY(workflow.loadResources(query, [&](const QVector<VdbResource> &value, qint64 count, const VdbError &failure) {
    rows = value; total = count; error = failure;
  }) > 0);
  QVERIFY(!error.has());
  QCOMPARE(total, qint64(-1)); // 平台没给总数
  QCOMPARE(rows.size(), 1);
  QCOMPARE(workflow.pageCalls, 1);
  QCOMPARE(workflow.queries.first().current, 2); // 分页参数原样到网关
  QCOMPARE(workflow.queries.first().size, 100);
  workflow.total = 234;
  QVERIFY(workflow.loadResources(query, [&](const QVector<VdbResource> &, qint64 count, const VdbError &) {
    total = count;
  }) > 0);
  QCOMPARE(total, qint64(234));
  QCOMPARE(workflow.pageCalls, 2);
}

// “记住筛选”由编排落盘（视图层不碰 QSettings）；经可替换落点，测试不写注册表。
void TestVdbExchangeWorkflowCatalog::rememberLastSelectionGoesThroughTheSeam() {
  ImportProject project;
  PaleoTaskService tasks;
  VdbEngine engine;
  VdbTransferStore store;
  FolderImportWorkflow importer(&project.service, &tasks);
  PageWorkflow workflow(&engine, &importer, &tasks, &store);
  QCOMPARE(workflow.saves, 0);
  workflow.rememberLastSelection({"SRC", "PKG-1", "AREA-1", "WELL-A"});
  QCOMPARE(workflow.saves, 1);
  QCOMPARE(workflow.remembered.source, QString("SRC"));
  QCOMPARE(workflow.remembered.package, QString("PKG-1"));
  QCOMPARE(workflow.remembered.workArea, QString("AREA-1"));
  QCOMPARE(workflow.remembered.object, QString("WELL-A"));
}

void TestVdbExchangeWorkflowCatalog::lateCatalogCallbacksAreDroppedAfterDestruction() {
  ImportProject project;
  PaleoTaskService tasks;
  VdbEngine engine;
  VdbTransferStore store;
  ProjectDataFacade facade;
  FolderImportWorkflow importer(&project.service, &tasks);
  auto workflow = std::make_unique<FakeWorkflow>(&engine, &importer, &tasks, &store);
  workflow->deferInteractive = true;
  bool called = false;
  workflow->loadCatalog([&](const VdbCatalogSnapshot &, const VdbError &) { called = true; });
  VdbResourceQuery query; query.bot = "well"; query.typeIds = {"type-1"};
  workflow->loadResources(query, [&](const QVector<VdbResource> &, qint64, const VdbError &) { called = true; });
  QCOMPARE(workflow->deferredInteractiveJobs.size(), 2);
  const auto callbacks = workflow->deferredInteractiveJobs;
  for (const auto &callback : callbacks) QTimer::singleShot(0, workflow.get(), callback);
  workflow.reset();
  called = false;
  for (const auto &callback : callbacks) callback();
  QVERIFY(!called);
}

void TestVdbExchangeWorkflowCatalog::catalogCarriesDirectDeliveryChoices() {
  Harness h;
  VdbCatalogSnapshot snapshot;
  VdbError error;
  QVERIFY(h.workflow.loadCatalog([&](const VdbCatalogSnapshot &value, const VdbError &failure) {
    snapshot = value;
    error = failure;
  }) > 0);
  QVERIFY(!error.has());
  QCOMPARE(snapshot.relatedSoftware.size(), 1);
  QCOMPARE(snapshot.relatedSoftware.first().id, QString("rec-1"));
  QCOMPARE(snapshot.relatedSoftware.first().name, QString("目标软件"));
  QCOMPARE(snapshot.receivers, QStringList({"zhang.san", "li.si"}));
  QVERIFY(snapshot.directDeliveryError.kind == VdbErrorKind::None);
  QVERIFY(!snapshot.datasets.isEmpty()); // 下载那一侧照常有

  // 平台没给这两份名单：不算目录失败（下载照常），原因写给上传页。
  h.workflow.relatedSoftwareError = {VdbErrorKind::Contract, "related software unavailable"};
  h.workflow.receiversError = {VdbErrorKind::Contract, "receivers unavailable"};
  snapshot = {};
  error = {};
  QVERIFY(h.workflow.loadCatalog([&](const VdbCatalogSnapshot &value, const VdbError &failure) {
    snapshot = value;
    error = failure;
  }) > 0);
  QVERIFY(!error.has());
  QVERIFY(snapshot.relatedSoftware.isEmpty());
  QVERIFY(snapshot.receivers.isEmpty());
  QVERIFY(snapshot.directDeliveryError.has());
  QCOMPARE(snapshot.directDeliveryError.kind, VdbErrorKind::Contract);
  QVERIFY(!snapshot.datasets.isEmpty());
}

// 上传侧的目录也留在快照里：上传页左栏的名字和授权情况都看它，缺了就全是“平台未授权上传”。
// 夹具的假平台：下载侧两条（井、井筒），上传侧一条（井筒）。
void TestVdbExchangeWorkflowCatalog::catalogCarriesTheUploadSideDatasets() {
  Harness h;
  VdbCatalogSnapshot snapshot;
  VdbError error;
  QVERIFY(h.workflow.loadCatalog([&](const VdbCatalogSnapshot &value, const VdbError &failure) {
    snapshot = value;
    error = failure;
  }) > 0);
  QVERIFY(!error.has());
  QCOMPARE(snapshot.datasets.size(), 2);
  QCOMPARE(snapshot.uploadDatasets.size(), 1);
  QCOMPARE(snapshot.uploadDatasets.first().bot, QString("wellbore"));
}

void TestVdbExchangeWorkflowCatalog::catalogPostJobRejectionReportsConfiguration() {
  Harness h;
  h.workflow.rejectInteractive = true;
  bool catalogCalled = false, resourcesCalled = false;
  VdbError catalogError, resourcesError;
  QCOMPARE(h.workflow.loadCatalog([&](const VdbCatalogSnapshot &, const VdbError &error) {
    catalogCalled = true; catalogError = error;
  }), qint64(0));
  VdbResourceQuery query; query.bot = "well"; query.typeIds = {"type-1"};
  QCOMPARE(h.workflow.loadResources(query, [&](const QVector<VdbResource> &, qint64, const VdbError &error) {
    resourcesCalled = true; resourcesError = error;
  }), qint64(0));
  QVERIFY(catalogCalled); QVERIFY(resourcesCalled);
  QCOMPARE(catalogError.kind, VdbErrorKind::Configuration);
  QCOMPARE(resourcesError.kind, VdbErrorKind::Configuration);
}

void TestVdbExchangeWorkflowCatalog::videoParityCatalogQueriesForwardParameters() {
  struct VideoFake final : public FakeWorkflow {
    using FakeWorkflow::FakeWorkflow;
    QString lastPkgSw, lastPkgCreator;
    QString lastDsPkg, lastDsSw;
    QString lastObjBot, lastObjProj, lastObjKw;
    QString lastAreaKw;
    bool lastCrsByCode = false;
    QString lastCrsKw;
  protected:
    VdbError catalogPackages(VdbGateway &, int, int, const QString &sw, const QString &creator,
                             QVector<VdbPackage> *out, qint64 *total) override {
      lastPkgSw = sw; lastPkgCreator = creator;
      VdbPackage p; p.id = QStringLiteral("p-1"); p.packageName = QStringLiteral("Pkg1");
      *out = {p};
      if (total) *total = 1;
      return {};
    }
    VdbError catalogDatasetsForSoftware(VdbGateway &, bool, const QString &pkgId, const QString &swId,
                                        QVector<VdbDataset> *out) override {
      lastDsPkg = pkgId; lastDsSw = swId;
      VdbDataset ds; ds.typeId = QStringLiteral("t1"); ds.typeCode = QStringLiteral("VDB_1");
      ds.bots = {QStringLiteral("well")};
      *out = {ds};
      return {};
    }
    VdbError catalogObjectsFor(VdbGateway &, const QString &bot, const QString &projectId,
                               const QString &kw, QVector<VdbChoice> *out) override {
      lastObjBot = bot; lastObjProj = projectId; lastObjKw = kw;
      *out = {{QStringLiteral("o1"), QStringLiteral("W1"), QStringLiteral("A1")}};
      return {};
    }
    VdbError catalogWorkAreas(VdbGateway &, const QString &kw, QVector<VdbChoice> *out) override {
      lastAreaKw = kw;
      *out = {{QStringLiteral("wa1"), QStringLiteral("WA1"), QStringLiteral("工区1")}};
      return {};
    }
    VdbError catalogCoordinateSystemsQuery(VdbGateway &, bool byCode, const QString &kw,
                                           QVector<VdbCrs> *out) override {
      lastCrsByCode = byCode; lastCrsKw = kw;
      *out = {{QStringLiteral("EPSG:4326"), QStringLiteral("WGS 84"), QString()}};
      return {};
    }
  };
  BasicHarness<VideoFake> h;
  QVector<VdbPackage> pkgs; qint64 total = 0;
  h.workflow.loadPackages(1, 15, QStringLiteral("GeoScope"), QStringLiteral("alice"),
                          [&](const auto &v, qint64 t, const auto &) { pkgs = v; total = t; });
  QCOMPARE(pkgs.size(), 1);
  QCOMPARE(h.workflow.lastPkgSw, QStringLiteral("GeoScope"));
  QCOMPARE(h.workflow.lastPkgCreator, QStringLiteral("alice"));
  QCOMPARE(total, qint64(1));

  QVector<VdbDataset> ds;
  h.workflow.loadDatasets(true, QStringLiteral("pkg-9"), QStringLiteral("sim-receiver"),
                          [&](const auto &v, const auto &) { ds = v; });
  QCOMPARE(ds.size(), 1);
  QCOMPARE(h.workflow.lastDsPkg, QStringLiteral("pkg-9"));
  QCOMPARE(h.workflow.lastDsSw, QStringLiteral("sim-receiver"));

  QVector<VdbChoice> objs;
  h.workflow.loadObjects(QStringLiteral("well"), QStringLiteral("proj-1"), QStringLiteral("A1"),
                         [&](const auto &v, const auto &) { objs = v; });
  QCOMPARE(objs.size(), 1);
  QCOMPARE(h.workflow.lastObjBot, QStringLiteral("well"));
  QCOMPARE(h.workflow.lastObjProj, QStringLiteral("proj-1"));
  QCOMPARE(h.workflow.lastObjKw, QStringLiteral("A1"));

  QVector<VdbChoice> areas;
  h.workflow.loadWorkAreas(QStringLiteral("工区"), [&](const auto &v, const auto &) { areas = v; });
  QCOMPARE(areas.size(), 1);
  QCOMPARE(h.workflow.lastAreaKw, QStringLiteral("工区"));

  QVector<VdbCrs> crs;
  h.workflow.searchCoordinateSystems(true, QStringLiteral("4326"), [&](const auto &v, const auto &) { crs = v; });
  QCOMPARE(crs.size(), 1);
  QVERIFY(h.workflow.lastCrsByCode);
  QCOMPARE(h.workflow.lastCrsKw, QStringLiteral("4326"));
}

PALEO_QTEST_GUILESS_MAIN(TestVdbExchangeWorkflowCatalog)
#include "tst_vdbexchangeworkflow_catalog.moc"

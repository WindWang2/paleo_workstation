// 层：测试壳
#include "vdbexchangeworkflow_testfixture.h"
#include <QTimer>

class TestVdbExchangeWorkflowCatalog : public QObject {
  Q_OBJECT
private slots:
  void settingsValidationDoesNotMutateActiveConnection();
  void settingsCommitWaitsForDone();
  void catalogObjectsMergesAllBots();
  void loadResourcesRejectsEmptyQuery_data();
  void loadResourcesRejectsEmptyQuery();
  void lateCatalogCallbacksAreDroppedAfterDestruction();
  void catalogPostJobRejectionReportsConfiguration();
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
  QCOMPARE(h.workflow.loadResources(query, [&](const QVector<VdbResource> &, const VdbError &value) {
    called = true; error = value;
  }), qint64(0));
  QVERIFY(called);
  QCOMPARE(error.kind, VdbErrorKind::InvalidInput);
  QCOMPARE(h.workflow.interactivePosts, before);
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
  workflow->loadResources(query, [&](const QVector<VdbResource> &, const VdbError &) { called = true; });
  QCOMPARE(workflow->deferredInteractiveJobs.size(), 2);
  const auto callbacks = workflow->deferredInteractiveJobs;
  for (const auto &callback : callbacks) QTimer::singleShot(0, workflow.get(), callback);
  workflow.reset();
  called = false;
  for (const auto &callback : callbacks) callback();
  QVERIFY(!called);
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
  QCOMPARE(h.workflow.loadResources(query, [&](const QVector<VdbResource> &, const VdbError &error) {
    resourcesCalled = true; resourcesError = error;
  }), qint64(0));
  QVERIFY(catalogCalled); QVERIFY(resourcesCalled);
  QCOMPARE(catalogError.kind, VdbErrorKind::Configuration);
  QCOMPARE(resourcesError.kind, VdbErrorKind::Configuration);
}

QTEST_GUILESS_MAIN(TestVdbExchangeWorkflowCatalog)
#include "tst_vdbexchangeworkflow_catalog.moc"

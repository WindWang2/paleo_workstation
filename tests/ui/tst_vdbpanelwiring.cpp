// 层：测试壳
// tst_vdbpanelwiring — VDB 面板 ⇄ 编排接线的离线契约（PR-C Task 5b）。
// 假编排沿用 vdbexchangeworkflow_testfixture.h 的落点：交互通道的作业攥在测试手里，想什么时候应答就什么时候应答。
#include "../support/paleo_qtest_batch.h"
#include <QApplication>
#include <QComboBox>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QProgressBar>
#include <QPushButton>
#include <QTableWidget>
#include <QTest>
#include <QTreeWidget>

#include "../src/services/vdbgateway.h"
#include "../src/ui/vdb/vdbdownloadpage.h"
#include "../src/ui/vdb/vdberrortext.h"
#include "../src/ui/vdb/vdbexchangedialog.h"
#include "../src/ui/vdb/vdbpanelwiring.h"
#include "../src/ui/vdb/vdbtransferspage.h"
#include "../src/ui/vdb/vdbuploadpage.h"
#include "../src/ui/vdb/vdbpreviewdialog.h"
#include "../src/ui/vdb/vdbwidgets.h"
#include "../vdbexchangeworkflow_testfixture.h"

#include <memory>

using namespace paleo::vdb;

namespace {

class HeldWorkflow final : public FakeWorkflow {
public:
  HeldWorkflow(VdbEngine *engine, FolderImportWorkflow *importer, PaleoTaskService *tasks,
               VdbTransferStore *store)
      : FakeWorkflow(engine, importer, tasks, store) {}
  struct Held {
    VdbEngine::Job job;
    VdbEngine::Done done;
  };
  QVector<Held> held;                        // 交互通道上等测试应答的作业
  QHash<QString, QVector<VdbResource>> rows; // 按“关键字/对象类型”给的资源页
  QHash<QString, qint64> totals;            // 按对象类型给的总数（没给的按 -1）
  QVector<VdbLastSelection> remembered;     // 经编排的“记住筛选”落点收到的
  VdbError resourceFailure;
  int resourceCalls = 0;
  int packageCalls = 0;
  int downloadCalls = 0;

  int heldCount() const { return held.size(); }
  // 应答第 index 个挂起的作业：force 非空直接按它失败，否则跑作业体（走下面的假网关落点）。
  void answerAt(int index, const VdbError &force = {}) {
    const Held item = held.takeAt(index);
    VdbJobContext context{[] { return false; }, [](const QString &, qint64, qint64) {}};
    const VdbError error = force.has() ? force : item.job(heldGateway, context);
    if (item.done) item.done(error);
  }
  void answerFront(const VdbError &force = {}) { answerAt(0, force); }
  void notifySettingsChanged() { emit settingsChanged(); }
  void notifyProjectChanged() { emit projectChanged(); }

protected:
  qint64 postJob(VdbLane lane, const VdbEngine::Job &job, const VdbEngine::Done &done) override {
    if (lane != VdbLane::Interactive) return FakeWorkflow::postJob(lane, job, done);
    held.append({job, done});
    return ++nextHeldId;
  }
  VdbError catalogIdentity(VdbGateway &, const VdbConnectionSettings &, VdbCatalogSnapshot *snapshot) override {
    snapshot->loginName = "sim-user";
    snapshot->sources = {{"source-id", "SRC", "来源软件"}};
    snapshot->packages = {{"PKG-1", QStringLiteral("上传记录一"), "SRC", "1.0", "2026-12-01", "tester"}};
    snapshot->packagesTotal = 1;
    snapshot->projects = {{"AREA-1", "工区一", "tester"}};
    snapshot->workAreas = {{"AREA-1", "AREA", "工区一"}};
    return catalogError;
  }
  VdbError catalogPackages(VdbGateway &, int, int, const QString &sw, const QString &,
                           QVector<VdbPackage> *out, qint64 *total) override {
    ++packageCalls;
    if (sw == QLatin1String("SRC")) {
      *out = {{"PKG-1", QStringLiteral("上传记录一"), "SRC", "1.0", "2026-12-01", "tester"}};
    } else {
      *out = {{"PKG-2", QStringLiteral("记录二"), "SRC", "1.0", "2026-12-02", "u2"}};
    }
    if (total) *total = 1;
    return {};
  }
  VdbError catalogDatasets(VdbGateway &, bool upload, const QString &, QVector<VdbDataset> *out) override {
    *out = upload ? QVector<VdbDataset>{}
                  : QVector<VdbDataset>{{"T1", "VDB_1", "井头", "well", {}},
                                         {"T3", "VDB_3", "井分层", "wellbore", {}}};
    return {};
  }
  VdbError catalogObjects(VdbGateway &, const QString &, QVector<VdbChoice> *out) override {
    *out = {{"WELL-A", "WELL-A", "井 A"}, {"WELL-B", "WELL-B", "井 B"}};
    return {};
  }
  VdbError catalogCoordinateSystems(VdbGateway &, QVector<VdbCrs> *out) override {
    out->clear();
    return {};
  }
  VdbError resourcePage(VdbGateway &, const VdbResourceQuery &query, QVector<VdbResource> *out,
                        qint64 *total) override {
    ++resourceCalls;
    if (resourceFailure.has()) return resourceFailure;
    *out = rows.value(query.resourceName + QLatin1Char('/') + query.bot);
    if (total) *total = totals.value(query.bot, -1);
    return {};
  }
  void saveLastSelection(const VdbLastSelection &last) override { remembered.append(last); }
  VdbError requestDownload(VdbGateway &api, const QString &bot, const QString &typeId,
                           const QStringList &ids, QVector<VdbDownloadLog> *out) override {
    ++downloadCalls;
    if (requestError.has()) return requestError;
    return FakeWorkflow::requestDownload(api, bot, typeId, ids, out);
  }

private:
  VdbGateway heldGateway; // 假平台落点（基类的同名成员是私有的，这里自备一个）
  qint64 nextHeldId = 2000000;
};

struct HeldHarness {
  ImportProject project;
  PaleoTaskService tasks;
  VdbEngine engine;
  VdbTransferStore store;
  ProjectDataFacade facade;
  FolderImportWorkflow importer;
  HeldWorkflow workflow;
  HeldHarness() : importer(&project.service, &tasks), workflow(&engine, &importer, &tasks, &store) {
    facade.setCatalog(project.service.catalog(), project.directory.path());
    workflow.setProject(&facade, project.service.catalog());
    store.open(project.service.catalog());
  }
};

struct FakeHost {
  QVector<QVector<VdbDownloadResult>> finished;
  QStringList located;
  QVector<VdbLastSelection> remembered;
  VdbPanelHost callbacks() {
    VdbPanelHost host;
    host.finished = [this](const QVector<VdbDownloadResult> &results) { finished.append(results); };
    host.locate = [this](const QString &assetId) { located.append(assetId); };
    host.remember = [this](const VdbLastSelection &last) { remembered.append(last); };
    return host;
  }
};

QString labelText(QWidget *root) {
  auto *label = root->findChild<QLabel *>("vdbConnectionStatus");
  return label ? label->text() : QString();
}

QString emptyText(QWidget *page) {
  auto *label = page->findChild<QLabel *>("vdbEmptyState");
  return label ? label->text() : QString();
}

int messageBoxes() {
  int count = 0;
  for (QWidget *widget : QApplication::topLevelWidgets())
    if (qobject_cast<QMessageBox *>(widget)) ++count;
  return count;
}

VdbResource namedRow(const QString &id, const QString &name) {
  VdbResource row;
  row.resourceId = id;
  row.resourceName = name;
  row.typeCode = "VDB_1";
  row.typeId = "T1";
  row.bot = "well";
  return row;
}


class VdbDialogHarness final : public VdbExchangeDialog {
public:
  VdbDialogHarness()
      : VdbExchangeDialog(new VdbDownloadPage, QStringLiteral("VDB 数据下载"), true),
        uploadPageWidget(new VdbUploadPage),
        recordsPageWidget(new VdbTransferRecordsPage),
        uploadDlg(new VdbExchangeDialog(uploadPageWidget, QStringLiteral("VDB 数据上传"), true, this)),
        recordsDlg(new VdbExchangeDialog(recordsPageWidget, QStringLiteral("VDB 传输记录"), false, this)) {}
  VdbDownloadPage *downloadPage() const { return qobject_cast<VdbDownloadPage *>(page()); }
  VdbUploadPage *uploadPage() const { return uploadPageWidget; }
  VdbTransferRecordsPage *recordsPage() const { return recordsPageWidget; }
  VdbExchangeDialogs dialogs() {
    return {this, uploadDlg, recordsDlg, downloadPage(), uploadPageWidget, recordsPageWidget};
  }
  VdbUploadPage *uploadPageWidget = nullptr;
  VdbTransferRecordsPage *recordsPageWidget = nullptr;
  VdbExchangeDialog *uploadDlg = nullptr;
  VdbExchangeDialog *recordsDlg = nullptr;
};

int rowCount(VdbDialogHarness &panel) {
  return panel.downloadPage()->findChild<QTableWidget *>("vdbResourceTable")->rowCount();
}

QTableWidget *resourceTable(VdbDialogHarness &panel) {
  return panel.downloadPage()->findChild<QTableWidget *>("vdbResourceTable");
}

QVector<VdbResource> rows(int count, const QString &name) {
  QVector<VdbResource> out;
  for (int i = 0; i < count; ++i) out.append(namedRow(QStringLiteral("r%1").arg(i), name));
  return out;
}

// 显示面板、应答目录读取；返回时页面已发出第一轮查询（两个对象类型各一条，挂在 held 里）。
void connectCatalog(HeldHarness &h, VdbDialogHarness &panel) {
  panel.show();
  QTRY_COMPARE(h.workflow.heldCount(), 1);
  h.workflow.answerFront();
  QTRY_COMPARE(h.workflow.heldCount(), 2);
}

} // namespace

class TestVdbPanelWiring : public QObject {
  Q_OBJECT
private slots:
  void showingThePanelConnectsLazily();
  void catalogSuccessConnectsAndFillsThePage();
  void ticketFailureShowsHintWithoutPopup();
  void otherCatalogErrorsShowTheReason();
  void resourceQueriesFanOutPerObjectType();
  void staleResourceRepliesAreDropped();
  void resourceFailureClearsTheTable();
  void downloadRunsOneJobAndSettlesBusy();
  void downloadStaysBusyUntilTheJobSettles();
  void locateIsForwardedToTheHost();
  void transferRecordsDriveStatusAndLocate();
  void anOpenStoreWithoutAProjectShowsNoStatus();
  void projectChangeClearsStaleResults();
  void pageCountIsTheWidestQuery();
  void selectionIsRememberedOncePerChange();
  void savedSettingsReconnect();
  void filtersAreRememberedThroughTheHost();
  void destroyedPartnersStopCallbacks();
  void packagesRequestedCallsLoadPackages();
  void previewAndProgressAreWiredThroughPanel();
};

void TestVdbPanelWiring::showingThePanelConnectsLazily() {
  HeldHarness h;
  FakeHost host;
  VdbDialogHarness panel;
  connectVdbDialogs(panel.dialogs(), &h.workflow, host.callbacks(), &panel);
  QCOMPARE(h.workflow.heldCount(), 0); // 构造面板和接线都不连平台
  panel.show();
  QTRY_COMPARE(h.workflow.heldCount(), 1);
  panel.hide();
  panel.show(); // 目录在途：不重复发
  QCOMPARE(h.workflow.heldCount(), 1);
  h.workflow.answerFront();
  QTRY_COMPARE(h.workflow.heldCount(), 2); // 页面自己发的第一轮查询
  panel.hide();
  panel.show(); // 已连上：不再读目录
  QTest::qWait(400);
  QCOMPARE(h.workflow.heldCount(), 2);
  QVERIFY(labelText(&panel).contains(QStringLiteral("已连接")));
  h.workflow.answerFront();
  h.workflow.answerFront();
}

void TestVdbPanelWiring::catalogSuccessConnectsAndFillsThePage() {
  HeldHarness h;
  h.workflow.rows.insert(QStringLiteral("/well"), {namedRow("r1", "井头一")});
  h.workflow.rows.insert(QStringLiteral("/wellbore"), {namedRow("r3", "分层一")});
  FakeHost host;
  VdbDialogHarness panel;
  connectVdbDialogs(panel.dialogs(), &h.workflow, host.callbacks(), &panel);
  connectCatalog(h, panel);
  const QString text = labelText(&panel);
  QVERIFY(text.contains(QStringLiteral("已连接")));
  QVERIFY(text.contains(QStringLiteral("sim-user")));
  QVERIFY(text.contains(QStringLiteral("已授权 2 个数据集")));
  QCOMPARE(h.workflow.resourceCalls, 0);
  h.workflow.answerFront();
  h.workflow.answerFront();
  QCOMPARE(h.workflow.resourceCalls, 2);
  auto *table = resourceTable(panel);
  QCOMPARE(table->rowCount(), 2); // 按发出顺序合并
  QCOMPARE(table->item(0, 1)->text(), QStringLiteral("井头一"));
  QCOMPARE(table->item(1, 1)->text(), QStringLiteral("分层一"));
}

void TestVdbPanelWiring::ticketFailureShowsHintWithoutPopup() {
  HeldHarness h;
  FakeHost host;
  VdbDialogHarness panel;
  connectVdbDialogs(panel.dialogs(), &h.workflow, host.callbacks(), &panel);
  panel.show();
  QTRY_COMPARE(h.workflow.heldCount(), 1);
  h.workflow.answerFront({VdbErrorKind::Authentication, QStringLiteral("raw ticket failure")});
  QCOMPARE(messageBoxes(), 0);
  QVERIFY(labelText(&panel).contains(QStringLiteral("未连接")));
  QVERIFY(labelText(&panel).contains(QStringLiteral("数智 CEC")));
  QVERIFY(!labelText(&panel).contains(QStringLiteral("raw ticket failure")));
  QVERIFY(emptyText(panel.downloadPage()).contains(QStringLiteral("尚未连接")));
  QTest::qWait(400);
  QCOMPARE(h.workflow.heldCount(), 0); // 没连上：页面不发查询
  QVERIFY(host.finished.isEmpty());
}

void TestVdbPanelWiring::otherCatalogErrorsShowTheReason() {
  HeldHarness h;
  FakeHost host;
  VdbDialogHarness panel;
  connectVdbDialogs(panel.dialogs(), &h.workflow, host.callbacks(), &panel);
  panel.show();
  QTRY_COMPARE(h.workflow.heldCount(), 1);
  h.workflow.answerFront({VdbErrorKind::Network, QStringLiteral("socket closed")});
  QCOMPARE(messageBoxes(), 0);
  QVERIFY(labelText(&panel).contains(QStringLiteral("未连接")));
  QVERIFY(labelText(&panel).contains(vdbErrorText({VdbErrorKind::Network, {}})));
  QVERIFY(!labelText(&panel).contains(QStringLiteral("socket closed")));
}

void TestVdbPanelWiring::resourceQueriesFanOutPerObjectType() {
  HeldHarness h;
  h.workflow.rows.insert(QStringLiteral("/well"), {namedRow("r1", "井头一")});
  h.workflow.rows.insert(QStringLiteral("/wellbore"), {namedRow("r3", "分层一")});
  FakeHost host;
  VdbDialogHarness panel;
  connectVdbDialogs(panel.dialogs(), &h.workflow, host.callbacks(), &panel);
  connectCatalog(h, panel);
  h.workflow.answerFront();
  h.workflow.answerFront();
  QCOMPARE(h.workflow.resourceCalls, 2); // 每个对象类型一条查询，各应答一次
  QCOMPARE(rowCount(panel), 2);
  auto *tree = panel.findChild<QTreeWidget *>("vdbDatasetTree");
  QVERIFY(tree);
  for (int i = 0; i < tree->topLevelItemCount(); ++i)
    tree->topLevelItem(i)->setCheckState(0, Qt::Unchecked);
  QTest::qWait(450); // 空列表：只清空表格，不问编排
  QCOMPARE(h.workflow.heldCount(), 0);
  QCOMPARE(h.workflow.resourceCalls, 2);
  QCOMPARE(rowCount(panel), 0);
}

void TestVdbPanelWiring::staleResourceRepliesAreDropped() {
  HeldHarness h;
  h.workflow.rows.insert(QStringLiteral("/well"), {namedRow("old", "旧结果")});
  h.workflow.rows.insert(QStringLiteral("/wellbore"), {namedRow("old-b", "旧分层")});
  h.workflow.rows.insert(QStringLiteral("a/well"), {namedRow("new", "新结果")});
  h.workflow.rows.insert(QStringLiteral("a/wellbore"), {namedRow("new-b", "新分层")});
  FakeHost host;
  VdbDialogHarness panel;
  connectVdbDialogs(panel.dialogs(), &h.workflow, host.callbacks(), &panel);
  connectCatalog(h, panel); // 第一轮挂在 held[0..1]
  panel.downloadPage()->findChild<QLineEdit *>("vdbSearch")->setText("a");
  panel.downloadPage()->findChild<QPushButton *>("vdbSearchButton")->click();
  QTRY_COMPARE(h.workflow.heldCount(), 4); // 第二轮挂在 held[2..3]
  h.workflow.answerAt(2);
  h.workflow.answerAt(2); // 第二轮先回
  auto *table = resourceTable(panel);
  QCOMPARE(table->rowCount(), 2);
  QCOMPARE(table->item(0, 1)->text(), QStringLiteral("新结果"));
  h.workflow.answerAt(0);
  h.workflow.answerAt(0); // 第一轮迟到：丢弃
  QCOMPARE(table->rowCount(), 2);
  QCOMPARE(table->item(0, 1)->text(), QStringLiteral("新结果"));
  QCOMPARE(table->item(1, 1)->text(), QStringLiteral("新分层"));
}

void TestVdbPanelWiring::resourceFailureClearsTheTable() {
  HeldHarness h;
  h.workflow.rows.insert(QStringLiteral("/well"), {namedRow("r1", "井头一")});
  FakeHost host;
  VdbDialogHarness panel;
  connectVdbDialogs(panel.dialogs(), &h.workflow, host.callbacks(), &panel);
  connectCatalog(h, panel);
  h.workflow.answerFront();
  h.workflow.answerFront();
  QCOMPARE(rowCount(panel), 1);
  h.workflow.resourceFailure = {VdbErrorKind::Network, QStringLiteral("boom")};
  panel.downloadPage()->findChild<QLineEdit *>("vdbSearch")->setText("a");
  panel.downloadPage()->findChild<QPushButton *>("vdbSearchButton")->click();
  QTRY_COMPARE(h.workflow.heldCount(), 2);
  h.workflow.answerFront();
  h.workflow.answerFront();
  auto *page = panel.downloadPage();
  QTRY_COMPARE(rowCount(panel), 0);
  QVERIFY(emptyText(page).contains(vdbErrorText({VdbErrorKind::Network, {}})));
  QVERIFY(!emptyText(page).contains(QStringLiteral("boom")));
  QVERIFY(!page->property("vdbBusy").toBool());
}

void TestVdbPanelWiring::downloadRunsOneJobAndSettlesBusy() {
  HeldHarness h;
  h.workflow.requestError = {VdbErrorKind::RemoteFailure, QStringLiteral("platform said no")};
  FakeHost host;
  VdbDialogHarness panel;
  connectVdbDialogs(panel.dialogs(), &h.workflow, host.callbacks(), &panel);
  auto *page = panel.downloadPage();
  page->setConnected(true);
  page->setProjectOpen(true, false, QString());
  page->setResources({resource("r1", "VDB_1"), resource("r2", "VDB_1")}, 2);
  auto *table = resourceTable(panel);
  table->item(0, 0)->setCheckState(Qt::Checked);
  table->item(1, 0)->setCheckState(Qt::Checked);
  auto *download = page->findChild<QPushButton *>("vdbDownloadButton");
  QVERIFY(download->isEnabled());
  download->click(); // 申请转换就失败：这一单随即结束
  QCOMPARE(h.workflow.downloadCalls, 1); // 同一数据集的两条资源并成一次申请
  auto *batchDlg = panel.findChild<QDialog *>(QStringLiteral("vdbBatchDownloadDialog"));
  QVERIFY2(batchDlg, "批量下载 (>=2 条) 应创建批量进度对话框");
  QTRY_COMPARE(host.finished.size(), 1);
  QCOMPARE(host.finished.first().size(), 2);
  for (const auto &result : host.finished.first()) QVERIFY(result.outcome == VdbDownloadOutcome::Failed);
  QVERIFY(!page->property("vdbBusy").toBool()); // 结束后不留忙碌
  QVERIFY(download->isEnabled());
  QCOMPARE(table->item(0, 7)->text(), QStringLiteral("失败"));
  QCOMPARE(batchDlg->findChild<QPushButton *>("vdbBatchActionButton")->text(), QStringLiteral("确定"));
}

void TestVdbPanelWiring::downloadStaysBusyUntilTheJobSettles() {
  HeldHarness h;
  h.workflow.captureImport = true;
  h.workflow.records.insert("r1", wire("VDB_1", "A1"));
  FakeHost host;
  VdbDialogHarness panel;
  connectVdbDialogs(panel.dialogs(), &h.workflow, host.callbacks(), &panel);
  auto *page = panel.downloadPage();
  page->setConnected(true);
  page->setProjectOpen(true, false, QString());
  page->setResources({resource("r1", "VDB_1")}, 1);
  resourceTable(panel)->item(0, 0)->setCheckState(Qt::Checked);
  auto *download = page->findChild<QPushButton *>("vdbDownloadButton");
  download->click();
  QCOMPARE(h.workflow.downloadCalls, 1);
  QVERIFY(!panel.findChild<QDialog *>(QStringLiteral("vdbBatchDownloadDialog"))); // 单条不弹批量框
  QTRY_VERIFY(h.workflow.capturedImportDone);
  QVERIFY(page->property("vdbBusy").toBool()); // 导入没回：仍在途
  QVERIFY(!download->isEnabled());
  QVERIFY(host.finished.isEmpty());
  h.workflow.capturedImportDone({}, QString(), false);
  QTRY_COMPARE(host.finished.size(), 1);
  QCOMPARE(host.finished.first().size(), 1);
  QTRY_VERIFY(!page->property("vdbBusy").toBool());
}

void TestVdbPanelWiring::locateIsForwardedToTheHost() {
  HeldHarness h;
  FakeHost host;
  VdbDialogHarness panel;
  connectVdbDialogs(panel.dialogs(), &h.workflow, host.callbacks(), &panel);
  auto *page = panel.downloadPage();
  page->setConnected(true); // 带结果的行只在连上平台后出现；没连接时资源表整体禁用
  page->setResources({resource("r1", "VDB_1")}, 1);
  VdbDownloadResult imported;
  imported.resourceId = "r1";
  imported.outcome = VdbDownloadOutcome::Imported;
  imported.assetId = "asset-1";
  page->setResults({imported});
  auto *locate = qobject_cast<QPushButton *>(resourceTable(panel)->cellWidget(0, 8));
  QVERIFY(locate && locate->isEnabled());
  locate->click();
  QCOMPARE(host.located, QStringList{"asset-1"});
}

void TestVdbPanelWiring::savedSettingsReconnect() {
  HeldHarness h;
  FakeHost host;
  VdbDialogHarness panel;
  connectVdbDialogs(panel.dialogs(), &h.workflow, host.callbacks(), &panel);
  connectCatalog(h, panel);
  h.workflow.answerFront();
  h.workflow.answerFront();
  QCOMPARE(h.workflow.heldCount(), 0);
  h.workflow.notifySettingsChanged();
  QCOMPARE(h.workflow.heldCount(), 1); // 重新读一次目录
  h.workflow.answerFront();
  QTRY_COMPARE(h.workflow.heldCount(), 2);
  QVERIFY(labelText(&panel).contains(QStringLiteral("已连接")));
  h.workflow.answerFront();
  h.workflow.answerFront();
}

void TestVdbPanelWiring::filtersAreRememberedThroughTheHost() {
  HeldHarness h;
  FakeHost host;
  VdbDialogHarness panel;
  connectVdbDialogs(panel.dialogs(), &h.workflow, host.callbacks(), &panel);
  connectCatalog(h, panel);
  QCOMPARE(host.remembered.size(), 1); // 目录回来后的第一轮
  h.workflow.answerFront();
  h.workflow.answerFront();
  const auto select = [&panel](const char *name, const QVariant &data) {
    auto *combo = panel.findChild<QComboBox *>(name);
    QVERIFY(combo);
    const int index = combo->findData(data);
    QVERIFY(index >= 0);
    combo->setCurrentIndex(index);
  };
  select("vdbSourceFilter", "SRC");
  QTRY_COMPARE(h.workflow.heldCount(), 1);
  h.workflow.answerFront(); // packages
  select("vdbProjectFilter", "AREA-1");
  auto *objectCombo = panel.findChild<VdbCheckableComboBox *>("vdbObjectFilter");
  QVERIFY(objectCombo);
  objectCombo->setSelectedValues({QStringLiteral("井 A")});
  QTRY_VERIFY(host.remembered.size() >= 2);
  QCOMPARE(host.remembered.last().source, QStringLiteral("SRC"));
  QCOMPARE(host.remembered.last().package, QStringLiteral("PKG-1"));
  QCOMPARE(host.remembered.last().workArea, QStringLiteral("AREA-1"));
  QVERIFY(host.remembered.last().datasetIds.contains(QStringLiteral("T1")));
  QTRY_VERIFY(h.workflow.heldCount() >= 1);
  while (h.workflow.heldCount() > 0) h.workflow.answerFront();
}

void TestVdbPanelWiring::destroyedPartnersStopCallbacks() {
  auto first = std::make_unique<HeldHarness>();
  FakeHost host;
  {
    VdbDialogHarness panel;
    connectVdbDialogs(panel.dialogs(), &first->workflow, host.callbacks(), &panel);
    panel.show();
    QTRY_COMPARE(first->workflow.heldCount(), 1);
  } // 面板先销毁：接线对象挂在它下面，一起没了
  first->workflow.answerFront(); // 迟到的目录应答：没有面板可回填，也不崩
  QTest::qWait(400);
  QVERIFY(host.finished.isEmpty());

  auto second = std::make_unique<HeldHarness>();
  second->workflow.rows.insert(QStringLiteral("/well"), {namedRow("r1", "井头一")});
  VdbDialogHarness panel;
  connectVdbDialogs(panel.dialogs(), &second->workflow, host.callbacks(), &panel);
  connectCatalog(*second, panel);
  second->workflow.answerFront();
  second->workflow.answerFront();
  QCOMPARE(rowCount(panel), 1);
  second.reset(); // 作业都已应答：编排析构不等超时
  panel.downloadPage()->findChild<QLineEdit *>("vdbSearch")->setText("late");
  panel.downloadPage()->findChild<QPushButton *>("vdbSearchButton")->click();
  QTest::qWait(450);
  QCOMPARE(rowCount(panel), 1); // 没有编排可问：表格原样保留
}

// 状态列取自传输记录（设计 §5.2、§5.3-7）：以前会话导入的资源也显示“已导入”并且能定位；
// 失败的原因在状态格的 tooltip 里。
void TestVdbPanelWiring::transferRecordsDriveStatusAndLocate() {
  HeldHarness h;
  FakeHost host;
  VdbDialogHarness panel;
  connectVdbDialogs(panel.dialogs(), &h.workflow, host.callbacks(), &panel);
  auto *page = panel.downloadPage();
  page->setConnected(true);
  page->setResources({resource("r1", "VDB_1"), resource("r2", "VDB_3")}, 2);
  VdbTransferRecord imported, failed;
  imported.resourceId = "r1";
  imported.assetId = "asset-1";
  imported.stage = VdbTransferStage::Imported;
  failed.resourceId = "r2";
  failed.stage = VdbTransferStage::Failed;
  failed.errorText = "平台转换失败";
  h.store.add(imported);
  h.store.add(failed);
  auto *table = resourceTable(panel);
  QCOMPARE(table->item(0, 7)->text(), QStringLiteral("已导入"));
  QCOMPARE(table->item(1, 7)->text(), QStringLiteral("失败"));
  QCOMPARE(table->item(1, 7)->toolTip(), QStringLiteral("平台转换失败"));
  auto *locate = qobject_cast<QPushButton *>(table->cellWidget(0, 8));
  QVERIFY(locate && locate->isEnabled());
  locate->click();
  QCOMPARE(host.located, QStringList{"asset-1"});
}

// 存储开着还不够：关工程时记录写不进盘，存储为了不丢唯一副本仍开着——那时没有工程，记录不属于任何
// 工程，状态列不显示、也不能定位。
void TestVdbPanelWiring::anOpenStoreWithoutAProjectShowsNoStatus() {
  HeldHarness h;
  FakeHost host;
  VdbDialogHarness panel;
  connectVdbDialogs(panel.dialogs(), &h.workflow, host.callbacks(), &panel);
  auto *page = panel.downloadPage();
  page->setConnected(true);
  page->setResources({resource("r1", "VDB_1")}, 1);
  VdbTransferRecord imported;
  imported.resourceId = "r1";
  imported.assetId = "asset-of-a-closed-project";
  imported.stage = VdbTransferStage::Imported;
  h.store.add(imported);
  auto *table = resourceTable(panel);
  QCOMPARE(table->item(0, 7)->text(), QStringLiteral("已导入")); // 有工程：照常显示
  // 工程关了，存储没关掉
  h.workflow.setProject(nullptr, nullptr);
  QVERIFY(h.store.isOpen());
  QVERIFY(!h.workflow.hasProject());
  QCOMPARE(table->item(0, 7)->text(), QStringLiteral("未下载"));
  auto *locate = qobject_cast<QPushButton *>(table->cellWidget(0, 8));
  QVERIFY(locate && !locate->isEnabled());
  locate->click();
  QVERIFY(host.located.isEmpty());
}

// 换了工程：上个工程的结果不能留着——否则“定位”会带着上个工程的资产号去选。
void TestVdbPanelWiring::projectChangeClearsStaleResults() {
  HeldHarness h;
  FakeHost host;
  VdbDialogHarness panel;
  connectVdbDialogs(panel.dialogs(), &h.workflow, host.callbacks(), &panel);
  auto *page = panel.downloadPage();
  page->setConnected(true);
  page->setProjectOpen(true, false, QString());
  page->setResources({resource("r1", "VDB_1")}, 1);
  VdbDownloadResult imported;
  imported.resourceId = "r1";
  imported.outcome = VdbDownloadOutcome::Imported;
  imported.assetId = "asset-in-the-old-project";
  page->setResults({imported});
  auto *before = qobject_cast<QPushButton *>(resourceTable(panel)->cellWidget(0, 8));
  QVERIFY(before && before->isEnabled());
  h.workflow.notifyProjectChanged();
  auto *after = qobject_cast<QPushButton *>(resourceTable(panel)->cellWidget(0, 8));
  QVERIFY(after && !after->isEnabled());
  QCOMPARE(resourceTable(panel)->item(0, 7)->text(), QStringLiteral("未下载"));
  after->click();
  QVERIFY(host.located.isEmpty());
}

// 每个对象类型各查各的第 N 页：总页数取最大的那个，不是把两个查询的总数加起来；总数未知时，
// 只要有一个查询的页是满的就还有下一页。
void TestVdbPanelWiring::pageCountIsTheWidestQuery() {
  struct State {
    int rowCount = 0;
    int pageCount = 0;
    bool hasNext = false;
    int resourceCalls = 0;
  };
  // 断言都放在 lambda 外面：QCOMPARE 里的 return 会让带返回值的 lambda 被推导成 void。
  const auto load = [](HeldHarness &h, int wellRows, qint64 wellTotal, int wellboreRows,
                       qint64 wellboreTotal) {
    h.workflow.rows.insert(QStringLiteral("/well"), rows(wellRows, QStringLiteral("井头")));
    h.workflow.totals.insert(QStringLiteral("well"), wellTotal);
    h.workflow.rows.insert(QStringLiteral("/wellbore"), rows(wellboreRows, QStringLiteral("分层")));
    h.workflow.totals.insert(QStringLiteral("wellbore"), wellboreTotal);
    FakeHost host;
    VdbDialogHarness panel;
    connectVdbDialogs(panel.dialogs(), &h.workflow, host.callbacks(), &panel);
    connectCatalog(h, panel);
    h.workflow.answerFront();
    h.workflow.answerFront();
    State state;
    state.rowCount = resourceTable(panel)->rowCount();
    state.pageCount = panel.downloadPage()->pageCount();
    state.hasNext = panel.findChild<QPushButton *>("vdbNextPage")->isEnabled();
    state.resourceCalls = h.workflow.resourceCalls;
    return state;
  };
  HeldHarness narrow;
  auto state = load(narrow, 10, 10, 12, 12);
  QCOMPARE(state.resourceCalls, 2); // 每个对象类型一条查询，各应答一次
  QCOMPARE(state.rowCount, 22);
  QCOMPARE(state.pageCount, 1); // 10 + 12 = 22 行，但两个查询在每页 15 条下都只有 1 页
  QVERIFY(!state.hasNext);

  HeldHarness wide;
  state = load(wide, 15, 25, 12, 12);
  QCOMPARE(state.resourceCalls, 2);
  QCOMPARE(state.rowCount, 27);
  QCOMPARE(state.pageCount, 2);
  QVERIFY(state.hasNext);

  HeldHarness unknown;
  state = load(unknown, 15, -1, 3, -1); // 平台没给总数；well 的页是满的
  QCOMPARE(state.rowCount, 18);
  QCOMPARE(state.pageCount, 0);
  QVERIFY(state.hasNext);
}

// “记住筛选”经编排落盘（视图层不碰 QSettings）；翻页不算改筛选，改勾数据集和切换工区都会记住（对齐 50de02e4）。
void TestVdbPanelWiring::selectionIsRememberedOncePerChange() {
  HeldHarness h;
  h.workflow.rows.insert(QStringLiteral("/well"), rows(15, QStringLiteral("井头")));
  h.workflow.totals.insert(QStringLiteral("well"), 30);
  VdbDialogHarness panel; // 宿主不给 remember：走编排
  connectVdbDialogs(panel.dialogs(), &h.workflow, {}, &panel);
  connectCatalog(h, panel);
  QCOMPARE(h.workflow.remembered.size(), 1);
  auto *page = panel.downloadPage();
  page->setResources(rows(15, QStringLiteral("井头")), 30);
  panel.findChild<QPushButton *>("vdbNextPage")->click(); // 翻页：同一组筛选
  QTRY_COMPARE(h.workflow.heldCount(), 4); // 第一轮的两条还没答，加上第二轮的两条
  h.workflow.answerFront();
  h.workflow.answerFront();
  h.workflow.answerFront(); // 第一轮的两条（已作废）
  h.workflow.answerFront();
  QCOMPARE(h.workflow.remembered.size(), 1);
  auto *tree = panel.findChild<QTreeWidget *>("vdbDatasetTree");
  QVERIFY(tree);
  tree->topLevelItem(0)->child(1)->setCheckState(0, Qt::Unchecked); // 少勾一个数据集：datasetIds 变化应记住
  QTRY_COMPARE(h.workflow.heldCount(), 1);
  h.workflow.answerFront();
  QCOMPARE(h.workflow.remembered.size(), 2);
  QCOMPARE(h.workflow.remembered.last().datasetIds, QStringList{QStringLiteral("T1")});
  auto *proj = panel.findChild<QComboBox *>("vdbProjectFilter");
  QVERIFY(proj);
  const int index = proj->findData("AREA-1");
  QVERIFY(index >= 0);
  proj->setCurrentIndex(index);
  QTRY_COMPARE(h.workflow.remembered.size(), 3);
  QCOMPARE(h.workflow.remembered.last().workArea, QStringLiteral("AREA-1"));
  QTRY_VERIFY(h.workflow.heldCount() >= 1);
  while (h.workflow.heldCount() > 0) h.workflow.answerFront();
}

void TestVdbPanelWiring::packagesRequestedCallsLoadPackages() {
  HeldHarness h;
  FakeHost host;
  VdbDialogHarness panel;
  connectVdbDialogs(panel.dialogs(), &h.workflow, host.callbacks(), &panel);
  connectCatalog(h, panel);
  h.workflow.answerFront();
  h.workflow.answerFront();

  panel.findChild<QPushButton *>("vdbPackageSearch")->click();
  QTRY_COMPARE(h.workflow.heldCount(), 1);
  h.workflow.answerFront();
  QCOMPARE(h.workflow.packageCalls, 1);
  auto *pkgTable = panel.findChild<QTableWidget *>("vdbPackageTable");
  QVERIFY(pkgTable);
  QCOMPARE(pkgTable->rowCount(), 1);
  QCOMPARE(pkgTable->item(0, 0)->text(), QStringLiteral("SRC"));
  QCOMPARE(pkgTable->item(0, 0)->toolTip(), QStringLiteral("记录二"));
  QCOMPARE(pkgTable->item(0, 0)->data(Qt::UserRole).toString(), QStringLiteral("PKG-2"));
  QTRY_VERIFY(h.workflow.heldCount() >= 1);
  while (h.workflow.heldCount() > 0) h.workflow.answerFront();
}

void TestVdbPanelWiring::previewAndProgressAreWiredThroughPanel() {
  HeldHarness h;
  h.workflow.logResources.insert(QStringLiteral("r1"));
  FakeHost host;
  VdbDialogHarness panel;
  connectVdbDialogs(panel.dialogs(), &h.workflow, host.callbacks(), &panel);
  auto *page = panel.downloadPage();
  page->setConnected(true);
  page->setResources({resource("r1", "VDB_5")}, 1);

  page->findChild<QPushButton *>("vdbPreviewDownloadButton")->click();
  QTRY_VERIFY(!h.workflow.held.isEmpty());
  while (!h.workflow.held.isEmpty()) h.workflow.answerFront();
  VdbPreviewDialog *dlg = nullptr;
  QTRY_VERIFY([&] {
    for (QWidget *w : QApplication::topLevelWidgets())
      if (auto *cand = qobject_cast<VdbPreviewDialog *>(w)) { dlg = cand; return true; }
    return false;
  }());
  QVERIFY(dlg);
  QVERIFY(dlg->findChild<QPlainTextEdit *>("vdbPreviewContent")->toPlainText().contains(QStringLiteral("A1")));
  dlg->close();

  emit h.workflow.downloadProgress(0, 2, 4, 2, 0, QStringLiteral("导入中"));
  auto *bar = page->findChild<QProgressBar *>("vdbDownloadProgress");
  QVERIFY(bar && !bar->isHidden() && bar->parentWidget() && !bar->parentWidget()->isHidden());
  QCOMPARE(bar->value(), 2);
  QCOMPARE(bar->maximum(), 4);
}

PALEO_QTEST_MAIN( TestVdbPanelWiring )
#include "tst_vdbpanelwiring.moc"


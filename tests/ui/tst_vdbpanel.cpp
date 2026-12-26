// 层：测试壳
// tst_vdbpanel — VDB 数据交换面板的离线视图契约（PR-C Task 5）。
#include "../support/paleo_qtest_batch.h"
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QProgressBar>
#include <QScrollArea>
#include <QScrollBar>
#include <QSignalSpy>
#include <QStackedWidget>
#include <QTabBar>
#include <QTableWidget>
#include <QTest>
#include <QTimer>
#include <QTreeWidget>
#include <QUrl>

#include "../src/ui/vdb/vdbconnectiondialog.h"
#include "../src/ui/vdb/vdbdownloadpage.h"
#include "../src/ui/vdb/vdberrortext.h"
#include "../src/ui/vdb/vdbexchangedialog.h"
#include "../src/ui/vdb/vdbresulttext.h"
#include "../src/ui/vdb/vdbtransferspage.h"
#include "../src/ui/vdb/vdbuploadpage.h"
#include "../src/ui/vdb/vdbwidgets.h"
#include "../src/workflow/vdbexchangeworkflow.h"

Q_DECLARE_METATYPE(paleo::vdb::VdbResourceQuery)
Q_DECLARE_METATYPE(QVector<paleo::vdb::VdbResourceQuery>)
Q_DECLARE_METATYPE(paleo::vdb::VdbDownloadRequest)

using namespace paleo::vdb;

namespace {

class RejectingWorkflow final : public VdbExchangeWorkflow {
public:
  RejectingWorkflow() : VdbExchangeWorkflow(nullptr, nullptr, nullptr, nullptr) {}

protected:
  qint64 postJob(VdbLane, const VdbEngine::Job &, const VdbEngine::Done &) override { return 0; }
};

int dataIndex(const QComboBox *combo, const QVariant &data) {
  for (int i = 0; i < combo->count(); ++i)
    if (combo->itemData(i) == data) return i;
  return -1;
}

QTreeWidgetItem *datasetItem(QTreeWidget *tree, const QString &code) {
  for (int i = 0; i < tree->topLevelItemCount(); ++i) { // 两级：数据分类分组 → 数据集
    auto *group = tree->topLevelItem(i);
    if (group->data(0, Qt::UserRole + 1).toString() == code ||
        group->data(0, Qt::UserRole).toString() == code)
      return group;
    for (int j = 0; j < group->childCount(); ++j) {
      auto *leaf = group->child(j);
      if (leaf->data(0, Qt::UserRole + 1).toString() == code ||
          leaf->data(0, Qt::UserRole).toString() == code)
        return leaf;
    }
  }
  return nullptr;
}

QString labelText(QWidget *root, const QString &objectName) {
  auto *label = root->findChild<QLabel *>(objectName);
  return label ? label->text() : QString();
}

VdbResource resource(const QString &id, const QString &code, const QString &bo, const QString &bot) {
  VdbResource row;
  row.resourceId = id;
  row.typeId = "type-" + code;
  row.typeCode = code;
  row.resourceName = id + " resource";
  row.bo = bo;
  row.bot = bot;
  row.crs = "EPSG:4326";
  return row;
}

VdbCatalogSnapshot catalog() {
  VdbCatalogSnapshot snapshot;
  snapshot.sources.append({"source-id", "SRC", "来源软件"});
  snapshot.packages.append({"PKG-1", "上传记录一", "SRC", "1.0", "2026-12-01", "tester"});
  snapshot.packagesTotal = 1;
  snapshot.projects.append({"PROJ-1", "工区一", "tester"});
  snapshot.workAreas.append({"AREA-1", "AREA", "工区一"});
  snapshot.objects.append({"BO-1", "WELL-A", "井 A"});
  snapshot.objects.append({"BO-2", "WELL-B", "井 B"});
  snapshot.datasets.append({"T-VDB1", "VDB_1", "井头", "well", {}});
  snapshot.datasets.append({"T-VDB3", "VDB_3", "井分层", "well", {}});
  snapshot.datasets.append({"T-VDB9999", "VDB_9999", "暂未支持的数据集", "well", {}});
  snapshot.coordinateSystems.append({"EPSG:32650", "WGS 84 / UTM zone 50N", QString()});
  return snapshot;
}

VdbDownloadResult result(const QString &id, VdbDownloadOutcome outcome, const QString &message = {}) {
  VdbDownloadResult row;
  row.resourceId = id;
  row.outcome = outcome;
  row.message = message;
  return row;
}

} // namespace

class TestVdbPanel : public QObject {
  Q_OBJECT
private slots:
  void dialogsHaveThreeStandaloneWindowsAndWideLayout();
  void connectionBarReflectsState();
  void withoutProjectTheActionIsDisabledWithReason();
  void filtersDriveOneQuery();
  void selectionBadgeCountsChecked();
  void statusColumnComesFromTransfers();
  void emptyStates();
  void datasetTreeMarksUnsupportedAndUnauthorizedTypes();
  void targetCrsFollowsProjectGeoreference();
  void targetCrsDefaultsToTheProjectCrsUntilTheUserChooses();
  void progressAppearsOnlyAfterOneSecond();
  void errorTextIsLocalized();
  // 下载结束后的通知文案（Task 6，vdbresulttext）：只有已取消的不弹；成功走状态栏信息；
  // 有失败项走警告并逐项点名。资源名从已加载的资源行里查（结果里只带资源号）。
  void resultNoticeStaysSilentWhenEverythingWasCancelled();
  void resultNoticeSummarisesWhatReachedTheProject();
  void resultNoticeNamesEachFailure();
  void resourceNameLooksUpTheLoadedRows();
  void connectionDialogOnlyRequests();
  void connectionDialogPresetTransitionsDoNotLeakTestOrLocalFields();
  void busyDialogBlocksClose();
  void synchronousValidationFailureDoesNotLeaveDialogBusy();
};

void TestVdbPanel::dialogsHaveThreeStandaloneWindowsAndWideLayout() {
  auto *dlPage = new VdbDownloadPage;
  VdbExchangeDialog dlDialog(dlPage, QStringLiteral("VDB 数据下载"), true);
  dlDialog.resize(1200, 720);
  dlDialog.show();
  QTest::qWait(50);

  auto *recordsBtn = dlDialog.findChild<QPushButton *>("vdbRecordsButton");
  QVERIFY(recordsBtn);
  QCOMPARE(recordsBtn->text(), QStringLiteral("传输记录"));
  dlDialog.setTransferCount(3);
  QCOMPARE(recordsBtn->text(), QStringLiteral("传输记录 (3)"));
  dlDialog.setTransferCount(0);
  QCOMPARE(recordsBtn->text(), QStringLiteral("传输记录"));

  auto *pkgPane = dlPage->findChild<QWidget *>("vdbPackagePane");
  auto *datasets = dlPage->findChild<QWidget *>("vdbDatasetColumn");
  auto *resultsArea = dlPage->findChild<QWidget *>("vdbResultsArea");
  QVERIFY(pkgPane && datasets && resultsArea);
  QVERIFY(pkgPane->mapTo(&dlDialog, QPoint()).x() < datasets->mapTo(&dlDialog, QPoint()).x());
  QVERIFY(datasets->mapTo(&dlDialog, QPoint()).x() < resultsArea->mapTo(&dlDialog, QPoint()).x());
  // 三栏在水平分割器里并排：顶边对齐。
  QVERIFY(qAbs(pkgPane->mapTo(&dlDialog, QPoint()).y() - datasets->mapTo(&dlDialog, QPoint()).y()) <= 2);
  QVERIFY(qAbs(pkgPane->mapTo(&dlDialog, QPoint()).y() - resultsArea->mapTo(&dlDialog, QPoint()).y()) <= 2);

  VdbExchangeDialog ulDialog(new VdbUploadPage, QStringLiteral("VDB 数据上传"), true);
  VdbExchangeDialog recDialog(new VdbTransferRecordsPage, QStringLiteral("VDB 传输记录"), false);
  QVERIFY(ulDialog.findChild<QPushButton *>("vdbRecordsButton"));
  QVERIFY(!recDialog.findChild<QPushButton *>("vdbRecordsButton"));
}

void TestVdbPanel::connectionBarReflectsState() {
  VdbExchangeDialog dialog(new VdbDownloadPage, QStringLiteral("VDB 数据下载"), true);
  dialog.setConnected(false, QString(), QString());
  QVERIFY(labelText(&dialog, "vdbConnectionStatus").contains(QStringLiteral("未连接")));
  QVERIFY(labelText(&dialog, "vdbConnectionStatus").contains(QStringLiteral("数智 CEC")));

  QSignalSpy requested(&dialog, &VdbExchangeDialog::settingsRequested);
  auto *button = dialog.findChild<QPushButton *>("vdbConnectionSettings");
  QVERIFY(button);
  button->click();
  QCOMPARE(requested.count(), 1);

  dialog.setConnected(true, QStringLiteral("本地模拟器"), QStringLiteral("tester"));
  QVERIFY(labelText(&dialog, "vdbConnectionStatus").contains(QStringLiteral("已连接")));
  QVERIFY(labelText(&dialog, "vdbConnectionStatus").contains(QStringLiteral("tester")));
}

void TestVdbPanel::withoutProjectTheActionIsDisabledWithReason() {
  VdbDownloadPage page;
  page.setProjectOpen(false, false, QString());
  auto *download = page.findChild<QPushButton *>("vdbDownloadButton");
  QVERIFY(download);
  QVERIFY(!download->isEnabled());
  QVERIFY(download->toolTip().contains(QStringLiteral("没有打开的工程")));
}

void TestVdbPanel::filtersDriveOneQuery() {
  VdbDownloadPage page;
  page.setConnected(true);
  page.setProjectOpen(true, true, "EPSG:32650");
  QSignalSpy changed(&page, &VdbDownloadPage::filtersChanged);
  page.setCatalog(catalog());

  auto *source = page.findChild<QComboBox *>("vdbSourceFilter");
  auto *packageTable = page.findChild<QTableWidget *>("vdbPackageTable");
  auto *project = page.findChild<QComboBox *>("vdbProjectFilter");
  auto *object = page.findChild<VdbCheckableComboBox *>("vdbObjectFilter");
  auto *search = page.findChild<QLineEdit *>("vdbSearch");
  QVERIFY(source && packageTable && project && object && search);
  QCOMPARE(packageTable->rowCount(), 1);
  QTRY_COMPARE(changed.count(), 1); // 目录到了后立即触发首轮查询

  const int sourceIndex = dataIndex(source, "SRC");
  const int projectIndex = dataIndex(project, "PROJ-1");
  QVERIFY(sourceIndex >= 0 && projectIndex >= 0);

  QSignalSpy pkgReq(&page, &VdbDownloadPage::packagesRequested);
  source->setCurrentIndex(sourceIndex);
  QCOMPARE(pkgReq.count(), 1);
  object->setSelectedValues({QStringLiteral("井 A")});
  QTRY_COMPARE(changed.count(), 2);
  project->setCurrentIndex(projectIndex);
  QTRY_COMPARE(changed.count(), 3);
  search->setText("alpha");
  page.findChild<QPushButton *>("vdbSearchButton")->click();
  QTRY_COMPARE(changed.count(), 4);

  const auto queries = qvariant_cast<QVector<VdbResourceQuery>>(changed.last().at(0));
  QCOMPARE(queries.size(), 1);
  const auto query = queries.front();
  QCOMPARE(query.source, QStringLiteral("SRC"));
  QCOMPARE(query.projectId, QStringLiteral("PROJ-1"));
  QCOMPARE(query.packageId, QStringLiteral("PKG-1"));
  QCOMPARE(query.bos, QStringList({"井 A"}));
  QCOMPARE(query.resourceName, QStringLiteral("alpha"));
  QVERIFY(!query.bot.isEmpty());
  QVERIFY(query.typeIds.contains("T-VDB1"));
}

void TestVdbPanel::selectionBadgeCountsChecked() {
  VdbDownloadPage page;
  page.setConnected(true);
  page.setProjectOpen(true, true, "EPSG:32650");
  page.setResources({resource("r1", "VDB_1", "WELL-A-WB1", "wellbore"),
                     resource("r2", "VDB_3", "WELL-A-WB2", "wellbore")});
  auto *table = page.findChild<QTableWidget *>("vdbResourceTable");
  QVERIFY(table);
  QCOMPARE(table->rowCount(), 2);
  QCOMPARE(page.selectedResources().size(), 2); // 默认全选
  QCOMPARE(labelText(&page, "vdbSelectionBadge"), QStringLiteral("已选 2 条"));
  auto *clearBtn = page.findChild<QPushButton *>("vdbClearSelectionButton");
  QVERIFY(clearBtn);
  clearBtn->click();
  QCOMPARE(page.selectedResources().size(), 0);
  QCOMPARE(labelText(&page, "vdbSelectionBadge"), QStringLiteral("已选 0 条"));
  table->item(0, 0)->setCheckState(Qt::Checked);

  const auto selected = page.selectedResources();
  QCOMPARE(selected.size(), 1);
  QCOMPARE(selected[0].resourceId, QStringLiteral("r1"));
  QCOMPARE(labelText(&page, "vdbSelectionBadge"), QStringLiteral("已选 1 条"));
}

void TestVdbPanel::statusColumnComesFromTransfers() {
  VdbDownloadPage page;
  page.setConnected(true);
  page.setResources({resource("r1", "VDB_1", "WELL-A", "well")});
  auto *table = page.findChild<QTableWidget *>("vdbResourceTable");
  QVERIFY(table);
  int statusColumn = -1;
  for (int i = 0; i < table->columnCount(); ++i)
    if (table->horizontalHeaderItem(i)->text() == QStringLiteral("状态")) statusColumn = i;
  QVERIFY(statusColumn >= 0);
  VdbTransferRecord imported; // 状态列取自传输记录
  imported.resourceId = "r1";
  imported.stage = VdbTransferStage::Imported;
  page.setTransfers({imported});
  QCOMPARE(table->item(0, statusColumn)->text(), QStringLiteral("已导入"));
}

void TestVdbPanel::emptyStates() {
  VdbDownloadPage page;
  page.setConnected(false);
  const QString disconnected = labelText(&page, "vdbEmptyState");
  page.setConnected(true);
  page.setResources(QVector<VdbResource>{}); // 空列表写明类型：空的 {} 和“合并页”那个重载分不清
  const QString noData = labelText(&page, "vdbEmptyState");
  page.setCatalog({});
  const QString noPermission = labelText(&page, "vdbEmptyState");
  QVERIFY(disconnected.contains(QStringLiteral("未连接")));
  QVERIFY(noData.contains(QStringLiteral("没有符合筛选条件")));
  QVERIFY(noPermission.contains(QStringLiteral("未授权")));
  QVERIFY(disconnected != noData && noData != noPermission && disconnected != noPermission);
}

void TestVdbPanel::datasetTreeMarksUnsupportedAndUnauthorizedTypes() {
  VdbDownloadPage page;
  page.setCatalog(catalog());
  auto *tree = page.findChild<QTreeWidget *>("vdbDatasetTree");
  QVERIFY(tree);
  auto *head = datasetItem(tree, "VDB_1");
  auto *strat = datasetItem(tree, "VDB_3");
  auto *other = datasetItem(tree, "VDB_9999");
  QVERIFY(head && strat && other);
  QVERIFY(head->flags() & Qt::ItemIsUserCheckable);
  QVERIFY(strat->flags() & Qt::ItemIsUserCheckable);
  QCOMPARE(head->toolTip(0), QStringLiteral("VDB_1"));
  QCOMPARE(other->parent()->text(0), QStringLiteral("其他数据"));
}

void TestVdbPanel::targetCrsFollowsProjectGeoreference() {
  VdbDownloadPage page;
  auto *target = page.findChild<QComboBox *>("vdbTargetCrs");
  QVERIFY(target);
  page.setProjectOpen(true, false, QString());
  QCOMPARE(target->count(), 1);
  QVERIFY(page.targetCrs().isEmpty());
  page.setProjectOpen(true, true, "EPSG:32650");
  QCOMPARE(target->count(), 2);
  QVERIFY(target->itemText(1).contains(QStringLiteral("工程坐标系")));
  target->setCurrentIndex(1);
  QCOMPARE(page.targetCrs(), QStringLiteral("EPSG:32650"));
}

void TestVdbPanel::targetCrsDefaultsToTheProjectCrsUntilTheUserChooses() {
  VdbDownloadPage page;
  auto *target = page.findChild<QComboBox *>("vdbTargetCrs");
  QVERIFY(target);
  // 先没工程、后来开了有大地参考的工程：默认落在“工程坐标系”，不是“沿用来源”（设计 §5.3-4）。
  page.setProjectOpen(true, false, QString());
  page.setProjectOpen(true, true, "EPSG:32650");
  QCOMPARE(page.targetCrs(), QStringLiteral("EPSG:32650"));
  // 用户自己选了“沿用来源”：同一工程再报一次（元数据更新）不改用户的选择。
  target->setCurrentIndex(0);
  QVERIFY(page.targetCrs().isEmpty());
  page.setProjectOpen(true, true, "EPSG:32650");
  QVERIFY(page.targetCrs().isEmpty());
  // 用户选了“工程坐标系”，换到坐标系不同的工程：跟随新工程的坐标系。
  target->setCurrentIndex(1);
  QCOMPARE(page.targetCrs(), QStringLiteral("EPSG:32650"));
  page.setProjectOpen(true, true, "EPSG:4326");
  QCOMPARE(page.targetCrs(), QStringLiteral("EPSG:4326"));
  // 关工程再开：上一个工程里的选择不带过来，回到默认。
  target->setCurrentIndex(0);
  QVERIFY(page.targetCrs().isEmpty());
  page.setProjectOpen(false, false, QString());
  page.setProjectOpen(true, true, "EPSG:4326");
  QCOMPARE(page.targetCrs(), QStringLiteral("EPSG:4326"));
}

void TestVdbPanel::progressAppearsOnlyAfterOneSecond() {
  VdbDownloadPage page;
  page.show();
  auto *progress = page.findChild<QProgressBar *>("vdbDownloadProgress");
  QVERIFY(progress);
  page.setBusy(true);
  QVERIFY(!progress->isVisible());
  QTRY_VERIFY_WITH_TIMEOUT(progress->isVisible(), 3000);
  page.setBusy(false);
  QVERIFY(!progress->isVisible());
}

void TestVdbPanel::errorTextIsLocalized() {
  const QString authentication = vdbErrorText({VdbErrorKind::Authentication, "raw"});
  const QString cancelled = vdbErrorText({VdbErrorKind::Cancelled, "raw"});
  const QString unknown = vdbErrorText({VdbErrorKind::SubmissionUnknown, "raw"});
  QVERIFY(!authentication.isEmpty() && !cancelled.isEmpty() && !unknown.isEmpty());
  QVERIFY(authentication != cancelled && authentication != unknown && cancelled != unknown);
  QVERIFY(authentication.contains(QStringLiteral("登录")));
  QVERIFY(unknown.contains(QStringLiteral("不要直接重发")));
  QVERIFY(vdbErrorText({}).isEmpty());
  QVERIFY(!vdbEnvironmentName(QUrl("http://127.0.0.1:19877/vdb/sim")).isEmpty());
}

// 已取消的行内已经写明，不再弹通知（设计 §5.7）。
void TestVdbPanel::resultNoticeStaysSilentWhenEverythingWasCancelled() {
  QCOMPARE(vdbResultNotice({}).level, 0);
  QVERIFY(vdbResultNotice({}).title.isEmpty() && vdbResultNotice({}).text.isEmpty());
  QCOMPARE(vdbResultNotice({result("r1", VdbDownloadOutcome::Cancelled)}).level, 0);
}

// 有到工程里的：状态栏信息，摘要只数「已导入」和「工程中已存在」，已取消的不计。
void TestVdbPanel::resultNoticeSummarisesWhatReachedTheProject() {
  const auto mixed = vdbResultNotice({result("r1", VdbDownloadOutcome::Imported),
                                      result("r2", VdbDownloadOutcome::Imported),
                                      result("r3", VdbDownloadOutcome::AlreadyInProject),
                                      result("r4", VdbDownloadOutcome::Cancelled)});
  QCOMPARE(mixed.level, 1);
  QVERIFY(!mixed.title.isEmpty());
  QCOMPARE(mixed.text, QStringLiteral("已导入 2 项，工程中已存在 1 项。"));
  QCOMPARE(vdbResultNotice({result("r1", VdbDownloadOutcome::Imported)}).text,
           QStringLiteral("已导入 1 项。"));
  QCOMPARE(vdbResultNotice({result("r1", VdbDownloadOutcome::AlreadyInProject)}).text,
           QStringLiteral("工程中已存在 1 项，没有重复导入。"));
}

// 有失败的：警告，正文逐项写「资源名：原因」；资源名查不到就用资源号；没有原因也要有交代。
void TestVdbPanel::resultNoticeNamesEachFailure() {
  const auto notice = vdbResultNotice(
      {result("r1", VdbDownloadOutcome::Imported), result("r2", VdbDownloadOutcome::Failed, "平台转换失败"),
       result("r3", VdbDownloadOutcome::Failed)},
      [](const QString &id) { return id == QLatin1String("r2") ? QStringLiteral("分层二") : QString(); });
  QCOMPARE(notice.level, 2);
  QVERIFY2(notice.title.contains(QStringLiteral("2 项失败")), qPrintable(notice.title));
  QVERIFY2(notice.text.contains(QStringLiteral("已导入 1 项。")), qPrintable(notice.text));
  QVERIFY2(notice.text.contains(QStringLiteral("分层二：平台转换失败")), qPrintable(notice.text));
  QVERIFY2(notice.text.contains(QStringLiteral("r3：")), qPrintable(notice.text));
  QVERIFY2(!notice.text.contains(QStringLiteral("r1：")), qPrintable(notice.text)); // 成功的不逐项列
  QCOMPARE(vdbResultNotice({result("r1", VdbDownloadOutcome::Failed, "原因")}).title,
           QStringLiteral("VDB 下载完成：1 项失败"));
}

void TestVdbPanel::resourceNameLooksUpTheLoadedRows() {
  VdbDownloadPage page;
  QCOMPARE(page.resourceName("r1"), QString());
  page.setResources({resource("r1", "VDB_1", "井 A", "well")}, 1);
  QCOMPARE(page.resourceName("r1"), QStringLiteral("r1 resource"));
  QCOMPARE(page.resourceName("missing"), QString());
}

void TestVdbPanel::connectionDialogOnlyRequests() {
  VdbConnectionSettings settings;
  settings.software = "paleo-vdb-fixture";
  settings.softwareVersion = "1.0.0";
  settings.baseUrl = "http://127.0.0.1:19877/vdb/sim";
  settings.developmentHttp = true;
  VdbConnectionDialog dialog(settings);
  auto *software = dialog.findChild<QLineEdit *>("vdbSoftware");
  QVERIFY(software);
  software->setText("changed-software");
  QSignalSpy applied(&dialog, &VdbConnectionDialog::applyRequested);
  auto *verify = dialog.findChild<QPushButton *>("vdbVerifyButton");
  auto *save = dialog.findChild<QPushButton *>("vdbSaveButton");
  QVERIFY(verify && save);
  verify->click();
  QCOMPARE(applied.count(), 1);
  QCOMPARE(applied.last().at(0).toBool(), false);
  save->click();
  QCOMPARE(applied.count(), 2);
  QCOMPARE(applied.last().at(0).toBool(), true);
  QCOMPARE(dialog.settings().software, QStringLiteral("changed-software"));
}

void TestVdbPanel::connectionDialogPresetTransitionsDoNotLeakTestOrLocalFields() {
  // 场景 1：生产(0) -> 本地模拟器(2) -> 测试平台(3)，不应残留 fixture 软件代码/版本/端口。
  VdbConnectionSettings prod;
  prod.software = QStringLiteral("paleo-prod");
  prod.softwareVersion = QStringLiteral("3.2.0");
  prod.baseUrl = QStringLiteral("https://vdb.example.com");
  prod.helperPort = 9876;
  {
    VdbConnectionDialog dialog(prod);
    auto *env = dialog.findChild<QComboBox *>(QStringLiteral("vdbEnvironment"));
    QVERIFY(env);
    QCOMPARE(env->currentIndex(), 0);
    env->setCurrentIndex(2);
    QCOMPARE(dialog.settings().software, QStringLiteral("paleo-vdb-fixture"));
    env->setCurrentIndex(3);
    QCOMPARE(dialog.settings().software, QStringLiteral("paleo-prod"));
    QCOMPARE(dialog.settings().softwareVersion, QStringLiteral("3.2.0"));
    QCOMPARE(dialog.settings().helperPort, 9876);
    QVERIFY(dialog.settings().baseUrl.startsWith(QStringLiteral("http://")));
    env->setCurrentIndex(0);
    QCOMPARE(dialog.settings().baseUrl, QStringLiteral("https://vdb.example.com"));
  }

  // 场景 2：以测试态(3)打开再切回生产(0)，不应把测试 HTTP 地址填回生产配置。
  VdbConnectionSettings testCfg;
  testCfg.software = QStringLiteral("paleo-test");
  testCfg.softwareVersion = QStringLiteral("3.2.0");
  testCfg.baseUrl = QStringLiteral("http://10.39.255.82:9065");
  testCfg.developmentHttp = true;
  testCfg.allowTestHttp = true;
  testCfg.helperPort = 9876;
  {
    VdbConnectionDialog dialog(testCfg);
    auto *env = dialog.findChild<QComboBox *>(QStringLiteral("vdbEnvironment"));
    QVERIFY(env);
    QCOMPARE(env->currentIndex(), 3);
    env->setCurrentIndex(0);
    QVERIFY(dialog.settings().baseUrl.isEmpty());
    QCOMPARE(dialog.settings().software, QStringLiteral("paleo-test"));
    QCOMPARE(dialog.settings().helperPort, 9876);
  }
}

void TestVdbPanel::busyDialogBlocksClose() {
  VdbConnectionDialog dialog(VdbConnectionSettings{});
  dialog.show();
  dialog.setBusy(true);
  auto *verify = dialog.findChild<QPushButton *>("vdbVerifyButton");
  auto *save = dialog.findChild<QPushButton *>("vdbSaveButton");
  QVERIFY(verify && save);
  QVERIFY(!verify->isEnabled());
  QVERIFY(!save->isEnabled());
  QVERIFY(QMetaObject::invokeMethod(&dialog, "reject"));
  QVERIFY(dialog.isVisible());
  dialog.close();
  QVERIFY(dialog.isVisible());
  dialog.setBusy(false);
}

void TestVdbPanel::synchronousValidationFailureDoesNotLeaveDialogBusy() {
  RejectingWorkflow workflow;
  openVdbConnectionDialog(&workflow, nullptr);
  VdbConnectionDialog *dialog = nullptr;
  for (QWidget *widget : QApplication::topLevelWidgets()) {
    if (auto *candidate = qobject_cast<VdbConnectionDialog *>(widget)) dialog = candidate;
  }
  QVERIFY(dialog);
  auto *verify = dialog->findChild<QPushButton *>("vdbVerifyButton");
  QVERIFY(verify);
  verify->click();
  QVERIFY(verify->isEnabled());
  QVERIFY(!labelText(dialog, "vdbDialogError").isEmpty());
  dialog->close();
  QCoreApplication::processEvents();
}

PALEO_QTEST_MAIN( TestVdbPanel )
#include "tst_vdbpanel.moc"

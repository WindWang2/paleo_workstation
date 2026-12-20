// 层：测试壳
// tst_vdbuploadwiring — 上传页、传输记录页 ⇄ 编排接线的离线契约（PR-D Task 4c）。
// 传输通道的作业攥在测试手里，想什么时候应答就什么时候应答，所以在途的那一段看得见：忙碌、记录页上的
// “取消”、清单位置上的阶段都对着它断言。交互通道（读目录）照基类同步跑。
#include "../support/paleo_qtest_batch.h"
#include <QApplication>
#include <QComboBox>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSignalSpy>
#include <QTabBar>
#include <QTableWidget>
#include <QTest>
#include <QTreeWidget>

#include "../src/services/vdbgateway.h"
#include "../src/ui/vdb/vdbexchangepanel.h"
#include "../src/ui/vdb/vdbpanelwiring.h"
#include "../src/ui/vdb/vdbpreviewdialog.h"
#include "../src/ui/vdb/vdbprojectpicker.h"
#include "../src/ui/vdb/vdbreceiverdialog.h"
#include "../src/ui/vdb/vdbtransferspage.h"
#include "../src/ui/vdb/vdbuploadeditdialog.h"
#include "../src/ui/vdb/vdbuploadpage.h"
#include "../vdbexchangeworkflow_testfixture.h"

#include <memory>

Q_DECLARE_METATYPE(QVector<paleo::vdb::VdbUploadResult>)

using namespace paleo::vdb;

namespace {

// 假平台：上传收下、提交带回日志号、状态一律成功；校验和提交各自可以按测试的意思报错。
class HeldUploadWorkflow final : public FakeWorkflow {
public:
  using FakeWorkflow::FakeWorkflow;
  struct Held {
    VdbEngine::Job job;
    VdbEngine::Done done;
  };
  QVector<Held> held; // 传输通道上等测试应答的作业
  int uploadCalls = 0, validateCalls = 0, submitCalls = 0;
  QVector<VdbUploadItem> submitted; // 每一次提交的条目，按提交次序
  VdbError validateError, submitError;
  QString submittedSoftware;      // 每一次提交带的目标软件
  QStringList submittedReceivers; // 每一次提交带的接收人
  // 应答最早的那个挂起作业：跑作业体（走下面的假平台落点），再把结果交回去。
  void answerFront() {
    const Held item = held.takeFirst();
    VdbJobContext context{[this] { return activeTask && activeTask->cancelRequested(); },
                          [](const QString &, qint64, qint64) {}};
    const VdbError error = item.job(heldGateway, context);
    if (item.done) item.done(error);
  }

protected:
  qint64 postJob(VdbLane lane, const VdbEngine::Job &job, const VdbEngine::Done &done) override {
    if (lane != VdbLane::Transfer) return FakeWorkflow::postJob(lane, job, done);
    held.append({job, done});
    return ++nextHeldId;
  }
  VdbError uploadFile(VdbGateway &, const QString &path, const QString &, QString *fileId) override {
    ++uploadCalls;
    QFile file(path);
    const bool ok = file.open(QIODevice::ReadOnly) && !file.readAll().isEmpty();
    if (!ok) return {VdbErrorKind::LocalFile, "staging file missing"};
    *fileId = QStringLiteral("file:") + QString::number(uploadCalls);
    return {};
  }
  VdbError validateSubmission(VdbGateway &, const QVector<VdbUploadItem> &, const QStringList &,
                              const QString &) override {
    ++validateCalls;
    return validateError.has() ? validateError : VdbError{};
  }
  VdbError submitUpload(VdbGateway &, const QVector<VdbUploadItem> &items, const QStringList &recipients,
                        const QString &software, QStringList *logIds) override {
    ++submitCalls;
    submitted += items;
    submittedReceivers = recipients;
    submittedSoftware = software;
    if (submitError.has()) return submitError;
    for (const VdbUploadItem &item : items) *logIds << QStringLiteral("log:") + item.resourceId;
    return {};
  }
  // 上传方向的目录：五类数据集都授权给了井。
  VdbError catalogDatasets(VdbGateway &gw, bool upload, const QString &packageId,
                           QVector<VdbDataset> *out) override {
    if (!upload) return FakeWorkflow::catalogDatasets(gw, upload, packageId, out);
    out->clear();
    for (const char *code : {"VDB_1", "VDB_3", "VDB_4", "VDB_16", "VDB_5"}) {
      VdbDataset dataset;
      dataset.typeCode = QLatin1String(code);
      dataset.typeId = QStringLiteral("upload-") + QLatin1String(code);
      dataset.bot = QStringLiteral("well");
      out->append(dataset);
    }
    return {};
  }
  VdbError catalogIdentity(VdbGateway &, const VdbConnectionSettings &, VdbCatalogSnapshot *snapshot) override {
    snapshot->loginName = "sim-user";
    return {};
  }

private:
  VdbGateway heldGateway; // 假平台落点（基类的同名成员是私有的，这里自备一个）
  qint64 nextHeldId = 2000000;
};

struct UploadHarness {
  ImportProject project;
  PaleoTaskService tasks;
  VdbEngine engine;
  VdbTransferStore store;
  ProjectDataFacade facade;
  FolderImportWorkflow importer;
  HeldUploadWorkflow workflow;
  UploadHarness() : importer(&project.service, &tasks), workflow(&engine, &importer, &tasks, &store) {
    facade.setCatalog(project.service.catalog(), project.directory.path());
    workflow.setProject(&facade, project.service.catalog());
    store.open(project.service.catalog());
  }
};

struct Host {
  QVector<QVector<VdbUploadResult>> uploaded;
  VdbPanelHost callbacks() {
    VdbPanelHost host;
    host.uploaded = [this](const QVector<VdbUploadResult> &results) { uploaded.append(results); };
    return host;
  }
};

template <typename T> T *widget(QWidget *root, const char *name) { return root->findChild<T *>(QLatin1String(name)); }

QString connectionText(QWidget *panel) {
  auto *label = widget<QLabel>(panel, "vdbConnectionStatus");
  return label ? label->text() : QString();
}

QVector<VdbTransferRecord> uploadRecords(const UploadHarness &h) {
  QVector<VdbTransferRecord> out;
  for (const VdbTransferRecord &record : h.store.records())
    if (record.direction == VdbDirection::Upload) out.append(record);
  return out;
}

// 下载并导入井 A1（五类齐全，测井是一份 LAS），再给它经纬度——之后五类都能上传。
void importA1(UploadHarness &h) {
  const QStringList codes = {"VDB_1", "VDB_3", "VDB_4", "VDB_16", "VDB_5"};
  const QStringList ids = {"r1", "r3", "r4", "r16", "r5"};
  VdbDownloadRequest request;
  for (int i = 0; i < codes.size(); ++i) {
    request.resources.append(resource(ids.at(i), codes.at(i)));
    h.workflow.records.insert(ids.at(i), wire(codes.at(i), "A1"));
  }
  h.workflow.logResources.insert("r5");
  QSignalSpy finished(&h.workflow, &VdbExchangeWorkflow::downloadFinished);
  h.workflow.downloadAndImport(request);
  QTRY_COMPARE(h.workflow.held.size(), 1);
  h.workflow.answerFront();
  QVERIFY(finished.wait(30000));
  QCOMPARE(qvariant_cast<QVector<VdbDownloadResult>>(finished.first().at(1)).size(), 5);
  QString wellId;
  for (const ProjectWell &well : h.facade.wells())
    if (well.name == QLatin1String("A1")) wellId = well.id;
  DataCatalog *catalog = h.project.service.catalog();
  CatalogEntity entity = catalog->entityById(wellId);
  entity.coordinateStatus = QStringLiteral("ok");
  entity.extra.insert(QStringLiteral("projectLon"), 120.5);
  entity.extra.insert(QStringLiteral("projectLat"), 30.25);
  QVERIFY(catalog->updateEntity(entity));
  h.workflow.setProject(&h.facade, catalog, true, QStringLiteral("EPSG:32650"));
}

// 显示面板、等目录到、切到上传页。
void openUploadPage(VdbExchangePanel &panel) {
  panel.show();
  QTRY_VERIFY(connectionText(&panel).contains(QStringLiteral("已连接")));
  widget<QTabBar>(&panel, "vdbTabs")->setCurrentIndex(1);
}

// 把面板收到指定大小。分两步：跨过并排/上下排的界线时当前页自己的最小宽度才变小，第二次才收得到。
void squeeze(VdbExchangePanel &panel, int width, int height) {
  for (int step = 0; step < 2; ++step) {
    panel.resize(width, height);
    QTest::qWait(100);
  }
}

// 等面板静下来：最小尺寸连续四次轮询都不变。切页签那一下按的是页面当时的内容——页面自己还在变（一趟结束
// 前后的几次状态推送晚到）时，切过去之后最小尺寸跟着变，不是切页的问题，所以先等它落完。
void settle(VdbExchangePanel &panel) {
  QSize last = panel.minimumSizeHint();
  for (int idle = 0; idle < 4;) {
    QTest::qWait(50);
    const QSize now = panel.minimumSizeHint();
    idle = now == last ? idle + 1 : 0;
    last = now;
  }
}

// 面板、上传页和它几块各自的最小尺寸：断言失败时带在消息里，看是哪一块的尺寸还没跟上。
QString uploadPageSizes(VdbExchangePanel &panel) {
  QStringList parts;
  const auto add = [&parts](const QString &name, const QWidget *w) {
    if (!w) return;
    parts << QStringLiteral("%1 %2x%3（宽 %4）").arg(name).arg(w->minimumSizeHint().width()).arg(
        w->minimumSizeHint().height()).arg(w->width());
  };
  add(QStringLiteral("面板"), &panel);
  for (const char *name : {"vdbPages", "vdbUploadPage", "vdbUploadHeader", "vdbUploadDatasetColumn", "vdbUploadList",
                           "vdbUploadContent", "vdbUploadEmptyState", "vdbUploadSummary"})
    add(QString::fromLatin1(name), widget<QWidget>(&panel, name));
  return parts.join(QStringLiteral("；"));
}

QVector<VdbProjectPicker *> pickers() {
  QVector<VdbProjectPicker *> out;
  for (QWidget *w : QApplication::topLevelWidgets())
    if (auto *picker = qobject_cast<VdbProjectPicker *>(w)) out.append(picker);
  return out;
}

// 点“从项目添加”，在工程选择里勾上井 A1 的第几类数据（children 的下标），点“添加”。
void pick(VdbExchangePanel &panel, std::initializer_list<int> datasets) {
  auto *table = widget<QTableWidget>(panel.uploadPage(), "vdbUploadTable");
  while (table->rowCount() > 0) {
    auto *delBtn = qobject_cast<QPushButton *>(table->cellWidget(0, 11));
    QVERIFY(delBtn);
    delBtn->click();
  }
  const int before = pickers().size();
  widget<QPushButton>(panel.uploadPage(), "vdbAddButton")->click();
  QTRY_COMPARE(pickers().size(), before + 1);
  VdbProjectPicker *picker = pickers().last();
  auto *tree = widget<QTreeWidget>(picker, "vdbPickerTree");
  QVERIFY(tree && tree->topLevelItemCount() == 1);
  for (int index : datasets) tree->topLevelItem(0)->child(index)->setCheckState(0, Qt::Checked);
  widget<QPushButton>(picker, "vdbPickerAccept")->click();
  QTRY_COMPARE(panel.uploadPage()->items().size(), int(datasets.size()));
  QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete); // 关掉的对话框当场收走
}

// 选中的那一条的层底 MD 补上，提交前的确认一律答“是”。
void makeSubmittable(VdbExchangePanel &panel) {
  auto *page = panel.uploadPage();
  auto *table = widget<QTableWidget>(page, "vdbUploadTable");
  for (int row = 0; row < page->items().size(); ++row) {
    if (page->items().at(row).dataset != QLatin1String("VDB_3")) continue;
    auto *editBtn = qobject_cast<QPushButton *>(table->cellWidget(row, 10));
    QVERIFY(editBtn);
    editBtn->click();
    VdbUploadEditDialog *dlg = nullptr;
    QTRY_VERIFY([&] {
      for (QWidget *w : QApplication::topLevelWidgets())
        if (auto *cand = qobject_cast<VdbUploadEditDialog *>(w)) { dlg = cand; return true; }
      return false;
    }());
    widget<QLineEdit>(dlg, "vdbEditBottomMd")->setText(QStringLiteral("150"));
    dlg->accept();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
  }
  table->clearSelection();
  page->setConfirm([](const QString &, const QString &) { return true; });
}

bool addEnabled(VdbExchangePanel &panel) {
  return widget<QPushButton>(panel.uploadPage(), "vdbAddButton")->isEnabled();
}

// 点“提交”。发出去就忙碌，“从项目添加”立刻禁用；返回 false = 没忙碌起来。
bool submitFromPage(VdbExchangePanel &panel) {
  widget<QPushButton>(panel.uploadPage(), "vdbSubmitButton")->click();
  return !addEnabled(panel);
}

// 把这一趟剩下的阶段都应答完。提交阶段回来之后编排还会再发一个只轮询的作业，同样攥在 held 里：
// 每应答一个就让编排回到工程线程上走一步，直到它不再发新作业。
void finishRun(HeldUploadWorkflow &workflow) {
  for (int round = 0; round < 20 && !workflow.held.isEmpty(); ++round) {
    workflow.answerFront();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::MetaCall);
    QCoreApplication::processEvents();
  }
  QVERIFY2(workflow.held.isEmpty(), "the workflow kept posting jobs");
}

int rowButtonCount(QTableWidget *table, const QString &text) {
  int count = 0;
  for (int row = 0; row < table->rowCount(); ++row) {
    QWidget *cell = table->cellWidget(row, table->columnCount() - 1);
    for (QPushButton *button : cell ? cell->findChildren<QPushButton *>() : QList<QPushButton *>())
      if (button->text() == text) ++count;
  }
  return count;
}

// 点记录页里带这个文字的按钮的那一行（文字在“数据名称”列里找）。
bool clickRecordButton(VdbExchangePanel &panel, const QString &resourceName, const QString &text) {
  auto *table = widget<QTableWidget>(panel.recordsPage(), "vdbTransferTable");
  for (int row = 0; row < table->rowCount(); ++row) {
    if (table->item(row, 2)->text() != resourceName) continue;
    QWidget *cell = table->cellWidget(row, table->columnCount() - 1);
    for (QPushButton *button : cell ? cell->findChildren<QPushButton *>() : QList<QPushButton *>())
      if (button->text() == text) {
        button->click();
        return true;
      }
  }
  return false;
}

} // namespace

class TestVdbUploadWiring : public QObject {
  Q_OBJECT
private slots:
  void initTestCase() { qRegisterMetaType<QVector<paleo::vdb::VdbUploadResult>>(); }
  void pickFillsTheListWithPrefilledValues();
  void uploadRunsOneJobAndSettlesBusy();
  void recordsFollowTheStore();
  void retryCancelAndReviewCallTheWorkflow();
  void previewReachesTheWorkflow();
  void receiversDialogHandsTheSelectionBack();
  void destroyedPartnersStopCallbacks();
  void closingTheProjectClosesThePicker();
  void hiddenWidePageDoesNotBlockNarrowing();
  void hiddenTallPageDoesNotHoldTheHeight();
  void showingAHiddenPageDoesNotFlashWide();
  void switchingBackToTheUploadTabKeepsTheNarrowSize();
  void emptyStateIsNotClippedAfterNarrowing();
};

// 点“从项目添加”：接线层问编排要名单、开工程选择；勾完之后经 prepareUpload 进清单，带着预填值。
void TestVdbUploadWiring::pickFillsTheListWithPrefilledValues() {
  UploadHarness h;
  importA1(h);
  if (QTest::currentTestFailed()) return; // 上面的辅助函数里断言失败了：后面的控件状态没有意义
  Host host;
  VdbExchangePanel panel;
  connectVdbPanel(&panel, &h.workflow, host.callbacks());
  openUploadPage(panel);
  if (QTest::currentTestFailed()) return; // 上面的辅助函数里断言失败了：后面的控件状态没有意义
  // 页头的可直发软件来自目录
  auto *software = widget<QComboBox>(panel.uploadPage(), "vdbReceiverSoftware");
  QCOMPARE(software->count(), 2);
  QCOMPARE(software->itemText(1), QStringLiteral("目标软件"));
  // 打开上传页时才去读工程里能传的：左栏分类树按数据域分组（井筒信息 4 类 + 测井数据 1 类）。
  auto *datasets = widget<QTreeWidget>(panel.uploadPage(), "vdbUploadDatasets");
  QCOMPARE(datasets->topLevelItemCount(), 2);
  QCOMPARE(datasets->topLevelItem(0)->childCount(), 4);
  QCOMPARE(datasets->topLevelItem(1)->childCount(), 1);
  QVERIFY(datasets->topLevelItem(0)->flags() & Qt::ItemIsEnabled);
  pick(panel, {0, 1, 2, 3, 4});
  if (QTest::currentTestFailed()) return; // 上面的辅助函数里断言失败了：后面的控件状态没有意义
  const auto items = panel.uploadPage()->items();
  QCOMPARE(items.size(), 5);
  for (const auto &item : items) QCOMPARE(item.wellboreName, QString("A1")); // 分层没有井筒名：预填井名
  int strat = -1;
  for (int i = 0; i < items.size(); ++i)
    if (items.at(i).dataset == QLatin1String("VDB_3")) strat = i;
  QVERIFY(strat >= 0);
  QVERIFY(!items.at(strat).hasBottomMd);
  QCOMPARE(items.at(strat).unfilledLayers, QStringList({QStringLiteral("S1")}));
  QCOMPARE(items.at(strat).strataLevel, QString("组"));
  QVERIFY(widget<QLabel>(panel.uploadPage(), "vdbUploadBlocker")->text().contains(QStringLiteral("缺层底 MD")));
  QVERIFY(!widget<QPushButton>(panel.uploadPage(), "vdbSubmitButton")->isEnabled());
}

// 提交：一个传输作业。在途时页面忙碌，记录页上这几行给“取消”；结束后解除忙碌、清单清空、宿主收到结果。
void TestVdbUploadWiring::uploadRunsOneJobAndSettlesBusy() {
  UploadHarness h;
  importA1(h);
  if (QTest::currentTestFailed()) return; // 上面的辅助函数里断言失败了：后面的控件状态没有意义
  Host host;
  VdbExchangePanel panel;
  connectVdbPanel(&panel, &h.workflow, host.callbacks());
  openUploadPage(panel);
  if (QTest::currentTestFailed()) return; // 上面的辅助函数里断言失败了：后面的控件状态没有意义
  pick(panel, {0, 1, 2, 3, 4});
  if (QTest::currentTestFailed()) return; // 上面的辅助函数里断言失败了：后面的控件状态没有意义
  makeSubmittable(panel);
  auto *page = panel.uploadPage();
  widget<QPushButton>(page, "vdbSubmitButton")->click();
  QCOMPARE(h.workflow.held.size(), 1);
  QVERIFY(!widget<QPushButton>(page, "vdbAddButton")->isEnabled());
  QVERIFY(widget<QPushButton>(page, "vdbSubmitButton")->toolTip().contains(QStringLiteral("正在传输")));
  // 记录已经登记，并且属于那个在途的作业
  const auto records = uploadRecords(h);
  QCOMPARE(records.size(), 5);
  for (const auto &record : records) QVERIFY(h.workflow.jobOfTransfer(record.id) > 0);
  auto *transfers = widget<QTableWidget>(panel.recordsPage(), "vdbTransferTable");
  QCOMPARE(rowButtonCount(transfers, QStringLiteral("取消")), 5);
  finishRun(h.workflow);
  QTRY_VERIFY(addEnabled(panel));
  QCOMPARE(host.uploaded.size(), 1);
  QCOMPARE(host.uploaded.first().size(), 5);
  for (const auto &result : host.uploaded.first()) QCOMPARE(result.outcome, VdbUploadOutcome::Succeeded);
  QCOMPARE(h.workflow.uploadCalls, 5);
  QCOMPARE(h.workflow.submitCalls, 1);
  auto *upTable = widget<QTableWidget>(page, "vdbUploadTable");
  QCOMPARE(upTable->rowCount(), 5);
  QCOMPARE(upTable->item(0, 9)->text(), QStringLiteral("上传成功"));
  QVERIFY(widget<QLabel>(page, "vdbUploadSummary")->text().contains(QStringLiteral("成功 5")));
  widget<QPushButton>(page, "vdbUploadRemoveSucceeded")->click();
  QVERIFY(page->items().isEmpty());
  QCOMPARE(rowButtonCount(transfers, QStringLiteral("取消")), 0);
  for (const auto &record : uploadRecords(h)) QCOMPARE(h.workflow.jobOfTransfer(record.id), qint64(0));
}

// 记录页跟着存储走：当前工程的下载、上传记录都在，可按方向筛；页签上是记录数；没有工程就不展示。
void TestVdbUploadWiring::recordsFollowTheStore() {
  UploadHarness h;
  importA1(h);
  if (QTest::currentTestFailed()) return; // 上面的辅助函数里断言失败了：后面的控件状态没有意义
  Host host;
  VdbExchangePanel panel;
  connectVdbPanel(&panel, &h.workflow, host.callbacks());
  openUploadPage(panel);
  if (QTest::currentTestFailed()) return; // 上面的辅助函数里断言失败了：后面的控件状态没有意义
  pick(panel, {0});
  if (QTest::currentTestFailed()) return; // 上面的辅助函数里断言失败了：后面的控件状态没有意义
  makeSubmittable(panel);
  widget<QPushButton>(panel.uploadPage(), "vdbSubmitButton")->click();
  QCOMPARE(h.workflow.held.size(), 1);
  finishRun(h.workflow);
  QTRY_VERIFY(addEnabled(panel));
  auto *transfers = widget<QTableWidget>(panel.recordsPage(), "vdbTransferTable");
  auto *direction = widget<QComboBox>(panel.recordsPage(), "vdbRecordsDirection");
  QCOMPARE(transfers->rowCount(), 6); // 导入井的五条下载 + 一条上传
  QCOMPARE(widget<QTabBar>(&panel, "vdbTabs")->tabText(2), QStringLiteral("传输记录 (6)"));
  direction->setCurrentIndex(direction->findText(QStringLiteral("上传")));
  QCOMPARE(transfers->rowCount(), 1);
  QCOMPARE(transfers->item(0, 1)->text(), QStringLiteral("上传"));
  QCOMPARE(transfers->item(0, 5)->text(), QStringLiteral("上传成功"));
  direction->setCurrentIndex(direction->findText(QStringLiteral("下载")));
  QCOMPARE(transfers->rowCount(), 5);
  for (int row = 0; row < transfers->rowCount(); ++row) QCOMPARE(transfers->item(row, 5)->text(), QStringLiteral("已导入"));

  // 没有工程：记录不属于任何工程，不展示。
  h.workflow.setProject(nullptr, nullptr);
  emit h.workflow.projectChanged();
  QTRY_COMPARE(transfers->rowCount(), 0);
  QCOMPARE(widget<QTabBar>(&panel, "vdbTabs")->tabText(2), QStringLiteral("传输记录"));
}

// 记录页上的动作都真的到了编排：重试接着记录的阶段走（已上传的文件不重传）；取消落到带着这条记录的
// 作业上；两个核对按钮各自走 resolveNeedsReview。
void TestVdbUploadWiring::retryCancelAndReviewCallTheWorkflow() {
  UploadHarness h;
  importA1(h);
  if (QTest::currentTestFailed()) return; // 上面的辅助函数里断言失败了：后面的控件状态没有意义
  Host host;
  VdbExchangePanel panel;
  connectVdbPanel(&panel, &h.workflow, host.callbacks());
  openUploadPage(panel);
  if (QTest::currentTestFailed()) return; // 上面的辅助函数里断言失败了：后面的控件状态没有意义
  auto *transfers = widget<QTableWidget>(panel.recordsPage(), "vdbTransferTable");

  // 校验没过：记录失败，行上给“重试”；重试直接提交，文件没有重传。
  h.workflow.validateError = {VdbErrorKind::InvalidInput, "bad metadata"};
  pick(panel, {0});
  if (QTest::currentTestFailed()) return; // 上面的辅助函数里断言失败了：后面的控件状态没有意义
  makeSubmittable(panel);
  QVERIFY(submitFromPage(panel));
  QCOMPARE(h.workflow.held.size(), 1);
  finishRun(h.workflow);
  QTRY_VERIFY(addEnabled(panel));
  QCOMPARE(host.uploaded.last().first().outcome, VdbUploadOutcome::Failed);
  QCOMPARE(h.workflow.uploadCalls, 1);
  QCOMPARE(rowButtonCount(transfers, QStringLiteral("重试")), 1);
  h.workflow.validateError = {};
  const QString headName = uploadRecords(h).last().resourceName;
  QVERIFY(clickRecordButton(panel, headName, QStringLiteral("重试")));
  QCOMPARE(h.workflow.held.size(), 1);
  finishRun(h.workflow);
  QTRY_VERIFY(addEnabled(panel));
  QCOMPARE(h.workflow.uploadCalls, 1);
  QCOMPARE(h.workflow.submitCalls, 1);
  QCOMPARE(uploadRecords(h).first().stage, VdbTransferStage::UploadSucceeded);

  // 在途时点“取消”：落到带着这条记录的那个作业上。
  pick(panel, {2});
  if (QTest::currentTestFailed()) return; // 上面的辅助函数里断言失败了：后面的控件状态没有意义
  makeSubmittable(panel);
  QVERIFY(submitFromPage(panel));
  QCOMPARE(h.workflow.held.size(), 1);
  const QString devName = uploadRecords(h).last().resourceName;
  QVERIFY(clickRecordButton(panel, devName, QStringLiteral("取消")));
  QVERIFY(h.workflow.activeTask);
  QVERIFY(h.workflow.activeTask->cancelRequested());
  finishRun(h.workflow);
  QTRY_VERIFY(addEnabled(panel));

  // 提交的应答丢了：结果待核对，行上给两个核对按钮。确认平台已收到：当场记成功，不起作业。
  panel.recordsPage()->setConfirm([](const QString &, const QString &) { return true; });
  h.workflow.submitError = {VdbErrorKind::SubmissionUnknown, "reply lost"};
  pick(panel, {3});
  if (QTest::currentTestFailed()) return; // 上面的辅助函数里断言失败了：后面的控件状态没有意义
  makeSubmittable(panel);
  QVERIFY(submitFromPage(panel));
  QCOMPARE(h.workflow.held.size(), 1);
  finishRun(h.workflow);
  QTRY_VERIFY(addEnabled(panel));
  const QString reviewId = uploadRecords(h).last().id;
  QCOMPARE(h.store.find(reviewId)->stage, VdbTransferStage::NeedsReview);
  QCOMPARE(rowButtonCount(transfers, QStringLiteral("确认平台已收到，标记完成")), 1);
  const QString tdName = uploadRecords(h).last().resourceName;
  QVERIFY(clickRecordButton(panel, tdName, QStringLiteral("确认平台已收到，标记完成")));
  QCOMPARE(h.workflow.held.size(), 0);
  QCOMPARE(h.store.find(reviewId)->stage, VdbTransferStage::UploadSucceeded);
  QCOMPARE(rowButtonCount(transfers, QStringLiteral("确认平台已收到，标记完成")), 0);

  // 确认平台未收到：沿用资源号和文件号重新提交，是一个作业。
  pick(panel, {4});
  if (QTest::currentTestFailed()) return; // 上面的辅助函数里断言失败了：后面的控件状态没有意义
  makeSubmittable(panel);
  QVERIFY(submitFromPage(panel));
  QCOMPARE(h.workflow.held.size(), 1);
  finishRun(h.workflow);
  QTRY_VERIFY(addEnabled(panel));
  const QString resendId = uploadRecords(h).last().id;
  const QString logName = uploadRecords(h).last().resourceName;
  QCOMPARE(h.store.find(resendId)->stage, VdbTransferStage::NeedsReview);
  h.workflow.submitError = {};
  const int uploadsBefore = h.workflow.uploadCalls;
  QVERIFY(clickRecordButton(panel, logName, QStringLiteral("确认平台未收到，重新提交")));
  QCOMPARE(h.workflow.held.size(), 1);
  finishRun(h.workflow);
  QTRY_VERIFY(addEnabled(panel));
  QCOMPARE(h.workflow.uploadCalls, uploadsBefore); // 文件号沿用，没有重传
  QCOMPARE(h.store.find(resendId)->stage, VdbTransferStage::UploadSucceeded);

  // 确认框里点了取消：什么都不发生。
  panel.recordsPage()->setConfirm([](const QString &, const QString &) { return false; });
  h.workflow.submitError = {VdbErrorKind::SubmissionUnknown, "reply lost"};
  pick(panel, {0});
  if (QTest::currentTestFailed()) return; // 上面的辅助函数里断言失败了：后面的控件状态没有意义
  makeSubmittable(panel);
  QVERIFY(submitFromPage(panel));
  QCOMPARE(h.workflow.held.size(), 1);
  finishRun(h.workflow);
  QTRY_VERIFY(addEnabled(panel));
  const QString keptId = uploadRecords(h).last().id;
  const QString keptName = uploadRecords(h).last().resourceName;
  QVERIFY(clickRecordButton(panel, keptName, QStringLiteral("确认平台已收到，标记完成")));
  QCOMPARE(h.workflow.held.size(), 0);
  QCOMPARE(h.store.find(keptId)->stage, VdbTransferStage::NeedsReview);
}

// 预览：接线层拿清单里选中的那一条问编排要文件文本，开只读的预览框；不上传、不登记记录。
void TestVdbUploadWiring::previewReachesTheWorkflow() {
  UploadHarness h;
  importA1(h);
  if (QTest::currentTestFailed()) return; // 上面的辅助函数里断言失败了：后面的控件状态没有意义
  Host host;
  VdbExchangePanel panel;
  connectVdbPanel(&panel, &h.workflow, host.callbacks());
  openUploadPage(panel);
  if (QTest::currentTestFailed()) return; // 上面的辅助函数里断言失败了：后面的控件状态没有意义
  pick(panel, {0});
  if (QTest::currentTestFailed()) return; // 上面的辅助函数里断言失败了：后面的控件状态没有意义
  widget<QTableWidget>(panel.uploadPage(), "vdbUploadTable")->selectRow(0);
  widget<QPushButton>(panel.uploadPage(), "vdbUploadPreview")->click();
  VdbPreviewDialog *dialog = nullptr;
  for (QWidget *w : QApplication::topLevelWidgets())
    if (auto *candidate = qobject_cast<VdbPreviewDialog *>(w)) dialog = candidate;
  QVERIFY(dialog);
  auto *text = widget<QPlainTextEdit>(dialog, "vdbPreviewContent");
  QVERIFY(text->isReadOnly());
  QVERIFY2(text->toPlainText().contains(QStringLiteral("A1")), qPrintable(text->toPlainText()));
  QCOMPARE(h.workflow.uploadCalls, 0);
  QCOMPARE(uploadRecords(h).size(), 0);
}

// 接收人：页面的“接收人…”经接线层开对话框，选完推回页面；提交时带着目标软件和接收人。
void TestVdbUploadWiring::receiversDialogHandsTheSelectionBack() {
  UploadHarness h;
  importA1(h);
  if (QTest::currentTestFailed()) return; // 上面的辅助函数里断言失败了：后面的控件状态没有意义
  Host host;
  VdbExchangePanel panel;
  connectVdbPanel(&panel, &h.workflow, host.callbacks());
  openUploadPage(panel);
  if (QTest::currentTestFailed()) return; // 上面的辅助函数里断言失败了：后面的控件状态没有意义
  widget<QComboBox>(panel.uploadPage(), "vdbReceiverSoftware")->setCurrentIndex(1);
  widget<QPushButton>(panel.uploadPage(), "vdbReceiversButton")->click();
  VdbReceiverDialog *dialog = nullptr;
  for (QWidget *w : QApplication::topLevelWidgets())
    if (auto *candidate = qobject_cast<VdbReceiverDialog *>(w)) dialog = candidate;
  QVERIFY(dialog);
  auto *tree = widget<QTreeWidget>(dialog, "vdbReceiverTree");
  QVERIFY(tree && tree->topLevelItemCount() == 1);
  QCOMPARE(tree->topLevelItem(0)->childCount(), 2);
  tree->topLevelItem(0)->child(0)->setCheckState(0, Qt::Checked);
  dialog->accept();
  QCOMPARE(widget<QPushButton>(panel.uploadPage(), "vdbReceiversButton")->text(), QStringLiteral("zhang.san"));
  pick(panel, {0});
  if (QTest::currentTestFailed()) return; // 上面的辅助函数里断言失败了：后面的控件状态没有意义
  makeSubmittable(panel);
  widget<QPushButton>(panel.uploadPage(), "vdbSubmitButton")->click();
  QCOMPARE(h.workflow.held.size(), 1);
  finishRun(h.workflow);
  QTRY_VERIFY(addEnabled(panel));
  QCOMPARE(h.workflow.submittedSoftware, QString("rec-1"));
  QCOMPARE(h.workflow.submittedReceivers, QStringList({"zhang.san"}));
}

// 一端销毁之后不再回调另一端：面板先走（上传在途），迟到的结果没有面板可通知；编排先走，面板上的
// 动作没有编排可问。
void TestVdbUploadWiring::destroyedPartnersStopCallbacks() {
  auto first = std::make_unique<UploadHarness>();
  importA1(*first);
  if (QTest::currentTestFailed()) return; // 上面的辅助函数里断言失败了：后面的控件状态没有意义
  Host host;
  {
    VdbExchangePanel panel;
    connectVdbPanel(&panel, &first->workflow, host.callbacks());
    openUploadPage(panel);
  if (QTest::currentTestFailed()) return; // 上面的辅助函数里断言失败了：后面的控件状态没有意义
    pick(panel, {0});
    makeSubmittable(panel);
    widget<QPushButton>(panel.uploadPage(), "vdbSubmitButton")->click();
    QCOMPARE(first->workflow.held.size(), 1);
  } // 面板先销毁：接线对象挂在它下面，一起没了
  finishRun(first->workflow);
  QVERIFY(host.uploaded.isEmpty());
  QTRY_COMPARE(uploadRecords(*first).first().stage, VdbTransferStage::UploadSucceeded);

  auto second = std::make_unique<UploadHarness>();
  importA1(*second);
  if (QTest::currentTestFailed()) return; // 上面的辅助函数里断言失败了：后面的控件状态没有意义
  VdbExchangePanel panel;
  connectVdbPanel(&panel, &second->workflow, host.callbacks());
  openUploadPage(panel);
  if (QTest::currentTestFailed()) return; // 上面的辅助函数里断言失败了：后面的控件状态没有意义
  pick(panel, {0});
  if (QTest::currentTestFailed()) return; // 上面的辅助函数里断言失败了：后面的控件状态没有意义
  second.reset(); // 没有作业在途：编排析构不等超时
  makeSubmittable(panel);
  widget<QPushButton>(panel.uploadPage(), "vdbSubmitButton")->click();
  QTest::qWait(300);
  QCOMPARE(panel.uploadPage()->items().size(), 1); // 没有编排可问：清单原样保留
}

// 工程关了：开着的工程选择是上一个工程的名单，收掉——它挂在面板下，不随面板收起，会一个人留在屏幕上；
// 下一个工程再点“从项目添加”开的要是新名单，不是把旧的挪到前面来。
void TestVdbUploadWiring::closingTheProjectClosesThePicker() {
  UploadHarness h;
  importA1(h);
  if (QTest::currentTestFailed()) return; // 上面的辅助函数里断言失败了：后面的控件状态没有意义
  Host host;
  VdbExchangePanel panel;
  connectVdbPanel(&panel, &h.workflow, host.callbacks());
  openUploadPage(panel);
  if (QTest::currentTestFailed()) return; // 上面的辅助函数里断言失败了：后面的控件状态没有意义
  widget<QPushButton>(panel.uploadPage(), "vdbAddButton")->click();
  QTRY_COMPARE(pickers().size(), 1);
  QPointer<VdbProjectPicker> picker = pickers().first();
  QVERIFY(picker->isVisible());

  h.workflow.setProject(nullptr, nullptr); // 关工程：编排发 projectChanged
  QTRY_VERIFY(pickers().isEmpty());
  QVERIFY(picker.isNull());
  QVERIFY(!widget<QPushButton>(panel.uploadPage(), "vdbAddButton")->isEnabled());
}

// 页面栈只摆当前页，藏着的页留着上一次的宽度和布局。面板宽的时候在「下载」页（三栏并排，最小宽度近千），
// 切到「上传」再把面板收窄：藏着的下载页不能把面板顶在并排的宽度上收不窄——面板的最小尺寸只看当前页。
void TestVdbUploadWiring::hiddenWidePageDoesNotBlockNarrowing() {
  UploadHarness h;
  importA1(h);
  if (QTest::currentTestFailed()) return; // 上面的辅助函数里断言失败了：后面的控件状态没有意义
  Host host;
  VdbExchangePanel panel;
  connectVdbPanel(&panel, &h.workflow, host.callbacks());
  openUploadPage(panel);
  if (QTest::currentTestFailed()) return; // 上面的辅助函数里断言失败了：后面的控件状态没有意义
  auto *tabs = widget<QTabBar>(&panel, "vdbTabs");
  panel.resize(1380, 800);
  tabs->setCurrentIndex(0);
  QTest::qWait(100);
  tabs->setCurrentIndex(1);
  QTest::qWait(100);

  squeeze(panel, 420, 760);
  QCOMPARE(panel.size(), QSize(420, 760));
}

// 上下排的上传页高。窄着的时候它藏在后面、停在「传输记录」页：面板的最小高度也只看当前页。
void TestVdbUploadWiring::hiddenTallPageDoesNotHoldTheHeight() {
  UploadHarness h;
  importA1(h);
  if (QTest::currentTestFailed()) return; // 上面的辅助函数里断言失败了：后面的控件状态没有意义
  Host host;
  VdbExchangePanel panel;
  connectVdbPanel(&panel, &h.workflow, host.callbacks());
  openUploadPage(panel);
  if (QTest::currentTestFailed()) return; // 上面的辅助函数里断言失败了：后面的控件状态没有意义
  auto *tabs = widget<QTabBar>(&panel, "vdbTabs");
  panel.resize(1380, 800);
  QTest::qWait(100);
  squeeze(panel, 420, 760);
  const int tall = panel.minimumSizeHint().height();
  QVERIFY2(tall >= panel.recordsPage()->minimumSizeHint().height() + 300, "上下排的上传页本来就高");

  tabs->setCurrentIndex(2);
  QTest::qWait(100);
  QVERIFY2(panel.minimumSizeHint().height() < tall - 150, "藏着的页面不占最小高度");
}

// 窄着停在「传输记录」页，切回「下载」页：下载页上次的宽度还是宽的，不能先按那个宽度并排摆一次——最小宽度
// 一撑，窗口被放大之后就缩不回去。
void TestVdbUploadWiring::showingAHiddenPageDoesNotFlashWide() {
  UploadHarness h;
  importA1(h);
  if (QTest::currentTestFailed()) return; // 上面的辅助函数里断言失败了：后面的控件状态没有意义
  Host host;
  VdbExchangePanel panel;
  connectVdbPanel(&panel, &h.workflow, host.callbacks());
  openUploadPage(panel);
  if (QTest::currentTestFailed()) return; // 上面的辅助函数里断言失败了：后面的控件状态没有意义
  auto *tabs = widget<QTabBar>(&panel, "vdbTabs");
  panel.resize(1380, 800);
  QTest::qWait(100);
  squeeze(panel, 420, 760);
  tabs->setCurrentIndex(2);
  QTest::qWait(100);

  tabs->setCurrentIndex(0);
  QTest::qWait(200);
  QCOMPARE(panel.size(), QSize(420, 760));
}

// 上传页宽着跑过一趟（清单清空、留一句结果），停到别的页签，面板收窄，再切回来：面板还是这么宽。
// 藏起来之前它已经改回上下排，但页面自己那层布局缓存的还是并排时的最小尺寸（补填表单三项一行），
// 外层在 showEvent 之前就按这份缓存把窗口摆好了。
void TestVdbUploadWiring::switchingBackToTheUploadTabKeepsTheNarrowSize() {
  UploadHarness h;
  importA1(h);
  if (QTest::currentTestFailed()) return; // 上面的辅助函数里断言失败了：后面的控件状态没有意义
  Host host;
  VdbExchangePanel panel;
  connectVdbPanel(&panel, &h.workflow, host.callbacks());
  openUploadPage(panel);
  if (QTest::currentTestFailed()) return; // 上面的辅助函数里断言失败了：后面的控件状态没有意义
  auto *tabs = widget<QTabBar>(&panel, "vdbTabs");
  panel.resize(1380, 800);
  pick(panel, {0, 1, 2, 3, 4});
  if (QTest::currentTestFailed()) return;
  makeSubmittable(panel);
  QVERIFY(submitFromPage(panel));
  finishRun(h.workflow);
  for (int waited = 0; addEnabled(panel) == false && waited < 10000; waited += 50) QTest::qWait(50);
  QVERIFY(addEnabled(panel));
  settle(panel);
  tabs->setCurrentIndex(2);
  QTest::qWait(100);
  squeeze(panel, 340, 760);
  QCOMPARE(panel.size(), QSize(340, 760));

  tabs->setCurrentIndex(1);
  const QSize applied(panel.minimumWidth(), panel.minimumHeight()); // 切过来的那一刻窗口就按它定最小尺寸
  const QString atSwitch = uploadPageSizes(panel);
  QTest::qWait(200);
  QCOMPARE(panel.size(), QSize(340, 760));
  // 得已经是最终的尺寸；不是的话消息里对着看每一块前后的大小。
  QVERIFY2(applied == QSize(panel.minimumWidth(), panel.minimumHeight()),
           qPrintable(QStringLiteral("切过来时 %1\n稳定后 %2").arg(atSwitch, uploadPageSizes(panel))));
}

// 面板宽的时候看过上传页（空清单的说明排成一行），再收窄：说明折成三行，高度要跟着给够，不能裁。
void TestVdbUploadWiring::emptyStateIsNotClippedAfterNarrowing() {
  UploadHarness h;
  importA1(h);
  if (QTest::currentTestFailed()) return; // 上面的辅助函数里断言失败了：后面的控件状态没有意义
  Host host;
  VdbExchangePanel panel;
  connectVdbPanel(&panel, &h.workflow, host.callbacks());
  openUploadPage(panel);
  if (QTest::currentTestFailed()) return; // 上面的辅助函数里断言失败了：后面的控件状态没有意义
  panel.resize(1380, 800);
  QTest::qWait(100);
  squeeze(panel, 340, 900);
  auto *empty = widget<QLabel>(panel.uploadPage(), "vdbUploadEmptyState");
  QVERIFY(empty && !empty->text().isEmpty());
  QVERIFY2(empty->height() >= empty->heightForWidth(empty->width()), "空清单的说明被裁");
}

PALEO_QTEST_MAIN( TestVdbUploadWiring )
#include "tst_vdbuploadwiring.moc"

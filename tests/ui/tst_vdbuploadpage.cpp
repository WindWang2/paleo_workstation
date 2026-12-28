// 层：测试壳
// tst_vdbuploadpage — VDB 上传一侧的离线视图契约（PR-D Task 4）：上传页、工程选择、接收人对话框、
// 传输记录页，以及面板的两个页签。页面都是纯视图：这里只推进状态、只收意图。另开一个文件是因为
// tst_vdbpanel.cpp 加上这些会超过闸门的 1000 行。上传编排自己的用例在 tst_vdbexchangeworkflow_upload.cpp，
// 面板 ⇄ 编排的接线在 tst_vdbuploadwiring.cpp。
#include "../support/paleo_qtest_batch.h"
#include <QApplication>
#include <QComboBox>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QProgressBar>
#include <QScrollArea>
#include <QSignalSpy>
#include <QStackedWidget>
#include <QTabBar>
#include <QTableWidget>
#include <QTest>
#include <QTreeWidget>

#include "../src/ui/paleotheme.h"
#include "../src/ui/vdb/vdbbatchprogressdialog.h"
#include "../src/ui/vdb/vdbexchangedialog.h"
#include "../src/ui/vdb/vdberrortext.h"
#include "../src/ui/vdb/vdbpreviewdialog.h"
#include "../src/ui/vdb/vdbprojectpicker.h"
#include "../src/ui/vdb/vdbreceiverdialog.h"
#include "../src/ui/vdb/vdbresulttext.h"
#include "../src/ui/vdb/vdbtransferspage.h"
#include "../src/ui/vdb/vdbuploadeditdialog.h"
#include "../src/ui/vdb/vdbuploadpage.h"

Q_DECLARE_METATYPE(paleo::vdb::VdbUploadEntry)
Q_DECLARE_METATYPE(QVector<paleo::vdb::VdbUploadEntry>)
Q_DECLARE_METATYPE(paleo::vdb::VdbUploadable)
Q_DECLARE_METATYPE(QVector<paleo::vdb::VdbUploadable>)
Q_DECLARE_METATYPE(paleo::vdb::VdbUploadResult)
Q_DECLARE_METATYPE(QVector<paleo::vdb::VdbUploadResult>)

using namespace paleo::vdb;

namespace {

QString labelText(QWidget *root, const QString &objectName) {
  auto *label = root->findChild<QLabel *>(objectName);
  return label ? label->text() : QString();
}

// ---- 上传一侧的测试数据（PR-D Task 4）----

VdbUploadable uploadable(const QString &well, const QString &dataset, const QString &reason = {}) {
  VdbUploadable row;
  row.wellId = "id-" + well;
  row.wellName = well;
  row.wellboreName = well;
  row.dataset = dataset;
  row.displayName = well + " " + dataset;
  row.available = reason.isEmpty();
  row.reason = reason;
  return row;
}

// 清单里的一条。分层缺层底时（bottomKnown 为 false）带着还没补的层名。
VdbUploadEntry uploadItem(const QString &well, const QString &dataset, bool bottomKnown = true) {
  VdbUploadEntry item;
  item.wellId = "id-" + well;
  item.wellName = well;
  item.wellboreName = well;
  item.dataset = dataset;
  item.displayName = well + " " + dataset;
  if (dataset == QLatin1String("VDB_3")) {
    item.hasBottomMd = bottomKnown;
    item.bottomMd = bottomKnown ? 3100 : 0;
    if (!bottomKnown) item.unfilledLayers = {QStringLiteral("底界")};
  }
  return item;
}

VdbTransferRecord transfer(const QString &id, VdbDirection direction, VdbTransferStage stage,
                           const QString &name = {}, const QString &error = {}) {
  VdbTransferRecord record;
  record.id = id;
  record.direction = direction;
  record.stage = stage;
  record.typeCode = "VDB_1";
  record.resourceName = name;
  record.errorText = error;
  return record;
}

VdbUploadResult uploaded(const QString &name, VdbUploadOutcome outcome, const QString &message = {}) {
  VdbUploadResult row;
  row.resourceName = name;
  row.outcome = outcome;
  row.message = message;
  return row;
}

int columnOf(const QTableWidget *table, const QString &title) {
  for (int i = 0; i < table->columnCount(); ++i)
    if (table->horizontalHeaderItem(i) && table->horizontalHeaderItem(i)->text() == title) return i;
  return -1;
}

// 首列的 UserRole 里存的是记录号。
int rowOf(const QTableWidget *table, const QString &id) {
  for (int i = 0; i < table->rowCount(); ++i)
    if (table->item(i, 0)->data(Qt::UserRole).toString() == id) return i;
  return -1;
}

QStringList sorted(QStringList list) {
  list.sort();
  return list;
}

// “操作”列里的按钮文字，按文字排好序。
QStringList rowButtons(const QTableWidget *table, int row) {
  QStringList out;
  if (QWidget *cell = table->cellWidget(row, table->columnCount() - 1))
    for (QPushButton *button : cell->findChildren<QPushButton *>()) out.append(button->text());
  return sorted(out);
}

bool clickRowButton(QTableWidget *table, int row, const QString &text) {
  QWidget *cell = table->cellWidget(row, table->columnCount() - 1);
  if (!cell) return false;
  for (QPushButton *button : cell->findChildren<QPushButton *>())
    if (button->text() == text) {
      button->click();
      return true;
    }
  return false;
}

// 记下页面问的问题，按 next 应答。
struct Answers {
  QStringList questions;
  bool next = false;
  VdbConfirm confirm() {
    return [this](const QString &, const QString &text) {
      questions.append(text);
      return next;
    };
  }
};
} // namespace

class TestVdbUploadPage : public QObject {
  Q_OBJECT
private slots:
  void initTestCase();
  void uploadPageBlocksUntilRequiredFieldsAreFilled();
  void requiredFieldsArePrefilled();
  void submitAsksForConfirmation();
  void projectPickerGreysOutWellsWithoutCoordinates();
  void receiverDialogSearchesAndSelects();
  void recordsPageOffersRetryCancelAndReview();
  void recordsPageFiltersByDirection();
  void reviewRowKeepsBothButtonsWhole();
  void reviewRowSaysWhatHappened();
  void panelUploadTabIsWired();
  void uploadPageActionsCarryTheirReasons();
  void uploadPageDatasetTreeCountsWhatTheProjectCanUpload();
  void uploadPageFollowsTheRecordsWhileRunningAndClearsAfterwards();
  void addingTheSameDataTwiceKeepsOneRow();
  void refusedEntriesAreListedButDoNotBlock();
  void uploadPageFitsTheNarrowDock();
  void recordsEmptyStateIsNotClippedWhenNarrow();
  void previewAsksForExactlyOneRow();
  void batchEditDialogUpdatesMultipleRows();
  void uploadNoticeSummarisesTheRun();
  void batchProgressDialogTracksUploadAndDownload();
};

void TestVdbUploadPage::initTestCase() {
  qRegisterMetaType<paleo::vdb::VdbUploadEntry>();
  qRegisterMetaType<QVector<paleo::vdb::VdbUploadEntry>>();
  qRegisterMetaType<QVector<paleo::vdb::VdbUploadable>>();
  qRegisterMetaType<paleo::vdb::VdbUploadResult>();
  qRegisterMetaType<QVector<paleo::vdb::VdbUploadResult>>();
}

// ---- PR-D Task 4 ----

// 分层没有补层底：这一行标红写明缺什么，主按钮禁用并给原因；补上之后可以提交（设计 §5.4-5）。
void TestVdbUploadPage::uploadPageBlocksUntilRequiredFieldsAreFilled() {
  VdbUploadPage page;
  page.setConnected(true);
  page.setProjectOpen(true);
  page.addItems({uploadItem(QStringLiteral("井 A"), QStringLiteral("VDB_1")),
                 uploadItem(QStringLiteral("井 A"), QStringLiteral("VDB_3"), false)});
  auto *table = page.findChild<QTableWidget *>("vdbUploadTable");
  auto *submit = page.findChild<QPushButton *>("vdbSubmitButton");
  QVERIFY(table && submit);
  QCOMPARE(table->rowCount(), 2);
  const int status = columnOf(table, QStringLiteral("状态"));
  QVERIFY(status >= 0);
  QCOMPARE(table->item(0, status)->text(), QStringLiteral("待上传"));
  QCOMPARE(table->item(1, status)->text(), QStringLiteral("缺层底 MD"));
  QCOMPARE(table->item(0, columnOf(table, QStringLiteral("数据集（必填）")))->text(), QStringLiteral("VDB_1")); // 带提示的格子文字还在
  QCOMPARE(table->item(1, status)->toolTip(), QStringLiteral("缺层底 MD：底界"));
  // 该行标红（语义色配文字；颜色只取主题 token）
  QVERIFY(table->item(1, status)->foreground().color() == PaleoTheme::tokens().errorText);
  QVERIFY(!submit->isEnabled());
  QVERIFY(submit->toolTip().contains(QStringLiteral("缺层底 MD")));
  QVERIFY(labelText(&page, "vdbUploadBlocker").contains(QStringLiteral("井 A VDB_3：缺层底 MD")));

  // 点击编辑列发出编辑信号，经替换更新后这一行回到待上传，主按钮可用。
  auto *editBtn = qobject_cast<QPushButton *>(table->cellWidget(1, 10));
  QVERIFY(editBtn);
  QSignalSpy editAsked(&page, &VdbUploadPage::editItemRequested);
  editBtn->click();
  QCOMPARE(editAsked.size(), 1);
  QCOMPARE(editAsked.first().at(0).toInt(), 1);

  VdbUploadEditDialog dlg;
  dlg.setSingleItem(page.items().at(1), {QStringLiteral("wellbore"), QStringLiteral("well")}, {}, {});
  auto *bottom = dlg.findChild<QLineEdit *>("vdbEditBottomMd");
  QVERIFY(bottom);
  QCOMPARE(bottom->text(), QString());
  bottom->setText(QStringLiteral("3200"));
  dlg.accept();
  auto updated = page.items();
  dlg.applyTo(updated, {1});
  page.replaceItemsAt({1}, updated);
  QCOMPARE(table->item(1, status)->text(), QStringLiteral("待上传"));
  QVERIFY(table->item(1, status)->toolTip().isEmpty());
  QVERIFY(table->item(1, status)->foreground().color() != PaleoTheme::tokens().errorText);
  QVERIFY(submit->isEnabled());
  QVERIFY(submit->toolTip().isEmpty());
  QVERIFY(labelText(&page, "vdbUploadBlocker").isEmpty());
  QCOMPARE(page.items().at(1).hasBottomMd, true);
  QCOMPARE(page.items().at(1).bottomMd, 3200.0);
  QCOMPARE(page.items().at(1).objectType, QString()); // 未改动“自动选择”不写成字面文本

  // 清空层底后再应用：仍然缺。
  bottom->setText(QString());
  dlg.accept();
  auto reverted = page.items();
  dlg.applyTo(reverted, {1});
  page.replaceItemsAt({1}, reverted);
  QCOMPARE(table->item(1, status)->text(), QStringLiteral("缺层底 MD"));
  QVERIFY(!submit->isEnabled());
}

// 编辑对话框：层底 MD、地层级别、井筒名预填值；六级地层都在；改写后写回清单并发 itemsChanged。
void TestVdbUploadPage::requiredFieldsArePrefilled() {
  VdbUploadPage page;
  page.setConnected(true);
  page.setProjectOpen(true);
  page.addItems({uploadItem(QStringLiteral("井 A"), QStringLiteral("VDB_3"))});
  VdbUploadEditDialog dlg;
  dlg.setSingleItem(page.items().first(), {QStringLiteral("well")}, {}, {});
  auto *bottom = dlg.findChild<QLineEdit *>("vdbEditBottomMd");
  auto *level = dlg.findChild<QComboBox *>("vdbEditStrataLevel");
  auto *wellbore = dlg.findChild<QLineEdit *>("vdbEditWellbore");
  QVERIFY(bottom && level && wellbore);
  QCOMPARE(bottom->text().toDouble(), 3100.0);
  QCOMPARE(level->currentText(), QStringLiteral("组"));
  for (const char *lv : {"群", "组", "段", "亚段", "砂组", "小层"})
    QVERIFY(level->findText(QString::fromUtf8(lv)) >= 0);
  QCOMPARE(wellbore->text(), QStringLiteral("井 A"));
  QSignalSpy changed(&page, &VdbUploadPage::itemsChanged);
  bottom->setText(QStringLiteral("3150"));
  level->setCurrentIndex(level->findText(QStringLiteral("段")));
  wellbore->setText(QStringLiteral("井 A-1"));
  dlg.accept();
  auto updated = page.items();
  dlg.applyTo(updated, {0});
  page.replaceItemsAt({0}, updated);
  QCOMPARE(changed.count(), 1);
  const auto items = qvariant_cast<QVector<VdbUploadEntry>>(changed.first().at(0));
  QCOMPARE(items.size(), 1);
  QCOMPARE(items.first().bottomMd, 3150.0);
  QCOMPARE(items.first().strataLevel, QStringLiteral("段"));
  QCOMPARE(items.first().wellboreName, QStringLiteral("井 A-1"));
}

// 点“提交”先问一次（条数、接收方式）；不确认就不发；未选接收人即使下拉选了软件也按常规上传。
void TestVdbUploadPage::submitAsksForConfirmation() {
  VdbUploadPage page;
  page.setConnected(true);
  page.setProjectOpen(true);
  Answers answers;
  page.setConfirm(answers.confirm());
  page.addItems({uploadItem(QStringLiteral("井 A"), QStringLiteral("VDB_1")),
                 uploadItem(QStringLiteral("井 B"), QStringLiteral("VDB_1")),
                 uploadItem(QStringLiteral("井 A"), QStringLiteral("VDB_3"))});
  QSignalSpy sent(&page, &VdbUploadPage::uploadRequested);
  auto *submit = page.findChild<QPushButton *>("vdbSubmitButton");
  QVERIFY(submit);
  submit->click(); // 确认框里点了取消
  QCOMPARE(answers.questions.size(), 1);
  QCOMPARE(sent.size(), 0);
  QVERIFY2(answers.questions.first().contains(QStringLiteral("3 条")), qPrintable(answers.questions.first()));
  answers.next = true;
  submit->click();
  QCOMPARE(sent.size(), 1);
  QCOMPARE(qvariant_cast<QVector<VdbUploadEntry>>(sent.first().at(0)).size(), 3);
  QCOMPARE(sent.first().at(1).toString(), QString());
  QCOMPARE(sent.first().at(2).toStringList(), QStringList());

  // 直发：未选接收人时按钮显示“未选择”，提交不携带软件 id；选了接收人后按直发提交。
  VdbCatalogSnapshot snapshot;
  snapshot.currentSoftware = QStringLiteral("REC2");
  snapshot.relatedSoftware = {{"rec-1", "REC", "目标软件"}, {"rec-2", "REC2", "另一软件"}};
  page.setCatalog(snapshot);
  auto *software = page.findChild<QComboBox *>("vdbReceiverSoftware");
  auto *receivers = page.findChild<QPushButton *>("vdbReceiversButton");
  QVERIFY(software && receivers);
  QCOMPARE(software->count(), 3);
  QCOMPARE(software->currentData().toString(), QStringLiteral("rec-2")); // 默认匹配当前软件
  QVERIFY(receivers->isEnabled());
  QCOMPARE(receivers->text(), QStringLiteral("未选择"));
  software->setCurrentIndex(software->findData("rec-1"));
  QSignalSpy asked(&page, &VdbUploadPage::receiversRequested);
  receivers->click();
  QCOMPARE(asked.size(), 1);
  page.setReceivers({"zhang.san"});
  QCOMPARE(receivers->text(), QStringLiteral("zhang.san"));
  page.setReceivers({"u1", "u2", "u3"}, {"张三", "李四", "王五"});
  QCOMPARE(receivers->text(), QStringLiteral("已选 3 人"));
  page.setReceivers({"zhang.san"});
  answers.next = true;
  submit->click();
  QCOMPARE(sent.size(), 2);
  QCOMPARE(sent.last().at(1).toString(), QStringLiteral("rec-1"));
  QCOMPARE(sent.last().at(2).toStringList(), QStringList({"zhang.san"}));
  QVERIFY2(answers.questions.last().contains(QStringLiteral("zhang.san")), qPrintable(answers.questions.last()));
  // 平台没给接收名单：按钮禁用并带原因。
  snapshot.relatedSoftware.clear();
  snapshot.directDeliveryError = {VdbErrorKind::Contract, "raw"};
  page.setCatalog(snapshot);
  QVERIFY(!receivers->isEnabled());
  QCOMPARE(receivers->text(), QStringLiteral("直发名单不可用"));
}

// 工程选择：按井分组。缺必填来源的条目置灰并写明原因（说明列里看得见）；整口井全选时跳过置灰的。
void TestVdbUploadPage::projectPickerGreysOutWellsWithoutCoordinates() {
  VdbProjectPicker picker;
  const QString reason = QStringLiteral("缺经纬度：工程未设置大地参考或井位无坐标");
  picker.setUploadable({uploadable(QStringLiteral("井 A"), QStringLiteral("VDB_1"), reason),
                        uploadable(QStringLiteral("井 A"), QStringLiteral("VDB_3"), reason),
                        uploadable(QStringLiteral("井 A"), QStringLiteral("VDB_4")),
                        uploadable(QStringLiteral("井 A"), QStringLiteral("VDB_16")),
                        uploadable(QStringLiteral("井 A"), QStringLiteral("VDB_5")),
                        uploadable(QStringLiteral("井 B"), QStringLiteral("VDB_1"))});
  auto *tree = picker.findChild<QTreeWidget *>("vdbPickerTree");
  QVERIFY(tree);
  QCOMPARE(tree->topLevelItemCount(), 2); // 两口井
  auto *wellA = tree->topLevelItem(0);
  QCOMPARE(wellA->text(0), QStringLiteral("井 A"));
  QCOMPARE(wellA->childCount(), 5);
  QVERIFY(!(wellA->child(0)->flags() & Qt::ItemIsEnabled)); // 井头：缺经纬度
  QVERIFY(!(wellA->child(1)->flags() & Qt::ItemIsEnabled)); // 分层：缺经纬度
  QCOMPARE(wellA->child(0)->text(1), reason);               // 原因在说明列里
  QVERIFY(wellA->child(0)->toolTip(0).contains(QStringLiteral("缺经纬度")));
  for (int i = 2; i < 5; ++i) QVERIFY(wellA->child(i)->flags() & Qt::ItemIsEnabled); // 井斜、时深、测井可选

  QVERIFY(picker.chosen().isEmpty());
  wellA->setCheckState(0, Qt::Checked); // 整口井全选：跳过置灰的
  QCOMPARE(picker.chosen().size(), 3);
  QCOMPARE(picker.chosen().first().dataset, QStringLiteral("VDB_4"));
  QCOMPARE(wellA->checkState(0), Qt::Checked); // 能选的都选上了
  wellA->child(2)->setCheckState(0, Qt::Unchecked);
  QCOMPARE(picker.chosen().size(), 2);
  QCOMPARE(wellA->checkState(0), Qt::PartiallyChecked);

  // 搜索：只留下对得上的井。
  auto *search = picker.findChild<QLineEdit *>("vdbPickerSearch");
  QVERIFY(search);
  search->setText(QStringLiteral("井 B"));
  QVERIFY(wellA->isHidden());
  QVERIFY(!tree->topLevelItem(1)->isHidden());

  // 读不出来：写原因，没有可选的。
  VdbProjectPicker failed;
  failed.setUploadable({}, QStringLiteral("没有打开的工程"));
  QVERIFY(failed.findChild<QLabel *>("vdbPickerNote"));
  QCOMPARE(failed.findChild<QLabel *>("vdbPickerNote")->text(), QStringLiteral("没有打开的工程"));
  QVERIFY(!failed.findChild<QPushButton *>("vdbPickerAccept")->isEnabled());
}

// 接收人（视频 2）：组织架构树按人员/按部门切换、搜索、右侧已选列表、清空全部。
void TestVdbUploadPage::receiverDialogSearchesAndSelects() {
  VdbReceiverDialog dialog;
  VdbDeptNode dept1;
  dept1.id = QStringLiteral("d1");
  dept1.name = QStringLiteral("Simulation");
  dept1.users = {{"u1", "li.si", "李四", "d1"}, {"u2", "wang.wu", "王五", "d1"}};
  VdbDeptNode dept2;
  dept2.id = QStringLiteral("d2");
  dept2.name = QStringLiteral("Geology");
  dept2.users = {{"u3", "zhang.san", "张三", "d2"}};
  dialog.setDeptTree({dept1, dept2});

  auto *mode = dialog.findChild<QComboBox *>("vdbReceiverMode");
  auto *search = dialog.findChild<QLineEdit *>("vdbReceiverSearch");
  auto *tree = dialog.findChild<QTreeWidget *>("vdbReceiverTree");
  auto *selectedList = dialog.findChild<QListWidget *>("vdbReceiverSelectedList");
  auto *clearBtn = dialog.findChild<QPushButton *>("vdbReceiverClearButton");
  QVERIFY(mode && search && tree && selectedList && clearBtn);
  QCOMPARE(tree->topLevelItemCount(), 2);

  tree->topLevelItem(0)->child(0)->setCheckState(0, Qt::Checked);
  tree->topLevelItem(1)->child(0)->setCheckState(0, Qt::Checked);
  QCOMPARE(dialog.selected(), (QStringList{"li.si", "zhang.san"}));
  QCOMPARE(selectedList->count(), 2);

  search->setText(QStringLiteral("wang"));
  QVERIFY(tree->topLevelItem(0)->child(0)->isHidden());
  QVERIFY(!tree->topLevelItem(0)->child(1)->isHidden());
  QVERIFY(tree->topLevelItem(1)->isHidden());
  search->clear();

  mode->setCurrentIndex(1); // 按部门
  QCOMPARE(tree->topLevelItemCount(), 2);
  QCOMPARE(dialog.selected(), (QStringList{"li.si", "zhang.san"}));

  clearBtn->click();
  QVERIFY(dialog.selected().isEmpty());
  QCOMPARE(selectedList->count(), 0);

  dialog.setReceivers({"wang.wu", "zhang.san", "li.si"}, {"zhang.san"});
  QCOMPARE(dialog.selected(), QStringList({"zhang.san"}));
}

// 记录页：进行中的可取消；失败的可重试；提交之后停住的可以重新查询；“结果待核对”给两个核对按钮，
// 点了先确认（设计 §5.5）。
void TestVdbUploadPage::recordsPageOffersRetryCancelAndReview() {
  VdbTransferRecordsPage page;
  Answers answers;
  page.setConfirm(answers.confirm());
  page.setTransfers(
      {transfer("t1", VdbDirection::Upload, VdbTransferStage::Failed, "井 A VDB_3", "平台转换失败"),
       transfer("t2", VdbDirection::Upload, VdbTransferStage::Uploading),
       transfer("t3", VdbDirection::Upload, VdbTransferStage::NeedsReview),
       transfer("t4", VdbDirection::Upload, VdbTransferStage::ConvertingUpload),
       transfer("t5", VdbDirection::Download, VdbTransferStage::Importing),
       transfer("t6", VdbDirection::Upload, VdbTransferStage::UploadSucceeded),
       transfer("t7", VdbDirection::Download, VdbTransferStage::Imported)},
      {"t2", "t5"});
  auto *table = page.findChild<QTableWidget *>("vdbTransferTable");
  QVERIFY(table);
  QCOMPARE(table->rowCount(), 7);
  const int stage = columnOf(table, QStringLiteral("阶段"));
  const int error = columnOf(table, QStringLiteral("错误"));
  QVERIFY2(stage >= 0 && error >= 0, "records table lacks the stage or error column");
  QCOMPARE(table->item(rowOf(table, "t1"), stage)->text(), QStringLiteral("失败"));
  QCOMPARE(table->item(rowOf(table, "t1"), error)->text(), QStringLiteral("平台转换失败"));
  QCOMPARE(table->item(rowOf(table, "t5"), stage)->text(), QStringLiteral("导入中"));
  QCOMPARE(rowButtons(table, rowOf(table, "t1")), QStringList{"重试"});
  QCOMPARE(rowButtons(table, rowOf(table, "t2")), QStringList{"取消"});
  QCOMPARE(rowButtons(table, rowOf(table, "t3")),
           sorted({QStringLiteral("确认平台未收到，重新提交"), QStringLiteral("确认平台已收到，标记完成")}));
  QCOMPARE(rowButtons(table, rowOf(table, "t4")), QStringList{"重新查询"});
  QCOMPARE(rowButtons(table, rowOf(table, "t5")), QStringList{"取消"}); // 下载进行中也能取消
  QVERIFY(rowButtons(table, rowOf(table, "t6")).isEmpty());
  QVERIFY(rowButtons(table, rowOf(table, "t7")).isEmpty()); // 下载的重来一遍在下载页
  QSignalSpy retry(&page, &VdbTransferRecordsPage::retryRequested);
  QSignalSpy cancel(&page, &VdbTransferRecordsPage::cancelRequested);
  QSignalSpy review(&page, &VdbTransferRecordsPage::reviewRequested);
  QVERIFY(clickRowButton(table, rowOf(table, "t1"), QStringLiteral("重试")));
  QCOMPARE(retry.size(), 1);
  QCOMPARE(retry.first().at(0).toString(), QStringLiteral("t1"));
  QCOMPARE(answers.questions.size(), 0); // 重试、取消不用确认
  QVERIFY(clickRowButton(table, rowOf(table, "t4"), QStringLiteral("重新查询")));
  QCOMPARE(retry.last().at(0).toString(), QStringLiteral("t4"));
  QVERIFY(clickRowButton(table, rowOf(table, "t2"), QStringLiteral("取消")));
  QCOMPARE(cancel.size(), 1);
  QCOMPARE(cancel.first().at(0).toString(), QStringLiteral("t2"));

  QVERIFY(clickRowButton(table, rowOf(table, "t3"), QStringLiteral("确认平台已收到，标记完成")));
  QCOMPARE(review.size(), 0); // 确认框里点了取消
  QCOMPARE(answers.questions.size(), 1);
  answers.next = true;
  QVERIFY(clickRowButton(table, rowOf(table, "t3"), QStringLiteral("确认平台已收到，标记完成")));
  QCOMPARE(review.size(), 1);
  QCOMPARE(review.first().at(0).toString(), QStringLiteral("t3"));
  QCOMPARE(review.first().at(1).toBool(), true);
  QVERIFY(clickRowButton(table, rowOf(table, "t3"), QStringLiteral("确认平台未收到，重新提交")));
  QCOMPARE(review.size(), 2);
  QCOMPARE(review.last().at(1).toBool(), false);

  // 不在途了：取消按钮收掉，重试出来。
  page.setTransfers({transfer("t2", VdbDirection::Upload, VdbTransferStage::Cancelled)}, {});
  QCOMPARE(table->rowCount(), 1);
  QCOMPARE(rowButtons(table, 0), QStringList{"重试"});
}

void TestVdbUploadPage::recordsPageFiltersByDirection() {
  VdbTransferRecordsPage page;
  page.setTransfers({transfer("t1", VdbDirection::Upload, VdbTransferStage::UploadSucceeded),
                     transfer("t2", VdbDirection::Download, VdbTransferStage::Imported),
                     transfer("t3", VdbDirection::Upload, VdbTransferStage::Failed)},
                    {});
  auto *combo = page.findChild<QComboBox *>("vdbRecordsDirection");
  auto *table = page.findChild<QTableWidget *>("vdbTransferTable");
  QVERIFY(combo && table);
  QCOMPARE(combo->count(), 3);
  QCOMPARE(table->rowCount(), 3);
  combo->setCurrentIndex(combo->findText(QStringLiteral("上传")));
  QCOMPARE(table->rowCount(), 2);
  QVERIFY(rowOf(table, "t2") < 0);
  combo->setCurrentIndex(combo->findText(QStringLiteral("下载")));
  QCOMPARE(table->rowCount(), 1);
  QCOMPARE(rowOf(table, "t1"), -1);
  combo->setCurrentIndex(0);
  QCOMPARE(table->rowCount(), 3);
  // 没有记录：空状态写明下一步。
  page.setTransfers({}, {});
  QCOMPARE(table->rowCount(), 0);
  QVERIFY(page.findChild<QLabel *>("vdbRecordsEmptyState"));
  QVERIFY(!page.findChild<QLabel *>("vdbRecordsEmptyState")->text().isEmpty());
}

// “待复核”这一行要用户在两个按钮里选一个，两个按钮都得看全。1920 宽的窗口里中央页签有 1694 宽；原先
// 操作列写死 300，而产品主题下这两个按钮合计 311：格子比内容窄，布局把两个按钮都压扁，末字被切掉。
// 离线测试里没有产品的主题和字体，按钮比产品里窄，刚好放得下——所以把字体放大，让这一格比默认的列宽
// 还宽，复现同一个问题。
void TestVdbUploadPage::reviewRowKeepsBothButtonsWhole() {
  VdbTransferRecordsPage page;
  auto font = page.font();
  font.setPointSizeF(font.pointSizeF() * 1.25);
  page.setFont(font);
  page.setTransfers(
      {transfer("t1", VdbDirection::Upload, VdbTransferStage::NeedsReview, "SYN-01 VDB_4",
                "Submission outcome unknown; reconcile on the platform before retrying")},
      {});
  page.resize(1694, 986);
  page.show();
  QTRY_VERIFY(page.isVisible());
  auto *table = page.findChild<QTableWidget *>("vdbTransferTable");
  QVERIFY(table);
  auto *header = table->horizontalHeader();
  const int action = columnOf(table, QStringLiteral("操作"));
  QWidget *cell = table->cellWidget(rowOf(table, "t1"), action);
  QVERIFY(cell);
  const auto describe = [&] {
    QStringList parts;
    for (QPushButton *button : cell->findChildren<QPushButton *>())
      parts << QStringLiteral("%1 is %2 px wide, needs %3, ends at %4 in a %5 px cell")
                   .arg(button->text()).arg(button->width()).arg(button->sizeHint().width())
                   .arg(button->mapTo(cell, QPoint()).x() + button->width()).arg(cell->width());
    parts << QStringLiteral("column %1 px, table %2 px").arg(header->sectionSize(action)).arg(table->viewport()->width());
    return parts.join(QStringLiteral("; "));
  };
  QCOMPARE(rowButtons(table, rowOf(table, "t1")),
           sorted({QStringLiteral("确认平台未收到，重新提交"), QStringLiteral("确认平台已收到，标记完成")}));
  // 格子比内容窄时布局会把按钮压扁、末字被切掉：两个按钮都要拿到自己需要的宽度，并且都在自己那一格里。
  // 加宽之后表头把伸展的“数据名称”列重新摆好排在下一轮事件循环里，布局再按新的格子宽度摆按钮：等它静下来。
  const auto settled = [&] {
    if (header->length() > table->viewport()->width()) return false;
    for (QPushButton *button : cell->findChildren<QPushButton *>())
      if (button->width() < button->sizeHint().width() ||
          button->mapTo(cell, QPoint()).x() + button->width() > cell->width())
        return false;
    return true;
  };
  QTRY_VERIFY2(settled(), qPrintable(describe()));
  // 操作列整列在表格里：不用横向滚动去找它。
  QVERIFY2(header->sectionViewportPosition(action) + header->sectionSize(action) <= table->viewport()->width(),
           qPrintable(describe()));
}

// “待复核”这一行要用户做选择，错误格里先用中文写明出了什么事；引擎的英文原文挪到悬浮提示里（设计 §8
// 要的“原文”还在）。别的行照旧显示原文。
void TestVdbUploadPage::reviewRowSaysWhatHappened() {
  const QString original = QStringLiteral("Submission outcome unknown; reconcile on the platform before retrying");
  auto failed = transfer("t1", VdbDirection::Upload, VdbTransferStage::Failed, "SYN-01 VDB_3", original);
  failed.errorType = "RemoteFailure";
  auto review = transfer("t2", VdbDirection::Upload, VdbTransferStage::NeedsReview, "SYN-01 VDB_4", original);
  review.errorType = "SubmissionUnknown";
  VdbTransferRecordsPage page;
  page.setTransfers({failed, review}, {});
  auto *table = page.findChild<QTableWidget *>("vdbTransferTable");
  QVERIFY(table);
  const int error = columnOf(table, QStringLiteral("错误"));
  QCOMPARE(table->item(rowOf(table, "t1"), error)->text(), original);
  QCOMPARE(table->item(rowOf(table, "t1"), error)->toolTip(), QStringLiteral("错误类型：RemoteFailure"));
  const auto *cell = table->item(rowOf(table, "t2"), error);
  QCOMPARE(cell->text(), vdbErrorText({VdbErrorKind::SubmissionUnknown, original}));
  QVERIFY2(cell->toolTip().contains(original), qPrintable(cell->toolTip()));
  QVERIFY(cell->toolTip().contains(QStringLiteral("SubmissionUnknown")));
}

// 独立三对话框承载下载/上传/传输记录页：记录按钮发信号、带计数徽章，页面状态独立生效。
void TestVdbUploadPage::panelUploadTabIsWired() {
  auto *upload = new VdbUploadPage;
  VdbExchangeDialog uploadDialog(upload, QStringLiteral("VDB 数据上传"), true);
  auto *records = new VdbTransferRecordsPage;
  VdbExchangeDialog recordsDialog(records, QStringLiteral("VDB 传输记录"), false);
  QVERIFY(upload->findChild<QTableWidget *>("vdbUploadTable"));
  QVERIFY(records->findChild<QTableWidget *>("vdbTransferTable"));
  QVERIFY(!recordsDialog.findChild<QPushButton *>("vdbRecordsButton"));
  auto *recordsBtn = uploadDialog.findChild<QPushButton *>("vdbRecordsButton");
  QVERIFY(recordsBtn);
  QSignalSpy requested(&uploadDialog, &VdbExchangeDialog::recordsRequested);
  recordsBtn->click();
  QCOMPARE(requested.size(), 1);
  uploadDialog.setTransferCount(3);
  QCOMPARE(recordsBtn->text(), QStringLiteral("传输记录 (3)"));
  uploadDialog.setTransferCount(0);
  QCOMPARE(recordsBtn->text(), QStringLiteral("传输记录"));
  auto *add = upload->findChild<QPushButton *>("vdbAddButton");
  auto *submit = upload->findChild<QPushButton *>("vdbSubmitButton");
  upload->setProjectOpen(false);
  QVERIFY(!add->isEnabled());
  QVERIFY(add->toolTip().contains(QStringLiteral("没有打开的工程")));
  upload->setProjectOpen(true);
  QVERIFY(add->isEnabled());
  QVERIFY(submit->toolTip().contains(QStringLiteral("尚未连接平台")));
  upload->setConnected(true);
  uploadDialog.setConnected(true, QStringLiteral("本地模拟器"), QStringLiteral("tester"));
  QVERIFY(add->isEnabled());
}

// 选好之后已经传不了的条目（工程变了）进不了清单：原因照实列出来，但不挡其余条目提交。
void TestVdbUploadPage::refusedEntriesAreListedButDoNotBlock() {
  VdbUploadPage page;
  page.setConnected(true);
  page.setProjectOpen(true);
  page.addItems({uploadItem(QStringLiteral("井 A"), QStringLiteral("VDB_1"))},
                {QStringLiteral("井 B：没有分层")});
  auto *submit = page.findChild<QPushButton *>("vdbSubmitButton");
  auto *blocker = page.findChild<QLabel *>("vdbUploadBlocker");
  QVERIFY(submit && blocker);
  QCOMPARE(page.items().size(), 1);
  QVERIFY2(blocker->text().contains(QStringLiteral("井 B：没有分层")), qPrintable(blocker->text()));
  QVERIFY(submit->isEnabled()); // 传不了的那一条不在清单里，不挡清单里的这一条
  QVERIFY(submit->toolTip().isEmpty());
}

// 右侧停靠栏只给三百多像素宽（PR-C Task 6 的验收口径），扣掉面板自己的边距剩 288：上传页放得下。
// 没显示过的页也要窄——面板的页栈取各页的最小宽度，按并排摆的页会把窄停靠栏里的整个面板撑宽。
// 页面放进滚动区（停靠栏就是这么装面板的）：窄的时候和可视区一样宽、不出横向滚动条，数据集树在上、
// 清单在下，页头的“接收人…”和表单的输入项各占一行；宽的时候（中央页签）两栏并排、页头一行、表单一行
// 三项；再变窄又排回去。
void TestVdbUploadPage::uploadPageFitsTheNarrowDock() {
  const auto needs = [](QWidget *page) {
    return QStringLiteral("%1 needs %2 px").arg(page->objectName()).arg(page->minimumSizeHint().width());
  };
  VdbUploadPage neverShown;
  QVERIFY2(neverShown.minimumSizeHint().width() <= 288, qPrintable(needs(&neverShown)));
  VdbTransferRecordsPage neverShownRecords;
  QVERIFY2(neverShownRecords.minimumSizeHint().width() <= 288, qPrintable(needs(&neverShownRecords)));

  QScrollArea host; // 先于页面声明：页面由滚动区收走，析构次序才是对的
  VdbUploadPage page;
  auto *datasets = page.findChild<QWidget *>("vdbUploadDatasetColumn");
  auto *list = page.findChild<QWidget *>("vdbUploadList");
  auto *software = page.findChild<QComboBox *>("vdbReceiverSoftware");
  auto *receivers = page.findChild<QPushButton *>("vdbReceiversButton");
  auto *addBtn = page.findChild<QPushButton *>("vdbAddButton");
  auto *batchBtn = page.findChild<QPushButton *>("vdbBatchEditButton");
  QVERIFY(datasets && list && software && receivers && addBtn && batchBtn);
  const auto at = [&page](QWidget *w) { return w->mapTo(&page, QPoint()); };
  const auto narrow = [&] {
    QTRY_COMPARE(page.width(), host.viewport()->width());
    QTRY_VERIFY(at(list).y() >= at(datasets).y() + datasets->height());
    QVERIFY(at(receivers).y() >= at(software).y() + software->height());
    QVERIFY(at(batchBtn).y() >= at(addBtn).y() + addBtn->height());
    // 空清单的说明是折行文字：窄了行数变多，高度要跟着给够，不能裁。
    auto *empty = page.findChild<QLabel *>("vdbUploadEmptyState");
    QVERIFY(empty);
    QTRY_VERIFY2(empty->height() >= empty->heightForWidth(empty->width()), "空清单的说明被裁");
  };
  const auto wide = [&] {
    QTRY_VERIFY(at(list).x() >= at(datasets).x() + datasets->width());
    QVERIFY(qAbs(at(list).y() - at(datasets).y()) < 40);
    QVERIFY(at(receivers).y() >= at(software).y() + software->height());
    QVERIFY(qAbs(at(addBtn).y() - at(software).y()) < 8);
    QVERIFY(qAbs(at(batchBtn).y() - at(addBtn).y()) < 8);
  };
  host.setWidgetResizable(true);
  host.setWidget(&page);
  host.resize(320, 600);
  host.show();
  narrow();
  host.resize(1400, 800);
  wide();
  host.resize(320, 600);
  narrow();
}

// 禁用的控件都带原因（DESIGN.md）：没有工程、没连平台、清单是空的、正在传输。
void TestVdbUploadPage::uploadPageActionsCarryTheirReasons() {
  VdbUploadPage page;
  auto *add = page.findChild<QPushButton *>("vdbAddButton");
  auto *submit = page.findChild<QPushButton *>("vdbSubmitButton");
  auto *batch = page.findChild<QPushButton *>("vdbBatchEditButton");
  auto *removeSucc = page.findChild<QPushButton *>("vdbUploadRemoveSucceeded");
  auto *table = page.findChild<QTableWidget *>("vdbUploadTable");
  QVERIFY(add && submit && batch && removeSucc && table);
  QVERIFY(!add->isEnabled());
  QVERIFY(add->toolTip().contains(QStringLiteral("没有打开的工程")));
  page.setProjectOpen(true);
  QVERIFY(add->isEnabled());
  QVERIFY(!submit->isEnabled());
  QVERIFY(submit->toolTip().contains(QStringLiteral("尚未连接平台")));
  page.setConnected(true);
  QVERIFY(add->toolTip().isEmpty());
  QVERIFY(!submit->isEnabled());
  QVERIFY(labelText(&page, "vdbUploadEmptyState").contains(QStringLiteral("勾选数据集")));
  QSignalSpy picked(&page, &VdbUploadPage::pickRequested);
  add->click();
  QCOMPARE(picked.size(), 1);
  page.addItems({uploadItem(QStringLiteral("井 A"), QStringLiteral("VDB_1"))});
  QVERIFY(submit->isEnabled());
  QVERIFY(batch->isEnabled());
  QVERIFY(!removeSucc->isEnabled());
  QCOMPARE(labelText(&page, "vdbUploadSummary"), QStringLiteral("共: 1 条，已勾选: 1 条"));
  page.setBusy(true);
  QVERIFY(!submit->isEnabled());
  QVERIFY(!add->isEnabled());
  QVERIFY(!batch->isEnabled());
  QVERIFY(submit->toolTip().contains(QStringLiteral("正在传输")));
  page.setBusy(false);
  QVERIFY(submit->isEnabled());

  page.show();
  auto *progress = page.findChild<QProgressBar *>("vdbUploadProgress");
  QVERIFY(progress);
  page.setBusy(true);
  QVERIFY(progress->isVisible());
  page.setBusy(false);
  QVERIFY(!progress->isVisible());

  // 行内删除按钮。
  auto *delBtn = qobject_cast<QPushButton *>(table->cellWidget(0, 11));
  QVERIFY(delBtn);
  delBtn->click();
  QCOMPARE(table->rowCount(), 0);
  QVERIFY(!submit->isEnabled());
}

// 左栏：分类勾选树；勾选数据集从本地池自动填入，取消勾选移除。
void TestVdbUploadPage::uploadPageDatasetTreeCountsWhatTheProjectCanUpload() {
  VdbUploadPage page;
  page.setConnected(true);
  page.setProjectOpen(true);
  VdbCatalogSnapshot snapshot;
  snapshot.uploadDatasets = {{"U1", "VDB_1", "井头信息", "well", {}},
                             {"U3", "VDB_3", "井分层", "well", {}},
                             {"U4", "VDB_4", "井斜数据", "well", {}},
                             {"U5", "VDB_5", "测井曲线", "well", {}}};
  page.setCatalog(snapshot);
  VdbExchangeWorkflow::UploadPreparation prep;
  prep.items = {uploadItem(QStringLiteral("井 A"), QStringLiteral("VDB_1")),
                uploadItem(QStringLiteral("井 B"), QStringLiteral("VDB_1")),
                uploadItem(QStringLiteral("井 A"), QStringLiteral("VDB_5"))};
  page.setLocalUploadable(prep);
  auto *tree = page.findChild<QTreeWidget *>("vdbUploadDatasets");
  QVERIFY(tree);
  QCOMPARE(tree->topLevelItemCount(), 2); // 井筒信息、测井数据
  QTreeWidgetItem *headLeaf = nullptr;
  for (int i = 0; i < tree->topLevelItemCount(); ++i) {
    auto *cat = tree->topLevelItem(i);
    for (int j = 0; j < cat->childCount(); ++j)
      if (cat->child(j)->data(0, Qt::UserRole + 1).toString() == QLatin1String("VDB_1")) headLeaf = cat->child(j);
  }
  QVERIFY(headLeaf);
  headLeaf->setCheckState(0, Qt::Checked);
  QCOMPARE(page.items().size(), 2);
  headLeaf->setCheckState(0, Qt::Unchecked);
  QCOMPARE(page.items().size(), 0);
}

// 上传途中各行阶段取自记录；结束后行内保留结果（成功自动取消勾选），点“移除上传成功数据”清掉成功行。
void TestVdbUploadPage::uploadPageFollowsTheRecordsWhileRunningAndClearsAfterwards() {
  VdbUploadPage page;
  page.setConnected(true);
  page.setProjectOpen(true);
  page.addItems({uploadItem(QStringLiteral("井 A"), QStringLiteral("VDB_1")),
                 uploadItem(QStringLiteral("井 B"), QStringLiteral("VDB_1")),
                 uploadItem(QStringLiteral("井 A"), QStringLiteral("VDB_3"), false)});
  auto *table = page.findChild<QTableWidget *>("vdbUploadTable");
  QVERIFY(table);
  table->item(2, 0)->setCheckState(Qt::Unchecked); // 同井另一数据集未勾选，不应被误标成功
  const int status = columnOf(table, QStringLiteral("状态"));
  VdbTransferRecord a = transfer("t1", VdbDirection::Upload, VdbTransferStage::Uploading, "井 A VDB_1");
  a.wellId = "id-井 A";
  VdbTransferRecord b = transfer("t2", VdbDirection::Upload, VdbTransferStage::Failed, "井 B VDB_1", "网络断了");
  b.wellId = "id-井 B";
  page.setTransfers({a, b});
  QCOMPARE(table->item(0, status)->text(), QStringLiteral("上传中"));
  QCOMPARE(table->item(1, status)->text(), QStringLiteral("失败"));
  QCOMPARE(table->item(1, status)->toolTip(), QStringLiteral("网络断了"));
  VdbUploadResult resA = uploaded("井 A VDB_1", VdbUploadOutcome::Succeeded);
  resA.wellName = QStringLiteral("井 A");
  page.finishRun({resA,
                  uploaded("井 B VDB_1", VdbUploadOutcome::Failed, "网络断了"),
                  uploaded("井 C VDB_1", VdbUploadOutcome::Cancelled)});
  QCOMPARE(table->rowCount(), 3);
  QCOMPARE(table->item(0, status)->text(), QStringLiteral("上传成功"));
  QCOMPARE(table->item(0, 0)->checkState(), Qt::Unchecked);
  QCOMPARE(table->item(2, status)->text(), QStringLiteral("缺层底 MD"));
  const QString summary = labelText(&page, "vdbUploadSummary");
  QVERIFY2(summary.contains(QStringLiteral("成功 1")), qPrintable(summary));
  QVERIFY2(summary.contains(QStringLiteral("失败 1")), qPrintable(summary));

  auto *removeSucc = page.findChild<QPushButton *>("vdbUploadRemoveSucceeded");
  QVERIFY(removeSucc && removeSucc->isEnabled());
  removeSucc->click();
  QCOMPARE(table->rowCount(), 2);
  QCOMPARE(page.items().first().wellName, QStringLiteral("井 B"));
  QCOMPARE(page.items().last().dataset, QStringLiteral("VDB_3"));
}

// 同一批数据加两次只有一行；进不了清单的条目把原因写在清单上面。
void TestVdbUploadPage::addingTheSameDataTwiceKeepsOneRow() {
  VdbUploadPage page;
  page.setConnected(true);
  page.setProjectOpen(true);
  const auto head = uploadItem(QStringLiteral("井 A"), QStringLiteral("VDB_1"));
  page.addItems({head});
  page.addItems({head, uploadItem(QStringLiteral("井 B"), QStringLiteral("VDB_1"))});
  auto *table = page.findChild<QTableWidget *>("vdbUploadTable");
  QCOMPARE(table->rowCount(), 2);
  page.addItems({}, {QStringLiteral("井 C：工程里已经没有这口井")});
  QVERIFY(labelText(&page, "vdbUploadBlocker").contains(QStringLiteral("井 C")));
  QCOMPARE(table->rowCount(), 2);
  page.setProjectOpen(false);
  QCOMPARE(table->rowCount(), 0);
  QVERIFY(labelText(&page, "vdbUploadBlocker").isEmpty());
  QCOMPARE(labelText(&page, "vdbUploadSummary"), QStringLiteral("共: 0 条，已勾选: 0 条"));
}

// 预览：对勾选条目发批量预览；多文件预览框支持切换列表与失败横幅。
void TestVdbUploadPage::previewAsksForExactlyOneRow() {
  VdbUploadPage page;
  page.setConnected(true);
  page.setProjectOpen(true);
  page.addItems({uploadItem(QStringLiteral("井 A"), QStringLiteral("VDB_1")),
                 uploadItem(QStringLiteral("井 B"), QStringLiteral("VDB_5"))});
  auto *table = page.findChild<QTableWidget *>("vdbUploadTable");
  auto *preview = page.findChild<QPushButton *>("vdbUploadPreview");
  auto *clearAll = page.findChild<QPushButton *>("vdbUploadClearAll");
  QVERIFY(table && preview && clearAll);
  QVERIFY(preview->isEnabled()); // 默认全选
  clearAll->click();
  QVERIFY(!preview->isEnabled());
  table->item(1, 0)->setCheckState(Qt::Checked);
  QVERIFY(preview->isEnabled());
  QSignalSpy asked(&page, &VdbUploadPage::previewBatchRequested);
  preview->click();
  QCOMPARE(asked.size(), 1);
  QCOMPARE(qvariant_cast<QVector<VdbUploadEntry>>(asked.first().at(0)).size(), 1);
  QCOMPARE(qvariant_cast<QVector<VdbUploadEntry>>(asked.first().at(0)).first().wellName, QStringLiteral("井 B"));

  VdbPreviewDialog dialog;
  dialog.setFiles({{QStringLiteral("1"), QStringLiteral("井 A"), QStringLiteral("井 A_VDB_5.las"),
                    QStringLiteral("~VERSION INFORMATION"), QString(), true},
                   {QStringLiteral("2"), QStringLiteral("井 B"), QStringLiteral("井 B_VDB_3.json"),
                    QString(), QStringLiteral("磁盘已满"), false}});
  auto *title = dialog.findChild<QLabel *>("vdbPreviewTitle");
  auto *fileList = dialog.findChild<QListWidget *>("vdbPreviewFileList");
  auto *text = dialog.findChild<QPlainTextEdit *>("vdbPreviewContent");
  auto *banner = dialog.findChild<QLabel *>("vdbPreviewFailureBanner");
  QVERIFY(title && fileList && text && banner);
  QCOMPARE(fileList->count(), 2);
  QVERIFY(!banner->isHidden());
  QVERIFY2(banner->text().contains(QStringLiteral("井 B_VDB_3.json")), qPrintable(banner->text()));
  QCOMPARE(text->toPlainText(), QStringLiteral("~VERSION INFORMATION"));
  QVERIFY(text->isReadOnly());
  fileList->setCurrentRow(1);
  QVERIFY2(title->text().contains(QStringLiteral("无法预览")), qPrintable(title->text()));
  QVERIFY2(text->toPlainText().contains(QStringLiteral("磁盘已满")), qPrintable(text->toPlainText()));
}

void TestVdbUploadPage::batchEditDialogUpdatesMultipleRows() {
  VdbUploadPage page;
  page.setConnected(true);
  page.setProjectOpen(true);
  page.addItems({uploadItem(QStringLiteral("井 A"), QStringLiteral("VDB_3"), false),
                 uploadItem(QStringLiteral("井 B"), QStringLiteral("VDB_3"), false)});
  VdbUploadEditDialog dlg;
  dlg.setBatchItems(page.items(), {QStringLiteral("well"), QStringLiteral("wellbore")},
                    {{"W1", "WELL-A", "井 A"}}, {{"A1", "AREA", "工区一"}});
  dlg.findChild<QLineEdit *>("vdbEditBottomMd")->setText(QStringLiteral("2850"));
  dlg.findChild<QPlainTextEdit *>("vdbEditDescription")->setPlainText(QStringLiteral("批量说明"));
  dlg.accept();
  auto updated = page.items();
  dlg.applyTo(updated, {0, 1});
  page.replaceItemsAt({0, 1}, updated);
  QCOMPARE(page.items().at(0).bottomMd, 2850.0);
  QCOMPARE(page.items().at(1).bottomMd, 2850.0);
  QCOMPARE(page.items().at(0).description, QStringLiteral("批量说明"));
  QCOMPARE(page.items().at(1).description, QStringLiteral("批量说明"));
  QCOMPARE(page.items().at(0).objectType, QString()); // 保持原样不写成“保持原样”
  QCOMPARE(page.items().at(1).objectType, QString());
}

// 一趟上传结束的通知（设计 §5.7）：只有已取消的不弹；成功走状态栏；有失败或待核对的走警告并逐项点名。
void TestVdbUploadPage::uploadNoticeSummarisesTheRun() {
  QCOMPARE(vdbUploadNotice({}).level, 0);
  QCOMPARE(vdbUploadNotice({uploaded("a", VdbUploadOutcome::Cancelled),
                            uploaded("b", VdbUploadOutcome::Cancelled)}).level, 0);
  const auto good = vdbUploadNotice({uploaded("a", VdbUploadOutcome::Succeeded),
                                     uploaded("b", VdbUploadOutcome::Succeeded),
                                     uploaded("c", VdbUploadOutcome::Cancelled)});
  QCOMPARE(good.level, 1);
  QCOMPARE(good.text, QStringLiteral("已上传 2 项。"));
  const auto bad = vdbUploadNotice({uploaded("a", VdbUploadOutcome::Succeeded),
                                    uploaded("A1 VDB_3", VdbUploadOutcome::Failed, "平台转换失败"),
                                    uploaded("x", VdbUploadOutcome::Failed)});
  QCOMPARE(bad.level, 2);
  QCOMPARE(bad.title, QStringLiteral("VDB 上传完成：2 项失败"));
  QVERIFY(bad.text.contains(QStringLiteral("已上传 1 项。")));
  QVERIFY(bad.text.contains(QStringLiteral("A1 VDB_3：平台转换失败")));
  QVERIFY(bad.text.contains(QStringLiteral("x：")));
  const auto review = vdbUploadNotice({uploaded("A1 VDB_1", VdbUploadOutcome::NeedsReview)});
  QCOMPARE(review.level, 2);
  QVERIFY(review.title.contains(QStringLiteral("1 项待核对")));
  QVERIFY(review.text.contains(QStringLiteral("传输记录")));
  const auto waiting = vdbUploadNotice({uploaded("A1 VDB_1", VdbUploadOutcome::AwaitingResult)});
  QCOMPARE(waiting.level, 1);
  QVERIFY(waiting.text.contains(QStringLiteral("重新查询")));
}

// 传输记录页的空态说明也是折行文字：窄停靠栏里行数变多，高度要跟着给够，不能裁。
void TestVdbUploadPage::recordsEmptyStateIsNotClippedWhenNarrow() {
  VdbTransferRecordsPage page;
  page.resize(300, 400);
  page.show();
  QTRY_VERIFY(page.isVisible());
  auto *empty = page.findChild<QLabel *>("vdbRecordsEmptyState");
  QVERIFY(empty && !empty->text().isEmpty());
  QVERIFY2(empty->height() >= empty->heightForWidth(empty->width()), "空态说明被裁");
}

void TestVdbUploadPage::batchProgressDialogTracksUploadAndDownload() {
  // 上传页确认无手动 CRS UI
  VdbUploadPage uploadPage;
  QVERIFY(!uploadPage.findChild<QComboBox *>("vdbUploadCrs"));
  QVERIFY(!uploadPage.findChild<QLineEdit *>("vdbUploadCrsSearch"));
  QVERIFY(!uploadPage.findChild<QWidget *>("vdbUploadCrsByCode"));

  VdbBatchProgressDialog dl(VdbDirection::Download);
  QSignalSpy dlCancel(&dl, &VdbBatchProgressDialog::cancelRequested);
  VdbBatchProgressSnapshot snap;
  snap.direction = VdbDirection::Download;
  snap.jobId = 42;
  snap.concurrency = 4;
  snap.total = 2; snap.completed = 1; snap.succeeded = 1; snap.elapsedMs = 1500;
  snap.items = {
      {"r1", "井头 A1", "VDB_1", VdbBatchPhase::Succeeded, 100, 100, 50, 800, 200, 120, 1170, {}},
      {"r2", "测井 B2", "VDB_5", VdbBatchPhase::Transferring, 50, 100, 40, 600, 1200, -1, 1500, {}},
  };
  dl.applySnapshot(snap);
  auto *table = dl.findChild<QTableWidget *>("vdbBatchTable");
  QVERIFY(table && table->columnCount() == 7 && table->rowCount() == 2);
  QCOMPARE(table->item(0, 2)->text(), QStringLiteral("50 ms"));
  QCOMPARE(table->item(0, 3)->text(), QStringLiteral("800 ms"));
  QCOMPARE(table->item(1, 1)->text(), QStringLiteral("下载文件中 (50.0%, 1.2 s)"));
  QCOMPARE(table->item(1, 5)->text(), QStringLiteral("—"));
  QVERIFY(dl.findChild<QLabel *>("vdbBatchPhaseStrip")->text().contains(QStringLiteral("并发线程：4")));
  QVERIFY(dl.findChild<QLabel *>("vdbBatchPhaseStrip")->text().contains(QStringLiteral("总下载数：2 条")));
  QVERIFY(dl.findChild<QLabel *>("vdbBatchSummary")->text().contains(QStringLiteral("1/2")));
  auto *btn = dl.findChild<QPushButton *>("vdbBatchActionButton");
  QVERIFY(btn && btn->text() == QStringLiteral("取消"));
  btn->click();
  QCOMPARE(dlCancel.size(), 1);
  QCOMPARE(dlCancel.first().at(0).toLongLong(), qint64(42));
  snap.finished = true; snap.completed = 2; snap.failed = 1; snap.items[1].phase = VdbBatchPhase::Failed;
  dl.applySnapshot(snap);
  QCOMPARE(btn->text(), QStringLiteral("确定"));
  QVERIFY(dl.findChild<QLabel *>("vdbBatchSummary")->text().contains(QStringLiteral("失败 1")));

  VdbBatchProgressDialog ul(VdbDirection::Upload);
  snap.direction = VdbDirection::Upload;
  snap.finished = false; snap.completed = 0; snap.succeeded = 0; snap.failed = 0; snap.pendingReview = 1;
  snap.items = {{"t1", "A1 VDB_1", "VDB_1", VdbBatchPhase::NeedsReview, 0, 0, 30, -1, 120, -1, 150, "lost"},
                {"t2", "A1 VDB_3", "VDB_3", VdbBatchPhase::Converting, 0, 0, 30, 500, 90, -1, 620, {}}};
  ul.applySnapshot(snap);
  QCOMPARE(ul.findChild<QTableWidget *>("vdbBatchTable")->columnCount(), 6);
  QVERIFY(ul.findChild<QLabel *>("vdbBatchPhaseStrip")->text().contains(QStringLiteral("总上传数：2 条")));
  QVERIFY(ul.findChild<QLabel *>("vdbBatchSummary")->text().contains(QStringLiteral("待复核 1")));
  QCOMPARE(ul.findChild<QTableWidget *>("vdbBatchTable")->item(1, 1)->text(), QStringLiteral("服务端入库中 (500 ms)"));
  // 结束后再复用为新作业：按钮复位为「取消」
  snap.finished = true; ul.applySnapshot(snap);
  QCOMPARE(ul.findChild<QPushButton *>("vdbBatchActionButton")->text(), QStringLiteral("确定"));
  snap.finished = false; ul.applySnapshot(snap);
  QCOMPARE(ul.findChild<QPushButton *>("vdbBatchActionButton")->text(), QStringLiteral("取消"));
}

PALEO_QTEST_MAIN( TestVdbUploadPage )
#include "tst_vdbuploadpage.moc"

// 层：测试壳
#include <QComboBox>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QScrollBar>
#include <QSignalSpy>
#include <QTableWidget>
#include <QTest>
#include <QTimer>
#include <QTreeWidget>

#include "../src/ui/vdb/vdbdownloadpage.h"
#include "../src/workflow/vdbexchangeworkflow.h"

Q_DECLARE_METATYPE(QVector<paleo::vdb::VdbResourceQuery>)

using namespace paleo::vdb;

namespace {
int dataIndex(const QComboBox *combo, const QVariant &data) {
  for (int i = 0; i < combo->count(); ++i)
    if (combo->itemData(i) == data) return i;
  return -1;
}

QTreeWidgetItem *findDataset(QTreeWidget *tree, const QString &code) {
  for (int i = 0; i < tree->topLevelItemCount(); ++i) {
    QTreeWidgetItem *group = tree->topLevelItem(i);
    if (group->data(0, Qt::UserRole).toString() == code) return group;
    for (int j = 0; j < group->childCount(); ++j)
      if (group->child(j)->data(0, Qt::UserRole).toString() == code) return group->child(j);
  }
  return nullptr;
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
  snapshot.packages.append({"PKG-1", QString(), "上传记录一"});
  snapshot.workAreas.append({"AREA-1", "AREA", "工区一"});
  snapshot.objects.append({"WELL-A", "WELL-A", "井 A"});
  snapshot.datasets.append({"T-W1", "VDB_1", "井头", "well", {}});
  snapshot.datasets.append({"T-W3", "VDB_3", "井分层", "well", {}});
  snapshot.datasets.append({"T-W4", "VDB_4", "井斜", "well", {}});
  snapshot.datasets.append({"T-B3", "VDB_3", "井分层", "wellbore", {}});
  snapshot.datasets.append({"T-X", "VDB_9999", "暂未支持", "well", {}});
  return snapshot;
}
}

class TestVdbDownloadPage : public QObject {
  Q_OBJECT
private slots:
  void statusColumnIsDashWithoutTransferRecord();
  void datasetTreeGroupsByObjectType();
  void filtersEmitOneQueryPerObjectType();
  void paginationDrivesTheQuery();
  void selectAllAndInvertSelection();
  void defaultOneWellborePerWell();
  void resultsExposeLocateAndFailureReason();
  void lastSelectionRestoredFromCatalog();
  void debounceIs300ms();
  void objectFilterSendsTheObjectName();
  void showErrorResetsThePager();
  void mergedPageTakesTheWidestQuery();
  // 布局（Task 7 离屏验收时看到的）：作为中央标签页的宽度下七列一次看全；窄的时候三栏上下排。
  void resourceTableFitsItsColumnsAtTheReferenceWidth();
  void narrowPagesStackTheirColumns();
  void emptyStateIsNotClippedWhenNarrow();
};

void TestVdbDownloadPage::statusColumnIsDashWithoutTransferRecord() {
  VdbDownloadPage page;
  page.setResources({resource("r1", "VDB_1", "WELL-A", "well")});
  auto *table = page.findChild<QTableWidget *>("vdbResourceTable");
  QVERIFY(table);
  QCOMPARE(table->item(0, 5)->text(), QStringLiteral("—"));
  VdbTransferRecord imported; // 状态列取自传输记录
  imported.resourceId = "r1";
  imported.stage = VdbTransferStage::Imported;
  page.setTransfers({imported});
  QCOMPARE(table->item(0, 5)->text(), QStringLiteral("已导入"));
}

void TestVdbDownloadPage::datasetTreeGroupsByObjectType() {
  VdbDownloadPage page;
  page.setCatalog(catalog());
  auto *tree = page.findChild<QTreeWidget *>("vdbDatasetTree");
  QVERIFY(tree);
  QCOMPARE(tree->topLevelItemCount(), 3); // well、wellbore、平台未授权
  auto *well = tree->topLevelItem(0);
  auto *wellbore = tree->topLevelItem(1);
  QCOMPARE(well->text(0), QStringLiteral("well"));
  QCOMPARE(wellbore->text(0), QStringLiteral("wellbore"));
  QCOMPARE(well->childCount(), 4);
  QCOMPARE(wellbore->childCount(), 1);
  QCOMPARE(findDataset(tree, "VDB_1")->checkState(0), Qt::Checked);
  QCOMPARE(findDataset(tree, "VDB_3")->checkState(0), Qt::Checked);
  QCOMPARE(findDataset(tree, "VDB_4")->checkState(0), Qt::Checked);
  QCOMPARE(findDataset(tree, "VDB_5")->checkState(0), Qt::Unchecked);
  QVERIFY(findDataset(tree, "VDB_9999")->toolTip(0).contains(QStringLiteral("本期暂不支持")));
  QVERIFY(findDataset(tree, "VDB_16")->toolTip(0).contains(QStringLiteral("平台未授权")));
  well->setCheckState(0, Qt::Unchecked);
  QCOMPARE(findDataset(tree, "VDB_1")->checkState(0), Qt::Unchecked);
  QCOMPARE(findDataset(tree, "VDB_3")->checkState(0), Qt::Unchecked);
}

void TestVdbDownloadPage::filtersEmitOneQueryPerObjectType() {
  VdbDownloadPage page;
  QSignalSpy changed(&page, &VdbDownloadPage::filtersChanged);
  page.setCatalog(catalog());
  QTRY_COMPARE(changed.count(), 1); // 目录到了：防抖 300 毫秒后发第一轮
  auto queries = qvariant_cast<QVector<VdbResourceQuery>>(changed.last().at(0));
  QCOMPARE(queries.size(), 2);
  QCOMPARE(queries[0].bot, QStringLiteral("well"));
  QCOMPARE(queries[0].typeIds, QStringList({"T-W1", "T-W3", "T-W4"}));
  QCOMPARE(queries[1].bot, QStringLiteral("wellbore"));
  QCOMPARE(queries[1].typeIds, QStringList({"T-B3"}));
  for (const auto &query : queries) {
    QCOMPARE(query.current, 1);
    QCOMPARE(query.size, 100);
  }
  auto *tree = page.findChild<QTreeWidget *>("vdbDatasetTree");
  QVERIFY(tree);
  tree->topLevelItem(0)->setCheckState(0, Qt::Unchecked);
  tree->topLevelItem(1)->setCheckState(0, Qt::Unchecked);
  QTRY_COMPARE(changed.count(), 2);
  queries = qvariant_cast<QVector<VdbResourceQuery>>(changed.last().at(0));
  QVERIFY(queries.isEmpty());
}

void TestVdbDownloadPage::paginationDrivesTheQuery() {
  VdbDownloadPage page;
  QSignalSpy changed(&page, &VdbDownloadPage::filtersChanged);
  page.setCatalog(catalog());
  QTRY_COMPARE(changed.count(), 1);
  QVector<VdbResource> rows;
  for (int i = 0; i < 100; ++i) rows.append(resource(QString("r%1").arg(i), "VDB_1", "WELL-A", "well"));
  page.setResources(rows, 234);
  auto *previous = page.findChild<QPushButton *>("vdbPreviousPage");
  auto *next = page.findChild<QPushButton *>("vdbNextPage");
  auto *label = page.findChild<QLabel *>("vdbPageLabel");
  QVERIFY(previous && next && label);
  QVERIFY(!previous->isEnabled());
  QVERIFY(next->isEnabled());
  QVERIFY(label->text().contains("1/3"));
  next->click(); // 翻页立即发
  QCOMPARE(changed.count(), 2);
  QCOMPARE(qvariant_cast<QVector<VdbResourceQuery>>(changed.last().at(0)).front().current, 2);
  page.findChild<QLineEdit *>("vdbSearch")->setText("new");
  QTRY_COMPARE(changed.count(), 3); // 关键字：防抖后回到第 1 页
  QCOMPARE(qvariant_cast<QVector<VdbResourceQuery>>(changed.last().at(0)).front().current, 1);
  page.setResources({rows.front()}, 1);
  QVERIFY(!previous->isEnabled() && !next->isEnabled());
  page.setResources(rows, -1);
  QVERIFY(next->isEnabled());
}

void TestVdbDownloadPage::selectAllAndInvertSelection() {
  VdbDownloadPage page;
  page.setResources({resource("r1", "VDB_1", "W1", "well"), resource("r2", "VDB_1", "W2", "well"),
                     resource("r3", "VDB_1", "W3", "well")}, 3);
  auto *all = page.findChild<QPushButton *>("vdbSelectAll");
  auto *invert = page.findChild<QPushButton *>("vdbInvertSelection");
  QVERIFY(all && invert);
  all->click();
  QCOMPARE(page.selectedResources().size(), 3);
  invert->click();
  QCOMPARE(page.selectedResources().size(), 0);
  QCOMPARE(page.findChild<QLabel *>("vdbSelectionBadge")->text(), QStringLiteral("已选 0 项"));
}

void TestVdbDownloadPage::defaultOneWellborePerWell() {
  VdbDownloadPage page;
  page.setCatalog(catalog());
  auto *object = page.findChild<QComboBox *>("vdbObjectFilter");
  QVERIFY(object);
  object->setCurrentIndex(dataIndex(object, QStringLiteral("井 A"))); // 对象筛选用的是对象名称
  page.setResources({resource("r1", "VDB_1", "WELL-A-WB1", "wellbore"),
                     resource("r2", "VDB_1", "WELL-A-WB2", "wellbore"),
                     resource("r3", "VDB_3", "WELL-A-WB1", "wellbore"),
                     resource("r4", "VDB_3", "WELL-A-WB2", "wellbore")}, 4);
  QCOMPARE(page.selectedResources().size(), 2);
  auto *table = page.findChild<QTableWidget *>("vdbResourceTable");
  QVERIFY(table);
  table->item(1, 0)->setCheckState(Qt::Checked);
  QVERIFY(!page.findChild<QLabel *>("vdbSelectionWarning")->isHidden());

  object->setCurrentIndex(dataIndex(object, QString()));
  page.setResources({resource("r5", "VDB_1", "WELL-B-WB1", "wellbore"),
                     resource("r6", "VDB_1", "WELL-B-WB2", "wellbore")}, 2);
  QCOMPARE(page.selectedResources().size(), 0);
}

void TestVdbDownloadPage::resultsExposeLocateAndFailureReason() {
  VdbDownloadPage page;
  page.setResources({resource("r1", "VDB_1", "W1", "well"), resource("r2", "VDB_1", "W2", "well"),
                     resource("r3", "VDB_1", "W3", "well"), resource("r4", "VDB_1", "W4", "well")}, 4);
  VdbDownloadResult imported, existing, failed, cancelled;
  imported.resourceId = "r1"; imported.outcome = VdbDownloadOutcome::Imported; imported.assetId = "asset-1";
  existing.resourceId = "r2"; existing.outcome = VdbDownloadOutcome::AlreadyInProject; existing.assetId = "asset-2";
  failed.resourceId = "r3"; failed.outcome = VdbDownloadOutcome::Failed; failed.message = "platform said no";
  cancelled.resourceId = "r4"; cancelled.outcome = VdbDownloadOutcome::Cancelled;
  QSignalSpy located(&page, &VdbDownloadPage::locateRequested);
  page.setResults({imported, existing, failed, cancelled});
  auto *table = page.findChild<QTableWidget *>("vdbResourceTable");
  QVERIFY(table);
  QCOMPARE(table->item(0, 5)->text(), QStringLiteral("已导入"));
  QCOMPARE(table->item(1, 5)->text(), QStringLiteral("工程中已存在"));
  QCOMPARE(table->item(2, 5)->text(), QStringLiteral("失败"));
  QCOMPARE(table->item(2, 5)->toolTip(), QStringLiteral("platform said no"));
  QCOMPARE(table->item(3, 5)->text(), QStringLiteral("已取消"));
  auto *locate = qobject_cast<QPushButton *>(table->cellWidget(0, 6));
  QVERIFY(locate && locate->isEnabled());
  locate->click();
  QCOMPARE(located.count(), 1);
  QCOMPARE(located.last().at(0).toString(), QStringLiteral("asset-1"));
  auto *failedLocate = qobject_cast<QPushButton *>(table->cellWidget(2, 6));
  QVERIFY(failedLocate && !failedLocate->isEnabled());
}

void TestVdbDownloadPage::lastSelectionRestoredFromCatalog() {
  VdbDownloadPage page;
  auto snapshot = catalog();
  snapshot.lastSelection = {"SRC", "PKG-1", "AREA-1", "井 A"};
  page.setCatalog(snapshot);
  QCOMPARE(page.findChild<QComboBox *>("vdbSourceFilter")->currentData().toString(), QStringLiteral("SRC"));
  QCOMPARE(page.findChild<QComboBox *>("vdbPackageFilter")->currentData().toString(), QStringLiteral("PKG-1"));
  QCOMPARE(page.findChild<QComboBox *>("vdbWorkAreaFilter")->currentData().toString(), QStringLiteral("AREA-1"));
  QCOMPARE(page.findChild<QComboBox *>("vdbObjectFilter")->currentData().toString(), QStringLiteral("井 A"));
}

void TestVdbDownloadPage::debounceIs300ms() {
  VdbDownloadPage page;
  auto *timer = page.findChild<QTimer *>("vdbFilterDebounce");
  QVERIFY(timer);
  QCOMPARE(timer->interval(), 300);
}

// 资源列表按对象名称（资源的 bo）匹配 bos；平台内部 id 拿去筛会一条都筛不到。
void TestVdbDownloadPage::objectFilterSendsTheObjectName() {
  VdbDownloadPage page;
  auto snapshot = catalog();
  snapshot.objects = {{"obj-9f", "W1", "WELL-A"}}; // 平台内部 id、代码、名称各不相同
  QSignalSpy changed(&page, &VdbDownloadPage::filtersChanged);
  page.setCatalog(snapshot);
  QTRY_COMPARE(changed.count(), 1);
  auto *object = page.findChild<QComboBox *>("vdbObjectFilter");
  QVERIFY(object);
  QCOMPARE(object->findData("obj-9f"), -1);
  const int index = object->findData("WELL-A");
  QVERIFY(index >= 0);
  object->setCurrentIndex(index);
  QTRY_COMPARE(changed.count(), 2);
  const auto queries = qvariant_cast<QVector<VdbResourceQuery>>(changed.last().at(0));
  QVERIFY(!queries.isEmpty());
  for (const auto &query : queries) QCOMPARE(query.bos, QStringList({"WELL-A"}));
}

// 查询失败后资源表是空的：分页器不能还停在出错前的那一页、那一套页数。
void TestVdbDownloadPage::showErrorResetsThePager() {
  VdbDownloadPage page;
  QVector<VdbResource> rows;
  for (int i = 0; i < 100; ++i) rows.append(resource(QString("r%1").arg(i), "VDB_1", "WELL-A", "well"));
  page.setResources(rows, 450);
  auto *previous = page.findChild<QPushButton *>("vdbPreviousPage");
  auto *next = page.findChild<QPushButton *>("vdbNextPage");
  auto *label = page.findChild<QLabel *>("vdbPageLabel");
  QVERIFY(previous && next && label);
  next->click();
  next->click();
  QVERIFY(label->text().contains("3/5"));
  page.showError(QStringLiteral("平台处理失败")); // 翻到第 3 页后这一页查询失败
  QCOMPARE(label->text(), QStringLiteral("第 1 页"));
  QVERIFY(!previous->isEnabled());
  QVERIFY(!next->isEnabled());
}

// 一轮里有多个对象类型时各查各的第 N 页：合并后的页数取最大的那个，不是把总数加起来算。
// 平台没给总数时，只要有一个查询的页是满的就还有下一页。
void TestVdbDownloadPage::mergedPageTakesTheWidestQuery() {
  VdbDownloadPage page;
  QVector<VdbResource> rows;
  for (int i = 0; i < 140; ++i) rows.append(resource(QString("r%1").arg(i), "VDB_1", "WELL-A", "well"));
  auto *previous = page.findChild<QPushButton *>("vdbPreviousPage");
  auto *next = page.findChild<QPushButton *>("vdbNextPage");
  auto *label = page.findChild<QLabel *>("vdbPageLabel");
  QVERIFY(previous && next && label);
  VdbDownloadPage::Page merged;
  merged.rows = rows;
  merged.pageCount = 1; // 60 + 80 = 140 行，但两个查询都只有 1 页
  page.setResources(merged);
  QVERIFY(label->text().contains("1/1"));
  QVERIFY(!next->isEnabled());
  merged.pageCount = 0; // 总数未知
  merged.mayHaveMore = true; // …但有一个查询的页是满的
  page.setResources(merged);
  QCOMPARE(label->text(), QStringLiteral("第 1 页"));
  QVERIFY(next->isEnabled());
  merged.pageCount = 3;
  merged.mayHaveMore = false;
  page.setResources(merged);
  QVERIFY(label->text().contains("1/3"));
  QVERIFY(next->isEnabled());
  QVERIFY(!previous->isEnabled());
}

// 面板是中央标签页：1600 宽的窗口里下载页约 1370 宽，资源清单那一栏约 780。这个宽度下七列要一次看全——
// 不出横向滚动条，「状态」「定位」都在可视区里，名称列拿剩余的宽度。离屏验收时看到的是反过来的：
// 勾选列占了缺省的 100，名称列被挤到最小，状态列露一半，定位列在滚动条后面。
void TestVdbDownloadPage::resourceTableFitsItsColumnsAtTheReferenceWidth() {
  VdbDownloadPage page;
  page.setResources({resource("r1", "VDB_1", "SYN-01", "well"),
                     resource("r2", "VDB_3", "SYN-01-SIDE-FULL", "wellbore"),
                     resource("r3", "VDB_16", "SYN-01", "well")});
  page.resize(1370, 800);
  page.show();
  QTest::qWait(50);
  auto *table = page.findChild<QTableWidget *>("vdbResourceTable");
  QVERIFY(table);
  QCOMPARE(table->horizontalScrollBar()->maximum(), 0);
  QVERIFY2(table->columnViewportPosition(6) + table->columnWidth(6) <= table->viewport()->width(),
           "「定位」列在可视区里");
  QVERIFY2(table->columnWidth(1) >= 220, "名称列拿剩余的宽度");
  QVERIFY2(table->columnWidth(0) <= 44, "勾选列只放一个复选框");
}

// 没有工程时面板是右侧的普通停靠栏，停靠管理器只给它三百多像素宽。宽的时候三栏并排、操作条一行；
// 窄的时候筛选、数据集、资源清单上下排，按钮折到第二行，整页放得下、不出横向滚动条；来回切不乱。
void TestVdbDownloadPage::narrowPagesStackTheirColumns() {
  VdbDownloadPage page;
  page.setCatalog(catalog());
  page.resize(1370, 800);
  page.show();
  QTest::qWait(50);
  auto *filters = page.findChild<QWidget *>("vdbFilters");
  auto *datasets = page.findChild<QWidget *>("vdbDatasetColumn");
  auto *results = page.findChild<QWidget *>("vdbResults");
  auto *buttons = page.findChild<QWidget *>("vdbActionButtons");
  auto *targetCrs = page.findChild<QComboBox *>("vdbTargetCrs");
  QVERIFY(filters && datasets && results && buttons && targetCrs);
  QCOMPARE(datasets->y(), filters->y());
  QCOMPARE(results->y(), filters->y());

  page.resize(340, 700);
  QTest::qWait(50);
  QVERIFY2(page.minimumSizeHint().width() <= 340, "窄页面要放得下，不靠横向滚动");
  QVERIFY2(datasets->y() >= filters->geometry().bottom(), "数据集挪到筛选下面");
  QVERIFY2(results->y() >= datasets->geometry().bottom(), "资源清单在最下面");
  QVERIFY2(buttons->y() > targetCrs->geometry().bottom(), "按钮折到第二行");

  page.resize(1370, 800);
  QTest::qWait(50);
  QCOMPARE(datasets->y(), filters->y());
  QCOMPARE(results->y(), filters->y());
}

// 空清单的说明是折行文字：窄停靠栏里行数变多，高度要跟着给够，不能裁。
void TestVdbDownloadPage::emptyStateIsNotClippedWhenNarrow() {
  VdbDownloadPage page;
  page.resize(300, 500);
  page.show();
  QTRY_VERIFY(page.isVisible());
  auto *empty = page.findChild<QLabel *>("vdbEmptyState");
  QVERIFY(empty && !empty->text().isEmpty());
  QVERIFY2(empty->height() >= empty->heightForWidth(empty->width()), "空清单的说明被裁");
}

QTEST_MAIN(TestVdbDownloadPage)
#include "tst_vdbdownloadpage.moc"

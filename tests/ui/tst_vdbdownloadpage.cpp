// 层：测试壳
#include "../support/paleo_qtest_batch.h"
#include <QCheckBox>
#include <QComboBox>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QProgressBar>
#include <QPushButton>
#include <QScrollBar>
#include <QSignalSpy>
#include <QTableWidget>
#include <QTest>
#include <QTimer>
#include <QTreeWidget>

#include "../src/ui/vdb/vdbdownloadpage.h"
#include "../src/ui/vdb/vdbwidgets.h"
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
    if (group->data(0, Qt::UserRole + 1).toString() == code ||
        group->data(0, Qt::UserRole).toString() == code)
      return group;
    for (int j = 0; j < group->childCount(); ++j) {
      QTreeWidgetItem *leaf = group->child(j);
      if (leaf->data(0, Qt::UserRole + 1).toString() == code ||
          leaf->data(0, Qt::UserRole).toString() == code)
        return leaf;
    }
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
  snapshot.packages.append({"PKG-1", "上传记录一", "SRC", "1.0", "2026-12-01", "tester"});
  snapshot.packagesTotal = 1;
  snapshot.projects.append({"AREA-1", "工区一", "tester"});
  snapshot.workAreas.append({"AREA-1", "AREA", "工区一"});
  snapshot.objects.append({"WELL-A", "WELL-A", "井 A"});
  snapshot.objects.append({"WELL-B", "WELL-B", "井 B"});
  snapshot.coordinateSystems.append({"EPSG:32650", "WGS 84 / UTM zone 50N", QString()});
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
  void packageTablePaginatesAt15AndAutoSelectsRow0();
  void hasNoCrsUiAndFollowsProjectCrs();
  void downloadProgressShowsBarAndCount();
};

void TestVdbDownloadPage::statusColumnIsDashWithoutTransferRecord() {
  VdbDownloadPage page;
  page.setResources({resource("r1", "VDB_1", "WELL-A", "well")});
  auto *table = page.findChild<QTableWidget *>("vdbResourceTable");
  QVERIFY(table);
  QCOMPARE(table->item(0, 7)->text(), QStringLiteral("未下载"));
  VdbTransferRecord imported; // 状态列取自传输记录
  imported.resourceId = "r1";
  imported.stage = VdbTransferStage::Imported;
  page.setTransfers({imported});
  QCOMPARE(table->item(0, 7)->text(), QStringLiteral("已导入"));
}

void TestVdbDownloadPage::datasetTreeGroupsByObjectType() {
  VdbDownloadPage page;
  page.setCatalog(catalog());
  auto *tree = page.findChild<QTreeWidget *>("vdbDatasetTree");
  QVERIFY(tree);
  QCOMPARE(tree->topLevelItemCount(), 2); // 井筒信息、其他数据
  QTreeWidgetItem *wellGroup = nullptr;
  for (int i = 0; i < tree->topLevelItemCount(); ++i) {
    if (tree->topLevelItem(i)->text(0) == QStringLiteral("井筒信息")) wellGroup = tree->topLevelItem(i);
  }
  QVERIFY(wellGroup);
  QCOMPARE(wellGroup->childCount(), 4);
  QCOMPARE(findDataset(tree, "VDB_1")->checkState(0), Qt::Checked);
  QCOMPARE(findDataset(tree, "VDB_3")->checkState(0), Qt::Checked);
  QCOMPARE(findDataset(tree, "VDB_4")->checkState(0), Qt::Checked);
  QCOMPARE(findDataset(tree, "VDB_9999")->checkState(0), Qt::Unchecked);
  QVERIFY(findDataset(tree, "VDB_9999")->toolTip(0).contains(QStringLiteral("VDB_9999")));
  auto *selectAll = page.findChild<QCheckBox *>("vdbSelectAllDatasets");
  QVERIFY(selectAll);
  QCOMPARE(selectAll->checkState(), Qt::PartiallyChecked);
  selectAll->click();
  QCOMPARE(selectAll->checkState(), Qt::Checked);
  QCOMPARE(findDataset(tree, "VDB_9999")->checkState(0), Qt::Checked);
  selectAll->click();
  QCOMPARE(selectAll->checkState(), Qt::Unchecked);
  QCOMPARE(findDataset(tree, "VDB_1")->checkState(0), Qt::Unchecked);
  selectAll->click();
  QCOMPARE(selectAll->checkState(), Qt::Checked);
  wellGroup->setCheckState(0, Qt::Unchecked);
  QCOMPARE(findDataset(tree, "VDB_1")->checkState(0), Qt::Unchecked);
  QCOMPARE(findDataset(tree, "VDB_3")->checkState(0), Qt::Unchecked);
}

void TestVdbDownloadPage::filtersEmitOneQueryPerObjectType() {
  VdbDownloadPage page;
  QSignalSpy changed(&page, &VdbDownloadPage::filtersChanged);
  page.setCatalog(catalog());
  QTRY_COMPARE(changed.count(), 1);
  auto queries = qvariant_cast<QVector<VdbResourceQuery>>(changed.last().at(0));
  QCOMPARE(queries.size(), 2);
  QCOMPARE(queries[0].bot, QStringLiteral("well"));
  QCOMPARE(queries[0].typeIds, QStringList({"T-W1", "T-W3", "T-W4"}));
  QCOMPARE(queries[1].bot, QStringLiteral("wellbore"));
  QCOMPARE(queries[1].typeIds, QStringList({"T-B3"}));
  for (const auto &query : queries) {
    QCOMPARE(query.current, 1);
    QCOMPARE(query.size, kVdbPageSize);
  }
  auto *tree = page.findChild<QTreeWidget *>("vdbDatasetTree");
  QVERIFY(tree);
  for (int i = 0; i < tree->topLevelItemCount(); ++i)
    tree->topLevelItem(i)->setCheckState(0, Qt::Unchecked);
  QTRY_COMPARE(changed.count(), 2);
  queries = qvariant_cast<QVector<VdbResourceQuery>>(changed.last().at(0));
  QVERIFY(queries.isEmpty());
}

void TestVdbDownloadPage::paginationDrivesTheQuery() {
  VdbDownloadPage page;
  page.setConnected(true);
  QSignalSpy changed(&page, &VdbDownloadPage::filtersChanged);
  page.setCatalog(catalog());
  QTRY_COMPARE(changed.count(), 1);
  QVector<VdbResource> rows;
  for (int i = 0; i < 15; ++i) rows.append(resource(QString("r%1").arg(i), "VDB_1", "WELL-A", "well"));
  page.setResources(rows, 45);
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
  page.findChild<QPushButton *>("vdbSearchButton")->click();
  QTRY_COMPARE(changed.count(), 3); // 关键字：点搜索后回到第 1 页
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
  auto *clear = page.findChild<QPushButton *>("vdbClearSelectionButton");
  QVERIFY(all && clear);
  QCOMPARE(page.selectedResources().size(), 3);
  clear->click();
  QCOMPARE(page.selectedResources().size(), 0);
  QCOMPARE(page.findChild<QLabel *>("vdbSelectionBadge")->text(), QStringLiteral("已选 0 条"));
  all->click();
  QCOMPARE(page.selectedResources().size(), 3);
  QCOMPARE(page.findChild<QLabel *>("vdbSelectionBadge")->text(), QStringLiteral("已选 3 条"));
}

void TestVdbDownloadPage::defaultOneWellborePerWell() {
  VdbDownloadPage page;
  page.setCatalog(catalog());
  auto *object = page.findChild<VdbCheckableComboBox *>("vdbObjectFilter");
  QVERIFY(object);
  QVERIFY(object->allSelected());
  object->setSelectedValues({QStringLiteral("井 A")});
  QCOMPARE(object->selectedValues(), QStringList{QStringLiteral("井 A")});
  page.setResources({resource("r1", "VDB_1", "WELL-A-WB1", "wellbore"),
                     resource("r2", "VDB_1", "WELL-A-WB2", "wellbore"),
                     resource("r3", "VDB_3", "WELL-A-WB1", "wellbore"),
                     resource("r4", "VDB_3", "WELL-A-WB2", "wellbore")}, 4);
  QCOMPARE(page.selectedResources().size(), 4);
  auto *table = page.findChild<QTableWidget *>("vdbResourceTable");
  QVERIFY(table);
  table->item(1, 0)->setCheckState(Qt::Unchecked);
  QCOMPARE(page.selectedResources().size(), 3);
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
  QCOMPARE(table->item(0, 7)->text(), QStringLiteral("已导入"));
  QCOMPARE(table->item(1, 7)->text(), QStringLiteral("工程中已存在"));
  QCOMPARE(table->item(2, 7)->text(), QStringLiteral("失败"));
  QCOMPARE(table->item(2, 7)->toolTip(), QStringLiteral("platform said no"));
  QCOMPARE(table->item(3, 7)->text(), QStringLiteral("已取消"));
  auto *locate = qobject_cast<QPushButton *>(table->cellWidget(0, 8));
  QVERIFY(locate && locate->isEnabled());
  locate->click();
  QCOMPARE(located.count(), 1);
  QCOMPARE(located.last().at(0).toString(), QStringLiteral("asset-1"));
  auto *failedLocate = qobject_cast<QPushButton *>(table->cellWidget(2, 8));
  QVERIFY(failedLocate && !failedLocate->isEnabled());
}

void TestVdbDownloadPage::lastSelectionRestoredFromCatalog() {
  VdbDownloadPage page;
  auto snapshot = catalog();
  snapshot.packages.prepend({"PKG-0", "记录零", "SRC", "1.0", "u0", "2026-11-30"});
  snapshot.packagesTotal = 2;
  snapshot.lastSelection = {"SRC", "PKG-1", "AREA-1", "井 A", "EPSG:32650", {"T-W1"}};
  page.setCatalog(snapshot);
  QCOMPARE(page.findChild<QComboBox *>("vdbSourceFilter")->currentData().toString(), QStringLiteral("SRC"));
  QCOMPARE(page.currentPackageId(), QStringLiteral("PKG-1"));
  QVERIFY(!page.findChild<QComboBox *>("vdbTargetCrs"));
  QVERIFY(!page.findChild<QLineEdit *>("vdbCrsSearch"));
  QVERIFY(!page.findChild<QCheckBox *>("vdbCrsByCode"));
  auto *tree = page.findChild<QTreeWidget *>("vdbDatasetTree");
  QCOMPARE(findDataset(tree, "VDB_1")->checkState(0), Qt::Checked);
  QCOMPARE(findDataset(tree, "VDB_3")->checkState(0), Qt::Unchecked);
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
  snapshot.objects = {{"obj-9f", "W1", "WELL-A"}, {"obj-8e", "W2", "WELL-B"}}; // 平台内部 id、代码、名称各不相同
  QSignalSpy changed(&page, &VdbDownloadPage::filtersChanged);
  page.setCatalog(snapshot);
  QTRY_COMPARE(changed.count(), 1);
  auto *object = page.findChild<VdbCheckableComboBox *>("vdbObjectFilter");
  QVERIFY(object);
  object->setSelectedValues({QStringLiteral("WELL-A")});
  QTRY_COMPARE(changed.count(), 2);
  const auto queries = qvariant_cast<QVector<VdbResourceQuery>>(changed.last().at(0));
  QVERIFY(!queries.isEmpty());
  for (const auto &query : queries) QCOMPARE(query.bos, QStringList({"WELL-A"}));
}

// 查询失败后资源表是空的：分页器不能还停在出错前的那一页、那一套页数。
void TestVdbDownloadPage::showErrorResetsThePager() {
  VdbDownloadPage page;
  page.setConnected(true);
  page.setCatalog(catalog());
  QVector<VdbResource> rows;
  for (int i = 0; i < 15; ++i) rows.append(resource(QString("r%1").arg(i), "VDB_1", "WELL-A", "well"));
  page.setResources(rows, 75);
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
  page.setConnected(true);
  QVector<VdbResource> rows;
  for (int i = 0; i < 15; ++i) rows.append(resource(QString("r%1").arg(i), "VDB_1", "WELL-A", "well"));
  auto *previous = page.findChild<QPushButton *>("vdbPreviousPage");
  auto *next = page.findChild<QPushButton *>("vdbNextPage");
  auto *label = page.findChild<QLabel *>("vdbPageLabel");
  QVERIFY(previous && next && label);
  VdbDownloadPage::Page merged;
  merged.rows = rows;
  merged.total = 42;
  merged.pageCount = 1;
  page.setResources(merged);
  QCOMPARE(page.findChild<QLabel *>("vdbResourceTotalLabel")->text(), QStringLiteral("共 42 条"));
  QVERIFY(label->text().contains("1/1"));
  QVERIFY(!next->isEnabled());
  merged.total = -1;
  merged.pageCount = 0; // 总数未知
  merged.mayHaveMore = true; // …但有一个查询的页是满的
  page.setResources(merged);
  QCOMPARE(page.findChild<QLabel *>("vdbResourceTotalLabel")->text(), QStringLiteral("共 15 条"));
  QCOMPARE(label->text(), QStringLiteral("第 1 页"));
  QVERIFY(next->isEnabled());
  merged.pageCount = 3;
  merged.mayHaveMore = false;
  page.setResources(merged);
  QVERIFY(label->text().contains("1/3"));
  QVERIFY(next->isEnabled());
  QVERIFY(!previous->isEnabled());
}

void TestVdbDownloadPage::resourceTableFitsItsColumnsAtTheReferenceWidth() {
  VdbDownloadPage page;
  page.setConnected(true);
  page.setResources({resource("r1", "VDB_1", "SYN-01", "well"),
                     resource("r2", "VDB_3", "SYN-01-SIDE-FULL", "wellbore"),
                     resource("r3", "VDB_16", "SYN-01", "well")});
  page.resize(1370, 800);
  page.show();
  QTest::qWait(50);
  auto *table = page.findChild<QTableWidget *>("vdbResourceTable");
  QVERIFY(table);
  QTRY_COMPARE(table->horizontalScrollBar()->maximum(), 0);
  QVERIFY2(table->columnViewportPosition(8) + table->columnWidth(8) <= table->viewport()->width(),
           "「定位」列在可视区里");
  QVERIFY2(table->columnWidth(1) >= 160, "名称列拿剩余的宽度");
  QVERIFY2(table->columnWidth(0) <= 44, "勾选列只放一个复选框");
}

void TestVdbDownloadPage::narrowPagesStackTheirColumns() {
  VdbDownloadPage page;
  page.setCatalog(catalog());
  page.resize(1370, 800);
  page.show();
  QTest::qWait(50);
  auto *pkgPane = page.findChild<QWidget *>("vdbPackagePane");
  auto *datasets = page.findChild<QWidget *>("vdbDatasetColumn");
  auto *resultsArea = page.findChild<QWidget *>("vdbResultsArea");
  auto *selectAll = page.findChild<QPushButton *>("vdbSelectAll");
  auto *download = page.findChild<QPushButton *>("vdbDownloadButton");
  QVERIFY(pkgPane && datasets && resultsArea && selectAll && download);
  QCOMPARE(datasets->y(), pkgPane->y());
  QCOMPARE(resultsArea->y(), pkgPane->y());

  page.resize(340, 700);
  QTest::qWait(50);
  QVERIFY2(page.minimumSizeHint().width() <= 340, "窄页面要放得下，不靠横向滚动");
  QVERIFY2(datasets->y() >= pkgPane->geometry().bottom(), "数据集挪到上传记录下面");
  QVERIFY2(resultsArea->y() >= datasets->geometry().bottom(), "资源清单在最下面");
  QVERIFY2(download->y() > selectAll->geometry().bottom(), "按钮折到第二行");

  page.resize(1370, 800);
  QTest::qWait(50);
  QCOMPARE(datasets->y(), pkgPane->y());
  QCOMPARE(resultsArea->y(), pkgPane->y());
}

void TestVdbDownloadPage::emptyStateIsNotClippedWhenNarrow() {
  VdbDownloadPage page;
  page.resize(300, 500);
  page.show();
  QTRY_VERIFY(page.isVisible());
  auto *empty = page.findChild<QLabel *>("vdbEmptyState");
  QVERIFY(empty && !empty->text().isEmpty());
  QVERIFY2(empty->height() >= empty->heightForWidth(empty->width()), "空清单的说明被裁");
}

void TestVdbDownloadPage::packageTablePaginatesAt15AndAutoSelectsRow0() {
  VdbDownloadPage page;
  page.setConnected(true);
  QSignalSpy pkgReq(&page, &VdbDownloadPage::packagesRequested);
  QSignalSpy pkgSel(&page, &VdbDownloadPage::packageSelected);
  QVector<VdbPackage> pkgs;
  for (int i = 0; i < 15; ++i)
    pkgs.append({QStringLiteral("PKG-%1").arg(i), QStringLiteral("记录%1").arg(i), "GeoScope", "4.0.1", "u1", "2026-12-01"});
  page.setPackages(pkgs, 32, 1, 15, true);
  QCOMPARE(page.currentPackageId(), QStringLiteral("PKG-0"));
  QCOMPARE(pkgSel.count(), 1);
  QCOMPARE(pkgSel.first().at(0).toString(), QStringLiteral("PKG-0"));
  QCOMPARE(page.findChild<QLabel *>("vdbPackagePageLabel")->text(), QStringLiteral("1/3"));
  page.findChild<QPushButton *>("vdbPackageNext")->click();
  QCOMPARE(pkgReq.count(), 1);
  QCOMPARE(pkgReq.last().at(0).toInt(), 2);
  QCOMPARE(pkgReq.last().at(1).toInt(), 15);
}

void TestVdbDownloadPage::hasNoCrsUiAndFollowsProjectCrs() {
  VdbDownloadPage page;
  QVERIFY(!page.findChild<QComboBox *>("vdbTargetCrs"));
  QVERIFY(!page.findChild<QLineEdit *>("vdbCrsSearch"));
  QVERIFY(!page.findChild<QCheckBox *>("vdbCrsByCode"));
  page.setProjectOpen(true, false, QStringLiteral("EPSG:32650"));
  QVERIFY(page.targetCrs().isEmpty());
  page.setProjectOpen(true, true, QStringLiteral("32650"));
  QCOMPARE(page.targetCrs(), QStringLiteral("EPSG:32650"));
  page.setProjectOpen(false, true, QStringLiteral("EPSG:32650"));
  QVERIFY(page.targetCrs().isEmpty());
}

void TestVdbDownloadPage::downloadProgressShowsBarAndCount() {
  VdbDownloadPage page;
  page.show();
  page.setDownloadProgress(3, 5, 2, 1, QStringLiteral("正在导入"));
  auto *bar = page.findChild<QProgressBar *>("vdbDownloadProgress");
  QVERIFY(bar && bar->isVisible());
  QCOMPARE(bar->maximum(), 5);
  QCOMPARE(bar->value(), 3);
}

PALEO_QTEST_MAIN( TestVdbDownloadPage )
#include "tst_vdbdownloadpage.moc"

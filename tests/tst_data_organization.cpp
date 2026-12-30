// 层：测试壳
// 数据组织优化验证：零黑洞完整性不变量、effectiveType 覆写同步导航树、
// 数据基座 + 目录混合模式不退化、辅助资料空分支去噪、FilterDim::Source 与
// AssetGroupTree 新增分组维度（Source / OrganizeState）。

#include <QtTest>
#include <QDir>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QTemporaryDir>
#include <QTreeWidget>
#include <QTreeWidgetItem>
#include <QTreeWidgetItemIterator>
#include <paleo_data/service.h>

#include "../src/catalog/datacatalog.h"
#include "../src/io/areamodel.h"
#include "../src/io/dataimportservice.h"
#include "../src/services/previewdoc.h"
#include "../src/ui/pages/datalist.h"
#include "../src/ui/pages/dataops/dataopsfilter.h"
#include "../src/ui/pages/dataops/dataopsquery.h"
#include "../src/ui/pages/dataops/dataopstypes.h"
#include "../src/ui/pages/dataopsviews.h"
#include "../src/ui/pages/dataopspanelops.h"
#include "../src/ui/pages/pagepanels.h"
#include "helpers/dataopsfixture.h"

namespace {

using paleo::tests::dataops::DataOpsFixture;

void addTestAsset(DataCatalog *cat,
                  const QString &id,
                  const QString &type,
                  const QString &name,
                  const QString &stage = QStringLiteral("RAW"),
                  const QVariantMap &extra = {})
{
  CatalogAsset a;
  a.id = id;
  a.type = type;
  a.displayName = name;
  QVERIFY2(cat->addAsset(a), qPrintable(QStringLiteral("addAsset failed: %1").arg(id)));
  CatalogVersion v;
  v.id = id + QStringLiteral("-v1");
  v.assetId = id;
  v.versionNumber = 1;
  v.stage = stage;
  v.fileName = name;
  v.path = QStringLiteral("/tmp/") + name;
  v.managed = false;
  v.extra = extra;
  QVERIFY2(cat->addVersion(v), qPrintable(QStringLiteral("addVersion failed: %1").arg(id)));
}

QSet<QString> collectTreeAssetIds(QTreeWidget *tree)
{
  QSet<QString> ids;
  if (!tree)
    return ids;
  QTreeWidgetItemIterator it(tree);
  while (*it)
  {
    const QString id = (*it)->data(0, Qt::UserRole).toString();
    if (!id.isEmpty())
      ids.insert(id);
    ++it;
  }
  return ids;
}

QTreeWidgetItem *findItemBySub(QTreeWidget *tree, const QString &sub)
{
  if (!tree)
    return nullptr;
  QTreeWidgetItemIterator it(tree);
  while (*it)
  {
    if ((*it)->data(0, Qt::UserRole + 3).toString() == sub)
      return *it;
    ++it;
  }
  return nullptr;
}

QTreeWidgetItem *findTopByPrefix(QTreeWidget *tree, const QString &prefix)
{
  if (!tree)
    return nullptr;
  for (int i = 0; i < tree->topLevelItemCount(); ++i)
  {
    QTreeWidgetItem *it = tree->topLevelItem(i);
    if (it && it->text(0).startsWith(prefix))
      return it;
  }
  return nullptr;
}

QString parentTextForAsset(QTreeWidget *tree, const QString &assetId)
{
  if (!tree)
    return QString();
  QTreeWidgetItemIterator it(tree);
  while (*it)
  {
    if ((*it)->data(0, Qt::UserRole).toString() == assetId)
      return (*it)->parent() ? (*it)->parent()->text(0) : QString();
    ++it;
  }
  return QString();
}

} // namespace

class TestDataOrganization : public QObject
{
  Q_OBJECT

private slots:
  void standardTypeVocabularyAndLabels()
  {
    const QStringList vocab = paleo::dataops::standardChangeTypeVocabulary();
    QVERIFY(vocab.contains(QStringLiteral("well_stratification")));
    QVERIFY(vocab.contains(QStringLiteral("fault")));
    QVERIFY(vocab.contains(QStringLiteral("fault_set")));
    QVERIFY(vocab.contains(QStringLiteral("fault_polygons")));
    QVERIFY(vocab.contains(QStringLiteral("horizon_grid")));
    QVERIFY(vocab.contains(QStringLiteral("wavelet")));
    QVERIFY(vocab.contains(QStringLiteral("well_deviation")));
    QVERIFY(vocab.contains(QStringLiteral("vdb_table")));
    QVERIFY(!vocab.contains(QStringLiteral("tops")));

    QCOMPARE(paleo::dataops::assetTypeShortLabel(QStringLiteral("vdb_table")), QStringLiteral("VDB 业务表"));
    QCOMPARE(paleo::dataops::assetTypeShortLabel(QStringLiteral("fault_polygons")), QStringLiteral("断层多边形"));
    QCOMPARE(paleo::dataops::assetTypeShortLabel(QStringLiteral("well_stratification")), QStringLiteral("井分层"));
    QCOMPARE(paleo::dataops::assetTypeShortLabel(QStringLiteral("unknown")), QStringLiteral("未分类"));
  }

  void completenessInvariantNoBlackHoleAssets()
  {
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    DataImportService svc(nullptr, nullptr);
    svc.setProjectDir(dir.path());
    DataCatalog *cat = svc.catalog();

    // 井 + 常规/新增/VDB/未知类型资产 + 内部快照 + 软删资产。
    CatalogEntity well;
    well.id = QStringLiteral("w-1");
    well.entityType = QStringLiteral("well");
    well.name = QStringLiteral("W1");
    QVERIFY(cat->addEntity(well));

    addTestAsset(cat, QStringLiteral("a-log-linked"), QStringLiteral("well_log"), QStringLiteral("W1.las"));
    EntityAssetLink lnk;
    lnk.entityType = QStringLiteral("well");
    lnk.entityId = well.id;
    lnk.assetId = QStringLiteral("a-log-linked");
    lnk.role = QStringLiteral("well_log");
    QVERIFY(cat->addLink(lnk));

    addTestAsset(cat, QStringLiteral("a-log-free"), QStringLiteral("well_log"), QStringLiteral("free.las"));
    addTestAsset(cat, QStringLiteral("a-dev-free"), QStringLiteral("well_deviation"), QStringLiteral("dev.dat"));
    addTestAsset(cat, QStringLiteral("a-seis"), QStringLiteral("seismic"), QStringLiteral("cube.sgy"));
    addTestAsset(cat, QStringLiteral("a-hor"), QStringLiteral("horizon"), QStringLiteral("T70.dat"));
    addTestAsset(cat, QStringLiteral("a-fault"), QStringLiteral("fault"), QStringLiteral("F1.dat"));
    addTestAsset(cat, QStringLiteral("a-fault-set"), QStringLiteral("fault_set"), QStringLiteral("FS1.json"));
    addTestAsset(cat, QStringLiteral("a-fault-poly"), QStringLiteral("fault_polygons"), QStringLiteral("FP1.geojson"));
    addTestAsset(cat, QStringLiteral("a-grid"), QStringLiteral("horizon_grid"), QStringLiteral("T70_grid.grd"));
    addTestAsset(cat, QStringLiteral("a-wavelet"), QStringLiteral("wavelet"), QStringLiteral("ricker.dat"));
    addTestAsset(cat, QStringLiteral("a-swavelet"), QStringLiteral("seismic_wavelet"), QStringLiteral("vdb_wav.dat"));
    addTestAsset(cat, QStringLiteral("a-vdb"), QStringLiteral("vdb_table"), QStringLiteral("crude_oil.json"));
    addTestAsset(cat, QStringLiteral("a-tab"), QStringLiteral("tabular"), QStringLiteral("stats.csv"));
    addTestAsset(cat, QStringLiteral("a-wb"), QStringLiteral("outsource_workbook"), QStringLiteral("out.xlsx"));
    addTestAsset(cat, QStringLiteral("a-unk"), QStringLiteral("unknown"), QStringLiteral("mystery.bin"));
    addTestAsset(cat, QStringLiteral("a-aux"), QStringLiteral("auxiliary"), QStringLiteral("notes.pdf"));
    addTestAsset(cat, QStringLiteral("a-pred"), QStringLiteral("seismic_prediction"), QStringLiteral("pred.tif"),
                 QStringLiteral("DERIVED"));
    addTestAsset(cat, QStringLiteral("a-snap"), QStringLiteral("input_snapshot"), QStringLiteral("snap.json"));
    addTestAsset(cat, QStringLiteral("a-del"), QStringLiteral("tabular"), QStringLiteral("deleted.csv"));

    DataOpsFixture fx;
    std::unique_ptr<DataPage> page(fx.makePage(&svc));
    auto *lp = page->findChild<DataListPanel *>();
    QVERIFY(lp != nullptr);
    lp->setViewMode(0);
    lp->pushCommand(new paleo::dataops::SoftDeleteCmd(
        lp->opsContext(), QStringLiteral("a-del"), QStringLiteral("deleted.csv"),
        QStringLiteral("tabular"), true));
    page->refreshAssetTable();

    auto *tree = lp->findChild<QTreeWidget *>(QStringLiteral("dataTree"));
    QVERIFY(tree != nullptr);
    const QSet<QString> ids = collectTreeAssetIds(tree);

    const QStringList expectedVisible = {
        QStringLiteral("a-log-linked"), QStringLiteral("a-log-free"),
        QStringLiteral("a-dev-free"),   QStringLiteral("a-seis"),
        QStringLiteral("a-hor"),        QStringLiteral("a-fault"),
        QStringLiteral("a-fault-set"),  QStringLiteral("a-fault-poly"),
        QStringLiteral("a-grid"),       QStringLiteral("a-wavelet"),
        QStringLiteral("a-swavelet"),   QStringLiteral("a-vdb"),
        QStringLiteral("a-tab"),        QStringLiteral("a-wb"),
        QStringLiteral("a-unk"),        QStringLiteral("a-aux"),
        QStringLiteral("a-pred"),
    };
    for (const QString &id : expectedVisible)
      QVERIFY2(ids.contains(id), qPrintable(QStringLiteral("Asset missing from nav tree: %1").arg(id)));

    QVERIFY(!ids.contains(QStringLiteral("a-snap")));
    QVERIFY(!ids.contains(QStringLiteral("a-del")));

    // 关键分类落位检查
    QVERIFY(parentTextForAsset(tree, QStringLiteral("a-fault")).startsWith(QStringLiteral("断层与构造")));
    QVERIFY(parentTextForAsset(tree, QStringLiteral("a-fault-set")).startsWith(QStringLiteral("断层与构造")));
    QVERIFY(parentTextForAsset(tree, QStringLiteral("a-fault-poly")).startsWith(QStringLiteral("断层与构造")));
    QVERIFY(parentTextForAsset(tree, QStringLiteral("a-grid")).startsWith(QStringLiteral("层位网格")));
    QVERIFY(parentTextForAsset(tree, QStringLiteral("a-wavelet")).startsWith(QStringLiteral("地震子波")));
    QVERIFY(parentTextForAsset(tree, QStringLiteral("a-swavelet")).startsWith(QStringLiteral("地震子波")));
    QVERIFY(parentTextForAsset(tree, QStringLiteral("a-dev-free")).startsWith(QStringLiteral("未关联井筒资料")));
    QVERIFY(parentTextForAsset(tree, QStringLiteral("a-vdb")).startsWith(QStringLiteral("待整理 / 其他数据")));
    QVERIFY(parentTextForAsset(tree, QStringLiteral("a-tab")).startsWith(QStringLiteral("待整理 / 其他数据")));
    QVERIFY(parentTextForAsset(tree, QStringLiteral("a-unk")).startsWith(QStringLiteral("待整理 / 其他数据")));

    // 辅助资料仅含 pdf，不应出现空「参考相图」分支。
    QTreeWidgetItem *auxRoot = findTopByPrefix(tree, QStringLiteral("辅助资料"));
    QVERIFY(auxRoot != nullptr);
    QCOMPARE(auxRoot->childCount(), 1);
    QVERIFY(auxRoot->child(0)->text(0).startsWith(QStringLiteral("参考资料 (1)")));
  }

  void typeOverrideMovesAssetInNavTree()
  {
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    DataImportService svc(nullptr, nullptr);
    svc.setProjectDir(dir.path());
    addTestAsset(svc.catalog(), QStringLiteral("a-x"), QStringLiteral("unknown"), QStringLiteral("x.dat"));

    DataOpsFixture fx;
    std::unique_ptr<DataPage> page(fx.makePage(&svc));
    auto *lp = page->findChild<DataListPanel *>();
    lp->setViewMode(0);
    page->refreshAssetTable();
    auto *tree = lp->findChild<QTreeWidget *>(QStringLiteral("dataTree"));
    QVERIFY(parentTextForAsset(tree, QStringLiteral("a-x")).startsWith(QStringLiteral("待整理 / 其他数据")));

    lp->pushCommand(new paleo::dataops::TypeOverrideCmd(
        lp->opsContext(), QStringLiteral("a-x"), QStringLiteral("fault"), QString()));
    QVERIFY(parentTextForAsset(tree, QStringLiteral("a-x")).startsWith(QStringLiteral("断层与构造")));
    QVERIFY(findItemBySub(tree, QStringLiteral("uncategorized_assets")) == nullptr);

    lp->undoOp();
    QVERIFY(parentTextForAsset(tree, QStringLiteral("a-x")).startsWith(QStringLiteral("待整理 / 其他数据")));
  }

  void areaModelAndCatalogCoexistWithoutRegression()
  {
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString modelDir = paleo::area_model::directory(dir.path());
    QVERIFY(QDir().mkpath(modelDir));
    {
      paleo::data::DataService ds;
      std::string err;
      QVERIFY2(ds.createProject(modelDir.toUtf8().toStdString(), "test_area", err), err.c_str());
      paleo::data::WellInfo w;
      w.wellName = "MW-1";
      w.wellheadX = 100.0;
      w.wellheadY = 200.0;
      long long wellId = 0;
      QVERIFY2(ds.createWell(w, wellId, err), err.c_str());
    }

    DataImportService svc(nullptr, nullptr);
    svc.setProjectDir(dir.path());
    DataCatalog *cat = svc.catalog();

    addTestAsset(cat, QStringLiteral("a-unlinked-las"), QStringLiteral("well_log"), QStringLiteral("orphan.las"));
    addTestAsset(cat, QStringLiteral("a-fault"), QStringLiteral("fault"), QStringLiteral("F_base.dat"));
    addTestAsset(cat, QStringLiteral("a-wavelet"), QStringLiteral("wavelet"), QStringLiteral("W_base.dat"));
    addTestAsset(cat, QStringLiteral("a-vdb"), QStringLiteral("vdb_table"), QStringLiteral("oil_water.json"));

    DataOpsFixture fx;
    std::unique_ptr<DataPage> page(fx.makePage(&svc));
    auto *lp = page->findChild<DataListPanel *>();
    lp->setViewMode(0);
    page->refreshAssetTable();
    auto *tree = lp->findChild<QTreeWidget *>(QStringLiteral("dataTree"));
    const QSet<QString> ids = collectTreeAssetIds(tree);
    QVERIFY(ids.contains(QStringLiteral("a-unlinked-las")));
    QVERIFY(ids.contains(QStringLiteral("a-fault")));
    QVERIFY(ids.contains(QStringLiteral("a-wavelet")));
    QVERIFY(ids.contains(QStringLiteral("a-vdb")));
    QVERIFY(parentTextForAsset(tree, QStringLiteral("a-fault")).startsWith(QStringLiteral("断层与构造")));
    QVERIFY(parentTextForAsset(tree, QStringLiteral("a-wavelet")).startsWith(QStringLiteral("地震子波")));
    QVERIFY(parentTextForAsset(tree, QStringLiteral("a-vdb")).startsWith(QStringLiteral("待整理 / 其他数据")));
  }

  void emptyAuxiliaryHasNoEmptySubBranches()
  {
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    DataImportService svc(nullptr, nullptr);
    svc.setProjectDir(dir.path());
    DataOpsFixture fx;
    std::unique_ptr<DataPage> page(fx.makePage(&svc));
    auto *lp = page->findChild<DataListPanel *>();
    QVERIFY(lp != nullptr);
    lp->setViewMode(0);
    page->refreshAssetTable();
    auto *tree = lp->findChild<QTreeWidget *>(QStringLiteral("dataTree"));
    QTreeWidgetItem *auxRoot = findTopByPrefix(tree, QStringLiteral("辅助资料"));
    QVERIFY(auxRoot != nullptr);
    QCOMPARE(auxRoot->childCount(), 0);
  }

  void sourceFilterAndNewGroupByModes()
  {
    using namespace paleo::dataops;
    AssetRowInfo vdbRow;
    vdbRow.assetId = QStringLiteral("1");
    vdbRow.displayName = QStringLiteral("vdb_well");
    vdbRow.effectiveType = QStringLiteral("well_log");
    vdbRow.status = QStringLiteral("RAW");
    vdbRow.fromVdb = true;
    vdbRow.entityNames = {QStringLiteral("W1")};

    AssetRowInfo derivedRow;
    derivedRow.assetId = QStringLiteral("2");
    derivedRow.displayName = QStringLiteral("pred_map");
    derivedRow.effectiveType = QStringLiteral("seismic_prediction");
    derivedRow.status = QStringLiteral("DERIVED");
    derivedRow.entityNames = {};

    AssetRowInfo localWarnRow;
    localWarnRow.assetId = QStringLiteral("3");
    localWarnRow.displayName = QStringLiteral("warn_item");
    localWarnRow.effectiveType = QStringLiteral("unknown");
    localWarnRow.status = QStringLiteral("RAW");
    localWarnRow.unresolved = true;

    FilterCondition cVdb{FilterDim::Source, QStringLiteral("vdb"), false};
    QVERIFY(cVdb.matches(vdbRow));
    QVERIFY(!cVdb.matches(derivedRow));
    QVERIFY(!cVdb.matches(localWarnRow));
    QCOMPARE(cVdb.display(), QStringLiteral("来源: VDB 平台"));

    FilterGroup g;
    g.add({FilterDim::Source, QStringLiteral("vdb"), true});
    const FilterGroup roundTrip = FilterGroup::fromStateString(g.toStateString());
    QCOMPARE(roundTrip.conditions.size(), 1);
    QCOMPARE(roundTrip.conditions.first().dim, FilterDim::Source);
    QVERIFY(roundTrip.conditions.first().negate);
    QCOMPARE(roundTrip.conditions.first().value, QStringLiteral("vdb"));

    // CompiledQuery 与 FilterCondition 同口径。
    query::DataQuery dq;
    dq.group.add({FilterDim::Source, QStringLiteral("派生图件"), false});
    const auto compiled = query::CompiledQuery::compile(dq);
    QVERIFY(!compiled.matches(vdbRow));
    QVERIFY(compiled.matches(derivedRow));
    QVERIFY(!compiled.matches(localWarnRow));

    // AssetGroupTree::GroupBy::Source & OrganizeState
    AssetGroupTree gt;
    gt.setGroupBy(AssetGroupTree::GroupBy::Source);
    gt.loadRows({vdbRow, derivedRow, localWarnRow});
    QCOMPARE(gt.topLevelItemCount(), 3);

    gt.setGroupBy(AssetGroupTree::GroupBy::OrganizeState);
    gt.loadRows({vdbRow, derivedRow, localWarnRow});
    QCOMPARE(gt.topLevelItemCount(), 3);
  }

  void searchEmptyStateDoesNotClipOrOverlapClearButton()
  {
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    DataImportService svc(nullptr, nullptr);
    svc.setProjectDir(dir.path());
    addTestAsset(svc.catalog(), QStringLiteral("a-well"), QStringLiteral("well_log"), QStringLiteral("HZ19.las"));

    DataOpsFixture fx;
    std::unique_ptr<DataPage> page(fx.makePage(&svc));
    auto *lp = page->findChild<DataListPanel *>();
    QVERIFY(lp != nullptr);
    lp->setViewMode(0);
    page->resize(320, 720);
    page->refreshAssetTable();
    page->show();
    QVERIFY(QTest::qWaitForWindowExposed(page.get()));
    QCoreApplication::processEvents();

    auto *search = lp->findChild<QLineEdit *>(QStringLiteral("assetSearchEdit"));
    auto *tree = lp->findChild<QTreeWidget *>(QStringLiteral("dataTree"));
    QVERIFY(search);
    QVERIFY(tree);
    if (tree->height() < 180)
      tree->resize(qMax(240, tree->width()), 320);
    search->setText(QStringLiteral("zzz_not_found_xyz"));
    QCoreApplication::processEvents();

    auto *empty = tree->findChild<QLabel *>(QStringLiteral("dataTreeEmptyLabel"));
    auto *clearBtn = tree->findChild<QPushButton *>(QStringLiteral("dataTreeClearFilterBtn"));
    QVERIFY(empty && !empty->isHidden());
    QVERIFY(clearBtn && !clearBtn->isHidden());
    QVERIFY2(empty->height() >= empty->heightForWidth(empty->width()),
             qPrintable(QStringLiteral("empty height=%1 < heightForWidth=%2")
                            .arg(empty->height()).arg(empty->heightForWidth(empty->width()))));
    QVERIFY2(clearBtn->y() >= empty->y() + empty->height(),
             qPrintable(QStringLiteral("clearBtn y=%1 overlaps empty bottom=%2")
                            .arg(clearBtn->y()).arg(empty->y() + empty->height())));
  }
};

QTEST_MAIN(TestDataOrganization)
#include "tst_data_organization.moc"

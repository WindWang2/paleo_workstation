// 层：测试壳
#include <QtTest>

#include "domain/seismic/seismicsectionobject.h"
#include "domain/workspace/dataitemref.h"
#include "catalog/datacatalog.h"
#include "io/dataimportservice.h"
#include "services/previewdoc.h"
#include "services/workspace/viewdescriptor.h"
#include "ui/host/viewregistry.h"
#include "ui/pages/datalist.h"
#include "ui/workspace/builtinviewfactories.h"

#include <QAction>
#include <QApplication>
#include <QMenu>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTimer>
#include <QTreeWidget>
#include <QTreeWidgetItem>
#include <QTreeWidgetItemIterator>

#include <memory>

using namespace paleo::workspace;

namespace {

void populateBuiltinRegistry(ViewRegistry &reg) {
  registerBuiltinViewFactories(&reg, {});
}

QAction *findActionRecursive(QMenu *menu, const QString &textContains) {
  if (!menu) return nullptr;
  for (QAction *a : menu->actions()) {
    if (a->text().contains(textContains)) return a;
    if (QMenu *sub = a->menu()) {
      if (QAction *found = findActionRecursive(sub, textContains)) return found;
    }
  }
  return nullptr;
}

QAction *findActionByObjectName(QMenu *menu, const QString &objName) {
  if (!menu) return nullptr;
  for (QAction *a : menu->actions()) {
    if (a->objectName() == objName) return a;
    if (QMenu *sub = a->menu()) {
      if (QAction *found = findActionByObjectName(sub, objName)) return found;
    }
  }
  return nullptr;
}

QMenu *findSubMenuByObjectName(QMenu *menu, const QString &objName) {
  if (!menu) return nullptr;
  for (QAction *a : menu->actions()) {
    if (QMenu *sub = a->menu()) {
      if (sub->objectName() == objName) return sub;
      if (QMenu *found = findSubMenuByObjectName(sub, objName)) return found;
    }
  }
  return nullptr;
}

QVector<DataListPanel::OpenViewTarget> makeSampleOpenViews() {
  return {
      {QStringLiteral("surface:compose"), QStringLiteral("surface.compose"),
       QString::fromLatin1(ViewTypeIds::kMap2D), QStringLiteral("主平面图"), QStringLiteral("A"), true},
      {QStringLiteral("sec:s1"), QStringLiteral("inst:s1"),
       QString::fromLatin1(ViewTypeIds::kSeismicSection), QStringLiteral("测线 1"), QStringLiteral("A"), false},
      {QStringLiteral("s3d:v1"), QStringLiteral("inst:s3d"),
       QString::fromLatin1(ViewTypeIds::kSeismic3D), QStringLiteral("三维工区"), QStringLiteral("A"), false},
      {QStringLiteral("well_section:ws1"), QStringLiteral("inst:ws1"),
       QString::fromLatin1(ViewTypeIds::kWellSection), QStringLiteral("连井 1"), QStringLiteral("A"), false},
      {QStringLiteral("tbl:t1"), QStringLiteral("inst:t1"),
       QString::fromLatin1(ViewTypeIds::kTable), QStringLiteral("属性表"), QStringLiteral("A"), false},
  };
}

} // namespace

class TstDatalistContextMenu : public QObject {
  Q_OBJECT

private slots:
  void testOverlayDescriptorMatrix() {
    ViewRegistry reg;
    populateBuiltinRegistry(reg);

    auto hasType = [&](const DataItemRef &ref, const QString &assetType, const char *viewTypeId) {
      const auto descs = reg.overlayDescriptorsFor(ref, assetType);
      for (const auto &d : descs) {
        if (d.viewTypeId == QLatin1String(viewTypeId)) return true;
      }
      return false;
    };

    const DataItemRef horizon{QString::fromLatin1(DataItemKinds::kCatalogAsset), QStringLiteral("h1"), {}, {}};
    const DataItemRef faultSet{QString::fromLatin1(DataItemKinds::kCatalogAsset), QStringLiteral("f1"), {}, {}};
    const DataItemRef fault{QString::fromLatin1(DataItemKinds::kCatalogAsset), QStringLiteral("f2"), {}, {}};
    const DataItemRef seis{QString::fromLatin1(DataItemKinds::kCatalogAsset), QStringLiteral("v1"), {}, {}};
    const DataItemRef well{QString::fromLatin1(DataItemKinds::kModelWell), QStringLiteral("42"), {}, {}};
    const DataItemRef secObj{QString::fromLatin1(DataItemKinds::kSeismicSectionObject), QStringLiteral("s1"), {}, {}};

    QVERIFY(hasType(horizon, QStringLiteral("horizon"), ViewTypeIds::kMap2D));
    QVERIFY(hasType(horizon, QStringLiteral("horizon"), ViewTypeIds::kSeismicSection));
    QVERIFY(hasType(horizon, QStringLiteral("horizon"), ViewTypeIds::kSeismic3D));

    QVERIFY(hasType(faultSet, QStringLiteral("fault_set"), ViewTypeIds::kMap2D));
    QVERIFY(hasType(faultSet, QStringLiteral("fault_set"), ViewTypeIds::kSeismicSection));
    QVERIFY(hasType(faultSet, QStringLiteral("fault_set"), ViewTypeIds::kSeismic3D));
    QVERIFY(hasType(fault, QStringLiteral("fault"), ViewTypeIds::kSeismicSection));

    QVERIFY(hasType(well, {}, ViewTypeIds::kMap2D));
    QVERIFY(hasType(well, {}, ViewTypeIds::kSeismicSection));
    QVERIFY(hasType(well, {}, ViewTypeIds::kSeismic3D));
    QVERIFY(hasType(well, {}, ViewTypeIds::kWellSection));
    QVERIFY(!hasType(well, {}, ViewTypeIds::kTable));

    QVERIFY(hasType(secObj, {}, ViewTypeIds::kMap2D));
    QVERIFY(hasType(secObj, {}, ViewTypeIds::kSeismic3D));
    QVERIFY(!hasType(secObj, {}, ViewTypeIds::kTable));

    QVERIFY(hasType(seis, QStringLiteral("seismic"), ViewTypeIds::kWellSection));
  }

  void testSeismicSectionContextMenu() {
    ViewRegistry reg;
    populateBuiltinRegistry(reg);
    DataListPanel panel(nullptr, nullptr);
    panel.setViewRegistry(&reg);
    panel.setOpenViewsProvider(makeSampleOpenViews);

    paleo::seismicobj::SeismicSectionObject sec;
    sec.id = QStringLiteral("sec-1");
    sec.name = QStringLiteral("主测线 A");
    sec.planar.visibleOnMap = true;
    panel.setSeismicSections({sec});

    QTreeWidgetItem item;
    item.setData(0, Qt::UserRole + 2, QStringLiteral("seismic_section_object"));
    item.setData(0, Qt::UserRole + 3, sec.id);

    std::unique_ptr<QMenu> menu(panel.buildContextMenuForTreeItem(&item));
    QVERIFY(menu != nullptr);
    QCOMPARE(menu->objectName(), QStringLiteral("seismicSectionContextMenu"));

    QSignalSpy spyAct(&panel, &DataListPanel::seismicSectionActivated);
    QSignalSpy spyMode(&panel, &DataListPanel::seismicSectionOpenModeRequested);
    QSignalSpy spyLoc(&panel, &DataListPanel::seismicSectionLocateRequested);
    QSignalSpy spyVis(&panel, &DataListPanel::seismicSectionToggleMapVisibleRequested);
    QSignalSpy spyOverlay(&panel, &DataListPanel::overlayItemOnViewRequested);

    QVERIFY(!findActionRecursive(menu.get(), QStringLiteral("打开剖面视图")));
    QMenu *openWith = findSubMenuByObjectName(menu.get(), QStringLiteral("openWithViewMenu"));
    QVERIFY(openWith != nullptr);
    QAction *openAct = findActionRecursive(openWith, QStringLiteral("独立剖面标签（默认）"));
    QVERIFY(openAct != nullptr);
    openAct->trigger();
    QCOMPARE(spyAct.count(), 1);
    QCOMPARE(spyAct.first().first().toString(), sec.id);

    QAction *strataAct = findActionByObjectName(openWith, QStringLiteral("openSeismicSectionWithStrataAction"));
    QVERIFY(strataAct != nullptr);
    strataAct->trigger();
    QCOMPARE(spyMode.count(), 1);
    QCOMPARE(spyMode.last().at(0).toString(), sec.id);
    QCOMPARE(spyMode.last().at(1).toString(), QStringLiteral("tab_strata"));

    QAction *splitAct = findActionRecursive(menu.get(), QStringLiteral("左地图 + 右剖面分屏"));
    QVERIFY(splitAct != nullptr);
    splitAct->trigger();
    QCOMPARE(spyMode.last().at(1).toString(), QStringLiteral("split"));

    QAction *d3Act = findActionRecursive(menu.get(), QStringLiteral("三维地震幕帘"));
    QVERIFY(d3Act != nullptr);
    d3Act->trigger();
    QCOMPARE(spyMode.last().at(1).toString(), QStringLiteral("3d"));

    QAction *locAct = findActionRecursive(menu.get(), QStringLiteral("在平面图定位"));
    QVERIFY(locAct != nullptr);
    locAct->trigger();
    QCOMPARE(spyLoc.count(), 1);

    QAction *visAct = findActionRecursive(menu.get(), QStringLiteral("隐藏平面测线"));
    QVERIFY(visAct != nullptr);
    visAct->trigger();
    QCOMPARE(spyVis.count(), 1);
    QCOMPARE(spyVis.first().at(1).toBool(), false);

    QMenu *ovMenu = findSubMenuByObjectName(menu.get(), QStringLiteral("overlayToOpenViewsMenu"));
    QVERIFY(ovMenu != nullptr);
    QVERIFY(findActionByObjectName(ovMenu, QStringLiteral("overlayTarget.s3d:v1")) != nullptr);
    QVERIFY(findActionByObjectName(ovMenu, QStringLiteral("overlayTarget.surface:compose")) != nullptr);
    QVERIFY(findActionByObjectName(ovMenu, QStringLiteral("overlayTarget.tbl:t1")) == nullptr);

    findActionByObjectName(ovMenu, QStringLiteral("overlayTarget.s3d:v1"))->trigger();
    QCOMPARE(spyOverlay.count(), 1);
    const auto ovItem = spyOverlay.first().at(0).value<DataItemRef>();
    QCOMPARE(ovItem.kind, QString::fromLatin1(DataItemKinds::kSeismicSectionObject));
    QCOMPARE(ovItem.id, sec.id);
    QCOMPARE(spyOverlay.first().at(2).toString(), QStringLiteral("s3d:v1"));
  }

  void testWellSectionContextMenu() {
    DataListPanel panel(nullptr, nullptr);
    DataListPanel::WellSectionNavEntry ws;
    ws.sectionId = QStringLiteral("ws-1");
    ws.displayName = QStringLiteral("东西向连井");
    ws.hasPlanarCoords = true;
    ws.visibleOnMap = false;
    panel.setWellSections({ws});

    QTreeWidgetItem item;
    item.setData(0, Qt::UserRole + 2, QStringLiteral("well_section_object"));
    item.setData(0, Qt::UserRole + 3, ws.sectionId);

    std::unique_ptr<QMenu> menu(panel.buildContextMenuForTreeItem(&item));
    QVERIFY(menu != nullptr);
    QCOMPARE(menu->objectName(), QStringLiteral("wellSectionContextMenu"));

    QSignalSpy spyAct(&panel, &DataListPanel::wellSectionActivated);
    QSignalSpy spyMode(&panel, &DataListPanel::wellSectionOpenModeRequested);
    QSignalSpy spyLoc(&panel, &DataListPanel::wellSectionLocateRequested);
    QSignalSpy spyVis(&panel, &DataListPanel::wellSectionToggleMapVisibleRequested);

    QVERIFY(!findActionRecursive(menu.get(), QStringLiteral("打开连井剖面")));
    QMenu *openWith = findSubMenuByObjectName(menu.get(), QStringLiteral("openWithViewMenu"));
    QVERIFY(openWith != nullptr);
    findActionRecursive(openWith, QStringLiteral("独立标签（默认）"))->trigger();
    QCOMPARE(spyAct.count(), 1);
    findActionRecursive(openWith, QStringLiteral("左地图 + 右剖面分屏"))->trigger();
    QCOMPARE(spyMode.last().at(1).toString(), QStringLiteral("split"));
    findActionRecursive(openWith, QStringLiteral("栅栏图"))->trigger();
    QCOMPARE(spyMode.last().at(1).toString(), QStringLiteral("fence"));
    findActionRecursive(menu.get(), QStringLiteral("在平面图定位"))->trigger();
    QCOMPARE(spyLoc.count(), 1);
    findActionRecursive(menu.get(), QStringLiteral("显示平面轨迹"))->trigger();
    QCOMPARE(spyVis.count(), 1);
    QCOMPARE(spyVis.first().at(1).toBool(), true);
  }

  void testSeismicLineContextMenu() {
    DataListPanel panel(nullptr, nullptr);
    QTreeWidgetItem item;
    item.setData(0, Qt::UserRole, QStringLiteral("asset-vol-1"));
    item.setData(0, Qt::UserRole + 2, QStringLiteral("seismic_line"));
    item.setData(0, Qt::UserRole + 3, QStringLiteral("inline"));

    std::unique_ptr<QMenu> menu(panel.buildContextMenuForTreeItem(&item));
    QVERIFY(menu != nullptr);
    QCOMPARE(menu->objectName(), QStringLiteral("seismicLineContextMenu"));

    QSignalSpy spyAct(&panel, &DataListPanel::seismicLineActivated);
    QSignalSpy spyMode(&panel, &DataListPanel::seismicLineOpenModeRequested);

    QVERIFY(!findActionRecursive(menu.get(), QStringLiteral("打开剖面视图")));
    QMenu *openWith = findSubMenuByObjectName(menu.get(), QStringLiteral("openWithViewMenu"));
    QVERIFY(openWith != nullptr);
    findActionRecursive(openWith, QStringLiteral("独立剖面标签（默认）"))->trigger();
    QCOMPARE(spyAct.count(), 1);
    QCOMPARE(spyAct.first().at(0).toString(), QStringLiteral("asset-vol-1"));
    QCOMPARE(spyAct.first().at(1).toString(), QStringLiteral("inline"));

    findActionRecursive(openWith, QStringLiteral("右侧同屏分屏"))->trigger();
    QCOMPARE(spyMode.last().at(2).toString(), QStringLiteral("split"));
    findActionRecursive(openWith, QStringLiteral("三维地震视口"))->trigger();
    QCOMPARE(spyMode.last().at(2).toString(), QStringLiteral("3d"));
    findActionRecursive(menu.get(), QStringLiteral("在平面图定位工区"))->trigger();
    QCOMPARE(spyMode.last().at(2).toString(), QStringLiteral("locate_map"));
  }

  void testModelWellContextMenuAndOverlayFiltering() {
    ViewRegistry reg;
    populateBuiltinRegistry(reg);
    DataListPanel panel(nullptr, nullptr);
    panel.setViewRegistry(&reg);
    panel.setOpenViewsProvider(makeSampleOpenViews);

    QTreeWidgetItem item;
    item.setText(0, QStringLiteral("W1"));
    item.setData(0, Qt::UserRole + 1, QStringLiteral("ent-w1"));
    item.setData(0, Qt::UserRole + 2, QStringLiteral("well"));
    item.setData(0, Qt::UserRole + 4, qlonglong(101));

    std::unique_ptr<QMenu> menu(panel.buildContextMenuForTreeItem(&item));
    QVERIFY(menu != nullptr);
    QCOMPARE(menu->objectName(), QStringLiteral("modelWellContextMenu"));

    QSignalSpy spyChart(&panel, &DataListPanel::modelWellChartRequested);
    QSignalSpy spyMode(&panel, &DataListPanel::modelWellOpenModeRequested);
    QSignalSpy spyWellSel(&panel, &DataListPanel::wellSelected);
    QSignalSpy spyOverlay(&panel, &DataListPanel::overlayItemOnViewRequested);

    QVERIFY(!findActionRecursive(menu.get(), QStringLiteral("打开单井柱状图")));
    QMenu *openWith = findSubMenuByObjectName(menu.get(), QStringLiteral("openWithViewMenu"));
    QVERIFY(openWith != nullptr);
    findActionRecursive(openWith, QStringLiteral("单井柱状图（默认）"))->trigger();
    QCOMPARE(spyChart.count(), 1);
    QCOMPARE(spyChart.first().at(0).toLongLong(), qlonglong(101));

    findActionRecursive(menu.get(), QStringLiteral("在平面图定位井位"))->trigger();
    QCOMPARE(spyWellSel.count(), 1);
    QCOMPARE(spyWellSel.first().at(0).toString(), QStringLiteral("ent-w1"));
    QCOMPARE(spyMode.last().at(3).toString(), QStringLiteral("map_locate"));

    QMenu *ovMenu = findSubMenuByObjectName(menu.get(), QStringLiteral("overlayToOpenViewsMenu"));
    QVERIFY(ovMenu != nullptr);
    QVERIFY(findActionByObjectName(ovMenu, QStringLiteral("overlayTarget.sec:s1")) != nullptr);
    QVERIFY(findActionByObjectName(ovMenu, QStringLiteral("overlayTarget.s3d:v1")) != nullptr);
    QVERIFY(findActionByObjectName(ovMenu, QStringLiteral("overlayTarget.well_section:ws1")) != nullptr);
    QVERIFY(findActionByObjectName(ovMenu, QStringLiteral("overlayTarget.surface:compose")) != nullptr);
    QVERIFY(findActionByObjectName(ovMenu, QStringLiteral("overlayTarget.tbl:t1")) == nullptr);

    findActionByObjectName(ovMenu, QStringLiteral("overlayTarget.sec:s1"))->trigger();
    QCOMPARE(spyOverlay.count(), 1);
    const auto ovItem = spyOverlay.first().at(0).value<DataItemRef>();
    QCOMPARE(ovItem.kind, QString::fromLatin1(DataItemKinds::kModelWell));
    QCOMPARE(ovItem.id, QStringLiteral("101"));
    QCOMPARE(spyOverlay.first().at(2).toString(), QStringLiteral("sec:s1"));
    QCOMPARE(spyOverlay.first().at(3).toString(), QString::fromLatin1(ViewTypeIds::kSeismicSection));
  }

  // F6-5：单井实体右键菜单必须用实体 extra 的数值模型井 id（而不是把
  // entityId 当 modelWellId）；无模型井 id 的目录井打开首个已决关联资产，
  // 且不挂依赖数值 id 的叠加子菜单。
  void testSingleWellEntityContextMenuUsesModelWellId() {
    ViewRegistry reg;
    populateBuiltinRegistry(reg);
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    DataImportService svc(nullptr, nullptr);
    svc.setProjectDir(dir.path());
    DataCatalog *cat = svc.catalog();
    QVERIFY(cat);
    CatalogEntity modelWell;
    modelWell.id = QStringLiteral("well-model");
    modelWell.entityType = QStringLiteral("well");
    modelWell.name = QStringLiteral("模型井 A");
    modelWell.extra = {{QStringLiteral("areaModelWellId"), qlonglong(42)}};
    QVERIFY(cat->addEntity(modelWell));
    CatalogEntity dirWell;
    dirWell.id = QStringLiteral("well-dir");
    dirWell.entityType = QStringLiteral("well");
    dirWell.name = QStringLiteral("目录井 B");
    QVERIFY(cat->addEntity(dirWell));
    CatalogAsset log;
    log.id = QStringLiteral("ast-log");
    log.type = QStringLiteral("well_log");
    log.displayName = QStringLiteral("B.las");
    QVERIFY(cat->addAsset(log));
    EntityAssetLink link;
    link.entityType = QStringLiteral("well");
    link.entityId = dirWell.id;
    link.assetId = log.id;
    link.role = QStringLiteral("well_log");
    QVERIFY(cat->addLink(link));

    PreviewDocService doc(&svc);
    DataListPanel panel(nullptr, nullptr);
    panel.setViewRegistry(&reg);
    panel.setOpenViewsProvider(makeSampleOpenViews);
    panel.setDocService(&doc);
    panel.resize(640, 480);
    panel.show();
    panel.refreshAssetTable();
    QCoreApplication::processEvents();
    auto *tree = panel.findChild<QTreeWidget *>(QStringLiteral("dataTree"));
    QVERIFY(tree);
    const auto wellItem = [&](const QString &entityId) -> QTreeWidgetItem * {
      for (QTreeWidgetItemIterator it(tree); *it; ++it)
        if ((*it)->data(0, Qt::UserRole + 2).toString() == QLatin1String("well") &&
            (*it)->data(0, Qt::UserRole + 1).toString() == entityId)
          return *it;
      return nullptr;
    };

    // 有模型井 id：chart 信号带数值 id，叠加子菜单的 DataItemRef 也带数值 id。
    QTreeWidgetItem *mi = wellItem(QStringLiteral("well-model"));
    QVERIFY(mi);
    tree->clearSelection();
    tree->setCurrentItem(mi);
    QVERIFY(panel.currentEntitySelection().contains(QStringLiteral("well-model")));
    QVERIFY(panel.currentAssetSelection().isEmpty());
    QSignalSpy spyMode(&panel, &DataListPanel::modelWellOpenModeRequested);
    QSignalSpy spyOverlay(&panel, &DataListPanel::overlayItemOnViewRequested);
    bool sawOverlay = false;
    bool triggered = false;
    QTimer::singleShot(0, [&] {
      if (auto *m = qobject_cast<QMenu *>(QApplication::activePopupWidget())) {
        sawOverlay = findSubMenuByObjectName(m, QStringLiteral("overlayToOpenViewsMenu")) != nullptr;
        if (QAction *ov = findActionByObjectName(m, QStringLiteral("overlayTarget.sec:s1")))
          ov->trigger();
        if (QAction *a = findActionRecursive(m, QStringLiteral("单井柱状图"))) {
          triggered = true;
          a->trigger();
        }
        m->close();
      }
    });
    emit tree->customContextMenuRequested(QPoint(4, 4));
    QVERIFY(triggered);
    QVERIFY(sawOverlay);
    QCOMPARE(spyMode.count(), 1);
    QCOMPARE(spyMode.first().at(0).toLongLong(), qlonglong(42));
    QCOMPARE(spyMode.first().at(2).toString(), QStringLiteral("well-model"));
    QCOMPARE(spyMode.first().at(3).toString(), QStringLiteral("chart"));
    QCOMPARE(spyOverlay.count(), 1);
    const auto ref = spyOverlay.first().at(0).value<DataItemRef>();
    QCOMPARE(ref.kind, QString::fromLatin1(DataItemKinds::kModelWell));
    QCOMPARE(ref.id, QStringLiteral("42"));

    // 目录井（无模型井 id）：chart 回退打开首个已决关联资产；叠加子菜单跳过。
    QTreeWidgetItem *di = wellItem(QStringLiteral("well-dir"));
    QVERIFY(di);
    tree->clearSelection();
    tree->setCurrentItem(di);
    QVERIFY(panel.currentEntitySelection().contains(QStringLiteral("well-dir")));
    QSignalSpy spyWellAct(&panel, &DataListPanel::assetWellActivated);
    QSignalSpy spyFocus(&panel, &DataListPanel::assetFocusRequested);
    QSignalSpy spyModeDir(&panel, &DataListPanel::modelWellOpenModeRequested);
    bool sawOverlayDir = true;
    bool triggeredDir = false;
    QTimer::singleShot(0, [&] {
      if (auto *m = qobject_cast<QMenu *>(QApplication::activePopupWidget())) {
        sawOverlayDir =
            findSubMenuByObjectName(m, QStringLiteral("overlayToOpenViewsMenu")) != nullptr;
        if (QAction *a = findActionRecursive(m, QStringLiteral("单井柱状图"))) {
          triggeredDir = true;
          a->trigger();
        }
        m->close();
      }
    });
    emit tree->customContextMenuRequested(QPoint(4, 4));
    QVERIFY(triggeredDir);
    QVERIFY(!sawOverlayDir);
    QCOMPARE(spyModeDir.count(), 0);
    QCOMPARE(spyWellAct.count(), 1);
    QCOMPARE(spyWellAct.first().at(0).toString(), QStringLiteral("ast-log"));
    QCOMPARE(spyWellAct.first().at(1).toString(), QStringLiteral("well-dir"));
    QCOMPARE(spyFocus.count(), 1);
    QCOMPARE(spyFocus.first().at(0).toString(), QStringLiteral("ast-log"));
  }
};

QTEST_MAIN(TstDatalistContextMenu)
#include "tst_datalist_contextmenu.moc"

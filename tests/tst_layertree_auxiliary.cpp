// 层：测试壳
#include <QtTest/QtTest>

#include "catalog/datacatalog.h"
#include "catalog/sourcesinkstore.h"
#include "domain/sourcesink/sourcesinksystem.h"
#include "linkage/selectioncontext.h"
#include "metadata/layermanifest.h"
#include "qgis/qgisauxiliarylayerhelper.h"
#include "qgis/qgiscanvascontroller.h"
#include "qgis/qgislayerservice.h"
#include "qgis/qgisprocessingservice.h"
#include "qgis/qgisprojectservice.h"
#include "support/paleo_qtest_qgis_main.h"
#include "ui/layers/layertreeadddialog.h"
#include "ui/layers/layertreeitembar.h"
#include "ui/layers/layertreepanel.h"
#include "ui/pages/mappingworkbenchpage.h"
#include "ui/paleomainwindow.h"
#include "workflow/mappingworkbench.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDir>
#include <QFile>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPainter>
#include <QSignalSpy>
#include <QSlider>
#include <QTemporaryDir>
#include <QToolButton>

#include <qgslayertree.h>
#include <qgslayertreelayer.h>
#include <qgslayertreeview.h>
#include <qgslayertreeviewindicator.h>
#include <qgsmapcanvas.h>
#include <qgsproject.h>
#include <qgsrasterlayer.h>
#include <qgssnappingconfig.h>
#include <qgssnappingutils.h>
#include <qgsvectorlayer.h>

namespace
{

QString writeTempGeoJson(const QString &dir, const QString &name)
{
  const QString path = QDir(dir).filePath(name);
  QFile f(path);
  if (f.open(QIODevice::WriteOnly | QIODevice::Truncate))
  {
    f.write(R"({
      "type": "FeatureCollection",
      "features": [
        {
          "type": "Feature",
          "properties": { "name": "p1" },
          "geometry": { "type": "Point", "coordinates": [10.0, 20.0] }
        }
      ]
    })");
    f.close();
  }
  return path;
}

} // namespace

class TestLayerTreeAuxiliary : public QObject
{
    Q_OBJECT

  private slots:
    void init()
    {
      QgsProject::instance()->clear();
    }

    void opacityBlendLockAndSnapControls()
    {
      QgsProject *proj = QgsProject::instance();
      QgsMapCanvas canvas;
      auto *vl = new QgsVectorLayer(QStringLiteral("Point?crs=EPSG:3857"),
                                    QStringLiteral("wells_aux"), QStringLiteral("memory"));
      QVERIFY(vl->isValid());
      proj->addMapLayer(vl);

      QVERIFY(QgisAuxiliaryLayerHelper::setLayerOpacity(proj, &canvas, vl->id(), 45));
      QVERIFY(QgisAuxiliaryLayerHelper::setLayerBlendMode(
          proj, &canvas, vl->id(), int(QPainter::CompositionMode_Multiply)));
      QVERIFY(QgisAuxiliaryLayerHelper::setLayerLocked(proj, vl->id(), true).hasValue());

      auto st = QgisAuxiliaryLayerHelper::inspectLayer(proj, vl->id());
      QVERIFY(st.valid);
      QVERIFY(st.isVector);
      QCOMPARE(st.opacityPercent, 45);
      QCOMPARE(st.blendMode, int(QPainter::CompositionMode_Multiply));
      QVERIFY(st.locked);
      QVERIFY(vl->readOnly());

      // 解锁后进入编辑态再尝试锁定，应如实拒绝。
      QVERIFY(QgisAuxiliaryLayerHelper::setLayerLocked(proj, vl->id(), false).hasValue());
      QVERIFY(vl->startEditing());
      const auto lockRes = QgisAuxiliaryLayerHelper::setLayerLocked(proj, vl->id(), true);
      QVERIFY(!lockRes.hasValue());
      QVERIFY(!lockRes.message().isEmpty());
      QVERIFY(vl->rollBack());

      // AdvancedConfiguration 模式下磁吸开关应同步更新 IndividualLayerSettings。
      QgsSnappingConfig cfg(proj);
      cfg.setEnabled(true);
      cfg.setMode(Qgis::SnappingMode::AdvancedConfiguration);
      proj->setSnappingConfig(cfg);
      canvas.snappingUtils()->setConfig(cfg);

      QVERIFY(QgisAuxiliaryLayerHelper::setLayerSnapParticipation(proj, &canvas, vl->id(), false));
      QVERIFY(!QgisAuxiliaryLayerHelper::inspectLayer(proj, vl->id()).snapEnabled);
      QVERIFY(!proj->snappingConfig().individualLayerSettings(vl).enabled());
      QVERIFY(!canvas.snappingUtils()->config().individualLayerSettings(vl).enabled());

      QVERIFY(QgisAuxiliaryLayerHelper::setLayerSnapParticipation(proj, &canvas, vl->id(), true));
      QVERIFY(QgisAuxiliaryLayerHelper::inspectLayer(proj, vl->id()).snapEnabled);
      QVERIFY(proj->snappingConfig().individualLayerSettings(vl).enabled());
    }

    void addExternalFileAndSourceSinkOverlay()
    {
      QTemporaryDir tmp;
      QVERIFY(tmp.isValid());
      const QString gj = writeTempGeoJson(tmp.path(), QStringLiteral("ref_fault.geojson"));
      QgsProject *proj = QgsProject::instance();
      QgsMapCanvas canvas;

      const auto extRes = QgisAuxiliaryLayerHelper::addExternalFileAsOverlay(
          proj, &canvas, nullptr, gj, QStringLiteral("参考断层"), true);
      QVERIFY2(extRes.hasValue(), qPrintable(extRes.message()));
      QgsLayerTreeGroup *refGroup = proj->layerTreeRoot()->findGroup(QStringLiteral("06_Reference"));
      QVERIFY(refGroup);
      bool foundAux = false;
      for (QgsLayerTreeLayer *node : refGroup->findLayers())
      {
        if (node->layer() && node->layer()->name() == QStringLiteral("参考断层"))
        {
          foundAux = true;
          QVERIFY(node->layer()->customProperty(QStringLiteral("paleo.auxiliaryOverlay")).toBool());
          QVERIFY(node->layer()->customProperty(QStringLiteral("paleo.locked")).toBool());
        }
      }
      QVERIFY(foundAux);

      // 源汇系统资产叠加为只读参考（sinks + sources）。
      DataCatalog catalog;
      QVERIFY(catalog.open(tmp.path()));
      SourceSink::SystemDocument doc;
      doc.title = QStringLiteral("沙二段源汇");
      doc.binding.unitId = QStringLiteral("u-1");
      doc.binding.unitPath = QStringLiteral("沙二段");
      doc.binding.topHorizon = QStringLiteral("T2");
      doc.binding.baseHorizon = QStringLiteral("T3");
      SourceSink::SourceFeature src;
      src.id = QStringLiteral("src-1");
      src.name = QStringLiteral("北物源");
      src.point = QPointF(100.0, 200.0);
      src.azimuthDeg = 135.0;
      doc.sources.append(src);
      SourceSink::SinkFeature snk;
      snk.id = QStringLiteral("snk-1");
      snk.name = QStringLiteral("主汇区");
      snk.polygon = QPolygonF({QPointF(150.0, 100.0), QPointF(260.0, 100.0),
                               QPointF(260.0, 220.0), QPointF(150.0, 220.0),
                               QPointF(150.0, 100.0)});
      doc.sinks.append(snk);

      SourceSink::SourceSinkStore store(&catalog, tmp.path());
      const auto saved = store.saveVersion(QString(), doc, QStringLiteral("DERIVED"));
      QVERIFY2(saved, qPrintable(saved.message()));

      const auto cands = QgisAuxiliaryLayerHelper::collectCandidates(
          proj, nullptr, &catalog, QStringLiteral("T2"), QStringLiteral("u-1"));
      bool hitRecommended = false;
      for (const auto &c : cands)
      {
        if (c.id == saved.value().assetId)
        {
          QCOMPARE(c.kind, QStringLiteral("sourcesink"));
          QVERIFY(c.recommended);
          hitRecommended = true;
        }
      }
      QVERIFY(hitRecommended);

      const auto catRes = QgisAuxiliaryLayerHelper::addCatalogAssetAsOverlay(
          proj, &canvas, nullptr, &catalog, tmp.path(),
          saved.value().assetId, true);
      QVERIFY2(catRes.hasValue(), qPrintable(catRes.message()));
      QVERIFY(refGroup->findLayers().size() >= 3);
      bool sawSources = false;
      bool sawSinks = false;
      for (QgsLayerTreeLayer *node : refGroup->findLayers())
      {
        if (!node->layer())
          continue;
        const QString pid = node->layer()->customProperty(QStringLiteral("paleoLayerId")).toString();
        if (pid.endsWith(QStringLiteral(".sources")))
          sawSources = true;
        if (pid.endsWith(QStringLiteral(".sinks")))
          sawSinks = true;
      }
      QVERIFY(sawSources && sawSinks);
    }

    void addXyzBasemapAsOverlayBuildsValidLayer()
    {
      QgsProject *proj = QgsProject::instance();
      QVERIFY(proj);
      const QString url = QStringLiteral("https://tiles.example.invalid/{z}/{x}/{y}.png");
      const auto res = QgisAuxiliaryLayerHelper::addXyzBasemapAsOverlay(
          proj, nullptr, QStringLiteral("自定义 XYZ 底图"), url, 18);
      QVERIFY2(res.hasValue(), qPrintable(res.message()));
      QgsMapLayer *xyz = nullptr;
      for (QgsMapLayer *layer : proj->mapLayers())
      {
        if (layer && layer->customProperty(QStringLiteral("paleoLayerId")).toString().startsWith(
                         QStringLiteral("aux.xyz.")))
          xyz = layer;
      }
      QVERIFY(xyz != nullptr);
      QVERIFY2(xyz->isValid(), qPrintable(xyz->error().summary()));
      QVERIFY(qobject_cast<QgsRasterLayer *>(xyz) != nullptr);
      QCOMPARE(xyz->name(), QStringLiteral("自定义 XYZ 底图"));
      QVERIFY(xyz->customProperty(QStringLiteral("paleo.auxiliaryOverlay")).toBool());
      // XYZ/wms 数据源必须带 crs 与 format 参数，否则 4.2.x provider 拒载；
      // 无 wms 插件的构建回退 GDAL_WMS provider，不在此断言 URI 形状。
      if (xyz->providerType() == QLatin1String("wms"))
      {
        QVERIFY(xyz->source().contains(QStringLiteral("crs=EPSG")));
        QVERIFY(xyz->source().contains(QStringLiteral("format")));
      }
    }

    void panelItemBarAndIndicators()
    {
      QgsProject *proj = QgsProject::instance();
      QgsMapCanvas canvas;
      LayerTreePanel panel(proj, &canvas, nullptr);

      auto *addBtn = panel.findChild<QToolButton *>(QStringLiteral("layerTreeAddLayerButton"));
      QVERIFY(addBtn);
      QVERIFY(addBtn->isVisibleTo(&panel));
      QVERIFY(!addBtn->text().isEmpty());
      QCOMPARE(addBtn->toolButtonStyle(), Qt::ToolButtonTextBesideIcon);
      QSignalSpy addSpy(&panel, &LayerTreePanel::addLayerRequested);
      addBtn->click();
      QCOMPARE(addSpy.count(), 1);

      auto *vl = new QgsVectorLayer(QStringLiteral("Point?crs=EPSG:3857"),
                                    QStringLiteral("companion_pts"), QStringLiteral("memory"));
      vl->setCustomProperty(QStringLiteral("paleo.companionLayer"), true);
      proj->addMapLayer(vl);
      panel.treeView()->setCurrentLayer(vl);
      QCoreApplication::processEvents();

      auto *opacity = panel.findChild<QSlider *>(QStringLiteral("layerTreeOpacitySlider"));
      auto *lockBtn = panel.findChild<QToolButton *>(QStringLiteral("layerTreeLockButton"));
      auto *snapBtn = panel.findChild<QToolButton *>(QStringLiteral("layerTreeSnapButton"));
      auto *pinBtn = panel.findChild<QToolButton *>(QStringLiteral("layerTreePinCompanionButton"));
      QVERIFY(opacity && lockBtn && snapBtn && pinBtn);
      QVERIFY(opacity->isEnabled() && lockBtn->isEnabled() && snapBtn->isEnabled());
      QVERIFY(pinBtn->isVisibleTo(&panel));

      opacity->setValue(60);
      QCOMPARE(qRound(vl->opacity() * 100.0), 60);

      lockBtn->click();
      QVERIFY(vl->readOnly());
      auto *node = proj->layerTreeRoot()->findLayer(vl->id());
      QVERIFY(node);
      QVERIFY(panel.treeView()->indicators(node).size() >= 2);

      QSignalSpy pinSpy(&panel, &LayerTreePanel::pinCompanionLayerRequested);
      pinBtn->click();
      QCOMPARE(pinSpy.count(), 1);
      QCOMPARE(pinSpy.first().first().toString(), vl->id());

      // 栅格图层禁用磁吸并携带原因提示。
      auto *rl = new QgsRasterLayer(QString(), QStringLiteral("empty_raster"), QStringLiteral("gdal"));
      proj->addMapLayer(rl);
      panel.treeView()->setCurrentLayer(rl);
      QCoreApplication::processEvents();
      QVERIFY(!snapBtn->isEnabled());
      QVERIFY(!snapBtn->toolTip().isEmpty());
      QVERIFY(!pinBtn->isVisibleTo(&panel));
    }

    void addDialogFiltersAndDefaults()
    {
      QVector<QgisAuxiliaryLayerHelper::AuxiliaryCandidate> cands;
      QgisAuxiliaryLayerHelper::AuxiliaryCandidate c1;
      c1.id = QStringLiteral("ss-1");
      c1.title = QStringLiteral("沙二段源汇系统");
      c1.category = QStringLiteral("source_sink");
      c1.groupLabel = QStringLiteral("源汇系统");
      c1.kind = QStringLiteral("sourcesink");
      c1.recommended = true;
      cands.append(c1);

      QgisAuxiliaryLayerHelper::AuxiliaryCandidate c2;
      c2.id = QStringLiteral("fac-1");
      c2.title = QStringLiteral("砂地比等值线");
      c2.category = QStringLiteral("contour");
      c2.groupLabel = QStringLiteral("等值线");
      c2.kind = QStringLiteral("declared");
      c2.recommended = false;
      cands.append(c2);

      LayerTreeAddDialog dlg(cands);
      QVERIFY(dlg.lockOnAdd());
      auto *recList = dlg.findChild<QListWidget *>(QStringLiteral("recommendedLayerList"));
      auto *projList = dlg.findChild<QListWidget *>(QStringLiteral("projectLayerList"));
      auto *filter = dlg.findChild<QLineEdit *>(QStringLiteral("projectLayerFilterEdit"));
      QVERIFY(recList && projList && filter);
      QCOMPARE(recList->count(), 1);
      QCOMPARE(projList->count(), 2);

      filter->setText(QStringLiteral("砂地比"));
      QCOMPARE(projList->count(), 1);
      projList->item(0)->setSelected(true);
      const auto picked = dlg.selectedCandidates();
      QCOMPARE(picked.size(), 1);
      QCOMPARE(picked.first().id, QStringLiteral("fac-1"));
    }

    void addDeclaredLayerAsOverlayTest()
    {
      QTemporaryDir tmp;
      QVERIFY(tmp.isValid());
      const QString gj = writeTempGeoJson(tmp.path(), QStringLiteral("declared_aux.geojson"));

      QgisProjectService projectSvc;
      QVERIFY(projectSvc.createProject(QDir(tmp.path()).filePath(QStringLiteral("proj.qgz"))));
      LayerManifest manifest(QDir(tmp.path()).filePath(QStringLiteral("manifest.sqlite")));
      QString err;
      QVERIFY2(manifest.open(&err), qPrintable(err));
      QgisLayerService layerSvc(&projectSvc, &manifest);
      QgsMapCanvas canvas;

      LayerDeclaration decl;
      decl.layerId = QStringLiteral("factor.d61_sand_ratio");
      decl.horizon = QStringLiteral("D61");
      decl.type = QStringLiteral("vector");
      decl.source = gj;
      decl.group = QStringLiteral("04_SingleFactor");
      decl.title = QStringLiteral("D61 砂地比");
      QVERIFY2(layerSvc.declare(decl, &err), qPrintable(err));

      QgsProject *proj = projectSvc.project();
      proj->layerTreeRoot()->setHasCustomLayerOrder(true);
      const auto declRes1 = QgisAuxiliaryLayerHelper::addDeclaredLayerAsOverlay(
          proj, &canvas, &layerSvc, decl.layerId, true);
      QVERIFY2(declRes1.hasValue(), qPrintable(declRes1.message()));

      QgsMapLayer *layer = layerSvc.layer(decl.layerId);
      QVERIFY(layer);
      QVERIFY(layer->customProperty(QStringLiteral("paleo.auxiliaryOverlay")).toBool());
      QVERIFY(layer->customProperty(QStringLiteral("paleo.locked")).toBool());
      auto *node = proj->layerTreeRoot()->findLayer(layer->id());
      QVERIFY(node && node->itemVisibilityChecked());
      QVERIFY(proj->layerTreeRoot()->customLayerOrder().contains(layer));
    }

    void makeWorkbenchShowPreservesAuxiliaryOverlay()
    {
      QTemporaryDir tmp;
      QVERIFY(tmp.isValid());
      const QString gjA = writeTempGeoJson(tmp.path(), QStringLiteral("aux_keep.geojson"));
      const QString gjB = writeTempGeoJson(tmp.path(), QStringLiteral("ref_keep.geojson"));
      const QString gjC = writeTempGeoJson(tmp.path(), QStringLiteral("peer_hide.geojson"));
      const QString gjD = writeTempGeoJson(tmp.path(), QStringLiteral("target_show.geojson"));

      QgisProjectService projectSvc;
      QVERIFY(projectSvc.createProject(QDir(tmp.path()).filePath(QStringLiteral("wb.qgz"))));
      LayerManifest manifest(QDir(tmp.path()).filePath(QStringLiteral("wb_manifest.sqlite")));
      QString openErr;
      QVERIFY2(manifest.open(&openErr), qPrintable(openErr));
      QgisLayerService layerSvc(&projectSvc, &manifest);
      QgisProcessingService procSvc(nullptr);
      MappingWorkbench workbench(&layerSvc, &procSvc, &projectSvc, nullptr);
      QgisCanvasController canvasCtl;
      canvasCtl.setLayerResolver([&](const QString &id) { return layerSvc.layer(id); });
      SelectionContext selection;
      selection.setActiveHorizon(QStringLiteral("D61"));

      auto declareVec = [&](const QString &id, const QString &src, const QString &group) {
        LayerDeclaration d;
        d.layerId = id;
        d.horizon = QStringLiteral("D61");
        d.type = QStringLiteral("vector");
        d.source = src;
        d.group = group;
        d.title = id;
        QString e;
        QVERIFY2(layerSvc.declare(d, &e), qPrintable(e));
      };
      declareVec(QStringLiteral("factor.aux_keep"), gjA, QStringLiteral("04_SingleFactor"));
      declareVec(QStringLiteral("product.ref_keep"), gjB, QStringLiteral("06_Reference"));
      declareVec(QStringLiteral("product.peer_hide"), gjC, QStringLiteral("05_PaleoMap"));
      declareVec(QStringLiteral("product.target_show"), gjD, QStringLiteral("05_PaleoMap"));

      PaleoMainWindow win(&canvasCtl, &projectSvc, &layerSvc, nullptr, &selection);
      win.attachWorkbench(&workbench);
      win.showPage(QStringLiteral("compose"));
      selection.setActiveHorizon(QStringLiteral("D61"));

      const auto declRes2 = QgisAuxiliaryLayerHelper::addDeclaredLayerAsOverlay(
          projectSvc.project(), canvasCtl.canvas(), &layerSvc,
          QStringLiteral("factor.aux_keep"), true);
      QVERIFY2(declRes2.hasValue(), qPrintable(declRes2.message()));
      QString err;
      auto *refLayer = layerSvc.instantiate(QStringLiteral("product.ref_keep"), &err);
      auto *peerLayer = layerSvc.instantiate(QStringLiteral("product.peer_hide"), &err);
      QVERIFY(refLayer && peerLayer);
      auto *root = projectSvc.project()->layerTreeRoot();
      root->findLayer(refLayer->id())->setItemVisibilityCheckedParentRecursive(true);
      root->findLayer(peerLayer->id())->setItemVisibilityCheckedParentRecursive(true);

      auto *page = win.findChild<MappingWorkbenchPage *>(QStringLiteral("mappingWorkbench.compose"));
      QVERIFY(page);
      emit page->commandRequested(QStringLiteral("show"),
                                  {{QStringLiteral("layer"), QStringLiteral("product.target_show")}});

      auto *auxLayer = layerSvc.layer(QStringLiteral("factor.aux_keep"));
      auto *targetLayer = layerSvc.layer(QStringLiteral("product.target_show"));
      QVERIFY(auxLayer && targetLayer);
      QVERIFY(root->findLayer(auxLayer->id())->itemVisibilityChecked());
      QVERIFY(root->findLayer(refLayer->id())->itemVisibilityChecked());
      QVERIFY(root->findLayer(targetLayer->id())->itemVisibilityChecked());
      QVERIFY(!root->findLayer(peerLayer->id())->itemVisibilityChecked());
    }

    void ensureCatalogAssetEditableAndResolvePaleomap()
    {
      QTemporaryDir tmp;
      QVERIFY(tmp.isValid());
      const QString gj = writeTempGeoJson(tmp.path(), QStringLiteral("paleomap_edit.geojson"));

      QgisProjectService projectSvc;
      QVERIFY(projectSvc.createProject(QDir(tmp.path()).filePath(QStringLiteral("pm.qgz"))));
      LayerManifest manifest(QDir(tmp.path()).filePath(QStringLiteral("pm_manifest.sqlite")));
      QString err;
      QVERIFY2(manifest.open(&err), qPrintable(err));
      QgisLayerService layerSvc(&projectSvc, &manifest);
      QgisCanvasController canvasCtl;
      DataCatalog catalog;
      QVERIFY(catalog.open(tmp.path()));

      CatalogAsset asset;
      asset.id = QStringLiteral("pm-asset-1");
      asset.type = QStringLiteral("paleogeographic_map");
      asset.format = QStringLiteral("geojson");
      asset.displayName = QStringLiteral("T70 古地理图");
      QVERIFY(catalog.addAsset(asset));
      CatalogVersion ver;
      ver.id = QStringLiteral("pm-ver-1");
      ver.assetId = asset.id;
      ver.versionNumber = 1;
      ver.managed = false;
      ver.path = gj;
      ver.extra = {{QStringLiteral("horizon"), QStringLiteral("T70")}};
      QVERIFY(catalog.addVersion(ver));

      // 先以锁定参考层叠加，再调用 ensureCatalogAssetEditableOnMap 必须解锁并设为当前层。
      const auto ov = QgisAuxiliaryLayerHelper::addCatalogAssetAsOverlay(
          projectSvc.project(), canvasCtl.canvas(), &layerSvc, &catalog,
          tmp.path(), asset.id, true);
      QVERIFY2(ov.hasValue(), qPrintable(ov.message()));
      const auto editRes = QgisAuxiliaryLayerHelper::ensureCatalogAssetEditableOnMap(
          &projectSvc, &canvasCtl, &layerSvc, &catalog, tmp.path(), asset.id);
      QVERIFY2(editRes.hasValue(), qPrintable(editRes.message()));
      QgsMapLayer *loaded = projectSvc.project()->mapLayer(editRes.value());
      QVERIFY(loaded != nullptr);
      QVERIFY(!loaded->customProperty(QStringLiteral("paleo.locked")).toBool());
      QCOMPARE(canvasCtl.canvas()->currentLayer(), loaded);

      const auto resolved = QgisAuxiliaryLayerHelper::resolveEditablePaleomapLayer(
          &projectSvc, &canvasCtl, &layerSvc, &catalog, tmp.path(),
          QStringLiteral("T70"), QString());
      QVERIFY2(resolved.hasValue(), qPrintable(resolved.message()));
      QCOMPARE(resolved.value(), loaded->id());
    }
};

PALEO_QTEST_QGIS_MAIN(TestLayerTreeAuxiliary)
#include "tst_layertree_auxiliary.moc"

// 层：测试壳
#include <QtTest>
#include <QTemporaryDir>
#include <QSignalSpy>
#include <QLineEdit>
#include <QComboBox>
#include <QCheckBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QPushButton>
#include <QScopeGuard>
#include <QTimer>
#include "ui/dialogs/seismicclusterinterpretation.h"
#include <QDockWidget>
#include "ui/paleodockwidget.h"
#include "ui/paleomainwindow.h"
#include "ui/chrome/workbenchshell.h"
#include "ui/workbench/clusterpatchinspector.h"
#include "linkage/selectioncontext.h"
#include "qgis/qgiscanvascontroller.h"
#include "services/seismicclusterlabels.h"
#include <qgsmapcanvas.h>
#include <qgslayertree.h>
#include <qgslayertreeview.h>
#include "ui/layers/layertreepanel.h"
#include <qgsmaptoolpan.h>
#include <QLabel>
#include <QDir>
#include <QTabWidget>
#include <QToolButton>
#include <QThreadPool>
#include <QElapsedTimer>
#include <qgsgui.h>
#include <qgseditorwidgetregistry.h>
#include <qgsapplication.h>
#include <qgsproject.h>
#include <qgsrasterlayer.h>
#include <qgsrasterdataprovider.h>
#include <qgsvectorlayer.h>
#include <qgsvectordataprovider.h>
#include "catalog/datacatalog.h"
#include "metadata/paleoprojectstore.h"
#include "metadata/layermanifest.h"
#include "services/seismichorizoncluster.h"
#include "services/seismicunitinput.h"
#include "services/paleotaskservice.h"
#include "services/stratigraphicsubintervals.h"
#include "qgis/qgisprojectservice.h"
#include "qgis/qgislayerservice.h"
#include "qgis/qgisprocessingservice.h"
#include "qgis/mappingartifactwriter.h"
#include "qgis/seismicwellcalibration.h"
#include "qgis/factorwellcoordinates.h"
#include "services/subintervalfactors.h"
#include "workflow/workflows.h"
#include "workflow/mappingworkbench.h"
#include "workflow/derivedassets.h"
#include "workflow/analysisresultsync.h"
#include "workflow/seismicclusterinputs.h"
#include "workflow/projectareasummary.h"
#include "ui/pages/mappingworkbenchpage.h"
#include "domain/faciescatalog.h"
#include "io/areamodel.h"
#include "seismichorizonfixture.h"
#include <paleo_data/service.h>
#include <cmath>
#include <array>
using namespace paleo::strat;

struct MockUnitFixture {
  QTemporaryDir temp;QString project,source,error;std::string detail;
  paleo::data::DataService ds;paleo::data::StratigraphicScheme scheme;
  DataCatalog catalog;QgisProjectService qgis;PaleoProjectStore store;
  LayerManifest manifest{temp.filePath("layers.sqlite")};QgisLayerService layers{&qgis,&manifest};
  QgisProcessingService processing{&store};ConstraintWorkflow constraints{&processing,&layers};
  PaleoTaskService tasks;MappingWorkbench work{&layers,&processing,&qgis,&constraints};
  QVariantList schema{FaciesCatalog::defaults()[0],FaciesCatalog::defaults()[1]};
  bool init(){
    project=temp.filePath("project");source=temp.filePath("volume.sgy");
    if(!ds.createProject(paleo::area_model::directory(project).toStdString(),"mock",detail)||
        !SeismicHorizonFixture::writeFile(source,SeismicHorizonFixture::buildVolume()))return false;
    paleo::data::ImportOptions options;options.copySources=false;paleo::data::ImportReport report;
    if(!ds.importFile(source.toStdString(),options,report,detail))return false;
    const auto picks=temp.filePath("picks.txt");if(!SeismicHorizonFixture::writeFile(picks,"synthetic"))return false;
    paleo::data::ParsedFile parsed;parsed.kind="test";parsed.status="parsed";
    for(int i=0;i<2;++i){paleo::data::WellDataset well;well.wellInfo.wellName="W"+std::to_string(i);well.wellInfo.wellheadX=i*10;well.wellInfo.wellheadY=40;parsed.wells.push_back(well);}
    for(int edge=0;edge<3;++edge){paleo::data::SeismicHorizon surface;surface.horizonName=std::array{"T70","T71","T72"}[edge];
      surface.timeUnit="ms";surface.timeType="TWT";
      for(int il=100;il<104;++il)for(int xl=2000;xl<2004;++xl)
        surface.points.push_back({il,xl,double((xl-2000)*10),double((il-100)*20),xl==2003||(il==101&&xl==2001)?NAN:80.+edge*40});
      parsed.horizons.push_back(surface);
    }
    long long id=0;if(!ds.importPreparedFile(picks.toStdString(),picks.toStdString(),picks.toStdString(),
      QCryptographicHash::hash("synthetic",QCryptographicHash::Sha256).toHex().toStdString(),parsed,id,detail))return false;
    auto draft=draftScheme("mock","test",{"T70","T71","T72"},{{17,{{"T70",1000.},{"T71",1040.},{"T72",1080.}}}});
    std::vector<paleo::data::DataEntry> surfaces;if(!ds.listData("horizons",0,surfaces,detail))return false;
    for(auto &boundary:draft.boundaries)for(const auto &entry:surfaces)if(entry.name==boundary.name)boundary.seismicHorizonResourceId=entry.id;
    std::vector<paleo::data::FrameworkIssue> issues;if(!ds.commitStratigraphicScheme(draft,{},scheme,issues,detail))return false;
    if(!catalog.open(project,&error)||!qgis.createProject(temp.filePath("project.qgz"))||!manifest.open())return false;
    store.setProjectPaths(qgis.projectPath(),temp.filePath("project.gpkg"),temp.filePath("project.sqlite"));
    constraints.setStore(&store);constraints.setCatalog(&catalog,project);processing.setProject(qgis.project());
    work.setTaskService(&tasks);work.bindCatalog(&catalog,project);work.setAnalysisUnit(unit());
    std::vector<paleo::data::WellSummary> wells;if(!ds.listWells(wells,detail))return false;
    for(const auto &well:wells){CatalogEntity entity;entity.id=QString::fromStdString(well.name).mid(1);entity.name=QString::fromStdString(well.name);
      entity.entityType="well";entity.extra={{"areaModelWellId",well.id}};if(!catalog.addEntity(entity,&error))return false;}
    CatalogAsset asset;asset.id="volume";asset.type="seismic";asset.displayName="volume";
    CatalogVersion version;version.id="volume-v1";version.assetId=asset.id;version.path=source;version.sourceUri=source;
    version.managed=false;version.stage="RAW";version.sha256=DataCatalog::sha256FileHex(source);
    return catalog.addAsset(asset,&error)&&catalog.addVersion(version,&error)&&work.saveFacies(analysisLayerKey(unit()),schema,&error);
  }
  UnitSelection unit(int index=1)const{return makeSelection(scheme,selectorOptions(scheme).at(index-1).intervalId);}
  QString saveWells(UnitSelection scope,const QString &name="calibration",const QString &label={},bool legacyLocal=false){
    DerivedAssetRegistrar registrar(&catalog,project);const auto stage=registrar.stage("wells_prediction",name,legacyLocal?"wells.geojson":"wells.gpkg",&error);
    QgsVectorLayer points("Point?crs=EPSG:32650&field=id:string&field=facies_code:integer","wells","memory");
    QgsFeatureList features;
    for(int i=0;i<2;++i){QgsFeature feature(points.fields());feature.setAttribute("id",QString::number(i));
      feature.setAttribute("facies_code",i+1);feature.setGeometry(QgsGeometry::fromPointXY(QgsPointXY(i*10,40)));features<<feature;}
    if(!stage.isValid()||!points.dataProvider()->addFeatures(features))return {};
    if(legacyLocal){QVariantList rows;for(int i=0;i<2;++i)rows<<QVariantMap{{"id",QString::number(i)},{"x",i*10.},{"y",40.},{"facies_code",i+1}};
      if(!MappingArtifactWriter::points(stage.absolutePath,rows,&error))return {};
    }else if(!MappingArtifactWriter::vectorSnapshot(&points,stage.absolutePath,&error))return {};
    const auto h=label.isEmpty()?analysisLayerKey(scope):label;
    if(!registrar.commit(stage,{},"fixture",{{"kind","wells_prediction"},{"horizon",h},{"facies",schema},
      {"unitSelection",toMap(scope)},{"mapping_product",true}},&error))return {};
    return stage.versionId;
  }
};
static void verifyMapPatchInspector(MockUnitFixture &f, const QString &layerId) {
  QObject services;
  auto *oldParent = f.qgis.parent();
  f.qgis.setParent(&services);
  const auto detach = qScopeGuard([&] { f.qgis.setParent(oldParent); });
  QgisCanvasController controller(&services);
  controller.setLayerResolver([&](const QString &id) { return f.layers.layer(id); });
  SelectionContext selection;
  selection.setActiveUnit(f.unit());
  PredictionWorkflow predict(&f.processing, &f.layers);
  CompositionWorkflow compose(&f.processing, &f.layers);
  ValidationWorkflow validate(&f.layers, &f.store);
  PaleoMainWindow window(&controller, &f.qgis, &f.layers, nullptr, &selection);
  window.attachWorkflows(&predict, &f.constraints, &compose, &validate, nullptr, nullptr, &f.processing, &f.store);
  window.attachWorkbench(&f.work);
  window.resize(1366, 768);
  window.onProjectOpened();
  window.show();
  window.showPage("compose");
  selection.setActiveUnit(f.unit());
  auto *page = window.findChild<MappingWorkbenchPage *>("mappingWorkbench.compose");
  QVERIFY(page);
  page->refresh();
  page->selectLayer(layerId);
  page->commandButton("show")->click();
  auto *canvas = controller.canvas();
  auto *layer = qobject_cast<QgsVectorLayer *>(f.layers.layer(layerId));
  QVERIFY(layer);
  QTRY_VERIFY(canvas->currentLayer() == layer && canvas->layers().contains(layer));
  QgsMapToolPan pan(canvas);
  canvas->setMapTool(&pan);
  canvas->setDestinationCrs(layer->crs());
  canvas->setExtent(layer->extent());
  canvas->refresh();
  auto features = layer->getFeatures(QgsFeatureRequest().setFilterExpression(QStringLiteral("cluster_wells > 0")));
  QgsFeature selected;
  QVERIFY(features.nextFeature(selected));
  const auto point = selected.geometry().pointOnSurface().asPoint();
  const auto click = [&] {
    const auto pixel = canvas->mapSettings().mapToPixel().transform(point);
    QTest::mouseClick(canvas->viewport(), Qt::LeftButton, Qt::NoModifier,
                                            QPoint(qRound(pixel.x()), qRound(pixel.y()))); };
  auto *panel = window.findChild<ClusterPatchInspector *>();
  auto *tabs = window.findChild<QTabWidget *>("workspaceContextTabs");
  QVERIFY(panel && tabs);
  QCOMPARE(tabs->tabText(1), QStringLiteral("选中上下文"));
  auto *title = panel->findChild<QLabel *>("clusterInspectorTitle");
  auto *next = panel->findChild<QLabel *>("clusterInspectorNext");
  auto *target = panel->findChild<QComboBox *>("clusterInspectorTarget");
  auto *whole = panel->findChild<QCheckBox *>("clusterInspectorWhole");
  auto *apply = panel->findChild<QPushButton *>("clusterInspectorApply");
  auto *save = panel->findChild<QPushButton *>("clusterInspectorSave");
  auto *status = panel->findChild<QLabel *>("clusterInspectorStatus");
  QVERIFY(title && next && target && whole && apply && save && status);
  const auto *sourceLabel = panel->findChild<QLabel *>("clusterInspectorSource");
  QVERIFY(sourceLabel);
  // U2：空态先回答「点选后看什么」，不默认展开整页工作流表单。
  QCOMPARE(title->text(), QStringLiteral("未选中对象"));
  QVERIFY(next->text().contains(QStringLiteral("选中了什么")));
  const auto source = f.work.versionForLayer(layerId);
  const auto path = DataCatalog::resolvedVersionPath(f.project, source);
  QSignalSpy versions(&f.work, &MappingWorkbench::productReady);
  auto *shell = window.workbenchShell();
  auto *open = window.findChild<QToolButton *>("workbenchInspectorButton");
  auto *focus = window.findChild<QToolButton *>("workspaceFocusButton");
  QVERIFY(shell && open && focus);
  shell->setInspectorVisible(false);
  focus->click();
  click();
  QVERIFY(!shell->isInspectorVisible());
  focus->click();
  click();
  QTRY_COMPARE(tabs->currentWidget(), static_cast<QWidget *>(panel));
  QTRY_VERIFY(shell->isInspectorVisible());
  QVERIFY(sourceLabel->text().contains(f.unit().displayName));
  QVERIFY(!sourceLabel->text().contains(analysisLayerKey(f.unit())));
  QVERIFY(next->text().contains(QStringLiteral("下一步")));
  QVERIFY(title->text().contains(QStringLiteral("图斑")) || title->text().contains(QStringLiteral("要素"))
          || title->text().contains(QStringLiteral("簇")));
  open->click(); // 用户经标题栏「检查器」主动收起
  click();
  QVERIFY(!shell->isInspectorVisible());
  open->click();
  QTRY_VERIFY(shell->isInspectorVisible());
  QCOMPARE(tabs->currentIndex(), 1); // 保留上次所在「选中上下文」页签
  tabs->setCurrentIndex(0);
  click();
  QCOMPARE(tabs->currentIndex(), 0);
  tabs->setCurrentIndex(1);
  QCoreApplication::processEvents();
  QVERIFY(!whole->isChecked());
  QVERIFY(!save->isEnabled());
  window.setProjectReadOnly(true);
  QVERIFY(!target->isEnabled());
  window.setProjectReadOnly(false);
  target->setCurrentIndex(0);
  whole->setChecked(true);
  auto *cancel = panel->findChild<QPushButton *>("clusterInspectorCancel");
  QVERIFY(cancel && cancel->isEnabled());
  cancel->click();
  QVERIFY(!whole->isChecked());
  QVERIFY(!apply->isEnabled());
  QVERIFY(!save->isEnabled());
  target->setCurrentIndex(0);
  whole->setChecked(true);
  QTRY_VERIFY(apply->isEnabled());
  const auto evidenceDir = qEnvironmentVariable("PALEO_WORKSPACE_INSPECT_EVIDENCE");
  auto capture = [&](const QString &name) {
    if (evidenceDir.isEmpty()) return;
    QVERIFY(QDir().mkpath(evidenceDir));
    if (auto *dock = window.findChild<QDockWidget *>("pagePanelDock")) dock->show();
    QTest::qWait(120);
    QVERIFY(window.grab().save(QDir(evidenceDir).filePath(name)));
  };
  capture(QStringLiteral("workspace-cluster-scope.png"));
  apply->click();
  capture(QStringLiteral("workspace-cluster-draft.png"));
  QCOMPARE(versions.count(), 0);
  QVERIFY(save->isEnabled());
  QVERIFY(panel->step(true));
  QVERIFY(!save->isEnabled());
  QVERIFY(panel->step(false));
  selection.setActiveUnit(f.unit(2));
  QVERIFY(!panel->canStep(true));
  selection.setActiveUnit(f.unit());
  click();
  QVERIFY(save->isEnabled());
  QVERIFY(!whole->isChecked());
  f.qgis.setReadOnly(true);
  save->click();
  QVERIFY(save->isEnabled());
  QCOMPARE(versions.count(), 0);
  f.qgis.setReadOnly(false);
  // Immediately before the save, choose a distinctive inspection scale so auto-fit cannot pass.
  auto detail = canvas->extent();
  detail.scale(0.63);
  canvas->setExtent(detail);
  canvas->refresh();
  QTest::qWait(150);
  const auto extent = canvas->extent();
  const auto size = canvas->viewport()->size();
  const auto scale = canvas->scale();
  save->click();
  QCoreApplication::processEvents();
  QCOMPARE(versions.count(), 1);
  QCOMPARE(DataCatalog::sha256FileHex(path), source.sha256);
  const auto actual = canvas->extent();
  QVERIFY2(actual == extent, qPrintable(QStringLiteral("before %1 (%2x%3, 1:%4) after %5 (%6x%7, 1:%8)")
      .arg(extent.toString(12)).arg(size.width()).arg(size.height()).arg(scale)
      .arg(actual.toString(12)).arg(canvas->viewport()->width()).arg(canvas->viewport()->height()).arg(canvas->scale())));
  const auto saved = f.work.versionForLayer(versions.first().at(1).toString());
  QVERIFY(saved.parentVersionIds.contains(source.id));
  QCOMPARE(saved.extra.value("assignment_scope").toString(), QStringLiteral("cluster"));
  capture(QStringLiteral("workspace-cluster-saved.png"));
}

static void verifyManualAssignmentDialog(MockUnitFixture &f, const QString &layerId) {
  const auto patches = f.work.clusterPatchChoices(layerId, &f.error);
  QVERIFY2(!patches.isEmpty(), qPrintable(f.error));
  const auto wanted = patches.last().toMap();
  const auto fid = wanted.value("feature_id").toLongLong();
  for (const bool wholeCluster : {false, true}) {
    QList<qint64> highlighted;
    QList<qint64> expected;
    for (const auto &item : patches) {
      const auto row = item.toMap();
      if (wholeCluster ? row.value("cluster_id") == wanted.value("cluster_id")
                       : row.value("feature_id").toLongLong() == fid)
        expected << row.value("feature_id").toLongLong();
    }
    QTimer::singleShot(0, qApp, [&] {
      auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
      QVERIFY(dialog);
      const auto closeDialog = qScopeGuard([&] { if (dialog->isVisible()) dialog->reject(); });
      auto *patch = dialog->findChild<QComboBox *>("clusterManualPatch");
      auto *facies = dialog->findChild<QComboBox *>("clusterManualFacies");
      auto *whole = dialog->findChild<QCheckBox *>("clusterManualWhole");
      auto *box = dialog->findChild<QDialogButtonBox *>();
      QVERIFY(patch && facies && whole && box);
      auto *save = box->button(QDialogButtonBox::Save);
      QVERIFY(save && !save->isEnabled());
      int patchIndex = -1;
      for (int i = 0; i < patch->count(); ++i)
        if (patch->itemData(i).toMap().value("feature_id").toLongLong() == fid) patchIndex = i;
      QVERIFY(patchIndex >= 0);
      patch->setCurrentIndex(patchIndex);
      whole->setChecked(wholeCluster);
      const int target = facies->findData(2);
      QVERIFY(target >= 0);
      facies->setCurrentIndex(target);
      QCOMPARE(highlighted, expected);
      QVERIFY(save->isEnabled());
      save->click();
    });
    const auto choice = SeismicClusterInterpretation::chooseManual(&f.work, layerId,
        [&](const QList<qint64> &fids) { highlighted = fids; }, nullptr, &f.error);
    QVERIFY2(!choice.isEmpty(), qPrintable(f.error));
    QCOMPARE(choice.value("patch_id"), wanted.value("patch_id"));
    QCOMPARE(choice.value("feature_id").toLongLong(), fid);
    QCOMPARE(choice.value("whole_cluster").toBool(), wholeCluster);
    QCOMPARE(choice.value("facies_code").toInt(), 2);
  }
}

static void verifyClusterManualLifecycle(MockUnitFixture &f, const QString &patchLayer, const QString &rawRaster) {
  const auto rows = f.work.clusterPatchChoices(patchLayer, &f.error);
  QVERIFY2(rows.size() >= 2, qPrintable(f.error));
  const auto original = f.work.versionForLayer(patchLayer);
  const auto patchId = rows.first().toMap().value("patch_id").toLongLong();
  const auto code = f.schema.first().toMap().value("code").toInt();
  const auto manual = f.work.assignClusterFacies(patchLayer, patchId, false, code, &f.error);
  QVERIFY2(!manual.isEmpty(), qPrintable(f.error));
  const auto interpreted = f.work.versionForLayer(manual);
  QCOMPARE(interpreted.extra.value("cluster_patches_version").toString(), original.id);
  for (const auto &candidate : f.work.consistencyCandidates(analysisLayerKey(f.unit()))) {
    QVERIFY(candidate.toMap().value("id") != rawRaster);
    QVERIFY(candidate.toMap().value("id") != patchLayer);
  }
  const auto draft = f.work.copyForEditing(manual, {}, &f.error);
  QVERIFY2(!draft.isEmpty(), qPrintable(f.error));
  auto *layer = qobject_cast<QgsVectorLayer *>(f.layers.instantiate(draft, &f.error));
  QVERIFY(layer && layer->startEditing());
  QMap<QPair<double,double>, QSet<qint64>> owners;
  QMap<qint64, QgsGeometry> shapes;
  QList<QgsGeometry> coverageParts;
  auto it = layer->getFeatures();
  QgsFeature face;
  while (it.nextFeature(face)) {
    const auto geometry = face.geometry().densifyByCount(1);
    coverageParts << geometry;
    shapes.insert(face.id(), geometry);
    auto vertices = geometry.vertices();
    while (vertices.hasNext()) {
      const auto p = vertices.next();
      owners[{p.x(), p.y()}].insert(face.id());
    }
  }
  it.close();
  const auto coverage = QgsGeometry::unaryUnion(coverageParts);
  auto shared = owners.constBegin();
  while (shared != owners.constEnd()) {
    const auto xy = shared.key();
    if (shared.value().size() >= 2 && coverage.contains(QgsGeometry::fromPointXY(QgsPointXY(xy.first,xy.second)))) break;
    ++shared;
  }
  QVERIFY(shared != owners.constEnd());
  const auto vertex = shared.key();
  layer->beginEditCommand("adjust shared interpretation boundary");
  for (auto shape = shapes.begin(); shape != shapes.end(); ++shape) {
    shape.value().transformVertices([&](QgsPoint p) {
      if (p.x() == vertex.first && p.y() == vertex.second) { p.setX(p.x()+0.1); p.setY(p.y()+0.1); }
      return p;
    });
    QVERIFY(layer->changeGeometry(shape.key(), shape.value()));
  }
  layer->endEditCommand();
  QVERIFY2(layer->commitChanges(), qPrintable(layer->commitErrors().join(" ")));
  QVERIFY2(f.work.saveEditingVersion(draft, &f.error), qPrintable(f.error));
  const auto revised = f.work.versionForLayer(draft);
  QCOMPARE(revised.extra.value("cluster_patches_version").toString(), original.id);
  QVERIFY(revised.id != interpreted.id);
  QVERIFY(f.qgis.writeProject());
  QVERIFY(f.qgis.openProject(f.qgis.projectPath()));
  const auto restored = f.work.clusterPatchChoices(f.work.layerForVersion(revised.id), &f.error);
  QCOMPARE(restored.size(),rows.size());
  for (const auto &value : restored) {
    const auto patch = value.toMap();
    if (patch.value("patch_id").toLongLong() == patchId) QCOMPARE(patch.value("facies_code").toInt(), code);
    else QVERIFY(patch.value("facies_code").isNull());
  }
}

class MockSeismicUnitTest:public QObject {
  Q_OBJECT
private slots:
  void factorCoordinatesUseNativeWellIdentityAndKeepMissingUnlocated(){
    MockUnitFixture f;QVERIFY(f.init());FactorWellCoordinates coordinates;
    QVERIFY2(readFactorWellCoordinates(&f.catalog,f.project,coordinates,&f.error),qPrintable(f.error));
    // #1524（439d629d）将 FactorWellCoordinates 改为纯结构体（crsAuthId/crsWkt + resolvePoint）后的等价强断言：
    // 原 native 身份优先、缺失坐标不回退错误点、异基准无合法变换返回未定位的判据强度全部保留。
    QCOMPARE(coordinates.crsAuthId,QStringLiteral("EPSG:32650"));
    QVERIFY(!coordinates.crsWkt.isEmpty());
    const QString legacyWkt=DataCatalog::localGridCrsWkt();
    const FactorWellPoint wrong{true,999.0,999.0};
    const FactorWellPoint pt0=coordinates.resolvePoint(QStringLiteral("0"),wrong,legacyWkt);
    QVERIFY(pt0.valid);
    QCOMPARE(pt0.x,0.0);QCOMPARE(pt0.y,40.0);
    std::vector<paleo::data::WellSummary> wells;QVERIFY(f.ds.listWells(wells,f.detail));
    for(const auto &well:wells)if(well.name=="W0"){
      paleo::data::WellInfo info;QVERIFY(f.ds.readWellInfo(well.id,info,f.detail));
      info.wellheadX=NAN;info.wellheadY=NAN;QVERIFY(f.ds.saveWellInfo(well.id,info,f.detail));
    }
    QVERIFY(readFactorWellCoordinates(&f.catalog,f.project,coordinates,&f.error));
    const FactorWellPoint missing0=coordinates.resolvePoint(QStringLiteral("0"),wrong,legacyWkt);
    QVERIFY(!missing0.valid);
    const FactorWellPoint unboundPt=coordinates.resolvePoint(QStringLiteral("unbound"),wrong,legacyWkt);
    QVERIFY(!unboundPt.valid);
  }
  void dashboardIncludesNativeIntervalProducts(){
    MockUnitFixture f;QVERIFY(f.init());QVERIFY(!f.saveWells(f.unit()).isEmpty());
    const auto summary=ProjectAreaSummary::snapshot(&f.catalog);
    QCOMPARE(summary.value("stage_counts").toMap().value("well").toInt(),1);
    bool found=false;for(const auto &entry:summary.value("horizons").toList()){
      const auto row=entry.toMap();if(row.value("horizon")==analysisLayerKey(f.unit())){
        found=true;QVERIFY(row.value("well").toBool());}
    }
    QVERIFY(found);
  }
  void nativeWindowHasSelectedCrsFullGeometryAndMissingMask(){
    MockUnitFixture f;QVERIFY2(f.init(),qPrintable(f.error+QString::fromStdString(f.detail)));
    const auto grid=clusterSeismicStratigraphicWindow(f.project,f.unit(),f.source,2);
    QVERIFY2(grid.error.isEmpty(),qPrintable(grid.error));QVERIFY(QgsCoordinateReferenceSystem::fromWkt(grid.crsWkt)==QgsCoordinateReferenceSystem("EPSG:32650"));
    QCOMPARE(grid.validCells,11);QCOMPARE(grid.cells.size(),16);QCOMPARE(fromMap(grid.parameters.value("unitSelection").toMap()),f.unit());
    QCOMPARE(grid.parameters.value("resampled_samples_per_trace").toInt(),16);
    QCOMPARE(grid.parameters.value("window_type").toString(),QString("stratigraphic_unit"));
    QVERIFY(std::abs(grid.extent.right()-30.-grid.extent.width()/8)<1e-8);
    for(int row=0;row<4;++row)QCOMPARE(grid.cells[row*4+3],-9999); // Missing outer column must not shrink the grid.
    const auto again=clusterSeismicStratigraphicWindow(f.project,f.unit(),f.source,2);QCOMPARE(again.cells,grid.cells);
    const auto last=clusterSeismicStratigraphicWindow(f.project,f.unit(2),f.source,2);QVERIFY2(last.error.isEmpty(),qPrintable(last.error));QVERIFY(last.cells!=grid.cells);
    const auto other=f.temp.filePath("other.sgy");auto bytes=SeismicHorizonFixture::buildVolume();bytes[3600+240]=char(0x41);
    QVERIFY(SeismicHorizonFixture::writeFile(other,bytes));paleo::data::ImportOptions options;options.copySources=false;paleo::data::ImportReport report;
    QVERIFY(f.ds.importFile(other.toStdString(),options,report,f.detail));
    const auto selected=clusterSeismicStratigraphicWindow(f.project,f.unit(),other,2);QVERIFY2(selected.error.isEmpty(),qPrintable(selected.error));
    QCOMPARE(selected.parameters.value("seismic_source").toString(),other);QVERIFY(selected.parameters.value("seismic_volume_id")!=grid.parameters.value("seismic_volume_id"));
    QVERIFY(!clusterSeismicStratigraphicWindow(f.project,f.unit(),{},2).error.isEmpty());
    const auto stopped=clusterSeismicStratigraphicWindow(f.project,f.unit(),f.source,2,{},[]{return true;});QVERIFY(!stopped.error.isEmpty());QVERIFY(stopped.cells.isEmpty());
  }
  void calibrationRejectsSameLabelFromDifferentInterval(){
    MockUnitFixture f;QVERIFY(f.init());const auto key=analysisLayerKey(f.unit());
    QVERIFY(!f.saveWells(f.unit(2),"wrong-unit",key).isEmpty());
    QVERIFY(seismicClusterCalibrationSources(&f.catalog,f.project,key,f.unit()).isEmpty());
    const auto saved=f.saveWells(f.unit());QVERIFY(!saved.isEmpty());
    const auto sources=seismicClusterCalibrationSources(&f.catalog,f.project,key,f.unit());QCOMPARE(sources.size(),1);QCOMPARE(sources[0].toMap().value("version_id").toString(),saved);
  }
  void rawClustersPublishExactNativeGridAndReopen(){
    MockUnitFixture f;QVERIFY(f.init());
    const auto key=analysisLayerKey(f.unit());QSignalSpy failures(&f.work,&MappingWorkbench::errorOccurred);
    QSignalSpy polygons(&f.work,&MappingWorkbench::polygonizeFinished);
    MappingWorkbenchPage page("predict",&f.work);page.setHorizon(key);auto *kind=page.findChild<QComboBox *>("predictionKind");QVERIFY(kind);kind->setCurrentIndex(kind->findData("seismic_clusters"));
    QVERIFY(page.findChild<QLineEdit *>("workbenchHorizonFile")->parentWidget()->isHidden());
    QVERIFY2(f.work.predict(key,"seismic_clusters",{"volume"},&f.error,"D61-does-not-exist.dat", 2),qPrintable(f.error));
    QTRY_VERIFY_WITH_TIMEOUT(!f.work.busy(),20000);QTRY_VERIFY_WITH_TIMEOUT(!f.work.polygonizeBusy(),20000);
    QTRY_COMPARE_WITH_TIMEOUT(polygons.size(),1,5000);QVERIFY2(polygons[0][2].toString().isEmpty(),qPrintable(polygons[0][2].toString()));
    QVERIFY2(failures.isEmpty(),failures.isEmpty()?"":qPrintable(failures[0][0].toString()));
    QString rasterId,polygonId;for(const auto &entry:f.work.products(key)){const auto row=entry.toMap();
      if(row.value("kind")=="seismic_clusters")rasterId=row.value("id").toString();
      if(row.value("kind")=="seismic_cluster_patches")polygonId=row.value("id").toString();}
    QVERIFY(!rasterId.isEmpty());QVERIFY(!polygonId.isEmpty());const auto version=f.work.versionForLayer(rasterId);
    QCOMPARE(fromMap(version.extra.value("unitSelection").toMap()), f.unit());
    QCOMPARE(version.extra.value("window_type").toString(), QString("stratigraphic_unit"));
    QCOMPARE(version.extra.value("cluster_count").toInt(), 2);
    QVERIFY(!version.extra.contains("window_half_ms"));
    QVERIFY(!version.extra.contains("facies"));
    QCOMPARE(version.parentVersionIds, QStringList{"volume-v1"});
    const auto patches = f.work.versionForLayer(polygonId);
    QVERIFY(patches.parentVersionIds.contains(version.id));
    const auto path = DataCatalog::resolvedVersionPath(f.project, version);
    const auto rawHash = DataCatalog::sha256FileHex(path);
    QVERIFY(!rawHash.isEmpty());
    QVERIFY(!f.saveWells(f.unit()).isEmpty());
    QSignalSpy previews(&f.work, &MappingWorkbench::clusterWellPreviewReady);
    QVERIFY2(f.work.previewClusterWells(polygonId, {}, &f.error), qPrintable(f.error));
    QTRY_VERIFY_WITH_TIMEOUT(previews.size() == 1 || !failures.isEmpty(), 30000);
    QVERIFY2(failures.isEmpty(), failures.isEmpty() ? "" : qPrintable(failures.first().first().toString()));
    QSignalSpy assigned(&f.work, &MappingWorkbench::productReady);
    QVERIFY2(f.work.applyClusterWellPreview(polygonId, &f.error), qPrintable(f.error));
    QCOMPARE(assigned.size(), 1);
    verifyMapPatchInspector(f, assigned.first().at(1).toString());
    verifyManualAssignmentDialog(f, polygonId);
    verifyClusterManualLifecycle(f, polygonId, rasterId);
    QVERIFY(!f.saveWells(f.unit(), "calibration", {}, true).isEmpty());
    QVERIFY2(f.qgis.writeProject(), qPrintable(f.error));
    QVERIFY(f.qgis.openProject(f.qgis.projectPath()));
    auto *raster = qobject_cast<QgsRasterLayer *>(f.layers.instantiate(rasterId));
    QVERIFY(raster && raster->isValid());
    QCOMPARE(raster->crs().authid(), QString("EPSG:32650"));
    bool ok = false;
    const auto code = raster->dataProvider()->sample(QgsPointXY(0, 40), 1, &ok);
    QVERIFY(ok && (code == 1 || code == 2));
    auto *faces = qobject_cast<QgsVectorLayer *>(f.layers.instantiate(polygonId));
    QVERIFY(faces && faces->isValid() && faces->featureCount() > 0);
    {
      QCOMPARE(key, QStringLiteral("agg-") + f.unit().intervalId);
      const auto generated = faces->name();
      const auto tag = QStringLiteral("v%1").arg(patches.versionNumber);
      QVERIFY2(generated.startsWith(tag) && generated.contains(f.unit().displayName) &&
               !generated.contains(key), qPrintable(generated));
      LayerTreePanel tree(f.qgis.project(), nullptr, &f.layers);
      auto *node = f.qgis.project()->layerTreeRoot()->findLayer(faces->id());
      QVERIFY(node);
      const auto index = tree.treeView()->node2index(node);
      QVERIFY(index.isValid());
      for (const auto &query : {tag, f.unit().displayName, polygonId}) {
        tree.setFilterText(query);
        QVERIFY(!tree.treeView()->isRowHidden(index.row(), index.parent()));
      }
      const auto id = faces->id(), source = faces->source();
      const QString legacy = patches.extra.value("title").toString() + QStringLiteral(" · ") + tag;
      faces->setName(legacy);
      f.work.layerForVersion(patches.id);
      QCOMPARE(faces->name(), generated);
      faces->setName(QStringLiteral("人工核对图"));
      f.work.layerForVersion(patches.id);
      QCOMPARE(faces->name(), QStringLiteral("人工核对图"));
      QCOMPARE(faces->id(), id);
      QCOMPARE(faces->source(), source);
      faces->setName(generated);
    }
    QVERIFY(faces->fields().indexOf("patch_id") >= 0);
    QVERIFY(faces->fields().indexOf("cluster_id") >= 0);
    QCOMPARE(DataCatalog::sha256FileHex(path), rawHash);
    QCOMPARE(syncAnalysisResults(&f.catalog, f.project), QString());
    std::vector<paleo::data::SubIntervalResultBinding> bindings;
    QVERIFY(f.ds.listSubIntervalResults(f.scheme.id, {}, bindings, f.detail));
    for (const auto &binding : bindings)
      if (binding.assetRef == version.id.toStdString() || binding.assetRef == patches.id.toStdString())
        QVERIFY(binding.kind != "seismic_facies" && binding.kind != "map");
  }
  void legacyWellCrsRequiresNativeIdentityAndExactPosition(){
    MockUnitFixture f;QVERIFY(f.init());QVERIFY(!f.saveWells(f.unit(),"legacy",{},true).isEmpty());
    auto sources=seismicClusterCalibrationSources(&f.catalog,f.project,analysisLayerKey(f.unit()),f.unit());QCOMPARE(sources.size(),1);
    const auto file=sources[0].toMap().value("path").toString(),sha=DataCatalog::sha256FileHex(file);
    QStringList versions;QString error;const auto crs=QgsCoordinateReferenceSystem("EPSG:32650").toWkt();
    const auto wells=readSeismicCalibrationWells(sources,f.schema,crs,QgsCoordinateTransformContext{},&versions,&error);
    QVERIFY2(error.isEmpty(),qPrintable(error));QCOMPARE(wells.size(),2);QCOMPARE(wells[0].x,0.);QCOMPARE(wells[0].y,40.);
    auto source=sources[0].toMap(),positions=source.value("native_positions").toMap(),point=positions.value("0").toMap();
    point.insert("x",1.);positions.insert("0",point);source.insert("native_positions",positions);sources[0]=source;
    QVERIFY(readSeismicCalibrationWells(sources,f.schema,crs,QgsCoordinateTransformContext{},&versions,&error).isEmpty());QVERIFY(!error.isEmpty());
    QCOMPARE(DataCatalog::sha256FileHex(file),sha);
    const auto output=f.temp.filePath("explicit.geojson");
    QVERIFY(MappingArtifactWriter::points(output,{QVariantMap{{"id","W"},{"x",303512.5},{"y",2361325.3}}},crs,&error));
    QgsVectorLayer layer(output,"wells","ogr");QVERIFY(layer.isValid());QCOMPARE(layer.crs().authid(),QString("EPSG:32650"));
    const auto unlocated=f.temp.filePath("unlocated.geojson");
    QVERIFY(MappingArtifactWriter::points(unlocated,{QVariantMap{{"id","no-location"},{"facies_code",1}},
      QVariantMap{{"id","origin"},{"x",0.},{"y",0.}}},crs,&error));
    QgsVectorLayer table(unlocated,"wells","ogr");QVERIFY(table.isValid());QCOMPARE(table.featureCount(),2);
    QgsFeature feature;auto features=table.getFeatures();int empty=0,located=0;
    while(features.nextFeature(feature)){if(feature.attribute("id")=="no-location"){QVERIFY(!feature.hasGeometry());++empty;}
      else{QVERIFY(feature.hasGeometry());QCOMPARE(feature.geometry().asPoint().x(),0.);++located;}}
    QCOMPARE(empty,1);QCOMPARE(located,1);
    QVERIFY(!MappingArtifactWriter::points(f.temp.filePath("invalid.geojson"),{},"invalid-crs",&error));
  }
  void cancelledPredictionDoesNotPublish(){
    MockUnitFixture f;QVERIFY(f.init());QVERIFY(!f.saveWells(f.unit()).isEmpty());const auto key=analysisLayerKey(f.unit());
    QVERIFY(f.work.predict(key,"seismic_clusters",{"volume"},&f.error));f.work.cancelPrediction();QVERIFY(f.tasks.workerPool()->waitForDone(10000));QTest::qWait(50);
    QVERIFY(!f.work.busy());for(const auto &entry:f.work.products(key))QVERIFY(entry.toMap().value("kind")!="seismic_clusters");
  }
  void realCurrentVolumeAndSavedWellCalibration(){
    const auto project=qEnvironmentVariable("PALEO_MOCK_REAL_PROJECT"),source=qEnvironmentVariable("PALEO_MOCK_REAL_SOURCE");
    if(project.isEmpty()||source.isEmpty())QSKIP("Optional user-supplied project and external seismic volume");
    QString error;paleo::data::StratigraphicScheme scheme;QElapsedTimer timer;timer.start();
    QVERIFY2(loadProjectSchemeFromDir(project,{},{},scheme,nullptr,&error),qPrintable(error));
    const auto wanted=qEnvironmentVariable("PALEO_MOCK_REAL_UNIT");UnitSelection unit;
    for(const auto &option:selectorOptions(scheme)){
      const auto candidate=makeSelection(scheme,option.intervalId);
      if(wanted.isEmpty()||analysisLayerKey(candidate)==wanted){unit=candidate;break;}
    }
    QVERIFY(unit.isValid());DataCatalog catalog;catalog.setLockedReadOnly(true);QVERIFY2(catalog.open(project,&error),qPrintable(error));
    const auto sources=seismicClusterCalibrationSources(&catalog,project,analysisLayerKey(unit),unit);QVERIFY(!sources.isEmpty());
    const auto schema=sources.first().toMap().value("facies").toList();
    auto grid=clusterSeismicStratigraphicWindow(project,unit,source,int(schema.size()),{},[&]{return timer.elapsed()>45000;});
    QVERIFY2(grid.error.isEmpty(),qPrintable(grid.error));QVERIFY(grid.validCells>0);const auto clusteredMs=timer.elapsed();
    QStringList versions;const auto wells=readSeismicCalibrationWells(sources,schema,grid.crsWkt,QgsCoordinateTransformContext{},&versions,&error);
    QVERIFY2(error.isEmpty(),qPrintable(error));QVERIFY(!wells.isEmpty());grid=labelSeismicClusters(std::move(grid),wells);
    QVERIFY2(grid.error.isEmpty(),qPrintable(grid.error));QTemporaryDir output;const auto file=output.filePath("mock.tif");
    QVERIFY2(MappingArtifactWriter::raster(file,grid.cells,grid.columns,grid.rows,grid.extent,grid.crsWkt,&error),qPrintable(error));
    QgsRasterLayer raster(file,"mock");QVERIFY(raster.isValid());QVERIFY(raster.crs().isValid());
    qInfo()<<"real Mock"<<analysisLayerKey(unit)<<"cluster_ms"<<clusteredMs<<"total_ms"<<timer.elapsed()<<"valid_cells"<<grid.validCells
      <<"wells"<<wells.size()<<"classes"<<grid.clusterMapping.size()<<"crs"<<raster.crs().authid();
  }
};
int main(int argc,char **argv){
  QTemporaryDir profile;QgsApplication app(argc,argv,true,profile.path());
  app.setPrefixPath(qEnvironmentVariable("QGIS_PREFIX_PATH"),true);QgsApplication::init(profile.path());
  QString error;if(!QgsApplication::createDatabase(&error))return 1;app.initQgis();QgsCoordinateReferenceSystem::invalidateCache(true);
  QgsGui::editorWidgetRegistry()->initEditors();MockSeismicUnitTest test;const int result=QTest::qExec(&test,argc,argv);QgsApplication::exitQgis();return result;
}
#include "tst_mockseismicunit.moc"

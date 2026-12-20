#include <QtTest>
#include <QTemporaryDir>
#include <QSignalSpy>
#include "catalog/datacatalog.h"
#include "io/dataimportservice.h"
#include "metadata/paleoprojectstore.h"
#include "services/previewdoc.h"
#include "ui/pages/datapage.h"
#include "ui/datapreview/datapreviewtabs.h"
#include "ui/workspacedockdocuments.h"
#include "ui/pages/constraintpage.h"
#include "ui/pages/predictpage.h"
#include "linkage/selectioncontext.h"
#include "workflow/workflows.h"
#include "workflow/storagegovernancecontroller.h"
#include <QTabWidget>
#include <QTabBar>
#include <QStackedWidget>
#include <QComboBox>
#include <QLabel>
#include <QPushButton>
#include <QTableWidget>
#include <QTreeWidget>
#include <QTreeWidgetItemIterator>
#include <QFile>
#include <QDir>
#include <paleo_data/service.h>

class TestModelWellSelection : public QObject {
  Q_OBJECT
private slots:
  void factorScopeMirrorsSeismicUnitAndRejectsLegacyHorizonFallback(){
    ConstraintPage page(nullptr);page.setHorizons({"C3","D61"});SelectionContext selection;
    page.setProperty("paleo.selection",QVariant::fromValue<QObject *>(&selection));
    auto *legacy=page.findChild<QComboBox *>("horizonCombo");auto *label=page.findChild<QLabel *>("factorAnalysisUnit");
    QVERIFY(legacy&&label);page.refreshAnalysisUnit();QVERIFY(legacy->isHidden());QVERIFY(!label->isHidden());
    QVERIFY(!page.findChild<QPushButton *>("extractWellFactorsButton")->isEnabled());
    paleo::strat::UnitSelection unit;unit.schemeId="scheme";unit.revision="r1";unit.intervalId="T70-T72";
    unit.aggregate=true;unit.topBoundary="T70";unit.bottomBoundary="T72";unit.displayName=QStringLiteral("T70–T72");
    selection.setActiveUnit(unit);page.refreshAnalysisUnit();page.setHorizons({"C3","D61"});
    QCOMPARE(label->text(),unit.displayName);QCOMPARE(legacy->currentText(),QString("T70"));QCOMPARE(legacy->count(),1);
    QCOMPARE(page.wellFactorParams().value("unitSelection").toMap(),paleo::strat::toMap(unit));
    auto *factors=page.findChild<QTableWidget *>("factorTable");
    for(int row=0;row<factors->rowCount();++row)factors->item(row,0)->setCheckState(factors->item(row,0)->data(Qt::UserRole).toString()=="sandthick"?Qt::Checked:Qt::Unchecked);
    QSignalSpy extraction(&page,&ConstraintPage::extractWellFactorsRequested);
    page.findChild<QPushButton *>("extractWellFactorsButton")->click();QCOMPARE(extraction.size(),1);
    QCOMPARE(extraction.first()[1].toString(),QString("T70"));QCOMPARE(extraction.first()[2].toMap().value("unitSelection").toMap(),paleo::strat::toMap(unit));
    selection.clearActiveUnit();page.refreshAnalysisUnit();QCOMPARE(legacy->count(),0);
    QVERIFY(!page.findChild<QPushButton *>("extractWellFactorsButton")->isEnabled());
  }
  void predictScopeMirrorsSeismicUnit(){
    PredictPage page(nullptr,nullptr);page.setHorizons({"C3","D61"});SelectionContext selection;
    auto *legacy=page.findChild<QComboBox *>("horizonCombo");auto *label=page.findChild<QLabel *>("predictAnalysisUnit");
    QVERIFY(legacy&&label);QVERIFY(!legacy->isHidden());QVERIFY(label->isHidden());
    page.setProperty("paleo.selection",QVariant::fromValue<QObject *>(&selection));
    page.updateReadiness();QVERIFY(legacy->isHidden());QVERIFY(!label->isHidden());
    QVERIFY(label->text().contains(QStringLiteral("顶部")));
    paleo::strat::UnitSelection unit;unit.schemeId="scheme";unit.revision="r1";unit.intervalId="T70-T72";
    unit.aggregate=true;unit.topBoundary="T70";unit.bottomBoundary="T72";unit.displayName=QStringLiteral("T70–T72");
    selection.setActiveUnit(unit);page.updateReadiness();
    QCOMPARE(label->text(),unit.displayName);
    selection.clearActiveUnit();page.updateReadiness();
    QVERIFY(label->text().contains(QStringLiteral("顶部")));
  }
  void inventoryShowsExistingUnconfirmedTimeDepthAsPresent() {
    QTemporaryDir tmp;PaleoProjectStore store;DataImportService imports(&store);imports.setProjectDir(tmp.path());
    const auto root=areaModelDirectory(tmp.path());QVERIFY(QDir().mkpath(root));
    paleo::data::DataService ds;std::string detail;
    QVERIFY(ds.createProject(root.toStdString(),"inventory",detail));
    const auto input=tmp.filePath("checkshots.txt");QFile file(input);QVERIFY(file.open(QIODevice::WriteOnly));
    file.write("# Petrel checkshots format\n# Unit in depth: m\nVERSION 1\nBEGIN HEADER\nX\nY\nZ\nTWT picked\nMD\nWell\nEND HEADER\n1 2 -100 -50 110 \"SYNTH-1\"\n1 2 -200 -100 210 \"SYNTH-1\"\n");file.close();
    paleo::data::ImportReport report;QVERIFY2(ds.importFile(input.toStdString(),{},report,detail),detail.c_str());ds.closeProject();
    PreviewDocService doc(&imports);
    StorageGovernanceController pageStorage;
    DataPage page(nullptr,&pageStorage);
    page.setProperty("paleo.page.importsvc",QVariant::fromValue<QObject*>(&doc));page.refreshAssetTable();
    auto* tree=page.findChild<QTreeWidget*>("dataTree");QVERIFY(tree);bool found=false;
    for(QTreeWidgetItemIterator it(tree);*it;++it)if((*it)->text(0)=="SYNTH-1") {
      found=true;QVERIFY((*it)->text(1).contains(QStringLiteral("有时深")));QVERIFY(!(*it)->text(1).contains(QStringLiteral("待确认")));QVERIFY(!(*it)->text(1).contains(QStringLiteral("缺时深")));
    }
    QVERIFY(found);
  }
  void factorResultsUseSelectedRevisionForPointsAndMaps() {
    QTemporaryDir dir;DataCatalog catalog;QString error;QVERIFY(catalog.open(dir.path(),&error));
    paleo::strat::UnitSelection unit;unit.schemeId="scheme";unit.revision="r1";unit.intervalId="parent";
    unit.aggregate=true;unit.topBoundary="TOP";
    const auto add=[&](QString id,QString kind,QString horizon,paleo::strat::UnitSelection selection) {
      CatalogAsset asset;asset.id="ast-"+id;asset.type=kind;QVERIFY(catalog.addAsset(asset,&error));
      CatalogVersion version;version.id=id;version.assetId=asset.id;version.path=id+".gpkg";version.versionNumber=1;
      version.extra={{"kind",kind},{"factor_id","sandthick"},{"horizon",horizon},{"unitSelection",paleo::strat::toMap(selection)}};
      QVERIFY(catalog.addVersion(version,&error));
    };
    add("points","well_factor_points","TOP",unit);add("raster","single_factor_raster","agg-parent",unit);
    CatalogAsset contour;contour.id="contour";contour.type="contour_lines";QVERIFY(catalog.addAsset(contour,&error));
    CatalogVersion line;line.id="line";line.assetId=contour.id;line.path="line.gpkg";line.parentVersionIds={"raster"};
    line.extra={{"kind","contour_lines"},{"horizon","agg-parent"},{"factor_layer_id","factor.agg-parent.sandthick"}};QVERIFY(catalog.addVersion(line,&error));
    auto other=unit;other.revision="r2";add("other","single_factor_raster","agg-parent",other);
    ConstraintWorkflow wf(nullptr,nullptr);wf.setCatalog(&catalog,dir.path());ConstraintPage page(&wf);
    SelectionContext selection;selection.setActiveUnit(unit);page.setProperty("paleo.selection",QVariant::fromValue<QObject *>(&selection));
    page.setHorizons({"TOP"});page.refreshAnalysisUnit();page.refreshFactorResults();
    auto *table=page.findChild<QTableWidget *>("factorResultsTable");QVERIFY(table);QCOMPARE(table->rowCount(),3);
    QCOMPARE(wf.savedFactorResults("TOP","sandthick",paleo::strat::toMap(other)).size(),1);
  }
  void analysisSelectionChangesIdentityWithoutMarkingSavedMapsStale() {
    ConstraintPage page(nullptr);page.setHorizons({"TOP"});SelectionContext selection;
    page.setProperty("paleo.selection",QVariant::fromValue<QObject *>(&selection));
    paleo::strat::UnitSelection unit;unit.schemeId="scheme";unit.revision="revision";
    unit.intervalId="unit-A";unit.aggregate=true;unit.topBoundary="TOP";
    selection.setActiveUnit(unit);page.noteFactorLayer("sandthick","factor.agg-unit-A.sandthick");
    page.refreshAnalysisUnit();
    QVERIFY(page.property("paleo.page.factorstale.agg-unit-A").toStringList().isEmpty());
    auto *factors=page.findChild<QTableWidget *>("factorTable");QVERIFY(factors);
    page.noteFactorLayer("sandratio","factor.agg-unit-A.sandratio");
    for(int row=0;row<factors->rowCount();++row)
      factors->item(row,0)->setCheckState(factors->item(row,0)->data(Qt::UserRole).toString()=="sandratio"?Qt::Checked:Qt::Unchecked);
    QVERIFY(page.property("paleo.page.factorstale.agg-unit-A").toStringList().isEmpty());
    const auto first=page.wellFactorParams().value("unitSelection").toMap();
    unit.intervalId="unit-B";selection.setActiveUnit(unit);page.refreshAnalysisUnit();
    const auto second=page.wellFactorParams().value("unitSelection").toMap();
    QVERIFY(first!=second);QCOMPARE(second.value("intervalId").toString(),QString("unit-B"));
    QVERIFY(page.property("paleo.page.factorstale.agg-unit-B").toStringList().isEmpty());
  }
  void modelWellTabSelectsEntityInsteadOfSyntheticAsset() {
    QTemporaryDir tmp; PaleoProjectStore store; DataImportService service(&store);
    service.setProjectDir(tmp.path()); auto *catalog = service.catalog(); QString error;
    CatalogEntity well; well.id = "well-projected"; well.name = "SYNTH-1"; well.entityType = "well";
    well.extra.insert("areaModelWellId", 42);
    QVERIFY(catalog->addEntity(well, &error));
    PreviewDocService doc(&service);
    StorageGovernanceController pageStorage;
    DataPage page(nullptr, &pageStorage);
    page.setProperty("paleo.page.importsvc", QVariant::fromValue<QObject *>(&doc));
    QSignalSpy selected(&page, &DataPage::wellSelected);
    page.selectAsset("model-well:42");
    QCOMPARE(page.property("paleo.page.entityId").toString(), well.id);
    QVERIFY(page.property("paleo.page.assetId").toString().isEmpty());
    QCOMPARE(selected.count(), 1); QCOMPARE(selected.first().first().toString(), well.id);
    page.refreshAssetTable();
    QCOMPARE(page.property("paleo.page.entityId").toString(), well.id);
    QVERIFY(page.property("paleo.page.assetId").toString().isEmpty());
    selected.clear();
    page.selectAsset("model-well:999");
    QVERIFY(page.property("paleo.page.entityId").toString().isEmpty());
    QVERIFY(page.property("paleo.page.assetId").toString().isEmpty());
    QCOMPARE(selected.count(), 0);
  }
  void modelWellTitleSurvivesCatalogCommits() {
    QTemporaryDir tmp; PaleoProjectStore store; DataImportService service(&store);
    service.setProjectDir(tmp.path()); PreviewDocService doc(&service); DataPreviewTabs preview; preview.setDocService(&doc);
    preview.openModelWell(42, "SYNTH-1");
    auto *tabs = preview.findChild<QTabWidget *>("dataPreviewTabs"); QVERIFY(tabs);
    QCOMPARE(tabs->tabText(tabs->currentIndex()), QString("SYNTH-1"));
    QString error; CatalogAsset asset; asset.id = "new-result"; asset.type = "well_facies_prediction";
    QVERIFY(service.catalog()->addAsset(asset, &error));
    QCOMPARE(tabs->tabText(tabs->currentIndex()), QString("SYNTH-1"));
  }
  void openDocumentByIdRestoresModelWellAndRejectsInvalidIds() {
    QTemporaryDir tmp;
    PaleoProjectStore store;
    DataImportService service(&store);
    service.setProjectDir(tmp.path());
    QString error;
    CatalogEntity well;
    well.id = "well-projected";
    well.name = "SYNTH-1";
    well.entityType = "well";
    well.extra.insert("areaModelWellId", 42);
    QVERIFY(service.catalog()->addEntity(well, &error));

    QTabBar tabs;
    QStackedWidget stack;
    WorkspaceDockDocuments::Host host;
    host.currentPage = [] { return QStringLiteral("data"); };
    host.showPage = [](const QString &) {};
    host.showStartup = [] {};
    WorkspaceDockDocuments documents(&tabs, &stack, host);
    PreviewDocService doc(&service);
    DataPreviewTabs preview;
    preview.setDocService(&doc);
    preview.setWorkspaceDocuments(&documents);

    QVERIFY(preview.openDocumentById(QStringLiteral("preview:model-well:42")));
    QCOMPARE(tabs.count(), 1);
    QCOMPARE(tabs.tabText(0), QStringLiteral("SYNTH-1"));
    QCOMPARE(preview.currentAssetKey(), QStringLiteral("model-well:42"));
    const int count = tabs.count();
    for (const QString &id : {QStringLiteral("preview:model-well:0"),
                              QStringLiteral("preview:model-well:042"),
                              QStringLiteral("preview:model-well:+42"),
                              QStringLiteral("preview:model-well:abc"),
                              QStringLiteral("preview:model-well:999")})
      QVERIFY(!preview.openDocumentById(id));
    QCOMPARE(tabs.count(), count);

    CatalogEntity duplicate = well;
    duplicate.id = "well-duplicate";
    duplicate.name = "SYNTH-2";
    QVERIFY(service.catalog()->addEntity(duplicate, &error));
    QVERIFY(!preview.openDocumentById(QStringLiteral("preview:model-well:42")));
    QCOMPARE(tabs.count(), count);
  }
  void openDocumentByIdRejectsMissingAssetWithoutCreatingTab() {
    QTemporaryDir tmp;
    PaleoProjectStore store;
    DataImportService service(&store);
    service.setProjectDir(tmp.path());
    PreviewDocService doc(&service);
    DataPreviewTabs preview;
    preview.setDocService(&doc);
    QVERIFY(!preview.openDocumentById(QStringLiteral("preview:missing-asset")));
    QCOMPARE(preview.tabCount(), 0);
  }
};
QTEST_MAIN(TestModelWellSelection)
#include "tst_modelwellselection.moc"

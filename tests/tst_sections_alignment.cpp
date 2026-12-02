#include "domain/seismic/sectiongeometry.h"
#include "domain/seismic/sectionwellprojector.h"
#include "domain/seismic/timedepthmodel.h"
#include "linkage/seismicmaplink.h"
#include "qgis/mappingartifactwriter.h"
#include "services/paleotaskservice.h"
#include "services/seismictaskservice.h"
#include "ui/seismicsection/sectionsetupdialog.h"
#include "ui/seismicsection/seismicsectiondockwidget.h"
#include "workflow/sectionworkbench.h"
#include "sectionalignmentfixtures.h"
#include <QAction>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QFile>
#include <QListWidget>
#include <QLabel>
#include <QPushButton>
#include <QToolButton>
#include <QTemporaryDir>
#include <QTextStream>
#include <QtEndian>
#include <QtTest>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <qgsapplication.h>
#include <qgsexpression.h>
#include <qgsexpressioncontext.h>
#include <qgsmapcanvas.h>
#include <qgsvectordataprovider.h>
#include <qgsvectorlayer.h>
#include <qgsvectorlayerlabeling.h>

class TestSectionsAlignment : public QObject {
  Q_OBJECT
private slots:
  void strictTimeDepth() {
    // BIZ-12: Defensive check ordering for empty model and non-finite inputs
    seismic::TimeDepthModel emptyModel;
    QVERIFY(std::isnan(emptyModel.DepthToTwtMs(std::numeric_limits<double>::quiet_NaN())));
    QVERIFY(std::isnan(emptyModel.DepthToTwtMs(std::numeric_limits<double>::infinity())));
    QVERIFY(std::isnan(emptyModel.DepthToTwtMs(-std::numeric_limits<double>::infinity())));
    QVERIFY(std::isnan(emptyModel.TwtMsToDepth(std::numeric_limits<double>::quiet_NaN())));
    QVERIFY(std::isnan(emptyModel.TwtMsToDepth(std::numeric_limits<double>::infinity())));
    QVERIFY(std::isnan(emptyModel.TwtMsToDepth(-std::numeric_limits<double>::infinity())));
    emptyModel.setVelocity(2000.0);
    QCOMPARE(emptyModel.DepthToTwtMs(100.0), 100.0);
    QCOMPARE(emptyModel.TwtMsToDepth(100.0), 100.0);

    seismic::TimeDepthModel model;
    QVERIFY(model.setCheckshots({{100, 80}, {200, 130}, {500, 250}}));
    QCOMPARE(model.DepthToTwtMs(100.0), 80.0);   // exact front
    QCOMPARE(model.DepthToTwtMs(500.0), 250.0);  // exact back
    QCOMPARE(model.TwtMsToDepth(80.0), 100.0);   // exact front
    QCOMPARE(model.TwtMsToDepth(250.0), 500.0);  // exact back
    QCOMPARE(model.DepthToTwtMs(350), 190.0);
    QCOMPARE(model.TwtMsToDepth(190), 350.0);
    QVERIFY(std::isnan(model.DepthToTwtMs(501)));
    QVERIFY(std::isnan(model.DepthToTwtMs(99.9)));
    QVERIFY(std::isnan(model.TwtMsToDepth(79)));
    QVERIFY(std::isnan(model.TwtMsToDepth(250.1)));
    QVERIFY(std::isnan(model.DepthToTwtMs(std::numeric_limits<double>::quiet_NaN())));
    QVERIFY(std::isnan(model.DepthToTwtMs(std::numeric_limits<double>::infinity())));
    QVERIFY(std::isnan(model.TwtMsToDepth(std::numeric_limits<double>::quiet_NaN())));
    QVERIFY(std::isnan(model.TwtMsToDepth(std::numeric_limits<double>::infinity())));
    QVERIFY(!model.setCheckshots({{100, 100}, {200, 90}}));
    QVERIFY(!model.setCheckshots({{100, 100}, {100, 150}}));
    QVERIFY(!model.setCheckshots({{100, 100}}));
    QCOMPARE(model.DepthToTwtMs(350), 190.0); // bad edit is atomic
  }
  void bentAnisotropicGeometry() {
    auto g = seismic::SectionGeometry::fromColumns(
        {{0, 0}, {10, 0}, {10, 10}}, {{0, 0}, {100, 0}, {100, 300}},
        {0, 5, 10, 15, 20});
    QCOMPARE(g.distancesM, (std::vector<float>{0, 50, 100, 250, 400}));
    QCOMPARE(g.coordinates[3].x, 100.0);
    QCOMPARE(g.coordinates[3].y, 150.0);
    seismic::SectionWellInfo w;
    w.surfaceX = 110;
    w.surfaceY = 150;
    w.calibrated = true;
    w.tops.push_back({"H", 500, 450, 900});
    auto wells = seismic::SectionWellProjector::ProjectWells(
        {{0, 0}, {100, 0}, {100, 300}}, {}, {0, 50, 100, 250, 400}, {w}, 20);
    QCOMPARE(wells.front().tracePosition, 3.0);
    QCOMPARE(wells.front().offsetDistanceM, -10.0);
    QCOMPARE(wells.front().tops.front().twtMs,
             900.0); // keep per-well calibration
  }
  void independentCalibrationAndVersions() {
    QTemporaryDir dir;
    DataCatalog catalog;
    QVERIFY(catalog.open(dir.path()));
    for (int i = 1; i <= 2; ++i) {
      CatalogEntity e;
      e.id = QString("well-%1").arg(i);
      e.name = QString("A%1").arg(i);
      e.entityType = "well";
      e.hasSurface = true;
      e.surfaceX = i * 100;
      e.surfaceY = 0;
      e.coordinateStatus = "untransformed";
      e.td = 350;
      QVERIFY(catalog.addEntity(e));
      QVERIFY(addSectionLogFixture(catalog,e.id));
      CatalogAsset a;
      a.id = QString("td-%1").arg(i);
      a.type = "time_depth";
      a.displayName = a.id;
      QVERIFY(catalog.addAsset(a));
      const auto path = dir.filePath(a.id + ".dat");
      QFile file(path);
      QVERIFY(file.open(QIODevice::WriteOnly));
      file.write("# TIME TVDSS TVD MD\n100 0 100 150\n200 0 200 350\n");
      file.close();
      CatalogVersion v;
      v.id = "v-" + a.id;
      v.assetId = a.id;
      v.managed = false;
      v.path = path;
      v.stage = "RAW";
      QVERIFY(catalog.addVersion(v));
      EntityAssetLink l;
      l.entityId = e.id;
      l.entityType = "well";
      l.role = "time_depth";
      l.assetId = a.id;
      QVERIFY(catalog.addLink(l));
    }
    SectionWorkbench work(&catalog);
    QString error;
    auto rows = work.wells();
    QCOMPARE(rows.size(), 2);
    QVERIFY(rows[0].toMap().value("status").toString().contains("TVD / MD"));
    auto data = work.sectionWells();
    QCOMPARE(data[0].bottomTwtMs, 200.0);
    CatalogEntity bare;
    bare.id = QStringLiteral("well-3");
    bare.name = QStringLiteral("Z9");
    bare.entityType = QStringLiteral("well");
    bare.hasSurface = true;
    bare.surfaceX = 300;
    bare.surfaceY = 0;
    bare.coordinateStatus = QStringLiteral("untransformed");
    bare.td = 350;
    QVERIFY(catalog.addEntity(bare));
    const auto placed = work.sectionWells();
    const auto bareWell = std::find_if(placed.begin(), placed.end(), [](const auto &well) {
      return well.wellId == QLatin1String("well-3");
    });
    QVERIFY(bareWell != placed.end()); // A selected route may retain this known surface location.
    QVERIFY(bareWell->requiresSpatialPath&&bareWell->trajectory.empty());
    QVERIFY(std::isnan(bareWell->bottomTwtMs)); // Still never invent a default-velocity bore.
    QVERIFY(work.setCalibration("well-1", false, 2500, 25, &error));
    data = work.sectionWells();
    QCOMPARE(data[0].bottomTwtMs, 225.0);
    QCOMPARE(data[1].bottomTwtMs, 200.0);
    auto route = work.wellRoute({"well-2", "well-1"}, &error);
    QCOMPARE(route[0].x, 200.0);
    QCOMPARE(route[1].x, 100.0);
    QVERIFY(work.wellRoute({"well-1", "well-1"}, &error).empty());
    QVERIFY(work.save("A2-A1", route, "/survey.sgy", "H1", &error,{"well-2","well-1"}));
    const auto id = work.savedSections().front().toMap().value("id").toString();
    const auto version = catalog.versionById(id);
    QVERIFY(version.parentVersionIds.contains("v-td-1"));
    QVERIFY(
        QFile::exists(DataCatalog::resolvedVersionPath(dir.path(), version)));
    SectionWorkbench reopened(&catalog);
    QCOMPARE(reopened.restore(id, &error).value("well_ids").toStringList(),QStringList({"well-2","well-1"}));
    QCOMPARE(reopened.sectionWells()[0].bottomTwtMs, 225.0);
    QVERIFY(reopened.setCalibration("well-1", true, 2000, -10, &error));
    QCOMPARE(reopened.sectionWells()[0].bottomTwtMs, 340.0);
    QVERIFY(reopened.save("A2-A1", route, "/survey.sgy", "H1", &error));
    const auto next = catalog.versionById(
        reopened.savedSections().front().toMap().value("id").toString());
    QCOMPARE(next.versionNumber, 2);
    QVERIFY(next.parentVersionIds.contains(id));
  }
  void engineExtractionLatestWinsAndMapClick() {
    QTemporaryDir dir;
    const auto path = dir.filePath("section.sgy");
    QFile file(path);
    QVERIFY(file.open(QIODevice::WriteOnly));
    file.write(QByteArray(3200, ' '));
    QByteArray binary(400, 0);
    auto put16 = [](QByteArray &data, int offset, qint16 value) {
      qToBigEndian(value, reinterpret_cast<uchar *>(data.data()) + offset);
    };
    auto put32 = [](QByteArray &data, int offset, qint32 value) {
      qToBigEndian(value, reinterpret_cast<uchar *>(data.data()) + offset);
    };
    put16(binary, 12, 4);
    put16(binary, 16, 2000);
    put16(binary, 20, 64);
    put16(binary, 24, 5);
    put16(binary,54,1);
    file.write(binary);
    for (int il = 0; il < 4; ++il)
      for (int xl = 0; xl < 4; ++xl) {
        QByteArray header(240, 0);
        put32(header, 0, il * 4 + xl + 1);
        put32(header, 188, 1000 + il);
        put32(header, 192, 2000 + xl);
        put16(header,108,50); // source axis, independent of the dock's stale value
        put16(header,70,1);put16(header,88,1);
        put32(header,180,il*100);put32(header,184,xl*200);
        put16(header, 114, 64);
        file.write(header);
        QByteArray samples(64 * 4, 0);
        for (int k = 0; k < 64; ++k) {
          const float v = std::sin(k * .4f + il + xl);
          quint32 bits;
          std::memcpy(&bits, &v, 4);
          qToBigEndian(bits, reinterpret_cast<uchar *>(samples.data()) + 4 * k);
        }
        file.write(samples);
      }
    file.close();
    auto volume = std::make_shared<seismic::SgyVolume>();
    std::string error;
    QVERIFY2(volume->Load(path.toStdString(), error), error.c_str());
    PaleoTaskService tasks;
    seismic::SeismicTaskService service(&tasks);
    seismic::SeismicSectionDockWidget dock;
    dock.setTaskService(&service);
    dock.resize(1100, 500);
    dock.show();
    dock.setTimeOriginMs(999);
    QSignalSpy done(
        &dock, &seismic::SeismicSectionDockWidget::sectionExtractionFinished);
    dock.extractSectionFromVolumeAsync(volume, {{1000, 2000}, {1003, 2000}},
                                       "old", {{0, 0}, {300, 0}});
    seismic::SectionWellInfo w;
    w.wellName = "A1";
    w.wellId="A1";
    w.surfaceX = 300;
    w.surfaceY = 100;
    w.calibrated = true;
    w.bottomTwtMs = 170;
    w.trajectory={{0,0,300,100,90},{100,100,300,100,qQNaN()},{200,200,300,100,150}};
    w.alignmentStatus = "时深表";
    w.tops.push_back({"H1", 120, 100, 100});
    dock.extractSectionFromVolumeAsync(
        volume, {{1000, 2000}, {1003, 2000}, {1003, 2003}}, "current",
        {{0, 0}, {300, 0}, {300, 600}}, {w});
    w.bottomTwtMs=172.;w.trajectory.front().twtMs=91.;dock.setCandidateWells({w});
    QTRY_VERIFY_WITH_TIMEOUT(done.count() == 1, 10000);
    QVERIFY(done[0][0].toBool());
    QVERIFY(dock.hasRoute());
    QCOMPARE(dock.canvas()->startSampleMs(), 50.0);
    QCOMPARE(dock.canvas()->totalDistanceM(), 900.0);
    const auto trajectory=dock.canvas()->wellTrajectories();QCOMPARE(trajectory.size(),size_t(1));
    QCOMPARE(trajectory[0].bottomTwtMs,172.);QCOMPARE(trajectory[0].vertices[0].twtMs,91.);
    QVERIFY(std::isnan(trajectory[0].vertices[1].twtMs));QCOMPARE(trajectory[0].vertices[2].twtMs,150.);
    for(auto *label:dock.findChildren<QLabel*>())QVERIFY(!label->text().contains(QStringLiteral("时深用默认均速")));
    w.bottomTwtMs=175.;w.trajectory.front().twtMs=95.;dock.setCandidateWells({w});
    QCOMPARE(dock.canvas()->wells().front().bottomTwtMs,175.);
    QCOMPARE(dock.canvas()->wellTrajectories().front().vertices.front().twtMs,95.);
    QSignalSpy clicked(dock.canvas(),
                       &seismic::SeismicSectionCanvas::traceClicked);
    const int col = dock.canvas()->traceCount() - 2;
    QPoint at(qRound(dock.canvas()->traceToPixelX(col)),
              qRound(dock.canvas()->timeToPixelY(100)));
    QTest::mouseClick(dock.canvas(), Qt::LeftButton, Qt::NoModifier, at);
    QCOMPARE(clicked.count(), 1);
    QCOMPARE(clicked[0][4].toDouble(), 300.0);
    QVERIFY(clicked[0][5].toDouble() > 0);
    dock.grab().save("/tmp/paleo-linked-section.png");
    QgsMapCanvas map;
    map.setDestinationCrs(QgsCoordinateReferenceSystem("EPSG:3857"));
    SeismicMapLink link(&map, nullptr);
    link.setActiveVolume(volume);
    SurveyGridGeometry grid;
    grid.valid = true;
    grid.a = 100;
    grid.d = 100;
    grid.p1Inline = 1000;
    grid.p1Xline = 2000;
    grid.inlineMin = 1000;
    grid.inlineMax = 1003;
    grid.xlineMin = 2000;
    grid.xlineMax = 2003;
    link.setGridGeometry(grid);
    int requests = 0;
    connect(&link, &SeismicMapLink::sectionExtractRequested, this,
            [&] { ++requests; });
    link.triggerSectionFromMapPolyline({{0, 0}, {10000, 10000}, {200, 200}});
    QCOMPARE(requests, 0);
    link.triggerSectionFromMapPolyline({{0, 0}, {100, 200}, {200, 200}});
    QCOMPARE(requests, 1);
    // Both terminal wells deviate past the survey. Keep the two heads in order
    // and extract actual edge traces on both sides.
    seismic::SectionWellInfo first,last;
    first.wellId="first";first.surfaceX=100;first.surfaceY=100;
    first.trajectory={{0,0,100,100,50},{100,80,-300,-300,140}};
    last.wellId="last";last.surfaceX=200;last.surfaceY=200;
    last.trajectory={{0,0,200,200,50},{100,80,600,600,140}};
    seismic::WellCurveItem gr;
    gr.curveName="GR";gr.depthsM={0,100};gr.twtMs={50,140};gr.values={20,80};
    first.curves.push_back(gr);
    auto *curvesAction=dock.findChild<QAction*>("sectionShowWellCurves");
    QVERIFY(curvesAction&&curvesAction->isChecked()&&dock.canvas()->showWellCurves());
    curvesAction->trigger();
    done.clear();
    connect(&link,&SeismicMapLink::sectionExtractRequested,this,
      [&](auto v,const auto &path,const QString &title,const auto &line,const QStringList &ids,
          const std::vector<seismic::SectionWellInfo> &wells) {
        QCOMPARE(ids,QStringList({"first","last"}));
        if(wells.empty()){
          // Restored sections carry the saved route and IDs. The workbench supplies its current well data.
          dock.extractSectionFromVolumeAsync(v,path,title,line,{first,last},ids);
          return;
        }
        QCOMPARE(line.size(),size_t(4));
        for(int i=0;i<4;++i){QCOMPARE(line[i].x,i*100.);QCOMPARE(line[i].y,i*100.);}
        QCOMPARE(wells.size(),size_t(2));
        dock.extractSectionFromVolumeAsync(v,path,title,line,wells,ids);
      });
    auto *horizons=dock.findChild<QToolButton*>("sectionHorizonToggle");QVERIFY(horizons);
    QVERIFY(!horizons->isChecked());
    DataCatalog catalog;QString restoreError;
    QVERIFY2(catalog.open(dir.path(),&restoreError),qPrintable(restoreError));
    SectionWorkbench saved(&catalog);
    QVERIFY2(saved.save("ordered",{{100,100},{200,200}},path,"H1",&restoreError,{"first","last"}),qPrintable(restoreError));
    const auto savedSections=saved.savedSections();QCOMPARE(savedSections.size(),1);
    const auto version=savedSections.front().toMap().value("id").toString();
    SectionWorkbench reopened(&catalog);
    const auto restore = [&]{
      const auto state=reopened.restore(version,&restoreError,path);QVERIFY2(!state.isEmpty(),qPrintable(restoreError));
      QVector<QgsPointXY> route;
      for(const auto &entry:state.value("route").toList()){
        const auto point=entry.toMap();route.append(QgsPointXY(point.value("x").toDouble(),point.value("y").toDouble()));
      }
      link.triggerSectionFromMapPolyline(route,"saved",state.value("well_ids").toStringList());
    };
    restore();QTRY_COMPARE_WITH_TIMEOUT(done.count(),1,10000);QVERIFY(done.front().front().toBool());
    QVERIFY(horizons->isChecked());QVERIFY(dock.canvas()->horizonOverlaysVisible());
    const auto restored=dock.canvas()->wells();QCOMPARE(restored.size(),size_t(2));
    QVERIFY(restored.front().selectedForSection&&restored.back().selectedForSection);
    QCOMPARE(restored.front().wellId,QString("first"));QCOMPARE(restored.front().curves.size(),size_t(1));
    QCOMPARE(restored.front().curves.front().curveName,QString("GR"));
    QVERIFY(!dock.canvas()->showWellCurves());
    horizons->setChecked(false);done.clear();restore();
    QTRY_COMPARE_WITH_TIMEOUT(done.count(),1,10000);QVERIFY(done.front().front().toBool());
    QVERIFY(!horizons->isChecked());QVERIFY(!dock.canvas()->horizonOverlaysVisible());
    done.clear();
    link.triggerSectionFromWellRoute({{100,100},{200,200}},{first,last},{"first","last"});
    QTRY_COMPARE_WITH_TIMEOUT(done.count(),1,10000);
    QVERIFY(done.front().front().toBool());QVERIFY(!curvesAction->isChecked()&&!dock.canvas()->showWellCurves());
    const auto ordered=dock.canvas()->wells();QCOMPARE(ordered.size(),size_t(2));
    QVERIFY(ordered.front().trajectory.back().tracePosition<0.);
    QVERIFY(ordered.back().trajectory.back().tracePosition>dock.canvas()->traceCount()-1);
    done.clear();dock.setTimeOriginMs(-100);
    dock.extractSliceAsync(seismic::SgySliceType::Inline,1000);
    QTRY_COMPARE_WITH_TIMEOUT(done.count(),1,10000);QVERIFY(done[0][0].toBool());
    QCOMPARE(dock.canvas()->startSampleMs(),50.);QCOMPARE(dock.canvas()->sampleIntervalMs(),2.);
    QCOMPARE(dock.canvas()->sectionRef().t0Ms,50.);
    QgsMapCanvas locating;locating.setDestinationCrs(QgsCoordinateReferenceSystem::fromWkt(DataCatalog::localGridCrsWkt()));
    locating.setExtent(QgsRectangle(-100,-100,1000,1000));SeismicMapLink locator(&locating,nullptr);
    connect(dock.canvas(),&seismic::SeismicSectionCanvas::traceClicked,&locator,&SeismicMapLink::onSectionTraceClicked);
    QTest::mouseClick(dock.canvas(),Qt::LeftButton,Qt::NoModifier,
                     QPoint(qRound(dock.canvas()->traceToPixelX(2)),qRound(dock.canvas()->timeToPixelY(100))));
    QVERIFY(std::abs(locating.center().x())<1e-6);QVERIFY(std::abs(locating.center().y()-400)<1e-6);
    // Destruction before extraction completion must not deliver into a deleted
    // widget.
    auto *closing = new seismic::SeismicSectionDockWidget;
    closing->setTaskService(&service);
    closing->extractSectionFromVolumeAsync(volume, {{1000, 2000}, {1003, 2003}},
                                           "closing", {{0, 0}, {300, 600}});
    delete closing;
  }
  void labelExpressionsFollowAttributes() {
    for (const auto &geometry : {"Point", "Polygon"}) {
      QgsVectorLayer layer(QString(geometry) +
                               "?field=name:string&field=facies_code:integer&"
                               "field=facies_label:string",
                           "facies", "memory");
      QVERIFY(layer.isValid());
      MappingArtifactWriter::applyFaciesLabels(&layer, 3);
      QVERIFY(layer.labelsEnabled());
      QgsExpression expr(layer.labeling()->settings().fieldName);
      QVERIFY(!expr.hasParserError());
      QgsFeature f(layer.fields());
      f.setAttribute("name", "A1");
      f.setAttribute("facies_label", "河道");
      QgsExpressionContext ctx;
      ctx.setFields(layer.fields());
      ctx.setFeature(f);
      QCOMPARE(expr.evaluate(&ctx).toString(), QString("A1\n河道"));
      f.setAttribute("facies_label", "湖泊");
      ctx.setFeature(f);
      QCOMPARE(expr.evaluate(&ctx).toString(), QString("A1\n湖泊"));
      f.setAttribute("facies_label", QVariant());
      ctx.setFeature(f);
      QVERIFY(expr.evaluate(&ctx).toString().contains("其他 / 未分类"));
      MappingArtifactWriter::applyFaciesLabels(&layer, 0);
      QVERIFY(!layer.labelsEnabled());
    }
  }
  void setupWaitsForSeismicGeometryAndKeepsWellSelection(){
    SectionSetupDialog dialog;
    const QVariantList rows{QVariantMap{{"id","A"},{"name","A"},{"coordinates",true}},QVariantMap{{"id","B"},{"name","B"},{"coordinates",true}}};
    dialog.setWells(rows);dialog.applyWellOrder({"A","B"});
    auto *build=dialog.findChild<QPushButton *>("buildWellSection");
    auto *draw=dialog.findChild<QPushButton *>("drawArbitrarySection");
    QVERIFY(!build->isEnabled());QVERIFY(!draw->isEnabled());
    dialog.setSeismicState(true);QVERIFY(build->isEnabled());QVERIFY(draw->isEnabled());
    dialog.setSeismicState(false,"source failed");dialog.setWells(rows);
    QVERIFY(!build->isEnabled());QCOMPARE(dialog.checkedWellIds(),(QStringList{"A","B"}));
    dialog.setSeismicState(true);QVERIFY(build->isEnabled());
  }
  void setupIntentsAndSelectionSurviveRefresh() {
    SectionSetupDialog dialog;
    dialog.setSeismicState(true);
    QVariantList rows{QVariantMap{{"id", "w1"},
                                  {"name", "A1"},
                                  {"coordinates", true},
                                  {"velocity", 2500}},
                      QVariantMap{{"id", "w2"},
                                  {"name", "A2"},
                                  {"coordinates", true},
                                  {"velocity", 2500}}};
    dialog.setWells(rows);
    auto *list = dialog.findChild<QListWidget *>("sectionWells");
    QVERIFY(list);
    list->item(0)->setCheckState(Qt::Checked);
    list->item(1)->setCheckState(Qt::Checked);
    auto *first = list->takeItem(0);
    list->addItem(first);
    list->setCurrentRow(1);
    dialog.setWells(rows);
    QSignalSpy build(&dialog, &SectionSetupDialog::buildRequested);
    dialog.findChild<QPushButton *>("buildWellSection")->click();
    QCOMPARE(build.count(), 1);
    QCOMPARE(build[0][0].toStringList(), QStringList({"w2", "w1"}));
    QSignalSpy alignment(&dialog, &SectionSetupDialog::calibrationRequested);
    dialog.findChild<QDoubleSpinBox *>("alignmentShift")->setValue(32);
    dialog.findChild<QPushButton *>("applyAlignment")->click();
    QCOMPARE(alignment[0][0].toString(), QString("w1"));
    QCOMPARE(alignment[0][3].toDouble(), 32.0);
    dialog.show();
    QTest::qWait(50);
    dialog.grab().save("/tmp/paleo-section-setup.png");
  }
  // 吸附井序落盘：applyWellOrder 把给定序置顶并勾选，其余保相对序置未勾选。
  void applyWellOrderReordersAndChecks() {
    SectionSetupDialog dialog;
    dialog.setSeismicState(true);
    QVariantList rows{QVariantMap{{"id", "A"}, {"name", "A"}, {"coordinates", true}},
                      QVariantMap{{"id", "B"}, {"name", "B"}, {"coordinates", true}},
                      QVariantMap{{"id", "C"}, {"name", "C"}, {"coordinates", true}},
                      QVariantMap{{"id", "D"}, {"name", "D"}, {"coordinates", true}}};
    dialog.setWells(rows);
    dialog.applyWellOrder({"C", "A"});
    QCOMPARE(dialog.checkedWellIds(), QStringList({"C", "A"}));
    auto *list = dialog.findChild<QListWidget *>("sectionWells");
    QVERIFY(list);
    QCOMPARE(list->count(), 4);
    // 列表序 = 吸附序置顶，其余保持原相对序缀后
    QCOMPARE(list->item(0)->data(Qt::UserRole).toMap().value("id").toString(),
             QString("C"));
    QCOMPARE(list->item(1)->data(Qt::UserRole).toMap().value("id").toString(),
             QString("A"));
    QCOMPARE(list->item(2)->data(Qt::UserRole).toMap().value("id").toString(),
             QString("B"));
    QCOMPARE(list->item(3)->data(Qt::UserRole).toMap().value("id").toString(),
             QString("D"));
    // 未知 id 不落行（吸附后井被删的边界——按现存行落）
    dialog.applyWellOrder({"D", "ZZ"});
    QCOMPARE(dialog.checkedWellIds(), QStringList({"D"}));
    // 门控：勾选 <2 时生成与重排按钮双双收回
    QVERIFY(!dialog.findChild<QPushButton *>("buildWellSection")->isEnabled());
    QVERIFY(!dialog.findChild<QPushButton *>("spatialReorderBtn")->isEnabled());
    dialog.applyWellOrder({"D", "B"});
    QVERIFY(dialog.findChild<QPushButton *>("buildWellSection")->isEnabled());
    QVERIFY(dialog.findChild<QPushButton *>("spatialReorderBtn")->isEnabled());
    // 重复井序兜底：折线回环（如 B→A→B）不得让同一口井出现两行或双计勾选。
    // 放在门控断言之后——本步把勾选置为 2，会破坏上面「勾选 <2 → 按钮收回」前置。
    dialog.applyWellOrder({"B", "A", "B"});
    QCOMPARE(dialog.checkedWellIds(), QStringList({"B", "A"}));
    QCOMPARE(list->count(), 4); // 一行一井，不增行
  }

  // 「按空间关系重排」菜单：勾选 <2 禁用；动作发 spatialReorderRequested
  // （mode + 当前勾选井列表序）。
  void spatialReorderButtonGateAndSignal() {
    SectionSetupDialog dialog;
    QVariantList rows{QVariantMap{{"id", "A"}, {"name", "A"}, {"coordinates", true}},
                      QVariantMap{{"id", "B"}, {"name", "B"}, {"coordinates", true}},
                      QVariantMap{{"id", "D"}, {"name", "D"}, {"coordinates", true}}};
    dialog.setWells(rows);
    auto *btn = dialog.findChild<QPushButton *>("spatialReorderBtn");
    QVERIFY(btn);
    QVERIFY(!btn->isEnabled()); // 勾选 <2 禁用
    dialog.applyWellOrder({"B", "D"});
    QVERIFY(btn->isEnabled());
    QSignalSpy spy(&dialog, &SectionSetupDialog::spatialReorderRequested);
    auto *nearest = dialog.findChild<QAction *>("spatialReorderNearest");
    QVERIFY(nearest);
    nearest->trigger();
    QCOMPARE(spy.count(), 1);
    QCOMPARE(spy[0][0].toString(), QString("nearest"));
    QCOMPARE(spy[0][1].toStringList(), QStringList({"B", "D"}));
    auto *pca = dialog.findChild<QAction *>("spatialReorderPca");
    QVERIFY(pca);
    pca->trigger();
    QCOMPARE(spy.count(), 2);
    QCOMPARE(spy[1][0].toString(), QString("pca"));
  }

  void extractionAndCachePreserveDistanceScale() {
    const QString project=qEnvironmentVariable("PALEO_SECTION_TEST_PROJECT");
    const QString sgyPath=qEnvironmentVariable("PALEO_SECTION_TEST_SEGY");
    if(project.isEmpty()||sgyPath.isEmpty())QSKIP("Optional external-data check: set PALEO_SECTION_TEST_PROJECT and PALEO_SECTION_TEST_SEGY");
    DataCatalog catalog;
    QVERIFY(catalog.open(project));
    SectionWorkbench workbench(&catalog);
    QString error;
    const auto points = workbench.wellRoute({"well-A1", "well-A2", "well-A3", "well-A4", "well-A5"}, &error);
    QCOMPARE(points.size(), 5);
    auto volume = std::make_shared<seismic::SgyVolume>();
    std::string err;
    if (!volume->Load(sgyPath.toStdString(), err)) return;
    QgsMapCanvas map;
    SeismicMapLink link(&map, nullptr);
    link.setActiveVolume(volume);
    QVector<QgsPointXY> line;
    for (const auto &p : points) line << QgsPointXY(p.x, p.y);
    std::vector<glm::ivec2> pathPoints;
    std::vector<glm::dvec2> mapPolyline;
    connect(&link, &SeismicMapLink::sectionExtractRequested, [&](std::shared_ptr<const seismic::SgyVolume>, std::vector<glm::ivec2> p, QString, std::vector<glm::dvec2> l) {
      pathPoints = p;
      mapPolyline = l;
    });
    link.triggerSectionFromMapPolyline(line, "连井剖面 · 5 口井");
    QCOMPARE(pathPoints.size(), 5);

    PaleoTaskService paleoTasks;
    seismic::SeismicTaskService taskSvc;
    taskSvc.setTaskService(&paleoTasks);
    seismic::SeismicSectionDockWidget dock;
    dock.setTaskService(&taskSvc);
    dock.resize(1100, 500);
    dock.show();

    // 1st extraction (fresh extraction)
    QSignalSpy done(&dock, &seismic::SeismicSectionDockWidget::sectionExtractionFinished);
    dock.extractSectionFromVolumeAsync(volume, pathPoints, "连井剖面 · 5 口井", mapPolyline, workbench.sectionWells());
    QTRY_VERIFY_WITH_TIMEOUT(done.count() == 1, 30000);
    QVERIFY(done[0][0].toBool());
    const double dist1 = dock.canvas()->totalDistanceM();
    QVERIFY(dist1 > 20000.0);
    const auto wells1 = dock.canvas()->wells();
    QVERIFY(wells1.size() >= 5);
    // Well A5 is near 23km, should be mapped near the right end (> 700 traces)
    const auto itA5 = std::find_if(wells1.begin(), wells1.end(), [](const auto &w) { return w.wellName == "A5"; });
    QVERIFY(itA5 != wells1.end());
    QVERIFY(itA5->tracePosition > 700.0);

    // 2nd extraction (cache hit) must preserve identical distance scale and trace positions
    QSignalSpy done2(&dock, &seismic::SeismicSectionDockWidget::sectionExtractionFinished);
    dock.extractSectionFromVolumeAsync(volume, pathPoints, "连井剖面 · 5 口井", mapPolyline, workbench.sectionWells());
    QTRY_VERIFY_WITH_TIMEOUT(done2.count() == 1, 30000);
    QVERIFY(done2[0][0].toBool());
    const double dist2 = dock.canvas()->totalDistanceM();
    QCOMPARE(dist2, dist1);
    const auto wells2 = dock.canvas()->wells();
    const auto itA5Cached = std::find_if(wells2.begin(), wells2.end(), [](const auto &w) { return w.wellName == "A5"; });
    QVERIFY(itA5Cached != wells2.end());
    QVERIFY(qAbs(itA5Cached->tracePosition - itA5->tracePosition) < 1.0);
  }
  // 曲线值单位：AC(US/FT) 换算到 µs/m、DEN(G/CC) 原样；未知非空单位拒绝叠加
  // 并在 alignmentStatus 如实注明（µs/ft 不换算 → 3.28× 速度误差，乘数级）。
  void curveValueUnitsConvertedOrRefused() {
    QTemporaryDir dir;
    DataCatalog catalog;
    QVERIFY(catalog.open(dir.path()));
    CatalogEntity e;
    e.id = QStringLiteral("well-u");
    e.name = QStringLiteral("U1");
    e.entityType = QStringLiteral("well");
    e.hasSurface = true;
    e.surfaceX = 100;
    e.surfaceY = 0;
    e.coordinateStatus = QStringLiteral("untransformed");
    e.td = 300;
    QVERIFY(catalog.addEntity(e));
    const auto writeLasWithUnits = [&dir](const QString &name,
                                          const QStringList &mnems,
                                          const QStringList &units) {
      const QString path = dir.filePath(name);
      QFile file(path);
      if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate))
        return QString();
      QTextStream out(&file);
      out << "~Version Information\n VERS. 2.0:\n WRAP. NO:\n";
      out << "~Well Information Block\n STRT.M 1000.0:\n STOP.M 1004.0:\n"
          << " STEP.M 1.0:\n NULL. -999.2500:\n WELL. U1:\n";
      out << "~Curve Information Block\n";
      for (int c = 0; c < mnems.size(); ++c)
        out << " " << mnems[c] << "." << units[c] << " :\n";
      out << "~A\n";
      for (int r = 0; r < 5; ++r) {
        out << QString::number(1000.0 + r, 'f', 2);
        for (int c = 1; c < mnems.size(); ++c)
          out << " " << QString::number(mnems[c] == QLatin1String("DEN") ? 2.35 : 55.0, 'f', 3);
        out << "\n";
      }
      file.close();
      return path;
    };
    const auto linkLog = [&catalog, &dir](const QString &assetId, const QString &path) {
      CatalogAsset a;
      a.id = assetId;
      a.type = QStringLiteral("well_log");
      a.displayName = assetId;
      QVERIFY(catalog.addAsset(a));
      CatalogVersion v;
      v.id = "v-" + assetId;
      v.assetId = assetId;
      v.managed = false;
      v.path = path;
      v.stage = QStringLiteral("RAW");
      QVERIFY(catalog.addVersion(v));
      EntityAssetLink l;
      l.entityId = QStringLiteral("well-u");
      l.entityType = QStringLiteral("well");
      l.role = QStringLiteral("well_log");
      l.assetId = assetId;
      l.isPrimary = true;
      QVERIFY(catalog.addLink(l));
    };
    const QString acFt =
        writeLasWithUnits(QStringLiteral("ac_ft.las"),
                          {QStringLiteral("DEPT"), QStringLiteral("AC")},
                          {QStringLiteral("M"), QStringLiteral("US/FT")});
    const QString den =
        writeLasWithUnits(QStringLiteral("den.las"),
                          {QStringLiteral("DEPT"), QStringLiteral("DEN")},
                          {QStringLiteral("M"), QStringLiteral("G/CC")});
    const QString acBad =
        writeLasWithUnits(QStringLiteral("ac_bad.las"),
                          {QStringLiteral("DEPT"), QStringLiteral("AC")},
                          {QStringLiteral("M"), QStringLiteral("QQ")});
    QVERIFY(!acFt.isEmpty() && !den.isEmpty() && !acBad.isEmpty());
    linkLog(QStringLiteral("ast-acft"), acFt);
    linkLog(QStringLiteral("ast-den"), den);
    linkLog(QStringLiteral("ast-acbad"), acBad);
    QVERIFY(addSectionTimeDepthFixture(catalog,e.id));

    SectionWorkbench work(&catalog);
    const auto data = work.sectionWells();
    QCOMPARE(data.size(), 1);
    const seismic::SectionWellInfo &well = data.front();
    // 每文件取一条曲线：AC(US/FT) 与 DEN(G/CC) 叠加，AC(QQ) 被拒。
    QCOMPARE(well.curves.size(), size_t(2));
    const seismic::WellCurveItem *ac = nullptr;
    const seismic::WellCurveItem *denCurve = nullptr;
    for (const auto &c : well.curves) {
      if (seismic::baseCurveMnemonic(c.curveName) == QLatin1String("AC"))
        ac = &c;
      if (seismic::baseCurveMnemonic(c.curveName) == QLatin1String("DEN"))
        denCurve = &c;
    }
    QVERIFY(ac && denCurve);
    // 跨文件 AC 重名 → 限定名「AC@ac_ft」仍须命中声波族换算（整名比较会
    // 静默绕过）：55 µs/ft → 55/0.3048 ≈ 180.446 µs/m（Z=ρ·V 的 µs/m 口径）。
    QVERIFY(ac->curveName.startsWith(QStringLiteral("AC")));
    QCOMPARE(ac->values.size(), std::size_t(5));
    QVERIFY2(std::abs(ac->values.front() - 55.0 / 0.3048) < 1e-3,
             qPrintable(QStringLiteral("AC value %1").arg(ac->values.front())));
    QVERIFY(std::abs(denCurve->values.front() - 2.35) < 1e-6);
    // 主 AC（ac_bad，单位 QQ）被拒绝叠加并如实注明。
    QVERIFY(well.alignmentStatus.contains(QStringLiteral("单位未知")));
  }
  // opt-02：时深表只落一侧域列（MD-only / TVD-only）时，分层标记按该行
  // 自身另一域值经可用模型精确换算（与曲线 trajTwt 同口径）——旧实现把
  // 顶的 TVD/MD 数值当深度喂 2500 m/s 常速近似，同井曲线走严格表，剖面
  // 分层标记与曲线系统性错位（P1 井震对齐一致性）。
  void singleDomainTimeDepthTableTopsUseExactModel() {
    QTemporaryDir dir;
    DataCatalog catalog;
    QVERIFY(catalog.open(dir.path()));
    const auto addWell = [&](const QString &id, const QString &name) {
      CatalogEntity e;
      e.id = id;
      e.name = name;
      e.entityType = QStringLiteral("well");
      e.hasSurface = true;
      e.surfaceX = 100;
      e.surfaceY = 0;
      e.coordinateStatus = QStringLiteral("untransformed");
      e.td = 300;
      QVERIFY(catalog.addEntity(e));
      QVERIFY(addSectionLogFixture(catalog,e.id));
    };
    const auto linkAsset = [&](const QString &wellId, const QString &assetId,
                               const QString &type, const QString &role,
                               const QString &body) {
      CatalogAsset a;
      a.id = assetId;
      a.type = type;
      a.displayName = assetId;
      QVERIFY(catalog.addAsset(a));
      const auto path = dir.filePath(assetId + ".dat");
      QFile file(path);
      QVERIFY(file.open(QIODevice::WriteOnly));
      file.write(body.toUtf8());
      file.close();
      CatalogVersion v;
      v.id = "v-" + assetId;
      v.assetId = assetId;
      v.managed = false;
      v.path = path;
      v.stage = QStringLiteral("RAW");
      QVERIFY(catalog.addVersion(v));
      EntityAssetLink l;
      l.entityId = wellId;
      l.entityType = QStringLiteral("well");
      l.role = role;
      l.assetId = assetId;
      QVERIFY(catalog.addLink(l));
    };
    // 井 A：MD-only 时深表（TVD 列哨兵置空）+ 带 TVD 的分层。
    addWell(QStringLiteral("well-a"), QStringLiteral("A1"));
    linkAsset(QStringLiteral("well-a"), QStringLiteral("td-mdonly"),
              QStringLiteral("time_depth"), QStringLiteral("time_depth"),
              QStringLiteral("# TIME TVDSS TVD MD\n"
                             "80 0 -99999 100\n130 0 -99999 200\n"));
    linkAsset(QStringLiteral("well-a"), QStringLiteral("tops-a"),
              QStringLiteral("tops"), QStringLiteral("tops"),
              QStringLiteral("A1 H1 150 0 0 0 100\n"));
    // 井 B：TVD-only 时深表 + 无 TVD 分层 + 直井测斜（TVD≡MD 恒等）。
    addWell(QStringLiteral("well-b"), QStringLiteral("B1"));
    linkAsset(QStringLiteral("well-b"), QStringLiteral("td-tvdonly"),
              QStringLiteral("time_depth"), QStringLiteral("time_depth"),
              QStringLiteral("# TIME TVDSS TVD\n80 0 100\n130 0 200\n"));
    linkAsset(QStringLiteral("well-b"), QStringLiteral("tops-b"),
              QStringLiteral("tops"), QStringLiteral("tops"),
              QStringLiteral("B1 H1 150\n"));
    linkAsset(QStringLiteral("well-b"), QStringLiteral("dev-b"),
              QStringLiteral("well_deviation"), QStringLiteral("trajectory"),
              QStringLiteral("# Well : B1\n# MD INCL AZI\n0 0 90\n2000 0 90\n"));

    SectionWorkbench work(&catalog);
    const auto data = work.sectionWells();
    QCOMPARE(data.size(), 2);
    // 井 A：TVD 顶 100 + 仅 MD 表 → 经自身 MD=150 精确换算 = 105 ms
    //（旧实现：常速 2500 把 TVD 100 当深度 → 80 ms，先红）。
    QCOMPARE(data[0].tops.front().twtMs, 105.0);
    QVERIFY(data[0].alignmentStatus.contains(QStringLiteral("时深表")));
    // 井 B：MD 顶 150 + 仅 TVD 表 + 直井测斜 → tvdAt(150)=150 → 105 ms
    //（旧实现：常速 2500 把 MD 150 当深度 → 120 ms，先红）。
    QCOMPARE(data[1].tops.front().twtMs, 105.0);
    QVERIFY(data[1].alignmentStatus.contains(QStringLiteral("时深表")));
  }
};
int main(int argc, char **argv) {
  QgsApplication app(argc, argv, true);
  app.setPrefixPath(qEnvironmentVariable("QGIS_PREFIX_PATH"), true);
  app.initQgis();
  TestSectionsAlignment test;
  const int result = QTest::qExec(&test, argc, argv);
  QgsApplication::exitQgis();
  return result;
}
#include "tst_sections_alignment.moc"

#include <QtTest>
#include <QSignalSpy>
#include <qgsapplication.h>
#include <qgscoordinatereferencesystem.h>
#include <qgsfeature.h>
#include <qgsgeometry.h>
#include <qgsmapcanvas.h>
#include <qgsmaptool.h>
#include <qgsmaptoolpan.h>
#include <qgsmapsettings.h>
#include <qgsrectangle.h>
#include <qgssnappingutils.h>
#include <qgsvectorlayer.h>

#include "../src/catalog/datacatalog.h"
#include "../src/qgis/qgiscanvascontroller.h"
#include "../src/services/toolavailability.h"
#include "../src/metadata/paleoprojectstore.h"

// PaleoProjectStore real impl comes from paleo_core.

class TestCanvasTools : public QObject
{
  Q_OBJECT
private slots:
  void canvasIsUsableOffscreen();
  void nativeSnappingEnabled();
  void mapToolRoundtrip();
  void nativeToolSwitchStaysInSync();
  void broadcastGuardCoalesces();
  void toolGating();
  void zoomToLayerSkipsUnreachableCrs();
  void blankDrawingInitializesOnlyAnEmptyView();
  void drawingRevealsAnOffscreenBoundaryInCanvasCrs();
};

// (a) canvas() lazily creates a usable QgsMapCanvas offscreen
void TestCanvasTools::canvasIsUsableOffscreen()
{
  QgisCanvasController ctl;
  QgsMapCanvas *c = ctl.canvas();
  QVERIFY( c );
  QCOMPARE( ctl.canvas(), c ); // lazy-once: same instance on repeat access
  QVERIFY( c->mapSettings().flags().testFlag( Qgis::MapSettingsFlag::Antialiasing ) );
  QCOMPARE( c->canvasColor(), QColor( QStringLiteral( "#FFFFFF" ) ) );

  c->setExtent( QgsRectangle( 0, 0, 100, 100 ) );
  c->refresh();
  QCoreApplication::processEvents();
  QVERIFY( c->scale() > 0 );

  ctl.zoomToFullExtent(); // no layers → must not crash or wedge
}

// QGIS_NATIVE_ADOPTION：画布创建即装原生捕捉配置（QgsMapToolCapture/编辑
// 工具经 snappingUtils 自动拾取——钉死配置防回归成「捕捉零配置」）。
void TestCanvasTools::nativeSnappingEnabled()
{
  QgisCanvasController ctl;
  QgsMapCanvas *c = ctl.canvas();
  QVERIFY( c );
  const QgsSnappingConfig cfg = c->snappingUtils()->config();
  QVERIFY( cfg.enabled() );
  QCOMPARE( cfg.mode(), Qgis::SnappingMode::AllLayers );
  QVERIFY( cfg.typeFlag().testFlag( Qgis::SnappingType::Vertex ) );
  QCOMPARE( cfg.tolerance(), 10.0 );
  QCOMPARE( cfg.units(), Qgis::MapToolUnit::Pixels );
}

// (b) setMapTool/deactivateTool roundtrip
void TestCanvasTools::mapToolRoundtrip()
{
  QgisCanvasController ctl;
  QgsMapCanvas *c = ctl.canvas();
  QCOMPARE( ctl.activeTool(), nullptr );

  QgsMapToolPan *pan = new QgsMapToolPan( c );
  ctl.setMapTool( pan );
  QCOMPARE( ctl.activeTool(), static_cast<QgsMapTool *>( pan ) );
  QCOMPARE( c->mapTool(), static_cast<QgsMapTool *>( pan ) );

  ctl.deactivateTool(); // §42.15 Esc path
  QCOMPARE( ctl.activeTool(), nullptr );
  QCOMPARE( c->mapTool(), nullptr );

  // nullptr-safe: must not crash, must not wedge tracked state
  ctl.setMapTool( nullptr );
  QCOMPARE( ctl.activeTool(), nullptr );

  delete pan;
}

void TestCanvasTools::nativeToolSwitchStaysInSync()
{
  QgisCanvasController ctl;
  QgsMapCanvas *canvas = ctl.canvas();
  QgsMapToolPan first(canvas);
  ctl.setMapTool(&first);
  auto *native = new QgsMapToolPan(canvas);
  canvas->setMapTool(native); // editor/native widgets bypass the controller
  QCOMPARE(ctl.activeTool(), native);
  ctl.deactivateTool();
  QVERIFY(!canvas->mapTool());
  canvas->setMapTool(native);
  delete native;
  QVERIFY(!ctl.activeTool());
  ctl.deactivateTool();
}

// (c) §41.3 broadcast guard: nested begin/end balances, swallows echoes,
// fires exactly one coalesced re-broadcast at settle. No deadlock.
void TestCanvasTools::broadcastGuardCoalesces()
{
  QgisCanvasController ctl;
  QSignalSpy spy( &ctl, &QgisCanvasController::selectionBroadcast );
  QVERIFY( !ctl.broadcasting() );

  ctl.beginSelectionBroadcast();
  QVERIFY( ctl.broadcasting() );
  ctl.beginSelectionBroadcast(); // nested — echo swallowed, coalesced
  QVERIFY( ctl.broadcasting() );
  ctl.endSelectionBroadcast();   // inner end — outer window still in flight
  QVERIFY( ctl.broadcasting() );
  ctl.endSelectionBroadcast();   // settle → single coalesced re-broadcast
  QVERIFY( !ctl.broadcasting() );
  QCOMPARE( spy.count(), 1 );

  // Clean window: no nested echo → no re-broadcast owed
  spy.clear();
  ctl.beginSelectionBroadcast();
  QVERIFY( ctl.broadcasting() );
  ctl.endSelectionBroadcast();
  QVERIFY( !ctl.broadcasting() );
  QCOMPARE( spy.count(), 0 );
}

// (d) ToolAvailabilityService: global gate → per-layer busy → free (§35)
void TestCanvasTools::toolGating()
{
  PaleoProjectStore store;
  ToolAvailabilityService svc( &store );
  QSignalSpy spy( &svc, &ToolAvailabilityService::availabilityChanged );
  QString reason;

  // open gate + free layer → allowed
  QVERIFY2( svc.check( QStringLiteral( "layer_a" ), &reason ), qPrintable( reason ) );

  // global gate closed → denied with the gate's reason
  svc.setGlobalGate( false, QStringLiteral( "no project open" ) );
  QVERIFY( !svc.check( QStringLiteral( "layer_a" ), &reason ) );
  QVERIFY( reason.contains( QStringLiteral( "no project" ) ) );
  svc.setGlobalGate( true, QString() );

  // busy layer → denied, reason names the owning task
  svc.noteTaskOnLayer( QStringLiteral( "layer_a" ), QStringLiteral( "gridding-7" ),
                       QStringLiteral( "IDW interpolation" ) );
  QVERIFY( !svc.check( QStringLiteral( "layer_a" ), &reason ) );
  QVERIFY2( reason.contains( QStringLiteral( "gridding-7" ) ), qPrintable( reason ) );
  // sibling layer unaffected
  QVERIFY2( svc.check( QStringLiteral( "layer_b" ), &reason ), qPrintable( reason ) );

  // freed → allowed again
  svc.clearTaskOnLayer( QStringLiteral( "layer_a" ) );
  QVERIFY2( svc.check( QStringLiteral( "layer_a" ), &reason ), qPrintable( reason ) );

  // gate off, gate on, busy, free → one signal each
  QCOMPARE( spy.count(), 4 );
}

void TestCanvasTools::zoomToLayerSkipsUnreachableCrs()
{
  QgisCanvasController ctl;
  QgsMapCanvas *canvas = ctl.canvas();
  QVERIFY(canvas);
  canvas->resize(200, 200);
  canvas->setDestinationCrs(QgsCoordinateReferenceSystem::fromWkt(DataCatalog::localGridCrsWkt()));
  QVERIFY(canvas->mapSettings().destinationCrs().type() == Qgis::CrsType::Engineering);
  canvas->setExtent(QgsRectangle(0, 0, 1000, 1000));
  const QgsRectangle parked = canvas->extent();

  auto *layer = new QgsVectorLayer(QStringLiteral("Polygon?crs=EPSG:4326"), QStringLiteral("wgs"),
                                   QStringLiteral("memory"));
  QVERIFY(layer->isValid());
  QgsFeature feature(layer->fields());
  feature.setGeometry(QgsGeometry::fromWkt(QStringLiteral("POLYGON((5000 5000,6000 5000,6000 6000,5000 6000,5000 5000))")));
  QVERIFY(layer->dataProvider()->addFeature(feature));
  layer->updateExtents();
  ctl.setLayerResolver([layer](const QString &) { return layer; });
  ctl.zoomToLayer(QStringLiteral("wgs"));
  QCOMPARE(canvas->extent(), parked);

  layer->setCrs(canvas->mapSettings().destinationCrs());
  layer->updateExtents();
  ctl.zoomToLayer(QStringLiteral("wgs"));
  QVERIFY(canvas->extent().contains(QgsPointXY(5500, 5500)));
  QVERIFY(!canvas->extent().contains(QgsPointXY(0, 0)));
  delete layer;
}

void TestCanvasTools::blankDrawingInitializesOnlyAnEmptyView()
{
  QgisCanvasController ctl;
  auto *canvas = ctl.canvas();
  canvas->setDestinationCrs(QgsCoordinateReferenceSystem::fromWkt(DataCatalog::localGridCrsWkt()));
  QVERIFY(canvas->extent().isEmpty());
  QVERIFY(ctl.prepareDrawingExtent());
  QVERIFY(canvas->extent().contains(QgsPointXY(5000, 5000)));
  canvas->setExtent(QgsRectangle(1230, 1440, 1530, 1720));
  const auto parked = canvas->extent();
  QVERIFY(ctl.prepareDrawingExtent());
  QCOMPARE(canvas->extent(), parked);
}

void TestCanvasTools::drawingRevealsAnOffscreenBoundaryInCanvasCrs()
{
  QgisCanvasController ctl;
  auto *canvas = ctl.canvas();
  canvas->setDestinationCrs(QgsCoordinateReferenceSystem(QStringLiteral("EPSG:4326")));
  canvas->setExtent(QgsRectangle(-10, -10, 10, 10));
  QgsVectorLayer boundary(QStringLiteral("Polygon?crs=EPSG:3857"), "survey", "memory");
  QgsFeature feature;
  feature.setGeometry(QgsGeometry::fromRect(QgsRectangle(1990000, 1990000, 2010000, 2010000)));
  QVERIFY(boundary.dataProvider()->addFeature(feature));
  boundary.updateExtents();
  ctl.setLayerResolver([&boundary](const QString &) { return &boundary; });
  QVERIFY(ctl.prepareDrawingExtent("boundary.survey"));
  QVERIFY(canvas->extent().contains(QgsPointXY(17.9663, 17.6789)));
  QVERIFY(canvas->extent().width() < 2);
  canvas->setExtent(QgsRectangle(17.95, 17.67, 17.97, 17.69));
  const auto detail = canvas->extent();
  QVERIFY(ctl.prepareDrawingExtent("boundary.survey"));
  QCOMPARE(canvas->extent(), detail);
}

int main( int argc, char *argv[] )
{
  QgsApplication app( argc, argv, false );
  app.setPrefixPath(qEnvironmentVariable("QGIS_PREFIX_PATH"), true);
  app.initQgis();
  TestCanvasTools tc;
  const int rc = QTest::qExec( &tc, argc, argv );
  QgsApplication::exitQgis();
  return rc;
}

#include "tst_canvas_tools.moc"

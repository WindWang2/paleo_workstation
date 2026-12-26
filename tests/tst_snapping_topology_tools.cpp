// 层：测试壳
#include "support/paleo_qtest_qgis_main.h"

#include "qgis/qgiseditingservice.h"
#include "qgis/qgissnappingservice.h"
#include "qgis/qgistopologyguard.h"
#include "ui/edittools/editingsnappingstrip.h"
#include "ui/edittools/editingtoolbar.h"
#include "ui/edittools/editingtools.h"

#include <QAction>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QKeyEvent>
#include <QLabel>
#include <QMenu>
#include <QMouseEvent>
#include <QSettings>
#include <QSignalSpy>
#include <QToolButton>
#include <QSpinBox>
#include <QUndoStack>
#include <QtTest>

#include <qgsfeature.h>
#include <qgsfeatureiterator.h>
#include <qgsgeometry.h>
#include <qgsmapcanvas.h>
#include <qgsmapcanvastracer.h>
#include <qgsmapmouseevent.h>
#include <qgsmaptopixel.h>
#include <qgspolygon.h>
#include <qgsproject.h>
#include <qgsrectangle.h>
#include <qgssnappingconfig.h>
#include <qgssnappingutils.h>
#include <qgsvectorlayer.h>

#include <cmath>
#include <memory>

namespace
{

class TestAddTool : public PaleoAddFeatureTool
{
public:
  using PaleoAddFeatureTool::PaleoAddFeatureTool;
  using PaleoAddFeatureTool::keyPressEvent;
};

class TestReshapeTool : public PaleoReshapeTool
{
public:
  using PaleoReshapeTool::PaleoReshapeTool;
  using PaleoReshapeTool::keyPressEvent;
};

class TestMoveTool : public PaleoMoveTool
{
public:
  using PaleoMoveTool::PaleoMoveTool;
  using PaleoMoveTool::canvasPressEvent;
  using PaleoMoveTool::canvasMoveEvent;
  using PaleoMoveTool::canvasReleaseEvent;
};

class TestSplitTool : public PaleoSplitFeatureTool
{
public:
  using PaleoSplitFeatureTool::PaleoSplitFeatureTool;
  using PaleoSplitFeatureTool::keyPressEvent;
  using PaleoSplitFeatureTool::cadCanvasReleaseEvent;
  int vertexCount() { return size(); }
};

class TestRingTool : public PaleoRingTool
{
public:
  using PaleoRingTool::PaleoRingTool;
  using PaleoRingTool::keyPressEvent;
  using PaleoRingTool::cadCanvasReleaseEvent;
  int vertexCount() { return size(); }
};

std::unique_ptr<QgsMapCanvas> makeCanvas()
{
  auto canvas = std::make_unique<QgsMapCanvas>();
  canvas->resize(400, 400);
  canvas->setDestinationCrs(QgsCoordinateReferenceSystem(QStringLiteral("EPSG:3857")));
  canvas->setExtent(QgsRectangle(0, 0, 100, 100));
  canvas->refresh();
  return canvas;
}

QgsVectorLayer *addMemoryPolygonLayer(QgsProject *proj, const QString &name)
{
  auto *vl = new QgsVectorLayer(QStringLiteral("Polygon?crs=EPSG:3857"), name,
                                QStringLiteral("memory"));
  proj->addMapLayer(vl);
  return vl;
}

QgsFeatureId seedPolygon(QgsVectorLayer *vl, const QString &wkt)
{
  QgsFeature f(vl->fields());
  f.setGeometry(QgsGeometry::fromWkt(wkt));
  QgsFeatureList list{f};
  vl->dataProvider()->addFeatures(list);
  vl->updateExtents();
  return list.first().id();
}

QPoint pxAt(QgsMapCanvas *canvas, double mx, double my)
{
  const QgsPointXY p = canvas->getCoordinateTransform()->transform(QgsPointXY(mx, my));
  return QPoint(static_cast<int>(std::lround(p.x())), static_cast<int>(std::lround(p.y())));
}

void clickMap(QgsMapCanvas *canvas, QgsMapTool *tool, double x, double y,
              Qt::MouseButton btn = Qt::LeftButton)
{
  const QPoint pt = pxAt(canvas, x, y);
  QgsMapMouseEvent mPress(canvas, QEvent::MouseButtonPress, pt, btn, btn, Qt::NoModifier);
  QgsMapMouseEvent mRelease(canvas, QEvent::MouseButtonRelease, pt, btn, Qt::NoButton,
                            Qt::NoModifier);
  tool->canvasPressEvent(&mPress);
  tool->canvasReleaseEvent(&mRelease);
}

void pressMap(QgsMapCanvas *canvas, TestMoveTool *tool, double x, double y)
{
  QgsMapMouseEvent mev(canvas, QEvent::MouseButtonPress, pxAt(canvas, x, y), Qt::LeftButton,
                       Qt::LeftButton, Qt::NoModifier);
  tool->canvasPressEvent(&mev);
}

void moveMap(QgsMapCanvas *canvas, TestMoveTool *tool, double x, double y)
{
  QgsMapMouseEvent mev(canvas, QEvent::MouseMove, pxAt(canvas, x, y), Qt::NoButton,
                       Qt::LeftButton, Qt::NoModifier);
  tool->canvasMoveEvent(&mev);
}

void releaseMap(QgsMapCanvas *canvas, TestMoveTool *tool, double x, double y)
{
  QgsMapMouseEvent mev(canvas, QEvent::MouseButtonRelease, pxAt(canvas, x, y), Qt::LeftButton,
                       Qt::NoButton, Qt::NoModifier);
  tool->canvasReleaseEvent(&mev);
}

double totalArea(QgsVectorLayer *vl)
{
  double sum = 0.0;
  QgsFeatureIterator it = vl->getFeatures();
  QgsFeature f;
  while (it.nextFeature(f))
    sum += f.geometry().area();
  return sum;
}

} // namespace

class TestSnappingTopologyTools : public QObject
{
  Q_OBJECT
private slots:
  void init();
  void cleanup();

  void snappingServiceSyncsProjectCanvasAndTracer();
  void topologyGuardAvoidIntersectionsDefaultsAllowAndClipsWhenEnabled();
  void topologyGuardInspectsInvalidAndOverlappingPolygons();
  void editingSnappingStripBiDirectionalSyncAndZeroQgs();
  void editingToolbarMirrorSpinSyncsFromSnappingService();
  void reshapeToolRejectsSelfIntersectingGeometry();
  void moveToolSnapsToNeighborVertex();
  void splitFeatureToolSplitsPolygonAndUndoes();
  void ringToolAddsInteriorHoleAndRejectsOutsideOrCrossingRing();
  void splitAndRingAbortOnCurrentLayerSwitch();
};

void TestSnappingTopologyTools::init()
{
  QSettings().remove(QStringLiteral("editing"));
  QgsProject::instance()->clear();
  QgsProject::instance()->setAvoidIntersectionsMode(
      Qgis::AvoidIntersectionsMode::AllowIntersections);
  QgsProject::instance()->setTopologicalEditing(false);
}

void TestSnappingTopologyTools::cleanup()
{
  QSettings().remove(QStringLiteral("editing"));
  QgsProject::instance()->clear();
  QgsProject::instance()->setAvoidIntersectionsMode(
      Qgis::AvoidIntersectionsMode::AllowIntersections);
  QgsProject::instance()->setTopologicalEditing(false);
}

void TestSnappingTopologyTools::snappingServiceSyncsProjectCanvasAndTracer()
{
  auto canvas = makeCanvas();
  QgsProject *proj = QgsProject::instance();
  QgsVectorLayer *vl = addMemoryPolygonLayer(proj, QStringLiteral("poly_a"));
  vl->setCustomProperty(QStringLiteral("paleo.companionLayer"), true);

  QgisSnappingService svc;
  svc.bindProject(proj);
  svc.bindCanvas(canvas.get());

  svc.setEnabled(false);
  QVERIFY(!proj->snappingConfig().enabled());
  QVERIFY(!canvas->snappingUtils()->config().enabled());
  QgsMapCanvasTracer *tracer = QgsMapCanvasTracer::tracerForCanvas(canvas.get());
  QVERIFY(tracer != nullptr);
  QVERIFY(tracer->actionEnableSnapping() != nullptr);
  QVERIFY(!tracer->actionEnableSnapping()->isChecked());

  svc.toggleEnabled();
  QVERIFY(proj->snappingConfig().enabled());
  QVERIFY(tracer->actionEnableSnapping()->isChecked());

  svc.setScope(paleo::editing::SnappingScope::ActiveLayer);
  QCOMPARE(proj->snappingConfig().mode(), Qgis::SnappingMode::ActiveLayer);

  svc.setTypeBit(paleo::editing::SnapLineEndpoint, true);
  svc.setTypeBit(paleo::editing::SnapMiddleOfSegment, true);
  svc.setTypeBit(paleo::editing::SnapCentroid, true);
  svc.setTypeBit(paleo::editing::SnapArea, true);
  svc.setIntersectionSnapping(true);
  svc.setSelfSnapping(true);
  const QgsSnappingConfig cfg = proj->snappingConfig();
  QVERIFY(cfg.typeFlag().testFlag(Qgis::SnappingType::LineEndpoint));
  QVERIFY(cfg.typeFlag().testFlag(Qgis::SnappingType::MiddleOfSegment));
  QVERIFY(cfg.typeFlag().testFlag(Qgis::SnappingType::Centroid));
  QVERIFY(cfg.typeFlag().testFlag(Qgis::SnappingType::Area));
  QVERIFY(cfg.intersectionSnapping());
  QVERIFY(cfg.selfSnapping());

  svc.setUnit(paleo::editing::SnappingUnit::LayerUnits);
  svc.setTolerance(25.5);
  QCOMPARE(proj->snappingConfig().units(), Qgis::MapToolUnit::Layer);
  QVERIFY(std::abs(proj->snappingConfig().tolerance() - 25.5) < 1e-6);

  svc.setLayerEnabled(vl->id(), false);
  QCOMPARE(proj->snappingConfig().mode(), Qgis::SnappingMode::AdvancedConfiguration);
  QVERIFY(!proj->snappingConfig().individualLayerSettings(vl).enabled());
  const auto items = svc.layerItems();
  QCOMPARE(items.size(), 1);
  QVERIFY(items.first().isCompanion);
  QVERIFY(!items.first().enabled);

  svc.setTracingEnabled(true);
  QVERIFY(tracer->actionEnableTracing() != nullptr);
  QVERIFY(tracer->actionEnableTracing()->isChecked());
  svc.toggleTracing();
  QVERIFY(!tracer->actionEnableTracing()->isChecked());
}

void TestSnappingTopologyTools::topologyGuardAvoidIntersectionsDefaultsAllowAndClipsWhenEnabled()
{
  auto canvas = makeCanvas();
  QgsProject *proj = QgsProject::instance();
  QgsVectorLayer *vl = addMemoryPolygonLayer(proj, QStringLiteral("sinks"));
  QgsVectorLayer *other = addMemoryPolygonLayer(proj, QStringLiteral("facies_ref"));
  seedPolygon(vl, QStringLiteral("POLYGON((10 10, 50 10, 50 50, 10 50, 10 10))"));
  seedPolygon(other, QStringLiteral("POLYGON((60 10, 90 10, 90 50, 60 50, 60 10))"));
  canvas->setLayers({vl, other});
  canvas->setCurrentLayer(vl);
  canvas->refresh();
  {
    QgsSnappingConfig noSnap = canvas->snappingUtils()->config();
    noSnap.setEnabled(false);
    canvas->snappingUtils()->setConfig(noSnap);
  }

  QgisTopologyGuard guard;
  guard.bindProject(proj);
  QCOMPARE(guard.avoidIntersectionsMode(), paleo::editing::AvoidIntersectionsMode::Allow);

  vl->startEditing();
  TestAddTool addTool(canvas.get(), nullptr, QgsMapToolCapture::CapturePolygon, vl);
  QSignalSpy warnSpy(&addTool, &QgsMapTool::messageEmitted);
  addTool.activate();

  // Default Allow: overlapping polygon keeps full 40x40 area (1600).
  clickMap(canvas.get(), &addTool, 30, 10);
  clickMap(canvas.get(), &addTool, 70, 10);
  clickMap(canvas.get(), &addTool, 70, 50);
  clickMap(canvas.get(), &addTool, 30, 50);
  clickMap(canvas.get(), &addTool, 30, 50, Qt::RightButton);
  QCOMPARE(vl->featureCount(), 2LL);
  QVERIFY(std::abs(totalArea(vl) - 3200.0) < 60.0);
  vl->rollBack();

  // CurrentLayer mode: overlapping polygon is clipped to [50..70] x [10..50] (area 800).
  guard.setAvoidIntersectionsMode(paleo::editing::AvoidIntersectionsMode::CurrentLayer);
  vl->startEditing();
  addTool.activate();
  clickMap(canvas.get(), &addTool, 30, 10);
  clickMap(canvas.get(), &addTool, 70, 10);
  clickMap(canvas.get(), &addTool, 70, 50);
  clickMap(canvas.get(), &addTool, 30, 50);
  clickMap(canvas.get(), &addTool, 30, 50, Qt::RightButton);
  QCOMPARE(vl->featureCount(), 2LL);
  QVERIFY(std::abs(totalArea(vl) - 2400.0) < 60.0);

  // Fully covered polygon is rejected cleanly with warning.
  warnSpy.clear();
  addTool.activate();
  clickMap(canvas.get(), &addTool, 15, 15);
  clickMap(canvas.get(), &addTool, 40, 15);
  clickMap(canvas.get(), &addTool, 40, 40);
  clickMap(canvas.get(), &addTool, 15, 40);
  clickMap(canvas.get(), &addTool, 15, 40, Qt::RightButton);
  QCOMPARE(vl->featureCount(), 2LL);
  QVERIFY(warnSpy.size() >= 1);
  vl->rollBack();

  // AdvancedLayers mode targeting 'other': clips only against [60..90]x[10..50].
  guard.setAvoidIntersectionsMode(paleo::editing::AvoidIntersectionsMode::AdvancedLayers);
  guard.setAvoidIntersectionsLayerSelected(other->id(), true);
  vl->startEditing();
  addTool.activate();
  clickMap(canvas.get(), &addTool, 50, 10);
  clickMap(canvas.get(), &addTool, 80, 10);
  clickMap(canvas.get(), &addTool, 80, 50);
  clickMap(canvas.get(), &addTool, 50, 50);
  clickMap(canvas.get(), &addTool, 50, 50, Qt::RightButton);
  QCOMPARE(vl->featureCount(), 2LL);
  QVERIFY(std::abs(totalArea(vl) - 2000.0) < 60.0);
  vl->rollBack();
}

void TestSnappingTopologyTools::topologyGuardInspectsInvalidAndOverlappingPolygons()
{
  QgsProject *proj = QgsProject::instance();
  QgsVectorLayer *vl = addMemoryPolygonLayer(proj, QStringLiteral("qc_poly"));
  // Valid box 1
  seedPolygon(vl, QStringLiteral("POLYGON((0 0, 20 0, 20 20, 0 20, 0 0))"));
  // Overlapping box 2
  seedPolygon(vl, QStringLiteral("POLYGON((10 0, 30 0, 30 20, 10 20, 10 0))"));
  // Self-intersecting bowtie
  seedPolygon(vl, QStringLiteral("POLYGON((40 0, 60 20, 60 0, 40 20, 40 0))"));
  // Sliver polygon (area 0.005 < threshold 0.01)
  seedPolygon(vl, QStringLiteral("POLYGON((80 0, 80.1 0, 80.1 0.05, 80 0.05, 80 0))"));

  QgisTopologyGuard guard;
  guard.bindProject(proj);
  QSignalSpy spy(&guard, &QgisTopologyGuard::topologyCheckCompleted);
  const auto issues = guard.runLayerTopologyCheck(vl->id(), 0.01);
  QCOMPARE(spy.size(), 1);

  bool sawSelf = false;
  bool sawOverlap = false;
  bool sawSliver = false;
  for (const auto &it : issues)
  {
    if (it.kind == paleo::editing::TopologyIssueKind::SelfIntersection) sawSelf = true;
    if (it.kind == paleo::editing::TopologyIssueKind::Overlap) sawOverlap = true;
    if (it.kind == paleo::editing::TopologyIssueKind::Sliver) sawSliver = true;
  }
  QVERIFY2(sawSelf, "Expected self-intersection issue");
  QVERIFY2(sawOverlap, "Expected overlap issue");
  QVERIFY2(sawSliver, "Expected sliver issue");
}

void TestSnappingTopologyTools::editingSnappingStripBiDirectionalSyncAndZeroQgs()
{
  auto canvas = makeCanvas();
  QgsProject *proj = QgsProject::instance();
  QgsVectorLayer *vl = addMemoryPolygonLayer(proj, QStringLiteral("strip_poly"));

  QgisSnappingService snapSvc;
  snapSvc.bindProject(proj);
  snapSvc.bindCanvas(canvas.get());
  QgisTopologyGuard topoGuard;
  topoGuard.bindProject(proj);

  EditingSnappingStrip strip;
  strip.bindServices(&snapSvc, &topoGuard);
  strip.setActiveLayerId(vl->id());
  QCOMPARE(strip.height(), 32);

  auto *snapBtn = strip.findChild<QToolButton *>(QStringLiteral("snappingToggleButton"));
  auto *scopeCombo = strip.findChild<QComboBox *>(QStringLiteral("snappingScopeCombo"));
  auto *tolSpin = strip.findChild<QDoubleSpinBox *>(QStringLiteral("snappingToleranceSpin"));
  auto *unitCombo = strip.findChild<QComboBox *>(QStringLiteral("snappingUnitCombo"));
  auto *traceBtn = strip.findChild<QToolButton *>(QStringLiteral("tracingToggleButton"));
  auto *topoBtn = strip.findChild<QToolButton *>(QStringLiteral("topologicalToggleButton"));
  auto *avoidCombo = strip.findChild<QComboBox *>(QStringLiteral("avoidIntersectionsCombo"));
  auto *inspectBtn = strip.findChild<QToolButton *>(QStringLiteral("topologyInspectButton"));
  auto *badge = strip.findChild<QLabel *>(QStringLiteral("topologyIssueBadge"));
  QVERIFY(snapBtn && scopeCombo && tolSpin && unitCombo && traceBtn && topoBtn && avoidCombo &&
          inspectBtn && badge);

  snapBtn->setChecked(false);
  QVERIFY(!snapSvc.isEnabled());
  snapSvc.setEnabled(true);
  QVERIFY(snapBtn->isChecked());

  scopeCombo->setCurrentIndex(2);
  QCOMPARE(snapSvc.scope(), paleo::editing::SnappingScope::Advanced);
  unitCombo->setCurrentIndex(1);
  QCOMPARE(snapSvc.unit(), paleo::editing::SnappingUnit::LayerUnits);
  tolSpin->setValue(12.5);
  QVERIFY(std::abs(snapSvc.tolerance() - 12.5) < 1e-6);

  traceBtn->setChecked(true);
  QVERIFY(snapSvc.isTracingEnabled());
  topoBtn->setChecked(true);
  QVERIFY(topoGuard.topologicalEditing());
  avoidCombo->setCurrentIndex(1);
  QCOMPARE(topoGuard.avoidIntersectionsMode(), paleo::editing::AvoidIntersectionsMode::CurrentLayer);

  inspectBtn->click();
  QCOMPARE(badge->text(), QObject::tr("拓扑正常"));
}

void TestSnappingTopologyTools::reshapeToolRejectsSelfIntersectingGeometry()
{
  auto canvas = makeCanvas();
  QgsProject *proj = QgsProject::instance();
  QgsVectorLayer *vl = addMemoryPolygonLayer(proj, QStringLiteral("reshape_poly"));
  const QgsFeatureId fid =
      seedPolygon(vl, QStringLiteral("POLYGON((10 10, 80 10, 80 80, 10 80, 10 10))"));
  const QgsGeometry before = vl->getFeature(fid).geometry();
  canvas->setLayers({vl});
  canvas->setCurrentLayer(vl);
  vl->selectByIds({fid});
  vl->startEditing();

  TestReshapeTool reshape(canvas.get(), nullptr, vl);
  QSignalSpy warnSpy(&reshape, &QgsMapTool::messageEmitted);
  reshape.activate();

  // Crosses bottom edge twice and self-intersects above/below, creating invalid loop on reshape.
  clickMap(canvas.get(), &reshape, 25, 0);
  clickMap(canvas.get(), &reshape, 55, 50);
  clickMap(canvas.get(), &reshape, 25, 50);
  clickMap(canvas.get(), &reshape, 55, 0);
  clickMap(canvas.get(), &reshape, 55, 0, Qt::RightButton);

  // Even if GEOS rejects or returns invalid, original geometry must stay intact and valid.
  const QgsGeometry after = vl->getFeature(fid).geometry();
  QVERIFY(after.isGeosValid());
  QVERIFY(after.equals(before));
  QCOMPARE(vl->undoStack()->index(), 0);
  vl->rollBack();
}

void TestSnappingTopologyTools::moveToolSnapsToNeighborVertex()
{
  auto canvas = makeCanvas();
  QgsProject *proj = QgsProject::instance();
  QgsVectorLayer *vl = addMemoryPolygonLayer(proj, QStringLiteral("move_poly"));
  const QgsFeatureId fid1 =
      seedPolygon(vl, QStringLiteral("POLYGON((10 10, 30 10, 30 30, 10 30, 10 10))"));
  seedPolygon(vl, QStringLiteral("POLYGON((50 50, 70 50, 70 70, 50 70, 50 50))"));
  canvas->setLayers({vl});
  canvas->setCurrentLayer(vl);
  canvas->refresh();

  QgsSnappingConfig cfg(proj);
  cfg.setEnabled(true);
  cfg.setMode(Qgis::SnappingMode::AllLayers);
  cfg.setTypeFlag(Qgis::SnappingType::Vertex);
  cfg.setTolerance(20.0);
  cfg.setUnits(Qgis::MapToolUnit::Pixels);
  proj->setSnappingConfig(cfg);
  canvas->snappingUtils()->setConfig(cfg);

  QgsPointLocator::Match warm;
  for (int i = 0; i < 200 && !warm.isValid(); ++i)
  {
    warm = canvas->snappingUtils()->snapToMap(QgsPointXY(50.0, 50.0));
    if (!warm.isValid())
      QTest::qWait(10);
  }
  QVERIFY2(warm.isValid(), "snap locator never prepared");

  vl->selectByIds({fid1});
  vl->startEditing();

  TestMoveTool moveTool(canvas.get(), vl);
  moveTool.activate();
  // Press near (30, 30) and release near (50, 50) -> snaps exact displacement (+20, +20).
  pressMap(canvas.get(), &moveTool, 30.8, 29.3);
  moveMap(canvas.get(), &moveTool, 49.4, 50.6);
  releaseMap(canvas.get(), &moveTool, 49.4, 50.6);

  QCOMPARE(moveTool.movedCount(), 1);
  const QgsRectangle bbox = vl->getFeature(fid1).geometry().boundingBox();
  QVERIFY(std::abs(bbox.xMaximum() - 50.0) < 1e-4);
  QVERIFY(std::abs(bbox.yMaximum() - 50.0) < 1e-4);
  QCOMPARE(vl->undoStack()->index(), 1);
  vl->undoStack()->undo();
  QVERIFY(std::abs(vl->getFeature(fid1).geometry().boundingBox().xMaximum() - 30.0) < 1e-4);
  vl->rollBack();
}

void TestSnappingTopologyTools::splitFeatureToolSplitsPolygonAndUndoes()
{
  auto canvas = makeCanvas();
  QgsProject *proj = QgsProject::instance();
  QgsVectorLayer *vl = addMemoryPolygonLayer(proj, QStringLiteral("split_poly"));
  seedPolygon(vl, QStringLiteral("POLYGON((10 10, 90 10, 90 90, 10 90, 10 10))"));
  canvas->setLayers({vl});
  canvas->setCurrentLayer(vl);
  vl->startEditing();

  TestSplitTool split(canvas.get(), nullptr, vl);
  QSignalSpy abortSpy(&split, &PaleoSplitFeatureTool::editAborted);
  split.activate();

  // Right-click before 2 points aborts cleanly.
  clickMap(canvas.get(), &split, 50, 50, Qt::RightButton);
  QCOMPARE(abortSpy.size(), 1);
  QCOMPARE(vl->featureCount(), 1LL);

  // Split vertically across x=50.
  split.activate();
  clickMap(canvas.get(), &split, 50, 0);
  clickMap(canvas.get(), &split, 50, 100);
  clickMap(canvas.get(), &split, 50, 100, Qt::RightButton);
  QCOMPARE(split.splitCount(), 1);
  QCOMPARE(vl->featureCount(), 2LL);
  QVERIFY(std::abs(totalArea(vl) - 6400.0) < 1.0);

  vl->undoStack()->undo();
  QCOMPARE(vl->featureCount(), 1LL);
  vl->rollBack();
}

void TestSnappingTopologyTools::ringToolAddsInteriorHoleAndRejectsOutsideOrCrossingRing()
{
  auto canvas = makeCanvas();
  QgsProject *proj = QgsProject::instance();
  QgsVectorLayer *vl = addMemoryPolygonLayer(proj, QStringLiteral("ring_poly"));
  const QgsFeatureId fid =
      seedPolygon(vl, QStringLiteral("POLYGON((10 10, 90 10, 90 90, 10 90, 10 10))"));
  canvas->setLayers({vl});
  canvas->setCurrentLayer(vl);
  canvas->refresh();
  {
    QgsSnappingConfig noSnap = canvas->snappingUtils()->config();
    noSnap.setEnabled(false);
    canvas->snappingUtils()->setConfig(noSnap);
  }
  vl->startEditing();

  TestRingTool ring(canvas.get(), nullptr, vl);
  QSignalSpy warnSpy(&ring, &QgsMapTool::messageEmitted);
  ring.activate();

  // Valid interior hole [30..70] x [30..70] (area 1600 removed from 6400 -> 4800).
  clickMap(canvas.get(), &ring, 30, 30);
  clickMap(canvas.get(), &ring, 70, 30);
  clickMap(canvas.get(), &ring, 70, 70);
  clickMap(canvas.get(), &ring, 30, 70);
  clickMap(canvas.get(), &ring, 30, 70, Qt::RightButton);
  QCOMPARE(ring.ringCount(), 1);
  const auto *poly = qgsgeometry_cast<const QgsPolygon *>(
      vl->getFeature(fid).geometry().constGet());
  QVERIFY(poly != nullptr);
  QCOMPARE(poly->numInteriorRings(), 1);
  QVERIFY(std::abs(totalArea(vl) - 4800.0) < 60.0);

  // Outside polygon -> refused with warning.
  warnSpy.clear();
  ring.activate();
  clickMap(canvas.get(), &ring, 92, 92);
  clickMap(canvas.get(), &ring, 98, 92);
  clickMap(canvas.get(), &ring, 98, 98);
  clickMap(canvas.get(), &ring, 92, 98);
  clickMap(canvas.get(), &ring, 92, 98, Qt::RightButton);
  QCOMPARE(ring.ringCount(), 1);
  QVERIFY(warnSpy.size() >= 1);

  // Crossing exterior boundary -> refused with warning.
  warnSpy.clear();
  ring.activate();
  clickMap(canvas.get(), &ring, 5, 20);
  clickMap(canvas.get(), &ring, 20, 20);
  clickMap(canvas.get(), &ring, 20, 30);
  clickMap(canvas.get(), &ring, 5, 30);
  clickMap(canvas.get(), &ring, 5, 30, Qt::RightButton);
  QCOMPARE(ring.ringCount(), 1);
  QVERIFY(warnSpy.size() >= 1);
  vl->rollBack();
}

void TestSnappingTopologyTools::splitAndRingAbortOnCurrentLayerSwitch()
{
  auto canvas = makeCanvas();
  QgsProject *proj = QgsProject::instance();
  QgsVectorLayer *vl1 = addMemoryPolygonLayer(proj, QStringLiteral("poly_layer_1"));
  QgsVectorLayer *vl2 = addMemoryPolygonLayer(proj, QStringLiteral("poly_layer_2"));
  seedPolygon(vl1, QStringLiteral("POLYGON((10 10, 90 10, 90 90, 10 90, 10 10))"));
  canvas->setLayers({vl1, vl2});
  canvas->setCurrentLayer(vl1);
  vl1->startEditing();

  // 分割工具中途切换当前层应立即中止草图并发出 editAborted。
  TestSplitTool split(canvas.get(), nullptr, vl1);
  QSignalSpy splitAbort(&split, &PaleoSplitFeatureTool::editAborted);
  canvas->setMapTool(&split);
  clickMap(canvas.get(), &split, 50, 0);
  canvas->setCurrentLayer(vl2);
  QCOMPARE(splitAbort.size(), 1);
  QCOMPARE(vl1->featureCount(), 1LL);

  // 添加内环工具中途切换当前层同样中止草图并发出 editAborted。
  canvas->setCurrentLayer(vl1);
  TestRingTool ring(canvas.get(), nullptr, vl1);
  QSignalSpy ringAbort(&ring, &PaleoRingTool::editAborted);
  canvas->setMapTool(&ring);
  clickMap(canvas.get(), &ring, 30, 30);
  canvas->setCurrentLayer(vl2);
  QCOMPARE(ringAbort.size(), 1);
  canvas->unsetMapTool(&ring);
  vl1->rollBack();
}

void TestSnappingTopologyTools::editingToolbarMirrorSpinSyncsFromSnappingService()
{
  auto canvas = makeCanvas();
  QgsProject *proj = QgsProject::instance();
  QgisSnappingService svc;
  svc.bindProject(proj);
  svc.bindCanvas(canvas.get());

  PaleoEditingToolbar toolbar(canvas.get());
  QSpinBox *sourceSpin = toolbar.snapToleranceSpin();
  QVERIFY(sourceSpin != nullptr);
  QSpinBox mirrorSpin;
  mirrorSpin.setRange(sourceSpin->minimum(), sourceSpin->maximum());
  mirrorSpin.setValue(sourceSpin->value());
  QObject::connect(sourceSpin, &QSpinBox::valueChanged, &mirrorSpin, &QSpinBox::setValue);
  QObject::connect(&mirrorSpin, &QSpinBox::valueChanged, sourceSpin, &QSpinBox::setValue);

  toolbar.setSnappingService(&svc);
  svc.setUnit(paleo::editing::SnappingUnit::Pixels);
  svc.setTolerance(12.0);
  QCOMPARE(sourceSpin->value(), 12);
  QCOMPARE(mirrorSpin.value(), 12);

  // Project-level change updates both toolbar spin and Ribbon mirror without feedback loops.
  QgsSnappingConfig cfg = proj->snappingConfig();
  cfg.setUnits(Qgis::MapToolUnit::Pixels);
  cfg.setTolerance(18.0);
  proj->setSnappingConfig(cfg);
  QCOMPARE(sourceSpin->value(), 18);
  QCOMPARE(mirrorSpin.value(), 18);
}

PALEO_QTEST_QGIS_MAIN(TestSnappingTopologyTools)
#include "tst_snapping_topology_tools.moc"

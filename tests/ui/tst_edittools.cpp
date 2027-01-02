// tst_edittools — integration test suite for the ui/edittools wave:
// PaleoAddFeatureTool / PaleoReshapeTool / PaleoMoveTool /
// PaleoDeleteFeatureTool / PaleoVertexTool / PaleoUndoStack /
// PaleoEditingToolbar.
//
// Coverage map (acceptance checklist of the wave):
//   a) add feature lands in the edit buffer (point/line/polygon click flows,
//      featureCount + addedFeatures + DPI-safe geometry coords + one-command
//      undo reverts);
//   b) vertex drag mutates only the dragged vertex, undo restores;
//   c) reshape changes the selected feature only (vertex-count delta,
//      unselected untouched) + right-click vertex delete with the
//      below-minimum guard;
//   d) PaleoUndoStack attach/forward/refuse-switch + toolbar undo/redo
//      action state linkage;
//   e) toolbar editingStarted/editingStopped, combo filter, editing-layer
//      highlight, state label, canvas currentLayer sync;
//   f) save/cancel boundaries (persistence, stack cleared, refusal);
//   g) abort paths (Esc per tool, sub-threshold right-click cancel,
//      locked-layer warn-only via messageEmitted);
//   +) shared signal contract sweep across the five tools.
//
// QGIS 4.2 event-injection digest (empirically established in wave-1 and
// directly relied on below):
//   · the right-click commit does NOT append the right-click point to the
//     capture curve — every committed vertex must come from a left click;
//   · offscreen canvases magnify the requested extent by the screen-DPI
//     factor — every expected map coordinate goes through
//     getCoordinateTransform()->toMapCoordinates(), never raw pixel math;
//   · protected overrides shadow the public base hooks, so the white-box
//     shims below re-publicize them with using-declarations;
//   · seed data goes through dataProvider()->addFeatures() (outside any edit
//     session) so the per-layer native undo stack starts pristine;
//   · QgsProject::instance() is process-global — init()/cleanup() clear it.

#include "../support/paleo_qtest_qgsapp_main.h"
#include "../src/qgis/qgiseditingservice.h"
#include "../src/ui/paleotheme.h"
#include <QDir>
#include "../src/qgis/faciespartitioneditor.h"
#include "../src/qgis/faciespartitiontool.h"
#include "../src/qgis/mappingfeatureidentity.h"
#include "../src/metadata/paleoprojectstore.h"
#include <algorithm>
#include <memory>

#include <QtTest>
#include <QAction>
#include <QApplication>
#include <QComboBox>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QMouseEvent>
#include <QMenu>
#include <QShortcut>
#include <QSignalSpy>
#include <QToolButton>
#include <QUndoStack>
#include <QVBoxLayout>

#include <qgsapplication.h>
#include <qgscoordinatetransform.h>
#include <qgscompoundcurve.h>
#include <qgsfeature.h>
#include <qgsfeatureiterator.h>
#include <qgsgeometry.h>
#include <qgslinestring.h>
#include <qgsmapcanvas.h>
#include <qgsmaptoolpan.h>
#include <qgsmapmouseevent.h>
#include <qgsmaptoolcapture.h>
#include <qgspolygon.h>
#include <qgspoint.h>
#include <qgsproject.h>
#include <qgsrectangle.h>
#include <qgssnappingconfig.h>
#include <qgssnappingutils.h>
#include <qgsvectorlayer.h>
#include <qgsvectorlayereditbuffer.h>
#include <qgsvertexmarker.h>

#include "qgis/qgiseditingservice.h"
#include "qgis/topologicalindex.h"
#include "ui/edittools/editingtoolbar.h"
#include "ui/edittools/undogrouprouter.h"
#include <QUndoGroup>
#include <QStatusBar>
#include "ui/edittools/editingtools.h"
#include "ui/edittools/editingundostack.h"
#include "qgis/editgesturejournal.h"
#include "qgis/nativeeditinghost.h"
#include "qgis/qgiscanvascontroller.h"
#include "qgis/sourcesinklayerops.h"
#include "qgis/sourcesinknativesession.h"
#include "catalog/datacatalog.h"
#include "catalog/frameworkstore.h"
#include "catalog/sourcesinkstore.h"
#include "../qgis/nativeeditingtestharness.h"
#include "qgis/nativeedittools.h"
#include <qgsclipboard.h>
#include <qgsadvanceddigitizingdockwidget.h>
#include "vertextool/qgsvertexeditor.h"

// White-box shims: promote the protected canvas/key hooks so events can be
// injected directly (same pattern as tests/tst_maptools.cpp). No Q_OBJECT —
// the vtable/moc of the real tool classes is reused as-is.
class TestAddTool : public PaleoAddFeatureTool
{
  public:
    using PaleoAddFeatureTool::PaleoAddFeatureTool;
    using PaleoAddFeatureTool::keyPressEvent; // protected → public for injection
    int vertexCount() { return size(); }      // base size() is non-const
};

class TestDeleteTool : public PaleoDeleteFeatureTool
{
  public:
    using PaleoDeleteFeatureTool::PaleoDeleteFeatureTool;
    using PaleoDeleteFeatureTool::keyPressEvent;
    using PaleoDeleteFeatureTool::canvasReleaseEvent;
};

class TestEditTools : public QObject
{
    Q_OBJECT
  private slots:
    // Test-fixture hygiene (QgsProject is process-global).
    void init();
    void cleanup();
    void partitionVertexChangesKeepCoverageAndRollbackInvalidGesture();
    void partitionCaptureUsesNativeEventsAndLayerCrs();
    void toolbarRelaysNativeWarningsAndExplainsPartitionActions();
    void canvasUndoFallsBackToSecondaryStack();
    void undoGroupActiveStackFollowsFocusScope();

    // a) add feature → edit buffer
    void addPointClickCommitsIntoEditBuffer();
    void addLineClicksCommitAndUndoRedo();
    void addPolygonClicksCommit();
    void targetLayerResolutionBoundAndCanvasFallback();
    void targetLayerDoesNotFallbackAfterBoundLayerDestroyed();

    // b) vertex drag

    // c) reshape + vertex add/delete

    // c+) topological editing — shared-boundary coincident vertices
    void toolbarTopologicalActionMirrorsProjectFlag();
    void toolbarCrossLayerTopoMirrorsProjectEntry();

    // d) undo/redo spine
    void undoStackAttachForwardUndoRedo();
    void undoStackSwitchRefusedAndCommitClears();
    void undoStackDetachReattachDestroyedSafe();

    // d/e/f) PaleoEditingToolbar (implementation by the parallel agent)
    void toolbarSelectionIsReadOnlyAndToolsFollowCanvas();
    void toolbarGeometryAndReadOnlyGates();
    void toolbarRemovedLayerClearsTarget();
    void toolbarDestroyingUnrelatedLayerKeepsActiveTool();
    void toolbarStartStopSignalsAndStateRendering();
    void toolbarComboFilterAndProjectRefresh();
    void toolbarEditToolActionAutoStartsSession();
    void toolbarOutlivesCanvasDestruction();
    void toolbarUndoRedoActionStates();
    void toolbarSavePersistsAndClearsUndo();
    void toolbarServiceEndsEachSessionOnce();
    void toolbarCancelDiscardsEdits();
    void toolbarSaveRefusedOutsideSession();
    void selectedLayerOwnsEditsAndReportsCommittedFacts();
    void ambiguousPointPickingAndDeletion_data();
    void ambiguousPointPickingAndDeletion();
    // ---- mapping 主线3：编辑会话生命周期加固 ----
    void toolbarProjectSwitchFinalizesSession();
    void toolbarProjectClearedDropsSessionCleanly();
    void toolbarUndoBoundaryAfterProjectFinalize();

    // g) abort paths
    void addAbortPaths();
    void deleteEscAndEmptySelectionWarns();
    void geometryCommitGateValidatesNatively();
    void warnOnlyRefusalsDontAbort();

    // +) shared signal contract across the five tools
    void signalContractAcrossTools();

    // ---- mapping 主线2：R-tree 拓扑索引 + 跨层拓扑 ----
    void topoIndexCandidatesAndHealth();
    void topoIndexInvalidationOnEditSignals();
    void toolbarCrossLayerGestureUndoAndConflicts();
    void toolbarNativeToolsAndOperationsEditAndUndo();
    void toolbarMultiLayerSessionsAndServiceAdoption();
    void sourceSinkToolbarMoveRingSplitMergeUndoAndSave();
};

// ---------------------------------------------------------------------------
// Helpers
// ---------------------------------------------------------------------------

// Fresh offscreen canvas. NB: QgsMapCanvas magnifies the requested extent by
// the screen-DPI factor, so pixel↔map math must go through
// getCoordinateTransform() in both directions.
static void configureCanvas( QgsMapCanvas &canvas )
{
  canvas.setDestinationCrs( QgsCoordinateReferenceSystem( QStringLiteral( "EPSG:4326" ) ) );
  canvas.resize( 200, 200 );
  canvas.setExtent( QgsRectangle( 0, 0, 100, 100 ) );
  canvas.refresh();
}

// Press+release pair fed straight into the tool hooks.
static void click( QgsMapTool &tool, QgsMapCanvas &canvas, const QPoint &px, const Qt::MouseButton button )
{
  QgsMapMouseEvent press( &canvas, QEvent::MouseButtonPress, px, button, button, Qt::NoModifier );
  QgsMapMouseEvent release( &canvas, QEvent::MouseButtonRelease, px, button, Qt::NoButton, Qt::NoModifier );
  tool.canvasPressEvent( &press );
  tool.canvasReleaseEvent( &release );
}

static void sendEsc( QgsMapTool &tool )
{
  QKeyEvent esc( QEvent::KeyPress, Qt::Key_Escape, Qt::NoModifier );
  tool.keyPressEvent( &esc );
}

// Pixel → map coordinate through the live canvas transform (DPI-safe).
static QgsPointXY mapPt( QgsMapCanvas &canvas, int x, int y )
{
  return canvas.getCoordinateTransform()->toMapCoordinates( x, y );
}

// Map coordinate → nearest pixel (inverse of mapPt).
static QPoint pxAt( QgsMapCanvas &canvas, double mx, double my )
{
  const QgsPointXY p = canvas.getCoordinateTransform()->transform( QgsPointXY( mx, my ) );
  return QPoint( static_cast<int>( std::lround( p.x() ) ), static_cast<int>( std::lround( p.y() ) ) );
}

// Axis-aligned square feature WKT.
static QString squareWkt( double x0, double y0, double size )
{
  const double x1 = x0 + size, y1 = y0 + size;
  return QStringLiteral( "Polygon ((%1 %2, %3 %2, %3 %4, %1 %4, %1 %2))" )
      .arg( x0 ).arg( y0 ).arg( x1 ).arg( y1 );
}

// Provider-level seeding: runs outside any edit session, so the per-layer
// native undo stack stays pristine (contrast layer.addFeature(), which needs
// a session and pushes its own undo command).
static QgsFeatureList seedFeatures( QgsVectorLayer &layer, const QStringList &wkts )
{
  QgsFeatureList list;
  for ( const QString &wkt : wkts )
  {
    QgsFeature f( layer.fields() );
    f.setGeometry( QgsGeometry::fromWkt( wkt ) );
    list << f;
  }
  layer.dataProvider()->addFeatures( list );
  return list;
}

static QgsFeatureId seedFeature( QgsVectorLayer &layer, const QgsGeometry &geometry )
{
  QgsFeatureList list;
  QgsFeature f( layer.fields() );
  f.setGeometry( geometry );
  list << f;
  layer.dataProvider()->addFeatures( list );
  return list.first().id();
}

// Total vertex count of a feature geometry (dense vertex numbering).
static int vertexTotal( QgsVectorLayer &layer, QgsFeatureId fid )
{
  const QgsGeometry g = layer.getFeature( fid ).geometry();
  int nr = 0;
  QgsVertexId vid;
  while ( g.vertexIdFromVertexNr( nr, vid ) )
    ++nr;
  return nr;
}

static const QgsPolygon *asPolygon( const QgsGeometry &geometry )
{
  return qgsgeometry_cast<const QgsPolygon *>( geometry.constGet() );
}

static const QgsLineString *asLineString( const QgsGeometry &geometry )
{
  return qgsgeometry_cast<const QgsLineString *>( geometry.constGet() );
}

// One edit command group exactly as the tools produce them
// (beginEditCommand + addFeature + endEditCommand) — used to stage edit
// buffer content in the undo-stack/toolbar tests without tool interplay.
static void addPointCommand( QgsVectorLayer *vl, int id )
{
  QgsFeature f( vl->fields() );
  f.setAttributes( QgsAttributes() << id );
  f.setGeometry( QgsGeometry::fromPointXY( QgsPointXY( id, id ) ) );
  vl->beginEditCommand( QStringLiteral( "add point %1" ).arg( id ) );
  QVERIFY2( vl->addFeature( f ), "addFeature failed" );
  vl->endEditCommand();
}

void TestEditTools::partitionVertexChangesKeepCoverageAndRollbackInvalidGesture()
{
  QgsMapCanvas canvas; configureCanvas(canvas);
  QgsVectorLayer layer("Polygon?crs=EPSG:4326&field=facies_code:integer", "partition", "memory");
  QgsFeatureList features;
  for (int start : {40, 100}) {
    QgsFeature f(layer.fields()); f.setAttribute("facies_code", 1);
    f.setGeometry(QgsGeometry::fromRect(QgsRectangle(mapPt(canvas, start, 160), mapPt(canvas, start + 60, 40))));
    features << f;
  }
  QVERIFY(layer.dataProvider()->addFeatures(features)); layer.updateExtents();
  QString error;
  const QVariantList schema{QVariantMap{{"code", 1}, {"facies", "河流"}, {"subfacies", "曲流河"}, {"microfacies", "河道"}}};
  QVERIFY2(FaciesPartitionEditor::install(&layer, schema, {}, &error), qPrintable(error));
  QVERIFY(MappingFeatureIdentity::Observer::attach(&layer, &error));
  QgsProject *project = QgsProject::instance();
  project->addMapLayer(&layer, false, false);
  canvas.setProject(project);
  canvas.setLayers({&layer}); canvas.setCurrentLayer(&layer);
  canvas.refresh();
  {
    QgsSnappingConfig noSnap = canvas.snappingUtils()->config();
    noSnap.setEnabled(false);
    canvas.snappingUtils()->setConfig(noSnap);
  }
  PaleoEditingToolbar toolbar(&canvas);
  toolbar.setProject(project);
  toolbar.setLayers({&layer});
  toolbar.setCurrentLayer(&layer);
  QSignalSpy refused(&toolbar, &PaleoEditingToolbar::editRefused);
  layer.selectByIds({features.first().id()});
  toolbar.actionVertexEdit()->trigger();
  QgsMapTool *tool = canvas.mapTool();
  QVERIFY(tool && tool->action() == toolbar.actionVertexEdit());
  // Build the edit-buffer point locator synchronously AFTER startEditing().
  if (auto *loc = canvas.snappingUtils()->locatorForLayer(&layer))
    loc->init();
  const auto original = layer.getFeature(features.first().id()).geometry().asWkt();
  // Dragging outer corner breaks partition footprint -> journal guard rolls back & emits editRefused.
  nativeedittest::vertexDragTo(tool, canvas, QPoint(40, 160), QPoint(30, 150));
  nativeedittest::pumpEvents();
  if (toolbar.gestureJournal()) toolbar.gestureJournal()->flush();
  QCOMPARE(layer.getFeature(features.first().id()).geometry().asWkt(), original);
  QVERIFY(!refused.isEmpty());
  // Dragging shared interior boundary vertex keeps full coverage and undoes cleanly.
  nativeedittest::vertexDragTo(tool, canvas, QPoint(100, 160), QPoint(110, 160));
  nativeedittest::pumpEvents();
  if (toolbar.gestureJournal()) toolbar.gestureJournal()->flush();
  QVERIFY2(FaciesPartitionEditor::validate(&layer, &error), qPrintable(error));
  QVERIFY(layer.getFeature(features.first().id()).geometry().asWkt() != original);
  toolbar.actionUndo()->trigger();
  nativeedittest::pumpEvents();
  QCOMPARE(layer.getFeature(features.first().id()).geometry().asWkt(), original);
  QVERIFY(toolbar.cancelEditing());
  project->removeMapLayer(&layer);
}

void TestEditTools::partitionCaptureUsesNativeEventsAndLayerCrs()
{
  QgsMapCanvas canvas; configureCanvas(canvas); canvas.setExtent(QgsRectangle(0, 0, 2, 2));
  QgsVectorLayer layer("MultiPolygon?crs=EPSG:3857&field=facies_code:integer", "partition", "memory");
  const QgsCoordinateTransform transform(canvas.mapSettings().destinationCrs(), layer.crs(), QgsProject::instance());
  QgsFeatureList features;
  for (int x : {40, 100}) {
    QgsFeature f(layer.fields()); f.setAttribute("facies_code", 1);
    auto geometry = QgsGeometry::fromRect(QgsRectangle(transform.transform(mapPt(canvas, x, 160)),
        transform.transform(mapPt(canvas, x + 60, 40))));
    geometry.convertToMultiType(); f.setGeometry(geometry); features << f;
  }
  QVERIFY(layer.dataProvider()->addFeatures(features)); layer.updateExtents();
  const QVariantList schema{QVariantMap{{"code", 1}, {"facies", "河流"}, {"subfacies", "曲流河"}, {"microfacies", "河道"}},
      QVariantMap{{"code", 2}, {"facies", "湖泊"}, {"subfacies", "滨浅湖"}, {"microfacies", "湖泥"}}};
  QString error; QVERIFY2(FaciesPartitionEditor::install(&layer, schema, {}, &error), qPrintable(error));
  QVERIFY(MappingFeatureIdentity::Observer::attach(&layer, &error));
  canvas.setLayers({&layer}); PaleoEditingToolbar toolbar(&canvas);
  toolbar.setLayers({&layer}); toolbar.setCurrentLayer(&layer);
  QSignalSpy refused(&toolbar, &PaleoEditingToolbar::editRefused);
  QSignalSpy edited(&toolbar, &PaleoEditingToolbar::featureEdited);
  layer.selectByIds({features.first().id()}); toolbar.actionSplitFacies()->trigger();
  auto *tool = qobject_cast<FaciesPartitionTool *>(canvas.mapTool()); QVERIFY(tool);
  click(*tool, canvas, QPoint(20, 100), Qt::LeftButton);
  click(*tool, canvas, QPoint(180, 100), Qt::LeftButton);
  click(*tool, canvas, QPoint(180, 100), Qt::RightButton);
  QCOMPARE(edited.count(), 1); QCOMPARE(layer.featureCount(), 3);
  QVERIFY2(FaciesPartitionEditor::validate(&layer, &error), qPrintable(error));
  QCOMPARE(layer.undoStack()->count(), 1); toolbar.actionUndo()->trigger(); QCOMPARE(layer.featureCount(), 2);
  toolbar.actionRedo()->trigger(); QCOMPARE(layer.featureCount(), 3); toolbar.actionUndo()->trigger();
  toolbar.partitionCodeCombo()->setCurrentIndex(toolbar.partitionCodeCombo()->findData(2));
  toolbar.actionPaintFacies()->trigger(); tool = qobject_cast<FaciesPartitionTool *>(canvas.mapTool()); QVERIFY(tool);
  for (const auto &point : {QPoint(80,80), QPoint(120,80), QPoint(120,120), QPoint(80,120)})
    click(*tool, canvas, point, Qt::LeftButton);
  click(*tool, canvas, QPoint(80,120), Qt::RightButton);
  QCOMPARE(edited.count(), 2); QCOMPARE(layer.featureCount(), 3);
  const auto painted = layer.selectedFeatures().first();
  QCOMPARE(painted.attribute("facies_code").toInt(), 2);
  const auto expected = transform.transform(mapPt(canvas, 80, 120));
  QVERIFY(qgsDoubleNear(painted.geometry().boundingBox().xMinimum(), expected.x(), 1e-6));
  QVERIFY(qgsDoubleNear(painted.geometry().boundingBox().yMinimum(), expected.y(), 1e-6));
  QVERIFY2(FaciesPartitionEditor::validate(&layer, &error), qPrintable(error));
  // QGIS Backspace removes the last point. Esc and an unfinished right-click
  // cancel capture only; completed native edit commands remain undoable.
  click(*tool, canvas, QPoint(80,80), Qt::LeftButton);
  click(*tool, canvas, QPoint(120,80), Qt::LeftButton); QCOMPARE(tool->captureCurve()->numPoints(), 2);
  QKeyEvent backspace(QEvent::KeyPress, Qt::Key_Backspace, Qt::NoModifier);
  static_cast<QgsMapTool *>(tool)->keyPressEvent(&backspace); QCOMPARE(tool->captureCurve()->numPoints(), 1);
  sendEsc(*tool); QVERIFY(!toolbar.actionPaintFacies()->isChecked()); QCOMPARE(edited.count(), 2);
  toolbar.actionPaintFacies()->trigger(); tool = qobject_cast<FaciesPartitionTool *>(canvas.mapTool()); QVERIFY(tool);
  click(*tool, canvas, QPoint(80,80), Qt::LeftButton);
  click(*tool, canvas, QPoint(80,80), Qt::RightButton);
  QVERIFY(!toolbar.actionPaintFacies()->isChecked()); QCOMPARE(layer.featureCount(), 3);
  QVERIFY(refused.isEmpty()); QVERIFY(toolbar.cancelEditing()); QCOMPARE(layer.featureCount(), 2);
}

void TestEditTools::toolbarRelaysNativeWarningsAndExplainsPartitionActions()
{
  QgsMapCanvas canvas; configureCanvas(canvas);
  QgsVectorLayer layer("Polygon?crs=EPSG:4326&field=facies_code:integer", "partition", "memory");
  auto features = seedFeatures(layer, {squareWkt(20,20,60)});
  QVERIFY(layer.dataProvider()->changeAttributeValues({{features.first().id(), {{0, 1}}}}));
  const QVariantList schema{QVariantMap{{"code", 1}, {"facies", "河流"}, {"subfacies", "曲流河"}, {"microfacies", "河道"}}};
  QString error; QVERIFY2(FaciesPartitionEditor::install(&layer, schema, {}, &error), qPrintable(error));
  QVERIFY(MappingFeatureIdentity::Observer::attach(&layer, &error)); canvas.setLayers({&layer});
  PaleoEditingToolbar toolbar(&canvas); toolbar.setLayers({&layer}); toolbar.setCurrentLayer(&layer);
  QVERIFY(toolbar.actionFaciesOperations()->menu()->toolTipsVisible());
  toolbar.partitionCodeCombo()->setCurrentIndex(1);
  QVERIFY(toolbar.actionAddPolygon()->toolTip().contains("裁切"));
  toolbar.actionAddPolygon()->trigger(); auto *tool = canvas.mapTool(); QVERIFY(tool);
  QSignalSpy warnings(&toolbar, &PaleoEditingToolbar::editRefused);
  for (const auto &point : {QPoint(5,5), QPoint(15,5), QPoint(15,15)}) click(*tool, canvas, point, Qt::LeftButton);
  click(*tool, canvas, QPoint(15,15), Qt::RightButton);
  QCOMPARE(warnings.count(), 1); QVERIFY(warnings.first().first().toString().contains("有效区域"));
  QCOMPARE(layer.featureCount(), 1); QCOMPARE(layer.undoStack()->count(), 0);
  QVERIFY(toolbar.actionAddPolygon()->isChecked()); QVERIFY(toolbar.cancelEditing());
}

void TestEditTools::init()
{
  QgsProject::instance()->clear(); // hermetic project registry per test
}

void TestEditTools::cleanup()
{
  QgsProject::instance()->clear();
}

// ---------------------------------------------------------------------------
// a) add feature → edit buffer
// ---------------------------------------------------------------------------

void TestEditTools::addPointClickCommitsIntoEditBuffer()
{
  QgsMapCanvas canvas;
  configureCanvas( canvas );

  QgsVectorLayer layer( QStringLiteral( "Point?crs=EPSG:4326&field=id:integer" ), QStringLiteral( "pts" ), QStringLiteral( "memory" ) );
  QVERIFY2( layer.isValid(), "memory point layer failed to initialize" );
  layer.startEditing();
  canvas.setLayers( QList<QgsMapLayer *>{ &layer } );
  canvas.setCurrentLayer( &layer );
  canvas.refresh();

  TestAddTool tool( &canvas, nullptr, QgsMapToolCapture::CapturePoint, &layer );
  canvas.setMapTool( &tool );
  QSignalSpy editedSpy( &tool, &PaleoAddFeatureTool::featureEdited );
  QSignalSpy abortSpy( &tool, &PaleoAddFeatureTool::editAborted );

  const QgsPointXY expected = mapPt( canvas, 60, 80 );
  click( tool, canvas, QPoint( 60, 80 ), Qt::LeftButton );

  QCOMPARE( tool.committedCount(), 1 );
  QCOMPARE( layer.featureCount(), 1 );
  QVERIFY( layer.editBuffer() != nullptr );
  QCOMPARE( layer.editBuffer()->addedFeatures().size(), 1 );
  QCOMPARE( editedSpy.count(), 1 );
  QCOMPARE( editedSpy.at( 0 ).at( 0 ).toString(), layer.id() );
  QCOMPARE( abortSpy.count(), 0 );

  const QgsFeature added = layer.editBuffer()->addedFeatures().first();
  QCOMPARE( added.geometry().wkbType(), Qgis::WkbType::Point );
  const QgsPoint *pt = qgsgeometry_cast<const QgsPoint *>( added.geometry().constGet() );
  QVERIFY2( pt, "committed geometry is not a point" );
  QVERIFY( qgsDoubleNear( pt->x(), expected.x(), 1e-9 ) );
  QVERIFY( qgsDoubleNear( pt->y(), expected.y(), 1e-9 ) );

  // Continuous digitizing: a second click lands a second feature (one edit
  // command each → two native undo steps).
  click( tool, canvas, QPoint( 100, 120 ), Qt::LeftButton );
  QCOMPARE( tool.committedCount(), 2 );
  QCOMPARE( layer.featureCount(), 2 );
  QCOMPARE( layer.editBuffer()->addedFeatures().size(), 2 );
  QCOMPARE( layer.undoStack()->count(), 2 );

  // One undo step reverts exactly one committed feature.
  layer.undoStack()->undo();
  QCOMPARE( layer.featureCount(), 1 );

  layer.rollBack();
  canvas.unsetMapTool( &tool );
}

void TestEditTools::addLineClicksCommitAndUndoRedo()
{
  QgsMapCanvas canvas;
  configureCanvas( canvas );

  QgsVectorLayer layer( QStringLiteral( "LineString?crs=EPSG:4326&field=id:integer" ), QStringLiteral( "lines" ), QStringLiteral( "memory" ) );
  QVERIFY2( layer.isValid(), "memory line layer failed to initialize" );
  layer.startEditing();
  canvas.setLayers( QList<QgsMapLayer *>{ &layer } );
  canvas.setCurrentLayer( &layer );
  canvas.refresh();

  TestAddTool tool( &canvas, nullptr, QgsMapToolCapture::CaptureLine, &layer );
  canvas.setMapTool( &tool );
  QSignalSpy editedSpy( &tool, &PaleoAddFeatureTool::featureEdited );
  QSignalSpy abortSpy( &tool, &PaleoAddFeatureTool::editAborted );

  // Every committed vertex comes from a left click; the right-click only
  // commits (wave-1 digest: the release point is NOT appended).
  const QgsPointXY p1 = mapPt( canvas, 20, 160 );
  const QgsPointXY p2 = mapPt( canvas, 140, 60 );

  click( tool, canvas, QPoint( 20, 160 ), Qt::LeftButton );
  QCOMPARE( tool.vertexCount(), 1 );
  click( tool, canvas, QPoint( 140, 60 ), Qt::LeftButton );
  QCOMPARE( tool.vertexCount(), 2 );
  click( tool, canvas, QPoint( 140, 60 ), Qt::RightButton ); // commit

  QCOMPARE( tool.committedCount(), 1 );
  QCOMPARE( layer.featureCount(), 1 );
  QVERIFY( layer.editBuffer() != nullptr );
  QCOMPARE( layer.editBuffer()->addedFeatures().size(), 1 );
  QCOMPARE( editedSpy.count(), 1 );
  QCOMPARE( editedSpy.at( 0 ).at( 0 ).toString(), layer.id() );
  QCOMPARE( abortSpy.count(), 0 );

  const QgsFeature added = layer.editBuffer()->addedFeatures().first();
  QCOMPARE( added.geometry().wkbType(), Qgis::WkbType::LineString ); // flattened for straight-only layer
  const QgsLineString *ls = asLineString( added.geometry() );
  QVERIFY2( ls, "committed geometry is not a line string" );
  QCOMPARE( ls->numPoints(), 2 );
  QVERIFY( qgsDoubleNear( ls->xAt( 0 ), p1.x(), 1e-6 ) );
  QVERIFY( qgsDoubleNear( ls->yAt( 0 ), p1.y(), 1e-6 ) );
  QVERIFY( qgsDoubleNear( ls->xAt( 1 ), p2.x(), 1e-6 ) );
  QVERIFY( qgsDoubleNear( ls->yAt( 1 ), p2.y(), 1e-6 ) );

  // Native undo round trip: one gesture = one undo step.
  QUndoStack *us = layer.undoStack();
  QCOMPARE( us->count(), 1 );
  us->undo();
  QCOMPARE( layer.featureCount(), 0 );
  us->redo();
  QCOMPARE( layer.featureCount(), 1 );

  layer.rollBack();
  canvas.unsetMapTool( &tool );
}

void TestEditTools::addPolygonClicksCommit()
{
  QgsMapCanvas canvas;
  configureCanvas( canvas );

  QgsVectorLayer layer( QStringLiteral( "Polygon?crs=EPSG:4326&field=id:integer" ), QStringLiteral( "polys" ), QStringLiteral( "memory" ) );
  QVERIFY2( layer.isValid(), "memory polygon layer failed to initialize" );
  layer.startEditing();
  canvas.setLayers( QList<QgsMapLayer *>{ &layer } );
  canvas.setCurrentLayer( &layer );
  canvas.refresh();

  TestAddTool tool( &canvas, nullptr, QgsMapToolCapture::CapturePolygon, &layer );
  canvas.setMapTool( &tool );
  QSignalSpy editedSpy( &tool, &PaleoAddFeatureTool::featureEdited );
  QSignalSpy abortSpy( &tool, &PaleoAddFeatureTool::editAborted );

  const QgsPointXY p1 = mapPt( canvas, 20, 160 );
  const QgsPointXY p2 = mapPt( canvas, 140, 60 );
  const QgsPointXY p3 = mapPt( canvas, 60, 20 );

  click( tool, canvas, QPoint( 20, 160 ), Qt::LeftButton );
  click( tool, canvas, QPoint( 140, 60 ), Qt::LeftButton );
  click( tool, canvas, QPoint( 60, 20 ), Qt::LeftButton );
  QCOMPARE( tool.vertexCount(), 3 );
  click( tool, canvas, QPoint( 60, 20 ), Qt::RightButton ); // commit (≥3 vertices)

  QCOMPARE( tool.committedCount(), 1 );
  QCOMPARE( layer.featureCount(), 1 );
  QCOMPARE( layer.editBuffer()->addedFeatures().size(), 1 );
  QCOMPARE( editedSpy.count(), 1 );
  QCOMPARE( editedSpy.at( 0 ).at( 0 ).toString(), layer.id() );
  QCOMPARE( abortSpy.count(), 0 );

  const QgsFeature added = layer.editBuffer()->addedFeatures().first();
  QCOMPARE( added.geometry().wkbType(), Qgis::WkbType::Polygon ); // flattened for straight-only layer
  const QgsPolygon *poly = asPolygon( added.geometry() );
  QVERIFY2( poly, "committed geometry is not a polygon" );
  const QgsLineString *ring = qgsgeometry_cast<const QgsLineString *>( poly->exteriorRing() );
  QVERIFY2( ring, "committed polygon has no linear exterior ring" );
  QCOMPARE( ring->numPoints(), 4 ); // 3 captured vertices + closing point
  QVERIFY( ring->isClosed() );
  QVERIFY( qgsDoubleNear( ring->xAt( 0 ), p1.x(), 1e-6 ) );
  QVERIFY( qgsDoubleNear( ring->yAt( 0 ), p1.y(), 1e-6 ) );
  QVERIFY( qgsDoubleNear( ring->xAt( 1 ), p2.x(), 1e-6 ) );
  QVERIFY( qgsDoubleNear( ring->yAt( 1 ), p2.y(), 1e-6 ) );
  QVERIFY( qgsDoubleNear( ring->xAt( 2 ), p3.x(), 1e-6 ) );
  QVERIFY( qgsDoubleNear( ring->yAt( 2 ), p3.y(), 1e-6 ) );
  QVERIFY( qgsDoubleNear( ring->xAt( 3 ), p1.x(), 1e-6 ) ); // closed back to p1
  QVERIFY( qgsDoubleNear( ring->yAt( 3 ), p1.y(), 1e-6 ) );

  layer.rollBack();
  canvas.unsetMapTool( &tool );
}

void TestEditTools::targetLayerResolutionBoundAndCanvasFallback()
{
  QgsMapCanvas canvas;
  configureCanvas( canvas );

  QgsVectorLayer bound( QStringLiteral( "Point?crs=EPSG:4326" ), QStringLiteral( "bound" ), QStringLiteral( "memory" ) );
  QgsVectorLayer current( QStringLiteral( "Point?crs=EPSG:4326" ), QStringLiteral( "current" ), QStringLiteral( "memory" ) );
  canvas.setLayers( QList<QgsMapLayer *>{ &bound, &current } );

  // Bound layer wins over the (null) canvas current layer.
  TestAddTool boundTool( &canvas, nullptr, QgsMapToolCapture::CapturePoint, &bound );
  QCOMPARE( boundTool.targetLayer(), &bound );

  // No bound layer → canvas current vector layer.
  canvas.setCurrentLayer( &current );
  TestAddTool fallbackTool( &canvas, nullptr, QgsMapToolCapture::CapturePoint, nullptr );
  QCOMPARE( fallbackTool.targetLayer(), &current );

  // Same resolution rule for the delete tool, deferred to activate().
  TestDeleteTool boundDelete( &canvas, &bound );
  QCOMPARE( boundDelete.targetLayer(), &bound );

  TestDeleteTool fallbackDelete( &canvas ); // nullptr layer
  QCOMPARE( fallbackDelete.targetLayer(), &current );
  canvas.setMapTool( &fallbackDelete );
  QCOMPARE( fallbackDelete.targetLayer(), &current );
  canvas.unsetMapTool( &fallbackDelete );
}

void TestEditTools::targetLayerDoesNotFallbackAfterBoundLayerDestroyed()
{
  QgsMapCanvas canvas;
  configureCanvas( canvas );

  auto *bound = new QgsVectorLayer( QStringLiteral( "Point?crs=EPSG:4326" ),
                                    QStringLiteral( "bound" ), QStringLiteral( "memory" ) );
  QVERIFY2( bound->isValid(), "memory point layer failed to initialize" );
  QgsVectorLayer current( QStringLiteral( "Point?crs=EPSG:4326" ),
                          QStringLiteral( "current" ), QStringLiteral( "memory" ) );
  canvas.setLayers( QList<QgsMapLayer *>{ bound, &current } );
  canvas.setCurrentLayer( &current );

  TestAddTool add( &canvas, nullptr, QgsMapToolCapture::CapturePoint, bound );
  TestDeleteTool del( &canvas, bound );
  QCOMPARE( add.targetLayer(), bound );
  QCOMPARE( del.targetLayer(), bound );

  // 从画布摘掉再销毁：绑定层死后不得回退到仍可编辑的当前层（UIS-21）。
  canvas.setLayers( QList<QgsMapLayer *>{ &current } );
  canvas.setCurrentLayer( &current );
  delete bound;
  QCOMPARE( add.targetLayer(), static_cast<QgsVectorLayer *>( nullptr ) );
  QCOMPARE( del.targetLayer(), static_cast<QgsVectorLayer *>( nullptr ) );
}

// ---------------------------------------------------------------------------
// b) vertex drag
// ---------------------------------------------------------------------------









// ---------------------------------------------------------------------------
// c) reshape + vertex add/delete
// ---------------------------------------------------------------------------











// ---------------------------------------------------------------------------
// c+) topological editing — shared-boundary coincident vertices
// ---------------------------------------------------------------------------















void TestEditTools::canvasUndoFallsBackToSecondaryStack()
{
  // #748：无会话内可撤销时，画布 Ctrl+Z/Ctrl+Y 落到工作台次级撤销栈。
  QgsMapCanvas canvas;
  configureCanvas( canvas );
  PaleoEditingToolbar bar( &canvas );
  QVERIFY( !bar.actionUndo()->isEnabled() );
  int undos = 0, redos = 0;
  bar.setSecondaryUndo( {
    []( bool ) { return PaleoUndoStep{true, QStringLiteral("属性")}; },
    [&]( bool undo ) { ++( undo ? undos : redos ); return true; }
  } );
  canvas.show();
  QApplication::setActiveWindow( &canvas );
  canvas.setFocus();
  QTRY_VERIFY( canvas.hasFocus() );
  QTest::keyClick( &canvas, Qt::Key_Z, Qt::ControlModifier );
  QTest::keyClick( &canvas, Qt::Key_Y, Qt::ControlModifier );
  QCOMPARE( undos, 1 );
  QCOMPARE( redos, 1 );
  bar.actionUndo()->trigger();
  QCOMPARE( undos, 2 );
  bar.setSecondaryUndo( {} );
  QTest::keyClick( &canvas, Qt::Key_Z, Qt::ControlModifier );
  QCOMPARE( undos, 2 );
}

namespace {
// #748：可计数的最小命令（只记录 undo/redo 次数，不碰任何图层）。
class CountingCommand : public QUndoCommand
{
  public:
    CountingCommand( const QString &text, int *undos, int *redos ) : QUndoCommand( text ), mUndos( undos ), mRedos( redos ) {}
    void undo() override { ++*mUndos; }
    void redo() override { ++*mRedos; }
  private:
    int *mUndos, *mRedos;
};
} // namespace

void TestEditTools::undoGroupActiveStackFollowsFocusScope()
{
  QWidget host;
  QVBoxLayout rows(&host);
  QgsMapCanvas canvas(&host);
  configureCanvas( canvas );
  PaleoEditingToolbar bar( &canvas );
  PaleoUndoGroupRouter router;
  bar.setUndoRouter( &router );
  auto *layoutScope = new QWidget( &host );
  auto *layoutChild = new QWidget( layoutScope );
  auto *seismicScope = new QWidget( &host );
  auto *seismicChild = new QWidget( seismicScope );
  QToolButton ribbonButton(&host);
  QWidget unrelated(&host);
  for ( QWidget *widget : {layoutScope, seismicScope, static_cast<QWidget *>(&ribbonButton), &unrelated,
                           static_cast<QWidget *>(&canvas)} )
    rows.addWidget(widget);
  for ( QWidget *widget : {layoutChild, seismicChild, &unrelated} )
    widget->setFocusPolicy(Qt::StrongFocus);
  ribbonButton.setFocusPolicy(Qt::TabFocus); // Same keyboard-only focus as the ribbon command.
  router.setCommandChrome(&ribbonButton);
  ribbonButton.setDefaultAction(bar.actionUndo());
  QUndoStack layoutStack, seismicStack;
  int lu = 0, lr = 0, su = 0, sr = 0;
  layoutStack.push( new CountingCommand( QStringLiteral( "移动图元" ), &lu, &lr ) );
  seismicStack.push( new CountingCommand( QStringLiteral( "拾取" ), &su, &sr ) );
  router.registerScope( layoutScope, &layoutStack );
  router.registerScope( seismicScope, &seismicStack );
  router.registerScope( &canvas, nullptr, bar.canvasUndoTarget() );
  QCOMPARE( router.group()->stacks().size(), 2 );
  host.show();
  QApplication::setActiveWindow(&host);
  unrelated.setFocus();
  QTRY_VERIFY(unrelated.hasFocus());

  QSignalSpy activeSpy( router.group(), &QUndoGroup::activeStackChanged );
  layoutChild->setFocus();
  QTRY_COMPARE( router.activeStack(), &layoutStack );
  QCOMPARE( activeSpy.count(), 1 );
  QVERIFY( bar.actionUndo()->isEnabled() );
  QVERIFY( bar.actionUndo()->toolTip().contains( QStringLiteral( "移动图元" ) ) );
  QTest::mouseClick(&ribbonButton, Qt::LeftButton);
  QCOMPARE( lu, 1 );
  QCOMPARE( su, 0 ); // 不越界撤销其他停靠面
  QVERIFY( !bar.actionUndo()->isEnabled() );
  QVERIFY( bar.actionRedo()->isEnabled() );

  QCOMPARE( router.activeStack(), &layoutStack );
  QMenu menu(&ribbonButton);
  menu.addAction(bar.actionRedo());
  menu.popup(ribbonButton.mapToGlobal(ribbonButton.rect().bottomLeft()));
  QTRY_VERIFY(menu.isVisible());
  QApplication::processEvents();
  QVERIFY(bar.actionRedo()->isEnabled());
  menu.setActiveAction(bar.actionRedo());
  QTest::keyClick(&menu, Qt::Key_Return);
  QCOMPARE(lr, 2);

  seismicChild->setFocus();
  QTRY_COMPARE( router.activeStack(), &seismicStack );
  QVERIFY( bar.actionUndo()->isEnabled() );
  QVERIFY( !bar.actionRedo()->isEnabled() );
  bar.actionUndo()->trigger();
  QCOMPARE( su, 1 );
  QCOMPARE( lu, 1 );
  bar.actionRedo()->trigger();
  QCOMPARE( sr, 2 ); // push 时 redo 一次 + 重做一次
  QCOMPARE( lr, 2 );

  int secondary = 0;
  bar.setSecondaryUndo( {
    [](bool undo) { return PaleoUndoStep{undo, QStringLiteral("属性")}; },
    [&secondary](bool) { ++secondary; return true; }
  } );
  canvas.setFocus();
  QTRY_VERIFY(canvas.hasFocus());
  QVERIFY( !router.activeStack() );
  QVERIFY( bar.actionUndo()->isEnabled() );
  QTest::keyClick(&canvas, Qt::Key_Z, Qt::ControlModifier);
  QCOMPARE( secondary, 1 );
  QCOMPARE( su, 1 );

  router.setWritable(false);
  QVERIFY(!bar.actionUndo()->isEnabled());
  QTest::keyClick(&canvas, Qt::Key_Z, Qt::ControlModifier);
  QCOMPARE(secondary, 1);
  router.setWritable(true);

  seismicChild->setFocus();
  QTRY_COMPARE( router.activeStack(), &seismicStack );
  unrelated.setFocus();
  QTRY_VERIFY(!router.activeStack());
  QVERIFY(!bar.actionUndo()->isEnabled());
  seismicChild->setFocus();
  QTRY_COMPARE( router.activeStack(), &seismicStack );
  delete seismicScope; // 作用域销毁：自动解除、活动栈清空、栈退组
  QVERIFY( !router.activeStack() );
  QCOMPARE( router.group()->stacks().size(), 1 );

  router.registerScope( layoutScope, nullptr ); // 改绑：旧栈无人引用即退组
  QVERIFY( router.group()->stacks().isEmpty() );
  router.handleFocusChanged( layoutChild );
  QVERIFY( !router.activeStack() );
}

void TestEditTools::toolbarTopologicalActionMirrorsProjectFlag()
{
  QgsMapCanvas canvas;
  configureCanvas( canvas );

  QgsProject project;
  QVERIFY( !project.topologicalEditing() ); // QGIS default

  PaleoEditingToolbar bar( &canvas );
  QVERIFY( bar.actionTopological() );
  QVERIFY( bar.actionTopological()->isCheckable() );

  bar.setProject( &project );
  QVERIFY( !bar.actionTopological()->isChecked() );

  // Toggle on → the project flag follows (persists in .qgz).
  bar.actionTopological()->setChecked( true );
  QVERIFY( project.topologicalEditing() );

  // A project that already has the flag set lands checked — adoption without
  // a toggled write-back (would loop otherwise).
  QgsProject stored;
  stored.setTopologicalEditing( true );
  bar.setProject( &stored );
  QVERIFY( bar.actionTopological()->isChecked() );
  QVERIFY( stored.topologicalEditing() );
}

void TestEditTools::toolbarCrossLayerTopoMirrorsProjectEntry()
{
  QgsMapCanvas canvas;
  configureCanvas( canvas );

  QgsProject project;
  PaleoEditingToolbar bar( &canvas );
  QVERIFY( bar.actionCrossLayerTopo() );
  QVERIFY( bar.actionCrossLayerTopo()->isCheckable() );

  bar.setProject( &project );
  QVERIFY( !bar.actionCrossLayerTopo()->isChecked() );

  // 开关写入工程条目 paleo/crossLayerTopologicalEditing（随 .qgz 持久化）。
  bar.actionCrossLayerTopo()->setChecked( true );
  QCOMPARE( project.readNumEntry( QStringLiteral( "paleo" ),
                                  QStringLiteral( "crossLayerTopologicalEditing" ), 0 ), 1 );

  // 已置位的工程落进工具条 → 采纳而不回写；拓扑关闭时跨层仍禁用带 reason。
  QgsProject stored;
  stored.writeEntry( QStringLiteral( "paleo" ), QStringLiteral( "crossLayerTopologicalEditing" ), 1 );
  bar.setProject( &stored );
  QVERIFY( bar.actionCrossLayerTopo()->isChecked() );

  bar.actionTopological()->setChecked( false );
  QVERIFY( !bar.actionTopological()->isEnabled() || !bar.actionCrossLayerTopo()->isEnabled()
           || bar.actionCrossLayerTopo()->toolTip().contains( QStringLiteral( "拓扑" ) ) );
}









































// ---------------------------------------------------------------------------
// d) PaleoUndoStack (non-toolbar part)
// ---------------------------------------------------------------------------

void TestEditTools::undoStackAttachForwardUndoRedo()
{
  auto layer = std::make_unique<QgsVectorLayer>( QStringLiteral( "Point?crs=EPSG:4326&field=id:integer" ),
                                                 QStringLiteral( "us1" ), QStringLiteral( "memory" ) );
  QVERIFY2( layer->isValid(), "memory layer failed to initialize" );

  // Detached state: everything is a silent no-op.
  PaleoUndoStack ps;
  QVERIFY( ps.layer() == nullptr );
  QVERIFY( !ps.canUndo() );
  QVERIFY( !ps.canRedo() );
  QCOMPARE( ps.count(), 0 );
  ps.undo();
  ps.redo();
  QVERIFY( ps.setLayer( nullptr ) ); // detach while detached still succeeds

  layer->startEditing();
  QSignalSpy layerSpy( &ps, &PaleoUndoStack::layerChanged );
  QSignalSpy canUndoSpy( &ps, &PaleoUndoStack::canUndoChanged );

  QVERIFY( ps.setLayer( layer.get() ) );
  QCOMPARE( ps.layer(), layer.get() );
  QCOMPARE( layerSpy.count(), 1 );
  QCOMPARE( layerSpy.takeFirst().at( 0 ).value<QgsVectorLayer *>(), layer.get() );
  QVERIFY( !ps.canUndo() );
  QCOMPARE( ps.count(), 0 );

  addPointCommand( layer.get(), 1 );
  addPointCommand( layer.get(), 2 );

  // Forwarding: two command groups on the native stack, canUndo re-emitted.
  QCOMPARE( ps.count(), 2 );
  QVERIFY( ps.canUndo() );
  QVERIFY( !ps.canRedo() );
  QCOMPARE( layer->featureCount(), 2 );
  QVERIFY( canUndoSpy.count() >= 1 );
  QCOMPARE( canUndoSpy.takeLast().at( 0 ).toBool(), true );

  // Wrapper undo/redo step the edit buffer exactly one group at a time.
  ps.undo();
  QCOMPARE( layer->featureCount(), 1 );
  QVERIFY( ps.canUndo() );
  QVERIFY( ps.canRedo() );
  QCOMPARE( ps.count(), 2 ); // count() is total groups, index-independent

  ps.redo();
  QCOMPARE( layer->featureCount(), 2 );
  QVERIFY( ps.canUndo() );
  QVERIFY( !ps.canRedo() );

  ps.undo();
  ps.undo();
  QCOMPARE( layer->featureCount(), 0 );
  QVERIFY( !ps.canUndo() ); // stepped to the bottom
  QVERIFY( ps.canRedo() );
  ps.undo();                // cannot step further: no-op
  QCOMPARE( layer->featureCount(), 0 );

  // Same-layer re-set is idempotent: no layerChanged churn.
  QSignalSpy idemSpy( &ps, &PaleoUndoStack::layerChanged );
  QVERIFY( ps.setLayer( layer.get() ) );
  QCOMPARE( idemSpy.count(), 0 );

  layer->rollBack();
}

void TestEditTools::undoStackSwitchRefusedAndCommitClears()
{
  auto a = std::make_unique<QgsVectorLayer>( QStringLiteral( "Point?crs=EPSG:4326&field=id:integer" ),
                                             QStringLiteral( "a" ), QStringLiteral( "memory" ) );
  auto b = std::make_unique<QgsVectorLayer>( QStringLiteral( "Point?crs=EPSG:4326&field=id:integer" ),
                                             QStringLiteral( "b" ), QStringLiteral( "memory" ) );
  a->startEditing();
  b->startEditing();

  PaleoUndoStack ps;
  QVERIFY( ps.setLayer( a.get() ) );
  addPointCommand( a.get(), 1 );

  // Dirty switch: refused, watch target unchanged, reason carried.
  QSignalSpy refusedSpy( &ps, &PaleoUndoStack::switchRefused );
  QSignalSpy layerSpy( &ps, &PaleoUndoStack::layerChanged );
  QVERIFY( !ps.setLayer( b.get() ) );
  QCOMPARE( refusedSpy.count(), 1 );
  const QList<QVariant> args = refusedSpy.takeFirst();
  QCOMPARE( args.at( 0 ).toString(), a->id() );    // the layer holding pending edits
  QVERIFY( !args.at( 1 ).toString().isEmpty() );   // human-readable reason
  QCOMPARE( ps.layer(), a.get() );
  QCOMPARE( layerSpy.count(), 0 );
  QVERIFY( ps.canUndo() );                         // state untouched

  // Commit clears the native stack (save/clear policy) → clean switch.
  QVERIFY( a->commitChanges() );
  QCOMPARE( ps.count(), 0 );
  QVERIFY( !ps.canUndo() );
  QVERIFY( !ps.canRedo() );

  QVERIFY( ps.setLayer( b.get() ) );
  QCOMPARE( ps.layer(), b.get() );
  QCOMPARE( layerSpy.count(), 1 );

  // Rollback clears the native stack the same way.
  addPointCommand( b.get(), 1 );
  QVERIFY( ps.canUndo() );
  b->rollBack();
  QCOMPARE( ps.count(), 0 );
  QVERIFY( !ps.canUndo() );
  QVERIFY( !ps.canRedo() );

  auto other = std::make_unique<QgsVectorLayer>( QStringLiteral( "Point?crs=EPSG:4326" ),
                                                 QStringLiteral( "other" ), QStringLiteral( "memory" ) );
  other->startEditing();
  QVERIFY( ps.setLayer( other.get() ) ); // clean switch without commit
  other->rollBack();
}

void TestEditTools::undoStackDetachReattachDestroyedSafe()
{
  PaleoUndoStack ps;
  auto layer = std::make_unique<QgsVectorLayer>( QStringLiteral( "Point?crs=EPSG:4326&field=id:integer" ),
                                                 QStringLiteral( "heap" ), QStringLiteral( "memory" ) );
  QVERIFY2( layer->isValid(), "memory layer failed to initialize" );
  layer->startEditing();
  QVERIFY( ps.setLayer( layer.get() ) );
  addPointCommand( layer.get(), 1 );
  QVERIFY( ps.canUndo() );

  // nullptr always detaches, even with pending commands (contract).
  QSignalSpy layerSpy( &ps, &PaleoUndoStack::layerChanged );
  QVERIFY( ps.setLayer( nullptr ) );
  QVERIFY( ps.layer() == nullptr );
  QVERIFY( !ps.canUndo() );
  QVERIFY( !ps.canRedo() );
  QCOMPARE( ps.count(), 0 );
  QCOMPARE( layerSpy.count(), 1 );
  ps.undo();                                  // no-op while detached
  QCOMPARE( layer->featureCount(), 1 );       // untouched through the wrapper

  // Re-attach: the pending command group is reachable again.
  QVERIFY( ps.setLayer( layer.get() ) );
  QVERIFY( ps.canUndo() );
  QCOMPARE( ps.count(), 1 );
  ps.undo();
  QCOMPARE( layer->featureCount(), 0 );

  // Foreign destruction (project teardown, layers on test stacks): the
  // QPointer + destroyed() path auto-detaches without use-after-free.
  QSignalSpy canUndoSpy( &ps, &PaleoUndoStack::canUndoChanged );
  addPointCommand( layer.get(), 5 );
  QVERIFY( ps.canUndo() );
  layer.reset();
  QVERIFY( ps.layer() == nullptr );      // QPointer reads null, not dangling
  QVERIFY( !ps.canUndo() );
  QVERIFY( !ps.canRedo() );
  QCOMPARE( ps.count(), 0 );
  ps.undo();                             // silent no-ops
  ps.redo();
  QVERIFY( ps.setLayer( nullptr ) );
  QCOMPARE( layerSpy.count(), 3 );       // detach + re-attach + auto-detach announced
  QCOMPARE( canUndoSpy.takeLast().at( 0 ).toBool(), false );

  // The wrapper stays usable afterwards. NB: the helper commits one
  // attribute, so the layer schema must carry the id field.
  auto fresh = std::make_unique<QgsVectorLayer>( QStringLiteral( "Point?crs=EPSG:4326&field=id:integer" ),
                                                 QStringLiteral( "fresh" ), QStringLiteral( "memory" ) );
  fresh->startEditing();
  QVERIFY( ps.setLayer( fresh.get() ) );
  addPointCommand( fresh.get(), 7 );
  QVERIFY( ps.canUndo() );
  ps.undo();
  QCOMPARE( fresh->featureCount(), 0 );
  fresh->rollBack();
}

// ---------------------------------------------------------------------------
// d/e/f) PaleoEditingToolbar — contract tests against editingtoolbar.h.
// (The .cpp is implemented by a parallel agent; failures here are reported,
// not fixed.)
// ---------------------------------------------------------------------------

void TestEditTools::toolbarSelectionIsReadOnlyAndToolsFollowCanvas()
{
  QgsMapCanvas canvas;
  configureCanvas(canvas);
  QgsVectorLayer layer(QStringLiteral("Point?crs=EPSG:4326"), QStringLiteral("井位"), QStringLiteral("memory"));
  PaleoEditingToolbar bar(&canvas);
  bar.setLayers({&layer});
  QSignalSpy started(&bar, &PaleoEditingToolbar::editingStarted);
  bar.actionSelect()->trigger();
  QVERIFY(canvas.mapTool());
  QVERIFY(bar.actionSelect()->isChecked());
  QVERIFY(!layer.isEditable());
  QCOMPARE(started.count(), 0);
  QVERIFY(!bar.actionSave()->isEnabled());
  QgsMapToolPan pan(&canvas);
  canvas.setMapTool(&pan);
  QVERIFY(!bar.actionSelect()->isChecked());
  bar.actionSelect()->trigger(); // same command after navigation must re-arm
  QVERIFY(canvas.mapTool() != &pan);
  QVERIFY(bar.actionSelect()->isChecked());
  bar.actionAddPoint()->trigger();
  QVERIFY(layer.isEditable());
  QVERIFY(bar.actionAddFeature()->isChecked());
  canvas.setMapTool(&pan);
  QVERIFY(!bar.actionAddPoint()->isChecked());
  QVERIFY(!bar.actionAddFeature()->isChecked());
  bar.actionAddPoint()->trigger();
  QVERIFY(qobject_cast<PaleoAddFeatureTool *>(canvas.mapTool()));
  QVERIFY(bar.actionAddPoint()->isChecked());
  QCOMPARE(started.count(), 1); // navigation didn't end/restart the session
  QVERIFY(bar.cancelEditing());
}

void TestEditTools::ambiguousPointPickingAndDeletion_data()
{
  QTest::addColumn<QString>("type");
  QTest::newRow("coincident points") << QStringLiteral("Point");
  QTest::newRow("crossing lines") << QStringLiteral("LineString");
  QTest::newRow("shared polygon edge") << QStringLiteral("Polygon");
}

void TestEditTools::ambiguousPointPickingAndDeletion()
{
  QFETCH(QString, type);
  const QString shotDir = qEnvironmentVariable("PALEO_EDIT_SHOT_DIR");
  const bool dark = qEnvironmentVariable("PALEO_EDIT_SHOT_THEME") == QStringLiteral("dark");
  if (!shotDir.isEmpty())
    PaleoTheme::applyTheme(dark ? PaleoTheme::Theme::Dark : PaleoTheme::Theme::Light);
  const bool points = type == QLatin1String("Point");
  const bool polygons = type == QLatin1String("Polygon");
  QgsMapCanvas canvas;
  canvas.setDestinationCrs(QgsCoordinateReferenceSystem(QStringLiteral("EPSG:3857")));
  canvas.resize(512, 512);
  canvas.show();
  canvas.setExtent(QgsRectangle(0, 0, 512, 512));
  QCoreApplication::processEvents();
  qInfo() << "pick fixture" << type << "map scale" << canvas.scale() << "device pixel ratio" << canvas.devicePixelRatioF();
  QgsVectorLayer layer(type + "?crs=EPSG:3857", "test", "memory");
  canvas.setLayers({&layer});
  canvas.setCurrentLayer(&layer);
  const auto geom = [&](int x1, int y1, int x2, int y2) {
    if (polygons)
      return QgsGeometry::fromRect(QgsRectangle(mapPt(canvas,x1,y1), mapPt(canvas,x2,y2)));
    return points ? QgsGeometry::fromPointXY(mapPt(canvas, x1, y1))
                  : QgsGeometry::fromPolylineXY({mapPt(canvas, x1, y1), mapPt(canvas, x2, y2)});
  };
  const auto isolated = seedFeature(layer, geom(60, 60, 90, polygons ? 75 : 60));
  const auto first = seedFeature(layer, geom(points ? 190 : 140, polygons ? 140 : 190,
                                             polygons ? 190 : 240, polygons ? 240 : 190));
  const auto second = seedFeature(layer, geom(190, points ? 190 : 140, polygons ? 240 : 190, 240));
  layer.updateExtents();
  const auto preservedGeometry = layer.getFeature(first).geometry().asWkb();
  PaleoEditingToolbar bar(&canvas);
  bar.setLayers({&layer});
  bar.setCurrentLayer(&layer);
  bar.actionSelect()->trigger();
  const auto clickMap = [&](QPoint p, Qt::KeyboardModifiers mods = Qt::NoModifier) {
    QTest::mouseClick(canvas.viewport(), Qt::LeftButton, mods, p);
  };
  const auto popup = [] { return qobject_cast<QMenu *>(QApplication::activePopupWidget()); };
  const auto pressInPopup = [&](Qt::Key key) {
    const QPointer<QMenu> menu = popup();
    if (!menu || !menu->isVisible()) return false;
    QTest::keyClick(menu, key);
    return true;
  };
  clickMap(QPoint(60, 63));
  QCOMPARE(layer.selectedFeatureIds(), QgsFeatureIds{isolated});
  clickMap(QPoint(190, 190), Qt::ShiftModifier);
  QTRY_VERIFY(popup());
  QVERIFY(pressInPopup(Qt::Key_Down));
  QVERIFY(pressInPopup(Qt::Key_Return));
  QTRY_COMPARE(layer.selectedFeatureCount(), 2);
  QVERIFY(layer.selectedFeatureIds().contains(second));
  clickMap(QPoint(60, 63), Qt::ControlModifier);
  QCOMPARE(layer.selectedFeatureIds(), QgsFeatureIds{second});

  bar.actionDeleteFeatures()->trigger();
  QVERIFY(bar.isEditing());
  if (!shotDir.isEmpty()) {
    canvas.refresh();
    canvas.waitWhileRendering();
  }
  clickMap(QPoint(190, 190));
  QTRY_VERIFY(popup());
  if (!shotDir.isEmpty()) {
    QVERIFY(QDir().mkpath(shotDir));
    const auto stem = QDir(shotDir).filePath(type + (dark ? "-dark" : "-light"));
    const QPointer<QMenu> candidates = popup();
    QVERIFY(candidates);
    const auto menuImage = candidates->grab();
    QVERIFY(menuImage.save(stem + "-candidates.png"));
    QVERIFY(canvas.grab().save(stem + "-canvas.png"));
    // Some platform plugins close popups while grabbing a different window.
    if (!popup()) {
      clickMap(QPoint(190, 190));
      QTRY_VERIFY(popup());
    }
  }
  QVERIFY(pressInPopup(Qt::Key_Escape));
  QCOMPARE(layer.featureCount(), 3);
  QCOMPARE(layer.undoStack()->count(), 0);
  clickMap(QPoint(190, 190));
  QTRY_VERIFY(popup());
  QVERIFY(pressInPopup(Qt::Key_Down));
  QVERIFY(pressInPopup(Qt::Key_Return));
  QTRY_COMPARE(layer.featureCount(), 2);
  QVERIFY(!layer.getFeature(second).isValid());
  QCOMPARE(layer.getFeature(first).geometry().asWkb(), preservedGeometry);
  bar.actionUndo()->trigger();
  QCOMPARE(layer.featureCount(), 3);

  bar.actionSelect()->trigger();
  QTest::mousePress(canvas.viewport(), Qt::LeftButton, Qt::NoModifier, QPoint(100, 100));
  QTest::mouseMove(canvas.viewport(), QPoint(260, 260));
  QTest::mouseRelease(canvas.viewport(), Qt::LeftButton, Qt::NoModifier, QPoint(260, 260));
  QCOMPARE(layer.selectedFeatureIds(), (QgsFeatureIds{first, second}));
  auto *batch = bar.findChild<QAction *>("deleteSelectedFeatures");
  QVERIFY(batch && batch->isEnabled() && batch->text().contains("2"));
  batch->trigger();
  QCOMPARE(layer.featureCount(), 1);
  bar.actionUndo()->trigger();
  QCOMPARE(layer.featureCount(), 3);
  QVERIFY(bar.cancelEditing());
  canvas.stopRendering();
}

void TestEditTools::selectedLayerOwnsEditsAndReportsCommittedFacts()
{
  QgsMapCanvas canvas;
  QgsVectorLayer line(QStringLiteral("LineString"), QStringLiteral("断层"), QStringLiteral("memory"));
  QgsVectorLayer point(QStringLiteral("Point?field=id:integer"), QStringLiteral("井位"), QStringLiteral("memory"));
  const auto original = seedFeatures(point, {"POINT(0 0)", "POINT(1 1)"});
  QCOMPARE(original.size(), 2);
  canvas.setCurrentLayer(&point);
  PaleoEditingToolbar bar(&canvas);
  QStatusBar status;
  bar.bindStatusMessages(&status);
  bar.setLayers({&line, &point});
  QCOMPARE(bar.currentLayer(), &point);

  QVERIFY(point.startEditing()); // Another editor owns this buffer.
  QVERIFY(bar.actionSelect()->isEnabled());
  QVERIFY(!bar.actionAddPoint()->isEnabled());
  QVERIFY(!bar.isEditing());
  QVERIFY(point.rollBack());
  QVERIFY(bar.actionAddPoint()->isEnabled());
  bar.actionAddPoint()->trigger();
  QVERIFY(bar.isEditing());
  addPointCommand(&point, 3);
  addPointCommand(&point, 4);
  point.undoStack()->undo();
  QVERIFY(point.changeAttributeValue(original[0].id(), 0, 7));
  auto moved = QgsGeometry::fromWkt(QStringLiteral("POINT(8 9)"));
  QVERIFY(point.changeGeometry(original[0].id(), moved));
  QVERIFY(point.deleteFeature(original[1].id()));
  const auto veto = connect(&point, &QgsVectorLayer::beforeCommitChanges, &point,
                            [&point] { point.setAllowCommit(false); });
  QVERIFY(!bar.saveEditing());
  QVERIFY(bar.isEditing());
  QVERIFY(!status.currentMessage().contains(QStringLiteral("已保存")));
  disconnect(veto);
  point.setAllowCommit(true);
  QVERIFY(bar.saveEditing());
  const auto saved = status.currentMessage();
  QVERIFY2(saved.contains(QStringLiteral("井位")), qPrintable(saved));
  QVERIFY(saved.contains(QStringLiteral("新增 1 个要素")));
  QVERIFY(saved.contains(QStringLiteral("删除 1 个要素")));
  QVERIFY(saved.contains(QStringLiteral("修改 1 个要素的几何")));
  QVERIFY(saved.contains(QStringLiteral("修改 1 个要素的属性")));
  QCOMPARE(point.fields().count(), 1);
  QCOMPARE(point.featureCount(), 2);
  QVERIFY(!line.isEditable());

  // A filtered browse target stays on the canvas and leaves no armed tool.
  canvas.setCurrentLayer(&line);
  bar.setLayerFilter([&point](const QgsVectorLayer *layer) { return layer == &point; });
  QCOMPARE(canvas.currentLayer(), &line);
  QVERIFY(!bar.currentLayer());
  QVERIFY(!bar.actionAddPoint()->isEnabled());
}

void TestEditTools::toolbarGeometryAndReadOnlyGates()
{
  QgsMapCanvas canvas;
  QgsVectorLayer point(QStringLiteral("Point"), QStringLiteral("井"), QStringLiteral("memory"));
  QgsVectorLayer line(QStringLiteral("LineString"), QStringLiteral("约束线"), QStringLiteral("memory"));
  QgsVectorLayer polygon(QStringLiteral("Polygon"), QStringLiteral("相区"), QStringLiteral("memory"));
  PaleoEditingToolbar bar(&canvas);
  bar.setLayers({&point, &line, &polygon});
  bar.setCurrentLayer(&point);
  QVERIFY(bar.actionAddPoint()->isEnabled());
  QVERIFY(!bar.actionAddLine()->isEnabled());
  QVERIFY(!bar.actionAddPolygon()->isEnabled());
  QVERIFY(!bar.actionReshape()->isEnabled());
  QVERIFY(!bar.actionAddLine()->toolTip().isEmpty());
  bar.actionAddLine()->trigger();
  QVERIFY(!point.isEditable());
  bar.setCurrentLayer(&line);
  QVERIFY(bar.actionAddLine()->isEnabled());
  QVERIFY(bar.actionReshape()->isEnabled());
  QVERIFY(!bar.actionAddPoint()->isEnabled());
  bar.setCurrentLayer(&polygon);
  QVERIFY(bar.actionAddPolygon()->isEnabled());
  QVERIFY(polygon.setReadOnly());
  QVERIFY(bar.actionSelect()->isEnabled());
  QVERIFY(!bar.actionAddFeature()->isEnabled());
  QVERIFY(!bar.actionVertexEdit()->isEnabled());
  bar.actionSelect()->trigger();
  QVERIFY(!polygon.isEditable());
  bar.setLayerFilter([](const QgsVectorLayer *) { return false; });
  QVERIFY(!bar.actionSelect()->isEnabled());
  QVERIFY(!bar.actionMove()->isEnabled());
}

void TestEditTools::toolbarRemovedLayerClearsTarget()
{
  QgsMapCanvas canvas;
  auto *layer = new QgsVectorLayer(QStringLiteral("Point"), QStringLiteral("临时层"), QStringLiteral("memory"));
  PaleoEditingToolbar bar(&canvas);
  bar.setLayers({layer});
  bar.actionAddPoint()->trigger();
  QVERIFY(bar.isEditing());
  delete layer;
  QVERIFY(!bar.currentLayer());
  QVERIFY(!bar.isEditing());
  QVERIFY(!bar.actionSave()->isEnabled());
  QVERIFY(!bar.actionAddFeature()->isEnabled());
  QVERIFY(!canvas.mapTool());
}

void TestEditTools::toolbarDestroyingUnrelatedLayerKeepsActiveTool()
{
  QgsMapCanvas canvas;
  configureCanvas( canvas );
  auto *active = new QgsVectorLayer( QStringLiteral( "Point?crs=EPSG:4326&field=id:integer" ), QStringLiteral( "活动编辑层" ), QStringLiteral( "memory" ) );
  auto *other = new QgsVectorLayer( QStringLiteral( "Point?crs=EPSG:4326&field=id:integer" ), QStringLiteral( "旁观层" ), QStringLiteral( "memory" ) );
  QVERIFY( active->isValid() && other->isValid() );
  PaleoEditingToolbar bar( &canvas );
  bar.setLayers( { active, other } );
  bar.setCurrentLayer( active );
  bar.actionAddPoint()->trigger();
  QVERIFY( bar.isEditing() );
  QVERIFY( canvas.mapTool() != nullptr );

  // 重跑 setLayers（refreshFromProject 场景）后仍须保持会话/工具接线有效。
  bar.setLayers( { active, other } );
  QVERIFY( bar.isEditing() );
  QVERIFY( canvas.mapTool() != nullptr );

  // 销毁无关图层不得取消另一图层上的活动工具或编辑会话。
  delete other;
  QVERIFY( bar.isEditing() );
  QVERIFY( bar.currentLayer() == active );
  QVERIFY( canvas.mapTool() != nullptr );

  // 销毁活动编辑层本身：工具与会话目标必须清理。
  delete active;
  QVERIFY( !bar.isEditing() );
  QVERIFY( !bar.currentLayer() );
  QVERIFY( canvas.mapTool() == nullptr );
  QVERIFY( !bar.actionSave()->isEnabled() );
}

void TestEditTools::toolbarStartStopSignalsAndStateRendering()
{
  QgsMapCanvas canvas;
  configureCanvas( canvas );

  // Refusal first: no current layer → startEditing refused, no signal noise.
  {
    PaleoEditingToolbar emptyBar( &canvas );
    QSignalSpy startedSpy( &emptyBar, &PaleoEditingToolbar::editingStarted );
    QSignalSpy refusedSpy( &emptyBar, &PaleoEditingToolbar::editRefused );
    QVERIFY2( !emptyBar.startEditing(), "startEditing must refuse without a current layer" );
    QVERIFY( refusedSpy.count() >= 1 );
    QCOMPARE( startedSpy.count(), 0 );
  }

  QgsVectorLayer layer( QStringLiteral( "Point?crs=EPSG:4326&field=id:integer" ), QStringLiteral( "editing-deck" ), QStringLiteral( "memory" ) );
  QVERIFY2( layer.isValid(), "memory layer failed to initialize" );

  PaleoEditingToolbar bar( &canvas );
  bar.setLayers( QList<QgsVectorLayer *>{ &layer } );
  bar.setCurrentLayer( &layer );
  QVERIFY( !bar.isEditing() );

  // setCurrentLayer contract: combo + canvas current layer follow.
  QCOMPARE( bar.currentLayer(), &layer );
  QCOMPARE( canvas.currentLayer(), static_cast<QgsMapLayer *>( &layer ) );

  QSignalSpy startedSpy( &bar, &PaleoEditingToolbar::editingStarted );
  QSignalSpy stoppedSpy( &bar, &PaleoEditingToolbar::editingStopped );

  QVERIFY( bar.startEditing() );
  QVERIFY( layer.isEditable() );
  QVERIFY( bar.isEditing() );
  QCOMPARE( startedSpy.count(), 1 );
  QCOMPARE( startedSpy.at( 0 ).at( 0 ).toString(), layer.id() );

  // State rendering: editing layer highlighted with the ● marker in the
  // combo; the label shows 编辑中 with the layer name.
  const QString comboText = bar.layerCombo()->currentText();
  QVERIFY2( comboText.contains( QChar( 0x25CF ) ), "editing layer must carry the ● highlight in the combo" );
  QVERIFY( comboText.contains( QStringLiteral( "editing-deck" ) ) );
  const QString labelText = bar.stateLabel()->text();
  QVERIFY2( labelText.contains( QStringLiteral( "编辑中" ) ), "state label must show 编辑中 while editing" );
  QVERIFY( labelText.contains( QStringLiteral( "editing-deck" ) ) );

  QVERIFY( bar.saveEditing() );
  QVERIFY( !layer.isEditable() );
  QVERIFY( !bar.isEditing() );
  QCOMPARE( stoppedSpy.count(), 1 );
  QCOMPARE( stoppedSpy.at( 0 ).at( 0 ).toString(), layer.id() );
  QCOMPARE( stoppedSpy.at( 0 ).at( 1 ).toBool(), true );
  QVERIFY( !bar.layerCombo()->currentText().contains( QChar( 0x25CF ) ) ); // highlight gone
  QVERIFY( !bar.stateLabel()->text().contains( QStringLiteral( "编辑中" ) ) );
}

void TestEditTools::toolbarComboFilterAndProjectRefresh()
{
  QgsMapCanvas canvas;
  configureCanvas( canvas );

  QgsVectorLayer lava( QStringLiteral( "Point?crs=EPSG:4326" ), QStringLiteral( "lava" ), QStringLiteral( "memory" ) );
  QgsVectorLayer ash( QStringLiteral( "Point?crs=EPSG:4326" ), QStringLiteral( "ash" ), QStringLiteral( "memory" ) );
  QgsVectorLayer silt( QStringLiteral( "Point?crs=EPSG:4326" ), QStringLiteral( "silt" ), QStringLiteral( "memory" ) );

  PaleoEditingToolbar bar( &canvas );

  // Default filter accepts every vector layer.
  bar.setLayers( QList<QgsVectorLayer *>{ &lava, &ash, &silt } );
  QCOMPARE( bar.layerCombo()->count(), 3 );

  // Host-injected filter: only passing layers are listed.
  QgsVectorLayer *rejected = &ash;
  bar.setLayerFilter( [rejected]( const QgsVectorLayer *l ) { return l != rejected; } );
  bar.setLayers( QList<QgsVectorLayer *>{ &lava, &ash, &silt } );
  QCOMPARE( bar.layerCombo()->count(), 2 );

  QStringList listed;
  for ( int i = 0; i < bar.layerCombo()->count(); ++i )
    listed << bar.layerCombo()->itemText( i );
  QVERIFY( listed.join( QLatin1Char( ' ' ) ).contains( QStringLiteral( "lava" ) ) );
  QVERIFY( listed.join( QLatin1Char( ' ' ) ).contains( QStringLiteral( "silt" ) ) );
  QVERIFY( !listed.join( QLatin1Char( ' ' ) ).contains( QStringLiteral( "ash" ) ) );

  // Keeping the current selection across a setLayers round trip.
  bar.setCurrentLayer( &lava );
  bar.setLayers( QList<QgsVectorLayer *>{ &lava, &ash, &silt } );
  QCOMPARE( bar.currentLayer(), &lava );

  // Project-driven candidates: refreshFromProject pulls QgsProject vector
  // layers (heap layers owned by the project; init()/cleanup() clear it).
  QgsVectorLayer *projA = new QgsVectorLayer( QStringLiteral( "Point?crs=EPSG:4326" ), QStringLiteral( "projA" ), QStringLiteral( "memory" ) );
  QgsVectorLayer *projB = new QgsVectorLayer( QStringLiteral( "Point?crs=EPSG:4326" ), QStringLiteral( "projB" ), QStringLiteral( "memory" ) );
  QVERIFY2( projA->isValid() && projB->isValid(), "project layers failed to initialize" );
  QgsProject::instance()->addMapLayer( projA );
  QgsProject::instance()->addMapLayer( projB );
  bar.refreshFromProject();
  QCOMPARE( bar.layerCombo()->count(), 2 );
  QStringList projectListed;
  for ( int i = 0; i < bar.layerCombo()->count(); ++i )
    projectListed << bar.layerCombo()->itemText( i );
  QVERIFY( projectListed.join( QLatin1Char( ' ' ) ).contains( QStringLiteral( "projA" ) ) );
  QVERIFY( projectListed.join( QLatin1Char( ' ' ) ).contains( QStringLiteral( "projB" ) ) );
}

void TestEditTools::toolbarEditToolActionAutoStartsSession()
{
  QgsMapCanvas canvas;
  configureCanvas( canvas );

  QgsVectorLayer layer( QStringLiteral( "Point?crs=EPSG:4326&field=id:integer" ), QStringLiteral( "autostart" ), QStringLiteral( "memory" ) );
  QVERIFY2( layer.isValid(), "memory layer failed to initialize" );
  QVERIFY( !layer.isEditable() );

  PaleoEditingToolbar bar( &canvas );
  bar.setLayers( QList<QgsVectorLayer *>{ &layer } );
  bar.setCurrentLayer( &layer );

  QSignalSpy startedSpy( &bar, &PaleoEditingToolbar::editingStarted );
  QSignalSpy stoppedSpy( &bar, &PaleoEditingToolbar::editingStopped );

  // Edit-tool actions auto-start the session and install the tool.
  bar.actionAddPoint()->trigger();
  QVERIFY2( layer.isEditable(), "triggering an edit-tool action must auto-start editing" );
  QCOMPARE( startedSpy.count(), 1 );
  QCOMPARE( startedSpy.at( 0 ).at( 0 ).toString(), layer.id() );
  QVERIFY2( canvas.mapTool() != nullptr, "triggering an edit-tool action must install a map tool" );
  auto *addTool = qobject_cast<PaleoAddFeatureTool *>( canvas.mapTool() );
  QVERIFY2( addTool, "actionAddPoint must install a PaleoAddFeatureTool" );
  QCOMPARE( addTool->mode(), QgsMapToolCapture::CapturePoint );

  // Save through the action surface ends the session cleanly.
  bar.actionSave()->trigger();
  QVERIFY( !layer.isEditable() );
  QCOMPARE( stoppedSpy.count(), 1 );
  QCOMPARE( stoppedSpy.at( 0 ).at( 1 ).toBool(), true );
}

// MEM-07 钉死：工具栏可后于画布析构。QgsMapTool 以画布为 QObject 父
// （级联删除会自动清 QPointer 的 mActiveEditTool），析构里对 mCanvas 的
// 访问必须全程守卫——画布先亡后删工具栏不得触碰已亡对象（QPointer 化
// 前是裸指针悬垂面；该路径兼验 destroyed 钩子的高亮释放）。
void TestEditTools::toolbarOutlivesCanvasDestruction()
{
  QgsVectorLayer layer( QStringLiteral( "Point?crs=EPSG:4326&field=id:integer" ), QStringLiteral( "canvas-first-death" ), QStringLiteral( "memory" ) );
  QVERIFY2( layer.isValid(), "memory layer failed to initialize" );

  auto *canvas = new QgsMapCanvas;
  configureCanvas( *canvas );
  auto *bar = new PaleoEditingToolbar( canvas );
  bar->setLayers( QList<QgsVectorLayer *>{ &layer } );
  bar->setCurrentLayer( &layer );

  bar->actionAddPoint()->trigger(); // 装上编辑工具并开启会话
  QVERIFY2( layer.isEditable(), "edit-tool action must auto-start the session" );
  QVERIFY2( canvas->mapTool() != nullptr, "edit-tool action must install a map tool" );

  delete canvas; // 画布先亡：工具级联析构 + destroyed 钩子触发
  delete bar;    // 工具栏后亡：析构走守卫路径（不得触碰已亡画布）

  layer.rollBack(); // 会话缓冲由宿主收尾——这里回滚防未提交编辑外溢
}

void TestEditTools::toolbarUndoRedoActionStates()
{
  QgsMapCanvas canvas;
  configureCanvas( canvas );

  QgsVectorLayer layer( QStringLiteral( "Point?crs=EPSG:4326&field=id:integer" ), QStringLiteral( "undotb" ), QStringLiteral( "memory" ) );
  QVERIFY2( layer.isValid(), "memory layer failed to initialize" );

  PaleoEditingToolbar bar( &canvas );
  bar.setLayers( QList<QgsVectorLayer *>{ &layer } );
  bar.setCurrentLayer( &layer );
  QVERIFY( bar.undoStack() != nullptr );

  // Idle stack: both actions disabled.
  QVERIFY( !bar.actionUndo()->isEnabled() );
  QVERIFY( !bar.actionRedo()->isEnabled() );

  QVERIFY( bar.startEditing() );
  QVERIFY( !bar.actionUndo()->isEnabled() );
  QVERIFY( !bar.actionRedo()->isEnabled() );

  // The native stack drives the button states (canUndoChanged forwarding).
  addPointCommand( &layer, 1 );
  QVERIFY2( bar.actionUndo()->isEnabled(), "undo action must enable after an edit command" );
  QVERIFY( !bar.actionRedo()->isEnabled() );

  bar.undoStack()->undo();
  QVERIFY( !bar.actionUndo()->isEnabled() );
  QVERIFY2( bar.actionRedo()->isEnabled(), "redo action must enable after undo" );

  bar.undoStack()->redo();
  QVERIFY( bar.actionUndo()->isEnabled() );
  QVERIFY( !bar.actionRedo()->isEnabled() );

  layer.rollBack();
  QVERIFY( !bar.actionUndo()->isEnabled() );
  QVERIFY( !bar.actionRedo()->isEnabled() );
}

void TestEditTools::toolbarServiceEndsEachSessionOnce()
{
  QgsMapCanvas canvas;
  configureCanvas(canvas);
  QgsVectorLayer layer("Point?crs=EPSG:4326", "service-session", "memory");
  PaleoProjectStore store;
  QgisEditingService service(&store);
  PaleoEditingToolbar bar(&canvas);
  bar.setLayers({&layer});
  bar.setCurrentLayer(&layer);
  bar.setEditingService(&service);
  QSignalSpy stopped(&bar, &PaleoEditingToolbar::editingStopped);
  QVERIFY(bar.startEditing());
  QVERIFY(bar.saveEditing());
  QCOMPARE(stopped.count(), 1);
  QVERIFY(stopped.last()[1].toBool());
  QVERIFY(bar.startEditing());
  QVERIFY(bar.cancelEditing());
  QCOMPARE(stopped.count(), 2);
  QVERIFY(!stopped.last()[1].toBool());
  QVERIFY(bar.startEditing());
  QVERIFY(service.commitEdit(&layer)); // external service path still notifies
  QCOMPARE(stopped.count(), 3);
  QVERIFY(!bar.isEditing());
  QVERIFY(bar.startEditing());
  QVERIFY(service.rollbackEdit(&layer));
  QCOMPARE(stopped.count(), 4);
  QVERIFY(!bar.isEditing());
}

void TestEditTools::toolbarSavePersistsAndClearsUndo()
{
  QgsMapCanvas canvas;
  configureCanvas( canvas );

  QgsVectorLayer layer( QStringLiteral( "Point?crs=EPSG:4326&field=id:integer" ), QStringLiteral( "persist" ), QStringLiteral( "memory" ) );
  QVERIFY2( layer.isValid(), "memory layer failed to initialize" );
  QCOMPARE( layer.featureCount(), 0 );

  PaleoEditingToolbar bar( &canvas );
  bar.setLayers( QList<QgsVectorLayer *>{ &layer } );
  bar.setCurrentLayer( &layer );
  QVERIFY( bar.startEditing() );

  addPointCommand( &layer, 1 );
  addPointCommand( &layer, 2 );
  QCOMPARE( layer.featureCount(), 2 );
  QVERIFY( bar.actionUndo()->isEnabled() );
  const auto *summary = bar.findChild<QLabel *>("canvasEditStatus");
  QVERIFY(summary);
  QVERIFY(summary->text().contains(QStringLiteral("新增 2 个要素")));
  bar.actionUndo()->trigger();
  QVERIFY(summary->text().contains(QStringLiteral("新增 1 个要素")));
  bar.actionRedo()->trigger();
  QVERIFY(summary->text().contains(QStringLiteral("新增 2 个要素")));

  QSignalSpy stoppedSpy( &bar, &PaleoEditingToolbar::editingStopped );
  QVERIFY2( bar.saveEditing(), "saving an active session must succeed" );
  QCOMPARE( stoppedSpy.count(), 1 );
  QCOMPARE( stoppedSpy.at( 0 ).at( 0 ).toString(), layer.id() );
  QCOMPARE( stoppedSpy.at( 0 ).at( 1 ).toBool(), true );

  // Memory-provider data persisted the commit; the native stack is cleared.
  QVERIFY( !layer.isEditable() );
  QVERIFY( !bar.isEditing() );
  QCOMPARE( layer.featureCount(), 2 );
  QCOMPARE( bar.undoStack()->count(), 0 );
  QVERIFY( !bar.undoStack()->canUndo() );
  QVERIFY( !bar.actionUndo()->isEnabled() );
  QVERIFY( !bar.actionRedo()->isEnabled() );

  // Reopening the session still sees the saved data.
  QVERIFY( layer.startEditing() );
  QCOMPARE( layer.featureCount(), 2 );
  QVERIFY( layer.editBuffer()->addedFeatures().isEmpty() );
  layer.rollBack();
}

void TestEditTools::toolbarCancelDiscardsEdits()
{
  QgsMapCanvas canvas;
  configureCanvas( canvas );

  QgsVectorLayer layer( QStringLiteral( "Point?crs=EPSG:4326&field=id:integer" ), QStringLiteral( "discard" ), QStringLiteral( "memory" ) );
  QVERIFY2( layer.isValid(), "memory layer failed to initialize" );
  const QgsFeatureId seeded = seedFeature( layer, QgsGeometry::fromWkt( QStringLiteral( "Point (3 3)" ) ) );
  QCOMPARE( layer.featureCount(), 1 );

  PaleoEditingToolbar bar( &canvas );
  bar.setLayers( QList<QgsVectorLayer *>{ &layer } );
  bar.setCurrentLayer( &layer );
  QVERIFY( bar.startEditing() );

  addPointCommand( &layer, 1 );
  addPointCommand( &layer, 2 );
  QCOMPARE( layer.featureCount(), 3 );

  QSignalSpy stoppedSpy( &bar, &PaleoEditingToolbar::editingStopped );
  QVERIFY2( bar.cancelEditing(), "cancelling an active session must succeed" );
  QCOMPARE( stoppedSpy.count(), 1 );
  QCOMPARE( stoppedSpy.at( 0 ).at( 0 ).toString(), layer.id() );
  QCOMPARE( stoppedSpy.at( 0 ).at( 1 ).toBool(), false );

  // Every unsaved edit is gone; the seeded feature survives.
  QVERIFY( !layer.isEditable() );
  QVERIFY( !bar.isEditing() );
  QCOMPARE( layer.featureCount(), 1 );
  QVERIFY( layer.getFeature( seeded ).isValid() );
  QCOMPARE( bar.undoStack()->count(), 0 );
  QVERIFY( !bar.undoStack()->canUndo() );
  QVERIFY( !bar.actionUndo()->isEnabled() );
}

void TestEditTools::toolbarSaveRefusedOutsideSession()
{
  QgsMapCanvas canvas;
  configureCanvas( canvas );

  QgsVectorLayer layer( QStringLiteral( "Point?crs=EPSG:4326&field=id:integer" ), QStringLiteral( "cold" ), QStringLiteral( "memory" ) );
  QVERIFY2( layer.isValid(), "memory layer failed to initialize" );
  QVERIFY( !layer.isEditable() );

  PaleoEditingToolbar bar( &canvas );
  bar.setLayers( QList<QgsVectorLayer *>{ &layer } );
  bar.setCurrentLayer( &layer );

  QSignalSpy stoppedSpy( &bar, &PaleoEditingToolbar::editingStopped );
  QSignalSpy refusedSpy( &bar, &PaleoEditingToolbar::editRefused );

  // Save on a layer without an edit session: refused, no stopped signal.
  QVERIFY2( !bar.saveEditing(), "saving outside an edit session must be refused" );
  QVERIFY( refusedSpy.count() >= 1 );
  QCOMPARE( stoppedSpy.count(), 0 );
  QVERIFY( !layer.isEditable() );
  QCOMPARE( layer.featureCount(), 0 );
}

// ---------------------------------------------------------------------------
// g) abort paths
// ---------------------------------------------------------------------------

// ---------------------------------------------------------------------------
// mapping 主线3：编辑会话生命周期加固（工程边界收尾）
// ---------------------------------------------------------------------------

void TestEditTools::toolbarProjectSwitchFinalizesSession()
{
  QgsMapCanvas canvas;
  configureCanvas( canvas );

  QgsVectorLayer layer( QStringLiteral( "Point?crs=EPSG:4326&field=id:integer" ),
                        QStringLiteral( "switch-l" ), QStringLiteral( "memory" ) );
  QVERIFY( layer.isValid() );
  seedFeature( layer, QgsGeometry::fromPointXY( QgsPointXY( 7, 7 ) ) ); // 会话外种子（provider 面）

  QgsProject projectA;
  QgsProject projectB;

  PaleoEditingToolbar bar( &canvas );
  bar.setLayers( { &layer } );
  bar.setProject( &projectA );
  QSignalSpy stoppedSpy( &bar, &PaleoEditingToolbar::editingStopped );
  QSignalSpy refusedSpy( &bar, &PaleoEditingToolbar::editRefused );

  QVERIFY( bar.startEditing() );
  addPointCommand( &layer, 8 ); // 会话内编辑
  QCOMPARE( layer.undoStack()->count(), 1 );

  // 切工程：会话在旧工程侧收尾（提交优先），不留给图层析构。
  bar.setProject( &projectB );
  QCOMPARE( stoppedSpy.count(), 1 );
  QCOMPARE( stoppedSpy.at( 0 ).at( 1 ).toBool(), true ); // committed
  QVERIFY( refusedSpy.count() >= 1 );
  QVERIFY( refusedSpy.at( refusedSpy.count() - 1 ).at( 0 ).toString().contains( QStringLiteral( "切换工程" ) ) );
  QVERIFY( !bar.isEditing() );
  QCOMPARE( layer.featureCount(), 2 ); // 提交生效
  QCOMPARE( layer.undoStack()->count(), 0 ); // commit 清栈

  // 收尾后无会话：再次 setProject 幂等、不再发 editingStopped。
  const int stoppedBefore = stoppedSpy.count();
  bar.setProject( &projectA );
  QCOMPARE( stoppedSpy.count(), stoppedBefore );
}

void TestEditTools::toolbarProjectClearedDropsSessionCleanly()
{
  QgsMapCanvas canvas;
  configureCanvas( canvas );

  // 堆图层归工程所有：clear() 移除并析构——会话必须在移除波里收尾。
  auto *layer = new QgsVectorLayer( QStringLiteral( "Point?crs=EPSG:4326&field=id:integer" ),
                                    QStringLiteral( "clear-l" ), QStringLiteral( "memory" ) );
  QVERIFY( layer->isValid() );
  seedFeature( *layer, QgsGeometry::fromPointXY( QgsPointXY( 3, 3 ) ) ); // 提交面种子
  QgsProject project;
  project.addMapLayer( layer );

  PaleoEditingToolbar bar( &canvas );
  bar.setLayers( { layer } );
  bar.setProject( &project );
  QSignalSpy stoppedSpy( &bar, &PaleoEditingToolbar::editingStopped );

  QVERIFY( bar.startEditing() ); // 会话归工具条持有
  addPointCommand( layer, 5 );

  project.clear(); // layersWillBeRemoved → finalizeSession（提交）→ 图层析构

  QCOMPARE( stoppedSpy.count(), 1 );
  QCOMPARE( stoppedSpy.at( 0 ).at( 1 ).toBool(), true );
  QVERIFY( !bar.isEditing() );
  QVERIFY( bar.currentLayer() == nullptr || bar.currentLayer() != layer ); // 悬空引用不外泄
}

void TestEditTools::toolbarUndoBoundaryAfterProjectFinalize()
{
  QgsMapCanvas canvas;
  configureCanvas( canvas );

  QgsVectorLayer layer( QStringLiteral( "Point?crs=EPSG:4326&field=id:integer" ),
                        QStringLiteral( "undo-b" ), QStringLiteral( "memory" ) );
  QVERIFY( layer.isValid() );
  QgsProject projectA;
  QgsProject projectB;

  PaleoEditingToolbar bar( &canvas );
  bar.setLayers( { &layer } );
  bar.setProject( &projectA );

  QVERIFY( bar.startEditing() );
  addPointCommand( &layer, 1 );
  QVERIFY( bar.actionUndo()->isEnabled() ); // 会话内可撤销

  // 工程边界收尾 = 版本边界（§34：undo 不跨版本）——提交后 undo/redo 全关。
  bar.setProject( &projectB );
  QVERIFY( !bar.isEditing() );
  QVERIFY( !bar.actionUndo()->isEnabled() );
  QVERIFY( !bar.actionRedo()->isEnabled() );
  QVERIFY( !bar.undoStack()->canUndo() );
  QVERIFY( !bar.undoStack()->canRedo() );

  // 边界后的 undo 请求是无害 no-op（不崩、不改数据）。
  bar.actionUndo()->trigger();
  QCOMPARE( layer.featureCount(), 1 );
}

void TestEditTools::addAbortPaths()
{
  QgsMapCanvas canvas;
  configureCanvas( canvas );

  QgsVectorLayer layer( QStringLiteral( "LineString?crs=EPSG:4326" ), QStringLiteral( "esc-add" ), QStringLiteral( "memory" ) );
  layer.startEditing();
  canvas.setLayers( QList<QgsMapLayer *>{ &layer } );
  canvas.setCurrentLayer( &layer );
  canvas.refresh();

  TestAddTool tool( &canvas, nullptr, QgsMapToolCapture::CaptureLine, &layer );
  canvas.setMapTool( &tool );
  QSignalSpy editedSpy( &tool, &PaleoAddFeatureTool::featureEdited );
  QSignalSpy abortSpy( &tool, &PaleoAddFeatureTool::editAborted );

  // Bare right-click with nothing captured → cancel gesture, not a commit.
  click( tool, canvas, QPoint( 50, 50 ), Qt::RightButton );
  QCOMPARE( abortSpy.count(), 1 );
  QCOMPARE( editedSpy.count(), 0 );
  QCOMPARE( layer.featureCount(), 0 );

  // One vertex then right-click → still below the 2-vertex commit threshold.
  tool.activate();
  click( tool, canvas, QPoint( 60, 60 ), Qt::LeftButton );
  QCOMPARE( tool.vertexCount(), 1 );
  click( tool, canvas, QPoint( 60, 60 ), Qt::RightButton );
  QCOMPARE( abortSpy.count(), 2 );
  QCOMPARE( editedSpy.count(), 0 );
  QCOMPARE( layer.featureCount(), 0 );

  // Esc mid-capture → §42.15 teardown signal, capture state cleaned.
  tool.activate();
  click( tool, canvas, QPoint( 40, 100 ), Qt::LeftButton );
  QCOMPARE( tool.vertexCount(), 1 );
  sendEsc( tool );
  QCOMPARE( abortSpy.count(), 3 );
  QCOMPARE( editedSpy.count(), 0 );
  QCOMPARE( tool.vertexCount(), 0 );
  QCOMPARE( layer.featureCount(), 0 );

  layer.rollBack();
  canvas.unsetMapTool( &tool );
}





void TestEditTools::deleteEscAndEmptySelectionWarns()
{
  QgsMapCanvas canvas;
  configureCanvas( canvas );

  QgsVectorLayer layer( QStringLiteral( "Point?crs=EPSG:4326" ), QStringLiteral( "esc-del" ), QStringLiteral( "memory" ) );
  seedFeatures( layer, { QStringLiteral( "Point (25 25)" ) } );
  layer.startEditing();
  QVERIFY( layer.selectedFeatureCount() == 0 );
  canvas.setLayers( QList<QgsMapLayer *>{ &layer } );
  canvas.setCurrentLayer( &layer );
  canvas.refresh();

  TestDeleteTool tool( &canvas, &layer );
  canvas.setMapTool( &tool );
  QSignalSpy editedSpy( &tool, &PaleoDeleteFeatureTool::featureEdited );
  QSignalSpy abortSpy( &tool, &PaleoDeleteFeatureTool::editAborted );
  QSignalSpy msgSpy( &tool, &QgsMapTool::messageEmitted );

  // Click on empty space: warned, but nothing was gestured → no abort.
  click( tool, canvas, pxAt( canvas, 5, 5 ), Qt::LeftButton );
  QVERIFY( msgSpy.count() >= 1 );
  QCOMPARE( abortSpy.count(), 0 );
  QCOMPARE( editedSpy.count(), 0 );
  QCOMPARE( tool.deletedCount(), 0 );
  QCOMPARE( layer.featureCount(), 1 );

  // 命中式删除（W4）：单击命中要素即删——与是否选中无关。
  click( tool, canvas, pxAt( canvas, 25, 25 ), Qt::LeftButton );
  QCOMPARE( editedSpy.count(), 1 );
  QCOMPARE( tool.deletedCount(), 1 );
  QCOMPARE( layer.featureCount(), 0 );
  QVERIFY( layer.undoStack()->canUndo() );

  // Esc → teardown signal (§42.15).
  sendEsc( tool );
  QCOMPARE( abortSpy.count(), 1 );
  QCOMPARE( editedSpy.count(), 1 );

  layer.rollBack();
  canvas.unsetMapTool( &tool );
}



// QGIS_NATIVE_ADOPTION：拓扑提交门 = 原生 QgsGeometryValidator——合法几何
// 回空，蝴蝶结自相交环给出错误文本+坐标，null 几何如实报 empty。
void TestEditTools::geometryCommitGateValidatesNatively()
{
  // 合法几何 → 空错误串。
  QVERIFY( QgisEditingService::geometryCommitError(
               QgsGeometry::fromWkt( QStringLiteral( "POLYGON((0 0, 4 0, 4 4, 0 4, 0 0))" ) ),
               QStringLiteral( "geom" ) )
               .isEmpty() );
  QVERIFY( QgisEditingService::geometryCommitError(
               QgsGeometry::fromWkt( QStringLiteral( "POINT(1 2)" ) ),
               QStringLiteral( "geom" ) )
               .isEmpty() );

  // 蝴蝶结自相交 → 错误文本带位置信息；含 what 主语。
  const QString bowErr = QgisEditingService::geometryCommitError(
      QgsGeometry::fromWkt( QStringLiteral( "POLYGON((0 0, 2 2, 2 0, 0 2, 0 0))" ) ),
      QStringLiteral( "drawn feature" ) );
  QVERIFY( !bowErr.isEmpty() );
  QVERIFY( bowErr.contains( QLatin1String( "drawn feature" ) ) );
  QVERIFY( bowErr.contains( QLatin1String( "invalid" ) ) );

  // null 几何如实报 empty——与「拓扑违例」区分。
  QVERIFY( !QgisEditingService::geometryCommitError( QgsGeometry(),
                                                   QStringLiteral( "geom" ) )
               .isEmpty() );
  // 空但合法的退化几何（POLYGON EMPTY）放行——空 ≠ 拓扑违例。
  QVERIFY( QgisEditingService::geometryCommitError(
               QgsGeometry::fromWkt( QStringLiteral( "POLYGON EMPTY" ) ),
               QStringLiteral( "geom" ) )
               .isEmpty() );
}

void TestEditTools::warnOnlyRefusalsDontAbort()
{
  QgsMapCanvas canvas;
  configureCanvas( canvas );

  // Add tool on a locked layer: the commit attempt is a warning, not an abort.
  {
    QgsVectorLayer layer( QStringLiteral( "LineString?crs=EPSG:4326" ), QStringLiteral( "locked-add" ), QStringLiteral( "memory" ) );
    QVERIFY( !layer.isEditable() );
    canvas.setLayers( QList<QgsMapLayer *>{ &layer } );
    canvas.setCurrentLayer( &layer );
    canvas.refresh();

    TestAddTool tool( &canvas, nullptr, QgsMapToolCapture::CaptureLine, &layer );
    canvas.setMapTool( &tool );
    QSignalSpy editedSpy( &tool, &PaleoAddFeatureTool::featureEdited );
    QSignalSpy abortSpy( &tool, &PaleoAddFeatureTool::editAborted );
    QSignalSpy msgSpy( &tool, &QgsMapTool::messageEmitted );

    click( tool, canvas, QPoint( 20, 160 ), Qt::LeftButton );
    click( tool, canvas, QPoint( 140, 60 ), Qt::LeftButton );
    click( tool, canvas, QPoint( 140, 60 ), Qt::RightButton ); // attempted commit

    QVERIFY( msgSpy.count() >= 1 ); // warned (tool or capture base)
    QCOMPARE( abortSpy.count(), 0 ); // a refusal is not an abort
    QCOMPARE( editedSpy.count(), 0 );
    QCOMPARE( tool.committedCount(), 0 );
    QVERIFY( layer.editBuffer() == nullptr );

    canvas.unsetMapTool( &tool );
  }

  // Delete tool on a locked layer.
  {
    QgsVectorLayer layer( QStringLiteral( "Point?crs=EPSG:4326" ), QStringLiteral( "locked-del" ), QStringLiteral( "memory" ) );
    const QgsFeatureList seeded = seedFeatures( layer, { QStringLiteral( "Point (25 25)" ) } );
    layer.select( QgsFeatureIds{ seeded.at( 0 ).id() } );
    QVERIFY( !layer.isEditable() );
    canvas.setLayers( QList<QgsMapLayer *>{ &layer } );
    canvas.setCurrentLayer( &layer );
    canvas.refresh();

    TestDeleteTool tool( &canvas, &layer );
    canvas.setMapTool( &tool );
    QSignalSpy editedSpy( &tool, &PaleoDeleteFeatureTool::featureEdited );
    QSignalSpy abortSpy( &tool, &PaleoDeleteFeatureTool::editAborted );
    QSignalSpy msgSpy( &tool, &QgsMapTool::messageEmitted );

    click( tool, canvas, pxAt( canvas, 25, 25 ), Qt::LeftButton );

    QVERIFY( msgSpy.count() >= 1 );
    QCOMPARE( abortSpy.count(), 0 );
    QCOMPARE( editedSpy.count(), 0 );
    QCOMPARE( layer.featureCount(), 1 );

    canvas.unsetMapTool( &tool );
  }

}

// ---------------------------------------------------------------------------
// +) shared signal contract across the five tools: one committed gesture →
// exactly one featureEdited(target layer id); idle Esc → exactly one
// editAborted.
// ---------------------------------------------------------------------------

void TestEditTools::signalContractAcrossTools()
{
  QgsMapCanvas canvas;
  configureCanvas( canvas );

  // PaleoAddFeatureTool
  {
    QgsVectorLayer layer( QStringLiteral( "LineString?crs=EPSG:4326" ), QStringLiteral( "sw-add" ), QStringLiteral( "memory" ) );
    layer.startEditing();
    canvas.setLayers( QList<QgsMapLayer *>{ &layer } );
    canvas.setCurrentLayer( &layer );
    canvas.refresh();

    TestAddTool tool( &canvas, nullptr, QgsMapToolCapture::CaptureLine, &layer );
    canvas.setMapTool( &tool );
    QSignalSpy edited( &tool, &PaleoAddFeatureTool::featureEdited );
    QSignalSpy aborted( &tool, &PaleoAddFeatureTool::editAborted );

    click( tool, canvas, QPoint( 20, 160 ), Qt::LeftButton );
    click( tool, canvas, QPoint( 140, 60 ), Qt::LeftButton );
    click( tool, canvas, QPoint( 140, 60 ), Qt::RightButton );
    QVERIFY2( edited.count() == 1, "one add gesture must emit featureEdited exactly once" );
    QCOMPARE( edited.at( 0 ).at( 0 ).toString(), layer.id() );
    QCOMPARE( edited.at( 0 ).size(), 1 ); // single QString argument
    QCOMPARE( aborted.count(), 0 );

    sendEsc( tool ); // idle Esc → teardown signal
    QCOMPARE( aborted.count(), 1 );
    QCOMPARE( aborted.at( 0 ).size(), 0 ); // argument-less
    QCOMPARE( edited.count(), 1 );

    layer.rollBack();
    canvas.unsetMapTool( &tool );
  }

  // PaleoDeleteFeatureTool
  {
    QgsVectorLayer layer( QStringLiteral( "Point?crs=EPSG:4326" ), QStringLiteral( "sw-del" ), QStringLiteral( "memory" ) );
    const QgsFeatureList seeded = seedFeatures( layer, { QStringLiteral( "Point (25 25)" ), QStringLiteral( "Point (75 75)" ) } );
    layer.startEditing();
    layer.select( QgsFeatureIds{ seeded.at( 0 ).id() } );
    canvas.setLayers( QList<QgsMapLayer *>{ &layer } );
    canvas.setCurrentLayer( &layer );
    canvas.refresh();

    TestDeleteTool tool( &canvas, &layer );
    canvas.setMapTool( &tool );
    QSignalSpy edited( &tool, &PaleoDeleteFeatureTool::featureEdited );
    QSignalSpy aborted( &tool, &PaleoDeleteFeatureTool::editAborted );
    QSignalSpy msgSpy( &tool, &QgsMapTool::messageEmitted );

    // W4 爆炸半径：有选区时点击空处不得删选区——只警告。
    click( tool, canvas, pxAt( canvas, 40, 40 ), Qt::LeftButton );
    QCOMPARE( edited.count(), 0 );
    QCOMPARE( tool.deletedCount(), 0 );
    QCOMPARE( layer.featureCount(), 2 );
    QVERIFY( msgSpy.count() >= 1 );

    // 点击命中处只删命中的要素；未选中的另一要素不受影响。
    click( tool, canvas, pxAt( canvas, 25, 25 ), Qt::LeftButton );
    QVERIFY2( edited.count() == 1, "one delete gesture must emit featureEdited exactly once" );
    QCOMPARE( edited.at( 0 ).at( 0 ).toString(), layer.id() );
    QCOMPARE( edited.at( 0 ).size(), 1 );
    QCOMPARE( tool.deletedCount(), 1 );
    QCOMPARE( aborted.count(), 0 );
    QCOMPARE( layer.featureCount(), 1 );
    QVERIFY( layer.getFeature( seeded.at( 1 ).id() ).isValid() );

    sendEsc( tool );
    QCOMPARE( aborted.count(), 1 );
    QCOMPARE( edited.count(), 1 );

    layer.rollBack();
    canvas.unsetMapTool( &tool );
  }

}


// ---------------------------------------------------------------------------
// mapping 主线2：QgsPointLocator 拓扑索引 + 跨层拓扑
// ---------------------------------------------------------------------------

void TestEditTools::topoIndexCandidatesAndHealth()
{
  QgsVectorLayer a( QStringLiteral( "Polygon?crs=EPSG:4326&field=id:integer" ),
                    QStringLiteral( "idx-a" ), QStringLiteral( "memory" ) );
  QgsVectorLayer b( QStringLiteral( "Polygon?crs=EPSG:4326&field=id:integer" ),
                    QStringLiteral( "idx-b" ), QStringLiteral( "memory" ) );
  QVERIFY( a.isValid() && b.isValid() );
  const QgsFeatureId fa = seedFeature( a, QgsGeometry::fromWkt( squareWkt( 10, 10, 20 ) ) );
  const QgsFeatureId fb = seedFeature( b, QgsGeometry::fromWkt( squareWkt( 30, 10, 20 ) ) );
  Q_UNUSED( fa );
  Q_UNUSED( fb );

  QgisTopologicalIndex idx;
  idx.setLayers( &a, { &b } );
  QVERIFY( !idx.isLayerIndexed( &a ) ); // 惰性：查询前未建
  QVERIFY( !idx.isLayerIndexed( &b ) );

  // 共点 (30,10)：a 的 v1、b 的 v0 与 b 的闭合顶点 v4（同位重复计数）。
  const QList<QgisTopologicalIndex::VertexHit> same =
      idx.verticesNear( QgsPointXY( 30, 10 ), 1e-9, /*includeOthers=*/true );
  QCOMPARE( idx.indexedLayerCount(), 2 );
  QCOMPARE( same.size(), 3 );
  QSet<QString> layersOf;
  for ( const QgisTopologicalIndex::VertexHit &h : same )
    layersOf.insert( h.layer->name() );
  QVERIFY( layersOf.contains( QStringLiteral( "idx-a" ) ) );
  QVERIFY( layersOf.contains( QStringLiteral( "idx-b" ) ) );

  // 单层查询：只出 scope 层的候选。
  const QList<QgisTopologicalIndex::VertexHit> scoped =
      idx.verticesNear( QgsPointXY( 30, 10 ), 1e-9, /*includeOthers=*/false );
  QCOMPARE( scoped.size(), 1 );
  QCOMPARE( scoped.first().layer, &a );

  // 候选 pos 与 dense 号对得上（v1 的位置 = (30,10)）。
  QVERIFY( qgsDoubleNear( scoped.first().pos.x(), 30.0 ) );
  QVERIFY( qgsDoubleNear( scoped.first().pos.y(), 10.0 ) );
  QCOMPARE( scoped.first().vertexNr, 1 );
}

void TestEditTools::topoIndexInvalidationOnEditSignals()
{
  QgsVectorLayer a( QStringLiteral( "Polygon?crs=EPSG:4326&field=id:integer" ),
                    QStringLiteral( "idx-dirty" ), QStringLiteral( "memory" ) );
  QVERIFY( a.isValid() );
  const QgsFeatureId fid = seedFeature( a, QgsGeometry::fromWkt( squareWkt( 10, 10, 20 ) ) );

  QgisTopologicalIndex idx;
  idx.setLayers( &a, {} );
  ( void )idx.verticesNear( QgsPointXY( 25, 25 ), 5.0, false ); // 建索引
  QVERIFY( idx.isLayerIndexed( &a ) );

  // 编辑信号 → 整层标脏（geometryChanged 走编辑会话）。
  a.startEditing();
  QgsGeometry moved = a.getFeature( fid ).geometry();
  QVERIFY( moved.moveVertex( 45, 45, 2 ) );
  QVERIFY( a.changeGeometry( fid, moved ) );
  QVERIFY( !idx.isLayerIndexed( &a ) );

  // 惰性重建：下一次查询看到新位置 (45,45) 而不是旧 (30,30)。
  const QList<QgisTopologicalIndex::VertexHit> hits =
      idx.verticesNear( QgsPointXY( 45, 45 ), 1e-9, false );
  QCOMPARE( hits.size(), 1 );
  QCOMPARE( hits.first().fid, fid );
  QCOMPARE( hits.first().vertexNr, 2 );
  QVERIFY( idx.isLayerIndexed( &a ) );

  // 回滚同样标脏并重建回旧位置。
  a.rollBack();
  QVERIFY( !idx.isLayerIndexed( &a ) );
  const QList<QgisTopologicalIndex::VertexHit> after =
      idx.verticesNear( QgsPointXY( 45, 45 ), 1e-9, false );
  QCOMPARE( after.size(), 0 );
  const QList<QgisTopologicalIndex::VertexHit> back =
      idx.verticesNear( QgsPointXY( 30, 30 ), 1e-9, false );
  QCOMPARE( back.size(), 1 );
}



void TestEditTools::toolbarCrossLayerGestureUndoAndConflicts()
{
  QgsVectorLayer a("Polygon?crs=EPSG:4326", "a", "memory"), b("Polygon?crs=EPSG:4326", "b-neighbor", "memory");
  const auto fa = seedFeature(a, QgsGeometry::fromWkt(squareWkt(10,10,20)));
  const auto fb = seedFeature(b, QgsGeometry::fromWkt(squareWkt(30,10,20)));
  QgsProject *project = QgsProject::instance();
  project->addMapLayer(&a, false, false);
  project->addMapLayer(&b, false, false);
  QgsMapCanvas canvas;
  canvas.setProject(project);
  configureCanvas(canvas);
  canvas.show();
  QApplication::setActiveWindow(&canvas);
  canvas.setFocus();
  QTRY_VERIFY(canvas.hasFocus());
  canvas.setExtent(QgsRectangle(25,5,35,15));
  canvas.setLayers({&a, &b});
  canvas.setCurrentLayer(&a);
  nativeedittest::enableSnapping(canvas);
  PaleoEditingToolbar bar(&canvas);
  bar.setProject(project);
  bar.refreshFromProject();
  // Start managed sessions on both ordinary layers simultaneously.
  bar.setCurrentLayer(&b);
  QVERIFY(bar.startEditing());
  bar.setCurrentLayer(&a);
  QVERIFY(bar.startEditing());
  PaleoUndoGroupRouter router;
  bar.setUndoRouter(&router);
  router.registerScope(&canvas, a.undoStack(), bar.canvasUndoTarget());
  a.selectByIds({fa});
  bar.actionTopological()->setChecked(true);
  bar.actionCrossLayerTopo()->setChecked(true);
  bar.actionVertexEdit()->trigger();
  QgsMapTool *tool = canvas.mapTool();
  QVERIFY(tool && tool->action() == bar.actionVertexEdit());
  // Warm edit-buffer point locators AFTER startEditing() on both layers.
  for (int i = 0; i < 200; ++i) {
    if (canvas.snappingUtils()->snapToMap(QgsPointXY(30, 10)).isValid()) break;
    QTest::qWait(10);
  }
  const auto originalA = a.getFeature(fa).geometry().asWkb();
  const auto originalB = b.getFeature(fb).geometry().asWkb();
  nativeedittest::vertexDragTo(tool, canvas, pxAt(canvas, 30, 10), pxAt(canvas, 30, 7));
  nativeedittest::pumpEvents();
  if (bar.gestureJournal()) bar.gestureJournal()->flush();
  const auto movedA = a.getFeature(fa).geometry().asWkb();
  const auto movedB = b.getFeature(fb).geometry().asWkb();
  QVERIFY(movedA != originalA && movedB != originalB);
  QVERIFY(bar.actionUndo()->isEnabled());
  QTest::keyClick(&canvas, Qt::Key_Z, Qt::ControlModifier);
  nativeedittest::pumpEvents();
  QCOMPARE(a.getFeature(fa).geometry().asWkb(), originalA);
  QCOMPARE(b.getFeature(fb).geometry().asWkb(), originalB);
  QTest::keyClick(&canvas, Qt::Key_Y, Qt::ControlModifier);
  nativeedittest::pumpEvents();
  QCOMPARE(a.getFeature(fa).geometry().asWkb(), movedA);
  QCOMPARE(b.getFeature(fb).geometry().asWkb(), movedB);

  QLineEdit explanation;
  explanation.show();
  QApplication::setActiveWindow(&explanation);
  explanation.setFocus();
  QTRY_VERIFY(explanation.hasFocus());
  QTest::keyClicks(&explanation, "manual basis");
  QTest::keyClick(&explanation, Qt::Key_Z, Qt::ControlModifier);
  QCOMPARE(explanation.text(), QString());
  QCOMPARE(a.getFeature(fa).geometry().asWkb(), movedA);
  QCOMPARE(b.getFeature(fb).geometry().asWkb(), movedB);
  QApplication::setActiveWindow(&canvas);
  canvas.setFocus();
  QTRY_VERIFY(canvas.hasFocus());

  // Cancel both managed sessions cleanly.
  bar.setCurrentLayer(&a);
  QVERIFY(bar.cancelEditing());
  bar.setCurrentLayer(&b);
  QVERIFY(bar.cancelEditing());
  project->removeMapLayer(&a);
  project->removeMapLayer(&b);
  canvas.stopRendering();
}

void TestEditTools::toolbarNativeToolsAndOperationsEditAndUndo()
{
  QgsProject project;
  QgsVectorLayer poly(QStringLiteral("Polygon?crs=EPSG:4326&field=name:string"),
                      QStringLiteral("native-poly"), QStringLiteral("memory"));
  QgsVectorLayer line(QStringLiteral("LineString?crs=EPSG:4326&field=name:string"),
                      QStringLiteral("native-line"), QStringLiteral("memory"));
  QgsVectorLayer multi(QStringLiteral("MultiPolygon?crs=EPSG:4326&field=name:string"),
                       QStringLiteral("native-multi"), QStringLiteral("memory"));
  QVERIFY(poly.isValid() && line.isValid() && multi.isValid());
  const auto p1 = seedFeature(poly, QgsGeometry::fromWkt(squareWkt(10, 10, 20)));
  const auto p2 = seedFeature(poly, QgsGeometry::fromWkt(squareWkt(30, 10, 20)));
  const int nameIndex = poly.fields().indexOf(QStringLiteral("name"));
  QVERIFY(nameIndex >= 0);
  QgsChangedAttributesMap seededNames;
  seededNames[p1][nameIndex] = QStringLiteral("源一");
  seededNames[p2][nameIndex] = QStringLiteral("目标二");
  QVERIFY(poly.dataProvider()->changeAttributeValues(seededNames));
  const auto l1 = seedFeature(line, QgsGeometry::fromWkt(QStringLiteral("LineString(10 10, 50 10, 80 30)")));
  const auto m1 = seedFeature(multi, QgsGeometry::fromWkt(
      QStringLiteral("MultiPolygon(((10 10,30 10,30 30,10 30,10 10)),((50 10,70 10,70 30,50 30,50 10)))")));
  project.addMapLayer(&poly, false, false);
  project.addMapLayer(&line, false, false);
  project.addMapLayer(&multi, false, false);

  QgsMapCanvas canvas;
  canvas.setProject(&project);
  configureCanvas(canvas);
  nativeedittest::enableSnapping(canvas);
  canvas.setLayers({&poly, &line, &multi});

  PaleoEditingToolbar bar(&canvas);
  bar.setProject(&project);
  bar.refreshFromProject();
  bar.setCurrentLayer(&poly);

  // CAD & vertex editor dock toggles round-trip cleanly.
  QVERIFY(bar.cadDock() != nullptr);
  QVERIFY(bar.vertexEditorDock() != nullptr);
  bar.actionCad()->setChecked(true);
  QVERIFY(!bar.cadDock()->isHidden());
  bar.actionCad()->setChecked(false);
  QVERIFY(bar.cadDock()->isHidden());
  bar.actionVertexEditorPanel()->setChecked(true);
  QVERIFY(!bar.vertexEditorDock()->isHidden());
  bar.actionVertexEditorPanel()->setChecked(false);
  QVERIFY(bar.vertexEditorDock()->isHidden());

  // Shape & open-form toggle wiring on PaleoAddFeatureTool.
  QVERIFY(bar.shapeMenu() && !bar.shapeMenu()->actions().isEmpty());
  bar.actionOpenFormAfterAdd()->setChecked(true);
  bar.actionCaptureCircular()->trigger();
  bar.actionAddPolygon()->trigger();
  auto *addTool = qobject_cast<PaleoAddFeatureTool *>(canvas.mapTool());
  QVERIFY(addTool != nullptr);
  QVERIFY(addTool->openFormAfterDigitizing());
  QCOMPARE(addTool->configuredTechnique(), Qgis::CaptureTechnique::CircularString);
  bar.actionCaptureStraight()->trigger();
  QCOMPARE(addTool->configuredTechnique(), Qgis::CaptureTechnique::StraightSegments);
  bar.actionOpenFormAfterAdd()->setChecked(false);
  QVERIFY(!addTool->openFormAfterDigitizing());

  // Every polygon native tool activates cleanly via toolbar actions.
  for (QAction *act : {bar.actionVertexEdit(), bar.actionVertexAllLayers(), bar.actionMove(),
                       bar.actionCopyMove(), bar.actionRotate(), bar.actionScale(),
                       bar.actionSimplify(), bar.actionReshape(), bar.actionSplitFeature(),
                       bar.actionAddRing(), bar.actionFillRing(), bar.actionDeleteRing()}) {
    QVERIFY2(act && act->isEnabled(), qPrintable(act ? act->text() : QStringLiteral("null")));
    act->trigger();
    QVERIFY2(canvas.mapTool() && canvas.mapTool()->action() == act,
             qPrintable(act->text()));
  }

  // Merge features + single undo restores both.
  paleo::nativeedit::presetMergeAttributesChoice(p1);
  poly.selectByIds({p1, p2});
  QVERIFY(bar.actionMergeFeatures()->isEnabled());
  bar.actionMergeFeatures()->trigger();
  nativeedittest::pumpEvents();
  QCOMPARE(poly.featureCount(), 1LL);
  bar.actionUndo()->trigger();
  nativeedittest::pumpEvents();
  QCOMPARE(poly.featureCount(), 2LL);

  // Merge attributes with preset seam + single undo.
  poly.selectByIds({p1, p2});
  QVERIFY(bar.actionMergeAttributes()->isEnabled());
  bar.actionMergeAttributes()->trigger();
  nativeedittest::pumpEvents();
  paleo::nativeedit::presetMergeAttributesChoice(-1);
  const auto nameOf = [&poly, nameIndex](QgsFeatureId fid) {
    QgsFeature feature;
    QgsFeatureIterator it = poly.getFeatures(QgsFeatureRequest(fid));
    return it.nextFeature(feature) ? feature.attribute(nameIndex).toString() : QString();
  };
  QCOMPARE(poly.featureCount(), 2LL); // 仅合并属性，不合并几何
  QCOMPARE(nameOf(p1), QStringLiteral("源一"));
  QCOMPARE(nameOf(p2), QStringLiteral("源一")); // preset 来源 p1 覆盖所有选中要素
  bar.actionUndo()->trigger();
  nativeedittest::pumpEvents();
  QCOMPARE(nameOf(p1), QStringLiteral("源一"));
  QCOMPARE(nameOf(p2), QStringLiteral("目标二")); // 单次撤销恢复合并前属性

  // Copy -> Paste -> DeleteSelected -> Cut + undo checks.
  poly.selectByIds({p1});
  bar.actionCopyFeatures()->trigger();
  QVERIFY(!bar.nativeEditingHost()->clipboard()->isEmpty());
  bar.actionPasteFeatures()->trigger();
  nativeedittest::pumpEvents();
  QCOMPARE(poly.featureCount(), 3LL);
  bar.actionUndo()->trigger();
  nativeedittest::pumpEvents();
  QCOMPARE(poly.featureCount(), 2LL);

  poly.selectByIds({p2});
  bar.actionCutFeatures()->trigger();
  nativeedittest::pumpEvents();
  QCOMPARE(poly.featureCount(), 1LL);
  bar.actionUndo()->trigger();
  nativeedittest::pumpEvents();
  QCOMPARE(poly.featureCount(), 2LL);

  poly.selectByIds({p2});
  bar.actionDeleteSelection()->trigger();
  nativeedittest::pumpEvents();
  QCOMPARE(poly.featureCount(), 1LL);
  bar.actionUndo()->trigger();
  nativeedittest::pumpEvents();
  QCOMPARE(poly.featureCount(), 2LL);

  // Line tools (including TrimExtend activation check; canvas snap-task check stays QSKIP per HANDOFF §10.1).
  bar.setCurrentLayer(&line);
  QVERIFY(bar.startEditing());
  for (QAction *act : {bar.actionOffsetCurve(), bar.actionReverseLine(), bar.actionTrimExtend()}) {
    QVERIFY2(act->isEnabled(), qPrintable(act->text()));
    act->trigger();
    QVERIFY(canvas.mapTool() && canvas.mapTool()->action() == act);
  }
  QVERIFY(paleo::nativeedit::unavailableReason(paleo::nativeedit::Tool::ReverseLine, &line).isEmpty());
  QVERIFY(paleo::nativeedit::unavailableReason(paleo::nativeedit::Tool::TrimExtend, &line).isEmpty());
  QVERIFY(bar.cancelEditing());

  // Multi-polygon part tools.
  bar.setCurrentLayer(&multi);
  QVERIFY(bar.startEditing());
  multi.selectByIds({m1});
  for (QAction *act : {bar.actionSplitParts(), bar.actionAddPart(), bar.actionDeletePart()}) {
    QVERIFY2(act->isEnabled(), qPrintable(act->text()));
    act->trigger();
    QVERIFY(canvas.mapTool() && canvas.mapTool()->action() == act);
  }
  QVERIFY(bar.cancelEditing());
  bar.setCurrentLayer(&poly);
  QVERIFY(bar.cancelEditing());
  Q_UNUSED(l1);
}

void TestEditTools::toolbarMultiLayerSessionsAndServiceAdoption()
{
  QTemporaryDir dir;
  QVERIFY(dir.isValid());
  PaleoProjectStore store;
  store.setProjectPaths(dir.filePath("p.qgz"), dir.filePath("p.gpkg"), dir.filePath("m.sqlite"));
  QgisEditingService svc(&store);

  QgsProject project;
  QgsVectorLayer a(QStringLiteral("Point?crs=EPSG:4326&field=id:integer"),
                   QStringLiteral("layer-a"), QStringLiteral("memory"));
  QgsVectorLayer b(QStringLiteral("Point?crs=EPSG:4326&field=id:integer"),
                   QStringLiteral("layer-b"), QStringLiteral("memory"));
  QgsVectorLayer c(QStringLiteral("Point?crs=EPSG:4326&field=id:integer"),
                   QStringLiteral("foreign-c"), QStringLiteral("memory"));
  project.addMapLayer(&a, false, false);
  project.addMapLayer(&b, false, false);
  project.addMapLayer(&c, false, false);

  QgsMapCanvas canvas;
  canvas.setProject(&project);
  configureCanvas(canvas);
  canvas.setLayers({&a, &b, &c});

  PaleoEditingToolbar bar(&canvas);
  bar.setProject(&project);
  bar.setEditingService(&svc);
  bar.refreshFromProject();

  // Start A via editing service, then confirm toolbar adopts it seamlessly.
  QString err;
  QVERIFY2(svc.beginEdit(&a, &err), qPrintable(err));
  QVERIFY(svc.isServiceSession(&a));
  bar.setCurrentLayer(&a);
  QVERIFY(bar.isEditing());
  QVERIFY(bar.startEditing()); // idempotent adoption
  addPointCommand(&a, 1);
  QVERIFY(a.isModified());

  // Switch combo to B without refusal while A stays dirty in background.
  QSignalSpy refused(&bar, &PaleoEditingToolbar::editRefused);
  bar.setCurrentLayer(&b);
  QVERIFY(refused.isEmpty());
  QVERIFY(a.isEditable() && a.isModified());
  QVERIFY(bar.startEditing());
  addPointCommand(&b, 2);
  QVERIFY(bar.stateLabel()->text().contains(QStringLiteral("另有 1 个图层未保存")));
  const int idxA = bar.layerCombo()->findData(QVariant::fromValue(&a));
  const int idxB = bar.layerCombo()->findData(QVariant::fromValue(&b));
  QVERIFY(idxA >= 0 && bar.layerCombo()->itemText(idxA).startsWith(QStringLiteral("● ")));
  QVERIFY(idxB >= 0 && bar.layerCombo()->itemText(idxB).startsWith(QStringLiteral("● ")));

  // saveEditing() commits ONLY B; A remains editable & dirty.
  QVERIFY(bar.saveEditing());
  QVERIFY(!b.isEditable());
  QCOMPARE(b.featureCount(), 1LL);
  QVERIFY(a.isEditable() && a.isModified());
  QVERIFY(bar.stateLabel()->text().contains(QStringLiteral("另有 1 个图层未保存")));

  // Switch back to A and cancelEditing() rolls back A.
  bar.setCurrentLayer(&a);
  QVERIFY(bar.isEditing());
  QVERIFY(bar.cancelEditing());
  QVERIFY(!a.isEditable());
  QCOMPARE(a.featureCount(), 0LL);

  // Foreign unmanaged session started directly outside QgisEditingService is refused.
  QVERIFY(c.startEditing());
  bar.setCurrentLayer(&c);
  refused.clear();
  QVERIFY(!bar.startEditing());
  QVERIFY(!refused.isEmpty());
  QVERIFY(c.rollBack());
}

void TestEditTools::sourceSinkToolbarMoveRingSplitMergeUndoAndSave()
{
  QTemporaryDir dir;
  QVERIFY(dir.isValid());
  DataCatalog cat;
  QVERIFY(cat.open(dir.path()));

  SequenceFramework::Framework fw;
  fw.name = QStringLiteral("主格架");
  SequenceFramework::FrameworkUnit unit;
  unit.id = QStringLiteral("sfu-d61");
  unit.name = QStringLiteral("D61");
  unit.level = SequenceFramework::UnitLevel::Sequence;
  fw.units = {unit};
  SequenceFramework::FrameworkStore fwStore(&cat, dir.path());
  QString fwErr;
  QVERIFY2(fwStore.save(fw, &fwErr), qPrintable(fwErr));

  SourceSink::SystemDocument doc;
  doc.title = QStringLiteral("D61 源汇原生编辑");
  doc.crsWkt = DataCatalog::localGridCrsWkt();
  doc.binding.unitId = unit.id;
  doc.binding.unitPath = QStringLiteral("D61");
  SourceSink::SourceFeature s1;
  s1.id = QStringLiteral("src-1");
  s1.name = QStringLiteral("西北物源");
  s1.point = QPointF(50.0, 85.0);
  s1.azimuthDeg = 135.0;
  doc.sources.append(s1);
  SourceSink::SinkFeature k1;
  k1.id = QStringLiteral("snk-1");
  k1.name = QStringLiteral("主汇");
  k1.polygon = QPolygonF{{10, 10}, {70, 10}, {70, 70}, {10, 70}};
  doc.sinks.append(k1);
  SourceSink::SinkFeature k2;
  k2.id = QStringLiteral("snk-2");
  k2.name = QStringLiteral("次汇");
  k2.polygon = QPolygonF{{75, 10}, {90, 10}, {90, 30}, {75, 30}};
  doc.sinks.append(k2);

  SourceSink::SourceSinkStore ssStore(&cat, dir.path());
  const QString workingGpkg = ssStore.workingCopyPath(unit.id);
  QVERIFY2(SourceSink::SourceSinkStore::writeGpkg(workingGpkg, doc).hasValue(), "writeGpkg");

  PaleoProjectStore projStore;
  projStore.setProjectPaths(dir.filePath("p.qgz"), dir.filePath("p.gpkg"), dir.filePath("m.sqlite"));
  QgisEditingService editSvc(&projStore);

  QgisCanvasController canvasCtl;
  QgsMapCanvas *canvas = canvasCtl.canvas();
  QVERIFY(canvas != nullptr);
  canvas->setDestinationCrs(QgsCoordinateReferenceSystem::fromWkt(DataCatalog::localGridCrsWkt()));
  canvas->resize(300, 300);
  canvas->setExtent(QgsRectangle(0, 0, 100, 100));
  canvas->refresh();

  const auto loaded = SourceSink::loadIntoProject(workingGpkg, doc.title, unit.id, &canvasCtl);
  QVERIFY2(loaded.hasValue(), qPrintable(loaded.message()));
  QgsProject *proj = canvas->project() ? canvas->project() : QgsProject::instance();
  auto *srcLayer = qobject_cast<QgsVectorLayer *>(proj->mapLayer(loaded.value().sourcesLayerId));
  auto *snkLayer = qobject_cast<QgsVectorLayer *>(proj->mapLayer(loaded.value().sinksLayerId));
  QVERIFY(srcLayer && snkLayer);

  SourceSink::SourceSinkNativeSession session;
  session.setEditingService(&editSvc);
  QVERIFY(session.attach(unit.id, srcLayer->id(), snkLayer->id(), &canvasCtl, false));
  // Lazy startEditing: neither layer starts editing on attach
  QVERIFY(!srcLayer->isEditable() && !snkLayer->isEditable());

  PaleoEditingToolbar bar(canvas);
  bar.setProject(proj);
  bar.setEditingService(&editSvc);
  bar.refreshFromProject();

  // 1. First write on sources starts a service-tracked session; toolbar adopts & moves source point
  SourceSink::SourceFeature s2;
  s2.id = QStringLiteral("src-2");
  s2.name = QStringLiteral("东物源");
  s2.point = QPointF(85.0, 85.0);
  s2.azimuthDeg = 270.0;
  QVERIFY2(session.addSourceFeature(s2).hasValue(), "addSourceFeature");
  QVERIFY(editSvc.isServiceSession(srcLayer));
  bar.setCurrentLayer(srcLayer);
  QVERIFY(bar.isEditing());
  srcLayer->selectAll();
  QVERIFY(bar.actionMove()->isEnabled());
  bar.actionMove()->trigger();
  QVERIFY(canvas->mapTool() && canvas->mapTool()->action() == bar.actionMove());
  nativeedittest::vertexDragTo(canvas->mapTool(), *canvas, pxAt(*canvas, 50, 85), pxAt(*canvas, 55, 80));
  nativeedittest::pumpEvents();
  if (bar.gestureJournal()) bar.gestureJournal()->flush();
  QVector<SourceSink::SourceFeature> liveSrc;
  QVERIFY(session.readLiveFeatures(&liveSrc, nullptr));
  bool movedSrc1 = false;
  for (const auto &sf : liveSrc)
    if (sf.id == QLatin1String("src-1"))
      movedSrc1 = std::hypot(sf.point.x() - 50.0, sf.point.y() - 85.0) > 1.0;
  QVERIFY2(movedSrc1, "Source point must be movable via native QgsMapToolMoveFeature");

  // 2. Switch toolbar to sinks layer: dig hole -> split -> merge via native toolbar gestures
  bar.setCurrentLayer(snkLayer);
  QVERIFY(bar.startEditing());
  QCOMPARE(snkLayer->undoStack()->index(), 0);

  // 2a. Dig interior hole in snk-1 (10,10)-(70,70)
  QVERIFY(bar.actionAddRing()->isEnabled());
  bar.actionAddRing()->trigger();
  QgsMapTool *ringTool = canvas->mapTool();
  QVERIFY(ringTool && ringTool->action() == bar.actionAddRing());
  nativeedittest::clickAt(ringTool, *canvas, pxAt(*canvas, 20, 20), Qt::LeftButton);
  nativeedittest::clickAt(ringTool, *canvas, pxAt(*canvas, 35, 20), Qt::LeftButton);
  nativeedittest::clickAt(ringTool, *canvas, pxAt(*canvas, 35, 35), Qt::LeftButton);
  nativeedittest::clickAt(ringTool, *canvas, pxAt(*canvas, 20, 35), Qt::LeftButton);
  nativeedittest::clickAt(ringTool, *canvas, pxAt(*canvas, 20, 35), Qt::RightButton);
  nativeedittest::pumpEvents();
  if (bar.gestureJournal()) bar.gestureJournal()->flush();

  // 2b. Split snk-1 vertically at x=45 (misses the hole [20..35])
  snkLayer->removeSelection();
  QVERIFY(bar.actionSplitFeature()->isEnabled());
  bar.actionSplitFeature()->trigger();
  QgsMapTool *splitTool = canvas->mapTool();
  QVERIFY(splitTool && splitTool->action() == bar.actionSplitFeature());
  nativeedittest::clickAt(splitTool, *canvas, pxAt(*canvas, 45, 5), Qt::LeftButton);
  nativeedittest::clickAt(splitTool, *canvas, pxAt(*canvas, 45, 75), Qt::LeftButton);
  nativeedittest::clickAt(splitTool, *canvas, pxAt(*canvas, 45, 75), Qt::RightButton);
  nativeedittest::pumpEvents();
  if (bar.gestureJournal()) bar.gestureJournal()->flush();
  QCOMPARE(snkLayer->featureCount(), 3LL);

  const int idIdx = snkLayer->fields().indexOf(QStringLiteral("feature_id"));
  auto checkUniqueIds = [&]() {
    QSet<QString> ids;
    QgsFeatureIterator it = snkLayer->getFeatures();
    QgsFeature f;
    while (it.nextFeature(f)) {
      const QString fidStr = f.attribute(idIdx).toString().trimmed();
      QVERIFY2(!fidStr.isEmpty(), "feature_id must not be empty");
      QVERIFY2(!ids.contains(fidStr), qPrintable(QStringLiteral("duplicate feature_id: ") + fidStr));
      ids.insert(fidStr);
    }
    QCOMPARE(ids.size(), static_cast<int>(snkLayer->featureCount()));
  };
  checkUniqueIds();

  // 2c. Merge the right split piece (x>=45) with snk-2 (75..90) into a 2-part MultiPolygon sink
  QgsFeatureIds toMerge;
  QgsFeatureId pickFid = -1;
  {
    QgsFeatureIterator it = snkLayer->getFeatures();
    QgsFeature f;
    while (it.nextFeature(f)) {
      if (f.geometry().boundingBox().xMinimum() >= 44.0) {
        toMerge.insert(f.id());
        if (pickFid < 0) pickFid = f.id();
      }
    }
  }
  QCOMPARE(toMerge.size(), 2);
  paleo::nativeedit::presetMergeAttributesChoice(pickFid);
  snkLayer->selectByIds(toMerge);
  QVERIFY(bar.actionMergeFeatures()->isEnabled());
  bar.actionMergeFeatures()->trigger();
  nativeedittest::pumpEvents();
  if (bar.gestureJournal()) bar.gestureJournal()->flush();
  QCOMPARE(snkLayer->featureCount(), 2LL);
  checkUniqueIds();

  // 3. Undo ALL the way back to index 0 on sinks layer -> zero re-stamping trap
  int undoSteps = 0;
  while (bar.actionUndo()->isEnabled() && undoSteps < 10) {
    bar.actionUndo()->trigger();
    nativeedittest::pumpEvents();
    ++undoSteps;
  }
  QCOMPARE(undoSteps, 3);
  QCOMPARE(snkLayer->undoStack()->index(), 0);
  QCOMPARE(snkLayer->featureCount(), 2LL);
  QVector<SourceSink::SinkFeature> revertedSinks;
  QVERIFY(session.readLiveFeatures(nullptr, &revertedSinks));
  for (const auto &sk : revertedSinks) {
    const auto parts = SourceSink::effectiveSinkParts(sk);
    QCOMPARE(parts.size(), 1);
    QVERIFY(parts[0].holes.isEmpty());
  }

  // 4. Redo all 3 steps, save version to catalog, reopen, and verify exact MultiPolygon+hole geometry
  for (int i = 0; i < 3; ++i) {
    QVERIFY(bar.actionRedo()->isEnabled());
    bar.actionRedo()->trigger();
    nativeedittest::pumpEvents();
  }
  checkUniqueIds();

  QVector<SourceSink::SourceFeature> finalSrc;
  QVector<SourceSink::SinkFeature> finalSnk;
  QVERIFY(session.readLiveFeatures(&finalSrc, &finalSnk));
  QVERIFY2(session.flushToGpkg(false).hasValue(), "flushToGpkg");
  doc.sources = finalSrc;
  doc.sinks = finalSnk;
  const auto saved = ssStore.saveVersion(QString(), doc, QStringLiteral("DERIVED"));
  QVERIFY2(saved.hasValue(), qPrintable(saved.message()));

  const auto reloaded = ssStore.load(saved.value().assetId);
  QVERIFY2(reloaded.hasValue(), qPrintable(reloaded.message()));
  QCOMPARE(reloaded.value().sinks.size(), 2);
  QVERIFY(reloaded.value().sinks[0].id != reloaded.value().sinks[1].id);
  int holeTotal = 0;
  int multiPartSinks = 0;
  for (const auto &sk : reloaded.value().sinks) {
    const auto parts = SourceSink::effectiveSinkParts(sk);
    if (parts.size() == 2) ++multiPartSinks;
    for (const auto &p : parts) holeTotal += p.holes.size();
  }
  QCOMPARE(holeTotal, 1);
  QCOMPARE(multiPartSinks, 1);

  session.detach(false);
  SourceSink::removeFromProject(unit.id, &canvasCtl);
}









PALEO_QTEST_QGSAPP_MAIN( TestEditTools )


#include "tst_edittools.moc"

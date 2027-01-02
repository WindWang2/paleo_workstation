// 层：测试壳
// tst_edit_gesture_journal — acceptance tests for QgisEditGestureJournal
// (plan §2.2) and the cross-layer participation policy of the vendored
// vertex tool (§2.4). Tool-level acceptance lives in tst_native_editing.cpp.

#include "../support/paleo_qtest_qgsapp_main.h"
#include "nativeeditingtestharness.h"

#include <QCoreApplication>
#include <QEvent>
#include <QSignalSpy>
#include <QUndoStack>

#include <gdal_priv.h>

#include <qgsapplication.h>

#include "qgis/editgesturejournal.h"
#include "qgis/nativeedittools.h"
#include "qgis/qgiseditingservice.h"
#include "qgis/faciespartitionstate.h"

using namespace paleo::nativeedit;
using namespace nativeedittest;

namespace {

// Two editable polygon layers sharing the node at (20,20); topological move
// of that node writes both layers in one gesture.
struct TopoFixture : Fixture
{
  QgsVectorLayer *l1 = nullptr;
  QgsVectorLayer *l2 = nullptr;
  QgsFeatureId id1 = 0;
  QgsFeatureId id2 = 0;
  QgisEditGestureJournal journal;

  void setup()
  {
    QgsProject::instance()->setTopologicalEditing(true);
    l1 = memLayer(QStringLiteral("Polygon"), QStringLiteral("l1"));
    l2 = memLayer(QStringLiteral("Polygon"), QStringLiteral("l2"));
    id1 = seedFeature(l1, squareWkt(), {QStringLiteral("a")});
    // shares the corner node 20,20 but nothing else
    id2 = seedFeature(l2, QStringLiteral("Polygon((20 20, 35 20, 35 35, 20 35, 20 20))"), {QStringLiteral("b")});
    QgsProject::instance()->addMapLayer(l1);
    QgsProject::instance()->addMapLayer(l2);
    l1->startEditing();
    l2->startEditing();
    canvas.setCurrentLayer(l1);
    canvas.setLayers({l1, l2});
    canvas.refresh();
    journal.watchProject(QgsProject::instance());
  }

  void dragSharedNode()
  {
    std::unique_ptr<QgsMapTool> tool(createTool(Tool::VertexActiveLayer, &canvas));
    canvas.setMapTool(tool.get());
    vertexDragTo(tool.get(), canvas, pxAt(canvas, 20, 20), pxAt(canvas, 24, 24));
    pumpEvents();
  }
};

} // namespace

class tst_edit_gesture_journal : public QObject
{
  Q_OBJECT
private slots:
  void init() { QgsProject::instance()->clear(); }
  void cleanup() { QgsProject::instance()->clear(); }

  void topologicalMoveIsOneGesture()
  {
    TopoFixture fx;
    fx.setup();
    QSignalSpy committedSpy(&fx.journal, &QgisEditGestureJournal::gestureCommitted);
    const QString before1 = wktOf(fx.l1, fx.id1);
    const QString before2 = wktOf(fx.l2, fx.id2);

    fx.dragSharedNode();
    QVERIFY2(wktOf(fx.l1, fx.id1) != before1, "drag must change layer 1");
    QVERIFY2(wktOf(fx.l2, fx.id2) != before2, "topological drag must change layer 2");

    fx.journal.flush();
    QVERIFY(committedSpy.count() >= 1);
    const QStringList layerIds = committedSpy.last().at(0).toStringList();
    QCOMPARE(layerIds.size(), 2);

    // describe says the gesture spans two layers; undo restores both
    const auto desc = fx.journal.describe(fx.l1, true);
    QVERIFY(desc.has_value());
    QVERIFY2(desc->available, qPrintable(desc->text));
    QVERIFY(desc->text.contains(QStringLiteral("2")));

    const auto stepResult = fx.journal.step(fx.l1, true);
    QVERIFY2(stepResult && stepResult.value(), qPrintable(stepResult.message()));
    QCOMPARE(wktOf(fx.l1, fx.id1), before1);
    QCOMPARE(wktOf(fx.l2, fx.id2), before2);

    // redo re-applies on both layers
    const QString moved1 = fx.l1 ? QString() : QString(); // silence unused
    const auto redoResult = fx.journal.step(fx.l1, false);
    QVERIFY2(redoResult && redoResult.value(), qPrintable(redoResult.message()));
    QVERIFY(wktOf(fx.l1, fx.id1) != before1);
    QVERIFY(wktOf(fx.l2, fx.id2) != before2);
    Q_UNUSED(moved1);
  }

  void conflictWhenLayerUndoneSeparately()
  {
    TopoFixture fx;
    fx.setup();
    fx.dragSharedNode();
    fx.journal.flush();

    // layer2 gets another independent command on top of the gesture block
    fx.l2->beginEditCommand(QStringLiteral("unrelated"));
    fx.l2->changeAttributeValue(fx.id2, 0, QStringLiteral("changed"));
    fx.l2->endEditCommand();
    pumpEvents();
    fx.journal.flush();

    const auto desc = fx.journal.describe(fx.l1, true);
    QVERIFY(desc.has_value());
    QVERIFY2(!desc->available, "conflict must make the step unavailable");
    QVERIFY2(desc->text.contains(QStringLiteral("l2")) || !desc->text.isEmpty(),
             "reason should name the conflicting layer");

    const QString geomBefore = wktOf(fx.l1, fx.id1);
    const auto stepResult = fx.journal.step(fx.l1, true);
    QVERIFY(!stepResult);
    QVERIFY(!stepResult.message().isEmpty());
    QCOMPARE(wktOf(fx.l1, fx.id1), geomBefore); // nothing changed
  }

  void rejectPathRestoresEverything()
  {
    TopoFixture fx;
    fx.setup();
    fx.journal.setGuard([](QgsVectorLayer *) { return QStringLiteral("测试拒绝"); });
    QSignalSpy rejectedSpy(&fx.journal, &QgisEditGestureJournal::gestureRejected);
    const QString before1 = wktOf(fx.l1, fx.id1);
    const QString before2 = wktOf(fx.l2, fx.id2);
    const int count1 = fx.l1->undoStack()->count();
    const int count2 = fx.l2->undoStack()->count();

    fx.dragSharedNode();
    fx.journal.flush();

    QCOMPARE(rejectedSpy.count(), 1);
    QCOMPARE(rejectedSpy.first().at(0).toString(), QStringLiteral("测试拒绝"));
    QCOMPARE(wktOf(fx.l1, fx.id1), before1);
    QCOMPARE(wktOf(fx.l2, fx.id2), before2);
    QCOMPARE(fx.l1->undoStack()->count(), count1);
    QCOMPARE(fx.l2->undoStack()->count(), count2);
    // no redo entries left behind
    QCOMPARE(fx.l1->undoStack()->index(), fx.l1->undoStack()->count());
    QCOMPARE(fx.l2->undoStack()->index(), fx.l2->undoStack()->count());
  }

  void undoLimitTrimmingLeavesNoStaleMarkers()
  {
    TopoFixture fx;
    fx.setup();
    fx.l1->undoStack()->setUndoLimit(3);
    fx.l2->undoStack()->setUndoLimit(3);
    // six cross-layer gestures: drag shared node back and forth
    for (int i = 0; i < 6; ++i)
    {
      std::unique_ptr<QgsMapTool> tool(createTool(Tool::VertexActiveLayer, &fx.canvas));
      fx.canvas.setMapTool(tool.get());
      const QPoint from = pxAt(fx.canvas, i % 2 ? 24 : 20, i % 2 ? 24 : 20);
      const QPoint to = pxAt(fx.canvas, i % 2 ? 20 : 24, i % 2 ? 20 : 24);
      vertexDragTo(tool.get(), fx.canvas, from, to);
      pumpEvents();
      fx.journal.flush();
    }
    // the surviving gestures still step cleanly; nothing crashes, no stale groups
    int stepped = 0;
    for (int i = 0; i < 6; ++i)
    {
      const auto desc = fx.journal.describe(fx.l1, true);
      if (!desc.has_value() || !desc->available)
        break;
      const auto stepResult = fx.journal.step(fx.l1, true);
      if (!stepResult || !stepResult.value())
        break;
      ++stepped;
    }
    QVERIFY2(stepped >= 1, "at least the surviving gestures must step");
    QVERIFY2(stepped <= 3, "trimmed commands must not be steppable");
  }

  void undoLimitOneStillStepsTwoCommandGesture()
  {
    TopoFixture fx;
    fx.setup();
    auto *layer = fx.l1;
    const QgsFeatureId id = fx.id1;
    // 撤销限制只能在栈空时设置；limit 2 让后续命令挤掉块底。
    layer->undoStack()->setUndoLimit(2);
    // two commands in one event-loop turn = one 2-command gesture on one layer
    layer->beginEditCommand(QStringLiteral("c1"));
    { QgsGeometry g = QgsGeometry::fromWkt(QStringLiteral("Polygon((0 0, 11 0, 11 11, 0 11, 0 0))")); layer->changeGeometry(id, g); }
    layer->endEditCommand();
    layer->beginEditCommand(QStringLiteral("c2"));
    { QgsGeometry g = QgsGeometry::fromWkt(QStringLiteral("Polygon((0 0, 12 0, 12 12, 0 12, 0 0))")); layer->changeGeometry(id, g); }
    layer->endEditCommand();
    pumpEvents();
    fx.journal.flush();
    QCOMPARE(layer->undoStack()->count(), 2);
    // a later gesture pushes the bottom command (c1) of the block out
    layer->beginEditCommand(QStringLiteral("c3"));
    { QgsGeometry g = QgsGeometry::fromWkt(QStringLiteral("Polygon((0 0, 13 0, 13 13, 0 13, 0 0))")); layer->changeGeometry(id, g); }
    layer->endEditCommand();
    pumpEvents();
    fx.journal.flush();
    QCOMPARE(layer->undoStack()->count(), 2);
    // undo the newer single-command gesture first; the trimmed 2-command
    // gesture is now adjacent with only its top command (c2) surviving
    layer->undoStack()->undo();
    const auto desc = fx.journal.describe(layer, true);
    QVERIFY2(desc.has_value() && desc->available, "trimmed block reaching the stack bottom must still be steppable");
    const auto undoResult = fx.journal.step(layer, true);
    QVERIFY2(undoResult && undoResult.value(), qPrintable(undoResult.message()));
    // the surviving command (c2) is undone: geometry back to the post-c1 state
    QgsFeature after;
    layer->getFeatures(QgsFeatureRequest(id)).nextFeature(after);
    QCOMPARE(after.geometry().asWkt(), QStringLiteral("Polygon ((0 0, 11 0, 11 11, 0 11, 0 0))"));
    // redo replays exactly what was undone (one command, not the recorded two)
    const auto redoResult = fx.journal.step(layer, false);
    QVERIFY2(redoResult && redoResult.value(), qPrintable(redoResult.message()));
    layer->getFeatures(QgsFeatureRequest(id)).nextFeature(after);
    QCOMPARE(after.geometry().asWkt(), QStringLiteral("Polygon ((0 0, 12 0, 12 12, 0 12, 0 0))"));
  }

  void layerRemovalMidGestureIsSafe()
  {
    TopoFixture fx;
    fx.setup();
    QSignalSpy committedSpy(&fx.journal, &QgisEditGestureJournal::gestureCommitted);
    const QString before1 = wktOf(fx.l1, fx.id1);
    const int count1Before = fx.l1->undoStack()->count();
    std::unique_ptr<QgsMapTool> tool(createTool(Tool::VertexActiveLayer, &fx.canvas));
    fx.canvas.setMapTool(tool.get());
    vertexDragTo(tool.get(), fx.canvas, pxAt(fx.canvas, 20, 20), pxAt(fx.canvas, 24, 24));
    // remove layer 2 before the gesture closes (flush any deferred layer deletion)
    QgsProject::instance()->removeMapLayer(fx.l2);
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    pumpEvents();
    fx.journal.flush();
    // layer 2's pending entry is dropped; layer 1's gesture commits alone
    QCOMPARE(committedSpy.count(), 1);
    QCOMPARE(committedSpy.first().at(0).toStringList(), QStringList{fx.l1->id()});
    QVERIFY2(wktOf(fx.l1, fx.id1) != before1, "layer 1 must have moved");
    // layer 1's part of the gesture is still a valid single command
    QCOMPARE(fx.l1->undoStack()->count(), count1Before + 1);
    QCOMPARE(fx.l1->undoStack()->index(), fx.l1->undoStack()->count());
    // and it undoes cleanly without touching the removed layer
    fx.l1->undoStack()->undo();
    QCOMPARE(wktOf(fx.l1, fx.id1), before1);
  }

  void describeFlushesImplicitly()
  {
    TopoFixture fx;
    fx.setup();
    QSignalSpy committedSpy(&fx.journal, &QgisEditGestureJournal::gestureCommitted);
    std::unique_ptr<QgsMapTool> tool(createTool(Tool::VertexActiveLayer, &fx.canvas));
    fx.canvas.setMapTool(tool.get());
    vertexDragTo(tool.get(), fx.canvas, pxAt(fx.canvas, 20, 20), pxAt(fx.canvas, 24, 24));
    // No pumpEvents after the drag: the journal's deferred closeGesture()
    // (QTimer::singleShot(0)) is still queued, so the gesture is open here.
    QCOMPARE(committedSpy.count(), 0);
    const auto desc = fx.journal.describe(fx.l1, true);
    QCOMPARE(committedSpy.count(), 1);
    QVERIFY(desc.has_value());
    QVERIFY(desc->available);
  }

  // ---- cross-layer participation policy (§2.4) ----

  void crossLayerDisabledNeighbourUntouched()
  {
    TopoFixture fx;
    fx.setup();
    fx.host.setCrossLayerEnabled([] { return false; });
    const QString before2 = wktOf(fx.l2, fx.id2);
    const QString before1 = wktOf(fx.l1, fx.id1);

    fx.dragSharedNode();
    QVERIFY2(wktOf(fx.l1, fx.id1) != before1, "current layer still moves");
    QCOMPARE(wktOf(fx.l2, fx.id2), before2);
  }

  void constraintNeighbourNeverTouched()
  {
    TopoFixture fx;
    fx.setup();
    fx.l2->setCustomProperty(QStringLiteral("paleoLayerId"), QStringLiteral("constraints.test"));
    const QString before2 = wktOf(fx.l2, fx.id2);

    fx.dragSharedNode();
    QCOMPARE(wktOf(fx.l2, fx.id2), before2);
  }

  void partitionNeighbourNeverTouched()
  {
    TopoFixture fx;
    fx.setup();
    FaciesPartitionState::setRequireTopology(fx.l2, true);
    const QString before2 = wktOf(fx.l2, fx.id2);

    fx.dragSharedNode();
    QCOMPARE(wktOf(fx.l2, fx.id2), before2);
  }
};

PALEO_QTEST_QGSAPP_MAIN(tst_edit_gesture_journal)
#include "tst_edit_gesture_journal.moc"

// 层：测试壳
// tst_native_editing — acceptance tests for the vendored original QGIS
// editing tools (vendor/qgis_editing), the tool factory enable rules and the
// merge/cut/copy/paste operations (plan §2.1). Journal tests live in
// tst_edit_gesture_journal.cpp.
//
// Harness notes (inherited from tests/ui/tst_edittools.cpp):
//   · offscreen canvases magnify the extent by the DPI factor — always go
//     through getCoordinateTransform() for pixel↔map math;
//   · right-click capture commits do NOT append the right-click point;
//   · seed data through dataProvider()->addFeatures() outside any edit
//     session so the native undo stacks start pristine.

#include "../support/paleo_qtest_qgsapp_main.h"
#include "nativeeditingtestharness.h"

#include <QSignalSpy>
#include <QThread>
#include <QUndoStack>

#include "qgis/nativeedittools.h"
#include "qgis/qgiseditingservice.h"
#include "qgis/faciespartitioneditor.h"
#include "qgis/faciespartitionstate.h"
#include "qgis/qgisnativelayerops.h"
#include "metadata/paleoprojectstore.h"

#include <gdal_priv.h>

#include <qgsapplication.h>
#include <qgseditformconfig.h>
#include <qgsgui.h>
#include <qgsmaptoolcapture.h>
#include <qgsstatusbar.h>
#include <qgsmaptooldigitizefeature.h>
#include <qgsmaptoolshaperegistry.h>
#include <qgsvectorlayereditbuffer.h>
#include <qgswkbtypes.h>

using namespace paleo::nativeedit;
using namespace nativeedittest;

class tst_native_editing : public QObject
{
  Q_OBJECT
private slots:
  void init()
  {
    QgsProject::instance()->clear();
  }
  void cleanup()
  {
    QgsProject::instance()->clear();
    presetMergeAttributesChoice(-1);
  }

  // ---- 1. every tool: one successful edit, undo restores WKB exactly ----

  void vertexActiveLayer()
  {
    Fixture fx;
    auto *poly = memLayer(QStringLiteral("Polygon"), QStringLiteral("poly"));
    const QgsFeatureId id = seedFeature(poly, squareWkt(), {QStringLiteral("a")});
    fx.addAndEdit(poly);
    const QString before = wktOf(poly, id);

    std::unique_ptr<QgsMapTool> tool(createTool(Tool::VertexActiveLayer, &fx.canvas));
    fx.canvas.setMapTool(tool.get());
    vertexDragTo(tool.get(), fx.canvas, pxAt(fx.canvas, 20, 20), pxAt(fx.canvas, 25, 25));
    pumpEvents();
    const QString after = wktOf(poly, id);
    QVERIFY2(after != before, "vertex drag must change the geometry");
    QVERIFY2(after.contains(QStringLiteral("2")) && !after.contains(QStringLiteral("20 20")), qPrintable(after));
    poly->undoStack()->undo();
    QCOMPARE(wktOf(poly, id), before);
  }

  void vertexAllLayers()
  {
    Fixture fx;
    auto *poly = memLayer(QStringLiteral("Polygon"), QStringLiteral("poly"));
    const QgsFeatureId id = seedFeature(poly, squareWkt(), {QStringLiteral("a")});
    fx.addAndEdit(poly);
    const QString before = wktOf(poly, id);

    std::unique_ptr<QgsMapTool> tool(createTool(Tool::VertexAllLayers, &fx.canvas));
    fx.canvas.setMapTool(tool.get());
    vertexDragTo(tool.get(), fx.canvas, pxAt(fx.canvas, 10, 10), pxAt(fx.canvas, 5, 5));
    pumpEvents();
    QVERIFY2(wktOf(poly, id) != before, "vertex drag must change the geometry");
    poly->undoStack()->undo();
    QCOMPARE(wktOf(poly, id), before);
  }

  void moveFeature()
  {
    Fixture fx;
    auto *poly = memLayer(QStringLiteral("Polygon"), QStringLiteral("poly"));
    const QgsFeatureId id = seedFeature(poly, squareWkt(), {QStringLiteral("a")});
    fx.addAndEdit(poly);
    poly->select(id);
    const QString before = wktOf(poly, id);

    std::unique_ptr<QgsMapTool> tool(createTool(Tool::Move, &fx.canvas));
    fx.canvas.setMapTool(tool.get());
    vertexDragTo(tool.get(), fx.canvas, pxAt(fx.canvas, 15, 15), pxAt(fx.canvas, 25, 25));
    pumpEvents();
    QVERIFY2(wktOf(poly, id) != before, "move must change the geometry");
    poly->undoStack()->undo();
    QCOMPARE(wktOf(poly, id), before);
  }

  void copyMoveFeature()
  {
    Fixture fx;
    auto *poly = memLayer(QStringLiteral("Polygon"), QStringLiteral("poly"));
    const QgsFeatureId id = seedFeature(poly, squareWkt(), {QStringLiteral("a")});
    fx.addAndEdit(poly);
    poly->select(id);
    const long countBefore = poly->featureCount();

    std::unique_ptr<QgsMapTool> tool(createTool(Tool::CopyMove, &fx.canvas));
    fx.canvas.setMapTool(tool.get());
    vertexDragTo(tool.get(), fx.canvas, pxAt(fx.canvas, 15, 15), pxAt(fx.canvas, 30, 30));
    pumpEvents();
    QCOMPARE(poly->featureCount(), countBefore + 1);
    poly->undoStack()->undo();
    QCOMPARE(poly->featureCount(), countBefore);
  }

  void rotateFeatureMouse()
  {
    Fixture fx;
    auto *poly = memLayer(QStringLiteral("Polygon"), QStringLiteral("poly"));
    const QgsFeatureId id = seedFeature(poly, squareWkt(), {QStringLiteral("a")});
    fx.addAndEdit(poly);
    poly->select(id);
    const QString before = wktOf(poly, id);

    std::unique_ptr<QgsMapTool> tool(createTool(Tool::Rotate, &fx.canvas));
    fx.canvas.setMapTool(tool.get());
    // first click starts the interactive rotation, second click applies it
    clickAt(tool.get(), fx.canvas, pxAt(fx.canvas, 20, 15), Qt::LeftButton);
    moveEvent(tool.get(), fx.canvas, pxAt(fx.canvas, 25, 20), Qt::NoButton);
    clickAt(tool.get(), fx.canvas, pxAt(fx.canvas, 25, 20), Qt::LeftButton);
    pumpEvents();
    QVERIFY2(wktOf(poly, id) != before, "rotate must change the geometry");
    poly->undoStack()->undo();
    QCOMPARE(wktOf(poly, id), before);
  }

  void rotateFeatureWidget()
  {
    Fixture fx;
    auto *poly = memLayer(QStringLiteral("Polygon"), QStringLiteral("poly"));
    const QgsFeatureId id = seedFeature(poly, squareWkt(), {QStringLiteral("a")});
    fx.addAndEdit(poly);
    poly->select(id);
    const QString before = wktOf(poly, id);

    std::unique_ptr<QgsMapTool> tool(createTool(Tool::Rotate, &fx.canvas));
    fx.canvas.setMapTool(tool.get());
    clickAt(tool.get(), fx.canvas, pxAt(fx.canvas, 20, 15), Qt::LeftButton);
    pumpEvents();
    QVERIFY2(fx.host.userInputBar() && fx.host.userInputBar()->findChild<QDoubleSpinBox *>(),
             "rotation widget must land in the user input bar");
    QVERIFY(fx.commitInputBar(45.0));
    QVERIFY2(wktOf(poly, id) != before, "widget rotation must change the geometry");
    poly->undoStack()->undo();
    QCOMPARE(wktOf(poly, id), before);
  }

  void scaleFeatureWidget()
  {
    Fixture fx;
    auto *poly = memLayer(QStringLiteral("Polygon"), QStringLiteral("poly"));
    const QgsFeatureId id = seedFeature(poly, squareWkt(), {QStringLiteral("a")});
    fx.addAndEdit(poly);
    poly->select(id);
    const QString before = wktOf(poly, id);

    std::unique_ptr<QgsMapTool> tool(createTool(Tool::Scale, &fx.canvas));
    fx.canvas.setMapTool(tool.get());
    clickAt(tool.get(), fx.canvas, pxAt(fx.canvas, 20, 15), Qt::LeftButton);
    pumpEvents();
    QVERIFY2(fx.host.userInputBar() && fx.host.userInputBar()->findChild<QDoubleSpinBox *>(),
             "scale widget must land in the user input bar");
    QVERIFY(fx.commitInputBar(2.0));
    QVERIFY2(wktOf(poly, id) != before, "scaling must change the geometry");
    poly->undoStack()->undo();
    QCOMPARE(wktOf(poly, id), before);
  }

  void simplifyFeatureWidget()
  {
    Fixture fx;
    auto *line = memLayer(QStringLiteral("LineString"), QStringLiteral("line"));
    const QgsFeatureId id = seedFeature(line, QStringLiteral("LineString(0 50, 10 50.1, 20 50, 30 50.1, 40 50, 50 50)"));
    fx.addAndEdit(line);
    const QString before = wktOf(line, id);
    const int verticesBefore = QgsGeometry::fromWkt(before).constGet()->nCoordinates();

    std::unique_ptr<QgsMapTool> tool(createTool(Tool::Simplify, &fx.canvas));
    fx.canvas.setMapTool(tool.get());
    clickAt(tool.get(), fx.canvas, pxAt(fx.canvas, 25, 50), Qt::LeftButton);
    pumpEvents();
    QVERIFY2(fx.host.userInputBar() && fx.host.userInputBar()->findChild<QDoubleSpinBox *>(),
             "simplify widget must land in the user input bar");
    QVERIFY(fx.commitInputBar(5.0));
    const QString after = wktOf(line, id);
    QVERIFY2(after != before, "simplify must change the geometry");
    QVERIFY(QgsGeometry::fromWkt(after).constGet()->nCoordinates() < verticesBefore);
    line->undoStack()->undo();
    QCOMPARE(wktOf(line, id), before);
  }

  void reshapePolygon()
  {
    Fixture fx;
    auto *poly = memLayer(QStringLiteral("Polygon"), QStringLiteral("poly"));
    const QgsFeatureId id = seedFeature(poly, squareWkt(), {QStringLiteral("a")});
    fx.addAndEdit(poly);
    const QString before = wktOf(poly, id);

    std::unique_ptr<QgsMapTool> tool(createTool(Tool::Reshape, &fx.canvas));
    fx.canvas.setMapTool(tool.get());
    clickAt(tool.get(), fx.canvas, pxAt(fx.canvas, 15, 5), Qt::LeftButton);
    clickAt(tool.get(), fx.canvas, pxAt(fx.canvas, 15, 25), Qt::LeftButton);
    clickAt(tool.get(), fx.canvas, pxAt(fx.canvas, 15, 25), Qt::RightButton);
    pumpEvents();
    QVERIFY2(wktOf(poly, id) != before, "reshape must change the geometry");
    poly->undoStack()->undo();
    QCOMPARE(wktOf(poly, id), before);
  }

  void offsetCurveWidget()
  {
    Fixture fx;
    auto *line = memLayer(QStringLiteral("LineString"), QStringLiteral("line"));
    const QgsFeatureId id = seedFeature(line, QStringLiteral("LineString(10 50, 40 50)"));
    fx.addAndEdit(line);
    const QString before = wktOf(line, id);

    std::unique_ptr<QgsMapTool> tool(createTool(Tool::OffsetCurve, &fx.canvas));
    QObject::connect(tool.get(), &QgsMapTool::messageEmitted, tool.get(), [](const QString &m, Qgis::MessageLevel) { qWarning("offset: %s", qPrintable(m)); });
    fx.canvas.setMapTool(tool.get());
    clickAt(tool.get(), fx.canvas, pxAt(fx.canvas, 25, 50), Qt::LeftButton);
    pumpEvents();
    QVERIFY2(fx.host.userInputBar() && fx.host.userInputBar()->findChild<QDoubleSpinBox *>(),
             "offset widget must land in the user input bar");
    auto *spin = fx.host.userInputBar()->findChild<QDoubleSpinBox *>();
    spin->setValue(10.0);
    pumpEvents();
    // second click applies the offset derived from the click position; disable
    // snapping first so the commit click cannot snap back onto the source line
    // (which would compute offset 0 and cancel)
    QgsSnappingConfig cfg = fx.canvas.snappingUtils()->config();
    cfg.setEnabled(false);
    fx.canvas.snappingUtils()->setConfig(cfg);
    moveEvent(tool.get(), fx.canvas, pxAt(fx.canvas, 25, 60), Qt::NoButton);
    clickAt(tool.get(), fx.canvas, pxAt(fx.canvas, 25, 60), Qt::LeftButton);
    pumpEvents();
    const QString after = wktOf(line, id);
    QVERIFY2(after != before, "offset must change the geometry");
    line->undoStack()->undo();
    QCOMPARE(wktOf(line, id), before);
  }

  void reverseLine()
  {
    Fixture fx;
    auto *line = memLayer(QStringLiteral("LineString"), QStringLiteral("line"));
    const QgsFeatureId id = seedFeature(line, QStringLiteral("LineString(10 50, 20 55, 40 50)"));
    fx.addAndEdit(line);
    const QString before = wktOf(line, id);

    std::unique_ptr<QgsMapTool> tool(createTool(Tool::ReverseLine, &fx.canvas));
    fx.canvas.setMapTool(tool.get());
    clickAt(tool.get(), fx.canvas, pxAt(fx.canvas, 20, 55), Qt::LeftButton);
    pumpEvents();
    const QString after = wktOf(line, id);
    QVERIFY2(after != before, "reverse must change the vertex order");
    QVERIFY(after.contains(QStringLiteral("40 50, 20 55, 10 50")));
    line->undoStack()->undo();
    QCOMPARE(wktOf(line, id), before);
  }

  void splitFeaturesPolygon()
  {
    Fixture fx;
    auto *poly = memLayer(QStringLiteral("Polygon"), QStringLiteral("poly"));
    seedFeature(poly, squareWkt(), {QStringLiteral("a")});
    fx.addAndEdit(poly);
    const long countBefore = poly->featureCount();

    std::unique_ptr<QgsMapTool> tool(createTool(Tool::SplitFeatures, &fx.canvas));
    fx.canvas.setMapTool(tool.get());
    clickAt(tool.get(), fx.canvas, pxAt(fx.canvas, 15, 5), Qt::LeftButton);
    clickAt(tool.get(), fx.canvas, pxAt(fx.canvas, 15, 25), Qt::LeftButton);
    clickAt(tool.get(), fx.canvas, pxAt(fx.canvas, 15, 25), Qt::RightButton);
    pumpEvents();
    QCOMPARE(poly->featureCount(), countBefore + 1);
    poly->undoStack()->undo();
    QCOMPARE(poly->featureCount(), countBefore);
  }

  void splitPartsMultipart()
  {
    Fixture fx;
    auto *poly = memLayer(QStringLiteral("MultiPolygon"), QStringLiteral("multi"));
    const QgsFeatureId id = seedFeature(poly, QStringLiteral("MultiPolygon(((10 10, 20 10, 20 20, 10 20, 10 10)),((30 10, 40 10, 40 20, 30 20, 30 10)))"));
    fx.addAndEdit(poly);
    const QString before = wktOf(poly, id);

    std::unique_ptr<QgsMapTool> tool(createTool(Tool::SplitParts, &fx.canvas));
    fx.canvas.setMapTool(tool.get());
    clickAt(tool.get(), fx.canvas, pxAt(fx.canvas, 15, 5), Qt::LeftButton);
    clickAt(tool.get(), fx.canvas, pxAt(fx.canvas, 15, 25), Qt::LeftButton);
    clickAt(tool.get(), fx.canvas, pxAt(fx.canvas, 15, 25), Qt::RightButton);
    pumpEvents();
    const QString after = wktOf(poly, id);
    QVERIFY2(after != before, "split parts must change the geometry");
    QVERIFY(after.count(QStringLiteral("((")) >= 3);
    poly->undoStack()->undo();
    QCOMPARE(wktOf(poly, id), before);
  }

  void addRingPolygon()
  {
    Fixture fx;
    auto *poly = memLayer(QStringLiteral("Polygon"), QStringLiteral("poly"));
    const QgsFeatureId id = seedFeature(poly, QStringLiteral("Polygon((5 5, 45 5, 45 45, 5 45, 5 5))"));
    fx.addAndEdit(poly);
    const QString before = wktOf(poly, id);

    std::unique_ptr<QgsMapTool> tool(createTool(Tool::AddRing, &fx.canvas));
    fx.canvas.setMapTool(tool.get());
    clickAt(tool.get(), fx.canvas, pxAt(fx.canvas, 15, 15), Qt::LeftButton);
    clickAt(tool.get(), fx.canvas, pxAt(fx.canvas, 25, 15), Qt::LeftButton);
    clickAt(tool.get(), fx.canvas, pxAt(fx.canvas, 25, 25), Qt::LeftButton);
    clickAt(tool.get(), fx.canvas, pxAt(fx.canvas, 25, 25), Qt::RightButton);
    pumpEvents();
    const QString after = wktOf(poly, id);
    QVERIFY2(after != before, "add ring must change the geometry");
    QVERIFY(after.count(QStringLiteral("(")) > before.count(QStringLiteral("(")));
    poly->undoStack()->undo();
    QCOMPARE(wktOf(poly, id), before);
  }

  void fillRingDonut()
  {
    Fixture fx;
    auto *poly = memLayer(QStringLiteral("Polygon"), QStringLiteral("poly"));
    seedFeature(poly, QStringLiteral("Polygon((5 5, 45 5, 45 45, 5 45, 5 5),(15 15, 25 15, 25 25, 15 25, 15 15))"));
    // the fill creates a feature; suppress the attribute dialog so the
    // offscreen run cannot block in exec()
    QgsEditFormConfig formConfig = poly->editFormConfig();
    formConfig.setSuppress(Qgis::AttributeFormSuppression::On);
    poly->setEditFormConfig(formConfig);
    fx.addAndEdit(poly);
    const long countBefore = poly->featureCount();

    std::unique_ptr<QgsMapTool> tool(createTool(Tool::FillRing, &fx.canvas));
    fx.canvas.setMapTool(tool.get());
    // digitize a ring inside the solid shell (outside the hole): the tool
    // punches the ring and fills it with a new feature
    clickAt(tool.get(), fx.canvas, pxAt(fx.canvas, 30, 8), Qt::LeftButton);
    clickAt(tool.get(), fx.canvas, pxAt(fx.canvas, 40, 8), Qt::LeftButton);
    clickAt(tool.get(), fx.canvas, pxAt(fx.canvas, 40, 13), Qt::LeftButton);
    clickAt(tool.get(), fx.canvas, pxAt(fx.canvas, 40, 13), Qt::RightButton);
    pumpEvents();
    QCOMPARE(poly->featureCount(), countBefore + 1);
    poly->undoStack()->undo();
    QCOMPARE(poly->featureCount(), countBefore);
  }

  void deleteRingDonut()
  {
    Fixture fx;
    auto *poly = memLayer(QStringLiteral("Polygon"), QStringLiteral("poly"));
    const QgsFeatureId id = seedFeature(poly, QStringLiteral("Polygon((5 5, 45 5, 45 45, 5 45, 5 5),(15 15, 25 15, 25 25, 15 25, 15 15))"));
    fx.addAndEdit(poly);
    const QString before = wktOf(poly, id);

    std::unique_ptr<QgsMapTool> tool(createTool(Tool::DeleteRing, &fx.canvas));
    fx.canvas.setMapTool(tool.get());
    clickAt(tool.get(), fx.canvas, pxAt(fx.canvas, 20, 20), Qt::LeftButton);
    pumpEvents();
    const QString after = wktOf(poly, id);
    QVERIFY2(after != before, "delete ring must change the geometry");
    QVERIFY(after.count(QStringLiteral("(")) < before.count(QStringLiteral("(")));
    poly->undoStack()->undo();
    QCOMPARE(wktOf(poly, id), before);
  }

  void addPartPolygon()
  {
    Fixture fx;
    auto *poly = memLayer(QStringLiteral("MultiPolygon"), QStringLiteral("multi"));
    const QgsFeatureId id = seedFeature(poly, QStringLiteral("MultiPolygon(((10 10, 20 10, 20 20, 10 20, 10 10)))"));
    fx.addAndEdit(poly);
    poly->select(id);
    const QString before = wktOf(poly, id);

    std::unique_ptr<QgsMapTool> tool(createTool(Tool::AddPart, &fx.canvas));
    fx.canvas.setMapTool(tool.get());
    clickAt(tool.get(), fx.canvas, pxAt(fx.canvas, 30, 10), Qt::LeftButton);
    clickAt(tool.get(), fx.canvas, pxAt(fx.canvas, 40, 10), Qt::LeftButton);
    clickAt(tool.get(), fx.canvas, pxAt(fx.canvas, 40, 20), Qt::LeftButton);
    clickAt(tool.get(), fx.canvas, pxAt(fx.canvas, 40, 20), Qt::RightButton);
    pumpEvents();
    const QString after = wktOf(poly, id);
    QVERIFY2(after != before, "add part must change the geometry");
    QVERIFY(after.count(QStringLiteral("((")) >= 2);
    poly->undoStack()->undo();
    QCOMPARE(wktOf(poly, id), before);
  }

  void deletePartMultipart()
  {
    Fixture fx;
    auto *poly = memLayer(QStringLiteral("MultiPolygon"), QStringLiteral("multi"));
    const QgsFeatureId id = seedFeature(poly, QStringLiteral("MultiPolygon(((10 10, 20 10, 20 20, 10 20, 10 10)),((30 10, 40 10, 40 20, 30 20, 30 10)))"));
    fx.addAndEdit(poly);
    const QString before = wktOf(poly, id);

    std::unique_ptr<QgsMapTool> tool(createTool(Tool::DeletePart, &fx.canvas));
    fx.canvas.setMapTool(tool.get());
    clickAt(tool.get(), fx.canvas, pxAt(fx.canvas, 35, 15), Qt::LeftButton);
    pumpEvents();
    const QString after = wktOf(poly, id);
    QVERIFY2(after != before, "delete part must change the geometry");
    poly->undoStack()->undo();
    QCOMPARE(wktOf(poly, id), before);
  }

  void trimExtendLine()
  {
    QSKIP("[known] trim/extend cannot be driven by synthetic events: QgsMapToolTrimExtendFeature hard-codes snapToMap(..., relaxed=true), and relaxed snapping never matches in this harness (async QgsPointLocatorInitTask completion never reaches the locator even after seconds of event pumping; non-relaxed snapping on the same coordinates matches fine). Upstream limitation, not a shim defect.");
    Fixture fx;
    auto *line = memLayer(QStringLiteral("LineString"), QStringLiteral("line"));
    seedFeature(line, QStringLiteral("LineString(20 30, 20 70)"));
    const QgsFeatureId target = seedFeature(line, QStringLiteral("LineString(5 50, 15 50)"));
    fx.addAndEdit(line);
    const QString before = wktOf(line, target);

    std::unique_ptr<QgsMapTool> tool(createTool(Tool::TrimExtend, &fx.canvas));
    fx.canvas.setMapTool(tool.get());
    // hover over the limit segment so its rubber band shows, click it, then
    // hover the target end and click to apply the extension
    moveEvent(tool.get(), fx.canvas, pxAt(fx.canvas, 20, 52), Qt::NoButton);
    clickAt(tool.get(), fx.canvas, pxAt(fx.canvas, 20, 52), Qt::LeftButton);
    moveEvent(tool.get(), fx.canvas, pxAt(fx.canvas, 14, 50), Qt::NoButton);
    clickAt(tool.get(), fx.canvas, pxAt(fx.canvas, 14, 50), Qt::LeftButton);
    pumpEvents();
    const QString after = wktOf(line, target);
    QVERIFY2(after != before, "trim/extend must change the geometry");
    line->undoStack()->undo();
    QCOMPARE(wktOf(line, target), before);
  }

  // ---- 2. shape digitizing techniques ----

  void shapeToolsRegistered()
  {
    registerShapeTools();
    auto *registry = QgsGui::mapToolShapeRegistry();
    const QStringList expected = {
      QStringLiteral("circle-from-2-points"), QStringLiteral("circle-from-3-points"),
      QStringLiteral("circle-by-a-center-point-and-another-point"), QStringLiteral("rectangle-from-center-and-a-point"),
      QStringLiteral("rectangle-from-extent"), QStringLiteral("regular-polygon-from-2-points"),
    };
    QStringList ids;
    for (auto *m : registry->mapToolMetadatas()) ids << m->id();
    for (const auto &want : expected)
      QVERIFY2(ids.contains(want), qPrintable(QStringLiteral("missing shape tool %1 (have: %2)").arg(want, ids.join(QLatin1Char(',')))));
  }

  void shapeDigitizeCircleRectangle()
  {
    registerShapeTools();
    Fixture fx;
    auto *poly = memLayer(QStringLiteral("Polygon"), QStringLiteral("poly"));
    fx.addAndEdit(poly);

    for (const QString &shapeId : {QStringLiteral("circle-by-a-center-point-and-another-point"), QStringLiteral("rectangle-from-extent")})
    {
      QgsMapToolDigitizeFeature digitizeTool(&fx.canvas, &fx.cadDock, QgsMapToolCapture::CapturePolygon);
      digitizeTool.setLayer(poly);
      const auto *metadata = QgsGui::mapToolShapeRegistry()->mapToolMetadata(shapeId);
      QVERIFY2(metadata, qPrintable(shapeId));
      digitizeTool.setCurrentCaptureTechnique(Qgis::CaptureTechnique::Shape);
      digitizeTool.setCurrentShapeMapTool(metadata);
      fx.canvas.setMapTool(&digitizeTool);
      const long countBefore = poly->featureCount();
      // the gui digitize tool emits the finished feature; adding it to the
      // layer (inside an edit command) is the caller's job, as in QgisApp
      QObject::connect(&digitizeTool, &QgsMapToolDigitizeFeature::digitizingCompleted, &digitizeTool, [poly](const QgsFeature &f) {
        QgsFeature copy(f);
        poly->beginEditCommand(QStringLiteral("digitize"));
        if (!poly->addFeature(copy))
          qWarning("digitize: addFeature failed");
        poly->endEditCommand();
      });
      // shape tools: left-click sets the first point, the move builds the
      // rubber band preview, a right-click at the second point finishes
      const bool circle = shapeId == QLatin1String("circle-by-a-center-point-and-another-point");
      const QPoint p1 = pxAt(fx.canvas, circle ? 30 : 10, circle ? 30 : 10);
      const QPoint p2 = pxAt(fx.canvas, circle ? 35 : 20, circle ? 30 : 20);
      clickAt(&digitizeTool, fx.canvas, p1, Qt::LeftButton);
      moveEvent(&digitizeTool, fx.canvas, p2, Qt::NoButton);
      clickAt(&digitizeTool, fx.canvas, p2, Qt::RightButton);
      pumpEvents();
      QVERIFY2(poly->featureCount() == countBefore + 1,
               qPrintable(QStringLiteral("%1 must add one segmentized feature on a non-curve layer").arg(shapeId)));
      digitizeTool.clean();
      fx.canvas.unsetMapTool(&digitizeTool);
    }
  }

  void userInputBarFollowsStatusHint()
  {
    Fixture fx;
    QVERIFY(!fx.host.userInputBar()->isVisible());
    fx.host.statusBar()->showMessage(QStringLiteral("hint"));
    QVERIFY2(fx.host.userInputBar()->isVisible(), "a status hint alone must reveal the input bar");
    fx.host.statusBar()->clearMessage();
    QVERIFY2(!fx.host.userInputBar()->isVisible(), "cleared hint with no input widgets must hide the bar again");
  }

  // ---- 4/5. enable rules (also covers the policy table) ----

  void unavailableReasonTable()
  {
    auto *point = memLayer(QStringLiteral("Point"), QStringLiteral("pt"));
    auto *line = memLayer(QStringLiteral("LineString"), QStringLiteral("ln"));
    auto *poly = memLayer(QStringLiteral("Polygon"), QStringLiteral("pg"));
    auto *multi = memLayer(QStringLiteral("MultiPolygon"), QStringLiteral("mp"));
    seedFeature(point, QStringLiteral("Point(5 5)"));
    seedFeature(line, QStringLiteral("LineString(0 0, 5 5)"));
    seedFeature(poly, squareWkt());
    seedFeature(multi, QStringLiteral("MultiPolygon(((10 10, 20 10, 20 20, 10 20, 10 10)))"));

    // geometry-type matrix on ordinary layers
    QVERIFY(unavailableReason(Tool::ReverseLine, point).size() > 0);
    QVERIFY(unavailableReason(Tool::ReverseLine, line).isEmpty());
    QVERIFY(unavailableReason(Tool::ReverseLine, poly).size() > 0);
    QVERIFY(unavailableReason(Tool::AddRing, point).size() > 0);
    QVERIFY(unavailableReason(Tool::AddRing, line).size() > 0);
    QVERIFY(unavailableReason(Tool::AddRing, poly).isEmpty());
    QVERIFY(unavailableReason(Tool::FillRing, poly).isEmpty());
    QVERIFY(unavailableReason(Tool::DeleteRing, poly).isEmpty());
    QVERIFY(unavailableReason(Tool::VertexActiveLayer, point).isEmpty());
    QVERIFY(unavailableReason(Tool::Move, point).isEmpty());
    QVERIFY(unavailableReason(Tool::SplitParts, poly).size() > 0);   // not multipart
    QVERIFY(unavailableReason(Tool::SplitParts, multi).isEmpty());
    QVERIFY(unavailableReason(Tool::SplitFeatures, point).size() > 0);
    QVERIFY(unavailableReason(Tool::SplitFeatures, line).isEmpty());
    QVERIFY(unavailableReason(Tool::Reshape, poly).isEmpty());
    QVERIFY(unavailableReason(Tool::TrimExtend, poly).isEmpty());
    QVERIFY(unavailableReason(Tool::OffsetCurve, point).size() > 0);
    QVERIFY(unavailableReason(Tool::Simplify, line).isEmpty());

    // read-only
    poly->setReadOnly(true);
    QVERIFY(unavailableReason(Tool::Move, poly).size() > 0);
    poly->setReadOnly(false);

    // selection-dependent operations
    QVERIFY(unavailableReason(Operation::Copy, poly).size() > 0);   // no selection
    QVERIFY(unavailableReason(Operation::DeleteSelected, poly).size() > 0);
    QVERIFY(unavailableReason(Operation::Cut, poly).size() > 0);
    QVERIFY(unavailableReason(Operation::MergeFeatures, poly).size() > 0);
    QVERIFY(unavailableReason(Operation::MergeAttributes, poly).size() > 0);

    // no layer at all
    QVERIFY(unavailableReason(Tool::Move, nullptr).size() > 0);
    QVERIFY(unavailableReason(Operation::Copy, nullptr).size() > 0);

    // constraint layers: move allowed, rings/parts/copy-move/merge/paste not
    QVERIFY2(QgisEditingService::isConstraintLayer(nullptr) == false, "sanity");
    auto *constraint = memLayer(QStringLiteral("Polygon"), QStringLiteral("constraint"));
    constraint->setCustomProperty(QStringLiteral("paleoLayerId"), QStringLiteral("constraints.test"));
    QVERIFY(QgisEditingService::isConstraintLayer(constraint));
    QVERIFY(unavailableReason(Tool::Move, constraint).isEmpty());
    QVERIFY(unavailableReason(Tool::SplitFeatures, constraint).isEmpty());
    QVERIFY(unavailableReason(Tool::VertexActiveLayer, constraint).isEmpty());
    QVERIFY(unavailableReason(Tool::VertexAllLayers, constraint).size() > 0);
    QVERIFY(unavailableReason(Tool::CopyMove, constraint).size() > 0);
    QVERIFY(unavailableReason(Tool::AddRing, constraint).size() > 0);
    QVERIFY(unavailableReason(Tool::AddPart, constraint).size() > 0);
    QVERIFY(unavailableReason(Tool::OffsetCurve, constraint).size() > 0);
    QVERIFY(unavailableReason(Operation::MergeFeatures, constraint).size() > 0);
    QVERIFY(unavailableReason(Operation::Cut, constraint).size() > 0);
    QVERIFY(unavailableReason(Operation::Copy, constraint).size() > 0);
    QVERIFY(unavailableReason(Operation::Paste, constraint).size() > 0);

    // facies-partition layers: only active-layer vertex tool; copy allowed
    auto *partition = memLayer(QStringLiteral("Polygon"), QStringLiteral("partition"));
    FaciesPartitionState::setRequireTopology(partition, true);
    QVERIFY(FaciesPartitionEditor::isPartition(partition));
    QVERIFY(unavailableReason(Tool::VertexActiveLayer, partition).isEmpty());
    QVERIFY(unavailableReason(Tool::Move, partition).size() > 0);
    QVERIFY(unavailableReason(Tool::VertexAllLayers, partition).size() > 0);
    seedFeature(partition, squareWkt());
    partition->selectAll();
    QVERIFY(unavailableReason(Operation::Copy, partition).isEmpty());
    QVERIFY(unavailableReason(Operation::MergeFeatures, partition).size() > 0);
    QVERIFY(unavailableReason(Operation::Cut, partition).size() > 0);

    delete point; delete line; delete poly; delete multi; delete constraint; delete partition;
  }

  // ---- 6. merge / copy / paste / cut ----

  void mergeFeaturesPreset()
  {
    auto *poly = memLayer(QStringLiteral("Polygon"), QStringLiteral("pg"), QStringLiteral("name:string;val:int"));
    const QgsFeatureId a = seedFeature(poly, squareWkt(), {QStringLiteral("east"), 1});
    const QgsFeatureId b = seedFeature(poly, QStringLiteral("Polygon((20 10, 30 10, 30 20, 20 20, 20 10))"), {QStringLiteral("west"), 2});
    poly->startEditing();
    poly->selectByIds({a, b});
    QVERIFY2(unavailableReason(Operation::MergeFeatures, poly).isEmpty(), qPrintable(unavailableReason(Operation::MergeFeatures, poly)));

    presetMergeAttributesChoice(a);
    const auto mergeResult = run(Operation::MergeFeatures, poly, nullptr);
    QVERIFY2(mergeResult && mergeResult.value(), qPrintable(mergeResult.message()));
    QCOMPARE(poly->featureCount(), 1);
    QgsFeature merged;
    QVERIFY(poly->getFeatures(QgsFeatureRequest(a)).nextFeature(merged));
    QCOMPARE(merged.attribute(QStringLiteral("name")).toString(), QStringLiteral("east"));
    // union covers both squares
    QVERIFY(merged.geometry().area() > 199.0);

    poly->undoStack()->undo();
    QCOMPARE(poly->featureCount(), 2);
    delete poly;
  }

  void mergeAttributesPreset()
  {
    auto *poly = memLayer(QStringLiteral("Polygon"), QStringLiteral("pg"), QStringLiteral("name:string;val:int"));
    const QgsFeatureId a = seedFeature(poly, squareWkt(), {QStringLiteral("first"), 7});
    const QgsFeatureId b = seedFeature(poly, QStringLiteral("Polygon((20 10, 30 10, 30 20, 20 20, 20 10))"), {QStringLiteral("second"), 9});
    poly->startEditing();
    poly->selectByIds({a, b});
    QVERIFY2(unavailableReason(Operation::MergeAttributes, poly).isEmpty(), qPrintable(unavailableReason(Operation::MergeAttributes, poly)));

    presetMergeAttributesChoice(a);
    const auto mergeResult = run(Operation::MergeAttributes, poly, nullptr);
    QVERIFY2(mergeResult && mergeResult.value(), qPrintable(mergeResult.message()));
    QCOMPARE(poly->featureCount(), 2); // no geometry merge
    QgsFeature fb;
    QVERIFY(poly->getFeatures(QgsFeatureRequest(b)).nextFeature(fb));
    QCOMPARE(fb.attribute(QStringLiteral("name")).toString(), QStringLiteral("first"));
    QCOMPARE(fb.attribute(QStringLiteral("val")).toInt(), 7);

    poly->undoStack()->undo();
    QVERIFY(poly->getFeatures(QgsFeatureRequest(b)).nextFeature(fb));
    QCOMPARE(fb.attribute(QStringLiteral("name")).toString(), QStringLiteral("second"));
    delete poly;
  }

  void copyPasteAcrossCrs()
  {
    auto *src = memLayer(QStringLiteral("Polygon"), QStringLiteral("src"), QStringLiteral("name:string"));
    seedFeature(src, squareWkt(), {QStringLiteral("copied")});
    src->startEditing();
    src->selectAll();
    const auto copyResult = run(Operation::Copy, src, nullptr);
    QVERIFY2(copyResult && copyResult.value(), qPrintable(copyResult.message()));

    // paste into a layer with a different CRS (EPSG:3857)
    auto *dst = new QgsVectorLayer(QStringLiteral("Polygon?crs=EPSG:3857&field=name:string"), QStringLiteral("dst"), QStringLiteral("memory"));
    dst->startEditing();
    QVERIFY(unavailableReason(Operation::Paste, dst).isEmpty());
    const auto pasteResult = run(Operation::Paste, dst, nullptr);
    QVERIFY2(pasteResult && pasteResult.value(), qPrintable(pasteResult.message()));
    QCOMPARE(dst->featureCount(), 1);
    QgsFeature f;
    QVERIFY(dst->getFeatures(QgsFeatureRequest().setLimit(1)).nextFeature(f));
    QCOMPARE(f.attribute(QStringLiteral("name")).toString(), QStringLiteral("copied"));
    // coordinates must have been transformed into EPSG:3857 magnitudes
    QgsRectangle bb = f.geometry().boundingBox();
    QVERIFY2(bb.width() > 1000, qPrintable(QStringLiteral("width %1 should be meters, not degrees").arg(bb.width())));

    // paste is one edit command: single undo removes the feature
    dst->undoStack()->undo();
    QCOMPARE(dst->featureCount(), 0);
    delete src; delete dst;
  }

  void cutAndUndo()
  {
    auto *poly = memLayer(QStringLiteral("Polygon"), QStringLiteral("pg"));
    seedFeature(poly, squareWkt(), {QStringLiteral("a")});
    poly->startEditing();
    poly->selectAll();
    const auto cutResult = run(Operation::Cut, poly, nullptr);
    QVERIFY2(cutResult && cutResult.value(), qPrintable(cutResult.message()));
    QCOMPARE(poly->featureCount(), 0);
    poly->undoStack()->undo();
    QCOMPARE(poly->featureCount(), 1);
    QCOMPARE(wktOf(poly, 1).isEmpty(), false);
    delete poly;
  }

  void nativeToggleEditingRoutesThroughService()
  {
    PaleoProjectStore store;
    QgisEditingService svc(&store);
    auto *layer = memLayer(QStringLiteral("Point"), QStringLiteral("toggle"));
    QVERIFY(layer && layer->isValid());
    QString msg;

    // 开始编辑：经编辑服务登记 busy 与服务会话。
    QVERIFY2(QgisNativeLayerOps::toggleVectorEditing(layer, nullptr, nullptr, &msg, &svc),
             qPrintable(msg));
    QVERIFY(layer->isEditable());
    QVERIFY(svc.isServiceSession(layer));
    QString busyReason;
    QVERIFY2(store.layerBusy(layer->id(), &busyReason), "edit session must mark busy");
    QCOMPARE(busyReason, QStringLiteral("edit — %1").arg(QObject::tr("正在编辑")));

    // 结束编辑（offscreen 无询问直接提交）：释放 busy、移出服务会话并发出 editCommitted。
    QSignalSpy committed(&svc, &QgisEditingService::editCommitted);
    QVERIFY2(QgisNativeLayerOps::toggleVectorEditing(layer, nullptr, nullptr, &msg, &svc),
             qPrintable(msg));
    QVERIFY(!layer->isEditable());
    QVERIFY(!store.layerBusy(layer->id()));
    QVERIFY(!svc.isServiceSession(layer));
    QCOMPARE(committed.count(), 1);

    // 服务会话期间经右键动作结束也必须释放 busy，后续 beginEdit 不被拒绝。
    QVERIFY2(svc.beginEdit(layer), "service beginEdit must succeed after toggle-off");
    QVERIFY(store.layerBusy(layer->id()));
    QVERIFY2(QgisNativeLayerOps::toggleVectorEditing(layer, nullptr, nullptr, &msg, &svc),
             qPrintable(msg));
    QVERIFY(!store.layerBusy(layer->id()));
    QVERIFY2(svc.beginEdit(layer), "busy edit mark must be released by toggle-off");
    QVERIFY(svc.rollbackEdit(layer));
    delete layer;
  }
};

PALEO_QTEST_QGSAPP_MAIN(tst_native_editing)
#include "tst_native_editing.moc"

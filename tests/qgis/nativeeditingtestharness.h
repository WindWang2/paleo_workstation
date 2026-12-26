// 层：测试壳
// Shared harness for the native-editing acceptance tests
// (tst_native_editing.cpp, tst_edit_gesture_journal.cpp).
#pragma once

#include <QtTest>
#include <QDoubleSpinBox>
#include <QKeyEvent>

#include "qgis/nativeeditinghost.h"

#include <qgsadvanceddigitizingdockwidget.h>
#include <qgscoordinatetransform.h>
#include <qgsfeature.h>
#include <qgsgeometry.h>
#include <qgsmapcanvas.h>
#include <qgsmaptool.h>
#include <qgsmapmouseevent.h>
#include <qgsproject.h>
#include <qgsrectangle.h>
#include <qgssnappingconfig.h>
#include <qgssnappingutils.h>
#include <qgsvectorlayer.h>

namespace nativeedittest {

inline void configureCanvas(QgsMapCanvas &canvas)
{
  canvas.setDestinationCrs(QgsCoordinateReferenceSystem(QStringLiteral("EPSG:4326")));
  canvas.resize(200, 200);
  canvas.setExtent(QgsRectangle(0, 0, 100, 100));
  canvas.refresh();
}

inline void enableSnapping(QgsMapCanvas &canvas)
{
  QgsSnappingConfig cfg = QgsProject::instance()->snappingConfig();
  cfg.setEnabled(true);
  cfg.setMode(Qgis::SnappingMode::AllLayers);
  cfg.setTypeFlag(Qgis::SnappingType::Vertex | Qgis::SnappingType::Segment);
  cfg.setTolerance(15);
  cfg.setUnits(Qgis::MapToolUnit::Pixels);
  QgsProject::instance()->setSnappingConfig(cfg);
  canvas.snappingUtils()->setIndexingStrategy(QgsSnappingUtils::IndexAlwaysFull);
  canvas.snappingUtils()->setConfig(cfg);
}

inline QPoint pxAt(QgsMapCanvas &canvas, double mx, double my)
{
  const QgsPointXY p = canvas.getCoordinateTransform()->transform(QgsPointXY(mx, my));
  return QPoint(static_cast<int>(std::lround(p.x())), static_cast<int>(std::lround(p.y())));
}

inline QgsPointXY mapPt(QgsMapCanvas &canvas, int x, int y)
{
  return canvas.getCoordinateTransform()->toMapCoordinates(x, y);
}

inline void pressEvent(QgsMapTool *tool, QgsMapCanvas &canvas, const QPoint &px, Qt::MouseButton button,
                       Qt::KeyboardModifiers mods = Qt::NoModifier)
{
  QgsMapMouseEvent press(&canvas, QEvent::MouseButtonPress, px, button, button, mods);
  tool->canvasPressEvent(&press);
}

inline void releaseEvent(QgsMapTool *tool, QgsMapCanvas &canvas, const QPoint &px, Qt::MouseButton button,
                         Qt::KeyboardModifiers mods = Qt::NoModifier)
{
  QgsMapMouseEvent release(&canvas, QEvent::MouseButtonRelease, px, button, Qt::NoButton, mods);
  tool->canvasReleaseEvent(&release);
}

inline void moveEvent(QgsMapTool *tool, QgsMapCanvas &canvas, const QPoint &px, Qt::MouseButtons buttons = Qt::LeftButton)
{
  QgsMapMouseEvent move(&canvas, QEvent::MouseMove, px, Qt::NoButton, buttons, Qt::NoModifier);
  tool->canvasMoveEvent(&move);
}

inline void clickAt(QgsMapTool *tool, QgsMapCanvas &canvas, const QPoint &px, Qt::MouseButton button,
                    Qt::KeyboardModifiers mods = Qt::NoModifier)
{
  pressEvent(tool, canvas, px, button, mods);
  releaseEvent(tool, canvas, px, button, mods);
}

inline void dragTo(QgsMapTool *tool, QgsMapCanvas &canvas, const QPoint &from, const QPoint &to)
{
  pressEvent(tool, canvas, from, Qt::LeftButton);
  moveEvent(tool, canvas, to);
  releaseEvent(tool, canvas, to, Qt::LeftButton);
}

// QgsVertexTool interaction model: the first click-release near a vertex
// STARTS the drag, the mouse then moves without buttons, the second
// click-release commits moveVertex.
inline void vertexDragTo(QgsMapTool *tool, QgsMapCanvas &canvas, const QPoint &from, const QPoint &to)
{
  clickAt(tool, canvas, from, Qt::LeftButton);
  moveEvent(tool, canvas, to, Qt::NoButton);
  moveEvent(tool, canvas, to + QPoint(1, 1), Qt::NoButton);
  moveEvent(tool, canvas, to, Qt::NoButton);
  clickAt(tool, canvas, to, Qt::LeftButton);
}

inline void pumpEvents()
{
  QCoreApplication::processEvents();
  QCoreApplication::sendPostedEvents();
  QCoreApplication::processEvents();
}

inline QgsVectorLayer *memLayer(const QString &wkb, const QString &name, const QString &fields = QStringLiteral("name:string"))
{
  // memory provider URIs repeat the field= parameter; accept ';' separated specs
  QString uri = QStringLiteral("%1?crs=EPSG:4326").arg(wkb);
  const auto specs = fields.split(QLatin1Char(';'), Qt::SkipEmptyParts);
  for (const auto &spec : specs)
    uri += QStringLiteral("&field=") + spec;
  return new QgsVectorLayer(uri, name, QStringLiteral("memory"));
}

inline QgsFeatureId seedFeature(QgsVectorLayer *layer, const QString &wkt, const QVariantList &attrs = {})
{
  QgsFeature f(layer->fields());
  f.setGeometry(QgsGeometry::fromWkt(wkt));
  if (!attrs.isEmpty()) f.setAttributes(attrs);
  QgsFeatureList fl{f};
  layer->dataProvider()->addFeatures(fl);
  layer->updateExtents();
  return fl.first().id();
}

inline QString wktOf(QgsVectorLayer *layer, QgsFeatureId id)
{
  QgsFeature f;
  if (!layer->getFeatures(QgsFeatureRequest(id)).nextFeature(f)) return QString();
  return f.geometry().asWkt();
}

// Square 10,10 - 20,20.
inline QString squareWkt() { return QStringLiteral("Polygon((10 10, 20 10, 20 20, 10 20, 10 10))"); }

struct Fixture
{
  QgsMapCanvas canvas;
  QgsAdvancedDigitizingDockWidget cadDock;
  QgisNativeEditingHost host;
  Fixture() : cadDock(&canvas), host(&canvas, &cadDock, nullptr)
  {
    configureCanvas(canvas);
    enableSnapping(canvas);
  }
  void addAndEdit(QgsVectorLayer *layer)
  {
    QgsProject::instance()->addMapLayer(layer);
    layer->startEditing();
    canvas.setCurrentLayer(layer);
    if (!canvas.layers().contains(layer)) canvas.setLayers({layer});
    canvas.refresh();
    // let async point-locator indexing finish before gestures
    for (int i = 0; i < 10; ++i) { QCoreApplication::processEvents(); QTest::qWait(20); }
  }
  // Find the spinbox in the user input bar, set it and press Return.
  bool commitInputBar(double value)
  {
    QWidget *bar = host.userInputBar();
    if (!bar) return false;
    auto *spin = bar->findChild<QDoubleSpinBox *>();
    if (!spin) return false;
    spin->setValue(value);
    QKeyEvent enter(QEvent::KeyPress, Qt::Key_Return, Qt::NoModifier);
    QCoreApplication::sendEvent(spin, &enter);
    QKeyEvent enterR(QEvent::KeyRelease, Qt::Key_Return, Qt::NoModifier);
    QCoreApplication::sendEvent(spin, &enterR);
    pumpEvents();
    return true;
  }
};

} // namespace nativeedittest

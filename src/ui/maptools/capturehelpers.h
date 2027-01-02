// 层：视图
#pragma once

#include <qgsabstractgeometry.h>
#include <qgsadvanceddigitizingdockwidget.h>
#include <qgscoordinatetransform.h>
#include <qgsexception.h>
#include <qgsgeometrytransformer.h>
#include <qgsmapcanvas.h>
#include <qgsproject.h>
#include <qgsvectorlayer.h>

namespace CaptureHelpers
{
// QgsAbstractGeometry::transform(ct) 返回 void，逐点失败会被吞；用 transformer
// 过载拿到 bool 结果，失败时让调用方放弃本次捕获而不是把源 CRS 当画布 CRS。
class CanvasGeometryTransformer final : public QgsAbstractGeometryTransformer
{
public:
  explicit CanvasGeometryTransformer(const QgsCoordinateTransform &xform)
      : mXform(xform)
  {
  }
  bool transformPoint(double &x, double &y, double &z, double &m) override
  {
    Q_UNUSED(z); // 与 transform(ct) 缺省 transformZ=false 同口径：z/m 保持不变
    Q_UNUSED(m);
    double dummyZ = 0.0;
    try
    {
      mXform.transformInPlace(x, y, dummyZ);
    }
    catch (QgsCsException &)
    {
      return false;
    }
    return true;
  }

private:
  const QgsCoordinateTransform &mXform;
};

// QgsMapToolAdvancedDigitizing requires a dock; fallback ownership is canvas-local.
inline QgsAdvancedDigitizingDockWidget *resolveCadDock(
    QgsMapCanvas *canvas, QgsAdvancedDigitizingDockWidget *given)
{
  return given ? given : new QgsAdvancedDigitizingDockWidget(canvas, canvas);
}

// Captured geometries use the active vector layer's CRS. Tools emit canvas CRS.
// The caller owns the geometry and keeps its own translated failure message.
inline bool transformToCanvas(QgsAbstractGeometry &geometry,
                              const QgsVectorLayer *layer, const QgsMapCanvas *canvas)
{
  if (!layer)
    return true;
  const QgsCoordinateReferenceSystem layerCrs = layer->crs();
  const QgsCoordinateReferenceSystem canvasCrs = canvas->mapSettings().destinationCrs();
  if (!layerCrs.isValid() || !canvasCrs.isValid() || layerCrs == canvasCrs)
    return true;
  try
  {
    const QgsCoordinateTransformContext context = layer->project()
        ? layer->project()->transformContext() : QgsProject::instance()->transformContext();
    const QgsCoordinateTransform xform(layerCrs, canvasCrs, context);
    if (!xform.isValid())
      return false;
    CanvasGeometryTransformer transformer(xform);
    return geometry.transform(&transformer);
  }
  catch (QgsCsException &)
  {
    return false;
  }
}
} // namespace CaptureHelpers

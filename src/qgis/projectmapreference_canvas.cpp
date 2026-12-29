// 层：QGIS 封装
#include "projectmapreference_canvas.h"

#include <qgsmapcanvas.h>
#include <qgsmaplayer.h>
#include <qgscoordinatetransform.h>
#include <qgsexception.h>

#include <cmath>

namespace paleo::mapreference
{
bool transformPoint(QgsMapCanvas *canvas, const QgsPointXY &point,
                    const QgsCoordinateReferenceSystem &source,
                    const QgsCoordinateReferenceSystem &destination, QgsPointXY *result)
{
  if (!canvas || !source.isValid() || !destination.isValid() || !result) return false;
  try {
    QgsCoordinateTransform transform(source, destination, canvas->mapSettings().transformContext());
    if (!transform.isValid()) return false;
    *result = transform.transform(point);
    return std::isfinite(result->x()) && std::isfinite(result->y());
  } catch (const QgsCsException &) { return false; }
}

QgsRectangle mapExtent(QgsMapCanvas *canvas, const QgsRectangle &extent,
                       const QgsCoordinateReferenceSystem &source)
{
  if (!canvas || !source.isValid() || extent.isNull()) return {};
  try {
    QgsCoordinateTransform transform(source, canvas->mapSettings().destinationCrs(),
                                     canvas->mapSettings().transformContext());
    if (!transform.isValid()) return {};
    return transform.transformBoundingBox(extent);
  } catch (const QgsCsException &) { return {}; }
}

QString attribution(QgsMapCanvas *canvas)
{
  QStringList sources;
  if (canvas) for (auto *layer : canvas->layers()) {
    const auto source = layer->customProperty(QStringLiteral("paleoBasemapAttribution")).toString();
    if (!source.isEmpty() && !sources.contains(source)) sources << source;
  }
  return sources.join(QStringLiteral(" · "));
}
} // namespace paleo::mapreference

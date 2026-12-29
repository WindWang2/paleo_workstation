// 层：QGIS 封装
#pragma once

#include "domain/paleoexport.h"

#include <QPointF>
#include <QString>
#include <QVector>

#include <memory>

class QObject;

namespace paleo::maplink
{

// Headless navigation interface implemented by QgisCanvasController (paleo_data_gis_gui)
// so src/linkage (paleo_domain_services) stays free of GUI GIS dependencies.
class PALEO_DATA_GIS_EXPORT MapNavigator
{
public:
  virtual ~MapNavigator() = default;
  virtual void zoomToPoint(double x, double y) = 0;
  virtual void zoomToLayer(const QString &layerId) = 0;
};

// Headless cursor-marker / CRS transform backend implemented in paleo_data_gis_gui.
class PALEO_DATA_GIS_EXPORT CanvasCursorBackend
{
public:
  virtual ~CanvasCursorBackend() = default;
  virtual bool hasCanvas() const = 0;
  virtual void hide() = 0;
  virtual void showAt(double mapX, double mapY, const QString &sourceCrs) = 0;
  virtual void centerAt(double mapX, double mapY, const QString &sourceCrs) = 0;
  virtual bool transformCanvasPointsToSource(const QVector<QPointF> &canvasPoints,
                                             const QString &sourceCrs,
                                             QVector<QPointF> *outLocal) const = 0;
};

using CanvasCursorFactory = std::unique_ptr<CanvasCursorBackend> (*)(QObject *canvas);

PALEO_DATA_GIS_EXPORT void installCanvasCursorFactory(CanvasCursorFactory factory);
PALEO_DATA_GIS_EXPORT std::unique_ptr<CanvasCursorBackend> createCanvasCursorBackend(QObject *canvas);

} // namespace paleo::maplink

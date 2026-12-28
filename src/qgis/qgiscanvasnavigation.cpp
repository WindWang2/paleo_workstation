// 层：QGIS 封装
#include "qgiscanvasnavigation.h"

#include "identifytool.h"
#include "qgiscanvascontroller.h"

#include <qgsmapcanvas.h>
#include <qgsmaplayer.h>
#include <qgsmaptool.h>
#include <qgsmaptoolpan.h>
#include <qgsmaptoolzoom.h>
#include <qgsvectorlayer.h>

#include <QAction>
#include <QVariant>

namespace paleo::qgis::canvasnav
{

namespace
{
const char *const kToolProperty = "_paleoCanvasNavTool";
} // namespace

void attachTool(QgisCanvasController *controller, QAction *action, Tool tool,
                IdentifyPresenter *presenter)
{
  if (!controller || !action)
    return;
  QgsMapCanvas *canvas = controller->canvas();
  QgsMapTool *mapTool = nullptr;
  switch (tool)
  {
    case Tool::Pan:
      mapTool = new QgsMapToolPan(canvas);
      break;
    case Tool::ZoomIn:
      mapTool = new QgsMapToolZoom(canvas, false);
      break;
    case Tool::ZoomOut:
      mapTool = new QgsMapToolZoom(canvas, true);
      break;
    case Tool::Identify:
      mapTool = createIdentifyTool(canvas, presenter);
      break;
  }
  if (!mapTool)
    return;
  mapTool->setAction(action);
  action->setProperty(kToolProperty, QVariant::fromValue(static_cast<QObject *>(mapTool)));
}

void activateAttachedTool(QgisCanvasController *controller, QAction *action)
{
  if (!controller || !action)
    return;
  auto *mapTool = qobject_cast<QgsMapTool *>(
      action->property(kToolProperty).value<QObject *>());
  if (!mapTool)
    return;
  controller->setMapTool(mapTool);
  controller->canvas()->setFocus(Qt::OtherFocusReason);
}

bool currentVectorLayerId(QgisCanvasController *controller, QString *layerId)
{
  if (!controller || !layerId)
    return false;
  auto *layer = qobject_cast<QgsVectorLayer *>(controller->canvas()->currentLayer());
  if (!layer)
    return false;
  const QString id = layer->customProperty(QStringLiteral("paleoLayerId")).toString();
  *layerId = id.isEmpty() ? layer->id() : id;
  return true;
}

} // namespace paleo::qgis::canvasnav

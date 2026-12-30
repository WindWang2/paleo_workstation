// 层：QGIS 封装
#include "qgisuiutils.h"

#include "coordinateformat.h"
#include "projectmapreference.h"
#include "projectmapreference_canvas.h"
#include "qgiscanvascontroller.h"
#include "qgislayerservice.h"
#include "qgisprojectservice.h"
#include "wellsectionmapband.h"

#include <qgscoordinatereferencesystem.h>
#include <qgsfeatureid.h>
#include <qgis.h>
#include <qgsmapcanvas.h>
#include <qgsmaplayer.h>
#include <qgsmessagelog.h>
#include <qgspointxy.h>
#include <qgsproject.h>
#include <qgsvectorlayer.h>

namespace paleo::qgis
{

void logMessage(const QString &message, const QString &tag, LogLevel level)
{
  Qgis::MessageLevel qgsLevel = Qgis::MessageLevel::Info;
  switch (level)
  {
    case LogLevel::Info: qgsLevel = Qgis::MessageLevel::Info; break;
    case LogLevel::Warning: qgsLevel = Qgis::MessageLevel::Warning; break;
    case LogLevel::Critical: qgsLevel = Qgis::MessageLevel::Critical; break;
  }
  QgsMessageLog::logMessage(message, tag, qgsLevel);
}

QString qgisVersion()
{
  return Qgis::version();
}

QString currentProjectCrsWkt()
{
  if (QgsProject *proj = QgsProject::instance(); proj && proj->crs().isValid())
    return proj->crs().toWkt();
  return QString();
}

void setBandWellLayerByPaleoId(WellSectionMapBand *band, const QString &paleoId,
                               const QString &idField)
{
  if (!band)
    return;
  QgsVectorLayer *found = nullptr;
  const auto layers = QgsProject::instance()->mapLayers();
  for (auto it = layers.cbegin(); it != layers.cend(); ++it)
  {
    if (auto *layer = qobject_cast<QgsVectorLayer *>(it.value()))
    {
      if (layer->customProperty(QStringLiteral("paleoLayerId")).toString() == paleoId)
      {
        found = layer;
        break;
      }
    }
  }
  band->setWellLayer(found, idField);
}

QObject *layerObject(QgisLayerService *layers, const QString &id)
{
  return layers ? layers->layer(id) : nullptr;
}

QObject *instantiateLayerObject(QgisLayerService *layers, const QString &id)
{
  return layers ? layers->instantiate(id) : nullptr;
}

void selectVectorFeatures(QObject *layer, const QList<qint64> &ids)
{
  if (auto *vector = qobject_cast<QgsVectorLayer *>(layer))
    vector->selectByIds(QgsFeatureIds(ids.cbegin(), ids.cend()));
}

QList<qint64> selectedVectorFeatureIds(QObject *layer)
{
  if (auto *vector = qobject_cast<QgsVectorLayer *>(layer))
    return vector->selectedFeatureIds().values();
  return {};
}

bool isVectorLayerEditable(QObject *layer)
{
  auto *vector = qobject_cast<QgsVectorLayer *>(layer);
  return vector && vector->isEditable();
}

QString canvasCurrentLayerPaleoId(QgisCanvasController *canvasCtl)
{
  QgsMapCanvas *canvas = canvasCtl ? canvasCtl->canvas() : nullptr;
  QgsMapLayer *layer = canvas ? canvas->currentLayer() : nullptr;
  return layer ? layer->customProperty(QStringLiteral("paleoLayerId")).toString() : QString();
}

void refreshCanvas(QgisCanvasController *canvasCtl)
{
  if (QgsMapCanvas *canvas = canvasCtl ? canvasCtl->canvas() : nullptr)
    canvas->refresh();
}

bool isCanvasFrozen(QgisCanvasController *canvasCtl)
{
  QgsMapCanvas *canvas = canvasCtl ? canvasCtl->canvas() : nullptr;
  return canvas && canvas->isFrozen();
}

void setCanvasFrozen(QgisCanvasController *canvasCtl, bool frozen)
{
  if (QgsMapCanvas *canvas = canvasCtl ? canvasCtl->canvas() : nullptr)
    canvas->freeze(frozen);
}

bool canvasContainsLayer(QgisCanvasController *canvasCtl, QgisLayerService *layers,
                         const QString &id)
{
  QgsMapCanvas *canvas = canvasCtl ? canvasCtl->canvas() : nullptr;
  QgsMapLayer *layer = layers ? layers->layer(id) : nullptr;
  return canvas && layer && canvas->layers().contains(layer);
}

void connectCanvasStatus(QgisCanvasController *canvasCtl, QgisProjectService *projectSvc,
                         QObject *owner, const QString &engineeringCrsText,
                         CanvasStatusHandlers handlers)
{
  if (!canvasCtl || !owner)
    return;
  QgsMapCanvas *cv = canvasCtl->canvas();
  if (!cv)
    return;
  if (handlers.coords)
  {
    QObject::connect(cv, &QgsMapCanvas::xyCoordinates, owner,
                     [cv, projectSvc, cb = std::move(handlers.coords)](const QgsPointXY &p) {
                       cb(paleo::coordinates::mapReadout(
                              p, cv->mapSettings().destinationCrs(),
                              cv->mapSettings().transformContext(),
                              projectSvc ? projectSvc->project() : nullptr),
                          p.x(), p.y());
                     });
  }
  if (handlers.scale)
  {
    const auto updateScale = [cv, cb = std::move(handlers.scale)] { cb(cv->scale()); };
    QObject::connect(cv, &QgsMapCanvas::scaleChanged, owner,
                     [updateScale](double) { updateScale(); });
    QObject::connect(cv, &QgsMapCanvas::extentsChanged, owner, updateScale);
    updateScale();
  }
  if (handlers.crs)
  {
    const auto updateCrs = [cv, projectSvc, engineeringCrsText, cb = std::move(handlers.crs)] {
      const auto crs = cv->mapSettings().destinationCrs();
      const QString canvasAuth = crs.authid().isEmpty() ? crs.description() : crs.authid();
      QString text = crs.type() == Qgis::CrsType::Engineering
                         ? engineeringCrsText
                         : QObject::tr("工程基准: %1").arg(canvasAuth);
      if (projectSvc && projectSvc->project() && crs.authid() == QLatin1String("EPSG:3857")) {
        const auto surveyCrs = paleo::mapreference::confirmedSurveyCrs(projectSvc->project());
        if (surveyCrs.isValid() && !surveyCrs.authid().isEmpty() &&
            surveyCrs.authid() != QLatin1String("EPSG:3857")) {
          text = QObject::tr("工程基准: %1 · 显示投影: %2").arg(surveyCrs.authid(), canvasAuth);
        }
      }
      cb(text, crs.description());
    };
    updateCrs();
    QObject::connect(cv, &QgsMapCanvas::destinationCrsChanged, owner, updateCrs);
  }
  if (handlers.sources)
  {
    const auto updateSources = [cv, cb = std::move(handlers.sources)] {
      cb(paleo::mapreference::attribution(cv));
    };
    QObject::connect(cv, &QgsMapCanvas::layersChanged, owner, updateSources);
    updateSources();
  }
}

} // namespace paleo::qgis

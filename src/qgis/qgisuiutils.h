// 层：QGIS 封装
#pragma once

#include <QList>
#include <QString>
#include <functional>

class QObject;
class QgisCanvasController;
class QgisLayerService;
class QgisProjectService;
class WellSectionMapBand;

namespace paleo::qgis
{

enum class LogLevel
{
  Info,
  Warning,
  Critical,
};

void logMessage(const QString &message, const QString &tag = QStringLiteral("Paleo"),
                LogLevel level = LogLevel::Info);

QString qgisVersion();

QString currentProjectCrsWkt();

void setBandWellLayerByPaleoId(WellSectionMapBand *band, const QString &paleoId,
                               const QString &idField);

QObject *layerObject(QgisLayerService *layers, const QString &id);
QObject *instantiateLayerObject(QgisLayerService *layers, const QString &id);
void selectVectorFeatures(QObject *layer, const QList<qint64> &ids);
QList<qint64> selectedVectorFeatureIds(QObject *layer);
bool isVectorLayerEditable(QObject *layer);
QString canvasCurrentLayerPaleoId(QgisCanvasController *canvasCtl);
void refreshCanvas(QgisCanvasController *canvasCtl);
bool isCanvasFrozen(QgisCanvasController *canvasCtl);
void setCanvasFrozen(QgisCanvasController *canvasCtl, bool frozen);
bool canvasContainsLayer(QgisCanvasController *canvasCtl, QgisLayerService *layers,
                         const QString &id);

struct CanvasStatusHandlers
{
  std::function<void(const QString &text, double mapX, double mapY)> coords;
  std::function<void(double scale)> scale;
  std::function<void(const QString &label, const QString &tooltip)> crs;
  std::function<void(const QString &attribution)> sources;
};
void connectCanvasStatus(QgisCanvasController *canvasCtl, QgisProjectService *projectSvc,
                         QObject *owner, const QString &engineeringCrsText,
                         CanvasStatusHandlers handlers);

} // namespace paleo::qgis

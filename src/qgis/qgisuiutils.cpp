// 层：QGIS 封装
#include "qgisuiutils.h"

#include "wellsectionmapband.h"

#include <qgscoordinatereferencesystem.h>
#include <qgis.h>
#include <qgsmaplayer.h>
#include <qgsmessagelog.h>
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

} // namespace paleo::qgis

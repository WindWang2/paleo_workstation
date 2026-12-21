// 层：QGIS 封装
#pragma once

#include <QString>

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

} // namespace paleo::qgis

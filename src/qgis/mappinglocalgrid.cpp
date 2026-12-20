// 层：QGIS 封装
#include "mappinglocalgrid.h"

#include "catalog/datacatalog.h"

#include <qgis.h>
#include <qgscoordinatereferencesystem.h>

namespace paleo::qgis {

bool isProjectLocalGridCrs(const QgsCoordinateReferenceSystem &c) {
  const auto local = QgsCoordinateReferenceSystem::fromWkt(DataCatalog::localGridCrsWkt());
  return c == local || (c.isValid() && local.isValid() && c.toWkt() == local.toWkt());
}

bool isLocalGridCrs(const QgsCoordinateReferenceSystem &c) {
  return c.isValid() && !c.isGeographic() &&
         c.mapUnits() == Qgis::DistanceUnit::Meters &&
         c.type() == Qgis::CrsType::Engineering;
}

bool acceptsLocalGrid(const QgsCoordinateReferenceSystem &c) {
  return isProjectLocalGridCrs(c) || isLocalGridCrs(c);
}

bool isProjectLocalGridCrsWkt(const QString &wkt) {
  return isProjectLocalGridCrs(QgsCoordinateReferenceSystem::fromWkt(wkt));
}

bool isLocalGridCrsWkt(const QString &wkt) {
  return isLocalGridCrs(QgsCoordinateReferenceSystem::fromWkt(wkt));
}

bool acceptsLocalGridWkt(const QString &wkt) {
  return acceptsLocalGrid(QgsCoordinateReferenceSystem::fromWkt(wkt));
}

} // namespace paleo::qgis

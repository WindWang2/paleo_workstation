// 层：QGIS 封装
#pragma once
#include "domain/paleoexport.h"
#include <QHash>
#include <QString>
class DataCatalog;
struct FactorWellPoint {
  bool valid = false;
  double x = 0.0;
  double y = 0.0;
};
// Native well identity takes precedence over historical map coordinates. A bound
// well without coordinates remains unlocated; map-only points require a real CRS operation.
struct PALEO_DATA_GIS_EXPORT FactorWellCoordinates {
  QString crsWkt;
  QString crsAuthId;
  QHash<QString, FactorWellPoint> native;
  FactorWellPoint resolvePoint(const QString &id,
                               const FactorWellPoint &point,
                               const QString &sourceCrsWkt) const;
};
PALEO_DATA_GIS_EXPORT bool readFactorWellCoordinates(const DataCatalog *catalog,
                                                     const QString &project,
                                                     FactorWellCoordinates &result,
                                                     QString *error);

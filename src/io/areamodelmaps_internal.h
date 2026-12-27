// 层：数据
#pragma once

#include "areamodelmaps.h"

namespace paleo::area_model::detail
{

bool rawFindMaps( const QString &areaModelRoot,
                  const QString &area,
                  const QString &type,
                  const QString &stratum,
                  QVector<AreaGeologicalMap> *result,
                  QString *error );

bool rawReadMap( const QString &areaModelRoot,
                 long long id,
                 AreaGeologicalMap *result,
                 QString *error );

bool rawSaveMap( const QString &areaModelRoot,
                 long long *id,
                 const AreaGeologicalMap &value,
                 QString *error );

} // namespace paleo::area_model::detail

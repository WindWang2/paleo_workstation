// 层：数据
#pragma once

#include "areamodelmaps.h"

namespace paleo::area_model::detail
{

paleo::VoidResult rawFindMaps( const QString &areaModelRoot,
                               const QString &area,
                               const QString &type,
                               const QString &stratum,
                               QVector<AreaGeologicalMap> *result );

paleo::VoidResult rawReadMap( const QString &areaModelRoot,
                              long long id,
                              AreaGeologicalMap *result );

paleo::VoidResult rawSaveMap( const QString &areaModelRoot,
                              long long *id,
                              const AreaGeologicalMap &value );

} // namespace paleo::area_model::detail

// 层：数据
#pragma once

#include "domain/paleoexport.h"
#include "domain/result.h"
#include "domain/seismic/seismicsectionobject.h"

#include <QByteArray>
#include <QString>

namespace paleo::seismicobj {

// Pure Core GeoJSON (RFC 7946) & UTF-8 BOM CSV (RFC 4180) serializers for
// seismic section objects, planar routes, markers, zones, and strata tables.
PALEO_CORE_SDK_EXPORT QByteArray exportCollectionToGeoJson(
    const SeismicSectionCollection &collection, bool visibleOnly = false);
PALEO_CORE_SDK_EXPORT QByteArray exportSectionToGeoJson(const SeismicSectionObject &section);

PALEO_CORE_SDK_EXPORT QByteArray exportMarkersToCsv(const SeismicSectionCollection &collection);
PALEO_CORE_SDK_EXPORT QByteArray exportStrataToCsv(const SeismicSectionCollection &collection);
PALEO_CORE_SDK_EXPORT QByteArray exportZonesToCsv(const SeismicSectionCollection &collection);

PALEO_CORE_SDK_EXPORT paleo::VoidResult writeExportBytes(const QString &filePath,
                                                         const QByteArray &bytes);

} // namespace paleo::seismicobj

// 层：QGIS 封装
#pragma once

#include "domain/paleoexport.h"
#include "domain/result.h"
#include "domain/seismic/seismicsectionobject.h"

#include <QString>

class QgisLayerService;

namespace paleo::seismicobj {

struct SeismicGisPublishResult {
  QString gpkgPath;
  QString linesLayerId;
  QString markersLayerId;
  int lineFeatureCount = 0;
  int markerFeatureCount = 0;
};

// Writes visible seismic section routes and markers to a GeoPackage with
// publication-ready line/marker QML symbology and A—A' labels.
PALEO_DATA_GIS_EXPORT paleo::Result<SeismicGisPublishResult> publishSectionsToGeoPackage(
    const SeismicSectionCollection &collection,
    const QString &gpkgPath,
    const QString &fallbackCrsAuthId = QString());

// Publishes seismic sections into <projectDir>/derived/seismic_sections.gpkg and
// declares/instantiates them under canonical group "06_Reference" so they
// participate directly in paleogeographic map layout export and legends.
PALEO_DATA_GIS_EXPORT paleo::Result<SeismicGisPublishResult> publishSectionsAsProjectLayer(
    const SeismicSectionCollection &collection,
    const QString &projectDir,
    const QString &fallbackCrsAuthId,
    QgisLayerService *layerSvc);

} // namespace paleo::seismicobj

// 层：QGIS 封装
#pragma once

#include "domain/paleoexport.h"
#include "../domain/result.h"

#include <QHash>
#include <QRectF>
#include <QString>
#include <QVariantMap>

class QgisEditingService;
class QgisLayerService;

namespace paleo::qgis {

enum class ConstraintGeomKind {
  Unknown,
  Point,
  Line,
  Polygon,
};

PALEO_DATA_GIS_GUI_EXPORT QString crsWktFromDefinition(const QString &crsStr);

PALEO_DATA_GIS_GUI_EXPORT paleo::VoidResult writeProjectAreaRangeGpkg(const QString &path,
                                                                   const QRectF &extent,
                                                                   const QString &crsStr);

PALEO_DATA_GIS_GUI_EXPORT void inspectConstraintWkt(const QString &wkt,
                                                ConstraintGeomKind *kindOut,
                                                bool *isNullOrEmptyOut);

PALEO_DATA_GIS_GUI_EXPORT bool wktsEqual(const QString &a, const QString &b);

PALEO_DATA_GIS_GUI_EXPORT QString validateConstraintGeometry(const QString &wkt,
                                                         const QString &label);

PALEO_DATA_GIS_GUI_EXPORT bool rotateLineWktAzimuth(const QString &wkt,
                                                double angleDeg,
                                                bool *closedOut,
                                                QString *rotatedWktOut);

PALEO_DATA_GIS_GUI_EXPORT ConstraintGeomKind probeVectorGeometryType(const QString &uri);

PALEO_DATA_GIS_GUI_EXPORT ConstraintGeomKind liveVectorGeometryType(QgisLayerService *layers,
                                                                const QString &layerId);

PALEO_DATA_GIS_GUI_EXPORT QString liveLayerQgisId(QgisLayerService *layers,
                                              const QString &layerId);

PALEO_DATA_GIS_GUI_EXPORT void constraintLayerEditState(QgisLayerService *layers,
                                                    const QString &layerId,
                                                    bool *loadedOut,
                                                    bool *editableOut,
                                                    bool *hasSessionFlagOut);

PALEO_DATA_GIS_GUI_EXPORT paleo::VoidResult beginConstraintLayerEdit(QgisEditingService *editing,
                                                                 QgisLayerService *layers,
                                                                 const QString &layerId);

PALEO_DATA_GIS_GUI_EXPORT paleo::VoidResult commitConstraintLayerEdit(QgisEditingService *editing,
                                                                  QgisLayerService *layers,
                                                                  const QString &layerId);

PALEO_DATA_GIS_GUI_EXPORT paleo::VoidResult applyConstraintLayerStyleAndRepaint(QgisLayerService *layers,
                                                                            const QString &layerId);

PALEO_DATA_GIS_GUI_EXPORT void reloadAndRepaintVectorLayer(QgisLayerService *layers,
                                                       const QString &layerId);

PALEO_DATA_GIS_GUI_EXPORT paleo::VoidResult addConstraintFeatureInSession(QgisLayerService *layers,
                                                                      const QString &layerId,
                                                                      const QString &horizon,
                                                                      const QString &id,
                                                                      const QString &wkt,
                                                                      const QString &storedType,
                                                                      int faciesCode,
                                                                      const QString &paramsJson,
                                                                      bool extended);

PALEO_DATA_GIS_GUI_EXPORT paleo::VoidResult updateConstraintFeaturesInSession(
    QgisLayerService *layers,
    const QString &layerId,
    const QHash<QString, QVariantMap> &updates,
    bool updateGeometry);

PALEO_DATA_GIS_GUI_EXPORT paleo::VoidResult deleteConstraintFeatureInSession(QgisLayerService *layers,
                                                                         const QString &layerId,
                                                                         qint64 fid);

PALEO_DATA_GIS_GUI_EXPORT bool paddedVectorLayerExtent(QgisLayerService *layers,
                                                   const QString &layerId,
                                                   QRectF *out);

} // namespace paleo::qgis

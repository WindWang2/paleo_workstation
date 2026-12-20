// 层：QGIS 封装
#pragma once

#include "domain/paleoexport.h"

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

PALEO_DATA_GIS_EXPORT QString crsWktFromDefinition(const QString &crsStr);

PALEO_DATA_GIS_EXPORT bool writeProjectAreaRangeGpkg(const QString &path,
                                                     const QRectF &extent,
                                                     const QString &crsStr,
                                                     QString *error);

PALEO_DATA_GIS_EXPORT void inspectConstraintWkt(const QString &wkt,
                                                ConstraintGeomKind *kindOut,
                                                bool *isNullOrEmptyOut);

PALEO_DATA_GIS_EXPORT bool wktsEqual(const QString &a, const QString &b);

PALEO_DATA_GIS_EXPORT QString validateConstraintGeometry(const QString &wkt,
                                                         const QString &label);

PALEO_DATA_GIS_EXPORT bool rotateLineWktAzimuth(const QString &wkt,
                                                double angleDeg,
                                                bool *closedOut,
                                                QString *rotatedWktOut);

PALEO_DATA_GIS_EXPORT ConstraintGeomKind probeVectorGeometryType(const QString &uri);

PALEO_DATA_GIS_EXPORT ConstraintGeomKind liveVectorGeometryType(QgisLayerService *layers,
                                                                const QString &layerId);

PALEO_DATA_GIS_EXPORT QString liveLayerQgisId(QgisLayerService *layers,
                                              const QString &layerId);

PALEO_DATA_GIS_EXPORT void constraintLayerEditState(QgisLayerService *layers,
                                                    const QString &layerId,
                                                    bool *loadedOut,
                                                    bool *editableOut,
                                                    bool *hasSessionFlagOut);

PALEO_DATA_GIS_EXPORT bool beginConstraintLayerEdit(QgisEditingService *editing,
                                                    QgisLayerService *layers,
                                                    const QString &layerId,
                                                    QString *error);

PALEO_DATA_GIS_EXPORT bool commitConstraintLayerEdit(QgisEditingService *editing,
                                                     QgisLayerService *layers,
                                                     const QString &layerId,
                                                     QString *error);

PALEO_DATA_GIS_EXPORT bool applyConstraintLayerStyleAndRepaint(QgisLayerService *layers,
                                                               const QString &layerId,
                                                               QString *error);

PALEO_DATA_GIS_EXPORT void reloadAndRepaintVectorLayer(QgisLayerService *layers,
                                                       const QString &layerId);

PALEO_DATA_GIS_EXPORT bool addConstraintFeatureInSession(QgisLayerService *layers,
                                                         const QString &layerId,
                                                         const QString &horizon,
                                                         const QString &id,
                                                         const QString &wkt,
                                                         const QString &storedType,
                                                         int faciesCode,
                                                         const QString &paramsJson,
                                                         bool extended,
                                                         QString *error);

PALEO_DATA_GIS_EXPORT bool updateConstraintFeaturesInSession(
    QgisLayerService *layers,
    const QString &layerId,
    const QHash<QString, QVariantMap> &updates,
    bool updateGeometry,
    QString *error);

PALEO_DATA_GIS_EXPORT bool deleteConstraintFeatureInSession(QgisLayerService *layers,
                                                            const QString &layerId,
                                                            qint64 fid,
                                                            QString *error);

PALEO_DATA_GIS_EXPORT bool paddedVectorLayerExtent(QgisLayerService *layers,
                                                   const QString &layerId,
                                                   QRectF *out);

} // namespace paleo::qgis

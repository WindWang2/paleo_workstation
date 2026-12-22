// 层：QGIS 封装
#pragma once

#include "domain/paleoexport.h"
#include "../domain/result.h"

#include <QPointF>
#include <QString>
#include <QVariant>
#include <QVariantList>
#include <QVector>

#include <functional>
#include <vector>

class QgisLayerService;
class QgisProcessingService;

namespace paleo {
class RasterCrs;
namespace geostat {
struct Sample;
}
namespace singlefactor {
struct ConstraintLine;
}
} // namespace paleo

namespace paleo::qgis {

struct CovariateSampleDiag {
  int requested = 0;
  int sampled = 0;
  int nodata = 0;
  int outOfExtent = 0;
  int nonFinite = 0;
  int transformFailed = 0;
  QString computeCrs;
  QString rasterCrs;
  QString transformMode;
};

PALEO_DATA_GIS_EXPORT paleo::RasterCrs rasterCrsFromWkt(const QString &wkt);

PALEO_DATA_GIS_EXPORT QString readVectorLayerCrsWkt(const QString &uri,
                                                    const QString &layerName);

PALEO_DATA_GIS_EXPORT QString layerOrInstantiatedCrsWkt(QgisLayerService *layers,
                                                        const QString &layerId);

PALEO_DATA_GIS_EXPORT bool resolveCovariateRasterPath(QgisLayerService *layers,
                                                      const QString &covariateLayerId,
                                                      QString *sourcePathOut);

PALEO_DATA_GIS_EXPORT paleo::VoidResult sampleGeostatWellsFromUri(
    const QString &wellUri,
    const QString &fallbackCrsWkt,
    const QString &field,
    const QString &horizon,
    const QVariant &wellInputVersionIds,
    const std::function<bool()> &cancelled,
    std::vector<paleo::geostat::Sample> *samplesOut,
    QVariantList *supportingWellsOut,
    QVariantList *skippedWellsOut,
    QString *crsWktOut);

PALEO_DATA_GIS_EXPORT paleo::VoidResult runDegradedGeostatIdwWithSamples(
    QgisProcessingService *proc,
    const std::vector<paleo::geostat::Sample> &samples,
    const QString &crsWkt,
    const QString &field,
    double cellSize,
    const QString &outputPath,
    const std::function<bool()> &cancelled,
    const std::function<void(double)> &progress);

PALEO_DATA_GIS_EXPORT paleo::VoidResult sampleCovariateWellAndGrid(
    const QString &rasterUri,
    const QString &computeCrsWkt,
    const QVector<QPointF> &wellPoints,
    const QVector<QPointF> &gridPoints,
    const std::function<bool()> &cancelled,
    std::vector<double> *wellValuesOut,
    CovariateSampleDiag *wellDiagOut,
    std::vector<double> *gridValuesOut,
    CovariateSampleDiag *gridDiagOut,
    bool *invalidRasterOut);

enum class TransformLinesError {
  None,
  BadBarrierCrs,
  NoTransform,
  TransformFailed,
};

PALEO_DATA_GIS_EXPORT TransformLinesError transformConstraintLinesCrs(
    const QString &barrierCrsWkt,
    const QString &sampleCrsWkt,
    std::vector<paleo::singlefactor::ConstraintLine> *lines,
    QString *barrierCrsIdOut,
    QString *sampleCrsIdOut,
    QString *failedLineIdOut);

} // namespace paleo::qgis

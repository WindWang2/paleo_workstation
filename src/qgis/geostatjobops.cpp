// 层：QGIS 封装
#include "geostatjobops.h"

#include "algorithms/geostat/kriging.h"
#include "algorithms/singlefactor/types.h"
#include "geostatcovariatesampler.h"
#include "geostatrasterio.h"
#include "qgislayerservice.h"
#include "qgisprocessingservice.h"

#include <QFile>
#include <QMetaType>
#include <QObject>
#include <QVariantMap>

#include <cmath>
#include <memory>

#include <qgscoordinatereferencesystem.h>
#include <qgscoordinatetransform.h>
#include <qgscoordinatetransformcontext.h>
#include <qgsexception.h>
#include <qgsfeature.h>
#include <qgsfeatureiterator.h>
#include <qgsfeaturerequest.h>
#include <qgsfield.h>
#include <qgsgeometry.h>
#include <qgsmaplayer.h>
#include <qgspointxy.h>
#include <qgsrasterlayer.h>
#include <qgsvectordataprovider.h>
#include <qgsvectorlayer.h>

namespace paleo::qgis {

namespace {

CovariateSampleDiag copyDiag(const paleo::geostat::CovariateSampleDiagnostics &d) {
  CovariateSampleDiag out;
  out.requested = d.requested;
  out.sampled = d.sampled;
  out.nodata = d.nodata;
  out.outOfExtent = d.outOfExtent;
  out.nonFinite = d.nonFinite;
  out.transformFailed = d.transformFailed;
  out.computeCrs = d.computeCrs;
  out.rasterCrs = d.rasterCrs;
  out.transformMode = d.transformMode;
  return out;
}

} // namespace

paleo::RasterCrs rasterCrsFromWkt(const QString &wkt) {
  return wkt.isEmpty() ? paleo::RasterCrs()
                       : paleo::RasterCrs(QgsCoordinateReferenceSystem::fromWkt(wkt));
}

QString readVectorLayerCrsWkt(const QString &uri, const QString &layerName) {
  const QgsVectorLayer layer(uri, layerName, QStringLiteral("ogr"));
  return (layer.isValid() && layer.crs().isValid()) ? layer.crs().toWkt() : QString();
}

QString layerOrInstantiatedCrsWkt(QgisLayerService *layers, const QString &layerId) {
  if (!layers) return QString();
  QString err;
  QgsMapLayer *layer = layers->layer(layerId);
  if (!layer) layer = layers->instantiate(layerId, &err);
  return (layer && layer->crs().isValid()) ? layer->crs().toWkt() : QString();
}

bool resolveCovariateRasterPath(QgisLayerService *layers,
                                const QString &covariateLayerId,
                                QString *sourcePathOut) {
  if (!layers) return false;
  QString instErr;
  QgsMapLayer *covLayer = layers->instantiate(covariateLayerId, &instErr);
  auto *covRaster = qobject_cast<QgsRasterLayer *>(covLayer);
  if (!covRaster || !covRaster->isValid()) return false;
  if (sourcePathOut) *sourcePathOut = covRaster->source().section(QLatin1Char('|'), 0, 0);
  return true;
}

bool sampleGeostatWellsFromUri(const QString &wellUri,
                               const QString &fallbackCrsWkt,
                               const QString &field,
                               const QString &horizon,
                               const QVariant &wellInputVersionIds,
                               const std::function<bool()> &cancelled,
                               std::vector<paleo::geostat::Sample> *samplesOut,
                               QVariantList *supportingWellsOut,
                               QVariantList *skippedWellsOut,
                               QString *crsWktOut,
                               QString *errorOut) {
  if (!samplesOut || !supportingWellsOut || !skippedWellsOut) return false;
  auto wells = std::make_unique<QgsVectorLayer>(wellUri, QStringLiteral("wells"), QStringLiteral("ogr"));
  if (!wells || !wells->isValid()) {
    if (errorOut) *errorOut = QObject::tr("井点图层无法读取");
    return false;
  }
  if (!wells->crs().isValid() && !fallbackCrsWkt.isEmpty()) {
    wells->setCrs(QgsCoordinateReferenceSystem::fromWkt(fallbackCrsWkt));
  }
  if (!wells->crs().isValid()) {
    if (errorOut) {
      *errorOut = QObject::tr("井点图层没有可识别的坐标系：距离/变差函数的单位无法核实，"
                              "请先为井点层声明 CRS（本地工程网格或投影坐标系）");
    }
    return false;
  }
  if (wells->crs().isGeographic()) {
    if (errorOut) {
      *errorOut = QObject::tr("井点图层坐标系为地理坐标（%1，单位是度）：地质统计需要米制投影坐标，"
                              "请先把井位投影（例如本地工程网格或投影坐标系）")
                      .arg(wells->crs().userFriendlyIdentifier());
    }
    return false;
  }
  const int fieldIndex = wells->fields().lookupField(field);
  if (fieldIndex < 0) {
    if (errorOut) *errorOut = QObject::tr("井点图层没有字段 %1").arg(field);
    return false;
  }
  QgsAttributeList fields{fieldIndex};
  for (const auto &name : {"well_id", "id", "well_name", "name", "paleo_feature_uid"}) {
    if (const int index = wells->fields().indexOf(name); index >= 0 && !fields.contains(index)) {
      fields << index;
    }
  }
  QgsFeature feature;
  auto it = wells->getFeatures(QgsFeatureRequest().setSubsetOfAttributes(fields));
  const auto attribute = [&](const char *preferred, const char *fallback) {
    const int first = wells->fields().indexOf(preferred);
    const int second = wells->fields().indexOf(fallback);
    return first >= 0 ? feature.attribute(first) : second >= 0 ? feature.attribute(second) : QVariant();
  };
  while (it.nextFeature(feature)) {
    if (cancelled && cancelled()) {
      if (errorOut) *errorOut = QObject::tr("已取消");
      return false;
    }
    QVariantMap observation{
        {"well_id", attribute("well_id", "id")},
        {"name", attribute("well_name", "name")},
        {"horizon", horizon},
        {"source_record_id", QString::number(feature.id())},
        {"source_uri", wellUri},
        {"source_record_scope", "provider_fid_with_source_version"},
        {"source_version_ids", wellInputVersionIds},
    };
    if (wells->fields().indexOf(QStringLiteral("paleo_feature_uid")) >= 0) {
      observation.insert(QStringLiteral("source_feature_uid"),
                         feature.attribute(QStringLiteral("paleo_feature_uid")));
    }
    QString reason;
    const auto geometry = feature.geometry();
    QgsPointXY point;
    if (geometry.isNull() || geometry.isEmpty()) {
      reason = QObject::tr("缺少有效井点坐标");
    } else {
      point = geometry.isMultipart() ? geometry.asMultiPoint().value(0) : geometry.asPoint();
      if (!std::isfinite(point.x()) || !std::isfinite(point.y())) {
        reason = QObject::tr("井点坐标不是有限数值");
      }
    }
    const auto value = feature.attribute(fieldIndex);
    bool numeric = false;
    const double z = value.toDouble(&numeric);
    if (value.isNull() || !numeric || !std::isfinite(z)) {
      reason += (reason.isEmpty() ? QString() : QStringLiteral("; ")) +
                QObject::tr("字段 %1 缺失或不是有限数值").arg(field);
    }
    observation.insert(QStringLiteral("participating"), reason.isEmpty());
    if (!reason.isEmpty()) {
      observation.insert(QStringLiteral("reason"), reason);
      *skippedWellsOut << observation;
      continue;
    }
    observation.insert(QStringLiteral("value"), z);
    observation.insert(QStringLiteral("x"), point.x());
    observation.insert(QStringLiteral("y"), point.y());
    *supportingWellsOut << observation;
    samplesOut->push_back(paleo::geostat::Sample{point.x(), point.y(), z});
  }
  if (crsWktOut) *crsWktOut = wells->crs().toWkt();
  if (samplesOut->empty()) {
    if (errorOut) *errorOut = QObject::tr("井点图层没有可用样本（字段 %1）").arg(field);
    return false;
  }
  return true;
}

bool runDegradedGeostatIdwWithSamples(QgisProcessingService *proc,
                                      const std::vector<paleo::geostat::Sample> &samples,
                                      const QString &crsWkt,
                                      const QString &field,
                                      double cellSize,
                                      const QString &outputPath,
                                      const std::function<bool()> &cancelled,
                                      const std::function<void(double)> &progress,
                                      QString *errorOut) {
  if (!proc) return false;
  QgsVectorLayer admitted(QStringLiteral("Point"), QStringLiteral("admitted_geostat_samples"),
                          QStringLiteral("memory"));
  if (!crsWkt.isEmpty()) admitted.setCrs(QgsCoordinateReferenceSystem::fromWkt(crsWkt));
  admitted.dataProvider()->addAttributes({QgsField(field, QMetaType::Type::Double)});
  admitted.updateFields();
  QgsFeatureList accepted;
  for (const auto &sample : samples) {
    QgsFeature point(admitted.fields());
    point.setGeometry(QgsGeometry::fromPointXY(QgsPointXY(sample.x, sample.y)));
    point.setAttribute(0, sample.value);
    accepted << point;
  }
  admitted.dataProvider()->addFeatures(accepted);
  admitted.updateExtents();
  QVariantMap runParams;
  runParams.insert(QStringLiteral("INPUT"), QVariant::fromValue(static_cast<QgsMapLayer *>(&admitted)));
  runParams.insert(QStringLiteral("FIELD"), field);
  runParams.insert(QStringLiteral("CELL_SIZE"), cellSize);
  runParams.insert(QStringLiteral("OUTPUT"), outputPath);
  QgisProcessingService::ProcessingHooks hooks;
  hooks.cancelled = cancelled;
  hooks.progress = progress;
  QString runErr;
  const QVariantMap results =
      proc->run(QStringLiteral("paleo:paleo_constraint_idw"), runParams, &runErr, hooks);
  if (results.isEmpty() || !QFile::exists(outputPath)) {
    if (errorOut) *errorOut = runErr;
    return false;
  }
  return true;
}

bool sampleCovariateWellAndGrid(const QString &rasterUri,
                                const QString &computeCrsWkt,
                                const QVector<QPointF> &wellPoints,
                                const QVector<QPointF> &gridPoints,
                                const std::function<bool()> &cancelled,
                                std::vector<double> *wellValuesOut,
                                CovariateSampleDiag *wellDiagOut,
                                std::vector<double> *gridValuesOut,
                                CovariateSampleDiag *gridDiagOut,
                                bool *invalidRasterOut,
                                QString *errorOut) {
  if (invalidRasterOut) *invalidRasterOut = false;
  auto ownedRaster = std::make_unique<QgsRasterLayer>(rasterUri, QStringLiteral("covariate"));
  if (!ownedRaster || !ownedRaster->isValid()) {
    if (invalidRasterOut) *invalidRasterOut = true;
    return false;
  }
  const QgsCoordinateReferenceSystem crs = QgsCoordinateReferenceSystem::fromWkt(computeCrsWkt);
  std::vector<QgsPointXY> wPts;
  wPts.reserve(static_cast<std::size_t>(wellPoints.size()));
  for (const auto &p : wellPoints) wPts.emplace_back(p.x(), p.y());
  paleo::geostat::CovariateSampleDiagnostics wellDiag;
  if (!paleo::geostat::sampleCovariateRaster(ownedRaster.get(), crs, wPts, cancelled,
                                              wellValuesOut, &wellDiag, errorOut)) {
    return false;
  }
  if (wellDiagOut) *wellDiagOut = copyDiag(wellDiag);

  std::vector<QgsPointXY> gPts;
  gPts.reserve(static_cast<std::size_t>(gridPoints.size()));
  for (const auto &p : gridPoints) gPts.emplace_back(p.x(), p.y());
  paleo::geostat::CovariateSampleDiagnostics gridDiag;
  if (!paleo::geostat::sampleCovariateRaster(ownedRaster.get(), crs, gPts, cancelled,
                                              gridValuesOut, &gridDiag, errorOut)) {
    return false;
  }
  if (gridDiagOut) *gridDiagOut = copyDiag(gridDiag);
  return true;
}

TransformLinesError transformConstraintLinesCrs(
    const QString &barrierCrsWkt,
    const QString &sampleCrsWkt,
    std::vector<paleo::singlefactor::ConstraintLine> *lines,
    QString *barrierCrsIdOut,
    QString *sampleCrsIdOut,
    QString *failedLineIdOut) {
  if (!lines) return TransformLinesError::None;
  const QgsCoordinateReferenceSystem barrierCrs = QgsCoordinateReferenceSystem::fromWkt(barrierCrsWkt);
  if (!barrierCrs.isValid()) return TransformLinesError::BadBarrierCrs;
  const QgsCoordinateReferenceSystem sampleCrs = QgsCoordinateReferenceSystem::fromWkt(sampleCrsWkt);
  if (barrierCrs.toWkt() == sampleCrs.toWkt()) return TransformLinesError::None;
  const QgsCoordinateTransform transform(barrierCrs, sampleCrs, QgsCoordinateTransformContext());
  if (!transform.isValid()) {
    if (barrierCrsIdOut) *barrierCrsIdOut = barrierCrs.userFriendlyIdentifier();
    if (sampleCrsIdOut) *sampleCrsIdOut = sampleCrs.userFriendlyIdentifier();
    return TransformLinesError::NoTransform;
  }
  for (paleo::singlefactor::ConstraintLine &line : *lines) {
    for (paleo::singlefactor::Point2 &point : line.points) {
      try {
        const QgsPointXY mapped = transform.transform(QgsPointXY(point.x, point.y));
        point.x = mapped.x();
        point.y = mapped.y();
      } catch (const QgsException &) {
        if (failedLineIdOut) *failedLineIdOut = QString::fromStdString(line.stableId);
        return TransformLinesError::TransformFailed;
      }
    }
  }
  return TransformLinesError::None;
}

} // namespace paleo::qgis

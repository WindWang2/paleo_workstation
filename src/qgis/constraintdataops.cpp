// 层：QGIS 封装
#include "constraintdataops.h"

#include "mappingartifactwriter.h"
#include "qgislayerservice.h"

#include <QObject>
#include <QSet>

#include <cmath>
#include <memory>

#include <qgscoordinatereferencesystem.h>
#include <qgscoordinatetransformcontext.h>
#include <qgsfeature.h>
#include <qgsfeatureiterator.h>
#include <qgsfield.h>
#include <qgsgeometry.h>
#include <qgspointxy.h>
#include <qgsproject.h>
#include <qgsvectordataprovider.h>
#include <qgsvectorfilewriter.h>
#include <qgsvectorlayer.h>
#include <qgswkbtypes.h>

namespace paleo::qgis {
namespace {

bool extractFirstPoint(const QgsGeometry &geometry, double *xOut, double *yOut) {
  if (geometry.isNull() || geometry.isEmpty()) {
    return false;
  }
  const QgsPointXY pt =
      geometry.isMultipart() ? geometry.asMultiPoint().value(0) : geometry.asPoint();
  if (!std::isfinite(pt.x()) || !std::isfinite(pt.y())) {
    return false;
  }
  *xOut = pt.x();
  *yOut = pt.y();
  return true;
}

} // namespace

void selectFaultCutFeatures(QObject *layerObj, const QStringList &faultIds) {
  auto *layer = qobject_cast<QgsVectorLayer *>(layerObj);
  if (!layer) {
    return;
  }
  layer->blockSignals(true);
  QgsFeatureIds fids;
  if (layer->isValid()) {
    QgsFeatureIterator it = layer->getFeatures();
    QgsFeature feat;
    while (it.nextFeature(feat)) {
      if (faultIds.contains(feat.attribute(QStringLiteral("fault_id")).toString())) {
        fids.insert(feat.id());
      }
    }
  }
  layer->selectByIds(fids);
  layer->blockSignals(false);
}

QStringList selectedFaultCutIds(const QObject *layerObj) {
  const auto *layer = qobject_cast<const QgsVectorLayer *>(layerObj);
  if (!layer || !layer->isValid()) {
    return {};
  }
  QStringList faultIds;
  const QgsFeatureIds selected = layer->selectedFeatureIds();
  if (!selected.isEmpty()) {
    QgsFeatureIterator it = layer->getSelectedFeatures();
    QgsFeature feat;
    while (it.nextFeature(feat)) {
      const QString id = feat.attribute(QStringLiteral("fault_id")).toString();
      if (!faultIds.contains(id)) {
        faultIds.append(id);
      }
    }
  }
  return faultIds;
}

QObject *ensureFaultCutMapLayer(QObject *existing,
                                const QString &crsAuthId,
                                QObject *fallbackParent,
                                QObject *receiver,
                                const std::function<void()> &onSelectionChanged) {
  auto *mapLayer = qobject_cast<QgsVectorLayer *>(existing);
  if (mapLayer && mapLayer->isValid()) {
    return mapLayer;
  }
  mapLayer = nullptr;
  const QString kFaultCutLayerId = QStringLiteral("fault_cut");
  QgsProject *proj = QgsProject::instance();
  if (proj) {
    QList<QgsVectorLayer *> cutLayers;
    for (QgsMapLayer *l : proj->mapLayers()) {
      if (auto *vl = qobject_cast<QgsVectorLayer *>(l)) {
        if (vl->isValid() &&
            vl->customProperty(QStringLiteral("paleoLayerId")).toString() == kFaultCutLayerId) {
          cutLayers.append(vl);
        }
      }
    }
    if (!cutLayers.isEmpty()) {
      mapLayer = cutLayers.first();
      for (int i = 1; i < cutLayers.size(); ++i) {
        proj->removeMapLayer(cutLayers[i]);
      }
    } else {
      const auto candidates = proj->mapLayersByName(QStringLiteral("断层切割"));
      for (QgsMapLayer *l : candidates) {
        if (auto *vl = qobject_cast<QgsVectorLayer *>(l)) {
          if (vl->isValid()) {
            mapLayer = vl;
            mapLayer->setCustomProperty(QStringLiteral("paleoLayerId"), kFaultCutLayerId);
            break;
          }
        }
      }
      if (mapLayer && candidates.size() > 1) {
        for (QgsMapLayer *l : candidates) {
          if (l != mapLayer) {
            proj->removeMapLayer(l);
          }
        }
      }
    }
  }
  if (!mapLayer) {
    const QString uri = QStringLiteral(
        "Polygon?crs=%1&field=fault_id:string&field=fault_name:string&field=horizon:string")
                            .arg(crsAuthId);
    auto *layer = new QgsVectorLayer(uri, QStringLiteral("断层切割"), QStringLiteral("memory"));
    if (!layer->isValid()) {
      delete layer;
      return nullptr;
    }
    layer->setCustomProperty(QStringLiteral("paleoLayerId"), kFaultCutLayerId);
    mapLayer = layer;
    if (proj) {
      proj->addMapLayer(mapLayer);
    } else {
      layer->setParent(fallbackParent);
    }
  }
  if (receiver && onSelectionChanged) {
    QObject::disconnect(mapLayer, &QgsVectorLayer::selectionChanged, receiver, nullptr);
    QObject::connect(mapLayer, &QgsVectorLayer::selectionChanged, receiver, onSelectionChanged);
  }
  return mapLayer;
}

void refreshFaultCutMapLayer(QObject *layerObj, const QVector<FaultCutLayerRow> &rows) {
  auto *layer = qobject_cast<QgsVectorLayer *>(layerObj);
  if (!layer || !layer->isValid()) {
    return;
  }
  layer->blockSignals(true);
  layer->selectByIds(QgsFeatureIds());
  layer->dataProvider()->truncate();
  QgsFeatureList features;
  features.reserve(rows.size());
  for (const FaultCutLayerRow &row : rows) {
    QgsFeature feat(layer->fields());
    const QgsGeometry geom = QgsGeometry::fromWkt(row.wkt);
    if (geom.isNull() || geom.isEmpty()) {
      continue;
    }
    feat.setGeometry(geom);
    feat.setAttribute(QStringLiteral("fault_id"), row.faultId);
    feat.setAttribute(QStringLiteral("fault_name"), row.faultName);
    feat.setAttribute(QStringLiteral("horizon"), row.horizon);
    features.append(feat);
  }
  layer->dataProvider()->addFeatures(features);
  layer->updateExtents();
  layer->blockSignals(false);
  layer->triggerRepaint();
}

ConstraintVectorProbeResult probeConstraintVectorFile(const QString &path,
                                                      const QString &localGridCrsWkt) {
  ConstraintVectorProbeResult probe;
  QgsVectorLayer source(path, QStringLiteral("constraints"), QStringLiteral("ogr"));
  probe.valid = source.isValid();
  if (!probe.valid) {
    return probe;
  }
  const QgsCoordinateReferenceSystem c = source.crs();
  const QgsCoordinateReferenceSystem local = QgsCoordinateReferenceSystem::fromWkt(localGridCrsWkt);
  const bool isProjectLocal =
      c == local || (c.isValid() && local.isValid() && c.toWkt() == local.toWkt());
  const bool isLocalGrid = c.isValid() && !c.isGeographic() &&
                           c.mapUnits() == Qgis::DistanceUnit::Meters &&
                           c.type() == Qgis::CrsType::Engineering;
  probe.acceptsLocalGrid = isProjectLocal || isLocalGrid;
  probe.crsMeta.insert(QStringLiteral("crs_source"),
                       c.isValid() ? c.userFriendlyIdentifier() : QString());
  probe.crsMeta.insert(QStringLiteral("crs_verified"), isProjectLocal);
  if (!isProjectLocal) {
    probe.crsMeta.insert(
        QStringLiteral("crs_note"),
        QStringLiteral("source CRS is not the project local grid; "
                       "coordinates stored as-is per explicit import"));
  }
  return probe;
}

paleo::VoidResult copyConstraintVectorToGpkg(const QString &sourcePath,
                                             const QString &destPath) {
  QString errorText;
  QString *const error = &errorText;
  const QVariantMap ctx{{QStringLiteral("operation"), QStringLiteral("copyConstraintVectorToGpkg")}};
  QgsVectorLayer source(sourcePath, QStringLiteral("constraints"), QStringLiteral("ogr"));
  if (!source.isValid()) {
    return paleo::VoidResult::error(QStringLiteral("constraint_invalid_argument"),
                                    QStringLiteral("invalid constraint source vector"), ctx);
  }
  QgsVectorFileWriter::SaveVectorOptions options;
  options.driverName = QStringLiteral("GPKG");
  options.layerName = QStringLiteral("features");
  const auto wr = QgsVectorFileWriter::writeAsVectorFormatV3(
      &source, destPath, QgsCoordinateTransformContext(), options, error);
  if (wr == QgsVectorFileWriter::NoError) return paleo::VoidResult::ok(paleo::Unit{});
  return paleo::VoidResult::error(
      QStringLiteral("constraint_io_failed"),
      errorText.isEmpty() ? QStringLiteral("failed to write constraint GeoPackage") : errorText, ctx);
}

paleo::VoidResult snapshotConstraintVectorFile(const QString &sourcePath,
                                               const QString &destPath) {
  QString errorText;
  QString *const error = &errorText;
  const QVariantMap ctx{{QStringLiteral("operation"), QStringLiteral("snapshotConstraintVectorFile")}};
  QgsVectorLayer source(sourcePath, QStringLiteral("constraints"), QStringLiteral("ogr"));
  if (!source.isValid()) {
    return paleo::VoidResult::error(QStringLiteral("constraint_invalid_argument"),
                                    QStringLiteral("invalid constraint source vector"), ctx);
  }
  if (MappingArtifactWriter::vectorSnapshot(&source, destPath, error)) {
    return paleo::VoidResult::ok(paleo::Unit{});
  }
  return paleo::VoidResult::error(
      QStringLiteral("constraint_io_failed"),
      errorText.isEmpty() ? QStringLiteral("failed to snapshot constraint vector") : errorText, ctx);
}

ConstraintVectorReadStatus readConstraintVectorFeatures(
    const QString &path,
    const std::function<bool(const QStringList &fieldNames)> &acceptFields,
    const std::function<bool()> &cancelled) {
  ConstraintVectorReadStatus status;
  // OGR feature iterator 走 QgsOgrConnPool；先于 layer 构造 poolPin，确保析构顺序正确。
  std::unique_ptr<QgsAbstractFeatureSource> poolPin;
  QgsVectorLayer layer(path, QStringLiteral("constraints"), QStringLiteral("ogr"));
  if (!layer.isValid()) {
    return status;
  }
  status.valid = true;
  if (layer.dataProvider()) {
    poolPin.reset(layer.dataProvider()->featureSource());
  }
  QStringList fieldNames;
  const QgsFields fields = layer.fields();
  fieldNames.reserve(fields.size());
  for (int i = 0; i < fields.size(); ++i) {
    fieldNames.append(fields.at(i).name());
  }
  if (acceptFields && !acceptFields(fieldNames)) {
    status.roleRejected = true;
    return status;
  }
  QgsFeatureIterator it = layer.getFeatures();
  QgsFeature feature;
  while (it.nextFeature(feature)) {
    if (cancelled && cancelled()) {
      status.cancelled = true;
      status.features.clear();
      return status;
    }
    const QgsGeometry geometry = feature.geometry();
    if (geometry.isEmpty() ||
        QgsWkbTypes::geometryType(geometry.wkbType()) != Qgis::GeometryType::Line ||
        !geometry.isGeosValid()) {
      status.invalidGeometry = true;
      status.features.clear();
      return status;
    }
    RawConstraintVectorFeature raw;
    const QgsFields featFields = feature.fields();
    const QVariantList values = feature.attributes();
    for (int i = 0; i < featFields.size() && i < values.size(); ++i) {
      raw.attributes.append({featFields.at(i).name(), values.at(i)});
    }
    const QgsMultiPolylineXY parts =
        geometry.isMultipart() ? geometry.asMultiPolyline() : QgsMultiPolylineXY{geometry.asPolyline()};
    for (const QgsPolylineXY &part : parts) {
      if (part.size() < 2) {
        continue;
      }
      raw.partWkts.append(QgsGeometry::fromPolylineXY(part).asWkt());
    }
    status.features.append(std::move(raw));
  }
  return status;
}

paleo::VoidResult readWellPointLayer(QgisLayerService *layers,
                                     const QString &pointsId,
                                     QString *crsWktOut,
                                     QString *crsAuthIdOut,
                                     QString *sourceOut,
                                     QVector<RawWellPointFeature> *rowsOut,
                                     bool *notPointOut) {
  QString errorText;
  QString *const error = &errorText;
  const QVariantMap ctx{{QStringLiteral("operation"), QStringLiteral("readWellPointLayer")},
                        {QStringLiteral("layerId"), pointsId}};
  if (notPointOut) *notPointOut = false;
  auto *layer = layers ? qobject_cast<QgsVectorLayer *>(layers->instantiate(pointsId, error)) : nullptr;
  if (!layer) {
    return paleo::VoidResult::error(
        QStringLiteral("mapping_layer_unavailable"),
        errorText.isEmpty() ? QStringLiteral("failed to instantiate well point layer") : errorText, ctx);
  }
  if (layer->geometryType() != Qgis::GeometryType::Point) {
    if (notPointOut) *notPointOut = true;
    return paleo::VoidResult::error(QStringLiteral("constraint_invalid_argument"),
                                    QStringLiteral("well layer is not a point layer"), ctx);
  }
  const QgsCoordinateReferenceSystem crs = layer->crs();
  if (crsWktOut) *crsWktOut = crs.toWkt();
  if (crsAuthIdOut) *crsAuthIdOut = crs.authid();
  if (sourceOut) *sourceOut = layer->source();
  const bool hasUid = layer->fields().indexOf("paleo_feature_uid") >= 0;
  QgsFeature f;
  auto it = layer->getFeatures();
  while (it.nextFeature(f)) {
    RawWellPointFeature row;
    row.fid = f.id();
    row.hasPoint = extractFirstPoint(f.geometry(), &row.x, &row.y);
    if (hasUid) {
      row.paleoFeatureUid = f.attribute("paleo_feature_uid").toString();
    }
    const QgsFields fields = layer->fields();
    for (int i = 0; i < fields.size(); ++i) {
      row.attributes.insert(fields.at(i).name(), f.attribute(i));
    }
    if (rowsOut) {
      rowsOut->append(std::move(row));
    }
  }
  return paleo::VoidResult::ok(paleo::Unit{});
}

QString crsAuthIdFromWkt(const QString &wkt) {
  return wkt.isEmpty() ? QString() : QgsCoordinateReferenceSystem::fromWkt(wkt).authid();
}

paleo::VoidResult writeWellFactorSamplesGpkg(const QString &path,
                                             const QString &crsWkt,
                                             const QVector<WellFactorSampleRow> &rows) {
  QString errorText;
  QString *const error = &errorText;
  QgsVectorLayer samples(QStringLiteral("Point"),
                         QStringLiteral("well_factors"),
                         QStringLiteral("memory"));
  if (!crsWkt.isEmpty()) {
    samples.setCrs(QgsCoordinateReferenceSystem::fromWkt(crsWkt));
  }
  samples.dataProvider()->addAttributes({
      QgsField(QStringLiteral("well_id"), QMetaType::Type::QString),
      QgsField(QStringLiteral("well_name"), QMetaType::Type::QString),
      QgsField(QStringLiteral("factor_value"), QMetaType::Type::Double),
  });
  samples.updateFields();
  QgsFeatureList features;
  features.reserve(rows.size());
  for (const WellFactorSampleRow &row : rows) {
    QgsFeature f(samples.fields());
    f.setGeometry(QgsGeometry::fromPointXY(QgsPointXY(row.x, row.y)));
    QgsAttributes attributes(3);
    attributes[0] = row.wellId;
    attributes[1] = row.wellName;
    attributes[2] = row.value;
    f.setAttributes(attributes);
    features << f;
  }
  samples.dataProvider()->addFeatures(features);
  samples.updateExtents();
  QgsVectorFileWriter::SaveVectorOptions options;
  options.driverName = QStringLiteral("GPKG");
  options.layerName = QStringLiteral("samples");
  const auto wr = QgsVectorFileWriter::writeAsVectorFormatV3(
      &samples, path, QgsCoordinateTransformContext(), options, error);
  if (wr == QgsVectorFileWriter::NoError) return paleo::VoidResult::ok(paleo::Unit{});
  return paleo::VoidResult::error(
      QStringLiteral("constraint_io_failed"),
      errorText.isEmpty() ? QStringLiteral("failed to write well factor samples GeoPackage") : errorText,
      QVariantMap{{QStringLiteral("operation"), QStringLiteral("writeWellFactorSamplesGpkg")}});
}

bool isVectorLayerModified(const QObject *layerObj) {
  const auto *layer = qobject_cast<const QgsVectorLayer *>(layerObj);
  return layer && layer->isModified();
}

} // namespace paleo::qgis

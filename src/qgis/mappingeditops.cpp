// 层：QGIS 封装
#include "mappingeditops.h"

#include "facieshierarchyrenderer.h"
#include "faciespartitioneditor.h"
#include "mappingartifactwriter.h"
#include "mappingfeatureidentity.h"
#include "qgislayerservice.h"
#include "qgisprojectservice.h"
#include "qgisstyleservice.h"

#include <QSet>

#include <qgscoordinatereferencesystem.h>
#include <qgsfeature.h>
#include <qgsfeatureiterator.h>
#include <qgsgeometry.h>
#include <qgsproject.h>
#include <qgsvectorlayer.h>

namespace paleo::qgis {

EditCopySourceInfo prepareFaciesEditCopySource(
    QgisLayerService *layers,
    const QString &layerId,
    bool collectOrder,
    QString *partitionFootprintOut,
    bool *topologyFailedOut) {
  EditCopySourceInfo info;
  QString *const error = &info.error;
  if (topologyFailedOut) *topologyFailedOut = false;
  auto *layer = layers ? qobject_cast<QgsVectorLayer *>(layers->instantiate(layerId, error)) : nullptr;
  if (!layer) return info;
  info.valid = true;
  info.hasFaciesCode = layer->fields().indexOf(QStringLiteral("facies_code")) >= 0;
  info.hasFaciesIntervals = layer->fields().indexOf(QStringLiteral("facies_intervals")) >= 0;
  info.isPolygon = layer->geometryType() == Qgis::GeometryType::Polygon;
  info.featureCount = layer->featureCount();
  const auto prop = layer->customProperty(QStringLiteral("paleo/faciesPinnedLevels"));
  info.hasPinnedLevelsProp = prop.isValid();
  info.pinnedLevelsRaw = prop.toString();
  if (!info.hasFaciesCode) return info;

  if (collectOrder) {
    QHash<QString, int> uidCounts;
    auto it = layer->getFeatures();
    QgsFeature f;
    while (it.nextFeature(f)) {
      const QString uid = MappingFeatureIdentity::uid(f);
      info.sourceOrder.append({f.id(), uid});
      if (!uid.isEmpty()) ++uidCounts[uid];
    }
    for (auto uit = uidCounts.cbegin(); uit != uidCounts.cend(); ++uit) {
      if (uit.value() > 1) info.ambiguousSourceUids.append(uit.key());
    }
  }
  if (!FaciesHierarchyRenderer::validateTopology(layer, error)) {
    if (topologyFailedOut) *topologyFailedOut = true;
    return info;
  }
  if (info.isPolygon && info.featureCount != 0 && partitionFootprintOut) {
    *partitionFootprintOut = FaciesPartitionEditor::footprint(layer, error);
  }
  return info;
}

paleo::VoidResult snapshotAndSyncEditCopy(
    QgisLayerService *layers,
    const QString &sourceLayerId,
    const QString &destPath,
    const QVariantList &schema,
    const QVector<QPair<qint64, QString>> &sourceOrder,
    const QStringList &ambiguousSourceUids,
    QHash<qint64, qint64> *copyFidBySourceFidOut,
    QHash<QString, qint64> *copyFidBySourceUidOut) {
  const QVariantMap ctx{{QStringLiteral("operation"), QStringLiteral("snapshotAndSyncEditCopy")}};
  QString errorText;
  QString *const error = &errorText;
  auto *layer = layers ? qobject_cast<QgsVectorLayer *>(layers->instantiate(sourceLayerId, error)) : nullptr;
  if (!layer)
    return paleo::VoidResult::error(QStringLiteral("mapping_layer_unavailable"), errorText, ctx);
  if (!MappingArtifactWriter::vectorSnapshot(layer, destPath, error))
    return paleo::VoidResult::error(QStringLiteral("mapping_io_failed"), errorText, ctx);
  QgsVectorLayer copy(destPath + QStringLiteral("|layername=features"),
                      QStringLiteral("copy"),
                      QStringLiteral("ogr"));
  if (!MappingFeatureIdentity::ensure(&copy, error))
    return paleo::VoidResult::error(QStringLiteral("mapping_edit_failed"), errorText, ctx);
  if (!MappingArtifactWriter::syncFaciesAttributes(&copy, schema, error))
    return paleo::VoidResult::error(QStringLiteral("mapping_edit_failed"), errorText, ctx);
  if (copyFidBySourceFidOut || copyFidBySourceUidOut) {
    QVector<qint64> copyOrder;
    auto it = copy.getFeatures();
    QgsFeature f;
    while (it.nextFeature(f)) copyOrder.append(f.id());
    if (copyFidBySourceFidOut && copyOrder.size() == sourceOrder.size()) {
      for (int i = 0; i < sourceOrder.size(); ++i) {
        copyFidBySourceFidOut->insert(sourceOrder[i].first, copyOrder[i]);
      }
    }
    if (copyFidBySourceUidOut) {
      const QSet<QString> ambiguous(ambiguousSourceUids.begin(), ambiguousSourceUids.end());
      for (const auto &entry : sourceOrder) {
        if (entry.second.isEmpty() || ambiguous.contains(entry.second)) continue;
        const auto found = MappingFeatureIdentity::find(&copy, entry.second);
        if (found.isValid()) copyFidBySourceUidOut->insert(entry.second, found.id());
      }
    }
  }
  return paleo::VoidResult::ok(paleo::Unit{});
}

QString committedWorkingLayerRevision(QgisLayerService *layers,
                                      const QString &layerId,
                                      const QString &fallbackSource) {
  auto *live = layers ? qobject_cast<QgsVectorLayer *>(layers->layer(layerId)) : nullptr;
  if (live && !live->isEditable()) return MappingFeatureIdentity::layerRevision(live);
  const QString source = live ? live->source() : fallbackSource;
  QgsVectorLayer committed(source, layerId, QStringLiteral("ogr"));
  return committed.isValid() ? MappingFeatureIdentity::layerRevision(&committed) : QString();
}

paleo::VoidResult checkWorkingLayerTopology(QgisLayerService *layers,
                                            const QString &layerId,
                                            bool *emptyFeaturesOut) {
  const QVariantMap ctx{{QStringLiteral("operation"), QStringLiteral("checkWorkingLayerTopology")}};
  QString errorText;
  QString *const error = &errorText;
  if (emptyFeaturesOut) *emptyFeaturesOut = false;
  auto *layer = layers ? qobject_cast<QgsVectorLayer *>(layers->instantiate(layerId, error)) : nullptr;
  if (!layer)
    return paleo::VoidResult::error(QStringLiteral("mapping_layer_unavailable"), errorText, ctx);
  if (!layer->featureCount()) {
    if (emptyFeaturesOut) *emptyFeaturesOut = true;
    return paleo::VoidResult::error(QStringLiteral("mapping_invalid_argument"), QString(), ctx);
  }
  if (!FaciesPartitionEditor::validate(layer, error))
    return paleo::VoidResult::error(QStringLiteral("mapping_invalid_argument"), errorText, ctx);
  return paleo::VoidResult::ok(paleo::Unit{});
}

paleo::VoidResult inspectEditingVersionLayer(QgisLayerService *layers,
                                             const QString &layerId,
                                             EditingVersionLayerState *out) {
  const QVariantMap ctx{{QStringLiteral("operation"), QStringLiteral("inspectEditingVersionLayer")}};
  QString errorText;
  QString *const error = &errorText;
  if (!out)
    return paleo::VoidResult::error(QStringLiteral("mapping_invalid_argument"), QString(), ctx);
  *out = {};
  auto *layer = layers ? qobject_cast<QgsVectorLayer *>(layers->instantiate(layerId, error)) : nullptr;
  if (!layer)
    return paleo::VoidResult::error(QStringLiteral("mapping_layer_unavailable"), errorText, ctx);
  out->valid = true;
  out->editable = layer->isEditable();
  if (out->editable) return paleo::VoidResult::ok(paleo::Unit{});
  if (!MappingFeatureIdentity::ensure(layer, error))
    return paleo::VoidResult::error(QStringLiteral("mapping_edit_failed"), errorText, ctx);
  if (!FaciesHierarchyRenderer::validateTopology(layer, error))
    return paleo::VoidResult::error(QStringLiteral("mapping_invalid_argument"), errorText, ctx);
  out->isPolygon = layer->geometryType() == Qgis::GeometryType::Polygon;
  out->featureCount = layer->featureCount();
  const auto prop = layer->customProperty(QStringLiteral("paleo/faciesPinnedLevels"));
  out->hasPinnedLevelsProp = prop.isValid();
  out->pinnedLevelsRaw = prop.toString();
  if (auto *observer = MappingFeatureIdentity::Observer::of(layer)) {
    out->spatialChanges = observer->changes();
  }
  const QgsFields fields = layer->fields();
  out->hasFaciesIntervals = fields.indexOf(QStringLiteral("facies_intervals")) >= 0;
  const bool hasCode = fields.indexOf(QStringLiteral("facies_code")) >= 0;
  const bool hasEv = fields.indexOf(QStringLiteral("facies_evidence")) >= 0;
  const bool hasInterp = fields.indexOf(QStringLiteral("paleo_interpretation")) >= 0;
  auto it = layer->getFeatures();
  QgsFeature f;
  while (it.nextFeature(f)) {
    EditingVersionFeatureRow row;
    row.uid = MappingFeatureIdentity::uid(f);
    row.geometryHash = MappingFeatureIdentity::geometryFingerprint(f);
    row.geometryInvalid = f.geometry().isEmpty() || !f.geometry().isGeosValid();
    row.hasFaciesCode = hasCode;
    if (hasCode) row.faciesCode = f.attribute(QStringLiteral("facies_code"));
    row.hasEvidenceField = hasEv;
    if (hasEv) row.evidenceRaw = f.attribute(QStringLiteral("facies_evidence")).toString();
    row.hasInterpretationField = hasInterp;
    if (hasInterp) row.interpretationRaw = f.attribute(QStringLiteral("paleo_interpretation")).toString();
    out->features.append(std::move(row));
  }
  return paleo::VoidResult::ok(paleo::Unit{});
}

paleo::VoidResult finalizeEditingVersionLayer(QgisLayerService *layers,
                                              const QString &layerId,
                                              const QVariantList &schema,
                                              bool computeFootprint,
                                              QString *footprintOut,
                                              QString *revisionOut) {
  const QVariantMap ctx{{QStringLiteral("operation"), QStringLiteral("finalizeEditingVersionLayer")}};
  QString errorText;
  QString *const error = &errorText;
  auto *layer = layers ? qobject_cast<QgsVectorLayer *>(layers->instantiate(layerId, error)) : nullptr;
  if (!layer)
    return paleo::VoidResult::error(QStringLiteral("mapping_layer_unavailable"), errorText, ctx);
  if (!MappingArtifactWriter::syncFaciesAttributes(layer, schema, error))
    return paleo::VoidResult::error(QStringLiteral("mapping_edit_failed"), errorText, ctx);
  if (computeFootprint && footprintOut) {
    *footprintOut = FaciesPartitionEditor::footprint(layer, error);
    if (footprintOut->isEmpty())
      return paleo::VoidResult::error(QStringLiteral("mapping_edit_failed"), errorText, ctx);
  }
  if (revisionOut) *revisionOut = MappingFeatureIdentity::layerRevision(layer);
  return paleo::VoidResult::ok(paleo::Unit{});
}

paleo::VoidResult snapshotEditingVersionLayer(QgisLayerService *layers,
                                              const QString &layerId,
                                              const QString &destPath) {
  const QVariantMap ctx{{QStringLiteral("operation"), QStringLiteral("snapshotEditingVersionLayer")}};
  QString errorText;
  QString *const error = &errorText;
  auto *layer = layers ? qobject_cast<QgsVectorLayer *>(layers->instantiate(layerId, error)) : nullptr;
  if (!layer)
    return paleo::VoidResult::error(QStringLiteral("mapping_layer_unavailable"), errorText, ctx);
  if (!MappingArtifactWriter::vectorSnapshot(layer, destPath, error))
    return paleo::VoidResult::error(QStringLiteral("mapping_io_failed"), errorText, ctx);
  return paleo::VoidResult::ok(paleo::Unit{});
}

void acknowledgeEditingVersionObserver(QgisLayerService *layers,
                                       const QString &layerId) {
  auto *layer = layers ? qobject_cast<QgsVectorLayer *>(layers->layer(layerId)) : nullptr;
  if (auto *observer = layer ? MappingFeatureIdentity::Observer::of(layer) : nullptr) {
    observer->acknowledge();
  }
}

bool readWellSnapshotPoints(const QString &gpkgPath,
                            const QString &layerName,
                            QVariantList *pointsOut) {
  QgsVectorLayer layer(gpkgPath + QStringLiteral("|layername=features"),
                       layerName,
                       QStringLiteral("ogr"));
  if (!layer.isValid() || layer.fields().indexOf(QStringLiteral("facies_intervals")) < 0) {
    return false;
  }
  auto it = layer.getFeatures();
  QgsFeature feature;
  while (it.nextFeature(feature)) {
    QVariantMap point;
    for (const char *field : {"id", "facies_intervals", "depth_mock", "formation_intervals"}) {
      if (layer.fields().indexOf(QLatin1String(field)) >= 0) {
        point.insert(QLatin1String(field), feature.attribute(QLatin1String(field)));
      }
    }
    if (pointsOut) pointsOut->append(point);
  }
  return true;
}

bool anyEditableProjectLayerIn(QgisProjectService *project,
                               const QSet<QString> &declaredIds) {
  auto *proj = project ? project->project() : nullptr;
  if (!proj) return false;
  for (auto *layer : proj->mapLayers()) {
    if (declaredIds.contains(layer->customProperty(QStringLiteral("paleoLayerId")).toString())) {
      if (auto *vector = qobject_cast<QgsVectorLayer *>(layer); vector && vector->isEditable()) {
        return true;
      }
    }
  }
  return false;
}

paleo::VoidResult snapshotConstraintsToGpkg(const QString &sourceUri,
                                            const QString &localGridCrsWkt,
                                            const QString &destPath) {
  const QVariantMap ctx{{QStringLiteral("operation"), QStringLiteral("snapshotConstraintsToGpkg")}};
  QgsVectorLayer layer(sourceUri, QStringLiteral("constraints"), QStringLiteral("ogr"));
  layer.setCrs(QgsCoordinateReferenceSystem::fromWkt(localGridCrsWkt));
  QString errorText;
  if (!MappingArtifactWriter::vectorSnapshot(&layer, destPath, &errorText))
    return paleo::VoidResult::error(QStringLiteral("mapping_io_failed"), errorText, ctx);
  return paleo::VoidResult::ok(paleo::Unit{});
}

BoundaryImportOutcome importAndSnapshotBoundary(const QString &path,
                                                const QString &localGridCrsWkt,
                                                const QString &destPath) {
  QgsVectorLayer source(path, QStringLiteral("boundary"), QStringLiteral("ogr"));
  if (!source.isValid()) return {BoundaryImportError::Unreadable, QString()};
  if (source.geometryType() != Qgis::GeometryType::Polygon)
    return {BoundaryImportError::NotPolygon, QString()};
  const QgsCoordinateReferenceSystem c = source.crs();
  const QgsCoordinateReferenceSystem local = QgsCoordinateReferenceSystem::fromWkt(localGridCrsWkt);
  const bool isProjectLocal =
      c == local || (c.isValid() && local.isValid() && c.toWkt() == local.toWkt());
  const bool isLocalGrid = c.isValid() && !c.isGeographic() &&
                           c.mapUnits() == Qgis::DistanceUnit::Meters &&
                           c.type() == Qgis::CrsType::Engineering;
  if (!isProjectLocal && !isLocalGrid) return {BoundaryImportError::BadCrs, QString()};
  QString errorText;
  if (!MappingArtifactWriter::vectorSnapshot(&source, destPath, &errorText))
    return {BoundaryImportError::SnapshotFailed, errorText};
  return {BoundaryImportError::None, QString()};
}

paleo::VoidResult styleAndRepaintBoundaryLayer(QgisLayerService *layers,
                                               const QString &layerId) {
  const QVariantMap ctx{{QStringLiteral("operation"), QStringLiteral("styleAndRepaintBoundaryLayer")}};
  QString errorText;
  auto *layer = layers ? qobject_cast<QgsVectorLayer *>(layers->instantiate(layerId, &errorText)) : nullptr;
  if (!layer)
    return paleo::VoidResult::error(QStringLiteral("mapping_layer_unavailable"), errorText, ctx);
  QgisStyleService::applyBoundaryLayerStyle(layer);
  layer->triggerRepaint();
  return paleo::VoidResult::ok(paleo::Unit{});
}

} // namespace paleo::qgis

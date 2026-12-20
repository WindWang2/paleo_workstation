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
    bool *topologyFailedOut,
    QString *error) {
  EditCopySourceInfo info;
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

bool snapshotAndSyncEditCopy(
    QgisLayerService *layers,
    const QString &sourceLayerId,
    const QString &destPath,
    const QVariantList &schema,
    const QVector<QPair<qint64, QString>> &sourceOrder,
    const QStringList &ambiguousSourceUids,
    QHash<qint64, qint64> *copyFidBySourceFidOut,
    QHash<QString, qint64> *copyFidBySourceUidOut,
    QString *error) {
  auto *layer = layers ? qobject_cast<QgsVectorLayer *>(layers->instantiate(sourceLayerId, error)) : nullptr;
  if (!layer) return false;
  if (!MappingArtifactWriter::vectorSnapshot(layer, destPath, error)) return false;
  QgsVectorLayer copy(destPath + QStringLiteral("|layername=features"),
                      QStringLiteral("copy"),
                      QStringLiteral("ogr"));
  if (!MappingFeatureIdentity::ensure(&copy, error)) return false;
  if (!MappingArtifactWriter::syncFaciesAttributes(&copy, schema, error)) return false;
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
  return true;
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

bool checkWorkingLayerTopology(QgisLayerService *layers,
                               const QString &layerId,
                               bool *emptyFeaturesOut,
                               QString *error) {
  if (emptyFeaturesOut) *emptyFeaturesOut = false;
  auto *layer = layers ? qobject_cast<QgsVectorLayer *>(layers->instantiate(layerId, error)) : nullptr;
  if (!layer) return false;
  if (!layer->featureCount()) {
    if (emptyFeaturesOut) *emptyFeaturesOut = true;
    return false;
  }
  return FaciesPartitionEditor::validate(layer, error);
}

bool inspectEditingVersionLayer(QgisLayerService *layers,
                                const QString &layerId,
                                EditingVersionLayerState *out,
                                QString *error) {
  if (!out) return false;
  *out = {};
  auto *layer = layers ? qobject_cast<QgsVectorLayer *>(layers->instantiate(layerId, error)) : nullptr;
  if (!layer) return false;
  out->valid = true;
  out->editable = layer->isEditable();
  if (out->editable) return true;
  if (!MappingFeatureIdentity::ensure(layer, error)) return false;
  if (!FaciesHierarchyRenderer::validateTopology(layer, error)) return false;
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
  return true;
}

bool finalizeEditingVersionLayer(QgisLayerService *layers,
                                 const QString &layerId,
                                 const QVariantList &schema,
                                 bool computeFootprint,
                                 QString *footprintOut,
                                 QString *revisionOut,
                                 QString *error) {
  auto *layer = layers ? qobject_cast<QgsVectorLayer *>(layers->instantiate(layerId, error)) : nullptr;
  if (!layer) return false;
  if (!MappingArtifactWriter::syncFaciesAttributes(layer, schema, error)) return false;
  if (computeFootprint && footprintOut) {
    *footprintOut = FaciesPartitionEditor::footprint(layer, error);
    if (footprintOut->isEmpty()) return false;
  }
  if (revisionOut) *revisionOut = MappingFeatureIdentity::layerRevision(layer);
  return true;
}

bool snapshotEditingVersionLayer(QgisLayerService *layers,
                                 const QString &layerId,
                                 const QString &destPath,
                                 QString *error) {
  auto *layer = layers ? qobject_cast<QgsVectorLayer *>(layers->instantiate(layerId, error)) : nullptr;
  if (!layer) return false;
  return MappingArtifactWriter::vectorSnapshot(layer, destPath, error);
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

bool snapshotConstraintsToGpkg(const QString &sourceUri,
                               const QString &localGridCrsWkt,
                               const QString &destPath,
                               QString *error) {
  QgsVectorLayer layer(sourceUri, QStringLiteral("constraints"), QStringLiteral("ogr"));
  layer.setCrs(QgsCoordinateReferenceSystem::fromWkt(localGridCrsWkt));
  return MappingArtifactWriter::vectorSnapshot(&layer, destPath, error);
}

BoundaryImportError importAndSnapshotBoundary(const QString &path,
                                              const QString &localGridCrsWkt,
                                              const QString &destPath,
                                              QString *error) {
  QgsVectorLayer source(path, QStringLiteral("boundary"), QStringLiteral("ogr"));
  if (!source.isValid()) return BoundaryImportError::Unreadable;
  if (source.geometryType() != Qgis::GeometryType::Polygon) return BoundaryImportError::NotPolygon;
  const QgsCoordinateReferenceSystem c = source.crs();
  const QgsCoordinateReferenceSystem local = QgsCoordinateReferenceSystem::fromWkt(localGridCrsWkt);
  const bool isProjectLocal =
      c == local || (c.isValid() && local.isValid() && c.toWkt() == local.toWkt());
  const bool isLocalGrid = c.isValid() && !c.isGeographic() &&
                           c.mapUnits() == Qgis::DistanceUnit::Meters &&
                           c.type() == Qgis::CrsType::Engineering;
  if (!isProjectLocal && !isLocalGrid) return BoundaryImportError::BadCrs;
  return MappingArtifactWriter::vectorSnapshot(&source, destPath, error)
             ? BoundaryImportError::None
             : BoundaryImportError::SnapshotFailed;
}

bool styleAndRepaintBoundaryLayer(QgisLayerService *layers,
                                  const QString &layerId,
                                  QString *error) {
  auto *layer = layers ? qobject_cast<QgsVectorLayer *>(layers->instantiate(layerId, error)) : nullptr;
  if (!layer) return false;
  QgisStyleService::applyBoundaryLayerStyle(layer);
  layer->triggerRepaint();
  return true;
}

} // namespace paleo::qgis

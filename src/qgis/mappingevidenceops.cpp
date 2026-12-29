// 层：QGIS 封装
#include "mappingevidenceops.h"

#include "composeattribution.h"
#include "domain/faciescatalog.h"
#include "domain/facieshierarchy.h"
#include "domain/interpretationevidence.h"
#include "domain/predictionevidence.h"
#include "evidencemapiface.h"
#include "mappingfeatureidentity.h"
#include "mappinglocalgrid.h"
#include "qgislayerservice.h"

#include <QJsonDocument>
#include <QMetaType>
#include <QObject>
#include <QSet>

#include <qgis.h>
#include <qgscoordinatereferencesystem.h>
#include <qgsfeature.h>
#include <qgsfeatureiterator.h>
#include <qgsfield.h>
#include <qgsgeometry.h>
#include <qgsmaplayer.h>
#include <qgsrectangle.h>
#include <qgsvectorlayer.h>

namespace paleo::qgis {

namespace {

QString featureAttr(const QgsFeature &f, const QString &name) {
  const int index = f.fields().indexOf(name);
  return index < 0 ? QString() : f.attribute(index).toString();
}

bool readEvidenceFields(const QgsFeature &f,
                        QVariantList *records,
                        QVariantMap *interpretation,
                        QString *error) {
  return paleo::evidence::decodeRecords(featureAttr(f, QStringLiteral("facies_evidence")), records, error) &&
         paleo::evidence::decodeInterpretation(featureAttr(f, QStringLiteral("paleo_interpretation")), interpretation, error);
}

QVariantMap makeTarget(const QgsFeature &f,
                       const QString &horizon,
                       const QString &versionId,
                       const QString &assetId,
                       const QVariant &faciesRaw) {
  return {
      {QStringLiteral("feature_uid"), MappingFeatureIdentity::uid(f)},
      {QStringLiteral("horizon"), horizon},
      {QStringLiteral("version_id"), versionId},
      {QStringLiteral("asset_id"), assetId},
      {QStringLiteral("geometry_hash"), MappingFeatureIdentity::geometryFingerprint(f)},
      {QStringLiteral("facies_code"), f.attribute(QStringLiteral("facies_code"))},
      {QStringLiteral("facies_schema_hash"), paleo::evidence::fingerprint(faciesRaw)},
  };
}

bool storeEvidence(QgsVectorLayer *v,
                   QgsFeatureId fid,
                   const QVariantList &records,
                   const QVariantMap &interpretation) {
  for (const auto &field : {"facies_evidence", "paleo_interpretation"}) {
    if (v->fields().indexOf(QLatin1String(field)) < 0 &&
        !v->addAttribute(QgsField(QLatin1String(field), QMetaType::Type::QString))) {
      return false;
    }
  }
  return v->changeAttributeValues(
      fid,
      {{v->fields().indexOf(QStringLiteral("facies_evidence")), paleo::evidence::encode(records)},
       {v->fields().indexOf(QStringLiteral("paleo_interpretation")), paleo::evidence::encode(interpretation)}});
}

QList<paleo::attribution::ResolvedInput> toAttributionInputs(const QList<ReplayInputSpec> &specs) {
  QList<paleo::attribution::ResolvedInput> out;
  out.reserve(specs.size());
  for (const auto &spec : specs) {
    paleo::attribution::ResolvedInput in;
    in.layerId = spec.layerId;
    in.versionId = spec.versionId;
    in.title = spec.title;
    in.assetId = spec.assetId;
    in.priority = spec.priority;
    in.continuous = spec.continuous;
    in.raster = spec.raster;
    in.catalogMissing = spec.catalogMissing;
    in.missing = spec.missing;
    in.missingReason = spec.missingReason;
    if (spec.hold) {
      auto *raw = qobject_cast<QgsMapLayer *>(spec.hold.get());
      if (raw) {
        in.hold = std::shared_ptr<QgsMapLayer>(spec.hold, raw);
        in.layer = raw;
      }
    }
    out << in;
  }
  return out;
}

void fillSnapshotCommon(const QgsVectorLayer *layer,
                        const QgsFeature &f,
                        const QString &horizon,
                        const QString &versionId,
                        const QString &assetId,
                        const QVariant &faciesRaw,
                        EvidenceFeatureSnapshot *out) {
  out->featureValid = true;
  out->fid = f.id();
  out->uid = MappingFeatureIdentity::uid(f);
  out->geometryHash = MappingFeatureIdentity::geometryFingerprint(f);
  out->faciesCode = f.attribute(QStringLiteral("facies_code")).toInt();
  out->hasGeometry = f.hasGeometry();
  out->isPolygon = f.hasGeometry() && f.geometry().type() == Qgis::GeometryType::Polygon;
  out->reviewFlag = f.fields().indexOf(MappingFeatureIdentity::ReviewField) >= 0 &&
                    f.attribute(MappingFeatureIdentity::ReviewField).toBool();
  if (f.hasGeometry()) {
    out->geometryWkb = f.geometry().asWkb();
    if (layer->crs().isValid() && layer->crs().mapUnits() == Qgis::DistanceUnit::Meters) {
      out->isMeterCrs = true;
      out->areaSqm = f.geometry().area();
    }
  }
  out->crsWkt = layer->crs().toWkt();
  out->acceptsLocalGrid = paleo::qgis::acceptsLocalGrid(layer->crs());
  out->identity = makeTarget(f, horizon, versionId, assetId, faciesRaw);
  readEvidenceFields(f, &out->records, &out->interpretation, &out->readError);
}

} // namespace

QVariantList collectEvidenceList(QgisLayerService *layers,
                                 const QString &layerId,
                                 const QList<qint64> &ids,
                                 const QString &horizon,
                                 const QString &versionId,
                                 const QString &assetId,
                                 const QVariantList &schema,
                                 const QVariant &faciesRaw) {
  QVariantList result;
  auto *v = layers ? qobject_cast<QgsVectorLayer *>(layers->layer(layerId)) : nullptr;
  if (!v) return result;
  int count = 0;
  for (auto fid : ids) {
    if (++count > 100) break;
    const auto f = v->getFeature(fid);
    QVariantList records;
    QVariantMap interpretation;
    QString error;
    if (!readEvidenceFields(f, &records, &interpretation, &error)) {
      result << QVariantMap{{QStringLiteral("id"), QStringLiteral("corrupt:") + QString::number(fid)},
                            {QStringLiteral("feature_id"), fid},
                            {QStringLiteral("text"), error},
                            {QStringLiteral("quality_error"), true},
                            {QStringLiteral("needs_review"), true}};
      continue;
    }
    const auto tgt = makeTarget(f, horizon, versionId, assetId, faciesRaw);
    for (const auto &entry : records) {
      auto row = entry.toMap();
      if (row.value(QStringLiteral("unlinked")).toBool()) continue;
      row.insert(QStringLiteral("feature_id"), fid);
      row.insert(QStringLiteral("feature_uid"), MappingFeatureIdentity::uid(f));
      const auto current = FaciesHierarchy::key(
          FaciesCatalog::find(schema, f.attribute(QStringLiteral("facies_code"))),
          row.value(QStringLiteral("level")).toString());
      const auto findings = paleo::evidence::check({row}, interpretation, tgt);
      row.insert(QStringLiteral("quality"), findings);
      row.insert(QStringLiteral("needs_review"),
                 (!row.value(QStringLiteral("category_key")).toString().isEmpty() &&
                  row.value(QStringLiteral("category_key")).toString() != current) ||
                     !findings.isEmpty() ||
                     (f.fields().indexOf(MappingFeatureIdentity::ReviewField) >= 0 &&
                      f.attribute(MappingFeatureIdentity::ReviewField).toBool()));
      row.insert(QStringLiteral("interpretation_id"), interpretation.value(QStringLiteral("id")));
      row.insert(QStringLiteral("assertion_id"), interpretation.value(QStringLiteral("assertion_id")));
      row.insert(QStringLiteral("interpretation_revision"),
                 interpretation.value(QStringLiteral("revision"), 0));
      row.insert(QStringLiteral("interpretation_status"),
                 interpretation.value(QStringLiteral("status"), QStringLiteral("Proposed")));
      result << row;
    }
  }
  return result;
}

EvidenceFeatureSnapshot readEvidenceFeatureSnapshot(QgisLayerService *layers,
                                                    const QString &layerId,
                                                    qint64 fid,
                                                    const QString &horizon,
                                                    const QString &versionId,
                                                    const QString &assetId,
                                                    const QVariant &faciesRaw,
                                                    bool instantiateIfNeeded) {
  EvidenceFeatureSnapshot out;
  auto *layer = layers ? qobject_cast<QgsVectorLayer *>(
                             instantiateIfNeeded ? layers->instantiate(layerId, &out.readError)
                                                 : layers->layer(layerId))
                       : nullptr;
  if (!layer) return out;
  out.layerLoaded = true;
  out.readOnly = layer->readOnly();
  out.editable = layer->isEditable();
  const auto f = layer->getFeature(fid);
  if (!f.isValid()) return out;
  fillSnapshotCommon(layer, f, horizon, versionId, assetId, faciesRaw, &out);
  return out;
}

QVariantList filterWellsInsidePolygonWkb(const QByteArray &polygonWkb,
                                         const QList<WellSurfacePoint> &wells,
                                         int limit,
                                         bool *truncatedOut) {
  if (truncatedOut) *truncatedOut = false;
  QVariantList out;
  QgsGeometry geom;
  geom.fromWkb(polygonWkb);
  if (geom.isEmpty() || limit <= 0) return out;
  const QgsRectangle bbox = geom.boundingBox();
  for (const auto &w : wells) {
    if (!bbox.contains(w.x, w.y) || !geom.contains(w.x, w.y)) continue;
    if (out.size() >= limit) {
      if (truncatedOut) *truncatedOut = true;
      break;
    }
    out << QVariantMap{{QStringLiteral("entity_id"), w.entityId},
                       {QStringLiteral("well_name"), w.wellName},
                       {QStringLiteral("x"), w.x},
                       {QStringLiteral("y"), w.y}};
  }
  return out;
}

paleo::Result<QVariantMap> replayFrozenComposePolygon(const QByteArray &polygonWkb,
                                                      int faciesCode,
                                                      const QList<ReplayInputSpec> &inputs,
                                                      const QVariantMap &composedExtra) {
  const auto facies = composedExtra.value(QStringLiteral("facies")).toList();
  QList<double> thresholds;
  for (const auto &t : composedExtra.value(QStringLiteral("thresholds")).toList()) {
    thresholds << t.toDouble();
  }
  const auto grid = paleo::attribution::frozenGridFromExtra(composedExtra);
  paleo::attribution::ReplayRequest request;
  request.polygon.fromWkb(polygonWkb);
  request.faciesCode = faciesCode;
  QString errorText;
  auto out = paleo::attribution::replay(toAttributionInputs(inputs), facies, thresholds,
                                        request, &errorText, grid);
  if (!errorText.isEmpty()) {
    return paleo::Result<QVariantMap>::error(
        QStringLiteral("mapping_operation_failed"), errorText,
        QVariantMap{{QStringLiteral("operation"), QStringLiteral("replayFrozenComposePolygon")}});
  }
  return paleo::Result<QVariantMap>::ok(out);
}

paleo::Result<QVariantMap> replayFrozenComposePoint(const QPointF &point,
                                                    int faciesCode,
                                                    const QList<ReplayInputSpec> &inputs,
                                                    const QVariantMap &composedExtra) {
  const auto facies = composedExtra.value(QStringLiteral("facies")).toList();
  QList<double> thresholds;
  for (const auto &t : composedExtra.value(QStringLiteral("thresholds")).toList()) {
    thresholds << t.toDouble();
  }
  const auto grid = paleo::attribution::frozenGridFromExtra(composedExtra);
  paleo::attribution::ReplayRequest request;
  request.usePoint = true;
  request.point = point;
  request.faciesCode = faciesCode;
  QString errorText;
  auto out = paleo::attribution::replay(toAttributionInputs(inputs), facies, thresholds,
                                        request, &errorText, grid);
  if (!errorText.isEmpty()) {
    return paleo::Result<QVariantMap>::error(
        QStringLiteral("mapping_operation_failed"), errorText,
        QVariantMap{{QStringLiteral("operation"), QStringLiteral("replayFrozenComposePoint")}});
  }
  return paleo::Result<QVariantMap>::ok(out);
}

bool isLayerReadOnlyAlias(QgisLayerService *layers, const QString &layerId) {
  auto *candidate = layers ? layers->layer(layerId) : nullptr;
  if (!candidate) return false;
  auto *vector = qobject_cast<QgsVectorLayer *>(candidate);
  return !vector || vector->readOnly();
}

QVariantMap queryEvidenceSpatialCandidates(QgisLayerService *layers,
                                           const QString &sourceLayer,
                                           bool exactMode,
                                           const QVariantMap &spatialTarget,
                                           const QString &pinnedUid,
                                           int limit,
                                           QObject *cachedAdapter,
                                           QObject **createdAdapterOut,
                                           QObject *adapterOwner) {
  if (createdAdapterOut) *createdAdapterOut = nullptr;
  auto *loaded = layers ? layers->layer(sourceLayer) : nullptr;
  if (!loaded) return {};
  if (exactMode) {
    std::unique_ptr<EvidenceMapPresenter> exact(createEvidenceMapPresenter(nullptr));
    return exact->spatialCandidatesForLayer(loaded, spatialTarget, pinnedUid, limit);
  }
  auto *adapter = qobject_cast<EvidenceMapPresenter *>(cachedAdapter);
  if (!adapter) {
    adapter = createEvidenceMapPresenter(nullptr, adapterOwner);
    if (createdAdapterOut) *createdAdapterOut = adapter;
  }
  adapter->bindLayerObject(qobject_cast<QgsVectorLayer *>(loaded));
  return adapter->spatialCandidatesForLayer(loaded, spatialTarget, pinnedUid, limit);
}

paleo::Result<QVariantMap> queryUnsavedEvidenceSpatialCandidates(QgisLayerService *layers,
                                                                 const QString &sourceLayer,
                                                                 const QVariantMap &spatialTarget,
                                                                 const QString &pinnedUid) {
  QString errorText;
  auto *source = layers ? layers->instantiate(sourceLayer, &errorText) : nullptr;
  if (!source) {
    return paleo::Result<QVariantMap>::error(
        QStringLiteral("mapping_layer_unavailable"), errorText,
        QVariantMap{{QStringLiteral("operation"), QStringLiteral("queryUnsavedEvidenceSpatialCandidates")}});
  }
  std::unique_ptr<EvidenceMapPresenter> locator(createEvidenceMapPresenter(nullptr));
  return paleo::Result<QVariantMap>::ok(locator->spatialCandidatesForLayer(source, spatialTarget, pinnedUid, 1));
}
paleo::VoidResult inspectEditableEvidenceLayer(QgisLayerService *layers,
                                               const QString &layerId,
                                               bool *readOnlyOut) {
  QString errorText;
  auto *v = layers ? qobject_cast<QgsVectorLayer *>(layers->instantiate(layerId, &errorText)) : nullptr;
  if (!v) {
    return paleo::VoidResult::error(
        QStringLiteral("mapping_layer_unavailable"), errorText,
        QVariantMap{{QStringLiteral("operation"), QStringLiteral("inspectEditableEvidenceLayer")}});
  }
  if (readOnlyOut) *readOnlyOut = v->readOnly();
  return paleo::VoidResult::ok(paleo::Unit{});
}
paleo::VoidResult applyEvidenceRevisions(
    QgisLayerService *layers,
    const QString &layerId,
    const QVector<QPair<qint64, QPair<QVariantList, QVariantMap>>> &revisions,
    const QString &commandLabel) {
  const QVariantMap ctx{{QStringLiteral("operation"), QStringLiteral("applyEvidenceRevisions")}};
  QString errorText;
  auto *v = layers ? qobject_cast<QgsVectorLayer *>(layers->instantiate(layerId, &errorText)) : nullptr;
  if (!v) {
    return paleo::VoidResult::error(QStringLiteral("mapping_layer_unavailable"), errorText, ctx);
  }
  const bool ownEditing = !v->isEditable();
  if (ownEditing && !v->startEditing()) {
    return paleo::VoidResult::error(QStringLiteral("mapping_edit_failed"), QObject::tr("无法开始编辑"), ctx);
  }
  v->beginEditCommand(commandLabel);
  for (const auto &row : revisions) {
    if (!storeEvidence(v, row.first, row.second.first, row.second.second)) {
      v->destroyEditCommand();
      if (ownEditing) v->rollBack();
      return paleo::VoidResult::error(QStringLiteral("mapping_edit_failed"), QObject::tr("证据修订失败，本次修改已撤销"), ctx);
    }
  }
  v->endEditCommand();
  return paleo::VoidResult::ok(paleo::Unit{});
}
bool writeSingleEvidenceRevision(QgisLayerService *layers,
                                 const QString &layerId,
                                 qint64 fid,
                                 const QVariantList &records,
                                 const QVariantMap &interpretation) {
  auto *v = layers ? qobject_cast<QgsVectorLayer *>(layers->layer(layerId)) : nullptr;
  return v && storeEvidence(v, fid, records, interpretation);
}

paleo::VoidResult syncSpatialInterpretationFeature(
    QgisLayerService *layers,
    const QString &layerId,
    qint64 fid,
    const QString &kind,
    const QVariantMap &faciesAttrs,
    bool clearQuantitative,
    QVariantMap *beforeOut,
    QVariantList *parentUidsOut,
    QVariantList *observerChangesOut,
    bool *hasObserverOut) {
  const QVariantMap ctx{{QStringLiteral("operation"), QStringLiteral("syncSpatialInterpretationFeature")}};
  if (hasObserverOut) *hasObserverOut = false;
  auto *v = layers ? qobject_cast<QgsVectorLayer *>(layers->layer(layerId)) : nullptr;
  if (!v) {
    return paleo::VoidResult::error(QStringLiteral("mapping_layer_unavailable"), QString(), ctx);
  }
  const auto f = v->getFeature(fid);
  if (!f.isValid()) {
    return paleo::VoidResult::error(QStringLiteral("mapping_invalid_argument"), QString(), ctx);
  }
  if (clearQuantitative) {
    for (auto a = faciesAttrs.cbegin(); a != faciesAttrs.cend(); ++a) {
      if (const int index = v->fields().indexOf(a.key()); index >= 0) {
        if (!v->changeAttributeValue(fid, index, a.value())) {
          return paleo::VoidResult::error(QStringLiteral("mapping_edit_failed"), QObject::tr("无法同步三级相属性"), ctx);
        }
      }
    }
    for (const auto &field : {"value_min", "value_max", "confidence", "probability"}) {
      if (const int index = v->fields().indexOf(QLatin1String(field)); index >= 0) {
        if (!v->changeAttributeValue(fid, index, QVariant())) {
          return paleo::VoidResult::error(QStringLiteral("mapping_edit_failed"), QObject::tr("无法清除失效的定量属性"), ctx);
        }
      }
    }
  }
  const auto *observer = MappingFeatureIdentity::Observer::of(v);
  if (observer) {
    if (hasObserverOut) *hasObserverOut = true;
    if (beforeOut) *beforeOut = observer->editBefore(fid);
    if (kind == QLatin1String("geometry")) {
      const auto beforeGeometry =
          QgsGeometry::fromWkt(observer->editBefore(fid).value(QStringLiteral("geometry")).toString());
      if (!beforeGeometry.isEmpty() && !beforeGeometry.isGeosEqual(f.geometry())) {
        for (const auto &field : {"confidence", "probability", "boundary_kind", "transition_width"}) {
          if (const int index = v->fields().indexOf(QLatin1String(field)); index >= 0) {
            if (!v->changeAttributeValue(fid, index, QVariant())) {
              return paleo::VoidResult::error(QStringLiteral("mapping_edit_failed"), QObject::tr("无法清除几何修改前的置信度"), ctx);
            }
          }
        }
      }
    }
    if ((kind == QLatin1String("merge") || kind == QLatin1String("overlay") || kind == QLatin1String("split"))) {
      if (parentUidsOut) {
        *parentUidsOut = QJsonDocument::fromJson(
                             f.attribute(MappingFeatureIdentity::ParentsField).toString().toUtf8())
                             .toVariant()
                             .toList();
      }
      if (observerChangesOut) *observerChangesOut = observer->changes();
    }
  }
  return paleo::VoidResult::ok(paleo::Unit{});
}
void readEditingVersionLayerState(QgisLayerService *layers,
                                  const QString &layerId,
                                  bool *editableOut,
                                  bool *modifiedOut,
                                  bool *observerUnpublishedOut) {
  auto *layer = layers ? qobject_cast<QgsVectorLayer *>(layers->layer(layerId)) : nullptr;
  if (!layer) return;
  if (editableOut) *editableOut = layer->isEditable();
  if (modifiedOut) *modifiedOut = layer->isModified();
  if (observerUnpublishedOut) {
    const auto *observer = MappingFeatureIdentity::Observer::of(layer);
    *observerUnpublishedOut = observer && observer->hasUnpublishedChanges();
  }
}

bool captureExplanationFeatureSnapshot(QgisLayerService *layers,
                                       const QString &layerId,
                                       const QString &featureUid,
                                       qint64 *featureCountOut,
                                       bool *featureFoundOut,
                                       EvidenceFeatureSnapshot *snapOut) {
  if (featureCountOut) *featureCountOut = 0;
  if (featureFoundOut) *featureFoundOut = false;
  auto *layer = layers ? qobject_cast<QgsVectorLayer *>(layers->layer(layerId)) : nullptr;
  if (!layer) return false;
  if (featureCountOut) *featureCountOut = layer->featureCount();
  if (featureUid.isEmpty()) return true;
  const auto feature = MappingFeatureIdentity::find(layer, featureUid);
  if (!feature.isValid()) return true;
  if (featureFoundOut) *featureFoundOut = true;
  if (snapOut) fillSnapshotCommon(layer, feature, {}, {}, {}, {}, snapOut);
  return true;
}

bool explanationFeatureMatches(QgisLayerService *layers,
                               const QString &layerId,
                               const QString &featureUid,
                               const QString &expectedHash,
                               int expectedCode) {
  auto *layer = layers ? qobject_cast<QgsVectorLayer *>(layers->layer(layerId)) : nullptr;
  if (!layer) return false;
  const auto feature = MappingFeatureIdentity::find(layer, featureUid);
  return feature.isValid() &&
         MappingFeatureIdentity::geometryFingerprint(feature) == expectedHash &&
         feature.attribute(QStringLiteral("facies_code")).toInt() == expectedCode;
}

QStringList materializePendingExplanationsOnLayer(
    QObject *layerObj,
    const QHash<QString, QVariantMap> &entries,
    const QString &horizon,
    const QString &versionId,
    const QString &assetId,
    const QVariant &faciesRaw,
    const QVariantList &schema,
    const QString &actorId,
    const std::function<QString(bool, const QString &)> &titleFor,
    const QString &defaultReason) {
  QStringList pendingUids;
  auto *layer = qobject_cast<QgsVectorLayer *>(layerObj);
  if (!layer || !layer->isEditable() || entries.isEmpty()) return pendingUids;
  auto it = layer->getFeatures();
  QgsFeature feature;
  while (it.nextFeature(feature)) {
    const auto uid = MappingFeatureIdentity::uid(feature);
    if (uid.isEmpty() || !entries.contains(uid)) continue;
    auto generated = entries.value(uid);
    if (generated.value(QStringLiteral("materialized")).toBool() ||
        generated.value(QStringLiteral("pending_adoption")).toBool()) {
      continue;
    }
    if (generated.value(QStringLiteral("geometry_hash")).toString() !=
            MappingFeatureIdentity::geometryFingerprint(feature) ||
        generated.value(QStringLiteral("facies_code")).toInt() !=
            feature.attribute(QStringLiteral("facies_code")).toInt()) {
      continue;
    }
    QVariantList records;
    QVariantMap interpretation;
    QString err;
    if (!readEvidenceFields(feature, &records, &interpretation, &err) ||
        interpretation.value(QStringLiteral("status")) == QLatin1String("Confirmed")) {
      continue;
    }
    const QString autoId = QStringLiteral("auto:") + generated.value(QStringLiteral("request_id")).toString();
    bool exists = false;
    for (const auto &entry : records) {
      if (entry.toMap().value(QStringLiteral("id")).toString() == autoId) {
        exists = true;
        break;
      }
    }
    if (exists) {
      pendingUids << uid;
      continue;
    }
    const bool ai = generated.value(QStringLiteral("ai_generated")).toBool();
    const QString model = generated.value(QStringLiteral("model")).toString();
    const auto category = FaciesCatalog::find(schema, feature.attribute(QStringLiteral("facies_code")));
    QVariantMap link{
        {QStringLiteral("id"), autoId},
        {QStringLiteral("evidence_id"), autoId},
        {QStringLiteral("text"), generated.value(QStringLiteral("text"))},
        {QStringLiteral("role"), QStringLiteral("REFERENCES")},
        {QStringLiteral("type"), QStringLiteral("computation")},
        {QStringLiteral("origin"), ai ? QStringLiteral("ai_auto_explanation") : QStringLiteral("auto_explanation")},
        {QStringLiteral("generator"), generated.value(QStringLiteral("generator"))},
        {QStringLiteral("model"), model},
        {QStringLiteral("source_title"), titleFor ? titleFor(ai, model) : QString()},
        {QStringLiteral("auto_generated"), true},
        {QStringLiteral("ai_generated"), ai},
        {QStringLiteral("level"), QStringLiteral("micro_facies")},
        {QStringLiteral("category_path"), FaciesHierarchy::path(category).join(QStringLiteral(" / "))},
        {QStringLiteral("category_key"), FaciesHierarchy::key(category, QStringLiteral("micro_facies"))},
    };
    const QString rawReason = generated.value(QStringLiteral("reason")).toString().trimmed();
    const QString reason = rawReason.isEmpty() ? defaultReason : rawReason;
    paleo::evidence::Revision next;
    if (paleo::evidence::revise(records, interpretation,
                                makeTarget(feature, horizon, versionId, assetId, faciesRaw),
                                QStringLiteral("link"), link, actorId, reason,
                                interpretation.value(QStringLiteral("revision"), 0).toULongLong(),
                                &next, &err) &&
        storeEvidence(layer, feature.id(), next.records, next.interpretation)) {
      pendingUids << uid;
    }
  }
  return pendingUids;
}

} // namespace paleo::qgis

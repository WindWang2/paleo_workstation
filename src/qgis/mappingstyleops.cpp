// 层：QGIS 封装
#include "mappingstyleops.h"

#include "catalog/datacatalog.h"
#include "domain/facieshierarchy.h"
#include "domain/interpretationevidence.h"
#include "domain/seismicclusterproduct.h"
#include "facieshierarchyrenderer.h"
#include "faciespartitioneditor.h"
#include "faciespartitionstate.h"
#include "factorstylewriter.h"
#include "mappingartifactwriter.h"
#include "mappingfeatureidentity.h"
#include "mapversionlayerops.h"
#include "qgislayerservice.h"
#include "qgisprojectservice.h"
#include "qgisstyleservice.h"
#include "samplepointstyle.h"
#include "wellattributestore.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QMetaObject>
#include <QObject>
#include <QPointer>
#include <QSet>
#include <cmath>

#include <qgis.h>
#include <qgseditorwidgetsetup.h>
#include <qgsfeature.h>
#include <qgsfeaturerequest.h>
#include <qgsmaplayer.h>
#include <qgsproject.h>
#include <qgsrasterlayer.h>
#include <qgsvectorlayer.h>

namespace paleo::qgis {

namespace {

void rememberNativeFailure(QgsVectorLayer *layer, const QString &target, const QString &error) {
  auto failures = FaciesPartitionState::evidenceFailures(layer);
  if (error.isEmpty()) failures.remove(target);
  else failures.insert(target, error);
  FaciesPartitionState::setEvidenceFailures(layer, failures);
  const auto reason = failures.isEmpty() ? QString() : failures.cbegin().value().toString();
  FaciesPartitionState::setEvidenceFailure(layer, reason);
  layer->setAllowCommit(failures.isEmpty());
}

bool validWorkingEvidence(QgsVectorLayer *layer,
                          const QString &horizon,
                          const DataCatalog *catalog,
                          QString *error) {
  if (paleo::qgis::isEvidenceCommitProofValid(layer, horizon, catalog)) return true;
  QSet<QString> identities;
  QgsFeatureRequest request;
  QgsAttributeList attributes;
  for (const auto &field : {MappingFeatureIdentity::UidField,
                            QStringLiteral("facies_evidence"),
                            QStringLiteral("paleo_interpretation")}) {
    if (const int index = layer->fields().indexOf(field); index >= 0) attributes << index;
  }
  request.setSubsetOfAttributes(attributes);
  request.setFlags(Qgis::FeatureRequestFlag::NoGeometry);
  auto features = layer->getFeatures(request);
  QgsFeature feature;
  while (features.nextFeature(feature)) {
    const auto identity = MappingFeatureIdentity::uid(feature);
    if (identity.isEmpty() || identities.contains(identity)) {
      if (error) *error = QObject::tr("图元身份缺失或重复，不能提交；请修复工作副本或撤销修改");
      return false;
    }
    identities.insert(identity);
    QVariantList records;
    QVariantMap interpretation;
    if (layer->fields().indexOf(QStringLiteral("facies_evidence")) >= 0 &&
        !paleo::evidence::decodeRecords(feature.attribute(QStringLiteral("facies_evidence")).toString(),
                                        &records, error)) {
      return false;
    }
    if (layer->fields().indexOf(QStringLiteral("paleo_interpretation")) >= 0 &&
        !paleo::evidence::decodeInterpretation(
            feature.attribute(QStringLiteral("paleo_interpretation")).toString(),
            &interpretation, error)) {
      return false;
    }
    if (!interpretation.isEmpty() &&
        (interpretation.value(QStringLiteral("feature_uid")).toString() != identity ||
         interpretation.value(QStringLiteral("horizon")).toString() != horizon)) {
      if (error) *error = QObject::tr("解释身份或层位与图元不一致，不能提交");
      return false;
    }
    for (const auto &entry : records) {
      const auto row = entry.toMap();
      if (!row.value(QStringLiteral("feature_uid")).toString().isEmpty() &&
          row.value(QStringLiteral("feature_uid")).toString() != identity) {
        if (error) *error = QObject::tr("证据关联指向其他图元，不能提交");
        return false;
      }
      if (catalog && !row.value(QStringLiteral("unlinked"), row.value(QStringLiteral("tombstone"), false)).toBool()) {
        const auto source = row.value(QStringLiteral("source_version")).toString();
        if (!source.isEmpty() && catalog->versionById(source).id.isEmpty()) {
          if (error) *error = QObject::tr("证据来源版本不存在：%1").arg(source);
          return false;
        }
      }
    }
    const QVariantMap target{{QStringLiteral("horizon"), horizon}, {QStringLiteral("feature_uid"), identity}};
    for (const auto &finding : paleo::evidence::check(records, interpretation, target)) {
      if (finding.toMap().value(QStringLiteral("severity")).toString() == QStringLiteral("Blocking")) {
        if (error) *error = finding.toMap().value(QStringLiteral("message")).toString();
        return false;
      }
    }
  }
  return true;
}

void attachDraftLayerHooks(
    QgisLayerService *layers,
    QgsVectorLayer *vector,
    const QString &layerId,
    const QString &horizon,
    const DataCatalog *catalog,
    QObject *owner,
    const MappingLayerStyleHooks &hooks) {
  if (!owner || !layerId.startsWith(QLatin1String("draft."))) return;
  if (vector->fields().indexOf(MappingFeatureIdentity::UidField) >= 0) {
    QString identityError;
    if (auto *observer = MappingFeatureIdentity::Observer::attach(vector, &identityError)) {
      if (FaciesPartitionState::workbenchBinding(observer) != owner) {
        FaciesPartitionState::setWorkbenchBinding(observer, owner);
        const QPointer<QgsVectorLayer> safeVector(vector);
        QObject::connect(observer, &MappingFeatureIdentity::Observer::editHistoryChanged,
                         owner, [hooks] { if (hooks.refreshLastExplanation) hooks.refreshLastExplanation(); },
                         Qt::QueuedConnection);
        QObject::connect(owner, &QObject::destroyed, observer, [observer] {
          FaciesPartitionState::setWorkbenchBinding(observer, nullptr);
        });
        QObject::connect(observer, &MappingFeatureIdentity::Observer::publicationStateChanged,
                         owner, [hooks] { if (hooks.emitDisplayChanged) hooks.emitDisplayChanged(); });
        QObject::connect(observer, &MappingFeatureIdentity::Observer::businessEdit, owner,
                         [safeVector, hooks](qint64 fid, const QString &kind) {
                           if (!safeVector) return;
                           QString error;
                           if (hooks.recordSpatialEdit && !hooks.recordSpatialEdit(fid, kind, &error)) {
                             rememberNativeFailure(safeVector, QStringLiteral("feature:") + QString::number(fid), error);
                             if (hooks.emitError) hooks.emitError(error);
                           } else {
                             rememberNativeFailure(safeVector, QStringLiteral("feature:") + QString::number(fid), {});
                           }
                         });
        QObject::connect(observer, &MappingFeatureIdentity::Observer::failed, owner,
                         [safeVector, hooks](const QString &reason) {
                           if (safeVector) rememberNativeFailure(safeVector, QStringLiteral("observer"), reason);
                           if (hooks.emitError) hooks.emitError(reason);
                         });
        const QPointer<const DataCatalog> safeCatalog(catalog);
        QObject::connect(vector, &QgsVectorLayer::afterRollBack, owner,
                         [safeVector, horizon, safeCatalog] {
                           if (!safeVector) return;
                           QString error;
                           const bool valid = validWorkingEvidence(safeVector, horizon, safeCatalog.data(), &error);
                           FaciesPartitionState::setEvidenceFailures(safeVector, {});
                           FaciesPartitionState::setEvidenceFailure(safeVector, {});
                           if (!valid) rememberNativeFailure(safeVector, QStringLiteral("rollback"), error);
                           else safeVector->setAllowCommit(true);
                         });
      }
    } else {
      vector->setAllowCommit(false);
      if (hooks.emitError) hooks.emitError(identityError);
    }
  }
  if (!vector->property("faciesSyncAttached").toBool()) {
    vector->setProperty("faciesSyncAttached", true);
    FaciesPartitionState::setRequireTopology(vector,
                                             vector->geometryType() == Qgis::GeometryType::Polygon);
    QObject::connect(vector, &QgsVectorLayer::editCommandEnded, owner, [hooks] {
      if (hooks.restyle) hooks.restyle();
      if (hooks.emitDisplayChanged) hooks.emitDisplayChanged();
    });
    QObject::connect(vector, &QgsVectorLayer::afterCommitChanges, owner, [vector, hooks] {
      if (hooks.confirmMaterializedExplanations) hooks.confirmMaterializedExplanations();
      vector->setProperty("paleoEditSaveReservation", {});
    });
    QObject::connect(vector, &QgsVectorLayer::afterRollBack, owner, [vector, hooks] {
      if (hooks.abortPendingMaterializedExplanations) hooks.abortPendingMaterializedExplanations();
      if (hooks.discardEditSaveReservation) {
        hooks.discardEditSaveReservation(vector->property("paleoEditSaveReservation").toString());
      }
      vector->setProperty("paleoEditSaveReservation", {});
      if (hooks.restyle) hooks.restyle();
      if (hooks.emitDisplayChanged) hooks.emitDisplayChanged();
    });
    const QPointer<QgisLayerService> safeLayers(layers);
    FaciesHierarchyRenderer::watchUndo(vector, owner, [safeLayers, layerId, hooks] {
      if (auto *current = safeLayers ? qobject_cast<QgsVectorLayer *>(safeLayers->layer(layerId)) : nullptr) {
        if (FaciesPartitionState::commitRejected(current) &&
            FaciesPartitionState::evidenceFailure(current).isEmpty() &&
            FaciesHierarchyRenderer::validateTopology(current, nullptr)) {
          FaciesPartitionState::setCommitRejected(current, false);
          current->setAllowCommit(true);
        }
        if (hooks.restyle) hooks.restyle();
        if (hooks.emitDisplayChanged) hooks.emitDisplayChanged();
      }
    });
    const QPointer<const DataCatalog> safeCatalog(catalog);
    QObject::connect(vector, &QgsVectorLayer::beforeCommitChanges, owner,
                     [vector, layerId, horizon, safeCatalog, hooks] {
                       const auto currentExtra = hooks.currentVersionExtra ? hooks.currentVersionExtra() : QVariantMap();
                       const auto schema = currentExtra.value(QStringLiteral("facies")).toList();
                       const bool hadLayerEdits = vector->isModified();
                       const bool previouslyAllowed = vector->allowCommit();
                       QString error = FaciesPartitionState::evidenceFailure(vector);
                       const bool evidenceOk = previouslyAllowed && error.isEmpty() &&
                                               validWorkingEvidence(vector, horizon, safeCatalog.data(), &error);
                       const bool topologyOk = evidenceOk && FaciesHierarchyRenderer::validateTopology(vector, &error);
                       if (evidenceOk) FaciesPartitionState::setCommitRejected(vector, !topologyOk);
                       const bool synced = topologyOk &&
                                           MappingArtifactWriter::syncFaciesAttributes(vector, schema, &error);
                       if (synced) {
                         if (hooks.materializePendingExplanations) hooks.materializePendingExplanations(vector, layerId);
                       } else {
                         if (hooks.abortPendingMaterializedExplanations) hooks.abortPendingMaterializedExplanations();
                       }
                       bool ok = synced && validWorkingEvidence(vector, horizon, safeCatalog.data(), &error);
                       vector->setProperty("paleoEditSaveError", {});
                       if (ok && hadLayerEdits) {
                         QString token;
                         ok = hooks.reserveEditSave ? hooks.reserveEditSave(&token) : true;
                         if (!token.isEmpty()) vector->setProperty("paleoEditSaveReservation", token);
                         if (!ok) {
                           error = QObject::tr("无法写入版本登记记录，图层修改保留在编辑缓冲区。请恢复工程目录的写入权限后重试。");
                           vector->setProperty("paleoEditSaveError", error);
                           QMetaObject::invokeMethod(vector, [vector] {
                             if (vector->isEditable() && vector->property("paleoEditSaveError").isValid() &&
                                 FaciesPartitionState::evidenceFailure(vector).isEmpty() &&
                                 !FaciesPartitionState::commitRejected(vector)) {
                               vector->setAllowCommit(true);
                             }
                           }, Qt::QueuedConnection);
                         }
                       }
                       vector->setAllowCommit(ok && vector->allowCommit());
                       if (!ok && hooks.abortPendingMaterializedExplanations) {
                         hooks.abortPendingMaterializedExplanations();
                       }
                       if (!ok && error.isEmpty()) {
                         error = QObject::tr("图层提交已被证据或图元身份校验拒绝，请修复或撤销修改");
                       }
                       if (!ok && hooks.emitError) hooks.emitError(error);
                     });
  }
}

} // namespace

void renameLayerIfMatching(QgisLayerService *layers,
                           const QString &layerId,
                           const QString &legacyTitle,
                           const QString &newTitle) {
  if (!layers) return;
  if (auto *layer = layers->layer(layerId); layer && layer->name() == legacyTitle && legacyTitle != newTitle) {
    layer->setName(newTitle);
  }
}

paleo::VoidResult checkLayerExtentCellBudget(QgisLayerService *layers,
                                             const QString &layerId,
                                             double cellSize,
                                             bool *overBudgetOut) {
  if (overBudgetOut) *overBudgetOut = false;
  QString errorText;
  auto *samples = layers ? layers->instantiate(layerId, &errorText) : nullptr;
  if (!samples) {
    return paleo::VoidResult::error(
        QStringLiteral("mapping_layer_unavailable"), errorText,
        QVariantMap{{QStringLiteral("operation"), QStringLiteral("checkLayerExtentCellBudget")}});
  }
  const auto extent = samples->extent();
  const bool overBudget =
      !std::isfinite(cellSize) || cellSize <= 0 ||
      std::ceil(std::max(extent.width() * 1.2, cellSize * 2) / cellSize) *
              std::ceil(std::max(extent.height() * 1.2, cellSize * 2) / cellSize) >
          4 * 1024 * 1024;
  if (overBudgetOut) *overBudgetOut = overBudget;
  return paleo::VoidResult::ok(paleo::Unit{});
}

void applyWellFaciesStyles(QgisLayerService *layers, DataCatalog *catalog) {
  if (!layers) return;
  const auto schemas = WellAttributeStore::faciesSchemas(catalog);
  if (auto *formations = qobject_cast<QgsVectorLayer *>(
          layers->layer(WellAttributeStore::formationLayerId()))) {
    QgisStyleService::applyWellFormationLayerStyle(formations, schemas);
  }
  if (auto *intervals = qobject_cast<QgsVectorLayer *>(
          layers->layer(WellAttributeStore::intervalLayerId()))) {
    QgisStyleService::applyWellAttributeLayerStyle(intervals, schemas);
  }
}

int mappingLayerLabelMode(QgisLayerService *layers,
                          QgisProjectService *project,
                          const QString &layerId) {
  const int fallback = MappingArtifactWriter::defaultFaciesLabelMode(
      qobject_cast<QgsVectorLayer *>(layers ? layers->layer(layerId) : nullptr));
  return (project && project->project())
             ? project->project()->readNumEntry(QStringLiteral("paleo/faciesLabels"), layerId, fallback)
             : fallback;
}

bool setMappingLayerLabelMode(QgisLayerService *layers,
                              QgisProjectService *project,
                              const QString &layerId,
                              int mode) {
  auto *layer = layers ? qobject_cast<QgsVectorLayer *>(layers->instantiate(layerId)) : nullptr;
  if (!layer || layer->fields().indexOf(QStringLiteral("facies_code")) < 0 || mode < 0 || mode > 4) {
    return false;
  }
  MappingArtifactWriter::applyFaciesLabels(layer, mode);
  if (project && project->project()) {
    project->project()->writeEntry(QStringLiteral("paleo/faciesLabels"), layerId, mode);
  }
  return true;
}

void styleMappingLayer(
    QgisLayerService *layers,
    const QString &layerId,
    const QString &projectDir,
    const DataCatalog *catalog,
    const QString &horizon,
    const QString &assetId,
    const QString &versionId,
    const QVariantMap &extra,
    bool analysisRaster,
    bool cartographic,
    bool supportsFacies,
    const QString &resolvedLevel,
    int labelMode,
    QObject *owner,
    const MappingLayerStyleHooks &hooks) {
  if (!layers) return;
  if (layerId.startsWith(QLatin1String("constraints."))) {
    if (auto *v = qobject_cast<QgsVectorLayer *>(layers->layer(layerId))) {
      QgisStyleService::applyConstraintLayerStyle(v);
    }
    return;
  }
  if (!extra.value(QStringLiteral("mapping_product")).toBool()) return;
  auto *layer = layers->layer(layerId);
  if (!layer) return;
  if (layer->name().contains(QStringLiteral("测井优势相"))) {
    layer->setName(QString(layer->name()).replace(QStringLiteral("测井优势相"), QStringLiteral("测井相")));
  }
  layer->setCustomProperty(QStringLiteral("paleoAssetId"), assetId);
  layer->setCustomProperty(QStringLiteral("paleoVersionId"), versionId);
  const auto styledKind = extra.value(QStringLiteral("kind")).toString();
  if (paleo::seismic::isRawClusterProduct(styledKind)) {
    QgisStyleService::applySeismicClusterStyle(layer, extra.value(QStringLiteral("cluster_ids")).toList());
    return;
  }
  if (auto *vector = qobject_cast<QgsVectorLayer *>(layer)) {
    vector->setReadOnly(!layerId.startsWith(QLatin1String("draft.")));
    if (layerId.startsWith(QLatin1String("draft.")) &&
        vector->geometryType() == Qgis::GeometryType::Polygon) {
      const auto footprintSummary =
          extra.value(QString::fromLatin1(FaciesPartitionState::kFootprintSummaryKey)).toMap();
      const QString signature =
          versionId + QChar(0x1f) +
          extra.value(QString::fromLatin1(FaciesPartitionState::kFootprintPathKey)).toString() +
          QChar(0x1f) + footprintSummary.value(QStringLiteral("sha256")).toString() + QChar(0x1f) +
          QString::fromUtf8(QJsonDocument(QJsonArray::fromVariantList(extra.value(QStringLiteral("facies")).toList()))
                                .toJson(QJsonDocument::Compact));
      if (FaciesPartitionState::bindingSignature(vector) != signature) {
        QString error;
        if (!FaciesPartitionEditor::install(vector, extra.value(QStringLiteral("facies")).toList(),
                                            FaciesPartitionState::loadFootprint(projectDir, extra), &error)) {
          vector->setAllowCommit(false);
          if (hooks.emitError) hooks.emitError(error);
          return;
        }
        FaciesPartitionState::setBindingSignature(vector, signature);
      }
    }
    if (const int codeField = vector->fields().indexOf(QStringLiteral("facies_code")); codeField >= 0) {
      const auto schema = extra.value(QStringLiteral("facies")).toList();
      if (!schema.isEmpty()) {
        QVariantList map;
        for (const auto &entry : schema) {
          const auto f = entry.toMap();
          map << QVariantMap{{QStringLiteral("%1 · %2").arg(f.value(QStringLiteral("code")).toInt()).arg(f.value(QStringLiteral("name")).toString()),
                              f.value(QStringLiteral("code")).toInt()}};
        }
        vector->setEditorWidgetSetup(
            codeField, QgsEditorWidgetSetup(QStringLiteral("ValueMap"), {{QStringLiteral("map"), map}}));
      }
    }
    if (owner && !vector->property("faciesSelectionAttached").toBool()) {
      vector->setProperty("faciesSelectionAttached", true);
      QObject::connect(vector, &QgsVectorLayer::selectionChanged, owner,
                       [hooks] { if (hooks.emitDisplayChanged) hooks.emitDisplayChanged(); });
    }
    attachDraftLayerHooks(layers, vector, layerId, horizon, catalog, owner, hooks);
  }
  if (analysisRaster || cartographic) {
    FactorStyleWriter::applyTo(qobject_cast<QgsRasterLayer *>(layer),
                               extra.value(QStringLiteral("factor_id")).toString());
  }
  if (styledKind == QLatin1String("well_factor_points")) {
    if (auto *sampleVector = qobject_cast<QgsVectorLayer *>(layer)) {
      QString sampleError;
      if (!PaleoSamplePointStyle::applyWellFactorLabels(sampleVector, &sampleError)) {
        if (hooks.emitError) hooks.emitError(sampleError);
      }
    }
    return;
  }
  if (!supportsFacies) {
    if (styledKind == QLatin1String("contour_lines") ||
        styledKind == QLatin1String("single_factor_cartographic_contour")) {
      if (auto *vector = qobject_cast<QgsVectorLayer *>(layer)) {
        QgisStyleService::applyContourLayerStyle(vector);
      }
    }
    return;
  }
  layer->setCustomProperty(
      QStringLiteral("paleo/faciesDisplayMode"),
      FaciesHierarchy::productDisplayMode(
          styledKind,
          layer->customProperty(QStringLiteral("paleo/faciesDisplayMode"),
                                extra.value(QStringLiteral("display_mode"), QStringLiteral("auto")))
              .toString()));
  if (!layer->customProperty(QStringLiteral("paleo/faciesPinnedLevels")).isValid() &&
      !extra.value(QStringLiteral("pinned_levels")).toString().isEmpty()) {
    layer->setCustomProperty(QStringLiteral("paleo/faciesPinnedLevels"),
                             FaciesHierarchy::encodePins(
                                 FaciesHierarchy::parsePins(extra.value(QStringLiteral("pinned_levels")).toString())));
  }
  FaciesHierarchyRenderer::apply(layer, extra.value(QStringLiteral("facies")).toList(), resolvedLevel);
  if (auto *vector = qobject_cast<QgsVectorLayer *>(layer)) {
    MappingArtifactWriter::applyFaciesLabels(vector, labelMode);
    vector->setReadOnly(!layerId.startsWith(QLatin1String("draft.")));
  }
}

} // namespace paleo::qgis

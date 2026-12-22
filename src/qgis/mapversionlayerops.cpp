// 层：QGIS 封装
#include "mapversionlayerops.h"

#include "../catalog/datacatalog.h"
#include "../metadata/layermanifest.h"
#include "mappingartifactwriter.h"
#include "mappingfeatureidentity.h"
#include "qgiseditingservice.h"
#include "qgislayerservice.h"

#include <QPointer>
#include <QSet>
#include <QUndoStack>

#include <qgsfeature.h>
#include <qgsfeatureiterator.h>
#include <qgsfeaturerequest.h>
#include <qgsfield.h>
#include <qgsmaplayer.h>
#include <qgsvectorfilewriter.h>
#include <qgsvectorlayer.h>
#include <qgsvectorlayerfeatureiterator.h>

namespace paleo::qgis {
namespace {

class EvidenceCommitProof final : public QObject {
public:
  EvidenceCommitProof(QgsVectorLayer *layer, const QString &horizon, DataCatalog *catalog)
      : QObject(layer),
        m_layer(layer),
        m_horizon(horizon),
        m_catalog(catalog),
        m_revision(catalog ? catalog->catalogRevision() : 0) {
    QSet<int> businessFields;
    for (const auto &name : {MappingFeatureIdentity::UidField,
                             MappingFeatureIdentity::ParentsField,
                             MappingFeatureIdentity::RootsField,
                             QStringLiteral("facies_evidence"),
                             QStringLiteral("paleo_interpretation"),
                             QStringLiteral("horizon"),
                             QStringLiteral("facies_code")}) {
      const int index = layer->fields().indexOf(name);
      if (index >= 0) businessFields.insert(index);
    }
    const auto invalidate = [this] { m_valid = false; };
    connect(layer, &QgsVectorLayer::attributeValueChanged, this,
            [this, businessFields](QgsFeatureId, int index, const QVariant &) {
              if (businessFields.contains(index)) m_valid = false;
            });
    connect(layer, &QgsVectorLayer::geometryChanged, this, invalidate);
    connect(layer, &QgsVectorLayer::featureAdded, this, invalidate);
    connect(layer, &QgsVectorLayer::featureDeleted, this, invalidate);
    connect(layer, &QgsVectorLayer::updatedFields, this, invalidate);
    connect(layer, &QgsVectorLayer::subsetStringChanged, this, invalidate);
    connect(layer, &QgsMapLayer::dataChanged, this, invalidate);
    connect(layer, &QgsMapLayer::dataSourceChanged, this, invalidate);
    if (catalog) connect(catalog, &DataCatalog::changed, this, invalidate);
    connect(layer, &QgsVectorLayer::beforeCommitChanges, this, [this] {
      if (!m_valid && m_layer && m_layer->allowCommit()) {
        m_ownsRejection = true;
        m_layer->setAllowCommit(false);
      }
    });
  }

  bool isValidFor(const QString &horizon, const DataCatalog *catalog) const {
    return m_valid && m_horizon == horizon && m_catalog == catalog &&
           (!catalog || m_revision == catalog->catalogRevision());
  }

  void releaseGuard() {
    if (m_ownsRejection && m_layer) m_layer->setAllowCommit(true);
  }

private:
  bool m_valid = true;
  bool m_ownsRejection = false;
  QPointer<QgsVectorLayer> m_layer;
  QString m_horizon;
  QPointer<DataCatalog> m_catalog;
  int m_revision = 0;
};

void fillEvidenceRow(const QgsFeature &feature, EvidenceFeatureRow *row) {
  if (!row) return;
  *row = {};
  row->uid = MappingFeatureIdentity::uid(feature);
  row->geometryHash = MappingFeatureIdentity::geometryFingerprint(feature);
  const QgsFields fields = feature.fields();
  if (fields.indexOf(MappingFeatureIdentity::ParentsField) >= 0) {
    row->hasParents = true;
    row->parentsRaw = feature.attribute(MappingFeatureIdentity::ParentsField).toString().trimmed();
  }
  if (fields.indexOf(MappingFeatureIdentity::RootsField) >= 0) {
    row->hasRoots = true;
    row->rootsRaw = feature.attribute(MappingFeatureIdentity::RootsField).toString().trimmed();
  }
  if (fields.indexOf(QStringLiteral("facies_evidence")) >= 0) {
    row->hasEvidence = true;
    row->evidenceRaw = feature.attribute(QStringLiteral("facies_evidence")).toString();
  }
  if (fields.indexOf(QStringLiteral("paleo_interpretation")) >= 0) {
    row->hasInterpretation = true;
    row->interpretationRaw = feature.attribute(QStringLiteral("paleo_interpretation")).toString();
  }
}

struct SnapshotSourceImpl {
  std::shared_ptr<QgsVectorLayerFeatureSource> source;
  Qgis::WkbType geometryType = Qgis::WkbType::Unknown;
};

VectorLayerSummary summarizeVector(QgsVectorLayer *vl) {
  VectorLayerSummary out;
  if (!vl) return out;
  out.layer = vl;
  out.nativeId = vl->id();
  out.source = vl->source();
  out.valid = vl->isValid();
  out.editable = vl->isEditable();
  out.undoCount = vl->undoStack() ? vl->undoStack()->count() : 0;
  out.featureCount = vl->featureCount();
  out.customVersionId = vl->customProperty(QStringLiteral("paleoVersionId")).toString();
  return out;
}

} // namespace

QObject *createEvidenceCommitProof(QObject *layerObj,
                                   const QString &horizon,
                                   DataCatalog *catalog) {
  auto *vl = qobject_cast<QgsVectorLayer *>(layerObj);
  return vl ? new EvidenceCommitProof(vl, horizon, catalog) : nullptr;
}

bool isEvidenceCommitProofValid(const QObject *layerObj,
                                const QString &horizon,
                                const DataCatalog *catalog) {
  if (!layerObj) return false;
  for (auto *child : layerObj->children()) {
    if (auto *proof = dynamic_cast<const EvidenceCommitProof *>(child)) {
      if (proof->isValidFor(horizon, catalog)) return true;
    }
  }
  return false;
}

void releaseEvidenceCommitProofGuard(QObject *proofObj) {
  if (auto *proof = dynamic_cast<EvidenceCommitProof *>(proofObj)) {
    proof->releaseGuard();
  }
}

struct EvidenceFeatureCursor::Impl {
  QgsFeatureIterator iterator;
};

EvidenceFeatureCursor::EvidenceFeatureCursor() : m_impl(std::make_unique<Impl>()) {}
EvidenceFeatureCursor::~EvidenceFeatureCursor() = default;
EvidenceFeatureCursor::EvidenceFeatureCursor(EvidenceFeatureCursor &&) noexcept = default;
EvidenceFeatureCursor &EvidenceFeatureCursor::operator=(EvidenceFeatureCursor &&) noexcept = default;

bool EvidenceFeatureCursor::open(QObject *layerObj,
                                 bool requireIdentityWhenUidPresent,
                                 bool *hasEvidenceFieldsOut,
                                 qint64 *featureCountOut,
                                 bool *requireStableIdentityOut) {
  close();
  auto *layer = qobject_cast<QgsVectorLayer *>(layerObj);
  if (!layer) return false;
  if (featureCountOut) *featureCountOut = layer->featureCount();
  if (requireStableIdentityOut) {
    *requireStableIdentityOut =
        requireIdentityWhenUidPresent && layer->fields().indexOf(MappingFeatureIdentity::UidField) >= 0;
  }
  const bool hasEv = layer->fields().indexOf(QStringLiteral("facies_evidence")) >= 0 ||
                     layer->fields().indexOf(QStringLiteral("paleo_interpretation")) >= 0;
  if (hasEvidenceFieldsOut) *hasEvidenceFieldsOut = hasEv;
  if (!hasEv) return true;
  QgsFeatureRequest request;
  QgsAttributeList attributes;
  for (const auto &name : {MappingFeatureIdentity::UidField,
                           MappingFeatureIdentity::ParentsField,
                           MappingFeatureIdentity::RootsField,
                           QStringLiteral("facies_evidence"),
                           QStringLiteral("paleo_interpretation")}) {
    const auto index = layer->fields().indexOf(name);
    if (index >= 0) attributes << index;
  }
  request.setSubsetOfAttributes(attributes);
  m_impl->iterator = layer->getFeatures(request);
  return true;
}

bool EvidenceFeatureCursor::next(EvidenceFeatureRow *out) {
  QgsFeature feature;
  if (!m_impl->iterator.nextFeature(feature)) return false;
  fillEvidenceRow(feature, out);
  return true;
}

void EvidenceFeatureCursor::close() {
  if (m_impl) m_impl->iterator.close();
}

bool readLayerEvidenceFeatures(QObject *layerObj,
                               bool checkStableIdentityField,
                               bool *hasEvidenceFieldsOut,
                               qint64 *featureCountOut,
                               bool *requireStableIdentityOut,
                               QVector<EvidenceFeatureRow> *rowsOut) {
  auto *layer = qobject_cast<QgsVectorLayer *>(layerObj);
  if (!layer) return false;
  if (featureCountOut) *featureCountOut = layer->featureCount();
  if (requireStableIdentityOut) {
    *requireStableIdentityOut =
        checkStableIdentityField && layer->fields().indexOf(MappingFeatureIdentity::UidField) >= 0;
  }
  const bool hasEv = layer->fields().indexOf(QStringLiteral("facies_evidence")) >= 0 ||
                     layer->fields().indexOf(QStringLiteral("paleo_interpretation")) >= 0;
  if (hasEvidenceFieldsOut) *hasEvidenceFieldsOut = hasEv;
  if (!hasEv) return true;
  auto features = layer->getFeatures();
  QgsFeature feature;
  while (features.nextFeature(feature)) {
    EvidenceFeatureRow row;
    fillEvidenceRow(feature, &row);
    if (rowsOut) rowsOut->append(std::move(row));
  }
  return true;
}

paleo::Result<VectorLayerSummary> inspectVectorLayer(QgisLayerService *layers,
                                                     const QString &layerId,
                                                     bool instantiate) {
  const QVariantMap ctx{{QStringLiteral("operation"), QStringLiteral("inspectVectorLayer")}};
  QString instErr;
  QgsMapLayer *ml = (layers && instantiate) ? layers->instantiate(layerId, &instErr)
                                            : (layers ? layers->layer(layerId) : nullptr);
  auto *vl = qobject_cast<QgsVectorLayer *>(ml);
  if (!vl)
    return paleo::Result<VectorLayerSummary>::error(
        QStringLiteral("mapping_layer_unavailable"), instErr, ctx);
  return paleo::Result<VectorLayerSummary>::ok(summarizeVector(vl));
}

VectorLayerSummary inspectVectorLayerObj(const QObject *layerObj) {
  return summarizeVector(qobject_cast<QgsVectorLayer *>(const_cast<QObject *>(layerObj)));
}

QString layerCustomVersionId(QgisLayerService *layers, const QString &layerId) {
  QgsMapLayer *layer = layers ? layers->layer(layerId) : nullptr;
  return layer ? layer->customProperty(QStringLiteral("paleoVersionId")).toString() : QString();
}

QString layerNativeId(QgisLayerService *layers, const QString &layerId) {
  QgsMapLayer *layer = layers ? layers->layer(layerId) : nullptr;
  return layer ? layer->id() : QString();
}

paleo::VoidResult commitVectorLayerViaEditService(QgisEditingService *editSvc,
                                                  QObject *layerObj) {
  const QVariantMap ctx{{QStringLiteral("operation"), QStringLiteral("commitVectorLayerViaEditService")}};
  auto *vl = qobject_cast<QgsVectorLayer *>(layerObj);
  if (!editSvc || !vl)
    return paleo::VoidResult::error(
        QStringLiteral("mapping_layer_unavailable"), QString(), ctx);
  QString errorText;
  if (!editSvc->commitEdit(vl, &errorText))
    return paleo::VoidResult::error(QStringLiteral("mapping_edit_failed"), errorText, ctx);
  return paleo::VoidResult::ok(paleo::Unit{});
}

bool commitVectorLayerChanges(QObject *layerObj,
                              QString *nativeIdOut,
                              QStringList *commitErrorsOut) {
  auto *vl = qobject_cast<QgsVectorLayer *>(layerObj);
  if (!vl) return false;
  if (nativeIdOut) *nativeIdOut = vl->id();
  if (vl->commitChanges()) return true;
  if (commitErrorsOut) *commitErrorsOut = vl->commitErrors();
  return false;
}

void clearVectorLayerUndoStack(QObject *layerObj) {
  auto *vl = qobject_cast<QgsVectorLayer *>(layerObj);
  if (vl && vl->undoStack()) vl->undoStack()->clear();
}

paleo::VoidResult snapshotVectorLayerById(QgisLayerService *layers,
                                          const QString &layerId,
                                          const QString &destPath) {
  const QVariantMap ctx{{QStringLiteral("operation"), QStringLiteral("snapshotVectorLayerById")}};
  auto *vector = layers ? qobject_cast<QgsVectorLayer *>(layers->layer(layerId)) : nullptr;
  if (!vector)
    return paleo::VoidResult::error(
        QStringLiteral("mapping_layer_unavailable"), QString(), ctx);
  QString errorText;
  if (!MappingArtifactWriter::vectorSnapshot(vector, destPath, &errorText))
    return paleo::VoidResult::error(QStringLiteral("mapping_io_failed"), errorText, ctx);
  return paleo::VoidResult::ok(paleo::Unit{});
}

QVector<QMetaObject::Connection> watchLayerMutations(
    QgisLayerService *layers,
    const QString &layerId,
    QObject *receiver,
    const std::function<void()> &onChanged) {
  QgsMapLayer *layer = layers ? layers->layer(layerId) : nullptr;
  return watchLayerObjMutations(layer, receiver, onChanged);
}

QVector<QMetaObject::Connection> watchLayerObjMutations(
    QObject *layerObj,
    QObject *receiver,
    const std::function<void()> &onChanged) {
  QVector<QMetaObject::Connection> watches;
  auto *layer = qobject_cast<QgsMapLayer *>(layerObj);
  if (!layer || !receiver || !onChanged) return watches;
  if (auto *vector = qobject_cast<QgsVectorLayer *>(layer)) {
    watches << QObject::connect(vector, &QgsVectorLayer::geometryChanged, receiver, onChanged)
            << QObject::connect(vector, &QgsVectorLayer::attributeValueChanged, receiver, onChanged)
            << QObject::connect(vector, &QgsVectorLayer::featureAdded, receiver, onChanged)
            << QObject::connect(vector, &QgsVectorLayer::featureDeleted, receiver, onChanged)
            << QObject::connect(vector, &QgsVectorLayer::updatedFields, receiver, onChanged)
            << QObject::connect(vector, &QgsVectorLayer::subsetStringChanged, receiver, onChanged)
            << QObject::connect(vector, &QgsVectorLayer::editingStopped, receiver, onChanged);
  }
  watches << QObject::connect(layer, &QgsMapLayer::dataSourceChanged, receiver, onChanged)
          << QObject::connect(layer, &QgsMapLayer::dataChanged, receiver, onChanged)
          << QObject::connect(layer, &QgsMapLayer::crsChanged, receiver, onChanged)
          << QObject::connect(layer, &QObject::destroyed, receiver, onChanged);
  return watches;
}

bool captureVectorSnapshot(
    QgisLayerService *layers,
    const LayerDeclaration &decl,
    const std::function<QString(const QVariantMap &)> &fingerprintFn,
    CapturedVectorSnapshot *out) {
  auto *layer = layers ? qobject_cast<QgsVectorLayer *>(layers->layer(decl.layerId)) : nullptr;
  if (!layer || !out) return false;
  QVariantList fieldDefinitions;
  const auto fields = layer->fields();
  for (int n = 0; n < fields.size(); ++n) {
    fieldDefinitions << QVariantMap{{"name", fields[n].name()},
                                    {"type", int(fields[n].type())},
                                    {"expression", layer->expressionField(n)}};
  }
  const QVariantMap keyMap{{"uri", decl.source},
                           {"fields", fieldDefinitions},
                           {"crs", layer->crs().toWkt()},
                           {"subset", layer->subsetString()},
                           {"native_layer", layer->id()},
                           {"version", layer->customProperty("paleoVersionId")}};
  auto impl = std::make_shared<SnapshotSourceImpl>();
  impl->source = std::make_shared<QgsVectorLayerFeatureSource>(layer);
  impl->geometryType = layer->wkbType();
  out->layerId = decl.layerId;
  out->identity = fingerprintFn ? fingerprintFn(keyMap) : QString();
  out->dropFid = layer->isEditable();
  out->count = layer->featureCount();
  out->impl = std::move(impl);
  return true;
}

paleo::VoidResult exportCapturedVectorSnapshot(
    const CapturedVectorSnapshot &vector,
    const QString &path,
    const std::function<bool()> &cancelled,
    const std::function<void(qint64 done, qint64 total)> &onProgress,
    bool *cancelledOut) {
  const QVariantMap ctx{{QStringLiteral("operation"), QStringLiteral("exportCapturedVectorSnapshot")}};
  if (cancelledOut) *cancelledOut = false;
  const auto *impl = static_cast<const SnapshotSourceImpl *>(vector.impl.get());
  if (!impl || !impl->source) {
    return paleo::VoidResult::error(
        QStringLiteral("mapping_io_failed"), QStringLiteral("无法创建矢量快照写入器"), ctx);
  }
  QgsVectorFileWriter::SaveVectorOptions options;
  options.driverName = QStringLiteral("GPKG");
  options.layerName = QStringLiteral("features");
  options.fileEncoding = QStringLiteral("UTF-8");
  QgsFields writerFields = impl->source->fields();
  QVector<int> keep;
  if (vector.dropFid) {
    QgsFields filtered;
    for (int i = 0; i < writerFields.count(); ++i) {
      if (writerFields.at(i).name().compare(QStringLiteral("fid"), Qt::CaseInsensitive) == 0) {
        continue;
      }
      keep << i;
      filtered.append(writerFields.at(i));
    }
    writerFields = filtered;
  }
  std::unique_ptr<QgsVectorFileWriter> writer(QgsVectorFileWriter::create(
      path, writerFields, impl->geometryType, impl->source->crs(),
      QgsCoordinateTransformContext(), options));
  if (!writer || writer->hasError() != QgsVectorFileWriter::NoError) {
    return paleo::VoidResult::error(
        QStringLiteral("mapping_io_failed"),
        writer ? writer->errorMessage() : QStringLiteral("无法创建矢量快照写入器"), ctx);
  }
  auto features = impl->source->getFeatures();
  QgsFeature feature;
  qint64 count = 0;
  while (features.nextFeature(feature)) {
    if (cancelled && cancelled()) {
      if (cancelledOut) *cancelledOut = true;
      return paleo::VoidResult::error(
          QStringLiteral("mapping_operation_failed"), QString(), ctx);
    }
    bool added = false;
    if (vector.dropFid) {
      QgsFeature row(writerFields);
      for (int i = 0; i < keep.size(); ++i) {
        row.setAttribute(i, feature.attribute(keep.at(i)));
      }
      row.setGeometry(feature.geometry());
      added = writer->addFeature(row);
    } else {
      added = writer->addFeature(feature);
    }
    if (!added) {
      return paleo::VoidResult::error(
          QStringLiteral("mapping_io_failed"), writer->lastError(), ctx);
    }
    if (++count % 256 == 0 && onProgress) {
      onProgress(count, qMax<qint64>(1, vector.count));
    }
  }
  features.close();
  writer.reset();
  QgsVectorLayer generated(path + QStringLiteral("|layername=features"),
                           QStringLiteral("snapshot"),
                           QStringLiteral("ogr"));
  QString errorText;
  if (!MappingFeatureIdentity::ensure(&generated, &errorText))
    return paleo::VoidResult::error(QStringLiteral("mapping_io_failed"), errorText, ctx);
  return paleo::VoidResult::ok(paleo::Unit{});
}

} // namespace paleo::qgis

// 层：QGIS 封装
#include "facieslayerops.h"

#include "facieshierarchyrenderer.h"
#include "qgislayerservice.h"
#include "qgisprojectservice.h"
#include "qgisstyleservice.h"

#include <QCoreApplication>

#include <qgsfeature.h>
#include <qgsfeatureiterator.h>
#include <qgsfield.h>
#include <qgsproject.h>
#include <qgsvectorlayer.h>

namespace paleo::qgis {
namespace {

paleo::VoidResult opError(const QString &code, const QString &message, const char *operation) {
  return paleo::VoidResult::error(
      code, message, QVariantMap{{QStringLiteral("operation"), QString::fromLatin1(operation)}});
}

QVariantMap featureToMap(const QgsFeature &feature) {
  QVariantMap attrs;
  const QgsFields fields = feature.fields();
  for (int i = 0; i < fields.size(); ++i) {
    attrs.insert(fields.at(i).name(), feature.attribute(i));
  }
  return attrs;
}

} // namespace

void applyMigrationVectorStyleToLayer(QgisLayerService *layers, const QString &layerId) {
  if (!layers) return;
  if (QgsMapLayer *layer = layers->instantiate(layerId, nullptr)) {
    if (auto *vector = qobject_cast<QgsVectorLayer *>(layer)) {
      QgisStyleService::applyMigrationVectorStyle(vector);
      vector->triggerRepaint();
    }
  }
}

void markProjectDirty(QgisProjectService *project) {
  if (project && project->project()) {
    project->project()->setDirty(true);
  }
}

QVariant layerCustomProperty(QgisLayerService *layers,
                             const QString &layerId,
                             const QString &key,
                             const QVariant &fallback) {
  if (!layers) return fallback;
  QgsMapLayer *layer = layers->layer(layerId);
  return layer ? layer->customProperty(key, fallback) : fallback;
}

paleo::VoidResult setLayerCustomProperty(QgisLayerService *layers,
                                         const QString &layerId,
                                         const QString &key,
                                         const QVariant &value) {
  QString errorText;
  QgsMapLayer *layer = layers ? layers->instantiate(layerId, &errorText) : nullptr;
  if (!layer) {
    return opError(QStringLiteral("mapping_layer_unavailable"),
                   errorText.isEmpty() ? QCoreApplication::translate("FaciesLayerOps", "图层不可用") : errorText,
                   "setLayerCustomProperty");
  }
  layer->setCustomProperty(key, value);
  return paleo::VoidResult::ok(paleo::Unit{});
}

bool removeLayerCustomProperty(QgisLayerService *layers,
                               const QString &layerId,
                               const QString &key) {
  QgsMapLayer *layer = layers ? layers->instantiate(layerId, nullptr) : nullptr;
  if (!layer) return false;
  layer->removeCustomProperty(key);
  return true;
}

QVariantList faciesHierarchyLegend(QgisLayerService *layers,
                                   const QString &layerId,
                                   const QVariantList &schema,
                                   const QString &level) {
  QgsMapLayer *layer = layers ? layers->layer(layerId) : nullptr;
  return layer ? FaciesHierarchyRenderer::legend(layer, schema, level) : QVariantList{};
}

bool hasVectorField(QgisLayerService *layers, const QString &layerId, const QString &fieldName) {
  if (!layers) return false;
  auto *layer = qobject_cast<QgsVectorLayer *>(layers->layer(layerId));
  return layer && layer->fields().indexOf(fieldName) >= 0;
}

bool isPolygonVectorLayer(QgisLayerService *layers, const QString &layerId) {
  if (!layers) return false;
  auto *layer = qobject_cast<QgsVectorLayer *>(layers->layer(layerId));
  return layer && layer->geometryType() == Qgis::GeometryType::Polygon;
}

QString readFeatureStringAttribute(QgisLayerService *layers,
                                   const QString &layerId,
                                   qint64 featureId,
                                   const QString &fieldName) {
  if (!layers) return QString();
  auto *layer = qobject_cast<QgsVectorLayer *>(layers->layer(layerId));
  if (!layer || layer->fields().indexOf(fieldName) < 0) return QString();
  return layer->getFeature(featureId).attribute(fieldName).toString();
}

QList<qint64> selectedVectorFeatureIds(QgisLayerService *layers, const QString &layerId) {
  if (!layers) return {};
  auto *layer = qobject_cast<QgsVectorLayer *>(layers->layer(layerId));
  return layer ? layer->selectedFeatureIds().values() : QList<qint64>();
}

paleo::VoidResult findFeatureIdByStringAttribute(QgisLayerService *layers,
                                                 const QString &layerId,
                                                 const QString &fieldName,
                                                 const QString &value,
                                                 bool requireFaciesIntervals,
                                                 qint64 *outFeatureId) {
  QString errorText;
  auto *layer = layers ? qobject_cast<QgsVectorLayer *>(layers->instantiate(layerId, &errorText)) : nullptr;
  if (!layer || layer->readOnly() ||
      (requireFaciesIntervals && layer->fields().indexOf(QStringLiteral("facies_intervals")) < 0)) {
    return opError(QStringLiteral("mapping_spatial_query_failed"),
                   QCoreApplication::translate("FaciesLayerOps", "请选择测井相工作副本"),
                   "findFeatureIdByStringAttribute");
  }
  QgsFeatureIterator it = layer->getFeatures();
  QgsFeature f;
  while (it.nextFeature(f)) {
    if (f.attribute(fieldName).toString() == value) {
      if (outFeatureId) *outFeatureId = f.id();
      return paleo::VoidResult::ok(paleo::Unit{});
    }
  }
  return opError(QStringLiteral("mapping_spatial_query_failed"),
                 QCoreApplication::translate("FaciesLayerOps", "该井不在当前预测结果中"),
                 "findFeatureIdByStringAttribute");
}

QVariantList readWellPredictionRows(
    QgisLayerService *layers,
    const QString &layerId,
    const std::function<QVariantMap(const QVariantMap &attrs, qint64 featureId)> &mapper) {
  QVariantList out;
  if (!layers || !mapper) return out;
  auto *layer = qobject_cast<QgsVectorLayer *>(layers->instantiate(layerId));
  if (!layer || layer->fields().indexOf(QStringLiteral("facies_intervals")) < 0) return out;
  QgsFeatureIterator it = layer->getFeatures();
  QgsFeature feature;
  while (it.nextFeature(feature)) {
    out.append(mapper(featureToMap(feature), feature.id()));
  }
  return out;
}

paleo::VoidResult selectMatchingFeatures(
    QgisLayerService *layers,
    const QString &layerId,
    const std::function<QVariantMap(qint64 featureId)> &selectedAttrs,
    const std::function<bool(const QVariantMap &attrs)> &matches) {
  Q_UNUSED(selectedAttrs);
  auto *v = layers ? qobject_cast<QgsVectorLayer *>(layers->layer(layerId)) : nullptr;
  if (!v || v->selectedFeatureIds().isEmpty()) {
    return opError(QStringLiteral("mapping_spatial_query_failed"),
                   QCoreApplication::translate("FaciesLayerOps", "请先在画布选中相要素"),
                   "selectMatchingFeatures");
  }
  QgsFeatureIds members;
  QgsFeatureIterator it = v->getFeatures();
  QgsFeature f;
  while (it.nextFeature(f)) {
    if (matches(featureToMap(f))) {
      members.insert(f.id());
    }
  }
  v->selectByIds(members);
  return paleo::VoidResult::ok(paleo::Unit{});
}

paleo::VoidResult setVectorFeatureDisplayMode(QgisLayerService *layers,
                                              const QString &layerId,
                                              const QList<qint64> &ids,
                                              const QString &mode,
                                              const QString &commandText) {
  QString errorText;
  auto *layer = layers ? qobject_cast<QgsVectorLayer *>(layers->instantiate(layerId, &errorText)) : nullptr;
  if (!layer || layer->readOnly() || layer->geometryType() != Qgis::GeometryType::Polygon || ids.isEmpty()) {
    return opError(QStringLiteral("mapping_edit_failed"),
                   QCoreApplication::translate("FaciesLayerOps", "请在相面编辑副本中选择要锁定的面"),
                   "setVectorFeatureDisplayMode");
  }
  for (qint64 fid : ids) {
    if (!layer->getFeature(fid).isValid()) {
      return opError(QStringLiteral("mapping_edit_failed"),
                     QCoreApplication::translate("FaciesLayerOps", "选中要素已不存在"),
                     "setVectorFeatureDisplayMode");
    }
  }
  if (!layer->isEditable() && !layer->startEditing()) {
    return opError(QStringLiteral("mapping_edit_failed"),
                   QCoreApplication::translate("FaciesLayerOps", "无法开始编辑"),
                   "setVectorFeatureDisplayMode");
  }
  layer->beginEditCommand(commandText);
  int field = layer->fields().indexOf(QStringLiteral("facies_display_level"));
  if (field < 0) {
    if (!layer->addAttribute(QgsField(QStringLiteral("facies_display_level"), QMetaType::Type::QString))) {
      layer->destroyEditCommand();
      return opError(QStringLiteral("mapping_edit_failed"),
                     QCoreApplication::translate("FaciesLayerOps", "无法添加相面显示层级字段"),
                     "setVectorFeatureDisplayMode");
    }
    field = layer->fields().indexOf(QStringLiteral("facies_display_level"));
  }
  for (qint64 fid : ids) {
    if (!layer->changeAttributeValue(fid, field, mode)) {
      layer->destroyEditCommand();
      return opError(QStringLiteral("mapping_edit_failed"),
                     QCoreApplication::translate("FaciesLayerOps", "相面显示层级更新失败，已撤销本次修改"),
                     "setVectorFeatureDisplayMode");
    }
  }
  layer->endEditCommand();
  return paleo::VoidResult::ok(paleo::Unit{});
}

paleo::VoidResult editVectorFeatures(
    QgisLayerService *layers,
    const QString &layerId,
    const QList<qint64> &ids,
    const QString &commandText,
    bool requirePolygon,
    const std::function<paleo::VoidResult(const QVariantMap &attrs,
                                          qint64 featureId,
                                          bool *skip,
                                          QVariantMap *updates)> &computeUpdates,
    const std::function<paleo::VoidResult(const QVariantMap &beforeAttrs,
                                          const QVariantMap &updates,
                                          qint64 featureId)> &afterRow,
    bool allFeatures,
    bool triggerRepaint) {
  QString errorText;
  auto *layer = layers ? qobject_cast<QgsVectorLayer *>(layers->instantiate(layerId, &errorText)) : nullptr;
  if (!layer || layer->readOnly()) {
    return opError(QStringLiteral("mapping_edit_failed"),
                   QCoreApplication::translate("FaciesLayerOps", "此图件不可编辑，请先创建编辑副本"),
                   "editVectorFeatures");
  }
  if (requirePolygon && layer->geometryType() != Qgis::GeometryType::Polygon) {
    return opError(QStringLiteral("mapping_edit_failed"),
                   QCoreApplication::translate("FaciesLayerOps", "请在相面编辑副本中选择要素"),
                   "editVectorFeatures");
  }
  for (qint64 fid : ids) {
    if (!layer->getFeature(fid).isValid()) {
      return opError(QStringLiteral("mapping_edit_failed"),
                     QCoreApplication::translate("FaciesLayerOps", "选中要素已不存在"),
                     "editVectorFeatures");
    }
  }
  if (!layer->isEditable() && !layer->startEditing()) {
    return opError(QStringLiteral("mapping_edit_failed"),
                   QCoreApplication::translate("FaciesLayerOps", "无法开始编辑"),
                   "editVectorFeatures");
  }
  layer->beginEditCommand(commandText);
  bool ok = true;
  QString failureMessage;
  auto processFeature = [&](const QgsFeature &f) -> bool {
    const QVariantMap beforeAttrs = featureToMap(f);
    bool skip = false;
    QVariantMap updates;
    if (const auto r = computeUpdates(beforeAttrs, f.id(), &skip, &updates); !r) {
      failureMessage = r.message();
      return false;
    }
    if (skip) return true;
    const QgsFields fields = layer->fields();
    for (auto it = updates.cbegin(); it != updates.cend(); ++it) {
      const int idx = fields.indexOf(it.key());
      if (idx >= 0) {
        ok = layer->changeAttributeValue(f.id(), idx, it.value()) && ok;
      }
    }
    if (!ok) return false;
    if (afterRow) {
      if (const auto r = afterRow(beforeAttrs, updates, f.id()); !r) {
        failureMessage = r.message();
        return false;
      }
    }
    return true;
  };
  if (allFeatures) {
    QgsFeatureIterator it = layer->getFeatures();
    QgsFeature f;
    while (it.nextFeature(f)) {
      if (!processFeature(f)) {
        ok = false;
        break;
      }
    }
  } else {
    for (qint64 fid : ids) {
      const QgsFeature f = layer->getFeature(fid);
      if (!processFeature(f)) {
        ok = false;
        break;
      }
    }
  }
  if (!ok) {
    layer->destroyEditCommand();
    return opError(QStringLiteral("mapping_edit_failed"), failureMessage, "editVectorFeatures");
  }
  layer->endEditCommand();
  if (triggerRepaint) {
    layer->triggerRepaint();
  }
  return paleo::VoidResult::ok(paleo::Unit{});
}

paleo::VoidResult checkEditableVectorLayer(QgisLayerService *layers,
                                           const QString &layerId,
                                           const QList<qint64> &ids,
                                           bool requirePolygon) {
  QString errorText;
  auto *layer = layers ? qobject_cast<QgsVectorLayer *>(layers->instantiate(layerId, &errorText)) : nullptr;
  if (!layer || layer->readOnly()) {
    return opError(QStringLiteral("mapping_edit_failed"),
                   QCoreApplication::translate("FaciesLayerOps", "此图件不可编辑，请先创建编辑副本"),
                   "checkEditableVectorLayer");
  }
  if (requirePolygon && layer->geometryType() != Qgis::GeometryType::Polygon) {
    return opError(QStringLiteral("mapping_edit_failed"),
                   QCoreApplication::translate("FaciesLayerOps", "请在相面编辑副本中选择要素"),
                   "checkEditableVectorLayer");
  }
  for (qint64 fid : ids) {
    if (!layer->getFeature(fid).isValid()) {
      return opError(QStringLiteral("mapping_edit_failed"),
                     QCoreApplication::translate("FaciesLayerOps", "选中要素已不存在"),
                     "checkEditableVectorLayer");
    }
  }
  return paleo::VoidResult::ok(paleo::Unit{});
}

} // namespace paleo::qgis

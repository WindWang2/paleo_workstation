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

bool reject(QString *error, const QString &message) {
  if (error) {
    *error = message;
  }
  return false;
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

bool setLayerCustomProperty(QgisLayerService *layers,
                            const QString &layerId,
                            const QString &key,
                            const QVariant &value,
                            QString *error) {
  QgsMapLayer *layer = layers ? layers->instantiate(layerId, error) : nullptr;
  if (!layer) return false;
  layer->setCustomProperty(key, value);
  return true;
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

bool findFeatureIdByStringAttribute(QgisLayerService *layers,
                                    const QString &layerId,
                                    const QString &fieldName,
                                    const QString &value,
                                    bool requireFaciesIntervals,
                                    qint64 *outFeatureId,
                                    QString *error) {
  auto *layer = layers ? qobject_cast<QgsVectorLayer *>(layers->instantiate(layerId, error)) : nullptr;
  if (!layer || layer->readOnly() ||
      (requireFaciesIntervals && layer->fields().indexOf(QStringLiteral("facies_intervals")) < 0)) {
    return reject(error, QCoreApplication::translate("FaciesLayerOps", "请选择测井相工作副本"));
  }
  QgsFeatureIterator it = layer->getFeatures();
  QgsFeature f;
  while (it.nextFeature(f)) {
    if (f.attribute(fieldName).toString() == value) {
      if (outFeatureId) *outFeatureId = f.id();
      return true;
    }
  }
  return reject(error, QCoreApplication::translate("FaciesLayerOps", "该井不在当前预测结果中"));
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

bool selectMatchingFeatures(
    QgisLayerService *layers,
    const QString &layerId,
    const std::function<QVariantMap(qint64 featureId)> &selectedAttrs,
    const std::function<bool(const QVariantMap &attrs)> &matches,
    QString *error) {
  Q_UNUSED(selectedAttrs);
  auto *v = layers ? qobject_cast<QgsVectorLayer *>(layers->layer(layerId)) : nullptr;
  if (!v || v->selectedFeatureIds().isEmpty()) {
    return reject(error, QCoreApplication::translate("FaciesLayerOps", "请先在画布选中相要素"));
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
  return true;
}

bool setVectorFeatureDisplayMode(QgisLayerService *layers,
                                 const QString &layerId,
                                 const QList<qint64> &ids,
                                 const QString &mode,
                                 const QString &commandText,
                                 QString *error) {
  auto *layer = layers ? qobject_cast<QgsVectorLayer *>(layers->instantiate(layerId, error)) : nullptr;
  if (!layer || layer->readOnly() || layer->geometryType() != Qgis::GeometryType::Polygon || ids.isEmpty()) {
    return reject(error, QCoreApplication::translate("FaciesLayerOps", "请在相面编辑副本中选择要锁定的面"));
  }
  for (qint64 fid : ids) {
    if (!layer->getFeature(fid).isValid()) {
      return reject(error, QCoreApplication::translate("FaciesLayerOps", "选中要素已不存在"));
    }
  }
  if (!layer->isEditable() && !layer->startEditing()) {
    return reject(error, QCoreApplication::translate("FaciesLayerOps", "无法开始编辑"));
  }
  layer->beginEditCommand(commandText);
  int field = layer->fields().indexOf(QStringLiteral("facies_display_level"));
  if (field < 0) {
    if (!layer->addAttribute(QgsField(QStringLiteral("facies_display_level"), QMetaType::Type::QString))) {
      layer->destroyEditCommand();
      return reject(error, QCoreApplication::translate("FaciesLayerOps", "无法添加相面显示层级字段"));
    }
    field = layer->fields().indexOf(QStringLiteral("facies_display_level"));
  }
  for (qint64 fid : ids) {
    if (!layer->changeAttributeValue(fid, field, mode)) {
      layer->destroyEditCommand();
      return reject(error, QCoreApplication::translate("FaciesLayerOps", "相面显示层级更新失败，已撤销本次修改"));
    }
  }
  layer->endEditCommand();
  return true;
}

bool editVectorFeatures(
    QgisLayerService *layers,
    const QString &layerId,
    const QList<qint64> &ids,
    const QString &commandText,
    bool requirePolygon,
    const std::function<bool(const QVariantMap &attrs,
                             qint64 featureId,
                             bool *skip,
                             QVariantMap *updates,
                             QString *error)> &computeUpdates,
    const std::function<bool(const QVariantMap &beforeAttrs,
                             const QVariantMap &updates,
                             qint64 featureId,
                             QString *error)> &afterRow,
    bool allFeatures,
    bool triggerRepaint,
    QString *error) {
  auto *layer = layers ? qobject_cast<QgsVectorLayer *>(layers->instantiate(layerId, error)) : nullptr;
  if (!layer || layer->readOnly()) {
    return reject(error, QCoreApplication::translate("FaciesLayerOps", "此图件不可编辑，请先创建编辑副本"));
  }
  if (requirePolygon && layer->geometryType() != Qgis::GeometryType::Polygon) {
    return reject(error, QCoreApplication::translate("FaciesLayerOps", "请在相面编辑副本中选择要素"));
  }
  for (qint64 fid : ids) {
    if (!layer->getFeature(fid).isValid()) {
      return reject(error, QCoreApplication::translate("FaciesLayerOps", "选中要素已不存在"));
    }
  }
  if (!layer->isEditable() && !layer->startEditing()) {
    return reject(error, QCoreApplication::translate("FaciesLayerOps", "无法开始编辑"));
  }
  layer->beginEditCommand(commandText);
  bool ok = true;
  auto processFeature = [&](const QgsFeature &f) -> bool {
    const QVariantMap beforeAttrs = featureToMap(f);
    bool skip = false;
    QVariantMap updates;
    if (!computeUpdates(beforeAttrs, f.id(), &skip, &updates, error)) {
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
    if (afterRow && !afterRow(beforeAttrs, updates, f.id(), error)) {
      return false;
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
    return false;
  }
  layer->endEditCommand();
  if (triggerRepaint) {
    layer->triggerRepaint();
  }
  return true;
}

bool checkEditableVectorLayer(QgisLayerService *layers,
                              const QString &layerId,
                              const QList<qint64> &ids,
                              bool requirePolygon,
                              QString *error) {
  auto *layer = layers ? qobject_cast<QgsVectorLayer *>(layers->instantiate(layerId, error)) : nullptr;
  if (!layer || layer->readOnly()) {
    return reject(error, QCoreApplication::translate("FaciesLayerOps", "此图件不可编辑，请先创建编辑副本"));
  }
  if (requirePolygon && layer->geometryType() != Qgis::GeometryType::Polygon) {
    return reject(error, QCoreApplication::translate("FaciesLayerOps", "请在相面编辑副本中选择要素"));
  }
  for (qint64 fid : ids) {
    if (!layer->getFeature(fid).isValid()) {
      return reject(error, QCoreApplication::translate("FaciesLayerOps", "选中要素已不存在"));
    }
  }
  return true;
}

} // namespace paleo::qgis

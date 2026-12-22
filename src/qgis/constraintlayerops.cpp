// 层：QGIS 封装
#include "constraintlayerops.h"

#include "projectmapreference.h"
#include "qgiseditingservice.h"
#include "qgislayerservice.h"
#include "qgisstyleservice.h"

#include <QObject>
#include <QVariant>

#include <cmath>

#include <qgscoordinatereferencesystem.h>
#include <qgsfeature.h>
#include <qgsgeometry.h>
#include <qgsmaplayer.h>
#include <qgsrectangle.h>
#include <qgsvectorlayer.h>

namespace paleo::qgis {

namespace {

ConstraintGeomKind toGeomKind(Qgis::GeometryType t) {
  switch (t) {
    case Qgis::GeometryType::Point:
      return ConstraintGeomKind::Point;
    case Qgis::GeometryType::Line:
      return ConstraintGeomKind::Line;
    case Qgis::GeometryType::Polygon:
      return ConstraintGeomKind::Polygon;
    default:
      return ConstraintGeomKind::Unknown;
  }
}

paleo::VoidResult opError(const QString &code, const QString &message, const char *operation) {
  return paleo::VoidResult::error(
      code, message, QVariantMap{{QStringLiteral("operation"), QString::fromLatin1(operation)}});
}

} // namespace

QString crsWktFromDefinition(const QString &crsStr) {
  return QgsCoordinateReferenceSystem(crsStr).toWkt();
}

paleo::VoidResult writeProjectAreaRangeGpkg(const QString &path,
                                            const QRectF &extent,
                                            const QString &crsStr) {
  QString errorText;
  const QgsRectangle rect(extent.left(), extent.top(), extent.right(), extent.bottom());
  const QgsCoordinateReferenceSystem crs(crsStr);
  if (!paleo::mapreference::writeAreaRange(path, rect, crs, &errorText)) {
    return opError(QStringLiteral("constraint_io_failed"),
                   errorText.isEmpty() ? QObject::tr("工区范围写入失败") : errorText,
                   "writeProjectAreaRangeGpkg");
  }
  return paleo::VoidResult::ok(paleo::Unit{});
}

void inspectConstraintWkt(const QString &wkt,
                          ConstraintGeomKind *kindOut,
                          bool *isNullOrEmptyOut) {
  const QgsGeometry geometry = QgsGeometry::fromWkt(wkt);
  if (kindOut) *kindOut = toGeomKind(geometry.type());
  if (isNullOrEmptyOut) *isNullOrEmptyOut = geometry.isNull() || geometry.isEmpty();
}

bool wktsEqual(const QString &a, const QString &b) {
  return QgsGeometry::fromWkt(a).equals(QgsGeometry::fromWkt(b));
}

QString validateConstraintGeometry(const QString &wkt, const QString &label) {
  return QgisEditingService::geometryCommitError(QgsGeometry::fromWkt(wkt), label);
}

bool rotateLineWktAzimuth(const QString &wkt,
                          double angleDeg,
                          bool *closedOut,
                          QString *rotatedWktOut) {
  if (closedOut) *closedOut = false;
  QgsGeometry geometry = QgsGeometry::fromWkt(wkt);
  const auto line = geometry.asPolyline();
  if (line.size() < 2 || !std::isfinite(angleDeg) || angleDeg < 0 || angleDeg > 360) {
    return false;
  }
  const auto &a = line.first();
  const auto &b = line.last();
  if (a == b) {
    if (closedOut) *closedOut = true;
    return false;
  }
  const double current = std::atan2(b.x() - a.x(), b.y() - a.y()) * 180.0 / std::acos(-1.0);
  geometry.rotate(angleDeg - current, geometry.centroid().asPoint());
  if (rotatedWktOut) *rotatedWktOut = geometry.asWkt(17);
  return true;
}

ConstraintGeomKind probeVectorGeometryType(const QString &uri) {
  const QgsVectorLayer probe(uri, QStringLiteral("probe"), QStringLiteral("ogr"));
  return probe.isValid() ? toGeomKind(probe.geometryType()) : ConstraintGeomKind::Unknown;
}

ConstraintGeomKind liveVectorGeometryType(QgisLayerService *layers, const QString &layerId) {
  auto *live = layers ? qobject_cast<QgsVectorLayer *>(layers->layer(layerId)) : nullptr;
  return live ? toGeomKind(live->geometryType()) : ConstraintGeomKind::Unknown;
}

QString liveLayerQgisId(QgisLayerService *layers, const QString &layerId) {
  const QgsMapLayer *layer = layers ? layers->layer(layerId) : nullptr;
  return layer ? layer->id() : QString();
}

void constraintLayerEditState(QgisLayerService *layers,
                              const QString &layerId,
                              bool *loadedOut,
                              bool *editableOut,
                              bool *hasSessionFlagOut) {
  auto *layer = layers ? qobject_cast<QgsVectorLayer *>(layers->layer(layerId)) : nullptr;
  if (loadedOut) *loadedOut = (layer != nullptr);
  if (editableOut) *editableOut = layer && layer->isEditable();
  if (hasSessionFlagOut) {
    *hasSessionFlagOut = layer && layer->property("paleoConstraintEditSession").toBool();
  }
}

paleo::VoidResult beginConstraintLayerEdit(QgisEditingService *editing,
                                           QgisLayerService *layers,
                                           const QString &layerId) {
  if (!editing || !layers) {
    return opError(QStringLiteral("constraint_invalid_argument"),
                   QObject::tr("约束编辑服务或图层服务不可用"), "beginConstraintLayerEdit");
  }
  QString errorText;
  auto *layer = qobject_cast<QgsVectorLayer *>(layers->instantiate(layerId, &errorText));
  if (!layer || !editing->beginEdit(layer, &errorText)) {
    return opError(layer ? QStringLiteral("constraint_edit_failed")
                         : QStringLiteral("mapping_layer_unavailable"),
                   errorText.isEmpty() ? QObject::tr("无法开始约束图层编辑") : errorText,
                   "beginConstraintLayerEdit");
  }
  return paleo::VoidResult::ok(paleo::Unit{});
}

paleo::VoidResult commitConstraintLayerEdit(QgisEditingService *editing,
                                            QgisLayerService *layers,
                                            const QString &layerId) {
  auto *layer = layers ? qobject_cast<QgsVectorLayer *>(layers->layer(layerId)) : nullptr;
  if (!layer || !layer->isEditable()) return paleo::VoidResult::ok(paleo::Unit{});
  if (!editing || !layer->property("paleoConstraintEditSession").toBool()) {
    return opError(QStringLiteral("constraint_edit_failed"),
                   QObject::tr("约束图层未接入工程编辑服务，无法保存当前修改"),
                   "commitConstraintLayerEdit");
  }
  QString errorText;
  if (!editing->commitEdit(layer, &errorText)) {
    return opError(QStringLiteral("constraint_edit_failed"),
                   errorText.isEmpty() ? QObject::tr("保存约束图层修改失败") : errorText,
                   "commitConstraintLayerEdit");
  }
  return paleo::VoidResult::ok(paleo::Unit{});
}

paleo::VoidResult applyConstraintLayerStyleAndRepaint(QgisLayerService *layers,
                                                      const QString &layerId) {
  QString errorText;
  auto *layer = layers ? qobject_cast<QgsVectorLayer *>(layers->instantiate(layerId, &errorText)) : nullptr;
  if (!layer) {
    return opError(QStringLiteral("mapping_layer_unavailable"),
                   errorText.isEmpty() ? QObject::tr("约束图层不可用") : errorText,
                   "applyConstraintLayerStyleAndRepaint");
  }
  QgisStyleService::applyConstraintLayerStyle(layer);
  layer->triggerRepaint();
  return paleo::VoidResult::ok(paleo::Unit{});
}

void reloadAndRepaintVectorLayer(QgisLayerService *layers, const QString &layerId) {
  if (auto *layer = layers ? qobject_cast<QgsVectorLayer *>(layers->layer(layerId)) : nullptr) {
    layer->reload();
    layer->triggerRepaint();
  }
}

paleo::VoidResult addConstraintFeatureInSession(QgisLayerService *layers,
                                                const QString &layerId,
                                                const QString &horizon,
                                                const QString &id,
                                                const QString &wkt,
                                                const QString &storedType,
                                                int faciesCode,
                                                const QString &paramsJson,
                                                bool extended) {
  auto *layer = layers ? qobject_cast<QgsVectorLayer *>(layers->layer(layerId)) : nullptr;
  if (!layer) {
    return opError(QStringLiteral("mapping_layer_unavailable"),
                   QObject::tr("约束编辑缓冲区不可用"), "addConstraintFeatureInSession");
  }
  QgsFeature feature(layer->fields());
  const auto set = [&](const QString &name, const QVariant &value) {
    const int index = layer->fields().indexFromName(name);
    if (index >= 0) feature.setAttribute(index, value);
    return index >= 0;
  };
  if (!set(QStringLiteral("id"), id) || !set(QStringLiteral("horizon"), horizon) ||
      !set(QStringLiteral("type"), storedType) ||
      (extended && (!set(QStringLiteral("params_json"), paramsJson) ||
                    !set(QStringLiteral("schema_version"), 1)))) {
    return opError(QStringLiteral("constraint_edit_failed"),
                   QObject::tr("约束编辑缓冲区缺少身份或语义字段"), "addConstraintFeatureInSession");
  }
  set(QStringLiteral("facies_code"), faciesCode);
  set(QStringLiteral("weight"), 1.0);
  feature.setGeometry(QgsGeometry::fromWkt(wkt));
  layer->beginEditCommand(QObject::tr("绘制约束"));
  if (!layer->addFeature(feature)) {
    layer->destroyEditCommand();
    return opError(QStringLiteral("constraint_edit_failed"),
                   QObject::tr("约束写入编辑缓冲区失败"), "addConstraintFeatureInSession");
  }
  layer->endEditCommand();
  return paleo::VoidResult::ok(paleo::Unit{});
}

paleo::VoidResult updateConstraintFeaturesInSession(QgisLayerService *layers,
                                                    const QString &layerId,
                                                    const QHash<QString, QVariantMap> &updates,
                                                    bool updateGeometry) {
  auto *layer = layers ? qobject_cast<QgsVectorLayer *>(layers->layer(layerId)) : nullptr;
  if (!layer) {
    return opError(QStringLiteral("mapping_layer_unavailable"),
                   QObject::tr("约束图层不可用"), "updateConstraintFeaturesInSession");
  }
  layer->beginEditCommand(QObject::tr("批量修改约束参数"));
  for (const QVariantMap &row : updates) {
    const qlonglong fid = row.value(QStringLiteral("fid")).toLongLong();
    if (updateGeometry) {
      QgsGeometry geometry = QgsGeometry::fromWkt(row.value(QStringLiteral("wkt")).toString());
      if (!layer->changeGeometry(fid, geometry)) {
        layer->destroyEditCommand();
        return opError(QStringLiteral("constraint_edit_failed"),
                       QObject::tr("修改约束方向角失败"), "updateConstraintFeaturesInSession");
      }
    }
    for (const QString &key :
         {QStringLiteral("type"), QStringLiteral("params_json"), QStringLiteral("schema_version")}) {
      if (!layer->changeAttributeValue(fid, layer->fields().indexFromName(key), row.value(key))) {
        layer->destroyEditCommand();
        return opError(QStringLiteral("constraint_edit_failed"),
                       QObject::tr("修改约束编辑缓冲区失败"), "updateConstraintFeaturesInSession");
      }
    }
  }
  layer->endEditCommand();
  return paleo::VoidResult::ok(paleo::Unit{});
}

paleo::VoidResult deleteConstraintFeatureInSession(QgisLayerService *layers,
                                                   const QString &layerId,
                                                   qint64 fid) {
  auto *layer = layers ? qobject_cast<QgsVectorLayer *>(layers->layer(layerId)) : nullptr;
  if (!layer) {
    return opError(QStringLiteral("mapping_layer_unavailable"),
                   QObject::tr("约束图层不可用"), "deleteConstraintFeatureInSession");
  }
  layer->beginEditCommand(QObject::tr("删除约束"));
  if (!layer->deleteFeature(fid)) {
    layer->destroyEditCommand();
    return opError(QStringLiteral("constraint_edit_failed"),
                   QObject::tr("删除约束失败"), "deleteConstraintFeatureInSession");
  }
  layer->endEditCommand();
  return paleo::VoidResult::ok(paleo::Unit{});
}

bool paddedVectorLayerExtent(QgisLayerService *layers,
                             const QString &layerId,
                             QRectF *out) {
  if (!out) return false;
  auto *layer = layers ? qobject_cast<QgsVectorLayer *>(layers->layer(layerId)) : nullptr;
  if (!layer || !layer->isValid()) return false;
  const QgsRectangle extent = layer->extent();
  if (extent.isEmpty() || !std::isfinite(extent.width()) || !std::isfinite(extent.height())) {
    return false;
  }
  const double xPad = extent.width() > 0.0 ? extent.width() * 0.1 : 1.0;
  const double yPad = extent.height() > 0.0 ? extent.height() * 0.1 : 1.0;
  *out = QRectF(extent.xMinimum() - xPad, extent.yMinimum() - yPad,
                extent.width() + 2 * xPad, extent.height() + 2 * yPad);
  return true;
}

} // namespace paleo::qgis

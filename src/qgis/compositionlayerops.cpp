// 层：QGIS 封装
#include "compositionlayerops.h"

#include "algorithms/faciesmapping/faciesqa.h"
#include "mappingfeatureidentity.h"
#include "qgislayerservice.h"
#include "qgisprocessingservice.h"
#include "qgisstyleservice.h"

#include <QMetaType>
#include <QObject>
#include <QPair>
#include <QVariant>
#include <QVector>

#include <algorithm>
#include <memory>

#include <qgsabstractgeometry.h>
#include <qgscoordinatereferencesystem.h>
#include <qgscurve.h>
#include <qgsfeature.h>
#include <qgsfeatureiterator.h>
#include <qgsfield.h>
#include <qgsgeometry.h>
#include <qgsmaplayer.h>
#include <qgsmultipolygon.h>
#include <qgspoint.h>
#include <qgspolygon.h>
#include <qgsrasterlayer.h>
#include <qgsvectorlayer.h>

namespace paleo::qgis {

namespace {

void setErr(QString *error, const QString &message) {
  if (error) *error = message;
}

FaciesBoundaryFacts collectBoundaryFacts(QgsVectorLayer *vl, const QgsFeature &f) {
  FaciesBoundaryFacts facts;
  facts.fid = f.id();
  const int codeIdx = vl->fields().lookupField(QStringLiteral("facies_code"));
  if (codeIdx >= 0 && f.attribute(codeIdx).isValid()) {
    bool ok = false;
    const int code = f.attribute(codeIdx).toInt(&ok);
    facts.selfFaciesCode = ok ? code : -1;
  }
  const int kindIdx = vl->fields().lookupField(QStringLiteral("boundary_kind"));
  if (kindIdx >= 0) {
    facts.hasKind = true;
    const QVariant kind = f.attribute(kindIdx);
    facts.kind = kind.isValid() ? kind.toString() : QString();
  }
  const QgsGeometry geom = f.geometry();
  if (geom.type() == Qgis::GeometryType::Polygon && !geom.isNull()) {
    if (const QgsPolygon *poly = qgsgeometry_cast<const QgsPolygon *>(geom.constGet())) {
      if (const QgsCurve *ring = poly->exteriorRing()) {
        const QgsPoint first = ring->startPoint();
        const QgsPoint last = ring->endPoint();
        facts.ringClosed = first.x() == last.x() && first.y() == last.y();
      }
    }
    QgsFeature other;
    QgsFeatureIterator it = vl->getFeatures();
    while (it.nextFeature(other)) {
      if (other.id() == f.id()) continue;
      const QgsGeometry og = other.geometry();
      if (og.isNull() || !geom.intersects(og)) continue;
      const QgsGeometry shared = geom.intersection(og);
      if (shared.type() != Qgis::GeometryType::Line || shared.length() <= 0) continue;
      facts.hasAdjacent = true;
      int otherCode = -1;
      if (codeIdx >= 0 && other.attribute(codeIdx).isValid()) {
        bool ok = false;
        const int code = other.attribute(codeIdx).toInt(&ok);
        otherCode = ok ? code : -1;
      }
      if (otherCode >= 0 && facts.selfFaciesCode >= 0 && otherCode != facts.selfFaciesCode) {
        facts.adjacentFaciesDiffers = true;
        facts.adjacentFaciesCode = otherCode;
      }
    }
  }
  return facts;
}

std::vector<paleo::singlefactor::Point2> curveRingPoints(const QgsCurve *curve) {
  std::vector<paleo::singlefactor::Point2> pts;
  if (!curve) return pts;
  const int n = curve->numPoints();
  pts.reserve(static_cast<std::size_t>(std::max(n, 0)));
  for (int k = 0; k < n; ++k) {
    QgsPoint p;
    Qgis::VertexType type = Qgis::VertexType::Segment;
    if (curve->pointAt(k, p, type)) pts.push_back({p.x(), p.y()});
  }
  return pts;
}

} // namespace

void applyFaciesBoundaryStyleAndRepaint(QgisLayerService *layers, const QString &layerId) {
  if (!layers) return;
  if (auto *vl = qobject_cast<QgsVectorLayer *>(layers->layer(layerId))) {
    QgisStyleService::applyFaciesBoundaryStyle(vl);
    vl->triggerRepaint();
  }
}

paleo::VoidResult resolveCompositionLayerInput(QgisLayerService *layers,
                                               const QString &layerId,
                                               QVariant *layerHandleOut,
                                               QString *sourcePathOut) {
  QString errorText;
  QString *const error = &errorText;
  const QVariantMap ctx{{QStringLiteral("operation"), QStringLiteral("resolveCompositionLayerInput")}, {QStringLiteral("layerId"), layerId}};
  if (!layers) {
    return paleo::VoidResult::error(QStringLiteral("mapping_layer_unavailable"),
                                    QObject::tr("composition workflow is not bound to services"), ctx);
  }
  QgsMapLayer *layer = layers->instantiate(layerId, error);
  if (!layer) {
    return paleo::VoidResult::error(
        QStringLiteral("mapping_layer_unavailable"),
        errorText.isEmpty() ? QObject::tr("layer '%1' is not a vector layer").arg(layerId) : errorText, ctx);
  }
  if (layerHandleOut) *layerHandleOut = QVariant::fromValue(layer);
  if (sourcePathOut) *sourcePathOut = layer->source().section(QLatin1Char('|'), 0, 0);
  return paleo::VoidResult::ok(paleo::Unit{});
}

paleo::VoidResult snapshotCompositionLayerSource(QgisLayerService *layers,
                                                 const QString &layerId,
                                                 QString *uriOut,
                                                 QString *crsWktOut,
                                                 QString *providerOut,
                                                 QString *sourcePathOut) {
  QString errorText;
  QString *const error = &errorText;
  const QVariantMap ctx{{QStringLiteral("operation"), QStringLiteral("snapshotCompositionLayerSource")}, {QStringLiteral("layerId"), layerId}};
  if (!layers) {
    return paleo::VoidResult::error(QStringLiteral("mapping_layer_unavailable"),
                                    QObject::tr("composition workflow is not bound to services"), ctx);
  }
  QgsMapLayer *layer = layers->instantiate(layerId, error);
  if (!layer) {
    return paleo::VoidResult::error(
        QStringLiteral("mapping_layer_unavailable"),
        errorText.isEmpty() ? QObject::tr("failed to instantiate raster '%1'").arg(layerId) : errorText, ctx);
  }
  if (uriOut) *uriOut = layer->source();
  if (crsWktOut) *crsWktOut = layer->crs().toWkt();
  if (providerOut) *providerOut = layer->providerType();
  if (sourcePathOut) *sourcePathOut = layer->source().section(QLatin1Char('|'), 0, 0);
  return paleo::VoidResult::ok(paleo::Unit{});
}

paleo::VoidResult runFaciesPolygonizeWithOwnedLayers(QgisProcessingService *proc,
                                                     const QString &rasterLayerId,
                                                     const QString &rasterUri,
                                                     const QString &rasterCrsWkt,
                                                     const QString &constraintUri,
                                                     const QString &constraintProvider,
                                                     const QVariantMap &algParams,
                                                     const std::function<bool()> &cancelled,
                                                     const std::function<void(double)> &progress,
                                                     QString *outputPathOut) {
  QString errorText;
  QString *const error = &errorText;
  const QVariantMap ctx{{QStringLiteral("operation"), QStringLiteral("runFaciesPolygonizeWithOwnedLayers")}};
  if (!proc) {
    setErr(error, QObject::tr("composition workflow is not bound to services"));
    return paleo::VoidResult::error(QStringLiteral("mapping_polygonize_invalid_argument"), errorText, ctx);
  }
  QgsRasterLayer raster(rasterUri, QStringLiteral("facies"), QStringLiteral("gdal"));
  if (!raster.isValid()) {
    setErr(error, QObject::tr("failed to instantiate raster '%1'").arg(rasterLayerId));
    return paleo::VoidResult::error(QStringLiteral("mapping_layer_unavailable"), errorText, ctx);
  }
  if (!raster.crs().isValid() && !rasterCrsWkt.isEmpty()) {
    raster.setCrs(QgsCoordinateReferenceSystem::fromWkt(rasterCrsWkt));
  }
  std::unique_ptr<QgsVectorLayer> constraints;
  QVariantMap alg = algParams;
  alg.insert(QStringLiteral("INPUT"), QVariant::fromValue(static_cast<QgsMapLayer *>(&raster)));
  if (!constraintUri.isEmpty()) {
    constraints = std::make_unique<QgsVectorLayer>(
        constraintUri, QStringLiteral("constraints"),
        constraintProvider.isEmpty() ? QStringLiteral("ogr") : constraintProvider);
    if (!constraints->isValid()) {
      setErr(error, QObject::tr("failed to instantiate constraints '%1'").arg(constraintUri));
      return paleo::VoidResult::error(QStringLiteral("mapping_layer_unavailable"), errorText, ctx);
    }
    alg.insert(QStringLiteral("CONSTRAINTS"),
               QVariant::fromValue(static_cast<QgsMapLayer *>(constraints.get())));
  }
  QgisProcessingService::ProcessingHooks hooks;
  hooks.cancelled = cancelled;
  hooks.progress = progress;
  QString runErr;
  const QVariantMap results =
      proc->run(QStringLiteral("paleo:paleo_facies_polygonize"), alg, &runErr, hooks);
  if (results.isEmpty()) {
    setErr(error, !runErr.isEmpty() ? runErr : QObject::tr("facies polygonize produced no results"));
    return paleo::VoidResult::error(QStringLiteral("mapping_polygonize_failed"), errorText, ctx);
  }
  const QString outputPath = results.value(QStringLiteral("OUTPUT")).toString();
  if (outputPath.isEmpty()) {
    setErr(error, QObject::tr("facies polygonize returned no output path"));
    return paleo::VoidResult::error(QStringLiteral("mapping_polygonize_failed"), errorText, ctx);
  }
  QgsVectorLayer generated(outputPath + QStringLiteral("|layername=facies_polygons"),
                           QStringLiteral("facies"), QStringLiteral("ogr"));
  if (!MappingFeatureIdentity::ensure(&generated, error)) {
    return paleo::VoidResult::error(QStringLiteral("mapping_edit_failed"), errorText, ctx);
  }
  if (outputPathOut) *outputPathOut = outputPath;
  return paleo::VoidResult::ok(paleo::Unit{});
}

paleo::VoidResult saveFaciesAttributesOnLayer(
    QgisLayerService *layers,
    const QString &layerId,
    const QVariantMap &attrs,
    const std::function<QString(QString *)> &prepareEditing,
    const std::function<bool(const FaciesBoundaryFacts &, QString *)> &validateBoundary) {
  QString errorText;
  QString *const error = &errorText;
  const QVariantMap ctx{{QStringLiteral("operation"), QStringLiteral("saveFaciesAttributesOnLayer")}, {QStringLiteral("layerId"), layerId}};
  auto *vl = layers ? qobject_cast<QgsVectorLayer *>(layers->instantiate(layerId, error)) : nullptr;
  if (!vl) {
    if (error->isEmpty()) setErr(error, QObject::tr("layer '%1' is not a vector layer").arg(layerId));
    return paleo::VoidResult::error(QStringLiteral("mapping_layer_unavailable"), errorText, ctx);
  }
  QgsFeatureIds selected = vl->selectedFeatureIds();
  if (selected.isEmpty()) {
    setErr(error, QObject::tr("先在地图上选中要改相属性的要素（%1）").arg(layerId));
    return paleo::VoidResult::error(QStringLiteral("mapping_invalid_argument"), errorText, ctx);
  }
  if (!vl->isEditable() && !vl->startEditing()) {
    QString prepErr;
    const QString prepared = prepareEditing ? prepareEditing(&prepErr) : QString();
    if (prepared.isEmpty()) {
      setErr(error, QObject::tr("cannot start editing on '%1'（%2）").arg(layerId, prepErr));
      return paleo::VoidResult::error(QStringLiteral("mapping_edit_failed"), errorText, ctx);
    }
    vl = qobject_cast<QgsVectorLayer *>(layers->instantiate(layerId, error));
    if (!vl) {
      if (error->isEmpty()) {
        setErr(error, QObject::tr("failed to re-instantiate '%1' after preparing edit copy").arg(layerId));
      }
      return paleo::VoidResult::error(QStringLiteral("mapping_layer_unavailable"), errorText, ctx);
    }
    vl->select(selected);
    if (!vl->startEditing()) {
      setErr(error, QObject::tr("cannot start editing on '%1'").arg(layerId));
      return paleo::VoidResult::error(QStringLiteral("mapping_edit_failed"), errorText, ctx);
    }
  }

  struct FieldSpec {
    const char *key;
    const char *name;
    QMetaType::Type type;
  };
  const FieldSpec wanted[] = {
      {"facies_code", "facies_code", QMetaType::Int},
      {"facies_type", "facies_type", QMetaType::QString},
      {"comment", "comment", QMetaType::QString},
      {"boundary_kind", "boundary_kind", QMetaType::QString},
      {"transition_width", "transition_width", QMetaType::Double},
  };

  if (validateBoundary && (attrs.contains(QLatin1String("boundary_kind")) ||
                           attrs.contains(QLatin1String("transition_width")))) {
    for (const QgsFeatureId fid : selected) {
      const QgsFeature current = vl->getFeature(fid);
      const FaciesBoundaryFacts facts = collectBoundaryFacts(vl, current);
      if (!validateBoundary(facts, error)) {
        return paleo::VoidResult::error(QStringLiteral("mapping_edit_failed"), errorText, ctx);
      }
    }
  }

  QVector<QPair<int, QVariant>> writes;
  for (const FieldSpec &f : wanted) {
    if (!attrs.contains(QLatin1String(f.key))) continue;
    QVariant value = attrs.value(QLatin1String(f.key));
    if (value.typeId() == QMetaType::QString && f.type == QMetaType::Int) {
      bool ok = false;
      const int code = value.toInt(&ok);
      if (!ok) {
        setErr(error, QObject::tr("相代码须是整数：%1").arg(value.toString()));
        return paleo::VoidResult::error(QStringLiteral("mapping_invalid_argument"), errorText, ctx);
      }
      value = code;
    }
    int idx = vl->fields().lookupField(QLatin1String(f.name));
    if (idx < 0) {
      if (!vl->addAttribute(QgsField(QLatin1String(f.name), f.type))) {
        setErr(error, QObject::tr("cannot add field '%1' to %2").arg(QLatin1String(f.name), layerId));
        return paleo::VoidResult::error(QStringLiteral("mapping_edit_failed"), errorText, ctx);
      }
      idx = vl->fields().lookupField(QLatin1String(f.name));
      if (idx < 0) {
        setErr(error, QObject::tr("field '%1' not visible after add").arg(QLatin1String(f.name), layerId));
        return paleo::VoidResult::error(QStringLiteral("mapping_edit_failed"), errorText, ctx);
      }
    }
    if (vl->fields().fieldOrigin(idx) == Qgis::FieldOrigin::Expression ||
        vl->fields().fieldOrigin(idx) == Qgis::FieldOrigin::Join) {
      setErr(error, QObject::tr("字段「%1」为表达式或连接字段，不可写入").arg(QLatin1String(f.name)));
      return paleo::VoidResult::error(QStringLiteral("mapping_edit_failed"), errorText, ctx);
    }
    writes.append(qMakePair(idx, value));
  }

  if (!writes.isEmpty() && vl->dataProvider() &&
      !(vl->dataProvider()->capabilities() & Qgis::VectorProviderCapability::ChangeAttributeValues)) {
    setErr(error, QObject::tr("图层数据源不支持修改属性：%1").arg(layerId));
    return paleo::VoidResult::error(QStringLiteral("mapping_edit_failed"), errorText, ctx);
  }

  vl->beginEditCommand(QObject::tr("编辑相属性"));
  for (const auto &w : writes) {
    for (const QgsFeatureId fid : selected) {
      if (!vl->changeAttributeValue(fid, w.first, w.second)) {
        vl->destroyEditCommand();
        setErr(error, QObject::tr("要素 %1 字段「%2」写入失败").arg(fid).arg(vl->fields().at(w.first).name()));
        return paleo::VoidResult::error(QStringLiteral("mapping_edit_failed"), errorText, ctx);
      }
    }
  }
  vl->endEditCommand();

  if (attrs.contains(QLatin1String("boundary_kind")) ||
      attrs.contains(QLatin1String("transition_width"))) {
    QgisStyleService::applyFaciesBoundaryStyle(vl);
  }
  vl->triggerRepaint();
  return paleo::VoidResult::ok(paleo::Unit{});
}

paleo::VoidResult extractFaciesMapUnits(QgisLayerService *layers,
                                        const QString &layerId,
                                        std::vector<paleo::faciesmapping::FaciesMapUnit> *unitsOut,
                                        QHash<QString, std::size_t> *unitIndexOut) {
  using paleo::faciesmapping::FaciesMapUnit;
  QString errorText;
  QString *const error = &errorText;
  const QVariantMap ctx{{QStringLiteral("operation"), QStringLiteral("extractFaciesMapUnits")}, {QStringLiteral("layerId"), layerId}};
  if (!unitsOut || !unitIndexOut) {
    return paleo::VoidResult::error(QStringLiteral("mapping_invalid_argument"),
                                    QStringLiteral("map unit output pointers are required"), ctx);
  }
  unitsOut->clear();
  unitIndexOut->clear();
  auto *vl = layers ? qobject_cast<QgsVectorLayer *>(layers->instantiate(layerId, error)) : nullptr;
  if (!vl) {
    if (error->isEmpty()) {
      setErr(error, QObject::tr("层 '%1' 不是矢量层，无法核查相界").arg(layerId));
    }
    return paleo::VoidResult::error(QStringLiteral("mapping_layer_unavailable"), errorText, ctx);
  }
  if (vl->geometryType() != Qgis::GeometryType::Polygon) {
    setErr(error, QObject::tr("层 '%1' 不是面层——相界核查面向相多边形").arg(layerId));
    return paleo::VoidResult::error(QStringLiteral("mapping_layer_unavailable"), errorText, ctx);
  }
  const int codeIdx = vl->fields().lookupField(QStringLiteral("facies_code"));
  const int kindIdx = vl->fields().lookupField(QStringLiteral("boundary_kind"));
  const int widthIdx = vl->fields().lookupField(QStringLiteral("transition_width"));
  QgsFeature f;
  QgsFeatureIterator it = vl->getFeatures();
  while (it.nextFeature(f)) {
    FaciesMapUnit base;
    if (codeIdx >= 0 && f.attribute(codeIdx).isValid()) {
      bool ok = false;
      const int code = f.attribute(codeIdx).toInt(&ok);
      base.faciesCode = ok ? code : -1;
    }
    if (kindIdx >= 0 && f.attribute(kindIdx).isValid()) {
      base.boundaryKind = f.attribute(kindIdx).toString().toStdString();
    }
    if (widthIdx >= 0 && f.attribute(widthIdx).isValid() && !f.attribute(widthIdx).isNull()) {
      bool ok = false;
      const double width = f.attribute(widthIdx).toDouble(&ok);
      base.transitionWidth = ok ? width : 0.0;
    }
    const QString baseId = QString::number(f.id());
    const QgsGeometry geom = f.geometry();
    const QgsAbstractGeometry *g = geom.constGet();
    const auto appendPart = [&](const QgsPolygon *poly, const QString &regionId) {
      if (!poly) return;
      FaciesMapUnit part = base;
      part.regionId = regionId.toStdString();
      part.geometry.exterior.points = curveRingPoints(poly->exteriorRing());
      for (int h = 0; h < poly->numInteriorRings(); ++h) {
        paleo::singlefactor::Ring hole;
        hole.points = curveRingPoints(poly->interiorRing(h));
        part.geometry.holes.push_back(std::move(hole));
      }
      if (part.geometry.exterior.points.size() >= 3) {
        unitIndexOut->insert(regionId, unitsOut->size());
        unitsOut->push_back(std::move(part));
      }
    };
    if (const QgsMultiPolygon *mp = qgsgeometry_cast<const QgsMultiPolygon *>(g)) {
      for (int p = 0; p < mp->numGeometries(); ++p) {
        appendPart(qgsgeometry_cast<const QgsPolygon *>(mp->geometryN(p)),
                   QStringLiteral("%1.p%2").arg(baseId, QString::number(p)));
      }
    } else {
      appendPart(qgsgeometry_cast<const QgsPolygon *>(g), baseId);
    }
  }
  return paleo::VoidResult::ok(paleo::Unit{});
}

} // namespace paleo::qgis

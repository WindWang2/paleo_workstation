// 层：QGIS 封装
#include "sourcesinkfeatureeditutils.h"

#include <QVariant>
#include <QUndoStack>

#include <cmath>
#include <limits>

#include <qgsfeature.h>
#include <qgsfeatureiterator.h>
#include <qgsgeometry.h>
#include <qgspointxy.h>
#include <qgsvectorlayer.h>

namespace SourceSink
{

namespace
{

void setFieldIfPresent(QgsFeature &feature, const char *name, const QVariant &value)
{
  const int idx = feature.fields().indexOf(QLatin1String(name));
  if (idx >= 0)
    feature.setAttribute(idx, value);
}

QVariant optionalDoubleVar(double value)
{
  return std::isfinite(value) ? QVariant(value) : QVariant();
}

void applyOriginToFeature(QgsFeature &feature, const SourceOriginProvenance &origin)
{
  setFieldIfPresent(feature, "origin_kind", originKindToString(origin.kind));
  setFieldIfPresent(feature, "origin_section_id", origin.sectionId);
  setFieldIfPresent(feature, "origin_section_title", origin.sectionTitle);
  setFieldIfPresent(feature, "origin_marker_id", origin.markerId);
  setFieldIfPresent(feature, "origin_marker_label", origin.markerLabel);
  setFieldIfPresent(feature, "origin_twt_ms", optionalDoubleVar(origin.twtMs));
  setFieldIfPresent(feature, "origin_depth_m", optionalDoubleVar(origin.depthM));
  setFieldIfPresent(feature, "origin_horizon", origin.horizonName);
  setFieldIfPresent(feature, "origin_stale", origin.originStale ? 1 : 0);
  setFieldIfPresent(feature, "origin_stale_reason", origin.staleReason);
}

template<typename FeatureT, typename MakeFeature>
bool restoreLayerSnapshot(QgsVectorLayer *layer, const QVector<FeatureT> &features, MakeFeature makeFeature)
{
  if (!layer)
    return false;
  if (layer->isEditable())
    layer->rollBack(true);
  if (!layer->isEditable() && !layer->startEditing())
    return false;

  if (layer->undoStack())
    layer->undoStack()->beginMacro(QStringLiteral("恢复提交失败前源汇编辑快照"));

  bool ok = true;
  QgsFeatureIterator it = layer->getFeatures();
  QgsFeature feature;
  QgsFeatureIds existingIds;
  while (it.nextFeature(feature))
    existingIds.insert(feature.id());
  for (const QgsFeatureId fid : existingIds)
  {
    if (!layer->deleteFeature(fid))
    {
      ok = false;
      break;
    }
  }
  if (ok)
  {
    for (const FeatureT &domainFeature : features)
    {
      QgsFeature qgsFeature = makeFeature(layer, domainFeature);
      if (!layer->addFeature(qgsFeature))
      {
        ok = false;
        break;
      }
    }
  }
  if (layer->undoStack())
    layer->undoStack()->endMacro();
  layer->triggerRepaint();
  return ok;
}

} // namespace

QgsGeometry makeSourceSinkPolygonGeometry(const QPolygonF &polygon, const QVector<QPolygonF> &holes)
{
  QgsPolygonXY out;
  auto appendRing = [&out](const QPolygonF &rawRing) {
    const QPolygonF ring = closedRing(rawRing);
    QgsPolylineXY points;
    points.reserve(ring.size());
    for (const QPointF &point : ring)
      points.append(QgsPointXY(point.x(), point.y()));
    out.append(points);
  };
  appendRing(polygon);
  for (const QPolygonF &hole : holes)
    appendRing(hole);
  return QgsGeometry::fromPolygonXY(out);
}

QgsFeature makeSourceSessionFeature(QgsVectorLayer *layer, const SourceFeature &source)
{
  QgsFeature feature(layer->fields());
  setFieldIfPresent(feature, "feature_id", source.id);
  setFieldIfPresent(feature, "name", source.name);
  setFieldIfPresent(feature, "azimuthDeg", normalizeAzimuthDeg(source.azimuthDeg));
  setFieldIfPresent(feature, "link_id", source.linkId);
  setFieldIfPresent(feature, "note", source.note);
  setFieldIfPresent(feature, "color_hex", source.colorHex);
  applyOriginToFeature(feature, source.origin);
  feature.setGeometry(QgsGeometry::fromPointXY(QgsPointXY(source.point.x(), source.point.y())));
  return feature;
}

QgsFeature makeSinkSessionFeature(QgsVectorLayer *layer, const SinkFeature &sink)
{
  QgsFeature feature(layer->fields());
  setFieldIfPresent(feature, "feature_id", sink.id);
  setFieldIfPresent(feature, "name", sink.name);
  setFieldIfPresent(feature, "link_id", sink.linkId);
  setFieldIfPresent(feature, "note", sink.note);
  setFieldIfPresent(feature, "fill_hex", sink.fillColorHex);
  setFieldIfPresent(feature, "stroke_hex", sink.strokeColorHex);
  feature.setGeometry(makeSourceSinkPolygonGeometry(sink.polygon, sink.holes));
  return feature;
}

bool restoreSourceLayerSnapshot(QgsVectorLayer *layer, const QVector<SourceFeature> &sources)
{
  return restoreLayerSnapshot(layer, sources, [](QgsVectorLayer *vl, const SourceFeature &source) {
    return makeSourceSessionFeature(vl, source);
  });
}

bool restoreSinkLayerSnapshot(QgsVectorLayer *layer, const QVector<SinkFeature> &sinks)
{
  return restoreLayerSnapshot(layer, sinks, [](QgsVectorLayer *vl, const SinkFeature &sink) {
    return makeSinkSessionFeature(vl, sink);
  });
}

} // namespace SourceSink

// 层：QGIS 封装
#include "sourcesinkfeatureeditutils.h"
#include "sourcesinkgeom_internal.h"

#include <QVariant>
#include <QUndoStack>

#include <cmath>
#include <limits>

#include <qgsfeature.h>
#include <qgsfeatureiterator.h>
#include <qgsgeometry.h>
#include <qgspointxy.h>
#include <QColor>
#include <QFont>
#include <qgsfillsymbol.h>
#include <qgsfillsymbollayer.h>
#include <qgsmaplayer.h>
#include <qgsmarkersymbol.h>
#include <qgsmarkersymbollayer.h>
#include <qgspallabeling.h>
#include <qgsproperty.h>
#include <qgssinglesymbolrenderer.h>
#include <qgstextbuffersettings.h>
#include <qgstextformat.h>
#include <qgsvectorlayer.h>
#include <qgsvectorlayerlabeling.h>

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
  qgis_detail::applySinkOriginToFeature(feature, sink.origin);
  const bool asMulti = QgsWkbTypes::isMultiType(layer->wkbType());
  feature.setGeometry(qgis_detail::sinkPartsToQgsGeometry(effectiveSinkParts(sink), asMulti));
  return feature;
}

LayerEditSnapshot captureLayerEditSnapshot(QgsVectorLayer *layer)
{
  LayerEditSnapshot snapshot;
  if (!layer)
    return snapshot;
  snapshot.fields = layer->fields();
  QgsFeatureIterator it = layer->getFeatures();
  QgsFeature feature;
  while (it.nextFeature(feature))
    snapshot.features.append(feature);
  return snapshot;
}

bool restoreLayerEditSnapshot(QgsVectorLayer *layer, const LayerEditSnapshot &snapshot)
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
  // 用户在属性表新增但未落盘的字段随 rollBack 丢失，先按快照补回再重建要素。
  for (int i = 0; i < snapshot.fields.count() && ok; ++i)
  {
    const QgsField field = snapshot.fields.at(i);
    if (layer->fields().indexFromName(field.name()) >= 0)
      continue;

    // GeoPackage/SQLite 列名大小写不敏感。rollBack 可能恢复用户已在编辑
    // 缓冲区里替换掉的旧列（如 Name），快照则只保留替换列（name）；直接
    // 补列会在内存里形成大小写重复，修正原错误后重试提交仍被 provider 拒绝。
    int caseConflict = -1;
    for (int j = 0; j < layer->fields().count(); ++j)
    {
      if (layer->fields().at(j).name().compare(field.name(), Qt::CaseInsensitive) == 0)
      {
        caseConflict = j;
        break;
      }
    }
    if (caseConflict >= 0 && !layer->deleteAttribute(caseConflict))
    {
      ok = false;
      break;
    }
    if (!layer->addAttribute(field))
      ok = false;
  }

  if (ok)
  {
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
  }
  if (ok)
  {
    for (const QgsFeature &snapshotFeature : snapshot.features)
    {
      QgsFeature feature(layer->fields());
      feature.setGeometry(snapshotFeature.geometry());
      const QgsFields &targetFields = layer->fields();
      for (int i = 0; i < targetFields.count(); ++i)
      {
        const int srcIdx = snapshot.fields.indexFromName(targetFields.at(i).name());
        if (srcIdx >= 0 && srcIdx < snapshotFeature.attributes().size())
          feature.setAttribute(i, snapshotFeature.attribute(srcIdx));
      }
      if (!layer->addFeature(feature))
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


bool isSourceSinkLayerImpl(const QgsMapLayer *layer)
{
  if (!layer)
    return false;
  const QString pid = layer->customProperty(QStringLiteral("paleoLayerId")).toString();
  return pid.startsWith(QLatin1String("source_sink.")) &&
         (pid.endsWith(QLatin1String(".sources")) || pid.endsWith(QLatin1String(".sinks")));
}

bool isSourceLayerImpl(const QgsMapLayer *layer)
{
  if (!layer)
    return false;
  const QString pid = layer->customProperty(QStringLiteral("paleoLayerId")).toString();
  return pid.startsWith(QLatin1String("source_sink.")) && pid.endsWith(QLatin1String(".sources"));
}

bool isSinkLayerImpl(const QgsMapLayer *layer)
{
  if (!layer)
    return false;
  const QString pid = layer->customProperty(QStringLiteral("paleoLayerId")).toString();
  return pid.startsWith(QLatin1String("source_sink.")) && pid.endsWith(QLatin1String(".sinks"));
}

static void applyCompactFeatureLabeling(QgsVectorLayer *layer,
                                        const QString &exprOrField,
                                        bool isExpression,
                                        const QColor &textColor,
                                        bool isPoint)
{
  QgsPalLayerSettings pal;
  pal.fieldName = exprOrField;
  pal.isExpression = isExpression;
  pal.placement = isPoint ? Qgis::LabelPlacement::AroundPoint : Qgis::LabelPlacement::Horizontal;
  if (isPoint)
  {
    pal.dist = 2.5;
    pal.distUnits = Qgis::RenderUnit::Millimeters;
  }
  QgsTextFormat fmt;
  QFont f;
  f.setPointSizeF(8.5);
  fmt.setFont(f);
  fmt.setSize(8.5);
  fmt.setSizeUnit(Qgis::RenderUnit::Points);
  fmt.setColor(textColor);
  QgsTextBufferSettings buf;
  buf.setEnabled(true);
  buf.setSize(0.8);
  buf.setSizeUnit(Qgis::RenderUnit::Millimeters);
  buf.setColor(QColor(255, 255, 255, 220));
  fmt.setBuffer(buf);
  pal.setFormat(fmt);
  layer->setLabeling(new QgsVectorLayerSimpleLabeling(pal));
  layer->setLabelsEnabled(true);
}

void applySourceArrowStyleImpl(QgsVectorLayer *layer)
{
  if (!layer)
    return;
  auto *arrow = new QgsSimpleMarkerSymbolLayer(Qgis::MarkerShape::Arrow);
  arrow->setSize(8.0);
  arrow->setSizeUnit(Qgis::RenderUnit::Millimeters);
  arrow->setColor(QColor(QStringLiteral("#D94E28")));
  arrow->setStrokeColor(QColor(QStringLiteral("#6E220E")));
  arrow->setStrokeWidth(0.45);
  arrow->setDataDefinedProperty(QgsSymbolLayer::Property::Angle,
                                QgsProperty::fromField(QStringLiteral("azimuthDeg")));
  arrow->setDataDefinedProperty(
      QgsSymbolLayer::Property::FillColor,
      QgsProperty::fromExpression(QStringLiteral("coalesce(nullif(trim(\"color_hex\"), ''), '#D94E28')")));

  auto *anchor = new QgsSimpleMarkerSymbolLayer(Qgis::MarkerShape::Circle);
  anchor->setSize(2.6);
  anchor->setSizeUnit(Qgis::RenderUnit::Millimeters);
  anchor->setColor(QColor(QStringLiteral("#FFFFFF")));
  anchor->setStrokeColor(QColor(QStringLiteral("#6E220E")));
  anchor->setStrokeWidth(0.5);

  QgsSymbolLayerList layers;
  layers.append(arrow);
  layers.append(anchor);
  auto *symbol = new QgsMarkerSymbol(layers);
  layer->setRenderer(new QgsSingleSymbolRenderer(symbol));
  applyCompactFeatureLabeling(
      layer,
      QStringLiteral("trim(coalesce(\"name\", '')) || CASE WHEN \"azimuthDeg\" IS NOT NULL THEN ' (' || round(\"azimuthDeg\", 0) || '°)' ELSE '' END"),
      true, QColor(QStringLiteral("#5C1D0C")), true);
}

void applySinkPolygonStyleImpl(QgsVectorLayer *layer)
{
  if (!layer)
    return;
  auto *fill = new QgsSimpleFillSymbolLayer();
  fill->setColor(QColor(43, 124, 179, 72));
  fill->setStrokeColor(QColor(QStringLiteral("#1B5E8A")));
  fill->setStrokeWidth(0.7);
  fill->setStrokeWidthUnit(Qgis::RenderUnit::Millimeters);
  fill->setDataDefinedProperty(
      QgsSymbolLayer::Property::FillColor,
      QgsProperty::fromExpression(QStringLiteral("set_color_part(coalesce(nullif(trim(\"fill_hex\"), ''), '#2B7CB3'), 'alpha', 72)")));
  fill->setDataDefinedProperty(
      QgsSymbolLayer::Property::StrokeColor,
      QgsProperty::fromExpression(QStringLiteral("coalesce(nullif(trim(\"stroke_hex\"), ''), '#1B5E8A')")));

  QgsSymbolLayerList layers;
  layers.append(fill);
  auto *symbol = new QgsFillSymbol(layers);
  layer->setRenderer(new QgsSingleSymbolRenderer(symbol));
  applyCompactFeatureLabeling(layer, QStringLiteral("name"), false, QColor(QStringLiteral("#144666")), false);
}

namespace qgis_detail
{

bool sourceGeometryAndProvenanceUnchanged( QgsVectorLayer *vl, qint64 fid, const SourceFeature &source )
{
  if ( !vl )
    return false;
  const QgsFeature cur = vl->getFeature( fid );
  if ( !cur.isValid() || cur.geometry().isNull() )
    return false;
  const QgsPointXY pt = cur.geometry().asPoint();
  if ( std::hypot( pt.x() - source.point.x(), pt.y() - source.point.y() ) > 1e-6 )
    return false;
  const int nameIdx = vl->fields().indexOf( QStringLiteral( "name" ) );
  if ( nameIdx >= 0 && cur.attribute( nameIdx ).toString() != source.name )
    return false;
  if ( vl->fields().indexOf( QStringLiteral( "origin_kind" ) ) < 0 )
    return true;
  const SourceOriginProvenance curO = readSourceOriginFromFeature( cur );
  const SourceOriginProvenance &wantO = source.origin;
  const auto sameOptDouble = []( double a, double b ) {
    const bool fa = std::isfinite( a );
    const bool fb = std::isfinite( b );
    if ( !fa && !fb ) return true;
    return fa && fb && std::abs( a - b ) <= 1e-6;
  };
  return curO.kind == wantO.kind && curO.sectionId == wantO.sectionId &&
         curO.sectionTitle == wantO.sectionTitle && curO.markerId == wantO.markerId &&
         curO.markerLabel == wantO.markerLabel && sameOptDouble( curO.twtMs, wantO.twtMs ) &&
         sameOptDouble( curO.depthM, wantO.depthM ) && curO.horizonName == wantO.horizonName &&
         curO.originStale == wantO.originStale && curO.staleReason == wantO.staleReason;
}

} // namespace qgis_detail

} // namespace SourceSink

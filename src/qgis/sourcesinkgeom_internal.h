// 层：QGIS 封装
#pragma once

#include "../domain/sourcesink/sourcesinksystem.h"

#include <QHash>
#include <QVector>

#include <qgsfeature.h>
#include <qgsfeatureid.h>
#include <qgsgeometry.h>

class QgsMapCanvas;
class QgsVectorLayer;

namespace SourceSink::qgis_detail
{

QVector<SinkPolygonPart> qgsGeometryToSinkParts( const QgsGeometry &rawGeom );
QgsGeometry sinkPartsToQgsGeometry( const QVector<SinkPolygonPart> &parts, bool asMulti );
bool stampMissingOrDuplicateIds( QgsVectorLayer *vl, bool isSink,
                                 const QHash<QgsFeatureId, QString> &preIds );
void applySourceOriginToFeature( QgsFeature &feat, const SourceOriginProvenance &o );
void applySinkOriginToFeature( QgsFeature &feat, const SinkOriginProvenance &o );
QgsAttributeMap sourceOriginAttrMap( const QgsFields &fields, const SourceOriginProvenance &o );
QgsAttributeMap sinkOriginAttrMap( const QgsFields &fields, const SinkOriginProvenance &o );
SourceOriginProvenance readSourceOriginFromFeature( const QgsFeature &f );
SinkOriginProvenance readSinkOriginFromFeature( const QgsFeature &f );
bool sourceGeometryAndProvenanceUnchanged( QgsVectorLayer *vl, qint64 fid, const SourceFeature &source );

// 绘源拖曳期实时预览覆盖物（箭杆 + 箭头两翼 + 起点白芯锚点 + 实时方位角浮标）。
class SourceDragPreviewItem;
SourceDragPreviewItem *createSourceDragPreviewItem( QgsMapCanvas *canvas );
void updateSourceDragPreviewItem( SourceDragPreviewItem *item, const QPointF &originMap,
                                  const QPointF &targetMap, double azimuthDeg );
void destroySourceDragPreviewItem( SourceDragPreviewItem *&item );

} // namespace SourceSink::qgis_detail

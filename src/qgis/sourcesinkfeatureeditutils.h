// 层：QGIS 封装
#pragma once

#include "../domain/sourcesink/sourcesinksystem.h"

#include <QPolygonF>
#include <QVector>

class QgsFeature;
class QgsGeometry;
class QgsVectorLayer;

namespace SourceSink
{

QgsGeometry makeSourceSinkPolygonGeometry(const QPolygonF &polygon, const QVector<QPolygonF> &holes);
QgsFeature makeSourceSessionFeature(QgsVectorLayer *layer, const SourceFeature &source);
QgsFeature makeSinkSessionFeature(QgsVectorLayer *layer, const SinkFeature &sink);

// 提交失败补偿：整体回滚当前 edit buffer，再按提交前领域快照重建。
bool restoreSourceLayerSnapshot(QgsVectorLayer *layer, const QVector<SourceFeature> &sources);
bool restoreSinkLayerSnapshot(QgsVectorLayer *layer, const QVector<SinkFeature> &sinks);

} // namespace SourceSink

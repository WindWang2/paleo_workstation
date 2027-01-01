// 层：QGIS 封装
#pragma once

#include "../domain/sourcesink/sourcesinksystem.h"

#include <QPolygonF>
#include <QVector>

#include <qgsfeature.h>
#include <qgsfields.h>

class QgsGeometry;
class QgsMapLayer;
class QgsVectorLayer;

namespace SourceSink
{

QgsGeometry makeSourceSinkPolygonGeometry(const QPolygonF &polygon, const QVector<QPolygonF> &holes);
QgsFeature makeSourceSessionFeature(QgsVectorLayer *layer, const SourceFeature &source);
QgsFeature makeSinkSessionFeature(QgsVectorLayer *layer, const SinkFeature &sink);

// 提交失败补偿快照：按图层原始 QgsFeature 全字段捕获（含用户在属性表新增的
// 字段及其值、无几何行），不做领域模型有损转换。
struct LayerEditSnapshot
{
  QgsFields fields;
  QList<QgsFeature> features;
};

LayerEditSnapshot captureLayerEditSnapshot(QgsVectorLayer *layer);

// 整体回滚当前 edit buffer，再按提交前快照重建：缺失字段先补回，要素属性按字段名对齐。
bool restoreLayerEditSnapshot(QgsVectorLayer *layer, const LayerEditSnapshot &snapshot);

bool isSourceSinkLayerImpl(const QgsMapLayer *layer);
bool isSourceLayerImpl(const QgsMapLayer *layer);
bool isSinkLayerImpl(const QgsMapLayer *layer);
void applySourceArrowStyleImpl(QgsVectorLayer *layer);
void applySinkPolygonStyleImpl(QgsVectorLayer *layer);

} // namespace SourceSink

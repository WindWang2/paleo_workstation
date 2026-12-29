// 层：QGIS 封装
#pragma once

#include "domain/paleoexport.h"
#include "../domain/result.h"

#include <QPointF>
#include <QString>
#include <QVariantList>
#include <QVariantMap>
#include <QVector>

#include <functional>

class EvidenceMapAdapter;
class QObject;
class QgisLayerService;
class QgisProjectService;

namespace paleo::facies {
struct ConsistencySample;
}

namespace paleo::qgis {

struct DraftFaciesPolygonRow {
  QVector<QVector<QPointF>> rings; // [0] = exterior, [1..] = holes
  QString regionId;
  int faciesCode = 0;
  double confidence = 0.0;
  int constraintInherited = 0;
  double areaM2 = 0.0;
  QString contourEvidence;
  QString constraintEvidence;
  QString sources;
  int voteCount = 0;
};

// 将草稿相图多边形写出为 GPKG（memory 图层 + QgsVectorFileWriter，头文件零 qgs*.h）。
PALEO_DATA_GIS_GUI_EXPORT paleo::VoidResult writeDraftFaciesGpkg(
    const QString &path,
    const QString &crsWkt,
    const QVector<DraftFaciesPolygonRow> &rows);

// 解析 WKT 面/多面（含内环；multipart 展开，仅保留 >= 3 顶点外环）。
PALEO_DATA_GIS_GUI_EXPORT QVector<QVector<QVector<QPointF>>> parsePolygonWktWithHoles(
    const QString &wkt);

using ConsistencyComputeFn = std::function<paleo::Result<QVariantMap>(
    const std::function<bool()> &cancel,
    const std::function<void(int)> &progress)>;

// 在 GUI 线程抓取井/地震相图层快照与坐标变换，返回可在 worker 线程执行的取样计算闭包。
PALEO_DATA_GIS_GUI_EXPORT paleo::Result<ConsistencyComputeFn> prepareFaciesConsistencyCompute(
    QgisLayerService *layers,
    QgisProjectService *project,
    const QString &wellId,
    const QString &seismicId,
    const QVariantList &schema,
    const QVariantMap &metadata,
    const std::function<QVariantMap(const QVector<paleo::facies::ConsistencySample> &samples,
                                    const QVariantList &schema)> &buildReport);

// QgsProject entry 读写封装。
PALEO_DATA_GIS_GUI_EXPORT bool writeProjectEntry(QgisProjectService *project,
                                             const QString &scope,
                                             const QString &key,
                                             const QString &value);
PALEO_DATA_GIS_GUI_EXPORT QString readProjectEntry(QgisProjectService *project,
                                               const QString &scope,
                                               const QString &key);

// 监听含 facies_code 字段的矢量层选择变化与销毁（自动防重并区分替换前旧层）。
PALEO_DATA_GIS_GUI_EXPORT void observeFaciesLayerSelection(
    QgisLayerService *layers,
    const QString &layerId,
    QObject *owner,
    const std::function<void()> &onSelectionChanged,
    const std::function<void()> &onDestroyed);

// 绑定证据适配器目标层（非矢量或不存在时传入 nullptr）。
PALEO_DATA_GIS_GUI_EXPORT void bindEvidenceLayer(EvidenceMapAdapter *adapter,
                                             QgisLayerService *layers,
                                             const QString &layerId);

// 解析并可选高亮证据目标要素（*missingFeatureOut = true 表示 featureUid 未命中）。
PALEO_DATA_GIS_GUI_EXPORT paleo::VoidResult resolveAndShowEvidenceTarget(
    EvidenceMapAdapter *primary,
    QgisLayerService *layers,
    const QString &layerId,
    const QString &featureUid,
    bool showOnMap,
    bool *hasVectorLayerOut,
    bool *missingFeatureOut,
    qint64 *featureIdOut);

// 显示图层树节点并高亮来源要素或整个图层。
PALEO_DATA_GIS_GUI_EXPORT paleo::VoidResult revealAndShowEvidenceSource(
    QgisProjectService *project,
    QgisLayerService *layers,
    EvidenceMapAdapter *source,
    const QString &layerId,
    const QString &featureUid,
    bool locate);

// 显示图层树节点并高亮命中目标矢量要素。
PALEO_DATA_GIS_GUI_EXPORT paleo::VoidResult revealAndShowEvidenceTarget(
    QgisProjectService *project,
    QgisLayerService *layers,
    EvidenceMapAdapter *primary,
    const QString &layerId,
    const QString &featureUid,
    bool locate);

// 实例化图层并高亮图谱节点对应的矢量图斑（非矢量时置 *notVectorOut = true）。
PALEO_DATA_GIS_GUI_EXPORT paleo::VoidResult showGraphVectorFeature(
    QgisLayerService *layers,
    EvidenceMapAdapter *primary,
    const QString &layerId,
    const QString &featureUid,
    bool locate,
    bool *notVectorOut);

} // namespace paleo::qgis

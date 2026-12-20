// 层：QGIS 封装
#pragma once

#include "domain/paleoexport.h"

#include <QList>
#include <QString>
#include <QVariant>
#include <QVariantList>
#include <QVariantMap>

#include <functional>

class QgisLayerService;
class QgisProjectService;

namespace paleo::qgis {

// 迁移矢量样式的层 id 入口：供 evolutionworkflow 调用，避免功能层直连 qgs*.h。
PALEO_DATA_GIS_EXPORT void applyMigrationVectorStyleToLayer(QgisLayerService *layers,
                                                            const QString &layerId);

// 工程脏标记（供功能层在不包含 qgsproject.h 下触发保存提示）。
PALEO_DATA_GIS_EXPORT void markProjectDirty(QgisProjectService *project);

// 图层自定义属性读写与层级图例（避免功能层为 customProperty 直连 qgsmaplayer.h）。
PALEO_DATA_GIS_EXPORT QVariant layerCustomProperty(QgisLayerService *layers,
                                                   const QString &layerId,
                                                   const QString &key,
                                                   const QVariant &fallback = {});
PALEO_DATA_GIS_EXPORT bool setLayerCustomProperty(QgisLayerService *layers,
                                                  const QString &layerId,
                                                  const QString &key,
                                                  const QVariant &value,
                                                  QString *error = nullptr);
PALEO_DATA_GIS_EXPORT bool removeLayerCustomProperty(QgisLayerService *layers,
                                                     const QString &layerId,
                                                     const QString &key);
PALEO_DATA_GIS_EXPORT QVariantList faciesHierarchyLegend(QgisLayerService *layers,
                                                         const QString &layerId,
                                                         const QVariantList &schema,
                                                         const QString &level);

// 矢量层只读查询辅助（头文件零 qgs*.h）。
PALEO_DATA_GIS_EXPORT bool hasVectorField(QgisLayerService *layers,
                                          const QString &layerId,
                                          const QString &fieldName);
PALEO_DATA_GIS_EXPORT bool isPolygonVectorLayer(QgisLayerService *layers,
                                                const QString &layerId);
PALEO_DATA_GIS_EXPORT QString readFeatureStringAttribute(QgisLayerService *layers,
                                                         const QString &layerId,
                                                         qint64 featureId,
                                                         const QString &fieldName);
PALEO_DATA_GIS_EXPORT QList<qint64> selectedVectorFeatureIds(QgisLayerService *layers,
                                                             const QString &layerId);
PALEO_DATA_GIS_EXPORT bool findFeatureIdByStringAttribute(QgisLayerService *layers,
                                                          const QString &layerId,
                                                          const QString &fieldName,
                                                          const QString &value,
                                                          bool requireFaciesIntervals,
                                                          qint64 *outFeatureId,
                                                          QString *error = nullptr);

// 读取含 facies_intervals 字段的矢量层全部行并经纯值映射函数转为 QVariantList。
PALEO_DATA_GIS_EXPORT QVariantList readWellPredictionRows(
    QgisLayerService *layers,
    const QString &layerId,
    const std::function<QVariantMap(const QVariantMap &attrs, qint64 featureId)> &mapper);

// 按纯属性谓词选择同层级相要素。
PALEO_DATA_GIS_EXPORT bool selectMatchingFeatures(
    QgisLayerService *layers,
    const QString &layerId,
    const std::function<QVariantMap(qint64 featureId)> &selectedAttrs,
    const std::function<bool(const QVariantMap &attrs)> &matches,
    QString *error = nullptr);

// 在单一编辑命令内批量设置选中相面的 facies_display_level 字段（缺字段时自动添加）。
PALEO_DATA_GIS_EXPORT bool setVectorFeatureDisplayMode(QgisLayerService *layers,
                                                       const QString &layerId,
                                                       const QList<qint64> &ids,
                                                       const QString &mode,
                                                       const QString &commandText,
                                                       QString *error = nullptr);

// 在单一编辑命令内对指定要素集合应用属性更新映射（回调返回 false 时整批回滚）。
PALEO_DATA_GIS_EXPORT bool editVectorFeatures(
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
    QString *error = nullptr);

// 检查 layerId 是否存在且可编辑、且包含指定字段（供调用方前置业务校验）。
PALEO_DATA_GIS_EXPORT bool checkEditableVectorLayer(QgisLayerService *layers,
                                                    const QString &layerId,
                                                    const QList<qint64> &ids,
                                                    bool requirePolygon,
                                                    QString *error = nullptr);

} // namespace paleo::qgis

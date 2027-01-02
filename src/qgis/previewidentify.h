// 层：QGIS 封装
#pragma once
#include "domain/paleoexport.h"

#include <QHash>
#include <QObject>
#include <QPointer>
#include <QSet>
#include <QSharedPointer>
#include <QString>
#include <QVariantMap>
#include <QVector>

#include <qgsfeature.h>
#include <qgsgeometry.h>
#include <qgspointxy.h>
#include <qgsrectangle.h>
#include <qgscoordinatereferencesystem.h>
#include <qgscoordinatetransformcontext.h>

class QgsMapLayer;
class QgsSpatialIndex;
class QgsVectorLayer;
class QgsRasterLayer;

// qgis/previewidentify — 预览画布 identify 的查询核心（P2 D2.5/D7.x/D6.4）。
//
// 点选/框选 → 命中要素列表（矢量属性 + 栅格取值）。矢量查询带按层缓存
// 的 QgsSpatialIndex（D6.4：大矢量层二次查询不再全表扫）；栅格点取值给
// 最近邻与双线性插值两档（D7.4）。
struct PreviewIdentifyResult
{
  // 弱引用：底图替换/图层销毁后自动置空，避免识别结果持有悬垂裸指针
  // （F6-1：切换/移除矢量底图后点「定位闪烁」会 UAF）。
  QPointer<QgsMapLayer> layer;
  QString layerName;

  // 矢量命中
  QgsFeatureId featureId = -1;
  QVariantMap attributes; // 字段名 → 值（已按层字段表翻译）
  QgsGeometry geometry;

  // 栅格命中（isRaster=true 时有效）
  bool isRaster = false;
  int rasterBand = 1;
  double rasterValueNearest = 0.0;
  double rasterValueBilinear = 0.0;
  bool rasterValid = false;
};

class PALEO_DATA_GIS_EXPORT PreviewIdentifyCore : public QObject
{
    Q_OBJECT
  public:
    explicit PreviewIdentifyCore( QObject *parent = nullptr );
    ~PreviewIdentifyCore() override;

    // 点选：容差矩形（局部网格米制）内的矢量要素 + 该点栅格值。
    // maxPerLayer：每层命中上限；<=0 = 不设每层上限（仅全局 200 条兜底）。
    // 悬停识别等交互路径必须显式传小值——密要素区不设每层上限时，单层即可
    // 吃满全局预算，且 bbox 内每个候选 fid 各发一次 provider 查询，GUI
    // 线程上一次停顿就是全量查询（D.20）。
    // \a sourceCrs / \a context：\a point 与容差矩形所在的 CRS（画布目标
    // CRS）及其变换上下文。给了就逐层变换到图层 CRS 再查（#72：混 CRS 画布
    // 下直接拿画布坐标问图层 = 错误位置采样或整体漏识别）；留空则按原样
    // 使用（单 CRS 画布的既有行为）。
    QVector<PreviewIdentifyResult> identifyPoint( const QList<QgsMapLayer *> &layers,
                                                  const QgsPointXY &point,
                                                  double toleranceMapUnits,
                                                  int maxPerLayer = 0,
                                                  const QgsCoordinateReferenceSystem &sourceCrs = QgsCoordinateReferenceSystem(),
                                                  const QgsCoordinateTransformContext &context = QgsCoordinateTransformContext() );
    // 框选：矩形相交要素（每层上限 maxPerLayer，按要素 id 截断）。
    // \a sourceCrs / \a context 同 identifyPoint：\a rect 所在的画布 CRS 与
    // 变换上下文，给了就逐层变换到图层 CRS 再查（QG-05-F03）。
    QVector<PreviewIdentifyResult> identifyRect( const QList<QgsMapLayer *> &layers,
                                                 const QgsRectangle &rect,
                                                 int maxPerLayer = 50,
                                                 const QgsCoordinateReferenceSystem &sourceCrs = QgsCoordinateReferenceSystem(),
                                                 const QgsCoordinateTransformContext &context = QgsCoordinateTransformContext() );

    // D6.4：按层空间索引缓存（层析构自动清理；要素编辑/提交自动失效——
    // #235；dropIndex 供换源后手工失效）。
    QgsSpatialIndex *ensureIndex( QgsVectorLayer *layer );
    void dropIndex( QgsMapLayer *layer );
    int indexCacheSize() const;

    // 栅格点取值（D7.4）：nearest=最近邻；bilinear 出参为双线性插值。
    static bool sampleRaster( QgsRasterLayer *layer, const QgsPointXY &point, int band,
                              double *nearest, double *bilinear );

  private:
    void hookLayerInvalidation( QgsVectorLayer *layer );

    QHash<QgsVectorLayer *, QSharedPointer<QgsSpatialIndex>> m_indexCache;
    QSet<QgsVectorLayer *> m_watched; // 已挂失效钩子的层（防重复挂）
};

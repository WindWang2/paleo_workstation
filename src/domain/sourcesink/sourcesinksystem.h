// 层：数据
#pragma once

#include "../paleoexport.h"
#include "../result.h"
#include "../sequenceframework.h"

#include <QJsonObject>
#include <QPointF>
#include <QPolygonF>
#include <QString>
#include <QVariantMap>
#include <QVector>
#include <limits>

// domain/sourcesink/ — 源汇沉积系统平面矢量模型（纯数据，无 QtWidgets/QGIS）。
//
// 契约要点：
//   · 新资产类型 "source_sink_system"，每格架单元一份系统文档（多源多汇，不强制成对）。
//   · 源（SourceFeature）几何仅为 Point，方向作为该点的属性 azimuthDeg ∈ [0, 360)
//     （顺时针自北，0=北、90=东）；箭头仅是该属性的符号表现，不另存方向线；不加供给强度。
//   · 汇（SinkFeature）几何为闭合 Polygon。
//   · 绑定 SequenceFramework 单元（frameworkAssetId/frameworkVersionId/unitId/unitPath）
//     并冗余 topHorizon/baseHorizon；单元改名或删除时保留 unitPath 供显示并标记 stale。
namespace SourceSink
{

inline constexpr int kSchemaVersion = 2;
inline constexpr const char *kAssetType = "source_sink_system";

enum class OriginKind
{
  Manual = 0,
  SeismicMarker = 1,
  Well = 2,
  Imported = 3,
};

PALEO_CORE_SDK_EXPORT QString originKindToString( OriginKind kind );
PALEO_CORE_SDK_EXPORT OriginKind originKindFromString( const QString &text );

struct PALEO_CORE_SDK_EXPORT SourceOriginProvenance
{
  OriginKind kind = OriginKind::Manual;
  QString sectionId;
  QString sectionTitle;
  QString markerId;
  QString markerLabel;
  double twtMs = std::numeric_limits<double>::quiet_NaN();
  double depthM = std::numeric_limits<double>::quiet_NaN();
  QString horizonName;
  bool originStale = false;
  QString staleReason; // "", "marker_moved", "marker_deleted"

  bool isSeismicMarker() const
  {
    return kind == OriginKind::SeismicMarker && !sectionId.isEmpty() && !markerId.isEmpty();
  }
  bool hasOrigin() const { return kind != OriginKind::Manual; }
};

struct PALEO_CORE_SDK_EXPORT FrameworkBinding
{
  QString frameworkAssetId;
  QString frameworkVersionId;
  QString unitId;
  QString unitPath;
  QString topHorizon;
  QString baseHorizon;
  bool stale = false;
  QString staleReason;

  bool isBound() const { return !unitId.isEmpty(); }
};

struct PALEO_CORE_SDK_EXPORT SourceFeature
{
  QString id;              // "src-1"
  QString name;
  QPointF point;           // 本地工程网格坐标下的点几何
  double azimuthDeg = 0.0; // [0, 360) 顺时针自北（方向作为点属性，无方向线）
  QString linkId;          // 可选关联标识（不强制源汇成对）
  QString note;
  QString colorHex;
  SourceOriginProvenance origin;
};

struct PALEO_CORE_SDK_EXPORT SinkFeature
{
  QString id;              // "snk-1"
  QString name;
  QPolygonF polygon;       // 本地工程网格坐标下的闭合外环多边形
  QVector<QPolygonF> holes; // 可选内环（孔洞），每个元素为闭合线性环
  QString linkId;          // 可选关联标识
  QString note;
  QString fillColorHex;
  QString strokeColorHex;
};

struct PALEO_CORE_SDK_EXPORT SystemDocument
{
  int schemaVersion = kSchemaVersion;
  QString title;
  QString crsWkt;
  FrameworkBinding binding;
  QVector<SourceFeature> sources;
  QVector<SinkFeature> sinks;

  bool isEmpty() const { return sources.isEmpty() && sinks.isEmpty(); }
};

// ---- 方位角与几何纯函数 ----
PALEO_CORE_SDK_EXPORT double normalizeAzimuthDeg( double deg );
PALEO_CORE_SDK_EXPORT double azimuthFromPoints( const QPointF &origin, const QPointF &target );
PALEO_CORE_SDK_EXPORT bool isValidPoint( const QPointF &p );
PALEO_CORE_SDK_EXPORT QPolygonF closedRing( const QPolygonF &poly );
PALEO_CORE_SDK_EXPORT double polygonSignedArea( const QPolygonF &poly );
PALEO_CORE_SDK_EXPORT paleo::VoidResult validatePolygon( const QPolygonF &poly );

// ---- 校验 ----
PALEO_CORE_SDK_EXPORT paleo::VoidResult validateSource( const SourceFeature &src );
PALEO_CORE_SDK_EXPORT paleo::VoidResult validateSink( const SinkFeature &snk );
PALEO_CORE_SDK_EXPORT paleo::VoidResult validateDocument( const SystemDocument &doc );

// ---- 地层格架单元绑定与漂移检测 ----
PALEO_CORE_SDK_EXPORT paleo::Result<FrameworkBinding> bindToFrameworkUnit(
    const SequenceFramework::Framework &fw,
    const QString &frameworkAssetId,
    const QString &frameworkVersionId,
    const QString &unitId );

PALEO_CORE_SDK_EXPORT void refreshFrameworkBinding(
    FrameworkBinding *binding,
    const SequenceFramework::Framework &fw,
    const QString &currentFrameworkAssetId,
    const QString &currentFrameworkVersionId );

// ---- 源点溯源漂移检测与一键对齐（不反向改写上游地震标注）----
PALEO_CORE_SDK_EXPORT bool refreshSourceOrigin(
    SourceFeature *src,
    const QPointF *latestLocalPoint,
    const QString &latestSectionTitle,
    const QString &latestMarkerLabel,
    bool markerExists,
    double moveEpsilon = 1e-2 );

PALEO_CORE_SDK_EXPORT bool realignSourceToOrigin(
    SourceFeature *src,
    const QPointF &latestLocalPoint,
    const QString &latestSectionTitle = QString(),
    const QString &latestMarkerLabel = QString() );

// ---- ID 分配 ----
PALEO_CORE_SDK_EXPORT QString nextSourceId( const SystemDocument &doc );
PALEO_CORE_SDK_EXPORT QString nextSinkId( const SystemDocument &doc );

// ---- WKT 往返（Point / Polygon）----
PALEO_CORE_SDK_EXPORT QString pointToWkt( const QPointF &p );
PALEO_CORE_SDK_EXPORT paleo::Result<QPointF> wktToPoint( const QString &wkt );
PALEO_CORE_SDK_EXPORT QString polygonToWkt( const QPolygonF &poly );
PALEO_CORE_SDK_EXPORT QString polygonToWkt( const QPolygonF &outer, const QVector<QPolygonF> &holes );
PALEO_CORE_SDK_EXPORT paleo::Result<QPolygonF> wktToPolygon( const QString &wkt );
PALEO_CORE_SDK_EXPORT paleo::Result<QVector<QPolygonF>> wktToPolygonRings( const QString &wkt );

// ---- JSON 与 Catalog extra 序列化（未知键前向兼容）----
PALEO_CORE_SDK_EXPORT QJsonObject toJson( const SystemDocument &doc );
PALEO_CORE_SDK_EXPORT paleo::Result<SystemDocument> fromJson( const QJsonObject &obj );
PALEO_CORE_SDK_EXPORT QVariantMap bindingToCatalogExtra( const SystemDocument &doc );
PALEO_CORE_SDK_EXPORT FrameworkBinding bindingFromCatalogExtra( const QVariantMap &extra );

} // namespace SourceSink

// 层：数据
#pragma once

#include "../paleoexport.h"
#include "../result.h"
#include "../sequenceframework.h"
#include "../stratigraphicunit.h"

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
//   · 汇（SinkFeature）几何为闭合 MultiPolygon（支持多部件与内环），并可选记录来源古地理图溯源。
//   · 绑定 SequenceFramework 单元（frameworkAssetId/frameworkVersionId/unitId/unitPath）
//     并冗余 topHorizon/baseHorizon；单元改名或删除时保留 unitPath 供显示并标记 stale。
namespace SourceSink
{

inline constexpr int kSchemaVersion = 3;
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

  // 两级地震层段直接绑定（schemeId/intervalId + 可选 secondaryTop/secondaryBottom）。
  // stratLevel: 0 = SequenceFramework/旧格架绑定，1 = 一级地震层段，2 = 二级地震层段。
  QString schemeId;
  QString schemeRevision;
  QString intervalId;
  QString secondaryTop;
  QString secondaryBottom;
  int stratLevel = 0;

  bool isBound() const { return !unitId.isEmpty(); }
  bool isStratigraphicUnit() const { return !schemeId.isEmpty() && !intervalId.isEmpty(); }
  bool isSecondaryStratUnit() const
  {
    return isStratigraphicUnit() && !secondaryTop.isEmpty() && !secondaryBottom.isEmpty();
  }
  paleo::strat::UnitSelection toUnitSelection() const;
  QString analysisKey() const;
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

enum class SinkOriginKind
{
  ManualDraw = 0,
  PaleogeographicMap = 1,
};

PALEO_CORE_SDK_EXPORT QString sinkOriginKindToString( SinkOriginKind kind );
PALEO_CORE_SDK_EXPORT SinkOriginKind sinkOriginKindFromString( const QString &text );

struct PALEO_CORE_SDK_EXPORT SinkPolygonPart
{
  QPolygonF exterior;       // 闭合外环（首尾一致，>= 4 点即 >= 3 相异顶点）
  QVector<QPolygonF> holes; // 0..M 个闭合内环（每个 >= 4 点即 >= 3 相异顶点）
};

struct PALEO_CORE_SDK_EXPORT SinkOriginProvenance
{
  SinkOriginKind kind = SinkOriginKind::ManualDraw;
  QString mapAssetId;
  QString mapTitle;
  QString mapVersionId;
  QString featureUid;
  QString faciesCode;
  QString faciesName;
  bool originStale = false;
  QString staleReason; // "", "version_updated", "asset_missing"

  bool isPaleogeographicMap() const
  {
    return kind == SinkOriginKind::PaleogeographicMap && !mapAssetId.trimmed().isEmpty();
  }
};

struct PALEO_CORE_SDK_EXPORT SinkFeature
{
  QString id;              // "snk-1"
  QString name;
  QPolygonF polygon;             // 兼容单外环调用方（多部件时与 parts.first().exterior 同步）
  QVector<SinkPolygonPart> parts; // v3 权威 MultiPolygon（支持多部件与内环）
  QString linkId;                // 可选关联标识
  QString note;
  QString fillColorHex;
  QString strokeColorHex;
  SinkOriginProvenance origin;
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

PALEO_CORE_SDK_EXPORT paleo::Result<FrameworkBinding> bindToStratigraphicUnit(
    const paleo::strat::UnitSelection &unit );

PALEO_CORE_SDK_EXPORT QString stratigraphicDisplayPath(
    const paleo::strat::UnitSelection &unit );

PALEO_CORE_SDK_EXPORT QJsonObject encodeBindingJson( const FrameworkBinding &binding );
PALEO_CORE_SDK_EXPORT FrameworkBinding decodeBindingJson( const QJsonObject &obj );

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

// ---- 汇多部件几何辅助 ----
PALEO_CORE_SDK_EXPORT QVector<SinkPolygonPart> effectiveSinkParts( const SinkFeature &sink );
PALEO_CORE_SDK_EXPORT void setSinkParts( SinkFeature *sink, const QVector<SinkPolygonPart> &parts );

// ---- 汇来源古地理图版本漂移检测（不自动修改汇几何）----
PALEO_CORE_SDK_EXPORT bool refreshSinkOrigin(
    SinkFeature *sink,
    const QString &currentVersionId,
    const QString &currentMapTitle,
    bool assetExists );

// ---- ID 分配 ----
PALEO_CORE_SDK_EXPORT QString nextSourceId( const SystemDocument &doc );
PALEO_CORE_SDK_EXPORT QString nextSinkId( const SystemDocument &doc );

// ---- WKT 往返（Point / Polygon / MultiPolygon）----
PALEO_CORE_SDK_EXPORT QString pointToWkt( const QPointF &p );
PALEO_CORE_SDK_EXPORT paleo::Result<QPointF> wktToPoint( const QString &wkt );
PALEO_CORE_SDK_EXPORT QString polygonToWkt( const QPolygonF &poly );
PALEO_CORE_SDK_EXPORT QString polygonToWkt( const QPolygonF &outer, const QVector<QPolygonF> &holes );
PALEO_CORE_SDK_EXPORT paleo::Result<QPolygonF> wktToPolygon( const QString &wkt );
PALEO_CORE_SDK_EXPORT paleo::Result<QVector<QPolygonF>> wktToPolygonRings( const QString &wkt );
PALEO_CORE_SDK_EXPORT QString multiPolygonToWkt( const QVector<SinkPolygonPart> &parts );
PALEO_CORE_SDK_EXPORT paleo::Result<QVector<SinkPolygonPart>> wktToMultiPolygon( const QString &wkt );

// ---- JSON 与 Catalog extra 序列化（未知键前向兼容）----
PALEO_CORE_SDK_EXPORT QJsonObject toJson( const SystemDocument &doc );
PALEO_CORE_SDK_EXPORT paleo::Result<SystemDocument> fromJson( const QJsonObject &obj );
PALEO_CORE_SDK_EXPORT QVariantMap bindingToCatalogExtra( const SystemDocument &doc );
PALEO_CORE_SDK_EXPORT FrameworkBinding bindingFromCatalogExtra( const QVariantMap &extra );

} // namespace SourceSink

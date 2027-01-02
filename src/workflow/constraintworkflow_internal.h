// 层：功能
#pragma once

#include <QDebug>
#include <QDir>
#include <QHash>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QObject>
#include <QSet>
#include <QJsonDocument>
#include <QJsonObject>
#include <QString>
#include <QStringList>
#include <QVariant>
#include <QVariantMap>

// NS1 里的 setError 调用的是 paleo::workflow_detail::setError（另一组跨 TU 内部
// 辅助，原先同 TU 可见）；独立成头后必须显式引入。
#include "workflows_internal.h"
#include "workflowerrors_internal.h"
#include "workflows.h"
#include "../metadata/constraintstore.h"
#include "../qgis/constraintlayerops.h"
#include "../qgis/qgislayerservice.h"
#include "../qgis/layervocabulary.h"

// 方向20 轮4：constraintworkflow.cpp 二次拆分时的跨 TU 内部辅助。
// 原为该 .cpp 顶部的匿名命名空间（NS1，60-120 行）——实测这 5 个短工具被拆出的
// 两段**共用**（作业面侧 62 处），故进共享头；全部 inline 以免跨 TU 重复符号
// （教训来自 datapreviewtabs_internal.h 那次 LNK2005）。
// 函数体与拆分前逐字一致，仅去一级缩进。

namespace paleo::constraint_detail
{
/// 约束编排/作业内部辅助；保持在约束专用头，不扩大通用 workflow 依赖面。
/// 与拆分前逐字一致，仅去一级缩进。
inline QString fileStem( const QString &path )
{
  const int slash = std::max( path.lastIndexOf( QLatin1Char( '/' ) ),
                              path.lastIndexOf( QLatin1Char( '\\' ) ) );
  const int dot = path.lastIndexOf( QLatin1Char( '.' ) );
  return dot > slash ? path.left( dot ) : path;
}

inline bool sameFile( const QString &left, const QString &right )
{
  if ( left.isEmpty() || right.isEmpty() )
    return false;
  return QDir::cleanPath( QFileInfo( left ).absoluteFilePath() ) ==
         QDir::cleanPath( QFileInfo( right ).absoluteFilePath() );
}

inline bool catalogPathMatches( const QString &projectDir, const QString &versionPath,
                         const QString &absolutePath )
{
  if ( versionPath.isEmpty() || absolutePath.isEmpty() )
    return false;
  const QDir base( projectDir );
  const QString stored = QDir::cleanPath( QDir::isAbsolutePath( versionPath )
                                             ? versionPath
                                             : base.absoluteFilePath( versionPath ) );
  const QString actual = QDir::cleanPath( QDir::isAbsolutePath( absolutePath )
                                             ? absolutePath
                                             : base.absoluteFilePath( absolutePath ) );
  return stored == actual;
}

inline void removeIfPresent( const QString &path )
{
  if ( !path.isEmpty() )
    QFile::remove( path );
}

inline QVariantMap readJsonObject( const QString &path, QString *error )
{
  QFile file( path );
  if ( !file.open( QIODevice::ReadOnly ) )
  {
    paleo::workflow_detail::setError( error, QStringLiteral( "无法读取 %1" ).arg( path ) );
    return {};
  }
  constexpr qint64 kMaxConstraintJsonBytes = 16 * 1024 * 1024;
  if ( file.size() > kMaxConstraintJsonBytes )
  {
    paleo::workflow_detail::setError( error, QStringLiteral( "JSON 文件过大：%1" ).arg( path ) );
    return {};
  }
  QJsonParseError parseError;
  const QJsonDocument document = QJsonDocument::fromJson( file.readAll(), &parseError );
  if ( parseError.error != QJsonParseError::NoError || !document.isObject() )
  {
    paleo::workflow_detail::setError( error, QStringLiteral( "不是 JSON 对象：%1" ).arg( path ) );
    return {};
  }
  return document.object().toVariantMap();
}

// PR-2.1：constraintworkflow.cpp 拆分为多个 TU 时的跨 TU 内部辅助。原为该 .cpp 的匿名命名空间
//（218-432 行），被拆出的各段共用，故并入本共享头；自由函数加 inline 以免重复符号，函数体逐字一致。
inline QString semanticForStoredType( const QString &type, const QVariantMap &lineParams )
{
  const QString given = lineParams.value( QStringLiteral( "semantic" ) ).toString();
  if ( !given.isEmpty() )
    return given;
  if ( type == QLatin1String( "break_line" ) || type == QLatin1String( "hard_barrier" ) )
    return QStringLiteral( "hard_barrier" );
  if ( type == QLatin1String( "direction_line" ) || type == QLatin1String( "direction_guide" ) )
    return QStringLiteral( "direction_guide" );
  return type;
}

inline QString storageTypeForSemantic( const QString &semantic )
{
  if ( semantic == QLatin1String( "hard_barrier" ) || semantic == QLatin1String( "break_line" ) )
    return QStringLiteral( "break_line" );
  if ( semantic == QLatin1String( "direction_guide" ) || semantic == QLatin1String( "direction_line" ) )
    return QStringLiteral( "direction_line" );
  return semantic;
}

inline bool isPersistedConstraintType( const QString &type )
{
  return type == QLatin1String( "break_line" ) || type == QLatin1String( "direction_line" ) ||
         type == QLatin1String( "hard_barrier" ) || type == QLatin1String( "direction_guide" ) ||
         type == QLatin1String( "interpretive_boundary" ) || type == QLatin1String( "contour_stop" ) ||
         type == QLatin1String( "cartographic_detour" );
}

inline bool knownConstraintSemantic( const QString &semantic )
{
  return semantic == QLatin1String( "hard_barrier" ) || semantic == QLatin1String( "direction_guide" ) ||
         semantic == QLatin1String( "interpretive_boundary" ) || semantic == QLatin1String( "contour_stop" ) ||
         semantic == QLatin1String( "cartographic_detour" );
}

// PR-2.1：拆分 TU 共用后该辅助进入头文件；错误文案出参命名为 message，不扩大头文件 legacy QString* error 点位。
inline QString lineParamsJson( const QString &type, const QVariantMap &lineParams, QString *message )
{
  const int schema = lineParams.value( QStringLiteral( "schemaVersion" ), 1 ).toInt();
  if ( schema > 1 )
  {
    if ( message )
      *message = QObject::tr( "不认识的约束参数版本：%1" ).arg( schema );
    return QString();
  }
  const QString semantic = semanticForStoredType( type, lineParams );
  if ( !knownConstraintSemantic( semantic ) )
  {
    if ( message )
      *message = QObject::tr( "未知约束语义：%1" ).arg( semantic );
    return QString();
  }
  QVariantMap stored = lineParams;
  stored.insert( QStringLiteral( "schemaVersion" ), 1 );
  stored.insert( QStringLiteral( "semantic" ), semantic );
  if ( !stored.contains( QStringLiteral( "enabled" ) ) )
    stored.insert( QStringLiteral( "enabled" ), true );
  // 上游 BLK_MODE 缺省 = full_block（constraint_semantics.py：未知/缺省
  // 一律按硬隔断处理）。只挂到硬隔断语义上，方向线不写 blockMode。
  if ( semantic == QLatin1String( "hard_barrier" ) &&
       !stored.contains( QStringLiteral( "blockMode" ) ) )
    stored.insert( QStringLiteral( "blockMode" ), QStringLiteral( "full_block" ) );
  if ( !stored.contains( QStringLiteral( "ratio" ) ) )
    stored.insert( QStringLiteral( "ratio" ), semantic == QLatin1String( "direction_guide" ) ? 8.0 : 1.0 );
  if ( !stored.contains( QStringLiteral( "influenceRadius" ) ) )
    stored.insert( QStringLiteral( "influenceRadius" ), 0.0 );
  if ( !stored.contains( QStringLiteral( "coreRadius" ) ) )
    stored.insert( QStringLiteral( "coreRadius" ), 0.0 );
  if ( !stored.contains( QStringLiteral( "softStrength" ) ) )
    stored.insert( QStringLiteral( "softStrength" ), 0.35 );
  if ( !stored.contains( QStringLiteral( "softRadius" ) ) )
    stored.insert( QStringLiteral( "softRadius" ), 0.0 );
  if ( !stored.contains( QStringLiteral( "displayBuffer" ) ) )
    stored.insert( QStringLiteral( "displayBuffer" ), 0.0 );
  if ( !stored.contains( QStringLiteral( "cartographicBuffer" ) ) )
    stored.insert( QStringLiteral( "cartographicBuffer" ), 0.0 );
  return QString::fromUtf8( QJsonDocument( QJsonObject::fromVariantMap( stored ) ).toJson( QJsonDocument::Compact ) );
}

inline QString constraintLayerTitle(const QString &horizon)
{
  return ConstraintWorkflow::tr("%1 约束线").arg(horizon);
}

// #742：层位几何类型快照。all 含空几何的类型（OGR 定型口径），present 只计
// 非空几何（伴随视图口径）；mainType 缓存主层探针结果，避免每次重开 OGR。
struct ConstraintGeometryTypes
{
  QString storeKey;
  quint64 revision = 0;
  QSet<paleo::qgis::ConstraintGeomKind> all;
  QSet<paleo::qgis::ConstraintGeomKind> present;
  bool probed = false;
  QString probedSource;
  paleo::qgis::ConstraintGeomKind probedMainType = paleo::qgis::ConstraintGeomKind::Unknown;
};

inline QString constraintStoreKey(const ConstraintStore *store)
{
  return QDir::cleanPath(QFileInfo(store->gpkgPath()).absoluteFilePath());
}

inline ConstraintGeometryTypes scanConstraintGeometryTypes(const QVector<QVariantMap> &rows)
{
  ConstraintGeometryTypes types;
  for (const QVariantMap &row : rows)
  {
    paleo::qgis::ConstraintGeomKind kind = paleo::qgis::ConstraintGeomKind::Unknown;
    bool isNullOrEmpty = true;
    paleo::qgis::inspectConstraintWkt(row.value(QStringLiteral("wkt")).toString(), &kind, &isNullOrEmpty);
    types.all.insert(kind);
    if (!isNullOrEmpty)
      types.present.insert(kind);
  }
  return types;
}

inline QString constraintSource(const ConstraintStore *store, const ConstraintGeometryTypes &geometry, const QString &subset)
{
  using paleo::qgis::ConstraintGeomKind;
  const QSet<ConstraintGeomKind> &types = geometry.all;
  QString source = QStringLiteral("%1|layername=constraints").arg(store->gpkgPath());
  // OGR 从全表首要素推断类型；单一几何层位显式定型，空约束层默认是线。
  if (types.isEmpty() || types == QSet<ConstraintGeomKind>{ConstraintGeomKind::Line})
    source += QStringLiteral("|geometrytype=LineString");
  else if (types == QSet<ConstraintGeomKind>{ConstraintGeomKind::Point})
    source += QStringLiteral("|geometrytype=Point");
  else if (types == QSet<ConstraintGeomKind>{ConstraintGeomKind::Polygon})
    source += QStringLiteral("|geometrytype=Polygon");
  return source + subset;
}

// 混合几何层位的主层不按类型过滤，以覆盖全部行；伴随矢量视图补齐
// 主层渲染类型之外的点/线/面。单一几何层位则使用明确的类型，避免空表推断。
inline QString constraintGeometryViewSuffix( paleo::qgis::ConstraintGeomKind type )
{
  using paleo::qgis::ConstraintGeomKind;
  switch ( type )
  {
    case ConstraintGeomKind::Point:
      return QStringLiteral( "point" );
    case ConstraintGeomKind::Line:
      return QStringLiteral( "line" );
    case ConstraintGeomKind::Polygon:
      return QStringLiteral( "polygon" );
    default:
      return {};
  }
}

inline void syncConstraintGeometryViews( QgisLayerService *layers, ConstraintStore *store, const QString &horizon,
                                  ConstraintGeometryTypes &geometry )
{
  using paleo::qgis::ConstraintGeomKind;
  if ( !layers || !store || horizon.isEmpty() )
    return;
  const QString base = QStringLiteral( "%1|layername=constraints" ).arg( store->gpkgPath() );
  const QString subset = paleo::workflow_detail::constraintHorizonSubsetSuffix( horizon );
  if ( subset.isEmpty() )
  {
    qWarning() << "[ConstraintWorkflow] horizon not representable in subset URI, skip view sync:" << horizon;
    return;
  }
  const QSet<ConstraintGeomKind> &present = geometry.present;
  ConstraintGeomKind mainType = ConstraintGeomKind::Unknown;
  if ( !present.isEmpty() )
  {
    const QString source = constraintSource( store, geometry, subset );
    if ( !geometry.probed || geometry.probedSource != source )
    {
      geometry.probed = true;
      geometry.probedSource = source;
      geometry.probedMainType = paleo::qgis::probeVectorGeometryType( source );
    }
    mainType = geometry.probedMainType;
  }
  const ConstraintGeomKind liveType =
      paleo::qgis::liveVectorGeometryType( layers, QStringLiteral( "constraints.%1" ).arg( horizon ) );
  if ( liveType != ConstraintGeomKind::Unknown )
    mainType = liveType;
  static const struct
  {
    ConstraintGeomKind type;
    const char *ogrName;
    const char *title;
  } kViews[] = { { ConstraintGeomKind::Point, "Point", "约束（点）" },
                 { ConstraintGeomKind::Line, "LineString", "约束（线）" },
                 { ConstraintGeomKind::Polygon, "Polygon", "约束（面）" } };
  for ( const auto &view : kViews )
  {
    const QString layerId =
        QStringLiteral( "%1%2.%3" ).arg( PaleoLayerVocabulary::kConstraintGeometryViewPrefix, horizon, constraintGeometryViewSuffix( view.type ) );
    if ( present.contains( view.type ) && view.type != mainType )
    {
      LayerDeclaration decl;
      decl.layerId = layerId;
      decl.horizon = horizon;
      decl.type = QStringLiteral( "vector" );
      decl.source = base + QStringLiteral( "|geometrytype=%1" ).arg( QLatin1String( view.ogrName ) ) + subset;
      decl.group = PaleoLayerVocabulary::kConstraintsGroup;
      decl.title = QStringLiteral( "%1 · %2" ).arg( QString::fromUtf8( view.title ), horizon );
      const LayerDeclaration existing = layers->declaration( layerId );
      if ( existing.source != decl.source || existing.title != decl.title )
      {
        QString declareError;
        if ( !layers->declare( decl, &declareError ) )
        {
          qWarning() << "[ConstraintWorkflow] constraint geometry view declare failed:"
                     << layerId << declareError;
          paleo::workflow_detail::raiseToErrorHub(
              ErrorHub::Level::Warning, QStringLiteral( "constraint" ),
              QObject::tr( "图层声明失败 %1：%2" ).arg( layerId, declareError ), QString() );
        }
      }
    }
    else if ( !layers->declaration( layerId ).layerId.isEmpty() )
    {
      layers->removeDeclaration( layerId );
    }
  }
}

} // namespace paleo::constraint_detail

// PR-2.1：GeometryTypeCache 定义自 constraintworkflow.cpp 移入，供拆分 TU 访问 m_geometryTypes。
struct ConstraintWorkflow::GeometryTypeCache
{
  QHash<QString, paleo::constraint_detail::ConstraintGeometryTypes> byHorizon;
  int parses = 0;

  // rows 非空 = 调用方刚按该层位读出的当前行，未命中时直接用它解析（不再重读）。
  paleo::constraint_detail::ConstraintGeometryTypes &lookup( ConstraintStore *store, const QString &horizon,
                                   const QVector<QVariantMap> *rows = nullptr )
  {
    const QString key = paleo::constraint_detail::constraintStoreKey( store );
    const quint64 revision = ConstraintStore::revision( store->gpkgPath() );
    auto it = byHorizon.find( horizon );
    if ( it != byHorizon.end() && it->storeKey == key && it->revision == revision )
      return *it;
    paleo::constraint_detail::ConstraintGeometryTypes fresh = paleo::constraint_detail::scanConstraintGeometryTypes( rows ? *rows : store->load( horizon ) );
    ++parses;
    fresh.storeKey = key;
    fresh.revision = revision;
    return *byHorizon.insert( horizon, fresh );
  }

  // 只查不建：store 自上次解析后未被写过才返回条目。
  paleo::constraint_detail::ConstraintGeometryTypes *peek( ConstraintStore *store, const QString &horizon )
  {
    auto it = byHorizon.find( horizon );
    if ( it == byHorizon.end() || it->storeKey != paleo::constraint_detail::constraintStoreKey( store ) ||
         it->revision != ConstraintStore::revision( store->gpkgPath() ) )
      return nullptr;
    return &*it;
  }
};



// 层：数据
#include "sequenceframework.h"

#include <QCoreApplication>
#include <QJsonArray>
#include <QJsonDocument>

#include <algorithm>
#include <cmath>
#include <limits>

namespace SequenceFramework
{

namespace
{

  // 用户可见文案统一走 tr()（C.3 / #589）：fromJson 的错误消息经
  // catalog/frameworkstore.cpp:93 → sequenceframeworkpanel.cpp:383
  // 「格架载入失败：%1」直达用户，但它是「值返回函数」——首参不是
  // setter/控件构造，tools/check_i18n.py 的三类入口模式扫不到，
  // lupdate 也只认 QCoreApplication::translate。
  QString tr( const char *s )
  {
    return QCoreApplication::translate( "SequenceFramework", s );
  }

  // 同级排序：ordinal 升序，ordinal 相等按 name（稳定、可复现）。
  void sortSiblings( QVector<FrameworkUnit> &out )
  {
    std::stable_sort( out.begin(), out.end(), []( const FrameworkUnit &a, const FrameworkUnit &b ) {
      if ( a.ordinal != b.ordinal )
        return a.ordinal < b.ordinal;
      return a.name.localeAwareCompare( b.name ) < 0;
    } );
  }

  QString levelToken( UnitLevel level )
  {
    return level == UnitLevel::SystemsTract ? QStringLiteral( "systems_tract" )
                                            : QStringLiteral( "sequence" );
  }

  UnitLevel levelFromToken( const QString &token, bool *ok )
  {
    if ( token == QLatin1String( "systems_tract" ) )
    {
      *ok = true;
      return UnitLevel::SystemsTract;
    }
    if ( token == QLatin1String( "sequence" ) )
    {
      *ok = true;
      return UnitLevel::Sequence;
    }
    *ok = false;
    return UnitLevel::Sequence;
  }
} // namespace

QVector<FrameworkUnit> rootsOf( const Framework &fw )
{
  QVector<FrameworkUnit> out;
  for ( const FrameworkUnit &u : fw.units )
    if ( u.parentId.isEmpty() )
      out.append( u );
  sortSiblings( out );
  return out;
}

QVector<FrameworkUnit> childrenOf( const Framework &fw, const QString &parentId )
{
  if ( parentId.isEmpty() )
    return rootsOf( fw );
  QVector<FrameworkUnit> out;
  for ( const FrameworkUnit &u : fw.units )
    if ( u.parentId == parentId )
      out.append( u );
  sortSiblings( out );
  return out;
}

const FrameworkUnit *unitById( const Framework &fw, const QString &id )
{
  if ( id.isEmpty() )
    return nullptr;
  for ( const FrameworkUnit &u : fw.units )
    if ( u.id == id )
      return &u;
  return nullptr;
}

const MarkerBed *markerById( const Framework &fw, const QString &id )
{
  if ( id.isEmpty() )
    return nullptr;
  for ( const MarkerBed &m : fw.markers )
    if ( m.id == id )
      return &m;
  return nullptr;
}

QString unitPath( const Framework &fw, const QString &id )
{
  const FrameworkUnit *u = unitById( fw, id );
  if ( u == nullptr )
    return QString();
  // 只两级：父名 + 自身名。父缺失（悬空 parentId）时如实只回自身名。
  const FrameworkUnit *parent = u->parentId.isEmpty() ? nullptr : unitById( fw, u->parentId );
  if ( parent == nullptr )
    return u->name;
  return parent->name + QStringLiteral( " / " ) + u->name;
}

int depthOf( const Framework &fw, const QString &id )
{
  const FrameworkUnit *u = unitById( fw, id );
  if ( u == nullptr )
    return -1;
  return u->parentId.isEmpty() ? 0 : 1;
}

bool isLeaf( const Framework &fw, const QString &id )
{
  for ( const FrameworkUnit &u : fw.units )
    if ( u.parentId == id )
      return false;
  return unitById( fw, id ) != nullptr;
}

QVector<FrameworkUnit> leavesOf( const Framework &fw )
{
  QVector<FrameworkUnit> out;
  for ( const FrameworkUnit &u : fw.units )
    if ( isLeaf( fw, u.id ) )
      out.append( u );
  return out;
}

QStringList horizonsCoveredBy( const Framework &fw, const QString &unitId,
                               const QStringList &horizons )
{
  QStringList out;
  const FrameworkUnit *u = unitById( fw, unitId );
  if ( u == nullptr )
    return out;
  const int top = horizons.indexOf( u->topBoundary );
  if ( top < 0 )
    return out; // 顶界不在集合 → 区间无从定义，由诊断报 BoundaryOutsideSet
  int end = horizons.size();
  if ( !u->baseBoundary.isEmpty() )
  {
    const int base = horizons.indexOf( u->baseBoundary );
    if ( base < 0 )
      return out; // 底界不在集合 → 同上
    end = base;   // 底界归下一单元
  }
  for ( int i = top; i < end && i < horizons.size(); ++i )
    out.append( horizons.at( i ) );
  return out;
}

QHash<QString, QStringList> horizonUnitMap( const Framework &fw, const QStringList &horizons )
{
  QHash<QString, QStringList> out;
  for ( const QString &h : horizons )
    out.insert( h, QStringList() );
  // 只看叶子：层序被体系域细分后，归属由体系域承担（见 isLeaf 注）。
  for ( const FrameworkUnit &u : leavesOf( fw ) )
    for ( const QString &h : horizonsCoveredBy( fw, u.id, horizons ) )
      out[h].append( u.id );
  return out;
}

QStringList unitsCoveringHorizon( const Framework &fw, const QString &horizon,
                                  const QStringList &horizons )
{
  return horizonUnitMap( fw, horizons ).value( horizon );
}

QJsonObject toJson( const Framework &fw )
{
  QJsonObject root;
  root.insert( QStringLiteral( "schema_version" ), fw.schemaVersion );
  root.insert( QStringLiteral( "name" ), fw.name );

  QJsonArray units;
  for ( const FrameworkUnit &u : fw.units )
  {
    QJsonObject o;
    o.insert( QStringLiteral( "id" ), u.id );
    o.insert( QStringLiteral( "parent_id" ), u.parentId );
    o.insert( QStringLiteral( "name" ), u.name );
    o.insert( QStringLiteral( "level" ), levelToken( u.level ) );
    o.insert( QStringLiteral( "ordinal" ), u.ordinal );
    o.insert( QStringLiteral( "top_boundary" ), u.topBoundary );
    o.insert( QStringLiteral( "base_boundary" ), u.baseBoundary );
    o.insert( QStringLiteral( "thickness" ), u.thickness );
    o.insert( QStringLiteral( "color_key" ), u.colorKey );
    o.insert( QStringLiteral( "note" ), u.note );
    units.append( o );
  }
  root.insert( QStringLiteral( "units" ), units );

  QJsonArray markers;
  for ( const MarkerBed &m : fw.markers )
  {
    QJsonObject o;
    o.insert( QStringLiteral( "id" ), m.id );
    o.insert( QStringLiteral( "name" ), m.name );
    o.insert( QStringLiteral( "unit_id" ), m.unitId );
    QJsonArray names;
    for ( const QString &n : m.layerNames )
      names.append( n );
    o.insert( QStringLiteral( "layer_names" ), names );
    o.insert( QStringLiteral( "note" ), m.note );
    markers.append( o );
  }
  root.insert( QStringLiteral( "markers" ), markers );
  return root;
}

Framework fromJson( const QJsonObject &obj, QString *error )
{
  const auto fail = [error]( const QString &msg ) {
    if ( error )
      *error = msg;
    return Framework();
  };

  Framework fw;
  if ( obj.contains( QStringLiteral( "schema_version" ) ) )
  {
    const QJsonValue v = obj.value( QStringLiteral( "schema_version" ) );
    if ( !v.isDouble() )
      return fail( tr( "格架 schema_version 不是数字" ) );
    const double d = v.toDouble();
    // 非整数（2.5）或超 int 范围（1e10）：此前直接 toInt() 静默截断成 0 或
    // 垃圾值——「过新版本如实拒绝」的保护被绕过，版本号 roundtrip 后还被改写
    // （finding-41）。先验整数性与范围，不合法就如实报错。
    if ( !std::isfinite( d ) || std::floor( d ) != d || d < std::numeric_limits<int>::min() ||
         d > std::numeric_limits<int>::max() )
      return fail( tr( "格架 schema_version 不是整数或超出范围：%1" ).arg( QString::number( d ) ) );
    fw.schemaVersion = static_cast<int>( d );
  }
  // 未来版本信号：高于本二进制所知的版本如实报错，不静默截断字段。
  if ( fw.schemaVersion > kSchemaVersion )
    return fail( tr( "格架 schema_version 过新：%1" ).arg( fw.schemaVersion ) );
  fw.name = obj.value( QStringLiteral( "name" ) ).toString();

  const QJsonValue uv = obj.value( QStringLiteral( "units" ) );
  if ( !uv.isArray() )
    return fail( tr( "格架 units 缺失或不是数组" ) );
  for ( const QJsonValue &v : uv.toArray() )
  {
    if ( !v.isObject() )
      return fail( tr( "格架 units 含非对象成员" ) );
    const QJsonObject o = v.toObject();
    const auto reqStr = [&]( const QString &key, const QString &ctxLabel, QString *out, bool allowEmpty = true ) -> bool {
      if ( !o.contains( key ) )
        return true;
      const QJsonValue jv = o.value( key );
      if ( !jv.isString() )
      {
        fail( tr( "%1 字段 %2 须为字符串" ).arg( ctxLabel, key ) );
        return false;
      }
      const QString s = jv.toString();
      if ( !allowEmpty && s.isEmpty() )
      {
        fail( tr( "%1 字段 %2 不能为空" ).arg( ctxLabel, key ) );
        return false;
      }
      *out = s;
      return true;
    };
    FrameworkUnit u;
    if ( !reqStr( QStringLiteral( "id" ), tr( "格架单元" ), &u.id, false ) || u.id.isEmpty() )
      return fail( error && !error->isEmpty() ? *error : tr( "格架单元 id 为空" ) );
    const QString unitLabel = tr( "格架单元 %1" ).arg( u.id );
    if ( !reqStr( QStringLiteral( "parent_id" ), unitLabel, &u.parentId ) ||
         !reqStr( QStringLiteral( "name" ), unitLabel, &u.name ) ||
         !reqStr( QStringLiteral( "top_boundary" ), unitLabel, &u.topBoundary ) ||
         !reqStr( QStringLiteral( "base_boundary" ), unitLabel, &u.baseBoundary ) ||
         !reqStr( QStringLiteral( "color_key" ), unitLabel, &u.colorKey ) ||
         !reqStr( QStringLiteral( "note" ), unitLabel, &u.note ) )
      return Framework{};
    QString levelStr;
    if ( !reqStr( QStringLiteral( "level" ), unitLabel, &levelStr, false ) )
      return Framework{};
    bool levelOk = false;
    u.level = levelFromToken( levelStr, &levelOk );
    if ( !levelOk )
      return fail( tr( "格架单元 %1 的 level 非法" ).arg( u.id ) );
    if ( o.contains( QStringLiteral( "ordinal" ) ) )
    {
      const QJsonValue ov = o.value( QStringLiteral( "ordinal" ) );
      const double od = ov.toDouble();
      if ( !ov.isDouble() || !std::isfinite( od ) || std::floor( od ) != od ||
           od < std::numeric_limits<int>::min() || od > std::numeric_limits<int>::max() )
        return fail( tr( "%1 字段 ordinal 须为整数" ).arg( unitLabel ) );
      u.ordinal = static_cast<int>( od );
    }
    if ( o.contains( QStringLiteral( "thickness" ) ) )
    {
      const QJsonValue tv = o.value( QStringLiteral( "thickness" ) );
      if ( !tv.isDouble() || !std::isfinite( tv.toDouble() ) )
        return fail( tr( "%1 字段 thickness 须为有限数值" ).arg( unitLabel ) );
      u.thickness = tv.toDouble();
    }
    fw.units.append( u );
  }

  const QJsonValue mv = obj.value( QStringLiteral( "markers" ) );
  if ( !mv.isArray() )
    return fail( tr( "格架 markers 缺失或不是数组" ) );
  for ( const QJsonValue &v : mv.toArray() )
  {
    if ( !v.isObject() )
      return fail( tr( "格架 markers 含非对象成员" ) );
    const QJsonObject o = v.toObject();
    const auto reqStr = [&]( const QString &key, const QString &ctxLabel, QString *out, bool allowEmpty = true ) -> bool {
      if ( !o.contains( key ) )
        return true;
      const QJsonValue jv = o.value( key );
      if ( !jv.isString() )
      {
        fail( tr( "%1 字段 %2 须为字符串" ).arg( ctxLabel, key ) );
        return false;
      }
      const QString s = jv.toString();
      if ( !allowEmpty && s.isEmpty() )
      {
        fail( tr( "%1 字段 %2 不能为空" ).arg( ctxLabel, key ) );
        return false;
      }
      *out = s;
      return true;
    };
    MarkerBed m;
    if ( !reqStr( QStringLiteral( "id" ), tr( "标志层" ), &m.id, false ) || m.id.isEmpty() )
      return fail( error && !error->isEmpty() ? *error : tr( "标志层 id 为空" ) );
    const QString markerLabel = tr( "标志层 %1" ).arg( m.id );
    if ( !reqStr( QStringLiteral( "name" ), markerLabel, &m.name ) ||
         !reqStr( QStringLiteral( "unit_id" ), markerLabel, &m.unitId ) ||
         !reqStr( QStringLiteral( "note" ), markerLabel, &m.note ) )
      return Framework{};
    if ( o.contains( QStringLiteral( "layer_names" ) ) )
    {
      const QJsonValue lnv = o.value( QStringLiteral( "layer_names" ) );
      if ( !lnv.isArray() )
        return fail( tr( "%1 字段 layer_names 须为字符串数组" ).arg( markerLabel ) );
      for ( const QJsonValue &nv : lnv.toArray() )
      {
        if ( !nv.isString() )
          return fail( tr( "%1 字段 layer_names 含非字符串元素" ).arg( markerLabel ) );
        m.layerNames.append( nv.toString() );
      }
    }
    fw.markers.append( m );
  }
  if ( error )
    error->clear();
  return fw;
}

namespace
{

  int maxSuffix( const QStringList &ids, const QString &prefix )
  {
    int best = 0;
    for ( const QString &id : ids )
    {
      if ( !id.startsWith( prefix ) )
        continue;
      bool ok = false;
      const int n = id.mid( prefix.size() ).toInt( &ok );
      if ( ok && n > best )
        best = n;
    }
    return best;
  }
} // namespace

QString nextUnitId( const Framework &fw )
{
  QStringList ids;
  for ( const FrameworkUnit &u : fw.units )
    ids.append( u.id );
  return QStringLiteral( "sfu-%1" ).arg( maxSuffix( ids, QStringLiteral( "sfu-" ) ) + 1 );
}

QString nextMarkerId( const Framework &fw )
{
  QStringList ids;
  for ( const MarkerBed &m : fw.markers )
    ids.append( m.id );
  return QStringLiteral( "sfm-%1" ).arg( maxSuffix( ids, QStringLiteral( "sfm-" ) ) + 1 );
}

QByteArray toJsonBytes( const Framework &fw )
{
  return QJsonDocument( toJson( fw ) ).toJson( QJsonDocument::Indented );
}

} // namespace SequenceFramework

// 层：数据
// services/petrophysatom_internal.h — J1 曲线原子合同族内部的纯值小工具
//（petrophysatomcontract.cpp / petrophysatomplan.cpp 共用；不对外）。
#pragma once

#include <QJsonObject>
#include <QJsonValue>
#include <QVariantMap>

namespace paleo::petrophys_atom::detail
{

inline QString key( const char *name )
{
  return QString::fromLatin1( name );
}

// 非空、≤ maximum、无控制字符（不要求已 trim：井名等显示文本允许内部空白）。
inline bool plainText( const QString &text, int maximum )
{
  if( text.isEmpty() || text.size() > maximum )
    return false;
  for( const QChar c : text )
    if( c.unicode() < 0x20 || c.unicode() == 0x7f )
      return false;
  return true;
}

// 值全为标量的扁平对象（有效参数、规范常数、计量、估算的持久形态）。
inline bool scalarMap( const QJsonValue &value, QVariantMap *out, int maxKeys = 64 )
{
  if( !value.isObject() )
    return false;
  const QJsonObject object = value.toObject();
  if( object.size() > maxKeys )
    return false;
  QVariantMap map;
  for( auto it = object.constBegin(); it != object.constEnd(); ++it )
  {
    if( it.key().size() > 64 || it.value().isObject() || it.value().isArray() || it.value().isUndefined() ||
        it.value().isNull() )
      return false;
    map.insert( it.key(), it.value().toVariant() );
  }
  *out = map;
  return true;
}

inline QJsonObject scalarMapJson( const QVariantMap &map )
{
  QJsonObject object;
  for( auto it = map.constBegin(); it != map.constEnd(); ++it )
  {
    const QVariant &value = it.value();
    switch( value.userType() )
    {
    case QMetaType::Bool:
      object.insert( it.key(), value.toBool() );
      break;
    case QMetaType::Double:
    case QMetaType::Float:
    case QMetaType::Int:
    case QMetaType::UInt:
    case QMetaType::LongLong:
    case QMetaType::ULongLong:
      object.insert( it.key(), value.toDouble() );
      break;
    default:
      object.insert( it.key(), value.toString() );
      break;
    }
  }
  return object;
}

inline bool isHex64( const QString &value )
{
  if( value.size() != 64 )
    return false;
  for( const QChar c : value )
    if( !( ( c >= '0' && c <= '9' ) || ( c >= 'a' && c <= 'f' ) ) )
      return false;
  return true;
}

} // namespace paleo::petrophys_atom::detail

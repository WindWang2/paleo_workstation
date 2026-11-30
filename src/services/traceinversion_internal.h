// 层：数据
// services/traceinversion_internal.h — K1 合同与编排内部共享的纯值小工具。
#pragma once

#include <QJsonObject>
#include <QJsonValue>
#include <QVariantMap>

#include <cmath>
#include <cstring>
#include <limits>

namespace paleo::trace_inversion_atom::detail
{

inline QString key( const char *name )
{
  return QString::fromLatin1( name );
}

inline bool plainText( const QString &text, int maximum )
{
  if( text.isEmpty() || text.size() > maximum )
    return false;
  for( const QChar c : text )
    if( c.unicode() < 0x20 || c.unicode() == 0x7f )
      return false;
  return true;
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

inline bool addChecked( qint64 a, qint64 b, qint64 *out )
{
  if( a < 0 || b < 0 || a > std::numeric_limits<qint64>::max() - b )
    return false;
  *out = a + b;
  return true;
}

inline bool mulChecked( qint64 a, qint64 b, qint64 *out )
{
  if( a < 0 || b < 0 || ( a != 0 && b > std::numeric_limits<qint64>::max() / a ) )
    return false;
  *out = a * b;
  return true;
}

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

inline float canonicalQNaN()
{
  const quint32 bits = 0x7fc00000U;
  float value = 0.0f;
  std::memcpy( &value, &bits, sizeof( value ) );
  return value;
}

} // namespace paleo::trace_inversion_atom::detail

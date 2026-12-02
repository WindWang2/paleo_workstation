// 层：数据
// services/wellcluster_internal.h — M1 井曲线聚类模型原子内部共享纯值辅助。
#pragma once

#include <QByteArray>
#include <QJsonObject>
#include <QJsonValue>
#include <QString>
#include <QVariantMap>

#include <cmath>
#include <cstring>
#include <limits>

#include <QtEndian>

namespace paleo::well_cluster::detail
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

// 严格 JSON 标量解码：必须是 JSON 原生整数（有限、整值、区间内），不接受字符串/布尔。
inline bool strictInt( const QJsonValue &value, int minimum, int maximum, int *out )
{
  if( !value.isDouble() )
    return false;
  const double d = value.toDouble();
  if( !std::isfinite( d ) || d != std::floor( d ) || d < double( minimum ) || d > double( maximum ) )
    return false;
  if( out )
    *out = int( d );
  return true;
}

inline bool finiteNumber( const QJsonValue &value, double *out )
{
  if( !value.isDouble() || !std::isfinite( value.toDouble() ) )
    return false;
  if( out )
    *out = value.toDouble();
  return true;
}

// 规范 uint64 十进制字符串：非空、全数字、无前导零（"0" 除外）、≤20 位、不溢出。
inline bool parseUint64Decimal( const QString &text, quint64 *out )
{
  if( text.isEmpty() || text.size() > 20 )
    return false;
  if( text.size() > 1 && text.startsWith( QLatin1Char( '0' ) ) )
    return false;
  quint64 value = 0;
  for( const QChar c : text )
  {
    if( c < QLatin1Char( '0' ) || c > QLatin1Char( '9' ) )
      return false;
    const quint64 digit = quint64( c.unicode() - '0' );
    if( value > ( std::numeric_limits<quint64>::max() - digit ) / 10U )
      return false;
    value = value * 10U + digit;
  }
  *out = value;
  return true;
}

inline QString uint64Decimal( quint64 value )
{
  return QString::number( value );
}

// 约定 canonical NaN（quiet NaN，正号），rows.bin 无效行的 confidence/dist2 位模式。
inline quint64 canonicalNanBits()
{
  const double nan = std::numeric_limits<double>::quiet_NaN();
  quint64 bits = 0;
  std::memcpy( &bits, &nan, sizeof( bits ) );
  return bits;
}

// ---- 小端定长编码（逐字段，不用 native struct，无 padding）----
inline void appendU32( QByteArray *bytes, quint32 value )
{
  const quint32 le = qToLittleEndian( value );
  bytes->append( reinterpret_cast<const char *>( &le ), 4 );
}

inline void appendI32( QByteArray *bytes, qint32 value )
{
  const qint32 le = qToLittleEndian( value );
  bytes->append( reinterpret_cast<const char *>( &le ), 4 );
}

inline void appendU64( QByteArray *bytes, quint64 value )
{
  const quint64 le = qToLittleEndian( value );
  bytes->append( reinterpret_cast<const char *>( &le ), 8 );
}

inline void appendF64( QByteArray *bytes, double value )
{
  quint64 bits = 0;
  std::memcpy( &bits, &value, sizeof( bits ) );
  appendU64( bytes, bits );
}

inline bool readU32( QByteArrayView bytes, qsizetype *pos, quint32 *out )
{
  if( *pos < 0 || *pos + 4 > bytes.size() )
    return false;
  quint32 le = 0;
  std::memcpy( &le, bytes.data() + *pos, 4 );
  *pos += 4;
  *out = qFromLittleEndian( le );
  return true;
}

inline bool readI32( QByteArrayView bytes, qsizetype *pos, qint32 *out )
{
  if( *pos < 0 || *pos + 4 > bytes.size() )
    return false;
  qint32 le = 0;
  std::memcpy( &le, bytes.data() + *pos, 4 );
  *pos += 4;
  *out = qFromLittleEndian( le );
  return true;
}

inline bool readU64( QByteArrayView bytes, qsizetype *pos, quint64 *out )
{
  if( *pos < 0 || *pos + 8 > bytes.size() )
    return false;
  quint64 le = 0;
  std::memcpy( &le, bytes.data() + *pos, 8 );
  *pos += 8;
  *out = qFromLittleEndian( le );
  return true;
}

inline bool readF64Bits( QByteArrayView bytes, qsizetype *pos, double *out )
{
  quint64 bits = 0;
  if( !readU64( bytes, pos, &bits ) )
    return false;
  std::memcpy( out, &bits, sizeof( *out ) );
  return true;
}

} // namespace paleo::well_cluster::detail

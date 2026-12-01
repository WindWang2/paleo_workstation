// 层：数据
// services/curveexpressionsnapshot.cpp — 见 curveexpressionsnapshot.h。
#include "curveexpressionsnapshot.h"
#include "metadata/managedpath.h"
#include "petrophysatom_internal.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QTemporaryDir>
#include <QtEndian>

#include <cmath>
#include <cstring>
#include <limits>

namespace paleo::curve_expr_atom
{
namespace
{

constexpr qint64 kMaxSnapshotHeaderBytes = 65536;
constexpr quint64 kCanonicalQuietNanBits = 0x7ff8000000000000ULL;
constexpr auto kSnapshotFileName = "snapshot.bin";

double canonicalQuietNan()
{
  double v = 0.0;
  std::memcpy( &v, &kCanonicalQuietNanBits, sizeof( v ) );
  return v;
}

QByteArray sha256Hex( QByteArrayView bytes )
{
  return QCryptographicHash::hash( bytes, QCryptographicHash::Sha256 ).toHex();
}

bool regularFile( const QFileInfo &file )
{
  const bool junction = false
#ifdef Q_OS_WIN
      || file.isJunction()
#endif
      ;
  return file.isFile() && !file.isSymLink() && !junction;
}

QString locateSnapshotFile( const QString &projectDir, const CurveExpressionPlan &plan )
{
  const QString &sha = plan.snapshotSha256;
  if( !paleo::petrophys_atom::detail::isHex64( sha ) ||
      plan.snapshotPath != curveExpressionSnapshotRelativePath( sha ) )
    return {};
  const QString path = managedpath::resolveManagedPath( projectDir, plan.snapshotPath );
  if( path.isEmpty() || !regularFile( QFileInfo( path ) ) )
    return {};
  return path;
}

QByteArray readSnapshotBytes( const QString &projectDir, const CurveExpressionPlan &plan )
{
  const QString path = locateSnapshotFile( projectDir, plan );
  if( path.isEmpty() )
    return {};
  QFile file( path );
  const QFileInfo info( path );
  if( !file.open( QIODevice::ReadOnly ) || info.size() < 16 || info.size() > kMaxSnapshotBytes ||
      info.size() != plan.snapshotBytes )
    return {};
  const QByteArray bytes = file.read( kMaxSnapshotBytes + 1 );
  if( bytes.size() != info.size() || sha256Hex( bytes ) != plan.snapshotSha256.toLatin1() )
    return {};
  return bytes;
}

void append32( QByteArray *bytes, quint32 value )
{
  const quint32 le = qToLittleEndian( value );
  bytes->append( reinterpret_cast<const char *>( &le ), 4 );
}

void appendDouble( QByteArray *bytes, double value )
{
  quint64 bits = 0;
  if( std::isnan( value ) )
    bits = kCanonicalQuietNanBits;
  else
    std::memcpy( &bits, &value, sizeof( bits ) );
  const quint64 le = qToLittleEndian<quint64>( bits );
  bytes->append( reinterpret_cast<const char *>( &le ), 8 );
}

struct Reader
{
  const char *data = nullptr;
  qsizetype size = 0;
  qsizetype offset = 0;

  bool take( qsizetype count, const char **out )
  {
    if( count < 0 || size - offset < count )
      return false;
    *out = data + offset;
    offset += count;
    return true;
  }

  bool u32( quint32 *out )
  {
    const char *raw = nullptr;
    if( !take( 4, &raw ) )
      return false;
    std::memcpy( out, raw, 4 );
    *out = qFromLittleEndian( *out );
    return true;
  }

  bool doubles( qsizetype count, QVector<double> *out )
  {
    const char *raw = nullptr;
    if( !take( count * 8, &raw ) )
      return false;
    out->resize( count );
    for( qsizetype i = 0; i < count; ++i )
    {
      quint64 bits = 0;
      std::memcpy( &bits, raw + i * 8, 8 );
      bits = qFromLittleEndian<quint64>( bits );
      std::memcpy( &( *out )[i], &bits, 8 );
    }
    return true;
  }

  bool bytes( qsizetype count, QVector<quint8> *out )
  {
    const char *raw = nullptr;
    if( !take( count, &raw ) )
      return false;
    out->resize( count );
    if( count > 0 )
      std::memcpy( out->data(), raw, size_t( count ) );
    return true;
  }
};

QByteArray encodeSnapshot( const CurveExpressionPlan &plan, const FrozenExpressionSnapshot &snapshot )
{
  const QJsonObject header{
      { QStringLiteral( "schema" ), QString::fromLatin1( kSnapshotSchema ) },
      { QStringLiteral( "plan_digest" ), curveExpressionPlanDigest( plan ) },
      { QStringLiteral( "compiler_version" ), plan.compilerVersion },
      { QStringLiteral( "input_normalization_version" ), plan.inputNormalizationVersion },
      { QStringLiteral( "program_digest" ), plan.programDigest },
      { QStringLiteral( "expression" ), plan.expression },
      { QStringLiteral( "rows" ), plan.sampleCount },
      { QStringLiteral( "used_variables" ), QJsonArray::fromStringList( plan.variableAliases() ) },
      { QStringLiteral( "md_first_m" ), plan.axis.mdFirstM },
      { QStringLiteral( "md_last_m" ), plan.axis.mdLastM },
      { QStringLiteral( "depth_reference" ), plan.axis.window.ref.depthReference } };
  const QByteArray headerBytes = QJsonDocument( header ).toJson( QJsonDocument::Compact );
  QByteArray bytes;
  const qint64 expectedSize = 16 + headerBytes.size() +
                              qint64( plan.sampleCount ) * ( 8 + qint64( plan.variables.size() ) * 10 );
  if( headerBytes.size() > kMaxSnapshotHeaderBytes || expectedSize > kMaxSnapshotBytes )
    return {};
  bytes.reserve( qsizetype( expectedSize ) );
  bytes.append( kSnapshotMagic, 8 );
  append32( &bytes, kSnapshotFormatVersion );
  append32( &bytes, quint32( headerBytes.size() ) );
  bytes.append( headerBytes );
  for( double d : snapshot.mdM )
    appendDouble( &bytes, d );
  for( const FrozenVariableData &var : snapshot.variables )
  {
    for( double v : var.normalizedValues )
      appendDouble( &bytes, v );
    bytes.append( reinterpret_cast<const char *>( var.quality.constData() ), var.quality.size() );
    bytes.append( reinterpret_cast<const char *>( var.valueClass.constData() ), var.valueClass.size() );
  }
  return bytes;
}

QString decodeSnapshot( const QByteArray &bytes, const CurveExpressionPlan &plan,
                        FrozenExpressionSnapshot *snapshot )
{
  const auto fail = [] { return QStringLiteral( "curve_expression_snapshot_unavailable" ); };
  Reader reader{ bytes.constData(), bytes.size(), 0 };
  const char *magic = nullptr;
  quint32 version = 0;
  quint32 headerLen = 0;
  if( !reader.take( 8, &magic ) || std::memcmp( magic, kSnapshotMagic, 8 ) != 0 ||
      !reader.u32( &version ) || version != kSnapshotFormatVersion ||
      !reader.u32( &headerLen ) || headerLen < 2 || headerLen > kMaxSnapshotHeaderBytes )
    return fail();

  const char *headerPtr = nullptr;
  if( !reader.take( qsizetype( headerLen ), &headerPtr ) )
    return fail();
  QJsonParseError parseError;
  const QJsonDocument doc = QJsonDocument::fromJson( QByteArray( headerPtr, int( headerLen ) ), &parseError );
  if( parseError.error != QJsonParseError::NoError || !doc.isObject() )
    return fail();
  const QJsonObject header = doc.object();
  if( header.value( QStringLiteral( "schema" ) ).toString() != QLatin1String( kSnapshotSchema ) ||
      header.value( QStringLiteral( "plan_digest" ) ).toString() != curveExpressionPlanDigest( plan ) ||
      header.value( QStringLiteral( "compiler_version" ) ).toString() != plan.compilerVersion ||
      header.value( QStringLiteral( "input_normalization_version" ) ).toString() != plan.inputNormalizationVersion ||
      header.value( QStringLiteral( "program_digest" ) ).toString() != plan.programDigest ||
      header.value( QStringLiteral( "expression" ) ).toString() != plan.expression ||
      header.value( QStringLiteral( "rows" ) ).toInt( -1 ) != plan.sampleCount ||
      header.value( QStringLiteral( "used_variables" ) ).toArray() !=
          QJsonArray::fromStringList( plan.variableAliases() ) ||
      header.value( QStringLiteral( "md_first_m" ) ).toDouble() != plan.axis.mdFirstM ||
      header.value( QStringLiteral( "md_last_m" ) ).toDouble() != plan.axis.mdLastM ||
      header.value( QStringLiteral( "depth_reference" ) ).toString() != plan.axis.window.ref.depthReference )
    return fail();

  const qsizetype rows = plan.sampleCount;
  FrozenExpressionSnapshot out;
  if( !reader.doubles( rows, &out.mdM ) )
    return fail();
  for( qsizetype i = 0; i < rows; ++i )
    if( !std::isfinite( out.mdM[i] ) || ( i > 0 && !( out.mdM[i] > out.mdM[i - 1] ) ) )
      return fail();
  if( !plan.axis.axisResolved || out.mdM.first() != plan.axis.mdFirstM || out.mdM.last() != plan.axis.mdLastM )
    return fail();

  out.variables.reserve( plan.variables.size() );
  for( int vIdx = 0; vIdx < plan.variables.size(); ++vIdx )
  {
    FrozenVariableData var;
    if( !reader.doubles( rows, &var.normalizedValues ) || !reader.bytes( rows, &var.quality ) ||
        !reader.bytes( rows, &var.valueClass ) )
      return fail();
    for( qsizetype i = 0; i < rows; ++i )
    {
      if( var.quality[i] & ~quint8( 7U ) )
        return fail();
      if( var.valueClass[i] > quint8( SourceValueClass::SourceNegInf ) )
        return fail();
      const double val = var.normalizedValues[i];
      if( var.valueClass[i] == quint8( SourceValueClass::Finite ) )
      {
        if( !std::isfinite( val ) )
          return fail();
      }
      else
      {
        quint64 bits = 0;
        std::memcpy( &bits, &val, sizeof( bits ) );
        if( !std::isnan( val ) || bits != kCanonicalQuietNanBits )
          return fail();
      }
    }
    out.variables.append( std::move( var ) );
  }

  if( reader.offset != reader.size )
    return fail();

  if( snapshot )
    *snapshot = std::move( out );
  return {};
}

} // namespace

QString writeCurveExpressionSnapshot( const QString &projectDir, const CurveExpressionPlan &plan,
                                      const FrozenExpressionSnapshot &snapshot, QString *sha256,
                                      qint64 *bytes, const std::function<bool()> &cancelled )
{
  const auto fail = []( const QString &code ) { return code; };
  if( sha256 )
    sha256->clear();
  if( bytes )
    *bytes = 0;
  if( projectDir.isEmpty() || snapshot.mdM.size() != plan.sampleCount ||
      snapshot.variables.size() != plan.variables.size() )
    return fail( QStringLiteral( "curve_expression_snapshot_write_failed" ) );
  if( cancelled && cancelled() )
    return fail( QStringLiteral( "cancelled" ) );

  const QByteArray payload = encodeSnapshot( plan, snapshot );
  if( payload.isEmpty() || payload.size() > kMaxSnapshotBytes )
    return fail( QStringLiteral( "curve_expression_snapshot_budget_exceeded" ) );

  const QString digest = QString::fromLatin1( sha256Hex( payload ) );
  const QString rootRel = QStringLiteral( ".paleo/capability-ops/curveexpr-snapshots" );
  if( !QDir( projectDir ).mkpath( rootRel ) )
    return fail( QStringLiteral( "curve_expression_snapshot_write_failed" ) );
  const QString rootAbs = managedpath::resolveManagedPath( projectDir, rootRel );
  if( rootAbs.isEmpty() )
    return fail( QStringLiteral( "curve_expression_snapshot_write_failed" ) );

  const QString targetDir = QDir( rootAbs ).filePath( digest );
  const QString targetFile = QDir( targetDir ).filePath( QLatin1String( kSnapshotFileName ) );
  if( QFileInfo::exists( targetDir ) )
  {
    QFile existing( targetFile );
    if( regularFile( QFileInfo( targetFile ) ) && existing.open( QIODevice::ReadOnly ) )
    {
      const QByteArray cur = existing.read( kMaxSnapshotBytes + 1 );
      if( cur == payload )
      {
        if( sha256 )
          *sha256 = digest;
        if( bytes )
          *bytes = payload.size();
        return {};
      }
    }
    return fail( QStringLiteral( "curve_expression_snapshot_write_failed" ) );
  }

  QTemporaryDir staging( QDir( rootAbs ).filePath( QStringLiteral( ".tmp-" ) ) );
  staging.setAutoRemove( true );
  if( !staging.isValid() )
    return fail( QStringLiteral( "curve_expression_snapshot_write_failed" ) );
  const QString tmpFile = staging.filePath( QLatin1String( kSnapshotFileName ) );
  {
    QSaveFile save( tmpFile );
    if( !save.open( QIODevice::WriteOnly ) || save.write( payload ) != payload.size() || !save.commit() )
      return fail( QStringLiteral( "curve_expression_snapshot_write_failed" ) );
  }
  if( cancelled && cancelled() )
    return fail( QStringLiteral( "cancelled" ) );

  if( !QDir().rename( staging.path(), targetDir ) )
  {
    QFile existing( targetFile );
    if( regularFile( QFileInfo( targetFile ) ) && existing.open( QIODevice::ReadOnly ) &&
        existing.read( kMaxSnapshotBytes + 1 ) == payload )
    {
      if( sha256 )
        *sha256 = digest;
      if( bytes )
        *bytes = payload.size();
      return {};
    }
    return fail( QStringLiteral( "curve_expression_snapshot_write_failed" ) );
  }
  staging.setAutoRemove( false );

  if( sha256 )
    *sha256 = digest;
  if( bytes )
    *bytes = payload.size();
  Q_UNUSED( canonicalQuietNan() );
  return {};
}

QString readCurveExpressionSnapshot( const QString &projectDir, const CurveExpressionPlan &plan,
                                     FrozenExpressionSnapshot *snapshot )
{
  const QByteArray bytes = readSnapshotBytes( projectDir, plan );
  if( bytes.isEmpty() )
    return QStringLiteral( "curve_expression_snapshot_unavailable" );
  return decodeSnapshot( bytes, plan, snapshot );
}

QString verifyCurveExpressionSnapshot( const QString &projectDir, const CurveExpressionPlan &plan )
{
  FrozenExpressionSnapshot unused;
  return readCurveExpressionSnapshot( projectDir, plan, &unused );
}

} // namespace paleo::curve_expr_atom

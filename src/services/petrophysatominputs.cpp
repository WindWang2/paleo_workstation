// 层：数据
// services/petrophysatominputs.cpp — 见 petrophysatominputs.h。
#include "petrophysatominputs.h"
#include "algorithms/petrophys.h"
#include "domain/wellnumeric.h"
#include "metadata/managedpath.h"
#include "petrophysatom_internal.h"

#include <paleo_data/service.h>

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QSaveFile>
#include <QStringDecoder>
#include <QTemporaryDir>
#include <QtEndian>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#include <optional>

namespace paleo::petrophys_atom
{

namespace
{

constexpr double kNan = std::numeric_limits<double>::quiet_NaN();
constexpr quint32 kSnapshotVersion = 1;
constexpr auto kSnapshotFile = "curves.bin";
constexpr qint64 kMaxHeaderBytes = 4096;
constexpr size_t kSdkQualityMask = 7;

QString utf8( const std::string &value, bool *valid )
{
  QStringDecoder decoder( QStringDecoder::Utf8 );
  const QString result = decoder( QByteArrayView( value.data(), qsizetype( value.size() ) ) );
  *valid = *valid && !decoder.hasError() && !result.contains( QChar( 0 ) );
  return result;
}

QByteArray sha256Hex( QByteArrayView bytes )
{
  return QCryptographicHash::hash( bytes, QCryptographicHash::Sha256 ).toHex();
}

void charge( ReadMetrics &total, const data::CurveReadStats &part )
{
  total.payloadBytes += part.payloadBytesRead;
  total.legacyBytes += part.legacyBytesMaterialized;
  total.metadataTextBytes += part.metadataBytesRead;
  total.axisBlocks += part.axisBlocksRead;
  total.valueBlocks += part.valueBlocksRead;
  ++total.windows;
}

bool negativeStats( const data::CurveReadStats &part )
{
  return part.payloadBytesRead < 0 || part.legacyBytesMaterialized < 0 || part.metadataBytesRead < 0 ||
         part.axisBlocksRead < 0 || part.valueBlocksRead < 0;
}

// 读回窗口的形状、声明语义与轴逐项复核；缺测统一为 NaN。
QString checkWindow( const data::CurveWindowResult &window, const RolePlan &role, const PetrophysCurvePlan &plan,
                     RoleWindow *out )
{
  const auto fail = []( const QString &code ) { return code; };
  const data::CurveSlice &curve = window.curve;
  const size_t n = size_t( plan.sampleCount );
  for( const auto origin : { window.depthOrigins.depthType, window.depthOrigins.depthUnit,
                             window.depthOrigins.mdReference } )
  {
    if( origin == data::CurveDepthOrigin::Unknown )
      return fail( QStringLiteral( "petrophysics_semantics_required" ) );
    if( origin != data::CurveDepthOrigin::Declared )
      return fail( QStringLiteral( "petrophysics_semantics_inferred" ) );
  }
  if( window.firstSample != plan.firstSample || window.totalSamples != role.ref.totalSamples ||
      curve.curveId != role.ref.curveId )
    return fail( QStringLiteral( "petrophysics_curve_changed" ) );
  if( curve.depths.size() != n || curve.values.size() != n || curve.quality.size() != n ||
      ( !curve.rawValues.empty() && curve.rawValues.size() != n ) || !window.tvdValues.empty() ||
      !window.tvdssValues.empty() )
    return fail( QStringLiteral( "petrophysics_window_out_of_range" ) );
  bool encoding = true;
  const QString name = utf8( curve.name, &encoding ), unit = utf8( curve.unit, &encoding );
  const QString depthType = utf8( window.depthInfo.depthType, &encoding );
  const QString depthUnit = utf8( window.depthInfo.depthUnit, &encoding );
  const QString reference = utf8( window.depthInfo.mdReference, &encoding );
  if( !encoding )
    return fail( QStringLiteral( "petrophysics_semantics_changed" ) );
  // 实际返回的单位与深度语义必须与目录声明逐字一致（prepare 后被改过的曲线不混入）。
  if( unit != role.ref.unit || depthType != role.ref.depthType || depthUnit != role.ref.depthUnit ||
      reference != role.ref.depthReference )
    return fail( QStringLiteral( "petrophysics_semantics_changed" ) );
  if( name.isEmpty() || name.size() > 256 )
    return fail( QStringLiteral( "petrophysics_semantics_required" ) );
  out->curveId = curve.curveId;
  out->curveName = name;
  out->unit = unit;
  out->depthType = depthType;
  out->depthUnit = depthUnit;
  out->depthReference = reference;
  out->depths.resize( qsizetype( n ) );
  out->values.resize( qsizetype( n ) );
  out->quality.resize( qsizetype( n ) );
  for( size_t i = 0; i < n; ++i )
  {
    const double depth = curve.depths[i];
    if( !std::isfinite( depth ) || ( i > 0 && !( depth > curve.depths[i - 1] ) ) )
      return fail( QStringLiteral( "petrophysics_axis_invalid" ) ); // 非单调/重复/非有限轴不修正
    if( curve.quality[i] & ~kSdkQualityMask )
      return fail( QStringLiteral( "petrophysics_quality_unknown" ) );
    const double value = curve.values[i];
    // 质量政策（明示）：非有限、曲线空值口径或「来源空值」位 → 缺测；阈值异常与人工
    // 修改位只计数、不丢行（不把 edited 自动说成无效或被专家确认）。
    const bool missing = !std::isfinite( value ) || wellnumeric::isNullCurveValue( value ) ||
                         ( curve.quality[i] & 1U );
    out->depths[i] = depth;
    out->values[i] = missing ? kNan : value;
    out->quality[i] = quint8( curve.quality[i] );
  }
  return {};
}

QString snapshotRootRelative()
{
  return QStringLiteral( ".paleo/capability-ops/petrophys-snapshots" );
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

// 可信定位：相对路径形状与摘要目录名逐字比对，再经受管路径解析（拒符号链接/
// 目录联接/越界），最后确认是常规文件。空串 = 不可用。
QString locateSnapshotFile( const QString &projectDir, const PetrophysCurvePlan &plan )
{
  const QString sha = plan.snapshotSha256;
  if( !detail::isHex64( sha ) || plan.snapshotPath != petrophysSnapshotRelativePath( sha ) )
    return {};
  const QString path = managedpath::resolveManagedPath( projectDir, plan.snapshotPath );
  if( path.isEmpty() || !regularFile( QFileInfo( path ) ) )
    return {};
  return path;
}

QByteArray readSnapshotBytes( const QString &projectDir, const PetrophysCurvePlan &plan )
{
  const QString path = locateSnapshotFile( projectDir, plan );
  if( path.isEmpty() )
    return {};
  QFile file( path );
  const QFileInfo info( path );
  if( !file.open( QIODevice::ReadOnly ) || info.size() < 1 || info.size() > kMaxSnapshotBytes )
    return {};
  const QByteArray bytes = file.read( kMaxSnapshotBytes + 1 );
  if( bytes.size() != info.size() || sha256Hex( bytes ) != plan.snapshotSha256.toLatin1() )
    return {};
  return bytes;
}

void append32( QByteArray *bytes, quint32 value )
{
  const quint32 little = qToLittleEndian( value );
  bytes->append( reinterpret_cast<const char *>( &little ), 4 );
}

void appendDouble( QByteArray *bytes, double value )
{
  // NaN 规范化为标准 quiet NaN 位型：同内容快照逐字节相同（内容寻址去重）。
  const double canonical = std::isnan( value ) ? kNan : value;
  quint64 bits = 0;
  std::memcpy( &bits, &canonical, sizeof( bits ) );
  const quint64 little = qToLittleEndian<quint64>( bits );
  bytes->append( reinterpret_cast<const char *>( &little ), 8 );
}

QByteArray encodeSnapshot( const PetrophysCurvePlan &plan, const FrozenSnapshot &snapshot )
{
  QJsonArray roles;
  for( const RolePlan &role : plan.roles )
    roles.append( roleId( role.role ) );
  const QJsonObject header{ { QStringLiteral( "schema" ), QString::fromLatin1( kSnapshotSchema ) },
                            { QStringLiteral( "plan_digest" ), curvePlanDigest( plan ) },
                            { QStringLiteral( "rows" ), plan.sampleCount },
                            { QStringLiteral( "roles" ), roles },
                            { QStringLiteral( "depth_unit" ), plan.depthUnit } };
  const QByteArray headerBytes = QJsonDocument( header ).toJson( QJsonDocument::Compact );
  QByteArray bytes;
  bytes.append( "PJ1S", 4 );
  append32( &bytes, kSnapshotVersion );
  append32( &bytes, quint32( headerBytes.size() ) );
  bytes.append( headerBytes );
  for( double depth : snapshot.depths )
    appendDouble( &bytes, depth );
  for( const FrozenCurve &curve : snapshot.curves )
  {
    for( double value : curve.values )
      appendDouble( &bytes, value );
    bytes.append( reinterpret_cast<const char *>( curve.quality.constData() ), curve.quality.size() );
  }
  return bytes;
}

struct Reader
{
  const char *data = nullptr;
  qsizetype size = 0, offset = 0;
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

QString decodeSnapshot( const QByteArray &bytes, const PetrophysCurvePlan &plan, FrozenSnapshot *snapshot )
{
  const auto fail = [] { return QStringLiteral( "petrophysics_snapshot_unavailable" ); };
  Reader reader{ bytes.constData(), bytes.size(), 0 };
  const char *magic = nullptr;
  quint32 version = 0, headerLength = 0;
  if( !reader.take( 4, &magic ) || std::memcmp( magic, "PJ1S", 4 ) != 0 || !reader.u32( &version ) ||
      version != kSnapshotVersion || !reader.u32( &headerLength ) || headerLength < 2 || headerLength > kMaxHeaderBytes )
    return fail();
  const char *headerBytes = nullptr;
  if( !reader.take( headerLength, &headerBytes ) )
    return fail();
  QJsonParseError parseError;
  const QJsonDocument document = QJsonDocument::fromJson( QByteArray( headerBytes, int( headerLength ) ), &parseError );
  if( parseError.error != QJsonParseError::NoError || !document.isObject() )
    return fail();
  const QJsonObject header = document.object();
  QJsonArray roles;
  for( const RolePlan &role : plan.roles )
    roles.append( roleId( role.role ) );
  if( header.value( QStringLiteral( "schema" ) ).toString() != QLatin1String( kSnapshotSchema ) ||
      header.value( QStringLiteral( "plan_digest" ) ).toString() != curvePlanDigest( plan ) ||
      header.value( QStringLiteral( "rows" )).toInt( -1 ) != plan.sampleCount ||
      header.value( QStringLiteral( "roles" ) ) != QJsonValue( roles ) ||
      header.value( QStringLiteral( "depth_unit" ) ).toString() != plan.depthUnit )
    return fail();
  const qsizetype rows = plan.sampleCount;
  FrozenSnapshot out;
  if( !reader.doubles( rows, &out.depths ) )
    return fail();
  for( int i = 0; i < plan.roles.size(); ++i )
  {
    FrozenCurve curve;
    if( !reader.doubles( rows, &curve.values ) || !reader.bytes( rows, &curve.quality ) )
      return fail();
    for( const double value : curve.values )
      if( std::isnan( value ) ? false : !std::isfinite( value ) )
        return fail();
    out.curves.append( curve );
  }
  if( reader.offset != reader.size )
    return fail();
  for( qsizetype i = 0; i < rows; ++i )
    if( !std::isfinite( out.depths[i] ) || ( i > 0 && !( out.depths[i] > out.depths[i - 1] ) ) )
      return fail();
  if( !plan.axisResolved || out.depths.first() != plan.mdFirst || out.depths.last() != plan.mdLast )
    return fail();
  *snapshot = std::move( out );
  return {};
}

} // namespace

QVariantMap ReadMetrics::toVariantMap() const
{
  return { { QStringLiteral( "payload_bytes" ), payloadBytes },
           { QStringLiteral( "legacy_bytes" ), legacyBytes },
           { QStringLiteral( "axis_blocks" ), axisBlocks },
           { QStringLiteral( "value_blocks" ), valueBlocks },
           { QStringLiteral( "windows" ), windows },
           { QStringLiteral( "metadata_rows" ), metadataRows },
           { QStringLiteral( "metadata_text_bytes" ), metadataTextBytes },
           { QStringLiteral( "source_rows" ), sourceRows },
           { QStringLiteral( "charged_bytes" ), chargedBytes() },
           { QStringLiteral( "read_byte_budget" ), kReadByteBudget },
           { QStringLiteral( "legacy_policy" ), QStringLiteral( "maxLegacyBytes=0" ) },
           { QStringLiteral( "accounting" ), QStringLiteral( "sdk_reported_bytes_not_disk_io" ) } };
}

Materialization materializePetrophysWindows( const QString &modelDirectory, const PetrophysCurvePlan &plan,
                                              const std::function<bool()> &cancelled )
{
  Materialization out;
  const auto fail = [&out]( const QString &code ) {
    out.ok = false;
    out.code = code;
    out.windows.clear();
    return out;
  };
  const auto stopped = [&] { return cancelled && cancelled(); };
  if( modelDirectory.isEmpty() )
    return fail( QStringLiteral( "petrophysics_model_unavailable" ) );
  data::DataService service;
  std::string detail;
  if( !service.openProjectReadOnly( modelDirectory.toUtf8().toStdString(), detail ) )
    return fail( QStringLiteral( "petrophysics_model_unavailable" ) );
  const auto headMatches = [&plan]( const data::ModelChangeHead &head ) {
    return QString::fromStdString( head.storeId ) == plan.well.modelStoreIdentity &&
           QString::fromStdString( head.generation ) == plan.well.modelGeneration &&
           head.sequence == plan.well.queryHead;
  };
  data::ModelChangeHead head;
  if( !service.readModelChangeHead( head, detail ) || !head.available )
    return fail( QStringLiteral( "petrophysics_model_unavailable" ) );
  if( !headMatches( head ) )
    return fail( QStringLiteral( "petrophysics_model_changed" ) );
  ReadMetrics metrics;
  QHash<QString, QString> sourceRevisions;
  for( const RolePlan &role : plan.roles )
  {
    if( stopped() )
      return fail( QStringLiteral( "cancelled" ) );
    const InputRef &ref = role.ref;
    // 精确 keyset 定位证明归属，不枚举井的其它曲线；预留 SDK 元数据上限。
    if( kReadByteBudget - metrics.chargedBytes() < 8192 )
      return fail( QStringLiteral( "petrophysics_read_budget" ) );
    std::vector<data::DataEntry> entries;
    bool more = false;
    data::MetadataReadOptions metadataBudget;
    metadataBudget.maxFieldBytes = 4096;
    metadataBudget.maxTextBytes = qMin<qint64>( 8192, kReadByteBudget - metrics.chargedBytes() );
    data::MetadataReadStats metadataUsage;
    if( !service.listDataPage( "curves", ref.wellId, ref.curveId - 1, 1, entries, more, detail, metadataBudget,
                               &metadataUsage ) )
    {
      if( detail.rfind( "DataPageValueBudgetExceeded", 0 ) == 0 )
        return fail( QStringLiteral( "petrophysics_read_budget" ) );
      return fail( QStringLiteral( "petrophysics_metadata_unavailable" ) );
    }
    metrics.metadataRows += qint64( entries.size() );
    metrics.metadataTextBytes += metadataUsage.textBytesRead;
    if( metadataUsage.textBytesRead < 0 || metadataUsage.textBytesRead > metadataBudget.maxTextBytes ||
        metrics.chargedBytes() > kReadByteBudget )
      return fail( QStringLiteral( "petrophysics_read_budget" ) );
    const QString sourceKey = QString::number( ref.source.sourceId );
    if( sourceRevisions.contains( sourceKey ) )
    {
      if( sourceRevisions.value( sourceKey ) != ref.source.fileRevisionId )
        return fail( QStringLiteral( "petrophysics_source_changed" ) );
    }
    else
    {
      data::SourceIndexEntry registered;
      const qint64 remaining = kReadByteBudget - metrics.chargedBytes();
      if( remaining < 1 )
        return fail( QStringLiteral( "petrophysics_read_budget" ) );
      data::SourceIndexReadOptions sourceOptions;
      sourceOptions.maxFieldBytes = qMin<qint64>( 8192, remaining );
      sourceOptions.maxTextBytes = qMin<qint64>( 8192, remaining );
      data::SourceIndexReadStats usage;
      if( !service.readSourceIndexEntry( ref.source.sourceId, registered, detail, sourceOptions, &usage ) )
      {
        if( detail.rfind( "SourceIndexValueBudgetExceeded", 0 ) == 0 )
          return fail( QStringLiteral( "petrophysics_read_budget" ) );
        if( detail.rfind( "SourceIndexValueBudgetUnavailable", 0 ) == 0 )
          return fail( QStringLiteral( "petrophysics_metadata_unavailable" ) );
        return fail( QStringLiteral( "petrophysics_source_changed" ) );
      }
      if( usage.textBytesRead < 0 || usage.textBytesRead > remaining )
        return fail( QStringLiteral( "petrophysics_read_budget" ) );
      metrics.metadataTextBytes += usage.textBytesRead;
      ++metrics.sourceRows;
      if( registered.id != ref.source.sourceId || !registered.active ||
          QString::fromStdString( registered.sha256 ) != ref.source.fileRevisionId )
        return fail( QStringLiteral( "petrophysics_source_changed" ) );
      sourceRevisions.insert( sourceKey, ref.source.fileRevisionId );
    }
    if( entries.size() != 1 )
      return fail( QStringLiteral( "petrophysics_curve_mismatch" ) );
    const data::DataEntry &entry = entries.front();
    if( entry.id != ref.curveId || entry.wellId != ref.wellId || entry.parentId != ref.logSetId ||
        entry.sourceId != ref.source.sourceId || ( entry.count >= 0 && entry.count != ref.totalSamples ) )
      return fail( QStringLiteral( "petrophysics_curve_mismatch" ) );
    if( !ref.wellboreKey.isEmpty() )
    {
      std::optional<data::WellboreRef> bore;
      if( !service.findWellbore( data::SourceWellboreKey{ ref.source.sourceId, "file" }, bore, detail ) )
        return fail( QStringLiteral( "wellbore_query_unavailable" ) );
      if( !bore || bore->wellId != ref.wellId || QString::fromStdString( bore->key ) != ref.wellboreKey )
        return fail( QStringLiteral( "petrophysics_wellbore_mismatch" ) );
    }
    data::CurveReadOptions budget;
    budget.maxSamples = plan.sampleCount;
    budget.maxLegacyBytes = 0; // 旧存储需要迁移时明确拒绝，不整文件载入
    budget.maxReadBytes = kReadByteBudget - metrics.chargedBytes();
    budget.cancelled = cancelled;
    if( budget.maxReadBytes < 1 )
      return fail( QStringLiteral( "petrophysics_read_budget" ) );
    budget.maxMetadataBytes = qMin<qint64>( 65536, budget.maxReadBytes );
    budget.maxMetadataFieldBytes = 8192;
    data::CurveWindowQuery query;
    query.curveId = ref.curveId;
    query.firstSample = plan.firstSample;
    query.sampleCount = plan.sampleCount;
    query.processed = plan.processed;
    query.includeAuxiliaryAxes = false;
    data::CurveWindowResult window;
    data::CurveReadStats usage;
    const bool read = service.readCurveWindow( query, window, detail, budget, &usage );
    charge( metrics, usage );
    if( negativeStats( usage ) || metrics.chargedBytes() > kReadByteBudget || metrics.legacyBytes != 0 )
      return fail( QStringLiteral( "petrophysics_read_budget" ) );
    if( !read )
    {
      if( stopped() )
        return fail( QStringLiteral( "cancelled" ) );
      if( detail.rfind( "CurveWindowMigrationRequired:", 0 ) == 0 )
        return fail( QStringLiteral( "petrophysics_chunk_storage_required" ) );
      if( detail.rfind( "CurveWindowBudgetExceeded:", 0 ) == 0 )
        return fail( QStringLiteral( "petrophysics_read_budget" ) );
      return fail( QStringLiteral( "petrophysics_read_failed" ) );
    }
    RoleWindow roleWindow;
    const QString code = checkWindow( window, role, plan, &roleWindow );
    if( !code.isEmpty() )
      return fail( code );
    out.windows.append( std::move( roleWindow ) );
  }
  if( stopped() )
    return fail( QStringLiteral( "cancelled" ) );
  data::ModelChangeHead live;
  if( !service.readModelChangeHead( live, detail ) || !live.available || !headMatches( live ) )
    return fail( QStringLiteral( "petrophysics_model_changed" ) );
  out.io = metrics;
  out.ok = true;
  out.code = QStringLiteral( "ok" );
  return out;
}

QString alignPetrophysWindows( const QVector<RoleWindow> &windows, PetrophysCurvePlan *plan,
                               FrozenSnapshot *snapshot, const std::function<bool()> &cancelled )
{
  const auto fail = []( const QString &code ) { return code; };
  const int n = plan->sampleCount;
  if( windows.size() != plan->roles.size() || windows.isEmpty() )
    return fail( QStringLiteral( "petrophysics_window_out_of_range" ) );
  int driverIndex = -1;
  for( int i = 0; i < plan->roles.size(); ++i )
    if( plan->roles.at( i ).role == plan->driverRole )
      driverIndex = i;
  if( driverIndex < 0 )
    return fail( QStringLiteral( "petrophysics_driver_role_invalid" ) );
  const RoleWindow &driver = windows.at( driverIndex );
  if( driver.depths.size() != n || driver.values.size() != n || driver.quality.size() != n )
    return fail( QStringLiteral( "petrophysics_window_out_of_range" ) );
  FrozenSnapshot out;
  out.depths = driver.depths;
  plan->mdFirst = out.depths.first();
  plan->mdLast = out.depths.last();
  plan->axisResolved = true;
  const double driverScale = resolveDepthUnit( driver.depthUnit ).scale;
  for( int i = 0; i < windows.size(); ++i )
  {
    if( cancelled && cancelled() )
      return fail( QStringLiteral( "cancelled" ) );
    const RoleWindow &window = windows.at( i );
    RolePlan &role = plan->roles[i];
    if( window.depths.size() != n || window.values.size() != n || window.quality.size() != n )
      return fail( QStringLiteral( "petrophysics_window_out_of_range" ) );
    role.curveName = window.curveName;
    role.samples = n;
    for( int j = 0; j < n; ++j )
    {
      if( window.quality.at( j ) & 1U )
        ++role.sourceNull;
      if( window.quality.at( j ) & 2U )
        ++role.thresholdAnomaly;
      if( window.quality.at( j ) & 4U )
        ++role.edited;
    }
    FrozenCurve curve;
    // 精确同轴只在声明深度单位同族时成立：数值相同的米/英尺数组是两条不同的轴，
    // 必须走单位换算 + resampleLinear（否则会把英尺窗当成米窗直接复用）。
    const bool sameDepthFamily =
        resolveDepthUnit( window.depthUnit ).family == resolveDepthUnit( driver.depthUnit ).family;
    if( i == driverIndex || ( sameDepthFamily && window.depths == driver.depths ) )
    {
      // 精确同轴：直接复用，零重采样。
      curve.values = window.values;
      curve.quality = window.quality;
      role.resampled = false;
    }
    else
    {
      // 同井支同 MD 基准的合法不同网格：先把源深度确定换算到驱动单位，再沿用
      // resampleLinear（不外推、不跨缺失插值）。
      const double sourceScale = resolveDepthUnit( window.depthUnit ).scale;
      std::vector<double> sourceDepths( n ), refDepths( driver.depths.cbegin(), driver.depths.cend() ),
          sourceValues( window.values.cbegin(), window.values.cend() ), aligned;
      for( size_t j = 0; j < n; ++j )
        sourceDepths[j] = window.depths.at( int( j ) ) * sourceScale / driverScale;
      if( !paleo::petrophys::resampleLinear( refDepths, sourceDepths, sourceValues, aligned ) )
        return fail( QStringLiteral( "petrophysics_axis_invalid" ) );
      for( size_t j = 0; j < n; ++j )
        if( refDepths[j] < sourceDepths.front() || refDepths[j] > sourceDepths.back() )
          ++role.uncovered;
      // NaN 不等于自身：缺测只能逐个判定，不能用 count(kNan)。
      const int missing = int( std::count_if( aligned.cbegin(), aligned.cend(),
                                              []( double value ) { return std::isnan( value ); } ) );
      role.resampleMissing = missing - role.uncovered;
      role.resampled = true;
      curve.values = QVector<double>( aligned.cbegin(), aligned.cend() );
      curve.quality = QVector<quint8>( n, 0 );
    }
    role.missing = int( std::count_if( curve.values.cbegin(), curve.values.cend(),
                                       []( double value ) { return std::isnan( value ); } ) );
    // 归一化到核单位（GR 响应单位原样；密度 g/cc、声波 µs/m 等按声明系数）。
    for( double &value : curve.values )
      if( !std::isnan( value ) )
        value *= role.unit.scale;
    out.curves.append( std::move( curve ) );
  }
  if( cancelled && cancelled() )
    return fail( QStringLiteral( "cancelled" ) );
  *snapshot = std::move( out );
  return {};
}

QString writePetrophysSnapshot( const QString &projectDir, const PetrophysCurvePlan &plan,
                                const FrozenSnapshot &snapshot, QString *sha256, qint64 *bytes,
                                const std::function<bool()> &cancelled )
{
  *sha256 = {};
  *bytes = 0;
  const int n = plan.sampleCount;
  if( !plan.axisResolved || snapshot.depths.size() != n || snapshot.curves.size() != plan.roles.size() )
    return QStringLiteral( "petrophysics_window_out_of_range" );
  for( const FrozenCurve &curve : snapshot.curves )
    if( curve.values.size() != n || curve.quality.size() != n )
      return QStringLiteral( "petrophysics_window_out_of_range" );
  const QByteArray content = encodeSnapshot( plan, snapshot );
  if( content.size() > kMaxSnapshotBytes )
    return QStringLiteral( "petrophysics_snapshot_budget_exceeded" );
  const QString sha = QString::fromLatin1( sha256Hex( content ) );
  const QString relative = petrophysSnapshotRelativePath( sha );
  // 写之前先按受管路径解析整条路径：已存在的任一段是链接/联接/越界即拒——不是写完再查，
  // 预埋的 <sha> 联接不会被写穿。
  const QString file = managedpath::resolveManagedPath( projectDir, relative );
  if( file.isEmpty() )
    return QStringLiteral( "petrophys_snapshot_path_unsafe" );
  const QString directory = QFileInfo( file ).absolutePath();
  const QString root = QFileInfo( directory ).absolutePath();
  if( QFileInfo::exists( file ) )
  {
    // 内容寻址目录已被占用：同内容即去重复用；不同内容 = 被改动/损坏。目录名就是
    // 本次编码内容的摘要，所以用刚生成的内容原子覆盖修复，不让一份坏快照永久卡死
    // 同一内容的后续准备（读取侧对不符快照仍然拒绝，见 readPetrophysSnapshot）。
    // 先关句柄再覆盖（Windows 不允许替换仍被打开的文件）。
    const QByteArray current = [&] {
      QFile existing( file );
      return existing.open( QIODevice::ReadOnly ) ? existing.read( kMaxSnapshotBytes + 1 ) : QByteArray();
    }();
    if( current.isEmpty() || sha256Hex( current ) != sha )
    {
      if( !QFileInfo( file ).isFile() || ( cancelled && cancelled() ) )
        return QStringLiteral( "petrophysics_snapshot_unavailable" );
      QSaveFile out( file );
      if( !out.open( QIODevice::WriteOnly ) || out.write( content ) != content.size() || !out.commit() )
        return QStringLiteral( "petrophysics_snapshot_write_failed" );
    }
  }
  else
  {
    if( cancelled && cancelled() )
      return QStringLiteral( "cancelled" );
    // 建目录后复核受管路径解析仍安全（无链接别名/越界）。
    if( !QDir().mkpath( root ) || managedpath::resolveManagedPath( projectDir, snapshotRootRelative() ).isEmpty() )
      return QStringLiteral( "petrophys_snapshot_path_unsafe" );
    QTemporaryDir temporary( root + QStringLiteral( "/.prepare-XXXXXX" ) );
    if( !temporary.isValid() )
      return QStringLiteral( "petrophys_snapshot_write_failed" );
    {
      QSaveFile out( temporary.path() + QLatin1Char( '/' ) + QLatin1String( kSnapshotFile ) );
      if( !out.open( QIODevice::WriteOnly ) || out.write( content ) != content.size() || !out.commit() )
        return QStringLiteral( "petrophys_snapshot_write_failed" );
    }
    if( cancelled && cancelled() )
      return QStringLiteral( "cancelled" );
    // 同文件系统内整目录 rename = 原子发布；并发同内容快照先到者胜。
    if( !QDir().rename( temporary.path(), directory ) && !QFileInfo::exists( file ) )
    {
      // rename 失败说明目标已出现：再解析一次，目标若是链接/联接就不往下写。
      if( managedpath::resolveManagedPath( projectDir, relative ).isEmpty() )
        return QStringLiteral( "petrophys_snapshot_path_unsafe" );
      if( !QDir().mkpath( directory ) )
        return QStringLiteral( "petrophys_snapshot_write_failed" );
      QSaveFile out( file );
      if( !out.open( QIODevice::WriteOnly ) || out.write( content ) != content.size() || !out.commit() )
        return QStringLiteral( "petrophys_snapshot_write_failed" );
    }
  }
  if( managedpath::resolveManagedPath( projectDir, relative ) != file )
    return QStringLiteral( "petrophys_snapshot_path_unsafe" );
  // 读回复核走与恢复完全相同的可信定位、摘要比对与头字段对账。
  PetrophysCurvePlan probe = plan;
  probe.snapshotPath = relative;
  probe.snapshotSha256 = sha;
  probe.snapshotBytes = content.size();
  FrozenSnapshot check;
  const QString code = readPetrophysSnapshot( projectDir, probe, &check );
  if( !code.isEmpty() )
    return code;
  *sha256 = sha;
  *bytes = content.size();
  return {};
}

QString readPetrophysSnapshot( const QString &projectDir, const PetrophysCurvePlan &plan, FrozenSnapshot *snapshot )
{
  *snapshot = {};
  if( plan.snapshotSha256.isEmpty() || !plan.axisResolved )
    return QStringLiteral( "petrophysics_snapshot_unavailable" );
  const QByteArray bytes = readSnapshotBytes( projectDir, plan );
  if( bytes.isEmpty() )
    return QStringLiteral( "petrophysics_snapshot_unavailable" );
  return decodeSnapshot( bytes, plan, snapshot );
}

QString resolveFrozenBaseline( const FrozenSnapshot &snapshot, PetrophysCurvePlan *plan )
{
  if( !isVshFormula( plan->formula ) || plan->grBaselineMode != QLatin1String( kBaselineWindowExtrema ) )
    return {};
  for( int i = 0; i < plan->roles.size(); ++i )
  {
    if( plan->roles.at( i ).role != Role::GR )
      continue;
    const QVector<double> &gr = snapshot.curves.at( i ).values;
    double minimum = 0.0, maximum = 0.0;
    // 窗口极值 = 选中窗口内的非空极值（不是全井基线）；全空或常数 → 无基线可谈。
    if( gr.isEmpty() || !paleo::petrophys::grExtrema( gr.constData(), int( gr.size() ), &minimum, &maximum ) ||
        !( maximum > minimum ) )
      return QStringLiteral( "petrophysics_baseline_degenerate" );
    plan->grBaselineMin = minimum;
    plan->grBaselineMax = maximum;
    plan->grBaselineUnit = plan->roles.at( i ).unit.canonicalUnit;
    plan->grBaselineResolved = true;
    return {};
  }
  return QStringLiteral( "petrophysics_invalid_plan" );
}

QString materializePetrophysPlan( const QString &modelDirectory, const QString &projectDir, PetrophysCurvePlan *plan,
                                  const std::function<bool()> &cancelled )
{
  const auto stopped = [&] { return cancelled && cancelled(); };
  QString code = validateCurvePlan( *plan, false );
  if( !code.isEmpty() )
    return code;
  if( stopped() )
    return QStringLiteral( "cancelled" );
  const Materialization materialized = materializePetrophysWindows( modelDirectory, *plan, cancelled );
  if( !materialized.ok )
    return stopped() ? QStringLiteral( "cancelled" ) : materialized.code;
  FrozenSnapshot snapshot;
  code = alignPetrophysWindows( materialized.windows, plan, &snapshot, cancelled );
  if( !code.isEmpty() )
    return code;
  code = resolveFrozenBaseline( snapshot, plan );
  if( !code.isEmpty() )
    return code;
  plan->readMetrics = materialized.io.toVariantMap();
  QString sha;
  qint64 bytes = 0;
  code = writePetrophysSnapshot( projectDir, *plan, snapshot, &sha, &bytes, cancelled );
  if( !code.isEmpty() )
    return code;
  plan->snapshotPath = petrophysSnapshotRelativePath( sha );
  plan->snapshotSha256 = sha;
  plan->snapshotBytes = bytes;
  return validateCurvePlan( *plan, true );
}

QString verifyPetrophysSnapshot( const QString &projectDir, const PetrophysCurvePlan &plan )
{
  FrozenSnapshot snapshot;
  return readPetrophysSnapshot( projectDir, plan, &snapshot );
}

} // namespace paleo::petrophys_atom

// 层：数据
// services/wellclusterinputs.cpp — 见 wellclusterinputs.h。
#include "wellclusterinputs.h"
#include "authenticatedartifactreader.h"
#include "domain/wellnumeric.h"
#include "metadata/managedpath.h"
#include "wellcluster_internal.h"
#include "wellclustermodel.h"

#include <paleo_data/object_descriptor.h>
#include <paleo_data/service.h>

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QSaveFile>
#include <QStringDecoder>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#include <optional>

namespace paleo::well_cluster
{
namespace
{

constexpr quint32 kSnapshotMagic = 0x4D31434CU; // "M1CL"
constexpr quint32 kSnapshotFormatVersion = 1;
constexpr qint64 kMaxHeaderBytes = 8192;
constexpr unsigned int kSdkQualityMask = 7U;

struct ReadMetrics
{
  qint64 payloadBytes = 0;
  qint64 legacyBytes = 0;
  qint64 metadataTextBytes = 0;
  qint64 sourceTextBytes = 0;
  qint64 axisBlocks = 0;
  qint64 valueBlocks = 0;
  qint64 windows = 0;

  qint64 totalBytes() const { return payloadBytes + metadataTextBytes + sourceTextBytes; }
  QVariantMap toVariantMap() const
  {
    return { { QStringLiteral( "payload_bytes" ), qlonglong( payloadBytes ) },
             { QStringLiteral( "legacy_bytes" ), qlonglong( legacyBytes ) },
             { QStringLiteral( "metadata_text_bytes" ), qlonglong( metadataTextBytes ) },
             { QStringLiteral( "source_text_bytes" ), qlonglong( sourceTextBytes ) },
             { QStringLiteral( "axis_blocks" ), qlonglong( axisBlocks ) },
             { QStringLiteral( "value_blocks" ), qlonglong( valueBlocks ) },
             { QStringLiteral( "windows" ), qlonglong( windows ) } };
  }
};

struct DecodedWindow
{
  QString unit;
  QString depthUnit;
  QString mdReference;
  std::vector<double> mdM;
  std::vector<double> values;
  std::vector<quint8> quality;
  qint64 missingCount = 0;
  qint64 nonFiniteCount = 0;
  qint64 nullCount = 0;
  qint64 outOfRangeCount = 0;
  qint64 editedCount = 0;
};

QString utf8( const std::string &value, bool *valid )
{
  QStringDecoder decoder( QStringDecoder::Utf8 );
  const QString result = decoder( QByteArrayView( value.data(), qsizetype( value.size() ) ) );
  *valid = *valid && !decoder.hasError() && !result.contains( QChar( 0 ) );
  return result;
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

bool headMatches( const data::DataService &service, const document::WellRef &well, QString *generationOut = nullptr )
{
  data::ModelChangeHead head;
  std::string detail;
  if( !service.readModelChangeHead( head, detail ) || !head.available )
    return false;
  const QString gen = QString::fromStdString( head.generation );
  if( generationOut )
    *generationOut = gen;
  return QString::fromStdString( head.storeId ) == well.modelStoreIdentity && gen == well.modelGeneration &&
         head.sequence == well.queryHead;
}

QString checkSourceEntry( const data::DataService &service, const document::SourceRef &ref, const QString &modelDirectory,
                          const document::SourceRecord &record, ReadMetrics *metrics, qint64 maxTotalBytes )
{
  if( record.ref != ref || !record.fingerprint.valid() || record.fingerprint.stored() != ref.fileRevisionId ||
      QDir::cleanPath( record.modelDirectory ) != QDir::cleanPath( modelDirectory ) )
    return QStringLiteral( "source_revision_changed" );
  const qint64 remaining = maxTotalBytes - metrics->totalBytes();
  if( remaining < 1 )
    return QStringLiteral( "cluster_read_budget" );
  data::SourceIndexEntry entry;
  data::SourceIndexReadOptions opts;
  opts.maxFieldBytes = qMin<qint64>( 8192, remaining );
  opts.maxTextBytes = qMin<qint64>( 8192, remaining );
  data::SourceIndexReadStats stats;
  std::string detail;
  if( !service.readSourceIndexEntry( ref.sourceId, entry, detail, opts, &stats ) )
  {
    if( detail.rfind( "SourceIndexValueBudgetExceeded", 0 ) == 0 )
      return QStringLiteral( "cluster_read_budget" );
    return QStringLiteral( "source_revision_changed" );
  }
  if( stats.textBytesRead < 0 || stats.textBytesRead > remaining )
    return QStringLiteral( "cluster_read_budget" );
  metrics->sourceTextBytes += stats.textBytesRead;
  if( metrics->totalBytes() > maxTotalBytes )
    return QStringLiteral( "cluster_read_budget" );
  if( entry.id != ref.sourceId || !entry.active || QString::fromStdString( entry.sha256 ) != ref.fileRevisionId )
    return QStringLiteral( "source_revision_changed" );
  return {};
}

// 读一条特征曲线窗：只取有限窗，不插值/不重采样/不换算特征单位；缺测行在此登记、整行退出矩阵。
QString readOneCurve( const data::DataService &service, const FeaturePlan &feature, const document::WellRef &well,
                      const QString &modelDirectory, const document::SourceRecord &record, bool processed,
                      ReadMetrics *metrics, const std::function<bool()> &cancelled, DecodedWindow *out )
{
  if( cancelled && cancelled() )
    return QStringLiteral( "cancelled" );
  const CurveWindowSelection &sel = feature.window;

  const QString srcErr = checkSourceEntry( service, sel.ref.source, modelDirectory, record, metrics, kMaxSdKReadBytes );
  if( !srcErr.isEmpty() )
    return srcErr;

  const qint64 metaRem = kMaxSdKReadBytes - metrics->totalBytes();
  if( metaRem < 8192 )
    return QStringLiteral( "cluster_read_budget" );
  std::vector<data::DataEntry> entries;
  bool more = false;
  data::MetadataReadOptions listOpts;
  listOpts.maxFieldBytes = 4096;
  listOpts.maxTextBytes = qMin<qint64>( 8192, metaRem );
  data::MetadataReadStats listStats;
  std::string detail;
  if( !service.listDataPage( "curves", sel.ref.wellId, sel.ref.curveId - 1, 1, entries, more, detail, listOpts,
                             &listStats ) )
  {
    if( detail.rfind( "DataPageValueBudgetExceeded", 0 ) == 0 )
      return QStringLiteral( "cluster_read_budget" );
    return QStringLiteral( "cluster_metadata_unavailable" );
  }
  if( listStats.textBytesRead < 0 || listStats.textBytesRead > listOpts.maxTextBytes )
    return QStringLiteral( "cluster_read_budget" );
  metrics->metadataTextBytes += listStats.textBytesRead;
  if( metrics->totalBytes() > kMaxSdKReadBytes )
    return QStringLiteral( "cluster_read_budget" );
  if( entries.size() != 1 )
    return QStringLiteral( "cluster_curve_mismatch" );
  const data::DataEntry &entry = entries.front();
  if( entry.id != sel.ref.curveId || entry.wellId != well.modelWellId || entry.parentId != sel.ref.logSetId ||
      entry.sourceId != sel.ref.source.sourceId || ( entry.count >= 0 && entry.count != sel.ref.totalSamples ) )
    return QStringLiteral( "cluster_curve_mismatch" );
  // 曲线名是兼容验证（实际名须等于训练/请求合同），不是按名称找源。
  bool nameEncoding = true;
  const QString entryName = utf8( entry.name, &nameEncoding );
  if( !nameEncoding || entryName != feature.curveName )
    return QStringLiteral( "cluster_curve_mismatch" );

  const qint64 readRem = kMaxSdKReadBytes - metrics->totalBytes();
  if( readRem < 1 )
    return QStringLiteral( "cluster_read_budget" );
  data::CurveReadOptions opts;
  opts.maxSamples = sel.sampleCount;
  opts.maxLegacyBytes = 0; // 旧存储需要迁移时明确拒绝，不整文件载入
  opts.maxReadBytes = readRem;
  opts.maxMetadataBytes = qMin<qint64>( 65536, readRem );
  opts.maxMetadataFieldBytes = 8192;
  opts.cancelled = cancelled;

  data::CurveWindowQuery query;
  query.curveId = sel.ref.curveId;
  query.firstSample = sel.firstSample;
  query.sampleCount = sel.sampleCount;
  query.processed = processed;
  query.includeAuxiliaryAxes = false;

  data::CurveWindowResult window;
  data::CurveReadStats stats;
  const bool ok = service.readCurveWindow( query, window, detail, opts, &stats );
  if( stats.payloadBytesRead < 0 || stats.legacyBytesMaterialized < 0 || stats.metadataBytesRead < 0 ||
      stats.axisBlocksRead < 0 || stats.valueBlocksRead < 0 )
    return QStringLiteral( "cluster_read_budget" );
  metrics->payloadBytes += stats.payloadBytesRead;
  metrics->legacyBytes += stats.legacyBytesMaterialized;
  metrics->metadataTextBytes += stats.metadataBytesRead;
  metrics->axisBlocks += stats.axisBlocksRead;
  metrics->valueBlocks += stats.valueBlocksRead;
  ++metrics->windows;
  if( metrics->legacyBytes != 0 || metrics->totalBytes() > kMaxSdKReadBytes )
    return QStringLiteral( "cluster_read_budget" );
  if( !ok )
  {
    if( cancelled && cancelled() )
      return QStringLiteral( "cancelled" );
    if( detail.rfind( "CurveWindowMigrationRequired:", 0 ) == 0 )
      return QStringLiteral( "cluster_chunk_storage_required" );
    if( detail.rfind( "CurveWindowBudgetExceeded:", 0 ) == 0 )
      return QStringLiteral( "cluster_read_budget" );
    return QStringLiteral( "cluster_read_failed" );
  }

  for( const auto origin : { window.depthOrigins.depthType, window.depthOrigins.depthUnit, window.depthOrigins.mdReference } )
  {
    if( origin == data::CurveDepthOrigin::Unknown )
      return QStringLiteral( "cluster_semantics_required" );
    if( origin != data::CurveDepthOrigin::Declared )
      return QStringLiteral( "cluster_semantics_inferred" );
  }
  const size_t n = size_t( sel.sampleCount );
  const data::CurveSlice &curve = window.curve;
  if( window.firstSample != sel.firstSample || window.totalSamples != sel.ref.totalSamples || curve.curveId != sel.ref.curveId )
    return QStringLiteral( "cluster_curve_changed" );
  if( curve.depths.size() != n || curve.values.size() != n || curve.quality.size() != n ||
      ( !curve.rawValues.empty() && curve.rawValues.size() != n ) || !window.tvdValues.empty() ||
      !window.tvdssValues.empty() )
    return QStringLiteral( "cluster_window_out_of_range" );

  bool encoding = true;
  const QString unit = utf8( curve.unit, &encoding );
  const QString curveName = utf8( curve.name, &encoding );
  const QString depthType = utf8( window.depthInfo.depthType, &encoding );
  const QString depthUnit = utf8( window.depthInfo.depthUnit, &encoding );
  const QString mdRef = utf8( window.depthInfo.mdReference, &encoding );
  if( !encoding || unit != sel.ref.unit || curveName != feature.curveName || depthType != sel.ref.depthType ||
      depthUnit != sel.ref.depthUnit || mdRef != sel.ref.depthReference )
    return QStringLiteral( "cluster_semantics_changed" );

  const std::optional<double> mdScale = wellnumeric::depthScaleToMetres( depthUnit );
  if( !mdScale || !std::isfinite( *mdScale ) || !( *mdScale > 0.0 ) || *mdScale != feature.depthScaleToM )
    return QStringLiteral( "cluster_depth_unit_unsupported" );

  out->unit = unit;
  out->depthUnit = depthUnit;
  out->mdReference = mdRef;
  out->mdM.resize( n );
  out->values.resize( n );
  out->quality.resize( n );
  out->missingCount = 0;
  out->nonFiniteCount = 0;
  out->nullCount = 0;
  out->outOfRangeCount = 0;
  out->editedCount = 0;

  for( size_t i = 0; i < n; ++i )
  {
    if( ( i & 4095U ) == 0U && cancelled && cancelled() )
      return QStringLiteral( "cancelled" );
    const double rawDepth = curve.depths[i];
    if( !std::isfinite( rawDepth ) )
      return QStringLiteral( "cluster_axis_invalid" );
    const double depthM = rawDepth * *mdScale;
    if( !std::isfinite( depthM ) || ( i > 0 && !( depthM > out->mdM[i - 1] ) ) )
      return QStringLiteral( "cluster_axis_invalid" );
    if( curve.quality[i] & ~kSdkQualityMask )
      return QStringLiteral( "cluster_quality_unknown" );
    const quint8 quality = quint8( curve.quality[i] );
    const double rawVal = curve.values[i];
    if( quality & 1U )
      ++out->missingCount;
    else if( !std::isfinite( rawVal ) )
      ++out->nonFiniteCount;
    else if( wellnumeric::isNullCurveValue( rawVal ) )
      ++out->nullCount;
    if( quality & 2U )
      ++out->outOfRangeCount;
    if( quality & 4U )
      ++out->editedCount;
    out->mdM[i] = depthM;
    out->values[i] = rawVal;
    out->quality[i] = quality;
  }
  return {};
}

QString verifyWellboreScope( const data::DataService &service, const WellClusterPlan &plan, QString *resolvedScopeOut )
{
  std::vector<std::optional<data::WellboreRef>> bores( size_t( plan.features.size() ) );
  std::string detail;
  for( size_t f = 0; f < bores.size(); ++f )
  {
    if( !service.findWellbore( data::SourceWellboreKey{ plan.features[int( f )].window.ref.source.sourceId, "file" },
                               bores[f], detail ) )
      return QStringLiteral( "wellbore_query_unavailable" );
  }
  const QString reqKey = plan.wellboreKey;
  if( !reqKey.isEmpty() )
  {
    for( const auto &b : bores )
      if( !b || b->wellId != plan.well.modelWellId || QString::fromStdString( b->key ) != reqKey )
        return QStringLiteral( "cluster_wellbore_unconfirmed" );
    *resolvedScopeOut = QStringLiteral( "wellbore" );
    return {};
  }
  // 井级输入：全部特征须证明同井；已确认多井支冲突/歧义即拒绝。
  QStringList confirmedKeys;
  for( const auto &b : bores )
  {
    if( !b )
      continue;
    if( b->wellId != plan.well.modelWellId )
      return QStringLiteral( "cluster_wellbore_conflict" );
    const QString k = QString::fromStdString( b->key );
    if( !confirmedKeys.contains( k ) )
      confirmedKeys.append( k );
  }
  if( confirmedKeys.size() > 1 )
    return QStringLiteral( "cluster_wellbore_conflict" );
  data::WellborePage borePage;
  if( !service.listWellbores( plan.well.modelWellId, "", 8, borePage, detail ) )
    return QStringLiteral( "wellbore_query_unavailable" );
  if( borePage.items.size() > 1 && !confirmedKeys.isEmpty() )
    return QStringLiteral( "cluster_wellbore_ambiguous" );
  *resolvedScopeOut = QStringLiteral( "well" );
  return {};
}

// 各特征 MD 换算到 m 后逐点相同（仅容许 ≤ kAxisPointToleranceUlps 个 ULP 的单位换入舍入）。
bool sameAxisPoint( double a, double b )
{
  if( a == b )
    return true;
  const double scale = std::max( { 1.0, std::abs( a ), std::abs( b ) } );
  return std::abs( a - b ) <= kAxisPointToleranceUlps * std::numeric_limits<double>::epsilon() * scale;
}

QByteArray encodeSnapshot( const WellClusterPlan &plan, const FrozenClusterSnapshot &snap )
{
  const QJsonObject header{
      { QStringLiteral( "schema" ), QString::fromLatin1( kSnapshotSchema ) },
      { QStringLiteral( "plan_digest" ), wellClusterPlanDigest( plan ) },
      { QStringLiteral( "rows" ), snap.rows() },
      { QStringLiteral( "features" ), snap.features() },
      { QStringLiteral( "model_bytes" ), snap.modelBytes.size() } };
  const QByteArray headerBytes = QJsonDocument( header ).toJson( QJsonDocument::Compact );

  const qsizetype n = snap.rows();
  const qsizetype d = snap.features();
  QByteArray bytes;
  const qsizetype expectedSize = 12 + headerBytes.size() + n * 8 + d * n * 9 + n + snap.modelBytes.size();
  bytes.reserve( expectedSize );
  detail::appendU32( &bytes, kSnapshotMagic );
  detail::appendU32( &bytes, kSnapshotFormatVersion );
  detail::appendU32( &bytes, quint32( headerBytes.size() ) );
  bytes.append( headerBytes );
  for( double v : snap.mdM )
    detail::appendF64( &bytes, v );
  for( int f = 0; f < d; ++f )
    for( double v : snap.values[size_t( f )] )
      detail::appendF64( &bytes, v );
  for( int f = 0; f < d; ++f )
    for( quint8 q : snap.quality[size_t( f )] )
      bytes.append( char( q ) );
  for( quint8 v : snap.valid )
    bytes.append( char( v ) );
  bytes.append( snap.modelBytes );
  return bytes;
}

QString decodeSnapshot( QByteArrayView bytes, const WellClusterPlan &plan, FrozenClusterSnapshot *out )
{
  qsizetype pos = 0;
  quint32 magic = 0, version = 0, headerLen = 0;
  if( !detail::readU32( bytes, &pos, &magic ) || !detail::readU32( bytes, &pos, &version ) ||
      !detail::readU32( bytes, &pos, &headerLen ) || magic != kSnapshotMagic || version != kSnapshotFormatVersion ||
      headerLen < 2 || headerLen > kMaxHeaderBytes || pos + qsizetype( headerLen ) > bytes.size() )
    return QStringLiteral( "cluster_snapshot_corrupt" );
  const QJsonDocument doc = QJsonDocument::fromJson( QByteArray( bytes.data() + pos, qsizetype( headerLen ) ) );
  pos += qsizetype( headerLen );
  if( !doc.isObject() )
    return QStringLiteral( "cluster_snapshot_corrupt" );
  const QJsonObject header = doc.object();
  const int d = plan.features.size();
  const qint64 modelBytes = header.value( QStringLiteral( "model_bytes" ) ).toInteger( -1 );
  const bool apply = plan.mode == QLatin1String( kModeApply );
  if( header.value( QStringLiteral( "schema" ) ).toString() != QLatin1String( kSnapshotSchema ) ||
      header.value( QStringLiteral( "plan_digest" ) ).toString() != wellClusterPlanDigest( plan ) ||
      header.value( QStringLiteral( "rows" ) ).toInt( -1 ) != plan.rows || header.value( QStringLiteral( "features" ) ).toInt( -1 ) != d ||
      modelBytes < 0 || modelBytes > kMaxModelBytes || ( apply ? modelBytes != plan.sourceModel.byteSize : modelBytes != 0 ) )
    return QStringLiteral( "cluster_snapshot_mismatch" );
  const qsizetype n = plan.rows;
  const qsizetype expectedTail = n * 8 + qsizetype( d ) * n * 9 + n + qsizetype( modelBytes );
  if( pos + expectedTail != bytes.size() )
    return QStringLiteral( "cluster_snapshot_corrupt" );

  FrozenClusterSnapshot snap;
  snap.mdM.resize( size_t( n ) );
  snap.values.resize( size_t( d ) );
  snap.quality.resize( size_t( d ) );
  snap.valid.assign( size_t( n ), 0 );
  for( qsizetype i = 0; i < n; ++i )
  {
    if( !detail::readF64Bits( bytes, &pos, &snap.mdM[size_t( i )] ) || !std::isfinite( snap.mdM[size_t( i )] ) ||
        ( i > 0 && !( snap.mdM[size_t( i )] > snap.mdM[size_t( i - 1 )] ) ) )
      return QStringLiteral( "cluster_snapshot_corrupt" );
  }
  for( int f = 0; f < d; ++f )
  {
    snap.values[size_t( f )].resize( size_t( n ) );
    for( qsizetype i = 0; i < n; ++i )
      detail::readF64Bits( bytes, &pos, &snap.values[size_t( f )][size_t( i )] ); // 允许 NaN/Inf：缺测行按掩码退出
  }
  for( int f = 0; f < d; ++f )
  {
    snap.quality[size_t( f )].resize( size_t( n ) );
    for( qsizetype i = 0; i < n; ++i )
    {
      const quint8 q = quint8( bytes[pos++] );
      if( q & ~kSdkQualityMask )
        return QStringLiteral( "cluster_snapshot_corrupt" );
      snap.quality[size_t( f )][size_t( i )] = q;
    }
  }
  for( qsizetype i = 0; i < n; ++i )
  {
    const quint8 stored = quint8( bytes[pos++] );
    snap.valid[size_t( i )] = rowIsValid( snap, int( i ) ) ? 1 : 0;
    if( stored > 1 || stored != snap.valid[size_t( i )] )
      return QStringLiteral( "cluster_snapshot_corrupt" );
  }
  snap.modelBytes = QByteArray( bytes.data() + pos, qsizetype( modelBytes ) );
  pos += qsizetype( modelBytes );
  int validRows = 0;
  for( quint8 v : snap.valid )
    validRows += int( v );
  if( validRows != plan.validRows )
    return QStringLiteral( "cluster_snapshot_mismatch" );
  if( apply )
  {
    const QString sha = QString::fromLatin1( QCryptographicHash::hash( snap.modelBytes, QCryptographicHash::Sha256 ).toHex() );
    if( sha != plan.sourceModel.sha256 )
      return QStringLiteral( "cluster_model_mismatch" );
  }
  if( out )
    *out = std::move( snap );
  return {};
}

QString locateSnapshotFile( const QString &projectDir, const WellClusterPlan &plan )
{
  const QString sha = plan.snapshotSha256;
  if( !detail::isHex64( sha ) || plan.snapshotPath != wellClusterSnapshotRelativePath( sha ) )
    return {};
  const QString path = managedpath::resolveManagedPath( projectDir, plan.snapshotPath );
  if( path.isEmpty() || !regularFile( QFileInfo( path ) ) )
    return {};
  return path;
}

} // namespace

bool rowIsValid( const FrozenClusterSnapshot &snapshot, int row )
{
  const int d = snapshot.features();
  for( int f = 0; f < d; ++f )
  {
    const size_t i = size_t( row );
    if( snapshot.quality[size_t( f )][i] & 1U )
      return false;
    const double v = snapshot.values[size_t( f )][i];
    if( !std::isfinite( v ) || wellnumeric::isNullCurveValue( v ) )
      return false;
  }
  return true;
}

QString readAuthenticatedModel( const ModelArtifactIdentity &identity, QByteArray *bytes,
                                const std::function<bool()> &cancelled )
{
  if( !bytes || identity.byteSize < 1 || identity.byteSize > kMaxModelBytes || !detail::isHex64( identity.sha256 ) ||
      identity.absolutePath.isEmpty() || identity.scopeKey.isEmpty() )
    return QStringLiteral( "invalid_model_ref" );
  artifacts::AuthenticatedArtifactReader reader;
  const artifacts::AuthenticatedArtifactReader::Identity artifact{ identity.scopeKey, identity.absolutePath,
                                                                   identity.sha256, identity.byteSize };
  QByteArray collected;
  collected.reserve( qsizetype( identity.byteSize ) );
  int pages = 0;
  for( qint64 offset = 0; offset < identity.byteSize; ++pages )
  {
    if( pages >= kMaxModelReadPages )
      return QStringLiteral( "cluster_model_unavailable" );
    if( cancelled && cancelled() )
      return QStringLiteral( "cancelled" );
    const int wanted = int( qMin<qint64>( kReadPageBytes, identity.byteSize - offset ) );
    const artifacts::AuthenticatedArtifactReader::Page page = reader.read( artifact, offset, wanted, cancelled );
    if( page.code != QLatin1String( "ok" ) )
      return page.code == QLatin1String( "cancelled" ) ? QStringLiteral( "cancelled" )
                                                       : QStringLiteral( "cluster_model_unavailable" );
    if( page.bytes.isEmpty() || page.bytes.size() > wanted )
      return QStringLiteral( "cluster_model_unavailable" );
    collected.append( page.bytes );
    offset += page.bytes.size();
  }
  if( collected.size() != qsizetype( identity.byteSize ) )
    return QStringLiteral( "cluster_model_unavailable" );
  const QString sha = QString::fromLatin1( QCryptographicHash::hash( collected, QCryptographicHash::Sha256 ).toHex() );
  if( sha != identity.sha256 )
    return QStringLiteral( "cluster_model_mismatch" );
  *bytes = std::move( collected );
  return {};
}

QString materializeWellClusterPlan( const QString &modelDirectory, const QString &projectDir,
                                    const QVector<document::SourceRecord> &sources,
                                    const ModelArtifactIdentity &modelIdentity, WellClusterPlan *plan,
                                    const BudgetCallbacks &budget, const std::function<bool()> &cancelled )
{
  const auto fail = []( const QString &code ) { return code; };
  if( !plan )
    return fail( QStringLiteral( "cluster_invalid_plan" ) );
  if( cancelled && cancelled() )
    return fail( QStringLiteral( "cancelled" ) );
  const int d = plan->features.size();
  const bool apply = plan->mode == QLatin1String( kModeApply );
  if( sources.size() != d )
    return fail( QStringLiteral( "cluster_invalid_plan" ) );

  data::DataService service;
  std::string detail;
  if( !service.openProjectReadOnly( modelDirectory.toUtf8().toStdString(), detail ) )
    return fail( QStringLiteral( "model_unavailable" ) );
  if( !headMatches( service, plan->well ) )
    return fail( QStringLiteral( "model_revision_changed" ) );

  const ResourceEstimate prepEst = estimatePrepareResources( plan->features.first().window.sampleCount, d, apply );
  if( !prepEst.ok )
    return fail( prepEst.code );
  BudgetGuard guard( budget );
  if( !guard.reserve( prepEst.prepareReserveBytes, kMaxComputeMemoryBytes ) )
    return fail( QStringLiteral( "budget_exceeded" ) );

  // APPLY：先认证读取并复制原 FIT MODEL 字节进本操作自己的快照（不依赖原 FIT provider 在线），
  // 再严格解码核对特征合同（slot/曲线名/单位/processed），不读取曲线之前即拒绝不兼容引用。
  FrozenClusterSnapshot snap;
  int appliedK = 0;
  if( apply )
  {
    const QString modelErr = readAuthenticatedModel( modelIdentity, &snap.modelBytes, cancelled );
    if( !modelErr.isEmpty() )
      return fail( modelErr );
    if( snap.modelBytes.size() != qsizetype( plan->sourceModel.byteSize ) )
      return fail( QStringLiteral( "cluster_model_mismatch" ) );
    const QString sha = QString::fromLatin1( QCryptographicHash::hash( snap.modelBytes, QCryptographicHash::Sha256 ).toHex() );
    if( sha != plan->sourceModel.sha256 )
      return fail( QStringLiteral( "cluster_model_mismatch" ) );
    ClusterModel model;
    QString code;
    if( !decodeClusterModel( snap.modelBytes, &model, &code ) )
      return fail( code.isEmpty() ? QStringLiteral( "cluster_model_invalid" ) : code );
    const QString contractErr = checkFeatureContract( model, *plan );
    if( !contractErr.isEmpty() )
      return fail( contractErr );
    appliedK = model.k;
  }

  ReadMetrics metrics;
  std::vector<DecodedWindow> windows( static_cast<size_t>( d ) );
  for( int f = 0; f < d; ++f )
  {
    const QString err = readOneCurve( service, plan->features[f], plan->well, modelDirectory, sources[f], plan->processed,
                                      &metrics, cancelled, &windows[size_t( f )] );
    if( !err.isEmpty() )
      return fail( err );
    if( cancelled && cancelled() )
      return fail( QStringLiteral( "cancelled" ) );
  }

  // 跨特征：MD 起算面一致，换算到 m 后轴逐点相同；不取最近值、不重采样。
  const DecodedWindow &first = windows.front();
  if( first.mdReference != plan->mdReference )
    return fail( QStringLiteral( "cluster_depth_reference_mismatch" ) );
  const size_t n = first.mdM.size();
  for( int f = 1; f < d; ++f )
  {
    if( windows[size_t( f )].mdReference != first.mdReference )
      return fail( QStringLiteral( "cluster_depth_reference_mismatch" ) );
    if( windows[size_t( f )].mdM.size() != n )
      return fail( QStringLiteral( "cluster_axis_mismatch" ) );
    for( size_t i = 0; i < n; ++i )
    {
      if( ( i & 4095U ) == 0U && cancelled && cancelled() )
        return fail( QStringLiteral( "cancelled" ) );
      if( !sameAxisPoint( windows[size_t( f )].mdM[i], first.mdM[i] ) )
        return fail( QStringLiteral( "cluster_axis_mismatch" ) );
    }
  }

  QString resolvedScope;
  const QString boreErr = verifyWellboreScope( service, *plan, &resolvedScope );
  if( !boreErr.isEmpty() )
    return fail( boreErr );
  if( !headMatches( service, plan->well ) )
    return fail( QStringLiteral( "model_revision_changed" ) );

  snap.mdM = first.mdM;
  snap.values.resize( size_t( d ) );
  snap.quality.resize( size_t( d ) );
  for( int f = 0; f < d; ++f )
  {
    snap.values[size_t( f )] = std::move( windows[size_t( f )].values );
    snap.quality[size_t( f )] = std::move( windows[size_t( f )].quality );
  }
  snap.valid.assign( n, 0 );
  int validRows = 0;
  QCryptographicHash matrixHash( QCryptographicHash::Sha256 );
  QCryptographicHash maskHash( QCryptographicHash::Sha256 );
  for( size_t i = 0; i < n; ++i )
  {
    if( ( i & 4095U ) == 0U && cancelled && cancelled() )
      return fail( QStringLiteral( "cancelled" ) );
    const bool valid = rowIsValid( snap, int( i ) );
    snap.valid[i] = valid ? 1 : 0;
    maskHash.addData( QByteArray( 1, char( snap.valid[i] ) ) );
    if( !valid )
      continue;
    ++validRows;
    for( int f = 0; f < d; ++f )
    {
      QByteArray cell;
      detail::appendF64( &cell, snap.values[size_t( f )][i] );
      matrixHash.addData( cell );
    }
  }
  if( validRows < 1 )
    return fail( QStringLiteral( "cluster_no_valid_rows" ) );

  // 间距统计（只读记录，不设地质间隙阈值；缺测行不合并、不跨缺口插值）。
  double minStep = std::numeric_limits<double>::infinity(), maxStep = 0.0;
  for( size_t i = 1; i < n; ++i )
  {
    const double step = snap.mdM[i] - snap.mdM[i - 1];
    minStep = std::min( minStep, step );
    maxStep = std::max( maxStep, step );
  }
  plan->wellboreScope = resolvedScope;
  plan->rows = int( n );
  plan->validRows = validRows;
  plan->firstMdM = n ? snap.mdM.front() : 0.0;
  plan->lastMdM = n ? snap.mdM.back() : 0.0;
  plan->minStepM = n > 1 ? minStep : 0.0;
  plan->maxStepM = n > 1 ? maxStep : 0.0;
  plan->sampleMatrixSha256 = QString::fromLatin1( matrixHash.result().toHex() );
  plan->maskSha256 = QString::fromLatin1( maskHash.result().toHex() );
  for( int f = 0; f < d; ++f )
  {
    plan->features[f].missingCount = windows[size_t( f )].missingCount;
    plan->features[f].nonFiniteCount = windows[size_t( f )].nonFiniteCount;
    plan->features[f].nullCount = windows[size_t( f )].nullCount;
    plan->features[f].outOfRangeCount = windows[size_t( f )].outOfRangeCount;
    plan->features[f].editedCount = windows[size_t( f )].editedCount;
  }
  plan->readMetrics = metrics.toVariantMap();

  // 工作量/内存预检（FIT 按请求参数；APPLY 已在上方按认证模型解码得到实际 k），超预算在写快照前拒绝。
  const ResourceEstimate computeEst =
      apply ? estimateComputeResources( plan->rows, validRows, d, appliedK, 0, false, true )
            : estimateComputeResources( plan->rows, validRows, d, plan->fit.kRequested, plan->fit.maxIterations,
                                        plan->fit.isGmm(), false );
  if( !computeEst.ok )
    return fail( computeEst.code );
  if( budget.limit && budget.limit() < computeEst.computeMemoryBytes )
    return fail( QStringLiteral( "budget_exceeded" ) );
  plan->estimate = computeEst.toVariantMap();

  const QByteArray bytes = encodeSnapshot( *plan, snap );
  if( bytes.isEmpty() || bytes.size() > kMaxSnapshotBytes )
    return fail( QStringLiteral( "budget_exceeded" ) );

  const QString sha = QString::fromLatin1( QCryptographicHash::hash( bytes, QCryptographicHash::Sha256 ).toHex() );
  const QString relPath = wellClusterSnapshotRelativePath( sha );
  const QString absPath = managedpath::resolveManagedPath( projectDir, relPath );
  if( absPath.isEmpty() )
    return fail( QStringLiteral( "cluster_snapshot_path_invalid" ) );
  const QFileInfo fi( absPath );
  if( !fi.dir().exists() && !QDir().mkpath( fi.dir().absolutePath() ) )
    return fail( QStringLiteral( "cluster_snapshot_write_failed" ) );
  if( fi.exists() )
  {
    if( !regularFile( fi ) || fi.size() != bytes.size() )
      return fail( QStringLiteral( "cluster_snapshot_corrupt" ) );
    QFile existing( absPath );
    if( !existing.open( QIODevice::ReadOnly ) )
      return fail( QStringLiteral( "cluster_snapshot_corrupt" ) );
    const QByteArray existingBytes = existing.read( kMaxSnapshotBytes + 1 );
    if( QString::fromLatin1( QCryptographicHash::hash( existingBytes, QCryptographicHash::Sha256 ).toHex() ) != sha )
      return fail( QStringLiteral( "cluster_snapshot_corrupt" ) );
  }
  else
  {
    QSaveFile saver( absPath );
    if( !saver.open( QIODevice::WriteOnly ) || saver.write( bytes ) != bytes.size() || !saver.commit() )
      return fail( QStringLiteral( "cluster_snapshot_write_failed" ) );
  }

  plan->materialized = true;
  plan->snapshotPath = relPath;
  plan->snapshotSha256 = sha;
  plan->snapshotBytes = bytes.size();
  return {};
}

QString verifyWellClusterSnapshot( const QString &projectDir, const WellClusterPlan &plan )
{
  return readWellClusterSnapshot( projectDir, plan, nullptr );
}

QString readWellClusterSnapshot( const QString &projectDir, const WellClusterPlan &plan, FrozenClusterSnapshot *out )
{
  if( !plan.materialized )
    return QStringLiteral( "cluster_invalid_plan" );
  const QString path = locateSnapshotFile( projectDir, plan );
  if( path.isEmpty() )
    return QStringLiteral( "cluster_snapshot_missing" );
  const QFileInfo info( path );
  if( info.size() != plan.snapshotBytes || info.size() < 1 || info.size() > kMaxSnapshotBytes )
    return QStringLiteral( "cluster_snapshot_corrupt" );
  QFile file( path );
  if( !file.open( QIODevice::ReadOnly ) )
    return QStringLiteral( "cluster_snapshot_missing" );
  const QByteArray bytes = file.read( kMaxSnapshotBytes + 1 );
  if( bytes.size() != plan.snapshotBytes )
    return QStringLiteral( "cluster_snapshot_corrupt" );
  const QString actualSha = QString::fromLatin1( QCryptographicHash::hash( bytes, QCryptographicHash::Sha256 ).toHex() );
  if( actualSha != plan.snapshotSha256 )
    return QStringLiteral( "cluster_snapshot_corrupt" );
  return decodeSnapshot( bytes, plan, out );
}

} // namespace paleo::well_cluster

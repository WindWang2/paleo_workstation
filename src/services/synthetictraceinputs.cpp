// 层：数据
// services/synthetictraceinputs.cpp — 见 synthetictraceinputs.h。
#include "synthetictraceinputs.h"
#include "algorithms/synthetictrace.h"
#include "domain/wellnumeric.h"
#include "metadata/managedpath.h"
#include "synthetictrace_internal.h"

#include <paleo_data/object_descriptor.h>
#include <paleo_data/service.h>

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QSaveFile>
#include <QStringDecoder>
#include <QtEndian>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#include <optional>
#include <vector>

namespace paleo::synthetic_atom
{
namespace
{

constexpr quint32 kSnapshotMagic = 0x4C315354U; // "L1ST"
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

struct DecodedCurveWindow
{
  QString unit;
  QString depthUnit;
  QString mdReference;
  std::vector<double> mdM;
  std::vector<float> values;
  std::vector<quint8> quality;
  qint64 editedCount = 0;
  qint64 outOfRangeCount = 0;
  double maxQuantDelta = 0.0;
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
  return QString::fromStdString( head.storeId ) == well.modelStoreIdentity &&
         gen == well.modelGeneration && head.sequence == well.queryHead;
}

QString checkSourceEntry( const data::DataService &service, const document::SourceRef &ref,
                          const QString &modelDirectory, const document::SourceRecord &record,
                          ReadMetrics *metrics, qint64 maxTotalBytes )
{
  if( record.ref != ref || !record.fingerprint.valid() || record.fingerprint.stored() != ref.fileRevisionId ||
      QDir::cleanPath( record.modelDirectory ) != QDir::cleanPath( modelDirectory ) )
    return QStringLiteral( "source_revision_changed" );
  const qint64 remaining = maxTotalBytes - metrics->totalBytes();
  if( remaining < 1 )
    return QStringLiteral( "synthetic_read_budget" );
  data::SourceIndexEntry entry;
  data::SourceIndexReadOptions opts;
  opts.maxFieldBytes = qMin<qint64>( 8192, remaining );
  opts.maxTextBytes = qMin<qint64>( 8192, remaining );
  data::SourceIndexReadStats stats;
  std::string detail;
  if( !service.readSourceIndexEntry( ref.sourceId, entry, detail, opts, &stats ) )
  {
    if( detail.rfind( "SourceIndexValueBudgetExceeded", 0 ) == 0 )
      return QStringLiteral( "synthetic_read_budget" );
    return QStringLiteral( "source_revision_changed" );
  }
  if( stats.textBytesRead < 0 || stats.textBytesRead > remaining )
    return QStringLiteral( "synthetic_read_budget" );
  metrics->sourceTextBytes += stats.textBytesRead;
  if( metrics->totalBytes() > maxTotalBytes )
    return QStringLiteral( "synthetic_read_budget" );
  if( entry.id != ref.sourceId || !entry.active ||
      QString::fromStdString( entry.sha256 ) != ref.fileRevisionId )
    return QStringLiteral( "source_revision_changed" );
  return {};
}

QString readOneCurve( const data::DataService &service, const CurveWindowSelection &sel,
                      const document::WellRef &well, const QString &modelDirectory,
                      const document::SourceRecord &record, bool processed, bool isAc,
                      ReadMetrics *metrics, const std::function<bool()> &cancelled,
                      DecodedCurveWindow *out )
{
  const auto fail = []( const QString &code ) { return code; };
  if( cancelled && cancelled() )
    return fail( QStringLiteral( "cancelled" ) );

  const QString srcErr = checkSourceEntry( service, sel.ref.source, modelDirectory, record, metrics, kMaxCurveReadBytes );
  if( !srcErr.isEmpty() )
    return srcErr;

  const qint64 metaRem = kMaxCurveReadBytes - metrics->totalBytes();
  if( metaRem < 8192 )
    return fail( QStringLiteral( "synthetic_read_budget" ) );
  std::vector<data::DataEntry> entries;
  bool more = false;
  data::MetadataReadOptions listOpts;
  listOpts.maxFieldBytes = 4096;
  listOpts.maxTextBytes = qMin<qint64>( 8192, metaRem );
  data::MetadataReadStats listStats;
  std::string detail;
  if( !service.listDataPage( "curves", sel.ref.wellId, sel.ref.curveId - 1, 1, entries, more, detail,
                             listOpts, &listStats ) )
  {
    if( detail.rfind( "DataPageValueBudgetExceeded", 0 ) == 0 )
      return fail( QStringLiteral( "synthetic_read_budget" ) );
    return fail( QStringLiteral( "synthetic_metadata_unavailable" ) );
  }
  if( listStats.textBytesRead < 0 || listStats.textBytesRead > listOpts.maxTextBytes )
    return fail( QStringLiteral( "synthetic_read_budget" ) );
  metrics->metadataTextBytes += listStats.textBytesRead;
  if( metrics->totalBytes() > kMaxCurveReadBytes )
    return fail( QStringLiteral( "synthetic_read_budget" ) );
  if( entries.size() != 1 )
    return fail( QStringLiteral( "synthetic_curve_mismatch" ) );
  const data::DataEntry &entry = entries.front();
  if( entry.id != sel.ref.curveId || entry.wellId != well.modelWellId || entry.parentId != sel.ref.logSetId ||
      entry.sourceId != sel.ref.source.sourceId || ( entry.count >= 0 && entry.count != sel.ref.totalSamples ) )
    return fail( QStringLiteral( "synthetic_curve_mismatch" ) );

  const qint64 readRem = kMaxCurveReadBytes - metrics->totalBytes();
  if( readRem < 1 )
    return fail( QStringLiteral( "synthetic_read_budget" ) );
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
    return fail( QStringLiteral( "synthetic_read_budget" ) );
  metrics->payloadBytes += stats.payloadBytesRead;
  metrics->legacyBytes += stats.legacyBytesMaterialized;
  metrics->metadataTextBytes += stats.metadataBytesRead;
  metrics->axisBlocks += stats.axisBlocksRead;
  metrics->valueBlocks += stats.valueBlocksRead;
  ++metrics->windows;
  if( metrics->legacyBytes != 0 || metrics->totalBytes() > kMaxCurveReadBytes )
    return fail( QStringLiteral( "synthetic_read_budget" ) );
  if( !ok )
  {
    if( cancelled && cancelled() )
      return fail( QStringLiteral( "cancelled" ) );
    if( detail.rfind( "CurveWindowMigrationRequired:", 0 ) == 0 )
      return fail( QStringLiteral( "synthetic_chunk_storage_required" ) );
    if( detail.rfind( "CurveWindowBudgetExceeded:", 0 ) == 0 )
      return fail( QStringLiteral( "synthetic_read_budget" ) );
    return fail( QStringLiteral( "synthetic_read_failed" ) );
  }

  for( const auto origin : { window.depthOrigins.depthType, window.depthOrigins.depthUnit,
                             window.depthOrigins.mdReference } )
  {
    if( origin == data::CurveDepthOrigin::Unknown )
      return fail( QStringLiteral( "synthetic_semantics_required" ) );
    if( origin != data::CurveDepthOrigin::Declared )
      return fail( QStringLiteral( "synthetic_semantics_inferred" ) );
  }
  const size_t n = size_t( sel.sampleCount );
  const data::CurveSlice &curve = window.curve;
  if( window.firstSample != sel.firstSample || window.totalSamples != sel.ref.totalSamples ||
      curve.curveId != sel.ref.curveId )
    return fail( QStringLiteral( "synthetic_curve_changed" ) );
  if( curve.depths.size() != n || curve.values.size() != n || curve.quality.size() != n ||
      ( !curve.rawValues.empty() && curve.rawValues.size() != n ) || !window.tvdValues.empty() ||
      !window.tvdssValues.empty() )
    return fail( QStringLiteral( "synthetic_window_out_of_range" ) );

  bool encoding = true;
  const QString unit = utf8( curve.unit, &encoding );
  const QString depthType = utf8( window.depthInfo.depthType, &encoding );
  const QString depthUnit = utf8( window.depthInfo.depthUnit, &encoding );
  const QString mdRef = utf8( window.depthInfo.mdReference, &encoding );
  if( !encoding || unit != sel.ref.unit || depthType != sel.ref.depthType ||
      depthUnit != sel.ref.depthUnit || mdRef != sel.ref.depthReference )
    return fail( QStringLiteral( "synthetic_semantics_changed" ) );

  const UnitScale mdScale = resolveMdUnit( depthUnit );
  const UnitScale valScale = isAc ? resolveAcUnit( unit ) : resolveDenUnit( unit );
  if( !mdScale.ok || !valScale.ok )
    return fail( QStringLiteral( "synthetic_unit_unsupported" ) );

  out->unit = unit;
  out->depthUnit = depthUnit;
  out->mdReference = mdRef;
  out->mdM.resize( n );
  out->values.resize( n );
  out->quality.resize( n );
  out->editedCount = 0;
  out->outOfRangeCount = 0;
  out->maxQuantDelta = 0.0;

  for( size_t i = 0; i < n; ++i )
  {
    const double rawDepth = curve.depths[i];
    if( !std::isfinite( rawDepth ) )
      return fail( QStringLiteral( "synthetic_axis_invalid" ) );
    const double depthM = rawDepth * mdScale.scale;
    if( !std::isfinite( depthM ) || ( i > 0 && !( depthM > out->mdM[i - 1] ) ) )
      return fail( QStringLiteral( "synthetic_axis_invalid" ) );

    if( curve.quality[i] & ~kSdkQualityMask )
      return fail( QStringLiteral( "synthetic_quality_unknown" ) );
    const double rawVal = curve.values[i];
    if( ( curve.quality[i] & 1U ) || !std::isfinite( rawVal ) || wellnumeric::isNullCurveValue( rawVal ) )
      return fail( QStringLiteral( "synthetic_missing_sample" ) );
    if( curve.quality[i] & 2U )
      ++out->outOfRangeCount;
    if( curve.quality[i] & 4U )
      ++out->editedCount;

    const double scaled = rawVal * valScale.scale;
    if( !std::isfinite( scaled ) )
      return fail( QStringLiteral( "synthetic_value_out_of_domain" ) );
    const float fVal = float( scaled );
    if( !std::isfinite( fVal ) )
      return fail( QStringLiteral( "synthetic_float32_overflow" ) );
    if( isAc )
    {
      if( !( double( fVal ) > 1e-6 ) )
        return fail( QStringLiteral( "synthetic_ac_out_of_domain" ) );
    }
    else
    {
      if( !( fVal > 0.0f ) )
        return fail( QStringLiteral( "synthetic_den_out_of_domain" ) );
    }
    out->maxQuantDelta = std::max( out->maxQuantDelta, std::abs( double( fVal ) - scaled ) );
    out->mdM[i] = depthM;
    out->values[i] = fVal;
    out->quality[i] = quint8( curve.quality[i] );
  }
  return {};
}

QString verifyWellboreScope( const data::DataService &service, const SyntheticTracePlan &plan,
                             QString *resolvedScopeOut )
{
  std::optional<data::WellboreRef> acBore, denBore, tdBore;
  std::string detail;
  if( !service.findWellbore( data::SourceWellboreKey{ plan.ac.ref.source.sourceId, "file" }, acBore, detail ) ||
      !service.findWellbore( data::SourceWellboreKey{ plan.den.ref.source.sourceId, "file" }, denBore, detail ) ||
      !service.findWellbore( data::SourceWellboreKey{ plan.tdRef.objectRef.source.sourceId, "file" }, tdBore, detail ) )
    return QStringLiteral( "wellbore_query_unavailable" );

  const QString reqKey = plan.ac.ref.wellboreKey;
  if( !reqKey.isEmpty() )
  {
    const auto matches = [&]( const std::optional<data::WellboreRef> &b ) {
      return b && b->wellId == plan.well.modelWellId && QString::fromStdString( b->key ) == reqKey;
    };
    if( !matches( acBore ) || !matches( denBore ) || !matches( tdBore ) )
      return QStringLiteral( "synthetic_wellbore_unconfirmed" );
    *resolvedScopeOut = QStringLiteral( "wellbore" );
    return {};
  }

  // 井级输入：检查是否存在已确认的多井支冲突或歧义
  QStringList confirmedKeys;
  for( const auto &b : { acBore, denBore, tdBore } )
  {
    if( b )
    {
      if( b->wellId != plan.well.modelWellId )
        return QStringLiteral( "synthetic_wellbore_conflict" );
      const QString k = QString::fromStdString( b->key );
      if( !confirmedKeys.contains( k ) )
        confirmedKeys.append( k );
    }
  }
  if( confirmedKeys.size() > 1 )
    return QStringLiteral( "synthetic_wellbore_conflict" );

  data::WellborePage borePage;
  if( !service.listWellbores( plan.well.modelWellId, "", 8, borePage, detail ) )
    return QStringLiteral( "wellbore_query_unavailable" );
  if( borePage.items.size() > 1 && !confirmedKeys.isEmpty() )
    return QStringLiteral( "synthetic_wellbore_ambiguous" );

  *resolvedScopeOut = QStringLiteral( "well" );
  return {};
}

void appendU32( QByteArray *bytes, quint32 value )
{
  const quint32 le = qToLittleEndian( value );
  bytes->append( reinterpret_cast<const char *>( &le ), 4 );
}

void appendF64( QByteArray *bytes, double value )
{
  quint64 bits = 0;
  std::memcpy( &bits, &value, sizeof( bits ) );
  const quint64 le = qToLittleEndian( bits );
  bytes->append( reinterpret_cast<const char *>( &le ), 8 );
}

void appendF32( QByteArray *bytes, float value )
{
  quint32 bits = 0;
  std::memcpy( &bits, &value, sizeof( bits ) );
  const quint32 le = qToLittleEndian( bits );
  bytes->append( reinterpret_cast<const char *>( &le ), 4 );
}

bool readU32( QByteArrayView bytes, qsizetype *pos, quint32 *out )
{
  if( *pos + 4 > bytes.size() )
    return false;
  quint32 le = 0;
  std::memcpy( &le, bytes.data() + *pos, 4 );
  *pos += 4;
  *out = qFromLittleEndian( le );
  return true;
}

bool readF64( QByteArrayView bytes, qsizetype *pos, double *out )
{
  if( *pos + 8 > bytes.size() )
    return false;
  quint64 le = 0;
  std::memcpy( &le, bytes.data() + *pos, 8 );
  *pos += 8;
  const quint64 bits = qFromLittleEndian( le );
  std::memcpy( out, &bits, sizeof( *out ) );
  return std::isfinite( *out );
}

bool readF32( QByteArrayView bytes, qsizetype *pos, float *out )
{
  if( *pos + 4 > bytes.size() )
    return false;
  quint32 le = 0;
  std::memcpy( &le, bytes.data() + *pos, 4 );
  *pos += 4;
  const quint32 bits = qFromLittleEndian( le );
  std::memcpy( out, &bits, sizeof( *out ) );
  return std::isfinite( *out );
}

QByteArray encodeSnapshot( const SyntheticTracePlan &plan, const FrozenSyntheticSnapshot &snap )
{
  const QJsonObject header{
      { QStringLiteral( "schema" ), QString::fromLatin1( kSnapshotSchema ) },
      { QStringLiteral( "plan_digest" ), syntheticPlanDigest( plan ) },
      { QStringLiteral( "curve_samples" ), int( snap.mdM.size() ) },
      { QStringLiteral( "td_points" ), int( snap.tdMdM.size() ) } };
  const QByteArray headerBytes = QJsonDocument( header ).toJson( QJsonDocument::Compact );

  QByteArray bytes;
  const qsizetype expectedSize =
      12 + headerBytes.size() + qsizetype( snap.mdM.size() ) * 18 + qsizetype( snap.tdMdM.size() ) * 16;
  bytes.reserve( expectedSize );
  appendU32( &bytes, kSnapshotMagic );
  appendU32( &bytes, kSnapshotFormatVersion );
  appendU32( &bytes, quint32( headerBytes.size() ) );
  bytes.append( headerBytes );
  for( double d : snap.mdM )
    appendF64( &bytes, d );
  for( float v : snap.acUsPerM )
    appendF32( &bytes, v );
  for( float v : snap.denGPerCc )
    appendF32( &bytes, v );
  for( quint8 q : snap.acQuality )
    bytes.append( char( q ) );
  for( quint8 q : snap.denQuality )
    bytes.append( char( q ) );
  for( double d : snap.tdMdM )
    appendF64( &bytes, d );
  for( double t : snap.tdTwtMs )
    appendF64( &bytes, t );
  return bytes;
}

QString decodeSnapshot( QByteArrayView bytes, const SyntheticTracePlan &plan, FrozenSyntheticSnapshot *out )
{
  qsizetype pos = 0;
  quint32 magic = 0, version = 0, headerLen = 0;
  if( !readU32( bytes, &pos, &magic ) || !readU32( bytes, &pos, &version ) || !readU32( bytes, &pos, &headerLen ) ||
      magic != kSnapshotMagic || version != kSnapshotFormatVersion || headerLen < 2 || headerLen > kMaxHeaderBytes ||
      pos + qsizetype( headerLen ) > bytes.size() )
    return QStringLiteral( "synthetic_snapshot_corrupt" );

  const QJsonDocument doc = QJsonDocument::fromJson( QByteArray( bytes.data() + pos, qsizetype( headerLen ) ) );
  pos += qsizetype( headerLen );
  if( !doc.isObject() )
    return QStringLiteral( "synthetic_snapshot_corrupt" );
  const QJsonObject header = doc.object();
  if( header.value( QStringLiteral( "schema" ) ).toString() != QLatin1String( kSnapshotSchema ) ||
      header.value( QStringLiteral( "plan_digest" ) ).toString() != syntheticPlanDigest( plan ) ||
      header.value( QStringLiteral( "curve_samples" ) ).toInt( -1 ) != plan.curveSamples ||
      header.value( QStringLiteral( "td_points" ) ).toInt( -1 ) != plan.tdPoints )
    return QStringLiteral( "synthetic_snapshot_mismatch" );

  const qsizetype n = plan.curveSamples;
  const qsizetype m = plan.tdPoints;
  const qsizetype expectedTail = n * 18 + m * 16;
  if( pos + expectedTail != bytes.size() )
    return QStringLiteral( "synthetic_snapshot_corrupt" );

  FrozenSyntheticSnapshot snap;
  snap.mdM.resize( size_t( n ) );
  snap.acUsPerM.resize( size_t( n ) );
  snap.denGPerCc.resize( size_t( n ) );
  snap.acQuality.resize( size_t( n ) );
  snap.denQuality.resize( size_t( n ) );
  snap.tdMdM.resize( size_t( m ) );
  snap.tdTwtMs.resize( size_t( m ) );

  for( qsizetype i = 0; i < n; ++i )
  {
    if( !readF64( bytes, &pos, &snap.mdM[size_t( i )] ) || ( i > 0 && !( snap.mdM[size_t( i )] > snap.mdM[size_t( i - 1 )] ) ) )
      return QStringLiteral( "synthetic_snapshot_corrupt" );
  }
  for( qsizetype i = 0; i < n; ++i )
  {
    if( !readF32( bytes, &pos, &snap.acUsPerM[size_t( i )] ) || !( double( snap.acUsPerM[size_t( i )] ) > 1e-6 ) )
      return QStringLiteral( "synthetic_snapshot_corrupt" );
  }
  for( qsizetype i = 0; i < n; ++i )
  {
    if( !readF32( bytes, &pos, &snap.denGPerCc[size_t( i )] ) || !( snap.denGPerCc[size_t( i )] > 0.0f ) )
      return QStringLiteral( "synthetic_snapshot_corrupt" );
  }
  for( qsizetype i = 0; i < n; ++i )
    snap.acQuality[size_t( i )] = quint8( bytes[pos++] );
  for( qsizetype i = 0; i < n; ++i )
    snap.denQuality[size_t( i )] = quint8( bytes[pos++] );
  for( qsizetype i = 0; i < m; ++i )
  {
    if( !readF64( bytes, &pos, &snap.tdMdM[size_t( i )] ) || ( i > 0 && !( snap.tdMdM[size_t( i )] > snap.tdMdM[size_t( i - 1 )] ) ) )
      return QStringLiteral( "synthetic_snapshot_corrupt" );
  }
  for( qsizetype i = 0; i < m; ++i )
  {
    if( !readF64( bytes, &pos, &snap.tdTwtMs[size_t( i )] ) || ( i > 0 && !( snap.tdTwtMs[size_t( i )] > snap.tdTwtMs[size_t( i - 1 )] ) ) )
      return QStringLiteral( "synthetic_snapshot_corrupt" );
  }
  if( snap.tdMdM.front() > snap.mdM.front() || snap.tdMdM.back() < snap.mdM.back() )
    return QStringLiteral( "synthetic_snapshot_corrupt" );

  if( out )
    *out = std::move( snap );
  return {};
}

QString locateSnapshotFile( const QString &projectDir, const SyntheticTracePlan &plan )
{
  const QString sha = plan.snapshotSha256;
  if( !detail::isHex64( sha ) || plan.snapshotPath != syntheticSnapshotRelativePath( sha ) )
    return {};
  const QString path = managedpath::resolveManagedPath( projectDir, plan.snapshotPath );
  if( path.isEmpty() || !regularFile( QFileInfo( path ) ) )
    return {};
  return path;
}

} // namespace

TdDiscoveryWorkerResult verifyTdDiscoveryCandidates( const TdDiscoveryWorkerRequest &request,
                                                     const std::function<bool()> &cancelled )
{
  TdDiscoveryWorkerResult out;
  const auto fail = [&out]( const QString &code ) {
    out.ok = false;
    out.code = code;
    return out;
  };
  if( cancelled && cancelled() )
    return fail( QStringLiteral( "cancelled" ) );

  data::DataService service;
  std::string detail;
  if( !service.openProjectReadOnly( request.modelDirectory.toUtf8().toStdString(), detail ) )
    return fail( QStringLiteral( "model_query_unavailable" ) );

  QString liveGen;
  if( !headMatches( service, request.well, &liveGen ) )
    return fail( QStringLiteral( "model_revision_changed" ) );
  out.modelGeneration = liveGen;

  out.candidates.reserve( request.candidates.size() );
  for( const TdDiscoveryInput &cand : request.candidates )
  {
    if( cancelled && cancelled() )
      return fail( QStringLiteral( "cancelled" ) );

    TdDiscoveryOutput row;
    row.bindingId = cand.bindingId;
    row.use = cand.use;
    row.objectRef = cand.objectRef;
    row.sourceVersionId = cand.source.versionId;
    row.selectionCode = cand.selectionCode;

    if( cand.source.ref != cand.objectRef.source || !cand.source.fingerprint.valid() ||
        cand.source.fingerprint.stored() != cand.objectRef.source.fileRevisionId ||
        QDir::cleanPath( cand.source.modelDirectory ) != QDir::cleanPath( request.modelDirectory ) )
    {
      row.reason = QStringLiteral( "source_revision_changed" );
      out.candidates.append( row );
      continue;
    }

    data::SourceIndexEntry srcEntry;
    data::SourceIndexReadOptions srcOpts;
    srcOpts.maxFieldBytes = 8192;
    srcOpts.maxTextBytes = 8192;
    data::SourceIndexReadStats srcStats;
    if( !service.readSourceIndexEntry( cand.objectRef.source.sourceId, srcEntry, detail, srcOpts, &srcStats ) ||
        srcStats.textBytesRead < 0 || srcStats.textBytesRead > 8192 || !srcEntry.active ||
        QString::fromStdString( srcEntry.sha256 ) != cand.objectRef.source.fileRevisionId )
    {
      row.reason = QStringLiteral( "source_revision_changed" );
      out.candidates.append( row );
      continue;
    }

    data::DataObjectDescriptor desc;
    if( !service.describeDataObject( data::DataObjectKind::TimeDepth, cand.objectRef.id, desc, detail ) )
    {
      row.reason = QStringLiteral( "object_missing" );
      out.candidates.append( row );
      continue;
    }
    if( desc.sourceId != cand.objectRef.source.sourceId || desc.wellId != request.well.modelWellId )
    {
      row.reason = QStringLiteral( "object_owner_mismatch" );
      out.candidates.append( row );
      continue;
    }
    if( !desc.revisionKnown )
    {
      row.reason = QStringLiteral( "object_revision_upgrade_required" );
      out.candidates.append( row );
      continue;
    }
    if( QString::fromStdString( desc.revision ) != cand.objectRef.revision )
    {
      row.reason = QStringLiteral( "object_revision_changed" );
      out.candidates.append( row );
      continue;
    }

    bool targetOk = true;
    if( cand.use.context.targetVolume )
    {
      data::DataObjectDescriptor volDesc;
      data::SourceIndexEntry volSrc;
      const auto &tv = *cand.use.context.targetVolume;
      if( !service.readSourceIndexEntry( tv.source.sourceId, volSrc, detail, srcOpts, &srcStats ) ||
          !volSrc.active || QString::fromStdString( volSrc.sha256 ) != tv.source.fileRevisionId ||
          !service.describeDataObject( data::DataObjectKind::SeismicVolume, tv.id, volDesc, detail ) ||
          volDesc.sourceId != tv.source.sourceId || !volDesc.revisionKnown ||
          QString::fromStdString( volDesc.revision ) != tv.revision )
      {
        targetOk = false;
      }
    }
    if( !targetOk )
    {
      row.reason = QStringLiteral( "target_volume_revision_changed" );
      out.candidates.append( row );
      continue;
    }

    std::optional<data::WellboreRef> bore;
    if( service.findWellbore( data::SourceWellboreKey{ srcEntry.id, "file" }, bore, detail ) && bore &&
        bore->wellId == request.well.modelWellId )
      row.wellboreKey = QString::fromStdString( bore->key );

    bool enc = true;
    row.objectName = utf8( desc.name, &enc );
    if( !enc )
      row.objectName.clear();
    row.executable = true;
    row.reason = QStringLiteral( "ok" );
    out.candidates.append( row );
  }

  if( !headMatches( service, request.well ) )
    return fail( QStringLiteral( "model_revision_changed" ) );

  out.ok = true;
  out.code = QStringLiteral( "ok" );
  return out;
}

QString materializeSyntheticTracePlan( const QString &modelDirectory, const QString &projectDir,
                                       const document::SourceRecord &acSource,
                                       const document::SourceRecord &denSource,
                                       const document::SourceRecord &tdSource,
                                       const document::SourceRecord &targetVolumeSource,
                                       const document::RelationResolveRequest &tdRequest,
                                       SyntheticTracePlan *plan, const BudgetCallbacks &budget,
                                       const std::function<bool()> &cancelled )
{
  const auto fail = []( const QString &code ) { return code; };
  if( !plan )
    return fail( QStringLiteral( "synthetic_invalid_plan" ) );
  if( cancelled && cancelled() )
    return fail( QStringLiteral( "cancelled" ) );

  data::DataService service;
  std::string detail;
  if( !service.openProjectReadOnly( modelDirectory.toUtf8().toStdString(), detail ) )
    return fail( QStringLiteral( "model_unavailable" ) );
  if( !headMatches( service, plan->well ) )
    return fail( QStringLiteral( "model_revision_changed" ) );

  const ResourceEstimate prepEst = estimatePrepareResources( plan->ac.sampleCount );
  if( !prepEst.ok )
    return fail( prepEst.code );

  BudgetGuard curveGuard( budget );
  if( !curveGuard.reserve( prepEst.prepareCurveReserveBytes, kMaxCurveReadBytes ) )
    return fail( QStringLiteral( "budget_exceeded" ) );

  ReadMetrics metrics;
  DecodedCurveWindow acWin, denWin;
  const QString acErr = readOneCurve( service, plan->ac, plan->well, modelDirectory, acSource,
                                      plan->processed, true, &metrics, cancelled, &acWin );
  if( !acErr.isEmpty() )
    return acErr;
  if( cancelled && cancelled() )
    return fail( QStringLiteral( "cancelled" ) );

  const QString denErr = readOneCurve( service, plan->den, plan->well, modelDirectory, denSource,
                                       plan->processed, false, &metrics, cancelled, &denWin );
  if( !denErr.isEmpty() )
    return denErr;
  if( cancelled && cancelled() )
    return fail( QStringLiteral( "cancelled" ) );

  if( acWin.mdReference != denWin.mdReference || acWin.mdReference != plan->mdReference )
    return fail( QStringLiteral( "synthetic_depth_reference_mismatch" ) );
  if( acWin.mdM.size() != denWin.mdM.size() || acWin.mdM.size() < size_t( kMinCurveSamples ) )
    return fail( QStringLiteral( "synthetic_axis_mismatch" ) );
  for( size_t i = 0; i < acWin.mdM.size(); ++i )
  {
    if( std::abs( acWin.mdM[i] - denWin.mdM[i] ) > 1e-6 )
      return fail( QStringLiteral( "synthetic_axis_mismatch" ) );
  }

  // 显式关系身份校验（source active/sha、object owner/revision、scheme/targetVolume）
  const document::RelationResolution resolved = document::resolveDocumentRelation( tdRequest );
  if( !resolved.ok )
    return fail( resolved.code.isEmpty() ? QStringLiteral( "relation_validation_failed" ) : resolved.code );
  if( tdSource.ref != plan->tdRef.objectRef.source || tdSource.versionId.isEmpty() ||
      tdSource.assetId.isEmpty() )
    return fail( QStringLiteral( "source_revision_changed" ) );

  QString resolvedScope;
  const QString boreErr = verifyWellboreScope( service, *plan, &resolvedScope );
  if( !boreErr.isEmpty() )
    return boreErr;

  if( cancelled && cancelled() )
    return fail( QStringLiteral( "cancelled" ) );

  // 保守预留 96 MiB 覆盖 SDK 64 MiB 原文 + QJsonDocument DOM + vector<TimeDepthPoint>
  data::TimeDepthTable tdTable;
  {
    BudgetGuard tdParseGuard( budget );
    if( !tdParseGuard.reserve( kTdParseConservativeReserveBytes, kTdParseConservativeReserveBytes ) )
      return fail( QStringLiteral( "budget_exceeded" ) );
    if( !service.readTimeDepthAtRevision( plan->tdRef.objectRef.id,
                                          plan->tdRef.objectRef.revision.toStdString(), tdTable, detail,
                                          cancelled, kMaxTdPoints ) )
    {
      if( cancelled && cancelled() )
        return fail( QStringLiteral( "cancelled" ) );
      const QString msg = QString::fromStdString( detail );
      if( msg.contains( QStringLiteral( "64 MiB" ) ) || msg.contains( QStringLiteral( "点数预算" ) ) )
        return fail( QStringLiteral( "synthetic_td_budget_exceeded" ) );
      return fail( QStringLiteral( "synthetic_td_unavailable" ) );
    }
  }
  if( cancelled && cancelled() )
    return fail( QStringLiteral( "cancelled" ) );

  bool tdEncoding = true;
  const QString tdDepthType = utf8( tdTable.depthInfo.depthType, &tdEncoding );
  const QString tdDepthUnit = utf8( tdTable.depthInfo.depthUnit, &tdEncoding );
  const QString tdMdRef = utf8( tdTable.depthInfo.mdReference, &tdEncoding );
  const QString tdTimeUnit = utf8( tdTable.timeUnit, &tdEncoding );
  const QString tdTimeType = utf8( tdTable.timeType, &tdEncoding );
  const QString tdTimeRef = utf8( tdTable.timeReference, &tdEncoding );
  const QString tdTimeSign = utf8( tdTable.timeSign, &tdEncoding );
  if( !tdEncoding || tdDepthType != QLatin1String( "MD" ) || tdMdRef.trimmed().isEmpty() ||
      tdTimeRef.trimmed().isEmpty() )
    return fail( QStringLiteral( "synthetic_td_semantics_required" ) );
  if( tdMdRef != plan->mdReference )
    return fail( QStringLiteral( "synthetic_depth_reference_mismatch" ) );

  const UnitScale tdDepthScale = resolveMdUnit( tdDepthUnit );
  const UnitScale tdTimeScale = resolveTdTimeUnits( tdTimeUnit, tdTimeType, tdTimeSign );
  if( !tdDepthScale.ok || !tdTimeScale.ok )
    return fail( QStringLiteral( "synthetic_td_semantics_unsupported" ) );

  if( plan->tdRef.use.context.targetVolume )
  {
    if( targetVolumeSource.ref != plan->tdRef.use.context.targetVolume->source ||
        targetVolumeSource.versionId.isEmpty() )
      return fail( QStringLiteral( "target_volume_revision_changed" ) );
    data::SeismicVolume vol;
    if( !service.readVolume( plan->tdRef.use.context.targetVolume->id, vol, detail ) )
      return fail( QStringLiteral( "target_volume_unavailable" ) );
    if( vol.sampling.timeType != "TWT" || vol.sampling.timeReference != tdTable.timeReference )
      return fail( QStringLiteral( "target_volume_time_reference_mismatch" ) );
    plan->targetVolumeVersionId = targetVolumeSource.versionId;
  }

  if( tdTable.depthTimePairs.size() < 2 || tdTable.depthTimePairs.size() > size_t( kMaxTdPoints ) )
    return fail( QStringLiteral( "synthetic_td_out_of_range" ) );

  FrozenSyntheticSnapshot snap;
  snap.mdM = std::move( acWin.mdM );
  snap.acUsPerM = std::move( acWin.values );
  snap.denGPerCc = std::move( denWin.values );
  snap.acQuality = std::move( acWin.quality );
  snap.denQuality = std::move( denWin.quality );
  snap.tdMdM.reserve( tdTable.depthTimePairs.size() );
  snap.tdTwtMs.reserve( tdTable.depthTimePairs.size() );

  for( size_t i = 0; i < tdTable.depthTimePairs.size(); ++i )
  {
    if( ( i & 4095U ) == 0U && cancelled && cancelled() )
      return fail( QStringLiteral( "cancelled" ) );
    const auto &pt = tdTable.depthTimePairs[i];
    if( !std::isfinite( pt.depthValue ) || !std::isfinite( pt.timeValue ) )
      return fail( QStringLiteral( "synthetic_td_non_finite" ) );
    const double dM = pt.depthValue * tdDepthScale.scale;
    // 注意：SDK readTimeDepth 已对 timeSign == "negated" 取负交付为正向基准时间，绝不二次取负！
    const double tMs = pt.timeValue * tdTimeScale.scale;
    if( !std::isfinite( dM ) || !std::isfinite( tMs ) )
      return fail( QStringLiteral( "synthetic_td_non_finite" ) );
    if( i > 0 && ( !( dM > snap.tdMdM.back() ) || !( tMs > snap.tdTwtMs.back() ) ) )
      return fail( QStringLiteral( "synthetic_td_non_monotonic" ) );
    snap.tdMdM.push_back( dM );
    snap.tdTwtMs.push_back( tMs );
  }
  if( snap.tdMdM.front() > snap.mdM.front() || snap.tdMdM.back() < snap.mdM.back() )
    return fail( QStringLiteral( "synthetic_td_coverage_insufficient" ) );

  if( !headMatches( service, plan->well ) )
    return fail( QStringLiteral( "model_revision_changed" ) );

  // 间距统计（只读记录，不臆造最大地质间隙阈值）
  std::vector<double> steps;
  steps.reserve( snap.mdM.size() - 1 );
  for( size_t i = 1; i < snap.mdM.size(); ++i )
    steps.push_back( snap.mdM[i] - snap.mdM[i - 1] );
  std::sort( steps.begin(), steps.end() );
  plan->minMdStepM = steps.front();
  plan->maxMdStepM = steps.back();
  plan->medianMdStepM = steps[steps.size() / 2];
  plan->irregularSpacing = ( plan->maxMdStepM - plan->minMdStepM ) > std::max( 1e-6, 0.05 * plan->medianMdStepM );

  // O(N) 算法一致预检（确定保留界面、支撑域、样点数与乘加工作量）
  paleo::algorithms::synthetic::SyntheticTraceOptions preOpts;
  preOpts.rickerHz = plan->rickerHz;
  preOpts.strictValidation = true;
  preOpts.cancelled = cancelled;
  preOpts.maxOutputSamples = kMaxOutputSamples;
  preOpts.maxWorkOps = kMaxWorkOps;
  const paleo::algorithms::synthetic::SyntheticTraceOutput pre =
      paleo::algorithms::synthetic::preflightSyntheticTrace(
          snap.mdM, snap.acUsPerM, snap.mdM, snap.denGPerCc,
          [&snap]( double d ) { return paleo::algorithms::synthetic::interpTimeDepthLinear( snap.tdMdM, snap.tdTwtMs, d ); },
          preOpts );
  if( !pre.ok )
  {
    using Err = paleo::algorithms::synthetic::SyntheticError;
    switch( pre.error )
    {
    case Err::Cancelled:
      return fail( QStringLiteral( "cancelled" ) );
    case Err::InvalidFrequency:
      return fail( QStringLiteral( "synthetic_frequency_out_of_range" ) );
    case Err::EmptyReflectivity:
      return fail( QStringLiteral( "synthetic_no_reflectivity" ) );
    case Err::OutputCountExceeded:
      return fail( QStringLiteral( "synthetic_output_budget_exceeded" ) );
    case Err::WorkBudgetExceeded:
      return fail( QStringLiteral( "work_budget_exceeded" ) );
    case Err::GridStalled:
      return fail( QStringLiteral( "synthetic_grid_stalled" ) );
    case Err::TooFewSamples:
      return fail( QStringLiteral( "synthetic_output_too_short" ) );
    default:
      return fail( QStringLiteral( "synthetic_preflight_failed" ) );
    }
  }

  const ResourceEstimate computeEst =
      estimateComputeResources( int( snap.mdM.size() ), int( snap.tdMdM.size() ),
                                int( pre.diag.retainedInterfaces ), int( pre.diag.estimatedSamples ) );
  if( !computeEst.ok )
    return fail( computeEst.code );
  if( budget.limit && budget.limit() < computeEst.computeMemoryBytes )
    return fail( QStringLiteral( "budget_exceeded" ) );

  plan->tdAssetId = tdSource.assetId;
  plan->tdVersionId = tdSource.versionId;
  plan->wellboreScope = resolvedScope;
  plan->tdDepthOriginalUnit = tdDepthUnit;
  plan->tdDepthScaleToM = tdDepthScale.scale;
  plan->tdTimeOriginalUnit = tdTimeUnit;
  plan->tdTimeType = tdTimeType;
  plan->tdTimeReference = tdTimeRef;
  plan->tdTimeSign = tdTimeSign;
  plan->tdTimeScaleToMs = tdTimeScale.scale;
  plan->curveSamples = int( snap.mdM.size() );
  plan->tdPoints = int( snap.tdMdM.size() );
  plan->retainedInterfaces = int( pre.diag.retainedInterfaces );
  plan->expectedOutputSamples = int( pre.diag.estimatedSamples );
  plan->minRetainedTwtMs = pre.diag.minRetainedTwtMs;
  plan->maxRetainedTwtMs = pre.diag.maxRetainedTwtMs;
  plan->expectedTStartMs = pre.diag.tStartMs;
  plan->expectedTEndMs = pre.diag.tEndMs;
  plan->acEditedCount = acWin.editedCount;
  plan->acOutOfRangeCount = acWin.outOfRangeCount;
  plan->denEditedCount = denWin.editedCount;
  plan->denOutOfRangeCount = denWin.outOfRangeCount;
  plan->acQuantMaxAbsUsPerM = acWin.maxQuantDelta;
  plan->denQuantMaxAbsGPerCc = denWin.maxQuantDelta;
  plan->readMetrics = metrics.toVariantMap();
  plan->estimate = computeEst.toVariantMap();

  const QByteArray bytes = encodeSnapshot( *plan, snap );
  if( bytes.isEmpty() || bytes.size() > kMaxSnapshotBytes )
    return fail( QStringLiteral( "budget_exceeded" ) );

  const QString sha = QString::fromLatin1( QCryptographicHash::hash( bytes, QCryptographicHash::Sha256 ).toHex() );
  const QString relPath = syntheticSnapshotRelativePath( sha );
  const QString absPath = managedpath::resolveManagedPath( projectDir, relPath );
  if( absPath.isEmpty() )
    return fail( QStringLiteral( "synthetic_snapshot_path_invalid" ) );

  const QFileInfo fi( absPath );
  if( !fi.dir().exists() && !QDir().mkpath( fi.dir().absolutePath() ) )
    return fail( QStringLiteral( "synthetic_snapshot_write_failed" ) );
  if( fi.exists() )
  {
    if( !regularFile( fi ) || fi.size() != bytes.size() )
      return fail( QStringLiteral( "synthetic_snapshot_corrupt" ) );
    QFile existing( absPath );
    if( !existing.open( QIODevice::ReadOnly ) )
      return fail( QStringLiteral( "synthetic_snapshot_corrupt" ) );
    const QByteArray existingBytes = existing.read( kMaxSnapshotBytes + 1 );
    if( QString::fromLatin1( QCryptographicHash::hash( existingBytes, QCryptographicHash::Sha256 ).toHex() ) != sha )
      return fail( QStringLiteral( "synthetic_snapshot_corrupt" ) );
  }
  else
  {
    QSaveFile saver( absPath );
    if( !saver.open( QIODevice::WriteOnly ) || saver.write( bytes ) != bytes.size() || !saver.commit() )
      return fail( QStringLiteral( "synthetic_snapshot_write_failed" ) );
  }

  plan->materialized = true;
  plan->snapshotPath = relPath;
  plan->snapshotSha256 = sha;
  plan->snapshotBytes = bytes.size();
  return {};
}

QString verifySyntheticSnapshot( const QString &projectDir, const SyntheticTracePlan &plan )
{
  return readSyntheticSnapshot( projectDir, plan, nullptr );
}

QString readSyntheticSnapshot( const QString &projectDir, const SyntheticTracePlan &plan,
                               FrozenSyntheticSnapshot *out )
{
  if( !plan.materialized )
    return QStringLiteral( "synthetic_invalid_plan" );
  const QString path = locateSnapshotFile( projectDir, plan );
  if( path.isEmpty() )
    return QStringLiteral( "synthetic_snapshot_missing" );
  const QFileInfo info( path );
  if( info.size() != plan.snapshotBytes || info.size() < 1 || info.size() > kMaxSnapshotBytes )
    return QStringLiteral( "synthetic_snapshot_corrupt" );
  QFile file( path );
  if( !file.open( QIODevice::ReadOnly ) )
    return QStringLiteral( "synthetic_snapshot_missing" );
  const QByteArray bytes = file.read( kMaxSnapshotBytes + 1 );
  if( bytes.size() != plan.snapshotBytes )
    return QStringLiteral( "synthetic_snapshot_corrupt" );
  const QString actualSha = QString::fromLatin1( QCryptographicHash::hash( bytes, QCryptographicHash::Sha256 ).toHex() );
  if( actualSha != plan.snapshotSha256 )
    return QStringLiteral( "synthetic_snapshot_corrupt" );
  return decodeSnapshot( bytes, plan, out );
}

} // namespace paleo::synthetic_atom

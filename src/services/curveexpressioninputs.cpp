// 层：数据
// services/curveexpressioninputs.cpp — 见 curveexpressioninputs.h。
#include "curveexpressioninputs.h"
#include "domain/wellnumeric.h"

#include <paleo_data/service.h>

#include <QHash>
#include <QStringDecoder>

#include <algorithm>
#include <cmath>
#include <cstring>

namespace paleo::curve_expr_atom
{
namespace
{

constexpr quint64 kCanonicalQuietNanBits = 0x7ff8000000000000ULL;
constexpr size_t kSdkQualityMask = 7;

double canonicalQuietNan()
{
  double v = 0.0;
  std::memcpy( &v, &kCanonicalQuietNanBits, sizeof( v ) );
  return v;
}

QString utf8( const std::string &value, bool *valid )
{
  QStringDecoder decoder( QStringDecoder::Utf8 );
  const QString result = decoder( QByteArrayView( value.data(), qsizetype( value.size() ) ) );
  *valid = *valid && !decoder.hasError() && !result.contains( QChar( 0 ) );
  return result;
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

struct ReadChannel
{
  qlonglong wellId = 0;
  qlonglong sourceId = 0;
  QString sourceVersionId;
  qlonglong logSetId = 0;
  qlonglong totalSamples = 0;
  QString wellboreKey;
  QString curveName;
  QString curveUnit;
  QString depthType;
  QString depthUnit;
  QString depthReference;
  double depthScale = 1.0;
  QVector<double> rawDepths;
  QVector<double> mdM;
  QVector<double> rawValues;
  QVector<quint8> quality;
};

QString verifyCachedChannelRef( const ReadChannel &ch, const paleo::petrophys_atom::InputRef &ref )
{
  if( ch.wellId != ref.wellId || ch.curveUnit != ref.unit || ch.depthType != ref.depthType ||
      ch.depthUnit != ref.depthUnit || ch.depthReference != ref.depthReference )
    return QStringLiteral( "curve_expression_semantics_changed" );
  if( ch.sourceId != ref.source.sourceId || ch.sourceVersionId != ref.sourceVersionId )
    return QStringLiteral( "curve_expression_source_changed" );
  if( ch.logSetId != ref.logSetId || ch.totalSamples != ref.totalSamples )
    return QStringLiteral( "curve_expression_curve_mismatch" );
  if( ch.wellboreKey != ref.wellboreKey )
    return QStringLiteral( "curve_expression_wellbore_mismatch" );
  return {};
}

QString readOneChannel( data::DataService &service, const CurveWindowSpec &spec, bool processed,
                        ReadMetrics &metrics, QHash<QString, QString> &sourceRevisions,
                        const std::function<bool()> &cancelled, ReadChannel *out )
{
  const auto fail = []( const QString &code ) { return code; };
  const auto &ref = spec.ref;
  if( cancelled && cancelled() )
    return fail( QStringLiteral( "cancelled" ) );

  std::string detail;
  if( kReadByteBudget - metrics.chargedBytes() < 8192 )
    return fail( QStringLiteral( "curve_expression_read_budget" ) );

  std::vector<data::DataEntry> entries;
  bool more = false;
  data::MetadataReadOptions metadataBudget;
  metadataBudget.maxFieldBytes = 4096;
  metadataBudget.maxTextBytes = qMin<qint64>( 8192, kReadByteBudget - metrics.chargedBytes() );
  data::MetadataReadStats metadataUsage;
  if( !service.listDataPage( "curves", ref.wellId, ref.curveId - 1, 1, entries, more, detail,
                             metadataBudget, &metadataUsage ) )
  {
    if( detail.rfind( "DataPageValueBudgetExceeded", 0 ) == 0 )
      return fail( QStringLiteral( "curve_expression_read_budget" ) );
    return fail( QStringLiteral( "curve_expression_metadata_unavailable" ) );
  }
  metrics.metadataRows += qint64( entries.size() );
  metrics.metadataTextBytes += metadataUsage.textBytesRead;
  if( metadataUsage.textBytesRead < 0 || metadataUsage.textBytesRead > metadataBudget.maxTextBytes ||
      metrics.chargedBytes() > kReadByteBudget )
    return fail( QStringLiteral( "curve_expression_read_budget" ) );

  const QString sourceKey = QString::number( ref.source.sourceId );
  if( sourceRevisions.contains( sourceKey ) )
  {
    if( sourceRevisions.value( sourceKey ) != ref.source.fileRevisionId )
      return fail( QStringLiteral( "curve_expression_source_changed" ) );
  }
  else
  {
    data::SourceIndexEntry registered;
    const qint64 remaining = kReadByteBudget - metrics.chargedBytes();
    if( remaining < 1 )
      return fail( QStringLiteral( "curve_expression_read_budget" ) );
    data::SourceIndexReadOptions sourceOptions;
    sourceOptions.maxFieldBytes = qMin<qint64>( 8192, remaining );
    sourceOptions.maxTextBytes = qMin<qint64>( 8192, remaining );
    data::SourceIndexReadStats usage;
    if( !service.readSourceIndexEntry( ref.source.sourceId, registered, detail, sourceOptions, &usage ) )
    {
      if( detail.rfind( "SourceIndexValueBudgetExceeded", 0 ) == 0 )
        return fail( QStringLiteral( "curve_expression_read_budget" ) );
      if( detail.rfind( "SourceIndexValueBudgetUnavailable", 0 ) == 0 )
        return fail( QStringLiteral( "curve_expression_metadata_unavailable" ) );
      return fail( QStringLiteral( "curve_expression_source_changed" ) );
    }
    if( usage.textBytesRead < 0 || usage.textBytesRead > remaining )
      return fail( QStringLiteral( "curve_expression_read_budget" ) );
    metrics.metadataTextBytes += usage.textBytesRead;
    ++metrics.sourceRows;
    if( registered.id != ref.source.sourceId || !registered.active ||
        QString::fromStdString( registered.sha256 ) != ref.source.fileRevisionId )
      return fail( QStringLiteral( "curve_expression_source_changed" ) );
    sourceRevisions.insert( sourceKey, ref.source.fileRevisionId );
  }

  if( entries.size() != 1 )
    return fail( QStringLiteral( "curve_expression_curve_mismatch" ) );
  const data::DataEntry &entry = entries.front();
  if( entry.id != ref.curveId || entry.wellId != ref.wellId || entry.parentId != ref.logSetId ||
      entry.sourceId != ref.source.sourceId || ( entry.count >= 0 && entry.count != ref.totalSamples ) )
    return fail( QStringLiteral( "curve_expression_curve_mismatch" ) );

  if( !ref.wellboreKey.isEmpty() )
  {
    std::optional<data::WellboreRef> bore;
    if( !service.findWellbore( data::SourceWellboreKey{ ref.source.sourceId, "file" }, bore, detail ) )
      return fail( QStringLiteral( "wellbore_query_unavailable" ) );
    if( !bore || bore->wellId != ref.wellId || QString::fromStdString( bore->key ) != ref.wellboreKey )
      return fail( QStringLiteral( "curve_expression_wellbore_mismatch" ) );
  }

  data::CurveReadOptions budget;
  budget.maxSamples = spec.sampleCount;
  budget.maxLegacyBytes = 0; // 首版禁止 legacy 全量 fallback
  budget.maxReadBytes = kReadByteBudget - metrics.chargedBytes();
  budget.cancelled = cancelled;
  if( budget.maxReadBytes < 1 )
    return fail( QStringLiteral( "curve_expression_read_budget" ) );
  budget.maxMetadataBytes = qMin<qint64>( 65536, budget.maxReadBytes );
  budget.maxMetadataFieldBytes = 8192;

  data::CurveWindowQuery query;
  query.curveId = ref.curveId;
  query.firstSample = spec.firstSample;
  query.sampleCount = spec.sampleCount;
  query.processed = processed;
  query.includeAuxiliaryAxes = false;

  data::CurveWindowResult window;
  data::CurveReadStats usage;
  const bool read = service.readCurveWindow( query, window, detail, budget, &usage );
  charge( metrics, usage );
  if( negativeStats( usage ) || metrics.chargedBytes() > kReadByteBudget || metrics.legacyBytes != 0 )
    return fail( QStringLiteral( "curve_expression_read_budget" ) );
  if( !read )
  {
    if( cancelled && cancelled() )
      return fail( QStringLiteral( "cancelled" ) );
    if( detail.rfind( "CurveWindowMigrationRequired:", 0 ) == 0 )
      return fail( QStringLiteral( "curve_expression_chunk_storage_required" ) );
    if( detail.rfind( "CurveWindowBudgetExceeded:", 0 ) == 0 )
      return fail( QStringLiteral( "curve_expression_read_budget" ) );
    return fail( QStringLiteral( "curve_expression_read_failed" ) );
  }

  for( const auto origin :
       { window.depthOrigins.depthType, window.depthOrigins.depthUnit, window.depthOrigins.mdReference } )
  {
    if( origin == data::CurveDepthOrigin::Unknown )
      return fail( QStringLiteral( "curve_expression_semantics_required" ) );
    if( origin != data::CurveDepthOrigin::Declared )
      return fail( QStringLiteral( "curve_expression_semantics_inferred" ) );
  }

  const data::CurveSlice &curve = window.curve;
  const size_t n = size_t( spec.sampleCount );
  if( window.firstSample != spec.firstSample || window.totalSamples != ref.totalSamples ||
      curve.curveId != ref.curveId )
    return fail( QStringLiteral( "curve_expression_curve_changed" ) );
  if( curve.depths.size() != n || curve.values.size() != n || curve.quality.size() != n ||
      ( !curve.rawValues.empty() && curve.rawValues.size() != n ) || !window.tvdValues.empty() ||
      !window.tvdssValues.empty() )
    return fail( QStringLiteral( "curve_expression_window_out_of_range" ) );

  bool encoding = true;
  const QString name = utf8( curve.name, &encoding );
  const QString unit = utf8( curve.unit, &encoding );
  const QString depthType = utf8( window.depthInfo.depthType, &encoding );
  const QString depthUnit = utf8( window.depthInfo.depthUnit, &encoding );
  const QString reference = utf8( window.depthInfo.mdReference, &encoding );
  if( !encoding )
    return fail( QStringLiteral( "curve_expression_semantics_changed" ) );
  if( unit != ref.unit || depthType != ref.depthType || depthUnit != ref.depthUnit ||
      reference != ref.depthReference )
    return fail( QStringLiteral( "curve_expression_semantics_changed" ) );
  if( !isSingleLineBoundedText( name, kMaxTextLength, false ) )
    return fail( QStringLiteral( "curve_expression_semantics_required" ) );

  const auto unitRes = paleo::petrophys_atom::resolveDepthUnit( depthUnit );
  if( unitRes.family != paleo::petrophys_atom::UnitFamily::DepthMetre &&
      unitRes.family != paleo::petrophys_atom::UnitFamily::DepthFoot )
    return fail( QStringLiteral( "curve_expression_depth_unit_unsupported" ) );

  out->wellId = ref.wellId;
  out->sourceId = ref.source.sourceId;
  out->sourceVersionId = ref.sourceVersionId;
  out->logSetId = ref.logSetId;
  out->totalSamples = ref.totalSamples;
  out->wellboreKey = ref.wellboreKey;
  out->curveName = name;
  out->curveUnit = unit;
  out->depthType = depthType;
  out->depthUnit = depthUnit;
  out->depthReference = reference;
  out->depthScale = unitRes.scale;
  out->rawDepths.resize( qsizetype( n ) );
  out->mdM.resize( qsizetype( n ) );
  out->rawValues.resize( qsizetype( n ) );
  out->quality.resize( qsizetype( n ) );

  for( size_t i = 0; i < n; ++i )
  {
    const double d = curve.depths[i];
    if( !std::isfinite( d ) || ( i > 0 && !( d > curve.depths[i - 1] ) ) )
      return fail( QStringLiteral( "curve_expression_axis_invalid" ) );
    const double mdM = d * unitRes.scale;
    if( !std::isfinite( mdM ) || ( i > 0 && !( mdM > out->mdM[qsizetype( i - 1 )] ) ) )
      return fail( QStringLiteral( "curve_expression_axis_invalid" ) );
    if( curve.quality[i] & ~kSdkQualityMask )
      return fail( QStringLiteral( "curve_expression_quality_unknown" ) );
    out->rawDepths[qsizetype( i )] = d;
    out->mdM[qsizetype( i )] = mdM;
    out->rawValues[qsizetype( i )] = curve.values[i];
    out->quality[qsizetype( i )] = quint8( curve.quality[i] );
  }
  return {};
}

bool coaxialMatch( const ReadChannel &axis, const ReadChannel &var )
{
  const qsizetype n = axis.mdM.size();
  if( var.mdM.size() != n )
    return false;
  if( paleo::petrophys_atom::normalizeUnit( var.depthReference ) !=
      paleo::petrophys_atom::normalizeUnit( axis.depthReference ) )
    return false;
  const bool sameScale = ( var.depthScale == axis.depthScale );
  for( qsizetype i = 0; i < n; ++i )
  {
    if( sameScale )
    {
      if( !( var.rawDepths[i] == axis.rawDepths[i] ) || !( var.mdM[i] == axis.mdM[i] ) )
        return false;
    }
    else
    {
      // 允许的唯一公差仅覆盖 m ↔ ft（×0.3048）浮点舍入，不做重采样或对齐容差。
      const double scale = std::max( 1.0, std::max( std::abs( axis.mdM[i] ), std::abs( var.mdM[i] ) ) );
      if( std::abs( var.mdM[i] - axis.mdM[i] ) > 1e-9 * scale )
        return false;
    }
  }
  return true;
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

QString materializeCurveExpressionPlan( const QString &modelDirectory, const QString &projectDir,
                                        CurveExpressionPlan *plan,
                                        const BudgetCallbacks &budget,
                                        const std::function<bool()> &cancelled )
{
  const auto fail = []( const QString &code ) { return code; };
  if( !plan )
    return fail( QStringLiteral( "curve_expression_invalid_plan" ) );
  const QString preErr = validateCurveExpressionPlan( *plan, false );
  if( !preErr.isEmpty() )
    return preErr;
  if( modelDirectory.isEmpty() || projectDir.isEmpty() )
    return fail( QStringLiteral( "curve_expression_model_unavailable" ) );
  if( cancelled && cancelled() )
    return fail( QStringLiteral( "cancelled" ) );

  const qint64 workingReserve =
      qint64( plan->estimate.value( QStringLiteral( "estimated_working_memory_bytes" ) ).toDouble() );
  BudgetGuard guard( budget );
  if( !guard.reserve( workingReserve > 0 ? workingReserve : 1024 * 1024, kMaxWorkingMemoryBytes ) )
    return fail( QStringLiteral( "curve_expression_work_budget_exceeded" ) );

  data::DataService service;
  std::string detail;
  if( !service.openProjectReadOnly( modelDirectory.toUtf8().toStdString(), detail ) )
    return fail( QStringLiteral( "curve_expression_model_unavailable" ) );

  const auto headMatches = [plan]( const data::ModelChangeHead &head ) {
    return QString::fromStdString( head.storeId ) == plan->well.modelStoreIdentity &&
           QString::fromStdString( head.generation ) == plan->well.modelGeneration &&
           head.sequence == plan->well.queryHead;
  };
  data::ModelChangeHead head;
  if( !service.readModelChangeHead( head, detail ) || !head.available )
    return fail( QStringLiteral( "curve_expression_model_unavailable" ) );
  if( !headMatches( head ) )
    return fail( QStringLiteral( "curve_expression_model_changed" ) );

  ReadMetrics metrics;
  QHash<QString, QString> sourceRevisions;
  QHash<QString, ReadChannel> channelCache;

  const auto channelKey = []( const CurveWindowSpec &w ) {
    return QString::number( w.ref.curveId ) + QLatin1Char( ':' ) + QString::number( w.firstSample ) +
           QLatin1Char( ':' ) + QString::number( w.sampleCount );
  };

  ReadChannel axisChannel;
  {
    const QString err = readOneChannel( service, plan->axis.window, plan->processed, metrics,
                                        sourceRevisions, cancelled, &axisChannel );
    if( !err.isEmpty() )
      return err;
    channelCache.insert( channelKey( plan->axis.window ), axisChannel );
  }

  plan->axis.curveName = axisChannel.curveName;
  plan->axis.mdFirstM = axisChannel.mdM.first();
  plan->axis.mdLastM = axisChannel.mdM.last();
  plan->axis.axisResolved = true;

  FrozenExpressionSnapshot snapshot;
  snapshot.mdM = axisChannel.mdM;
  snapshot.variables.reserve( plan->variables.size() );

  const double qnan = canonicalQuietNan();
  for( int slot = 0; slot < plan->variables.size(); ++slot )
  {
    if( cancelled && cancelled() )
      return fail( QStringLiteral( "cancelled" ) );
    FrozenVariablePlan &vp = plan->variables[slot];
    const QString key = channelKey( vp.window );
    ReadChannel ch;
    if( channelCache.contains( key ) )
    {
      ch = channelCache.value( key );
      const QString cacheErr = verifyCachedChannelRef( ch, vp.window.ref );
      if( !cacheErr.isEmpty() )
        return fail( cacheErr );
    }
    else
    {
      const QString err = readOneChannel( service, vp.window, plan->processed, metrics,
                                          sourceRevisions, cancelled, &ch );
      if( !err.isEmpty() )
        return err;
      channelCache.insert( key, ch );
    }

    if( !coaxialMatch( axisChannel, ch ) )
      return fail( QStringLiteral( "curve_expression_axis_mismatch" ) );

    vp.curveName = ch.curveName;
    vp.samples = plan->sampleCount;
    vp.finiteCount = 0;
    vp.missingCount = 0;
    vp.sourceNullCount = 0;
    vp.sourceNanCount = 0;
    vp.sourcePosInfCount = 0;
    vp.sourceNegInfCount = 0;
    vp.thresholdAnomalyCount = 0;
    vp.editedCount = 0;
    vp.finiteThresholdAnomalyCount = 0;
    vp.finiteEditedCount = 0;

    FrozenVariableData data;
    data.normalizedValues.resize( plan->sampleCount );
    data.quality = ch.quality;
    data.valueClass.resize( plan->sampleCount );

    for( int i = 0; i < plan->sampleCount; ++i )
    {
      const quint8 q = ch.quality[i];
      const double v = ch.rawValues[i];
      const bool anomaly = ( q & 2U ) != 0;
      const bool edited = ( q & 4U ) != 0;
      if( anomaly )
        ++vp.thresholdAnomalyCount;
      if( edited )
        ++vp.editedCount;

      SourceValueClass cls = SourceValueClass::Finite;
      if( ( q & 1U ) != 0 )
      {
        cls = SourceValueClass::SourceNull;
        ++vp.sourceNullCount;
      }
      else if( std::isnan( v ) )
      {
        cls = SourceValueClass::SourceNaN;
        ++vp.sourceNanCount;
      }
      else if( std::isinf( v ) )
      {
        if( v > 0.0 )
        {
          cls = SourceValueClass::SourcePosInf;
          ++vp.sourcePosInfCount;
        }
        else
        {
          cls = SourceValueClass::SourceNegInf;
          ++vp.sourceNegInfCount;
        }
      }
      else if( paleo::wellnumeric::isNullCurveValue( v ) )
      {
        cls = SourceValueClass::SourceNull;
        ++vp.sourceNullCount;
      }

      data.valueClass[i] = quint8( cls );
      if( cls == SourceValueClass::Finite )
      {
        data.normalizedValues[i] = v;
        ++vp.finiteCount;
        if( anomaly )
          ++vp.finiteThresholdAnomalyCount;
        if( edited )
          ++vp.finiteEditedCount;
      }
      else
      {
        data.normalizedValues[i] = qnan;
        ++vp.missingCount;
      }
    }
    snapshot.variables.append( std::move( data ) );
  }

  data::ModelChangeHead liveHead;
  if( !service.readModelChangeHead( liveHead, detail ) || !liveHead.available || !headMatches( liveHead ) )
    return fail( QStringLiteral( "curve_expression_model_changed" ) );

  plan->readMetrics = metrics.toVariantMap();

  QString snapSha;
  qint64 snapBytes = 0;
  const QString snapErr = writeCurveExpressionSnapshot( projectDir, *plan, snapshot, &snapSha,
                                                        &snapBytes, cancelled );
  if( !snapErr.isEmpty() )
    return snapErr;

  plan->snapshotSha256 = snapSha;
  plan->snapshotPath = curveExpressionSnapshotRelativePath( snapSha );
  plan->snapshotBytes = snapBytes;
  return validateCurveExpressionPlan( *plan, true );
}

} // namespace paleo::curve_expr_atom

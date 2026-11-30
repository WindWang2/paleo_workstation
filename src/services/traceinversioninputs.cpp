// 层：数据
// services/traceinversioninputs.cpp — 见 traceinversioninputs.h。
#include "traceinversioninputs.h"
#include "algorithms/inversion/wavelet.h"
#include "capabilityseismicinput.h"
#include "metadata/managedpath.h"
#include "traceinversion_internal.h"

#include <paleo_data/object_descriptor.h>
#include <paleo_data/service.h>

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QSaveFile>
#include <QTemporaryDir>
#include <QtEndian>

#include <cmath>
#include <cstring>
#include <limits>

namespace paleo::trace_inversion_atom
{
namespace
{

constexpr char kSnapshotMagic[8] = { 'P', 'L', 'T', 'I', '0', '0', '0', '1' };
constexpr qint64 kMaxHeaderBytes = 8192;
constexpr auto kSnapshotFile = "snapshot.bin";

QString sha256Hex( QByteArrayView bytes )
{
  return QString::fromLatin1( QCryptographicHash::hash( bytes, QCryptographicHash::Sha256 ).toHex() );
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

QString snapshotRootRelative()
{
  return QStringLiteral( ".paleo/capability-ops/trace-inversion-snapshots" );
}

void appendU32( QByteArray *out, quint32 v )
{
  const quint32 le = qToLittleEndian( v );
  out->append( reinterpret_cast<const char *>( &le ), 4 );
}

quint32 readU32( const char *p )
{
  quint32 le = 0;
  std::memcpy( &le, p, 4 );
  return qFromLittleEndian( le );
}

QByteArray encodeFloat32Le( const std::vector<float> &samples )
{
  QByteArray bytes;
  bytes.reserve( qsizetype( samples.size() * 4 ) );
  for( float v : samples )
  {
    const float clean = std::isnan( v ) ? detail::canonicalQNaN() : v;
    quint32 bits = 0;
    std::memcpy( &bits, &clean, 4 );
    appendU32( &bytes, bits );
  }
  return bytes;
}

bool decodeFloat32Le( const QByteArray &bytes, int expectedSamples, std::vector<float> *out )
{
  if( expectedSamples <= 0 || bytes.size() != qsizetype( expectedSamples ) * 4 )
    return false;
  out->resize( size_t( expectedSamples ) );
  const char *raw = bytes.constData();
  for( int i = 0; i < expectedSamples; ++i )
  {
    const quint32 bits = readU32( raw + i * 4 );
    float val = 0.0f;
    std::memcpy( &val, &bits, 4 );
    if( std::isinf( val ) )
      return false;
    ( *out )[size_t( i )] = std::isnan( val ) ? detail::canonicalQNaN() : val;
  }
  return true;
}

QString verifyVolumeCandidate( paleo::data::DataService &service, const DiscoveryWorkerRequest &request,
                               const paleo::data::SourceIndexEntry &sourceEntry, const QString &headGeneration,
                               const DiscoveryCandidateInput &cand, DiscoveryCandidateOutput *out )
{
  out->surveyEntityId = cand.linkEntityId;
  out->surveyName = cand.surveyName;
  out->volumeId = cand.areaModelVolumeId;
  out->linkRole = cand.linkRole;
  out->linkPrimary = cand.linkPrimary;
  out->supported = false;
  out->amplitudeUnit = QStringLiteral( "unknown" );

  if( cand.linkUnresolved )
    return QStringLiteral( "unresolved_link" );
  if( cand.linkEntityType != QLatin1String( "seismic_survey" ) || cand.areaModelVolumeId <= 0 )
    return QStringLiteral( "invalid_survey_mapping" );
  if( cand.surveyGeneration.isEmpty() || cand.surveyGeneration != headGeneration )
    return QStringLiteral( "model_generation_mismatch" );
  if( request.source.fingerprint.kind != document::FingerprintKind::SegyQuickV1 )
    return QStringLiteral( "source_verification_budget_exceeded" );

  std::string detail;
  paleo::data::DataObjectDescriptor desc;
  if( !service.describeDataObject( paleo::data::DataObjectKind::SeismicVolume, cand.areaModelVolumeId, desc, detail ) )
    return QStringLiteral( "seismic_volume_unavailable" );
  if( desc.sourceId != sourceEntry.id || desc.wellId != 0 )
    return QStringLiteral( "source_volume_mismatch" );
  if( !desc.revisionKnown || desc.revision.empty() )
    return QStringLiteral( "object_revision_upgrade_required" );

  paleo::data::SeismicVolume vol;
  if( !service.readVolume( cand.areaModelVolumeId, vol, detail ) )
    return QStringLiteral( "seismic_sampling_unavailable" );

  out->amplitudeUnit = vol.amplitudeUnit.empty() ? QStringLiteral( "unknown" ) : QString::fromStdString( vol.amplitudeUnit );
  if( vol.geometry.traceCount < 0 )
    return QStringLiteral( "trace_count_unknown" );
  if( vol.geometry.traceCount == 0 )
    return QStringLiteral( "empty_seismic_volume" );

  const auto &s = vol.sampling;
  if( s.sampleCount < kMinTraceSamples )
    return QStringLiteral( "seismic_sampling_unavailable" );
  if( s.sampleCount > kMaxTraceSamples )
    return QStringLiteral( "budget_exceeded" );
  if( s.timeType == "OWT" )
    return QStringLiteral( "owt_unsupported" );
  if( s.timeType != "TWT" )
    return QStringLiteral( "time_type_unknown" );
  if( s.timeUnit != "ms" && s.timeUnit != "s" )
    return QStringLiteral( "time_unit_unsupported" );
  if( !std::isfinite( s.firstTime ) || !std::isfinite( s.sampleInterval ) || !( s.sampleInterval > 0.0 ) )
    return QStringLiteral( "seismic_sampling_unavailable" );

  const double scale = s.timeUnit == "s" ? 1000.0 : 1.0;
  if( !std::isfinite( s.firstTime * scale ) || !std::isfinite( s.sampleInterval * scale ) )
    return QStringLiteral( "seismic_sampling_unavailable" );

  SeismicInputRef ref;
  ref.contractVersion = kContractVersion;
  ref.assetId = request.assetId;
  ref.versionId = request.versionId;
  ref.surveyEntityId = cand.linkEntityId;
  ref.surveyName = cand.surveyName;
  ref.modelGeneration = headGeneration;
  ref.volume.source = request.source.ref;
  ref.volume.kind = document::ObjectKind::SeismicVolume;
  ref.volume.id = desc.id;
  ref.volume.revision = QString::fromStdString( desc.revision );
  ref.sampling.sampleCount = s.sampleCount;
  ref.sampling.firstTime = s.firstTime;
  ref.sampling.sampleInterval = s.sampleInterval;
  ref.sampling.timeUnit = QString::fromStdString( s.timeUnit );
  ref.sampling.timeType = QString::fromStdString( s.timeType );
  ref.sampling.timeReference =
      s.timeReference.empty() ? QStringLiteral( "unknown" ) : QString::fromStdString( s.timeReference );
  ref.sampling.timeScaleToMs = scale;
  ref.sampling.firstTimeMs = s.firstTime * scale;
  ref.sampling.sampleIntervalMs = s.sampleInterval * scale;
  ref.traceCount = vol.geometry.traceCount;
  ref.amplitudeUnit = out->amplitudeUnit;

  out->inputRef = ref;
  out->supported = true;
  out->reason = QStringLiteral( "supported" );
  return {};
}

QByteArray encodeSnapshotBytes( const TraceInversionPlan &plan, const QByteArray &traceBytes,
                                const QByteArray &waveletBytes, const QString &traceSha, const QString &waveletSha )
{
  const QJsonObject header{
      { QStringLiteral( "schema" ), QString::fromLatin1( kSnapshotSchema ) },
      { QStringLiteral( "plan_digest" ), traceInversionPlanDigest( plan ) },
      { QStringLiteral( "sample_count" ), plan.inputRef.sampling.sampleCount },
      { QStringLiteral( "first_time_ms" ), plan.inputRef.sampling.firstTimeMs },
      { QStringLiteral( "sample_interval_ms" ), plan.inputRef.sampling.sampleIntervalMs },
      { QStringLiteral( "trace_sha256" ), traceSha },
      { QStringLiteral( "wavelet_sha256" ), waveletSha },
      { QStringLiteral( "wavelet_byte_size" ), int( waveletBytes.size() ) },
      { QStringLiteral( "missing_count" ), double( plan.missingCount ) } };
  const QByteArray headerBytes = QJsonDocument( header ).toJson( QJsonDocument::Compact );
  if( headerBytes.size() > kMaxHeaderBytes )
    return {};
  QByteArray content;
  content.reserve( 8 + 4 + headerBytes.size() + traceBytes.size() + waveletBytes.size() );
  content.append( kSnapshotMagic, 8 );
  appendU32( &content, quint32( headerBytes.size() ) );
  content.append( headerBytes );
  content.append( traceBytes );
  content.append( waveletBytes );
  return content;
}

QString decodeSnapshotBytes( const QByteArray &bytes, const TraceInversionPlan &plan, FrozenTraceSnapshot *snapshot )
{
  const auto invalid = [] { return QStringLiteral( "trace_inversion_snapshot_invalid" ); };
  if( bytes.size() < 12 || std::memcmp( bytes.constData(), kSnapshotMagic, 8 ) != 0 )
    return invalid();
  const quint32 headerLen = readU32( bytes.constData() + 8 );
  if( headerLen == 0 || qint64( headerLen ) > kMaxHeaderBytes || bytes.size() < 12 + qint64( headerLen ) )
    return invalid();
  const QJsonDocument doc = QJsonDocument::fromJson( bytes.mid( 12, int( headerLen ) ) );
  if( !doc.isObject() )
    return invalid();
  const QJsonObject h = doc.object();
  if( h.value( QStringLiteral( "schema" ) ).toString() != QLatin1String( kSnapshotSchema ) ||
      h.value( QStringLiteral( "plan_digest" ) ).toString() != traceInversionPlanDigest( plan ) ||
      h.value( QStringLiteral( "sample_count" ) ).toInt( -1 ) != plan.inputRef.sampling.sampleCount ||
      std::fabs( h.value( QStringLiteral( "first_time_ms" ) ).toDouble( 0.0 ) -
                 plan.inputRef.sampling.firstTimeMs ) > 1e-9 ||
      std::fabs( h.value( QStringLiteral( "sample_interval_ms" ) ).toDouble( -1.0 ) -
                 plan.inputRef.sampling.sampleIntervalMs ) > 1e-9 ||
      h.value( QStringLiteral( "trace_sha256" ) ).toString() != plan.traceSha256 ||
      h.value( QStringLiteral( "wavelet_sha256" ) ).toString() != plan.waveletSha256 ||
      h.value( QStringLiteral( "missing_count" ) ).toDouble( -1.0 ) != double( plan.missingCount ) )
    return invalid();

  const int n = plan.inputRef.sampling.sampleCount;
  const int wLen = h.value( QStringLiteral( "wavelet_byte_size" ) ).toInt( -1 );
  const qint64 traceLen = qint64( n ) * 4;
  if( wLen <= 0 || wLen > kMaxWaveletJsonBytes || bytes.size() != 12 + qint64( headerLen ) + traceLen + wLen )
    return invalid();

  const QByteArray traceBytes = bytes.mid( 12 + int( headerLen ), int( traceLen ) );
  const QByteArray waveletBytes = bytes.mid( 12 + int( headerLen ) + int( traceLen ), wLen );
  if( sha256Hex( traceBytes ) != plan.traceSha256 || sha256Hex( waveletBytes ) != plan.waveletSha256 )
    return invalid();

  std::vector<float> traceSamples;
  if( !decodeFloat32Le( traceBytes, n, &traceSamples ) )
    return invalid();
  qint64 missing = 0;
  for( float v : traceSamples )
    if( std::isnan( v ) )
      ++missing;
  if( missing != plan.missingCount )
    return invalid();

  paleo::inversion::Wavelet w;
  QJsonObject extra;
  QString wErr;
  if( !paleo::inversion::waveletFromJson( waveletBytes, &w, &extra, &wErr ) || w.isEmpty() ||
      w.sampleCount() != plan.waveletSampleCount ||
      std::fabs( w.sampleIntervalMs - plan.inputRef.sampling.sampleIntervalMs ) > 1e-9 ||
      std::fabs( w.t0Ms - plan.waveletT0Ms ) > 1e-9 )
    return invalid();
  for( float v : w.samples )
    if( !std::isfinite( v ) )
      return invalid();

  snapshot->traceFloat32Le = traceBytes;
  snapshot->traceSamples = std::move( traceSamples );
  snapshot->waveletJsonBytes = waveletBytes;
  snapshot->waveletSamplesFloat32Le = encodeFloat32Le( w.samples );
  snapshot->waveletSamples = std::move( w.samples );
  snapshot->waveletT0Ms = w.t0Ms;
  snapshot->waveletDtMs = w.sampleIntervalMs;
  return {};
}

QString writeSnapshotFile( const QString &projectDir, const TraceInversionPlan &plan, const QByteArray &traceBytes,
                           const QByteArray &waveletBytes, const QString &traceSha, const QString &waveletSha,
                           const std::function<bool()> &cancelled, QString *shaOut, qint64 *bytesOut )
{
  const QByteArray content = encodeSnapshotBytes( plan, traceBytes, waveletBytes, traceSha, waveletSha );
  if( content.isEmpty() || content.size() > kMaxSnapshotBytes )
    return QStringLiteral( "snapshot_budget_exceeded" );
  const QString sha = sha256Hex( content );
  const QString rel = traceInversionSnapshotRelativePath( sha );
  const QString file = managedpath::resolveManagedPath( projectDir, rel );
  if( file.isEmpty() )
    return QStringLiteral( "trace_inversion_snapshot_path_unsafe" );
  const QString dir = QFileInfo( file ).absolutePath();
  const QString root = QFileInfo( dir ).absolutePath();

  if( QFileInfo::exists( file ) )
  {
    const QByteArray existing = [&] {
      QFile f( file );
      return f.open( QIODevice::ReadOnly ) ? f.read( kMaxSnapshotBytes + 1 ) : QByteArray();
    }();
    if( existing.isEmpty() || sha256Hex( existing ) != sha )
    {
      if( !regularFile( QFileInfo( file ) ) || ( cancelled && cancelled() ) )
        return QStringLiteral( "trace_inversion_snapshot_unavailable" );
      QSaveFile out( file );
      if( !out.open( QIODevice::WriteOnly ) || out.write( content ) != content.size() || !out.commit() )
        return QStringLiteral( "trace_inversion_snapshot_write_failed" );
    }
  }
  else
  {
    if( cancelled && cancelled() )
      return QStringLiteral( "cancelled" );
    if( !QDir().mkpath( root ) || managedpath::resolveManagedPath( projectDir, snapshotRootRelative() ).isEmpty() )
      return QStringLiteral( "trace_inversion_snapshot_path_unsafe" );
    QTemporaryDir tempDir( root + QStringLiteral( "/.prepare-XXXXXX" ) );
    if( !tempDir.isValid() )
      return QStringLiteral( "trace_inversion_snapshot_write_failed" );
    {
      QSaveFile out( tempDir.path() + QLatin1Char( '/' ) + QLatin1String( kSnapshotFile ) );
      if( !out.open( QIODevice::WriteOnly ) || out.write( content ) != content.size() || !out.commit() )
        return QStringLiteral( "trace_inversion_snapshot_write_failed" );
    }
    if( cancelled && cancelled() )
      return QStringLiteral( "cancelled" );
    if( !QDir().rename( tempDir.path(), dir ) && !QFileInfo::exists( file ) )
    {
      if( managedpath::resolveManagedPath( projectDir, rel ).isEmpty() || !QDir().mkpath( dir ) )
        return QStringLiteral( "trace_inversion_snapshot_path_unsafe" );
      QSaveFile out( file );
      if( !out.open( QIODevice::WriteOnly ) || out.write( content ) != content.size() || !out.commit() )
        return QStringLiteral( "trace_inversion_snapshot_write_failed" );
    }
  }
  if( managedpath::resolveManagedPath( projectDir, rel ) != file || !regularFile( QFileInfo( file ) ) )
    return QStringLiteral( "trace_inversion_snapshot_path_unsafe" );
  *shaOut = sha;
  *bytesOut = content.size();
  return {};
}

} // namespace

DiscoveryWorkerResult verifySeismicInversionInputs( const DiscoveryWorkerRequest &request,
                                                    const std::function<bool()> &cancelled )
{
  DiscoveryWorkerResult out;
  const auto fail = [&out]( const QString &code ) {
    out.ok = false;
    out.code = code;
    return out;
  };
  if( cancelled && cancelled() )
    return fail( QStringLiteral( "cancelled" ) );
  if( request.modelDirectory.isEmpty() || !request.source.ref.valid() ||
      request.source.ref.modelStoreId != QLatin1String( "area-model" ) )
    return fail( QStringLiteral( "model_unavailable" ) );

  paleo::data::DataService service;
  std::string detail;
  if( !service.openProjectReadOnly( request.modelDirectory.toUtf8().toStdString(), detail ) )
    return fail( QStringLiteral( "model_unavailable" ) );

  paleo::data::ModelChangeHead head;
  if( !service.readModelChangeHead( head, detail ) || !head.available || head.generation.empty() )
    return fail( QStringLiteral( "model_generation_unavailable" ) );
  const QString headGen = QString::fromStdString( head.generation );
  out.modelGeneration = headGen;
  if( request.versionGeneration.isEmpty() || request.versionGeneration != headGen )
    return fail( QStringLiteral( "model_generation_mismatch" ) );

  paleo::data::SourceIndexEntry srcEntry;
  if( !service.readSourceIndexEntry( request.source.ref.sourceId, srcEntry, detail ) || !srcEntry.active ||
      QString::fromStdString( srcEntry.sha256 ) != request.source.ref.fileRevisionId )
    return fail( QStringLiteral( "source_revision_changed" ) );

  out.candidates.reserve( request.candidates.size() );
  for( const DiscoveryCandidateInput &cand : request.candidates )
  {
    if( cancelled && cancelled() )
      return fail( QStringLiteral( "cancelled" ) );
    DiscoveryCandidateOutput item;
    const QString reason = verifyVolumeCandidate( service, request, srcEntry, headGen, cand, &item );
    if( !reason.isEmpty() )
      item.reason = reason;
    out.candidates.append( item );
  }
  out.ok = true;
  out.code = QStringLiteral( "ok" );
  return out;
}

QString materializeTraceInversionPlan( const QString &modelDirectory, const QString &projectDir,
                                       const document::SourceRecord &source, TraceInversionPlan *plan,
                                       const BudgetCallbacks &budget, const std::function<bool()> &cancelled )
{
  const auto stopped = [&] { return cancelled && cancelled(); };
  if( stopped() )
    return QStringLiteral( "cancelled" );
  QString code = validateInversionPlan( *plan, false );
  if( !code.isEmpty() )
    return code;
  if( modelDirectory.isEmpty() || source.modelDirectory.isEmpty() )
    return QStringLiteral( "model_unavailable" );

  const ResourceEstimate est = estimateTraceInversionResources(
      plan->method, plan->inputRef.sampling.sampleCount, plan->inputRef.sampling.sampleIntervalMs,
      plan->waveletFreqHz, plan->waveletLengthMs, plan->maxIterations );
  if( !est.ok )
    return est.code;
  if( budget.limit && est.computeBytes > budget.limit() )
    return QStringLiteral( "budget_exceeded" );
  BudgetGuard guard( budget );
  if( !guard.reserve( est.prepareBytes, kMaxPrepareMemoryBytes ) )
    return QStringLiteral( "budget_exceeded" );

  {
    paleo::data::DataService service;
    std::string detail;
    if( !service.openProjectReadOnly( modelDirectory.toUtf8().toStdString(), detail ) )
      return QStringLiteral( "model_unavailable" );
    paleo::data::ModelChangeHead head;
    if( !service.readModelChangeHead( head, detail ) || !head.available ||
        QString::fromStdString( head.generation ) != plan->inputRef.modelGeneration )
      return QStringLiteral( "model_generation_mismatch" );
    paleo::data::SourceIndexEntry srcEntry;
    if( !service.readSourceIndexEntry( plan->inputRef.volume.source.sourceId, srcEntry, detail ) ||
        !srcEntry.active || QString::fromStdString( srcEntry.sha256 ) != plan->inputRef.volume.source.fileRevisionId )
      return QStringLiteral( "source_revision_changed" );
    paleo::data::SeismicVolume vol;
    if( !service.readVolume( plan->inputRef.volume.id, vol, detail ) )
      return QStringLiteral( "seismic_sampling_unavailable" );
    if( vol.geometry.traceCount != plan->inputRef.traceCount ||
        vol.sampling.sampleCount != plan->inputRef.sampling.sampleCount ||
        QString::fromStdString( vol.sampling.timeType ) != QLatin1String( "TWT" ) ||
        QString::fromStdString( vol.sampling.timeUnit ) != plan->inputRef.sampling.timeUnit ||
        std::fabs( vol.sampling.firstTime - plan->inputRef.sampling.firstTime ) > 1e-9 ||
        std::fabs( vol.sampling.sampleInterval - plan->inputRef.sampling.sampleInterval ) > 1e-9 )
      return QStringLiteral( "seismic_axis_changed" );
  }
  if( stopped() )
    return QStringLiteral( "cancelled" );

  const paleo::capability::SeismicTraceSelection selection{
      plan->inputRef.volume, plan->traceIndex, 0, plan->inputRef.sampling.sampleCount };
  const paleo::capability::SeismicTraceInputPlan inputPlan = paleo::capability::planSeismicTraceInput(
      source, selection, 0, true, kMaxTraceSamples, cancelled );
  if( !inputPlan.ok )
    return inputPlan.code;
  if( !inputPlan.fullTrace || inputPlan.firstReadSample != 0 ||
      inputPlan.readSampleCount != plan->inputRef.sampling.sampleCount ||
      inputPlan.nativeSampleCount != plan->inputRef.sampling.sampleCount ||
      std::fabs( inputPlan.firstReadTimeMs - plan->inputRef.sampling.firstTimeMs ) > 1e-6 ||
      std::fabs( inputPlan.sampleIntervalMs - plan->inputRef.sampling.sampleIntervalMs ) > 1e-6 )
    return QStringLiteral( "seismic_axis_changed" );

  std::vector<float> traceSamples;
  code = paleo::capability::readSeismicTraceInput( source, selection, inputPlan, traceSamples, cancelled );
  if( !code.isEmpty() )
    return code;
  if( stopped() )
    return QStringLiteral( "cancelled" );

  {
    paleo::data::DataService service;
    std::string detail;
    paleo::data::ModelChangeHead head;
    if( !service.openProjectReadOnly( modelDirectory.toUtf8().toStdString(), detail ) ||
        !service.readModelChangeHead( head, detail ) || !head.available ||
        QString::fromStdString( head.generation ) != plan->inputRef.modelGeneration )
      return QStringLiteral( "model_generation_mismatch" );
  }

  if( int( traceSamples.size() ) != plan->inputRef.sampling.sampleCount )
    return QStringLiteral( "seismic_axis_changed" );
  qint64 missing = 0;
  for( float v : traceSamples )
  {
    if( std::isinf( v ) )
      return QStringLiteral( "seismic_trace_inf_unsupported" );
    if( std::isnan( v ) )
      ++missing;
  }

  const double dtMs = plan->inputRef.sampling.sampleIntervalMs;
  paleo::inversion::Wavelet wavelet =
      paleo::inversion::makeRicker( plan->waveletFreqHz, dtMs, plan->waveletLengthMs );
  if( std::fabs( plan->waveletPhaseDeg ) > 0.0 )
    wavelet = paleo::inversion::rotateWaveletPhase( wavelet, plan->waveletPhaseDeg );
  if( wavelet.isEmpty() || wavelet.sampleCount() != est.waveletSamples ||
      !( wavelet.peakAmplitude() > 0.0 ) )
    return QStringLiteral( "wavelet_generation_failed" );
  for( float v : wavelet.samples )
    if( !std::isfinite( v ) )
      return QStringLiteral( "wavelet_generation_failed" );
  wavelet.amplitudeScale = 0.0; // 标定由 plan.amplitudeScale 显式提供，不混入子波峰值权重

  const QJsonObject waveletMeta{
      { QStringLiteral( "type" ), plan->waveletType },
      { QStringLiteral( "requested_freq_hz" ), plan->waveletFreqHz },
      { QStringLiteral( "requested_length_ms" ), plan->waveletLengthMs },
      { QStringLiteral( "phase_deg" ), plan->waveletPhaseDeg },
      { QStringLiteral( "sample_count" ), wavelet.sampleCount() },
      { QStringLiteral( "actual_length_ms" ), wavelet.lengthMs() },
      { QStringLiteral( "dominant_freq_hz" ), wavelet.dominantFreqHz() } };
  const QByteArray waveletBytes = paleo::inversion::waveletToJson( wavelet, waveletMeta );
  if( waveletBytes.isEmpty() || waveletBytes.size() > kMaxWaveletJsonBytes )
    return QStringLiteral( "wavelet_budget_exceeded" );
  paleo::inversion::Wavelet roundtrip;
  QString rtError;
  if( !paleo::inversion::waveletFromJson( waveletBytes, &roundtrip, nullptr, &rtError ) ||
      roundtrip.samples != wavelet.samples )
    return QStringLiteral( "wavelet_generation_failed" );

  const QByteArray traceBytes = encodeFloat32Le( traceSamples );
  const QString traceSha = sha256Hex( traceBytes );
  const QString waveletSha = sha256Hex( waveletBytes );

  plan->materialized = true;
  plan->waveletSampleCount = wavelet.sampleCount();
  plan->waveletT0Ms = wavelet.t0Ms;
  plan->waveletActualLengthMs = wavelet.lengthMs();
  plan->waveletDominantFreqHz = wavelet.dominantFreqHz();
  plan->waveletSha256 = waveletSha;
  plan->traceSha256 = traceSha;
  plan->missingCount = missing;
  plan->readMetrics = { { QStringLiteral( "windows" ), 1 },
                        { QStringLiteral( "samples_read" ), plan->inputRef.sampling.sampleCount },
                        { QStringLiteral( "payload_bytes" ), qlonglong( traceBytes.size() ) } };

  QString snapSha;
  qint64 snapBytes = 0;
  code = writeSnapshotFile( projectDir, *plan, traceBytes, waveletBytes, traceSha, waveletSha, cancelled,
                            &snapSha, &snapBytes );
  if( !code.isEmpty() )
    return code;
  plan->snapshotSha256 = snapSha;
  plan->snapshotPath = traceInversionSnapshotRelativePath( snapSha );
  plan->snapshotBytes = snapBytes;

  code = verifyTraceInversionSnapshot( projectDir, *plan );
  if( !code.isEmpty() )
    return code;
  return validateInversionPlan( *plan, true );
}

QString readTraceInversionSnapshot( const QString &projectDir, const TraceInversionPlan &plan,
                                    FrozenTraceSnapshot *snapshot )
{
  *snapshot = {};
  const QString planCode = validateInversionPlan( plan, true );
  if( !planCode.isEmpty() )
    return planCode;
  const QString path = managedpath::resolveManagedPath( projectDir, plan.snapshotPath );
  if( path.isEmpty() || !regularFile( QFileInfo( path ) ) )
    return QStringLiteral( "trace_inversion_snapshot_missing" );
  QFile file( path );
  const QFileInfo info( path );
  if( !file.open( QIODevice::ReadOnly ) || info.size() <= 0 || info.size() > kMaxSnapshotBytes ||
      info.size() != plan.snapshotBytes )
    return QStringLiteral( "trace_inversion_snapshot_invalid" );
  const QByteArray bytes = file.read( kMaxSnapshotBytes + 1 );
  if( bytes.size() != info.size() || sha256Hex( bytes ) != plan.snapshotSha256 )
    return QStringLiteral( "trace_inversion_snapshot_invalid" );
  return decodeSnapshotBytes( bytes, plan, snapshot );
}

QString verifyTraceInversionSnapshot( const QString &projectDir, const TraceInversionPlan &plan )
{
  FrozenTraceSnapshot snapshot;
  return readTraceInversionSnapshot( projectDir, plan, &snapshot );
}

} // namespace paleo::trace_inversion_atom

// 层：测试壳
#include "k1_trace_inversion_fixture.h"

#include "app/capabilityhostwiring.h"
#include "qgis/qgisruntime.h"
#include "workflow/capabilityrecovery.h"

#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QSignalSpy>
#include <QUuid>

#include <algorithm>

using namespace k1_fixture;
using namespace paleo::trace_inversion_atom;
using namespace paleo::trace_inversion_tools;

namespace
{

QString findFirstFile( const QString &root, const QString &fileName )
{
  QDirIterator it( root, { fileName }, QDir::Files, QDirIterator::Subdirectories );
  return it.hasNext() ? it.next() : QString();
}

QJsonObject bandlimitedParams( double ampScale = 2.0 )
{
  return { { QStringLiteral( "METHOD" ), QStringLiteral( "bandlimited" ) },
           { QStringLiteral( "WAVELET_TYPE" ), QStringLiteral( "ricker" ) },
           { QStringLiteral( "WAVELET_FREQ_HZ" ), 30.0 },
           { QStringLiteral( "WAVELET_LENGTH_MS" ), 40.0 },
           { QStringLiteral( "WAVELET_PHASE_DEG" ), 0.0 },
           { QStringLiteral( "AMPLITUDE_SCALE" ), ampScale },
           { QStringLiteral( "AMPLITUDE_SCALE_BASIS" ), QStringLiteral( "caller_supplied_scale" ) },
           { QStringLiteral( "MAX_CLAMPED_FRACTION" ), 0.05 } };
}

QJsonObject sparseParams( const QString &lambdaMode = QStringLiteral( "auto_existing" ), double lambda = 0.05 )
{
  QJsonObject obj{ { QStringLiteral( "METHOD" ), QStringLiteral( "sparse_spike" ) },
                   { QStringLiteral( "WAVELET_TYPE" ), QStringLiteral( "ricker" ) },
                   { QStringLiteral( "WAVELET_FREQ_HZ" ), 30.0 },
                   { QStringLiteral( "WAVELET_LENGTH_MS" ), 40.0 },
                   { QStringLiteral( "WAVELET_PHASE_DEG" ), 0.0 },
                   { QStringLiteral( "AMPLITUDE_SCALE" ), 1.0 },
                   { QStringLiteral( "MAX_CLAMPED_FRACTION" ), 0.1 },
                   { QStringLiteral( "LAMBDA_MODE" ), lambdaMode },
                   { QStringLiteral( "MAX_ITERATIONS" ), 250 },
                   { QStringLiteral( "RELATIVE_TOLERANCE" ), 1e-4 } };
  if( lambdaMode == QLatin1String( "fixed" ) )
    obj.insert( QStringLiteral( "LAMBDA" ), lambda );
  return obj;
}

QJsonObject computeArgs( const QString &reqId, const QString &intent, const QJsonObject &inputs,
                         const QJsonObject &params = {} )
{
  QJsonObject args{ { QStringLiteral( "client_request_id" ), reqId },
                    { QStringLiteral( "publish_intent" ), intent },
                    { QStringLiteral( "inputs" ), inputs },
                    { QStringLiteral( "contract_version" ), 1 },
                    { QStringLiteral( "binding_mode" ), QStringLiteral( "pinned-value" ) } };
  if( !params.isEmpty() )
    args.insert( QStringLiteral( "parameters" ), params );
  return args;
}

void maybeRecordSample( const QString &label, const QJsonObject &req, const QJsonObject &resp )
{
  const QString path = qEnvironmentVariable( "PALEO_K1_CAPTURE_SAMPLES_PATH" );
  if( path.isEmpty() )
    return;
  QFile f( path );
  if( f.open( QIODevice::Append | QIODevice::Text ) )
  {
    const QJsonObject entry{ { QStringLiteral( "label" ), label },
                             { QStringLiteral( "request" ), req },
                             { QStringLiteral( "response" ), resp } };
    f.write( QJsonDocument( entry ).toJson( QJsonDocument::Compact ) + '\n' );
  }
}

void pumpEvents( int ms )
{
  QElapsedTimer t;
  t.start();
  while( t.elapsed() < ms )
    QCoreApplication::processEvents( QEventLoop::AllEvents, 10 );
}

} // namespace

class TestK1TraceInversionOperations : public QObject
{
  Q_OBJECT
  QStringList m_sessions;
  QStringList m_parked;
  QStringList m_originals;

  bool setupFixtureWithSegy( SeismicProjectFixture &fix, QJsonObject *inputRefOut, QString *versionIdOut = nullptr )
  {
    if( !fix.init() )
      return false;
    const auto wav = paleo::inversion::makeRicker( 30.0, 2.0, 41 );
    std::vector<float> r0( 64, 0.0f ), r1( 64, 0.0f );
    r0[16] = 0.12f;
    r0[32] = -0.09f;
    r1[20] = 0.08f;
    r1[40] = -0.10f;
    auto t0 = convolveSame( r0, wav );
    for( float &v : t0 )
      v *= 2.0f;
    auto t1 = convolveSame( r1, wav );
    for( float &v : t1 )
      v *= 2.0f;

    if( !fix.importSegy( QStringLiteral( "synth.sgy" ), makeSegy( 64, 2.0, -16.0, { t0, t1 } ),
                         QStringLiteral( "TWT" ), QStringLiteral( "ms" ), QStringLiteral( "SRD" ),
                         QStringLiteral( "arbitrary" ), true ) )
      return false;
    if( !fix.bindHost() )
      return false;
    configureCapabilityCallers( fix.host.get() );
    if( !fix.controller->session().id.isEmpty() )
      m_sessions.append( fix.controller->session().id );

    const ToolResult assets = callTool(
        fix.controller->toolRunner(), QStringLiteral( "q-assets" ), QStringLiteral( "paleo.query_project" ),
        QJsonObject{ { QStringLiteral( "topic" ), QStringLiteral( "assets" ) } } );
    if( !assets.ok )
    {
      fix.error = assets.raw;
      return false;
    }
    const QJsonArray arr = assets.payload.value( QStringLiteral( "assets" ) ).toArray();
    if( arr.isEmpty() )
    {
      fix.error = QStringLiteral( "no assets" );
      return false;
    }
    const QJsonObject firstAsset = arr.first().toObject();
    const QString assetId = firstAsset.value( QStringLiteral( "id" ) ).toString();
    const QString versionId = firstAsset.value( QStringLiteral( "version_id" ) ).toString();
    if( versionIdOut )
      *versionIdOut = versionId;

    const ToolResult disc = callTool(
        fix.controller->toolRunner(), QStringLiteral( "q-inputs" ), QString::fromLatin1( kInputsToolName ),
        QJsonObject{ { QStringLiteral( "asset_id" ), assetId }, { QStringLiteral( "version_id" ), versionId } } );
    if( !disc.ok )
    {
      fix.error = disc.raw;
      return false;
    }
    maybeRecordSample( QStringLiteral( "inputs" ),
                       QJsonObject{ { QStringLiteral( "asset_id" ), assetId }, { QStringLiteral( "version_id" ), versionId } },
                       disc.payload );
    const QJsonArray cands = disc.payload.value( QStringLiteral( "candidates" ) ).toArray();
    if( cands.isEmpty() || !cands.first().toObject().value( QStringLiteral( "supported" ) ).toBool() )
    {
      fix.error = QStringLiteral( "no supported candidate" );
      return false;
    }
    *inputRefOut = cands.first().toObject().value( QStringLiteral( "input_ref" ) ).toObject();
    return true;
  }

  void parkModelDb( const QString &project, const QString &tempDir )
  {
    const QString db = paleo::area_model::directory( project ) + QStringLiteral( "/data.sqlite" );
    for( const QString &suffix : { QString(), QStringLiteral( "-wal" ), QStringLiteral( "-shm" ) } )
    {
      if( QFileInfo::exists( db + suffix ) )
      {
        const QString dst = tempDir + QStringLiteral( "/parked-data.sqlite" ) + suffix;
        QFile::remove( dst );
        QVERIFY( QFile::rename( db + suffix, dst ) );
        m_parked.append( dst );
        m_originals.append( db + suffix );
      }
    }
  }

  void restoreParked()
  {
    for( int i = 0; i < m_parked.size(); ++i )
    {
      if( QFileInfo::exists( m_parked.at( i ) ) )
        QFile::rename( m_parked.at( i ), m_originals.at( i ) );
    }
    m_parked.clear();
    m_originals.clear();
  }

private slots:
  void initTestCase() { QStandardPaths::setTestModeEnabled( true ); }
  void cleanup()
  {
    restoreParked();
    for( const QString &id : m_sessions )
    {
      QString err;
      ChatSessionStore::remove( id, &err );
    }
    m_sessions.clear();
  }

  void toolIsAdvertisedAndRoutedThroughProductionBinding()
  {
    SeismicProjectFixture fix;
    QJsonObject inputRef;
    QVERIFY2( setupFixtureWithSegy( fix, &inputRef ), qPrintable( fix.error ) );

    QStringList names;
    for( const AiToolSpec &spec : fix.controller->tools() )
      names.append( spec.name );
    QCOMPARE( names.count( QString::fromLatin1( kInputsToolName ) ), 1 );
    QCOMPARE( names.count( QString::fromLatin1( kComputeToolName ) ), 1 );
    QCOMPARE( names.count( QString::fromLatin1( kReadToolName ) ), 1 );
    QVERIFY( fix.host->context().open );
    QCOMPARE( fix.host->context().documentId, fix.session.documentId() );

    resetTraceInversionKernelCallCount();
    const QJsonObject prepArgs = computeArgs(
        QStringLiteral( "adv-prep-1" ), QStringLiteral( "prepare" ),
        QJsonObject{ { QStringLiteral( "input_ref" ), inputRef }, { QStringLiteral( "trace_index" ), 0 } },
        bandlimitedParams() );
    const ToolResult prep =
        callTool( fix.controller->toolRunner(), QStringLiteral( "c-adv" ), QString::fromLatin1( kComputeToolName ), prepArgs );
    QVERIFY2( prep.ok, qPrintable( prep.raw ) );
    QCOMPARE( prep.payload.value( QStringLiteral( "execution" ) ).toString(), QStringLiteral( "prepared" ) );
    QCOMPARE( prep.payload.value( QStringLiteral( "commitState" ) ).toString(), QStringLiteral( "not_requested" ) );
    QCOMPARE( prep.payload.value( QStringLiteral( "computeCount" ) ).toInt(), 0 );
    QCOMPARE( traceInversionKernelCallCount(), 0 );
    const QJsonObject frozen = prep.payload.value( QStringLiteral( "frozen" ) ).toObject();
    QCOMPARE( frozen.value( QStringLiteral( "schema" ) ).toString(), QLatin1String( kPlanSchema ) );
    QCOMPARE( frozen.value( QStringLiteral( "method" ) ).toString(), QStringLiteral( "bandlimited" ) );
    QCOMPARE( frozen.value( QStringLiteral( "relative_semantics" ) ).toString(), QStringLiteral( "log_relative_demeaned" ) );
    QVERIFY( !frozen.value( QStringLiteral( "low_freq_merged" ) ).toBool( true ) );
    QVERIFY( !frozen.value( QStringLiteral( "low_cut_applied" ) ).toBool( true ) );
    QVERIFY( !prep.raw.contains( QLatin1String( ".paleo/" ) ) );
    QVERIFY( !prep.raw.contains( QLatin1String( "data.sqlite" ) ) );
  }

  void prepareRestartOfflineComputePublishReplayChain()
  {
    SeismicProjectFixture fix;
    QJsonObject inputRef;
    QString versionId;
    QVERIFY2( setupFixtureWithSegy( fix, &inputRef, &versionId ), qPrintable( fix.error ) );
    const int versionsBefore = int( fix.catalog.versions().size() );

    resetTraceInversionKernelCallCount();
    const QJsonObject prepArgs = computeArgs(
        QStringLiteral( "chain-prep-1" ), QStringLiteral( "prepare" ),
        QJsonObject{ { QStringLiteral( "input_ref" ), inputRef }, { QStringLiteral( "trace_index" ), 0 } },
        bandlimitedParams() );
    const ToolResult prep =
        callTool( fix.controller->toolRunner(), QStringLiteral( "c-1" ), QString::fromLatin1( kComputeToolName ), prepArgs );
    QVERIFY2( prep.ok, qPrintable( prep.raw ) );
    maybeRecordSample( QStringLiteral( "prepare" ), prepArgs, prep.payload );
    const QString prepOpId = prep.payload.value( QStringLiteral( "operationId" ) ).toString();
    QVERIFY( !prepOpId.isEmpty() );
    QCOMPARE( traceInversionKernelCallCount(), 0 );
    QCOMPARE( int( fix.catalog.versions().size() ), versionsBefore );

    // Simulated host restart + source database moved offline.
    QVERIFY2( fix.restartHost(), qPrintable( fix.error ) );
    configureCapabilityCallers( fix.host.get() );
    parkModelDb( fix.project, fix.temp.path() );

    // Idempotent prepare replay recovers persistent record even with source offline.
    const ToolResult prepReplay =
        callTool( fix.controller->toolRunner(), QStringLiteral( "c-2" ), QString::fromLatin1( kComputeToolName ), prepArgs );
    QVERIFY2( prepReplay.ok, qPrintable( prepReplay.raw ) );
    QCOMPARE( prepReplay.payload.value( QStringLiteral( "operationId" ) ).toString(), prepOpId );
    QCOMPARE( traceInversionKernelCallCount(), 0 );

    // Inherited compute-only uses frozen snapshot -> runs kernel once, stages 4 ports privately.
    const QJsonObject compArgs = computeArgs(
        QStringLiteral( "chain-comp-1" ), QStringLiteral( "compute-only" ),
        QJsonObject{ { QStringLiteral( "source_operation_id" ), prepOpId } } );
    const ToolResult comp =
        callTool( fix.controller->toolRunner(), QStringLiteral( "c-3" ), QString::fromLatin1( kComputeToolName ), compArgs );
    QVERIFY2( comp.ok, qPrintable( comp.raw ) );
    maybeRecordSample( QStringLiteral( "compute-only" ), compArgs, comp.payload );
    const QString compOpId = comp.payload.value( QStringLiteral( "operationId" ) ).toString();
    QVERIFY( !compOpId.isEmpty() && compOpId != prepOpId );
    QCOMPARE( comp.payload.value( QStringLiteral( "execution" ) ).toString(), QStringLiteral( "succeeded" ) );
    QCOMPARE( comp.payload.value( QStringLiteral( "commitState" ) ).toString(), QStringLiteral( "not_requested" ) );
    QCOMPARE( comp.payload.value( QStringLiteral( "computeCount" ) ).toInt(), 1 );
    QCOMPARE( traceInversionKernelCallCount(), 1 );
    QCOMPARE( int( fix.catalog.versions().size() ), versionsBefore );

    // Restore source before publish? Wait: publish only needs Catalog parent version & staged artifacts!
    const QJsonObject pubArgs = computeArgs(
        QStringLiteral( "chain-pub-1" ), QStringLiteral( "publish" ),
        QJsonObject{ { QStringLiteral( "source_operation_id" ), compOpId } } );
    const ToolResult pub =
        callTool( fix.controller->toolRunner(), QStringLiteral( "c-4" ), QString::fromLatin1( kComputeToolName ), pubArgs );
    QVERIFY2( pub.ok, qPrintable( pub.raw ) );
    maybeRecordSample( QStringLiteral( "publish" ), pubArgs, pub.payload );
    const QString pubOpId = pub.payload.value( QStringLiteral( "operationId" ) ).toString();
    QVERIFY( !pubOpId.isEmpty() && pubOpId != compOpId );
    QCOMPARE( pub.payload.value( QStringLiteral( "execution" ) ).toString(), QStringLiteral( "succeeded" ) );
    QCOMPARE( pub.payload.value( QStringLiteral( "commitState" ) ).toString(), QStringLiteral( "committed" ) );
    QVERIFY( !pub.payload.value( QStringLiteral( "commitReceiptRef" ) ).toString().isEmpty() );
    QCOMPARE( traceInversionKernelCallCount(), 1 ); // publish never re-runs numerical kernels
    QCOMPARE( int( fix.catalog.versions().size() ), versionsBefore + 4 );

    QStringList portIds;
    for( const CatalogVersion &v : fix.catalog.versions() )
    {
      if( fix.catalog.assetById( v.assetId ).type != QLatin1String( "agent_result" ) )
        continue;
      QCOMPARE( v.parentVersionIds, QStringList{ versionId } );
      QVERIFY( !v.sha256.isEmpty() );
      portIds.append( v.extra.value( QStringLiteral( "portId" ) ).toString() );
    }
    portIds.sort();
    QCOMPARE( portIds, ( QStringList{ QStringLiteral( "QC" ), QStringLiteral( "REFLECTIVITY" ),
                                      QStringLiteral( "RELATIVE" ), QStringLiteral( "WAVELET" ) } ) );

    // Same-key publish replay returns committed record without creating versions or running kernels.
    const ToolResult pubReplay =
        callTool( fix.controller->toolRunner(), QStringLiteral( "c-5" ), QString::fromLatin1( kComputeToolName ), pubArgs );
    QVERIFY2( pubReplay.ok, qPrintable( pubReplay.raw ) );
    QCOMPARE( pubReplay.payload.value( QStringLiteral( "operationId" ) ).toString(), pubOpId );
    QCOMPARE( pubReplay.payload.value( QStringLiteral( "commitState" ) ).toString(), QStringLiteral( "committed" ) );
    QCOMPARE( traceInversionKernelCallCount(), 1 );
    QCOMPARE( int( fix.catalog.versions().size() ), versionsBefore + 4 );
  }

  void directComputeAndSparseSpikeModesWorkEndToEnd()
  {
    SeismicProjectFixture fix;
    QJsonObject inputRef;
    QVERIFY2( setupFixtureWithSegy( fix, &inputRef ), qPrintable( fix.error ) );
    const int versionsBefore = int( fix.catalog.versions().size() );

    // Direct compute-only (sparse_spike, auto_existing) without prior prepare.
    resetTraceInversionKernelCallCount();
    const ToolResult sparseAuto = callTool(
        fix.controller->toolRunner(), QStringLiteral( "sp-1" ), QString::fromLatin1( kComputeToolName ),
        computeArgs( QStringLiteral( "direct-sp-1" ), QStringLiteral( "compute-only" ),
                     QJsonObject{ { QStringLiteral( "input_ref" ), inputRef }, { QStringLiteral( "trace_index" ), 1 } },
                     sparseParams( QStringLiteral( "auto_existing" ) ) ) );
    QVERIFY2( sparseAuto.ok, qPrintable( sparseAuto.raw ) );
    QCOMPARE( sparseAuto.payload.value( QStringLiteral( "execution" ) ).toString(), QStringLiteral( "succeeded" ) );
    QCOMPARE( sparseAuto.payload.value( QStringLiteral( "commitState" ) ).toString(), QStringLiteral( "not_requested" ) );
    QCOMPARE( sparseAuto.payload.value( QStringLiteral( "computeCount" ) ).toInt(), 1 );
    QCOMPARE( traceInversionKernelCallCount(), 1 );
    const QJsonObject frozen = sparseAuto.payload.value( QStringLiteral( "frozen" ) ).toObject();
    QCOMPARE( frozen.value( QStringLiteral( "method" ) ).toString(), QStringLiteral( "sparse_spike" ) );
    QCOMPARE( frozen.value( QStringLiteral( "relative_semantics" ) ).toString(), QStringLiteral( "seed_one_recursive_ratio" ) );

    const QJsonObject readReq{
        { QStringLiteral( "operation_id" ), sparseAuto.payload.value( QStringLiteral( "operationId" ) ).toString() },
        { QStringLiteral( "sample_count" ), 8 } };
    const ToolResult readAuto = callTool( fix.controller->toolRunner(), QStringLiteral( "sp-read" ),
                                          QString::fromLatin1( kReadToolName ), readReq );
    QVERIFY2( readAuto.ok, qPrintable( readAuto.raw ) );
    maybeRecordSample( QStringLiteral( "read" ), readReq, readAuto.payload );
    QCOMPARE( readAuto.payload.value( QStringLiteral( "method" ) ).toString(), QStringLiteral( "sparse_spike" ) );
    QCOMPARE( readAuto.payload.value( QStringLiteral( "relative_semantics" ) ).toString(),
              QStringLiteral( "seed_one_recursive_ratio" ) );
    const QJsonObject diag = readAuto.payload.value( QStringLiteral( "diagnostics" ) ).toObject();
    QVERIFY( diag.value( QStringLiteral( "converged" ) ).toBool() );
    QVERIFY( diag.value( QStringLiteral( "iterations" ) ).toInt() >= 1 );
    QVERIFY( diag.value( QStringLiteral( "lambda_used" ) ).toDouble() > 0.0 );
    QVERIFY( diag.value( QStringLiteral( "residual_energy_ratio" ) ).toDouble() < 0.25 );

    // Direct compute-only (sparse_spike, fixed).
    const ToolResult sparseFixed = callTool(
        fix.controller->toolRunner(), QStringLiteral( "sp-2" ), QString::fromLatin1( kComputeToolName ),
        computeArgs( QStringLiteral( "direct-sp-2" ), QStringLiteral( "compute-only" ),
                     QJsonObject{ { QStringLiteral( "input_ref" ), inputRef }, { QStringLiteral( "trace_index" ), 0 } },
                     sparseParams( QStringLiteral( "fixed" ), 0.02 ) ) );
    QVERIFY2( sparseFixed.ok, qPrintable( sparseFixed.raw ) );
    QCOMPARE( traceInversionKernelCallCount(), 2 );
    QCOMPARE( int( fix.catalog.versions().size() ), versionsBefore );
  }

  void idempotencyConflictAndDuplicatePublishRejected()
  {
    SeismicProjectFixture fix;
    QJsonObject inputRef;
    QVERIFY2( setupFixtureWithSegy( fix, &inputRef ), qPrintable( fix.error ) );
    const int versionsBefore = int( fix.catalog.versions().size() );

    const ToolResult comp = callTool(
        fix.controller->toolRunner(), QStringLiteral( "ic-1" ), QString::fromLatin1( kComputeToolName ),
        computeArgs( QStringLiteral( "ic-key" ), QStringLiteral( "compute-only" ),
                     QJsonObject{ { QStringLiteral( "input_ref" ), inputRef }, { QStringLiteral( "trace_index" ), 0 } },
                     bandlimitedParams( 2.0 ) ) );
    QVERIFY2( comp.ok, qPrintable( comp.raw ) );
    const QString compOpId = comp.payload.value( QStringLiteral( "operationId" ) ).toString();

    // Same client_request_id with modified AMPLITUDE_SCALE -> rejected.
    const ToolResult conflict = callTool(
        fix.controller->toolRunner(), QStringLiteral( "ic-2" ), QString::fromLatin1( kComputeToolName ),
        computeArgs( QStringLiteral( "ic-key" ), QStringLiteral( "compute-only" ),
                     QJsonObject{ { QStringLiteral( "input_ref" ), inputRef }, { QStringLiteral( "trace_index" ), 0 } },
                     bandlimitedParams( 5.0 ) ) );
    QVERIFY( !conflict.ok );
    QVERIFY( !conflict.payload.contains( QStringLiteral( "operationId" ) ) );

    const ToolResult pub1 = callTool(
        fix.controller->toolRunner(), QStringLiteral( "ic-3" ), QString::fromLatin1( kComputeToolName ),
        computeArgs( QStringLiteral( "pub-k1" ), QStringLiteral( "publish" ),
                     QJsonObject{ { QStringLiteral( "source_operation_id" ), compOpId } } ) );
    QVERIFY2( pub1.ok, qPrintable( pub1.raw ) );
    QCOMPARE( int( fix.catalog.versions().size() ), versionsBefore + 4 );

    // Distinct client_request_id publishing the same compute operation -> rejected cleanly.
    const ToolResult pubDup = callTool(
        fix.controller->toolRunner(), QStringLiteral( "ic-4" ), QString::fromLatin1( kComputeToolName ),
        computeArgs( QStringLiteral( "pub-k2" ), QStringLiteral( "publish" ),
                     QJsonObject{ { QStringLiteral( "source_operation_id" ), compOpId } } ) );
    QVERIFY( !pubDup.ok );
    QCOMPARE( pubDup.payload.value( QStringLiteral( "code" ) ).toString(),
              QStringLiteral( "trace_inversion_already_published" ) );
    QCOMPARE( int( fix.catalog.versions().size() ), versionsBefore + 4 );
  }

  void tamperedSnapshotRefusesComputeAndRepairsOnReprepare()
  {
    SeismicProjectFixture fix;
    QJsonObject inputRef;
    QVERIFY2( setupFixtureWithSegy( fix, &inputRef ), qPrintable( fix.error ) );
    const int versionsBefore = int( fix.catalog.versions().size() );

    const ToolResult prep = callTool(
        fix.controller->toolRunner(), QStringLiteral( "ts-1" ), QString::fromLatin1( kComputeToolName ),
        computeArgs( QStringLiteral( "ts-prep-1" ), QStringLiteral( "prepare" ),
                     QJsonObject{ { QStringLiteral( "input_ref" ), inputRef }, { QStringLiteral( "trace_index" ), 0 } },
                     bandlimitedParams() ) );
    QVERIFY2( prep.ok, qPrintable( prep.raw ) );
    const QString prepOpId = prep.payload.value( QStringLiteral( "operationId" ) ).toString();

    const QString snapPath = findFirstFile( fix.project + QStringLiteral( "/.paleo" ), QStringLiteral( "snapshot.bin" ) );
    QVERIFY( !snapPath.isEmpty() );
    {
      QFile f( snapPath );
      QVERIFY( f.open( QIODevice::ReadWrite ) );
      QVERIFY( f.seek( f.size() - 8 ) );
      const QByteArray b = f.read( 1 );
      QVERIFY( f.seek( f.size() - 8 ) );
      QCOMPARE( f.write( QByteArray( 1, char( b.at( 0 ) ^ 0x01 ) ) ), 1 );
    }

    resetTraceInversionKernelCallCount();
    const ToolResult refused = callTool(
        fix.controller->toolRunner(), QStringLiteral( "ts-2" ), QString::fromLatin1( kComputeToolName ),
        computeArgs( QStringLiteral( "ts-comp-1" ), QStringLiteral( "compute-only" ),
                     QJsonObject{ { QStringLiteral( "source_operation_id" ), prepOpId } } ) );
    QVERIFY( !refused.ok );
    QCOMPARE( refused.payload.value( QStringLiteral( "code" ) ).toString(),
              QStringLiteral( "trace_inversion_snapshot_invalid" ) );
    QVERIFY( !refused.payload.contains( QStringLiteral( "operationId" ) ) );
    QCOMPARE( traceInversionKernelCallCount(), 0 );
    QCOMPARE( int( fix.catalog.versions().size() ), versionsBefore );

    // Re-prepare repairs the content-addressed snapshot and allows computing again.
    const ToolResult repaired = callTool(
        fix.controller->toolRunner(), QStringLiteral( "ts-3" ), QString::fromLatin1( kComputeToolName ),
        computeArgs( QStringLiteral( "ts-prep-2" ), QStringLiteral( "prepare" ),
                     QJsonObject{ { QStringLiteral( "input_ref" ), inputRef }, { QStringLiteral( "trace_index" ), 0 } },
                     bandlimitedParams() ) );
    QVERIFY2( repaired.ok, qPrintable( repaired.raw ) );
    const ToolResult okComp = callTool(
        fix.controller->toolRunner(), QStringLiteral( "ts-4" ), QString::fromLatin1( kComputeToolName ),
        computeArgs( QStringLiteral( "ts-comp-2" ), QStringLiteral( "compute-only" ),
                     QJsonObject{ { QStringLiteral( "source_operation_id" ),
                                    repaired.payload.value( QStringLiteral( "operationId" ) ).toString() } } ) );
    QVERIFY2( okComp.ok, qPrintable( okComp.raw ) );
  }

  void publishKeepsCommitGatesWhenParentVersionIsGone()
  {
    SeismicProjectFixture fix;
    QJsonObject inputRef;
    QString versionId;
    QVERIFY2( setupFixtureWithSegy( fix, &inputRef, &versionId ), qPrintable( fix.error ) );

    const ToolResult comp = callTool(
        fix.controller->toolRunner(), QStringLiteral( "pg-1" ), QString::fromLatin1( kComputeToolName ),
        computeArgs( QStringLiteral( "pg-comp" ), QStringLiteral( "compute-only" ),
                     QJsonObject{ { QStringLiteral( "input_ref" ), inputRef }, { QStringLiteral( "trace_index" ), 0 } },
                     bandlimitedParams() ) );
    QVERIFY2( comp.ok, qPrintable( comp.raw ) );
    const QString compOpId = comp.payload.value( QStringLiteral( "operationId" ) ).toString();

    const int versionsBefore = int( fix.catalog.versions().size() );
    const CatalogVersion parent = fix.catalog.versionById( versionId );
    QVERIFY( !parent.id.isEmpty() );
    QVERIFY2( fix.catalog.removeAsset( parent.assetId, &fix.error ), qPrintable( fix.error ) );

    const ToolResult pub = callTool(
        fix.controller->toolRunner(), QStringLiteral( "pg-2" ), QString::fromLatin1( kComputeToolName ),
        computeArgs( QStringLiteral( "pg-pub" ), QStringLiteral( "publish" ),
                     QJsonObject{ { QStringLiteral( "source_operation_id" ), compOpId } } ) );
    QVERIFY( !pub.ok );
    QCOMPARE( pub.payload.value( QStringLiteral( "code" ) ).toString(), QStringLiteral( "input_version_missing" ) );
    QCOMPARE( int( fix.catalog.versions().size() ), versionsBefore - 1 );

    // Authenticated read still works when parent asset is removed.
    const ToolResult readBack = callTool(
        fix.controller->toolRunner(), QStringLiteral( "pg-3" ), QString::fromLatin1( kReadToolName ),
        QJsonObject{ { QStringLiteral( "operation_id" ), compOpId }, { QStringLiteral( "sample_count" ), 16 } } );
    QVERIFY2( readBack.ok, qPrintable( readBack.raw ) );
  }

  void cancelStaleInterruptAndPreCommitCorruption()
  {
    SeismicProjectFixture fix;
    QJsonObject inputRef;
    QVERIFY2( setupFixtureWithSegy( fix, &inputRef ), qPrintable( fix.error ) );

    const ToolResult prep = callTool(
        fix.controller->toolRunner(), QStringLiteral( "cn-1" ), QString::fromLatin1( kComputeToolName ),
        computeArgs( QStringLiteral( "cn-prep" ), QStringLiteral( "prepare" ),
                     QJsonObject{ { QStringLiteral( "input_ref" ), inputRef }, { QStringLiteral( "trace_index" ), 0 } },
                     bandlimitedParams() ) );
    QVERIFY2( prep.ok, qPrintable( prep.raw ) );
    const QString prepOpId = prep.payload.value( QStringLiteral( "operationId" ) ).toString();

    const ToolResult cancelled = callTool(
        fix.controller->toolRunner(), QStringLiteral( "cn-2" ), QStringLiteral( "paleo.operation_cancel" ),
        QJsonObject{ { QStringLiteral( "operation_id" ), prepOpId } } );
    QVERIFY2( cancelled.ok, qPrintable( cancelled.raw ) );
    QCOMPARE( cancelled.payload.value( QStringLiteral( "code" ) ).toString(), QStringLiteral( "cancel_requested" ) );

    const ToolResult afterCancel = callTool(
        fix.controller->toolRunner(), QStringLiteral( "cn-3" ), QString::fromLatin1( kComputeToolName ),
        computeArgs( QStringLiteral( "cn-comp" ), QStringLiteral( "compute-only" ),
                     QJsonObject{ { QStringLiteral( "source_operation_id" ), prepOpId } } ) );
    QVERIFY( !afterCancel.ok );
    QCOMPARE( afterCancel.payload.value( QStringLiteral( "code" ) ).toString(),
              QStringLiteral( "source_result_unavailable" ) );

    // Interrupt in-flight runner call -> no late delivery and runner is not hung.
    {
      QSignalSpy finished( fix.controller->toolRunner(), &AiChatToolRunner::toolFinished );
      fix.controller->toolRunner()->run(
          { QUuid::createUuid().toString( QUuid::WithoutBraces ), QString::fromLatin1( kComputeToolName ),
            QString::fromUtf8( QJsonDocument( computeArgs(
                                                QStringLiteral( "cn-stale" ), QStringLiteral( "prepare" ),
                                                QJsonObject{ { QStringLiteral( "input_ref" ), inputRef },
                                                             { QStringLiteral( "trace_index" ), 0 } },
                                                bandlimitedParams() ) )
                                   .toJson( QJsonDocument::Compact ) ) } );
      fix.controller->toolRunner()->interrupt();
      pumpEvents( 1200 );
      QCOMPARE( finished.size(), 0 );
      QVERIFY( !fix.controller->toolRunner()->busy() );
    }

    // Corrupt staged RELATIVE.f32 before publish -> rejected cleanly; restore -> publish succeeds; cancel_after_commit.
    const ToolResult comp = callTool(
        fix.controller->toolRunner(), QStringLiteral( "cn-4" ), QString::fromLatin1( kComputeToolName ),
        computeArgs( QStringLiteral( "cn-fresh" ), QStringLiteral( "compute-only" ),
                     QJsonObject{ { QStringLiteral( "input_ref" ), inputRef }, { QStringLiteral( "trace_index" ), 0 } },
                     bandlimitedParams() ) );
    QVERIFY2( comp.ok, qPrintable( comp.raw ) );
    const QString compOpId = comp.payload.value( QStringLiteral( "operationId" ) ).toString();

    const QString relPath = findFirstFile( fix.project + QStringLiteral( "/.paleo" ), QStringLiteral( "RELATIVE.f32" ) );
    QVERIFY( !relPath.isEmpty() );
    QFile relFile( relPath );
    QVERIFY( relFile.open( QIODevice::ReadOnly ) );
    const QByteArray orig = relFile.readAll();
    relFile.close();
    QVERIFY( relFile.open( QIODevice::WriteOnly | QIODevice::Truncate ) );
    QCOMPARE( relFile.write( orig.left( orig.size() / 2 ) ), orig.size() / 2 );
    relFile.close();

    const int versionsBefore = int( fix.catalog.versions().size() );
    const ToolResult corruptPub = callTool(
        fix.controller->toolRunner(), QStringLiteral( "cn-5" ), QString::fromLatin1( kComputeToolName ),
        computeArgs( QStringLiteral( "cn-pub-1" ), QStringLiteral( "publish" ),
                     QJsonObject{ { QStringLiteral( "source_operation_id" ), compOpId } } ) );
    QVERIFY( !corruptPub.ok );
    QCOMPARE( int( fix.catalog.versions().size() ), versionsBefore );

    QVERIFY( relFile.open( QIODevice::WriteOnly | QIODevice::Truncate ) );
    QCOMPARE( relFile.write( orig ), orig.size() );
    relFile.close();

    const ToolResult pubOk = callTool(
        fix.controller->toolRunner(), QStringLiteral( "cn-6" ), QString::fromLatin1( kComputeToolName ),
        computeArgs( QStringLiteral( "cn-pub-2" ), QStringLiteral( "publish" ),
                     QJsonObject{ { QStringLiteral( "source_operation_id" ), compOpId } } ) );
    QVERIFY2( pubOk.ok, qPrintable( pubOk.raw ) );
    QCOMPARE( int( fix.catalog.versions().size() ), versionsBefore + 4 );

    const QString pubOpId = pubOk.payload.value( QStringLiteral( "operationId" ) ).toString();
    const ToolResult lateCancel = callTool(
        fix.controller->toolRunner(), QStringLiteral( "cn-7" ), QStringLiteral( "paleo.operation_cancel" ),
        QJsonObject{ { QStringLiteral( "operation_id" ), pubOpId } } );
    QCOMPARE( lateCancel.payload.value( QStringLiteral( "code" ) ).toString(),
              QStringLiteral( "cancel_after_commit" ) );
    QCOMPARE( int( fix.catalog.versions().size() ), versionsBefore + 4 );
  }

  void readinessAndReadOnlyProjectGates()
  {
    SeismicProjectFixture fix;
    QJsonObject inputRef;
    QString versionId;
    QVERIFY2( setupFixtureWithSegy( fix, &inputRef, &versionId ), qPrintable( fix.error ) );

    AiChatToolRunner *runner = fix.controller->toolRunner();
    const QString inputsTool = QString::fromLatin1( kInputsToolName );
    const QString computeTool = QString::fromLatin1( kComputeToolName );
    const QString readTool = QString::fromLatin1( kReadToolName );

    const QJsonObject prepArgs = computeArgs(
        QStringLiteral( "rd-1" ), QStringLiteral( "prepare" ),
        QJsonObject{ { QStringLiteral( "input_ref" ), inputRef }, { QStringLiteral( "trace_index" ), 0 } },
        bandlimitedParams() );
    const ToolResult compRes = callTool(
        runner, QStringLiteral( "rd-pre" ), computeTool,
        computeArgs( QStringLiteral( "rd-0" ), QStringLiteral( "compute-only" ),
                     QJsonObject{ { QStringLiteral( "input_ref" ), inputRef }, { QStringLiteral( "trace_index" ), 0 } },
                     bandlimitedParams() ) );
    QVERIFY2( compRes.ok, qPrintable( compRes.raw ) );
    const QString compId = compRes.payload.value( QStringLiteral( "operationId" ) ).toString();

    const QJsonObject inheritComp = computeArgs(
        QStringLiteral( "rd-2" ), QStringLiteral( "compute-only" ),
        QJsonObject{ { QStringLiteral( "source_operation_id" ), QStringLiteral( "op-9" ) } } );
    const QJsonObject pubArgs = computeArgs(
        QStringLiteral( "rd-3" ), QStringLiteral( "publish" ),
        QJsonObject{ { QStringLiteral( "source_operation_id" ), compId } } );

    QVERIFY( runner->readiness( inputsTool, { { QStringLiteral( "asset_id" ), inputRef.value( QStringLiteral( "asset_id" ) ) },
                                              { QStringLiteral( "version_id" ), versionId } } ).ready );
    QVERIFY( runner->readiness( computeTool, prepArgs ).ready );
    QVERIFY( runner->readiness( computeTool, inheritComp ).ready );
    QVERIFY( runner->readiness( computeTool, pubArgs ).ready );
    QVERIFY( runner->readiness( readTool, { { QStringLiteral( "operation_id" ), compId } } ).ready );

    // Offline data.sqlite only blocks live-source stages (inputs / prepare / direct compute-only).
    parkModelDb( fix.project, fix.temp.path() );
    QCOMPARE( runner->readiness( inputsTool, {} ).code, QStringLiteral( "model_unavailable" ) );
    QCOMPARE( runner->readiness( computeTool, prepArgs ).code, QStringLiteral( "model_unavailable" ) );
    QVERIFY( runner->readiness( computeTool, inheritComp ).ready );
    QVERIFY( runner->readiness( computeTool, pubArgs ).ready );
    QVERIFY( runner->readiness( readTool, { { QStringLiteral( "operation_id" ), compId } } ).ready );
    restoreParked();

    // Read-only project blocks write phases + same-key replay while leaving inputs + read ready.
    const int versionsBefore = int( fix.catalog.versions().size() );
    fix.catalog.setLockedReadOnly( true );
    fix.rebindHost( true );
    QVERIFY( runner->readiness( inputsTool, {} ).ready );
    QCOMPARE( runner->readiness( computeTool, prepArgs ).code, QStringLiteral( "project_read_only" ) );
    QCOMPARE( runner->readiness( computeTool, pubArgs ).code, QStringLiteral( "project_read_only" ) );
    QVERIFY( runner->readiness( readTool, { { QStringLiteral( "operation_id" ), compId } } ).ready );

    for( const QJsonObject &blocked : { prepArgs, pubArgs,
                                        computeArgs( QStringLiteral( "rd-0" ), QStringLiteral( "compute-only" ),
                                                     QJsonObject{ { QStringLiteral( "input_ref" ), inputRef },
                                                                  { QStringLiteral( "trace_index" ), 0 } },
                                                     bandlimitedParams() ) } )
    {
      const ToolResult res = callTool( runner, QStringLiteral( "rd-ro" ), computeTool, blocked );
      QVERIFY( !res.ok );
      QCOMPARE( res.payload.value( QStringLiteral( "code" ) ).toString(), QStringLiteral( "project_read_only" ) );
      QVERIFY( !res.payload.contains( QStringLiteral( "operationId" ) ) );
    }
    const ToolResult roRead = callTool(
        runner, QStringLiteral( "rd-read" ), readTool,
        QJsonObject{ { QStringLiteral( "operation_id" ), compId }, { QStringLiteral( "sample_count" ), 16 } } );
    QVERIFY2( roRead.ok, qPrintable( roRead.raw ) );
    QCOMPARE( int( fix.catalog.versions().size() ), versionsBefore );
  }

  void forgedReferencesAndAuthorityRejectedBeforeMaterialization()
  {
    SeismicProjectFixture fix;
    QJsonObject inputRef;
    QVERIFY2( setupFixtureWithSegy( fix, &inputRef ), qPrintable( fix.error ) );
    const int versionsBefore = int( fix.catalog.versions().size() );

    const auto expectReject = [&]( const char *tag, const QJsonObject &args, const QString &expectedCode ) {
      const ToolResult res = callTool( fix.controller->toolRunner(), QString::fromLatin1( tag ),
                                       QString::fromLatin1( kComputeToolName ), args );
      QVERIFY2( !res.ok, tag );
      const QString code = res.payload.value( QStringLiteral( "code" ) ).toString();
      const QString err = res.payload.value( QStringLiteral( "error" ) ).toString();
      QVERIFY2( code == expectedCode || err.contains( expectedCode ),
                qPrintable( QString::fromLatin1( tag ) + QStringLiteral( ": " ) + res.raw ) );
      QVERIFY( !res.payload.contains( QStringLiteral( "operationId" ) ) );
    };

    QJsonObject badVer = inputRef;
    badVer.insert( QStringLiteral( "version_id" ), QStringLiteral( "ver-does-not-exist" ) );
    expectReject( "bad-ver",
                  computeArgs( QStringLiteral( "f-1" ), QStringLiteral( "prepare" ),
                               QJsonObject{ { QStringLiteral( "input_ref" ), badVer }, { QStringLiteral( "trace_index" ), 0 } },
                               bandlimitedParams() ),
                  QStringLiteral( "input_version_missing" ) );

    QJsonObject badGen = inputRef;
    badGen.insert( QStringLiteral( "model_generation" ), QStringLiteral( "gen-mismatch" ) );
    expectReject( "bad-gen",
                  computeArgs( QStringLiteral( "f-2" ), QStringLiteral( "prepare" ),
                               QJsonObject{ { QStringLiteral( "input_ref" ), badGen }, { QStringLiteral( "trace_index" ), 0 } },
                               bandlimitedParams() ),
                  QStringLiteral( "model_generation_mismatch" ) );

    QJsonObject badDoc = inputRef;
    QJsonObject vol = badDoc.value( QStringLiteral( "volume" ) ).toObject();
    QJsonObject src = vol.value( QStringLiteral( "source" ) ).toObject();
    src.insert( QStringLiteral( "documentId" ), QStringLiteral( "other-document" ) );
    vol.insert( QStringLiteral( "source" ), src );
    badDoc.insert( QStringLiteral( "volume" ), vol );
    expectReject( "bad-doc",
                  computeArgs( QStringLiteral( "f-3" ), QStringLiteral( "prepare" ),
                               QJsonObject{ { QStringLiteral( "input_ref" ), badDoc }, { QStringLiteral( "trace_index" ), 0 } },
                               bandlimitedParams() ),
                  QStringLiteral( "document_mismatch" ) );

    expectReject( "oob-trace",
                  computeArgs( QStringLiteral( "f-4" ), QStringLiteral( "prepare" ),
                               QJsonObject{ { QStringLiteral( "input_ref" ), inputRef }, { QStringLiteral( "trace_index" ), 2 } },
                               bandlimitedParams() ),
                  QStringLiteral( "seismic_trace_out_of_range" ) );

    QJsonObject badContract = computeArgs(
        QStringLiteral( "f-5" ), QStringLiteral( "prepare" ),
        QJsonObject{ { QStringLiteral( "input_ref" ), inputRef }, { QStringLiteral( "trace_index" ), 0 } },
        bandlimitedParams() );
    badContract.insert( QStringLiteral( "contract_version" ), 2 );
    expectReject( "bad-ver-num", badContract, QStringLiteral( "contract_version_invalid" ) );

    QJsonObject lowCutParams = bandlimitedParams();
    lowCutParams.insert( QStringLiteral( "LOW_CUT_HZ" ), 12.0 );
    expectReject( "low-cut",
                  computeArgs( QStringLiteral( "f-6" ), QStringLiteral( "prepare" ),
                               QJsonObject{ { QStringLiteral( "input_ref" ), inputRef }, { QStringLiteral( "trace_index" ), 0 } },
                               lowCutParams ),
                  QStringLiteral( "trace_inversion_param_unknown" ) );

    QJsonObject authOverride = computeArgs(
        QStringLiteral( "f-7" ), QStringLiteral( "prepare" ),
        QJsonObject{ { QStringLiteral( "input_ref" ), inputRef }, { QStringLiteral( "trace_index" ), 0 } },
        bandlimitedParams() );
    authOverride.insert( QStringLiteral( "approved" ), true );
    expectReject( "approved", authOverride, QStringLiteral( "untrusted_authority" ) );

    QCOMPARE( int( fix.catalog.versions().size() ), versionsBefore );
  }
};

int main( int argc, char **argv )
{
  TestK1TraceInversionOperations test;
  return k1_fixture::runHostTest( &test, argc, argv );
}

#include "tst_k1_trace_inversion_operations.moc"

// 层：测试壳
#include "k1_trace_inversion_fixture.h"

#include "app/capabilityhostwiring.h"
#include "qgis/qgisruntime.h"
#include "workflow/capabilitygateway.h"

#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QtEndian>

#include <cmath>
#include <limits>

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

QByteArray readAllBytes( const QString &path )
{
  QFile f( path );
  return f.open( QIODevice::ReadOnly ) ? f.readAll() : QByteArray();
}

void writeAllBytes( const QString &path, const QByteArray &bytes )
{
  QFile f( path );
  QVERIFY( f.open( QIODevice::WriteOnly | QIODevice::Truncate ) );
  QCOMPARE( f.write( bytes ), bytes.size() );
}

QJsonObject bandlimitedParams()
{
  return { { QStringLiteral( "METHOD" ), QStringLiteral( "bandlimited" ) },
           { QStringLiteral( "WAVELET_TYPE" ), QStringLiteral( "ricker" ) },
           { QStringLiteral( "WAVELET_FREQ_HZ" ), 30.0 },
           { QStringLiteral( "WAVELET_LENGTH_MS" ), 40.0 },
           { QStringLiteral( "WAVELET_PHASE_DEG" ), 0.0 },
           { QStringLiteral( "AMPLITUDE_SCALE" ), 1.0 } };
}

} // namespace

class TestK1TraceInversionRead : public QObject
{
  Q_OBJECT
  QStringList m_sessions;
  QStringList m_parked;
  QStringList m_originals;

  bool setupComputed150( SeismicProjectFixture &fix, QString *computeOpIdOut, QString *versionIdOut )
  {
    if( !fix.init() )
      return false;
    const auto wav = paleo::inversion::makeRicker( 30.0, 2.0, 41 );
    std::vector<float> refl( 150, 0.0f );
    refl[30] = 0.10f;
    refl[75] = -0.08f;
    refl[110] = 0.09f;
    std::vector<float> trace = convolveSame( refl, wav );
    // Inject 1 NaN sample at index 7 to verify missing encoding as null + status="missing".
    trace[7] = std::numeric_limits<float>::quiet_NaN();

    if( !fix.importSegy( QStringLiteral( "long150.sgy" ), makeSegy( 150, 2.0, -20.0, { trace } ),
                         QStringLiteral( "TWT" ), QStringLiteral( "ms" ), QStringLiteral( "MSL" ),
                         QStringLiteral( "arbitrary" ), true ) )
      return false;
    if( !fix.bindHost() )
      return false;
    configureCapabilityCallers( fix.host.get() );
    if( !fix.controller->session().id.isEmpty() )
      m_sessions.append( fix.controller->session().id );

    const ToolResult assets = callTool(
        fix.controller->toolRunner(), QStringLiteral( "r-assets" ), QStringLiteral( "paleo.query_project" ),
        QJsonObject{ { QStringLiteral( "topic" ), QStringLiteral( "assets" ) } } );
    if( !assets.ok )
    {
      fix.error = assets.raw;
      return false;
    }
    const QJsonObject first = assets.payload.value( QStringLiteral( "assets" ) ).toArray().first().toObject();
    const QString assetId = first.value( QStringLiteral( "id" ) ).toString();
    const QString versionId = first.value( QStringLiteral( "version_id" ) ).toString();
    if( versionIdOut )
      *versionIdOut = versionId;

    const ToolResult disc = callTool(
        fix.controller->toolRunner(), QStringLiteral( "r-inputs" ), QString::fromLatin1( kInputsToolName ),
        QJsonObject{ { QStringLiteral( "asset_id" ), assetId }, { QStringLiteral( "version_id" ), versionId } } );
    if( !disc.ok )
    {
      fix.error = disc.raw;
      return false;
    }
    const QJsonObject inputRef =
        disc.payload.value( QStringLiteral( "candidates" ) ).toArray().first().toObject().value( QStringLiteral( "input_ref" ) ).toObject();

    const ToolResult comp = callTool(
        fix.controller->toolRunner(), QStringLiteral( "r-comp" ), QString::fromLatin1( kComputeToolName ),
        QJsonObject{ { QStringLiteral( "client_request_id" ), QStringLiteral( "read-comp-150" ) },
                     { QStringLiteral( "publish_intent" ), QStringLiteral( "compute-only" ) },
                     { QStringLiteral( "contract_version" ), 1 },
                     { QStringLiteral( "binding_mode" ), QStringLiteral( "pinned-value" ) },
                     { QStringLiteral( "inputs" ),
                       QJsonObject{ { QStringLiteral( "input_ref" ), inputRef }, { QStringLiteral( "trace_index" ), 0 } } },
                     { QStringLiteral( "parameters" ), bandlimitedParams() } } );
    if( !comp.ok )
    {
      fix.error = comp.raw;
      return false;
    }
    *computeOpIdOut = comp.payload.value( QStringLiteral( "operationId" ) ).toString();
    return !computeOpIdOut->isEmpty();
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

  void cursorPaginationIsBoundedContinuousAndHonest()
  {
    SeismicProjectFixture fix;
    QString computeId, versionId;
    QVERIFY2( setupComputed150( fix, &computeId, &versionId ), qPrintable( fix.error ) );
    const int versionsBefore = int( fix.catalog.versions().size() );
    resetTraceInversionKernelCallCount();

    QJsonArray collected;
    QString cursor;
    int pages = 0;
    do
    {
      QJsonObject args{ { QStringLiteral( "operation_id" ), computeId }, { QStringLiteral( "sample_count" ), 64 } };
      if( !cursor.isEmpty() )
      {
        args.remove( QStringLiteral( "sample_count" ) );
        args.insert( QStringLiteral( "cursor" ), cursor );
      }
      const ToolResult page =
          callTool( fix.controller->toolRunner(), QStringLiteral( "pg-%1" ).arg( pages ),
                    QString::fromLatin1( kReadToolName ), args );
      QVERIFY2( page.ok, qPrintable( page.raw ) );
      QCOMPARE( page.payload.value( QStringLiteral( "contract" ) ).toString(), QLatin1String( kReadContract ) );
      QCOMPARE( page.payload.value( QStringLiteral( "relative_semantics" ) ).toString(),
                QStringLiteral( "log_relative_demeaned" ) );
      QVERIFY( !page.payload.value( QStringLiteral( "low_freq_merged" ) ).toBool( true ) );
      QVERIFY( !page.payload.value( QStringLiteral( "low_cut_applied" ) ).toBool( true ) );
      QVERIFY( !page.raw.contains( QLatin1String( "NaN" ) ) && !page.raw.contains( QLatin1String( "Infinity" ) ) );
      QVERIFY( !page.raw.contains( QLatin1String( ".paleo/" ) ) && !page.raw.contains( QLatin1String( ".f32" ) ) );
      QVERIFY( page.raw.toUtf8().size() < 48 * 1024 );

      const QJsonArray rows = page.payload.value( QStringLiteral( "rows" ) ).toArray();
      QVERIFY( rows.size() <= 64 );
      for( const QJsonValue &row : rows )
        collected.append( row );
      const QJsonObject pageMeta = page.payload.value( QStringLiteral( "page" ) ).toObject();
      cursor = pageMeta.value( QStringLiteral( "next_cursor" ) ).toString();
      QCOMPARE( pageMeta.value( QStringLiteral( "has_more" ) ).toBool(), !cursor.isEmpty() );
      ++pages;
    } while( !cursor.isEmpty() && pages < 10 );

    QCOMPARE( pages, 3 ); // 64 + 64 + 22
    QCOMPARE( collected.size(), 150 );
    for( int i = 0; i < 150; ++i )
    {
      const QJsonObject r = collected.at( i ).toObject();
      QCOMPARE( r.value( QStringLiteral( "sample_index" ) ).toInt(), i );
      QVERIFY( std::abs( r.value( QStringLiteral( "twt_ms" ) ).toDouble() - ( -20.0 + 2.0 * i ) ) < 1e-6 );
      const bool missing = ( i == 7 );
      QCOMPARE( r.value( QStringLiteral( "reflectivity" ) ).isNull(), missing );
      QCOMPARE( r.value( QStringLiteral( "relative_impedance" ) ).isNull(), missing );
      QCOMPARE( r.value( QStringLiteral( "status" ) ).toString(), missing ? QStringLiteral( "missing" ) : QStringLiteral( "ok" ) );
    }

    // Out-of-range first_sample is rejected.
    const ToolResult oob = callTool(
        fix.controller->toolRunner(), QStringLiteral( "pg-oob" ), QString::fromLatin1( kReadToolName ),
        QJsonObject{ { QStringLiteral( "operation_id" ), computeId }, { QStringLiteral( "first_sample" ), 150 } } );
    QVERIFY( !oob.ok );
    QCOMPARE( oob.payload.value( QStringLiteral( "code" ) ).toString(), QStringLiteral( "trace_window_out_of_range" ) );

    QCOMPARE( traceInversionKernelCallCount(), 0 );
    QCOMPARE( int( fix.catalog.versions().size() ), versionsBefore );
  }

  void admissionRejectsForeignResultlessBadArgsAndLegacyRecords()
  {
    SeismicProjectFixture fix;
    QString computeId, versionId;
    QVERIFY2( setupComputed150( fix, &computeId, &versionId ), qPrintable( fix.error ) );

    const ToolResult unknown = callTool(
        fix.controller->toolRunner(), QStringLiteral( "ad-1" ), QString::fromLatin1( kReadToolName ),
        QJsonObject{ { QStringLiteral( "operation_id" ), QStringLiteral( "op-missing-001" ) } } );
    QVERIFY( !unknown.ok );
    QCOMPARE( unknown.payload.value( QStringLiteral( "code" ) ).toString(), QStringLiteral( "operation_not_found" ) );

    // Different caller session cannot read another session's operation.
    AiChatController stranger;
    m_sessions.append( stranger.session().id );
    stranger.toolRunner()->setTaskService( &fix.tasks );
    bindChatToolRunner( &stranger, nullptr, fix.layers.get(), &fix.catalog, fix.project,
                        fix.session.documentId(), fix.host.get(), &fix.session );
    stranger.toolRunner()->setResultSession( QStringLiteral( "k1-stranger-chat" ) );
    const ToolResult foreign = callTool(
        stranger.toolRunner(), QStringLiteral( "ad-2" ), QString::fromLatin1( kReadToolName ),
        QJsonObject{ { QStringLiteral( "operation_id" ), computeId } } );
    QVERIFY( !foreign.ok );
    QCOMPARE( foreign.payload.value( QStringLiteral( "code" ) ).toString(), QStringLiteral( "operation_not_found" ) );

    // Reject forged/malformed arguments.
    for( const QJsonObject &bad : {
             QJsonObject{ { QStringLiteral( "operation_id" ), computeId }, { QStringLiteral( "path" ), QStringLiteral( "/tmp/a.f32" ) } },
             QJsonObject{ { QStringLiteral( "operation_id" ), computeId }, { QStringLiteral( "port_id" ), QStringLiteral( "QC" ) } },
             QJsonObject{ { QStringLiteral( "operation_id" ), computeId }, { QStringLiteral( "first_sample" ), QStringLiteral( "0" ) } },
             QJsonObject{ { QStringLiteral( "operation_id" ), computeId }, { QStringLiteral( "sample_count" ), 0 } },
             QJsonObject{ { QStringLiteral( "operation_id" ), computeId }, { QStringLiteral( "first_sample" ), 1 },
                          { QStringLiteral( "cursor" ), QStringLiteral( "abc" ) } },
             QJsonObject{ { QStringLiteral( "operation_id" ), QStringLiteral( "../ops/1" ) } } } )
    {
      const ToolResult res = callTool( fix.controller->toolRunner(), QStringLiteral( "ad-bad" ),
                                       QString::fromLatin1( kReadToolName ), bad );
      QVERIFY( !res.ok );
    }

    // Legacy v1 OperationLog record is denied.
    paleo::capability::OperationLog log( fix.operationDir(), fix.project, fix.writeClaim );
    const auto legacy =
        log.accept( fix.session.documentId(), fix.scope(), QStringLiteral( "legacy-k1" ), QString( 64, QLatin1Char( 'c' ) ) );
    QCOMPARE( legacy.code, QStringLiteral( "created" ) );
    const ToolResult old = callTool(
        fix.controller->toolRunner(), QStringLiteral( "ad-leg" ), QString::fromLatin1( kReadToolName ),
        QJsonObject{ { QStringLiteral( "operation_id" ), legacy.record.operationId } } );
    QVERIFY( !old.ok );
    QCOMPARE( old.payload.value( QStringLiteral( "code" ) ).toString(), QStringLiteral( "operation_not_found" ) );
  }

  void tamperedArtifactsAndBadCursorsAreRejectedNotMisread()
  {
    SeismicProjectFixture fix;
    QString computeId, versionId;
    QVERIFY2( setupComputed150( fix, &computeId, &versionId ), qPrintable( fix.error ) );

    const QString relPath = findFirstFile( fix.project + QStringLiteral( "/.paleo" ), QStringLiteral( "RELATIVE.f32" ) );
    const QString qcPath = findFirstFile( fix.project + QStringLiteral( "/.paleo" ), QStringLiteral( "QC.json" ) );
    QVERIFY( !relPath.isEmpty() && !qcPath.isEmpty() );
    const QByteArray relOrig = readAllBytes( relPath );
    const QByteArray qcOrig = readAllBytes( qcPath );

    // Same-size bit flip in RELATIVE.f32 -> rejected, never serves corrupted values.
    QByteArray relFlipped = relOrig;
    relFlipped[0] = char( relFlipped[0] ^ 0x01 );
    writeAllBytes( relPath, relFlipped );
    const ToolResult badRel = callTool(
        fix.controller->toolRunner(), QStringLiteral( "tm-1" ), QString::fromLatin1( kReadToolName ),
        QJsonObject{ { QStringLiteral( "operation_id" ), computeId } } );
    QVERIFY( !badRel.ok );
    QVERIFY( !badRel.payload.contains( QStringLiteral( "rows" ) ) );
    writeAllBytes( relPath, relOrig );

    // Tampered QC.json -> rejected.
    writeAllBytes( qcPath, QByteArray( qcOrig.size(), ' ' ) );
    const ToolResult badQc = callTool(
        fix.controller->toolRunner(), QStringLiteral( "tm-2" ), QString::fromLatin1( kReadToolName ),
        QJsonObject{ { QStringLiteral( "operation_id" ), computeId } } );
    QVERIFY( !badQc.ok );
    QVERIFY( !badQc.payload.contains( QStringLiteral( "rows" ) ) );
    writeAllBytes( qcPath, qcOrig );

    // Restore works; also test tampered cursor.
    const ToolResult p1 = callTool(
        fix.controller->toolRunner(), QStringLiteral( "tm-3" ), QString::fromLatin1( kReadToolName ),
        QJsonObject{ { QStringLiteral( "operation_id" ), computeId }, { QStringLiteral( "sample_count" ), 32 } } );
    QVERIFY2( p1.ok, qPrintable( p1.raw ) );
    const QString next = p1.payload.value( QStringLiteral( "page" ) ).toObject().value( QStringLiteral( "next_cursor" ) ).toString();
    QVERIFY( !next.isEmpty() );
    QString forgedCursor = next;
    forgedCursor[forgedCursor.size() / 2] = ( forgedCursor.at( forgedCursor.size() / 2 ) == QLatin1Char( 'A' ) )
                                               ? QLatin1Char( 'B' )
                                               : QLatin1Char( 'A' );
    const ToolResult badCur = callTool(
        fix.controller->toolRunner(), QStringLiteral( "tm-4" ), QString::fromLatin1( kReadToolName ),
        QJsonObject{ { QStringLiteral( "operation_id" ), computeId }, { QStringLiteral( "cursor" ), forgedCursor } } );
    QVERIFY( !badCur.ok );
  }

  void readsSurviveProviderOfflineAndParentRemoval()
  {
    SeismicProjectFixture fix;
    QString computeId, versionId;
    QVERIFY2( setupComputed150( fix, &computeId, &versionId ), qPrintable( fix.error ) );

    parkModelDb( fix.project, fix.temp.path() );
    const ToolResult offline = callTool(
        fix.controller->toolRunner(), QStringLiteral( "of-1" ), QString::fromLatin1( kReadToolName ),
        QJsonObject{ { QStringLiteral( "operation_id" ), computeId }, { QStringLiteral( "sample_count" ), 16 } } );
    QVERIFY2( offline.ok, qPrintable( offline.raw ) );
    QCOMPARE( offline.payload.value( QStringLiteral( "rows" ) ).toArray().size(), 16 );
    restoreParked();

    const CatalogVersion parent = fix.catalog.versionById( versionId );
    QVERIFY2( fix.catalog.removeAsset( parent.assetId, &fix.error ), qPrintable( fix.error ) );
    const ToolResult parentGone = callTool(
        fix.controller->toolRunner(), QStringLiteral( "of-2" ), QString::fromLatin1( kReadToolName ),
        QJsonObject{ { QStringLiteral( "operation_id" ), computeId }, { QStringLiteral( "sample_count" ), 16 } } );
    QVERIFY2( parentGone.ok, qPrintable( parentGone.raw ) );
    QCOMPARE( parentGone.payload.value( QStringLiteral( "rows" ) ).toArray().size(), 16 );
  }
};

int main( int argc, char **argv )
{
  TestK1TraceInversionRead test;
  return k1_fixture::runHostTest( &test, argc, argv );
}

#include "tst_k1_trace_inversion_read.moc"

// 层：测试壳
#include "k1_trace_inversion_fixture.h"

using namespace k1_fixture;
using namespace paleo::trace_inversion_atom;
using namespace paleo::trace_inversion_tools;

class TestK1TraceInversionInputs : public QObject
{
  Q_OBJECT

private slots:
  void boundedAssetLinkPageScansIndexWithoutFullCopy()
  {
    QTemporaryDir temp;
    DataCatalog catalog;
    QString err;
    QVERIFY2( catalog.open( temp.path(), &err ), qPrintable( err ) );

    CatalogAsset targetAsset;
    targetAsset.id = QStringLiteral( "ast-target" );
    targetAsset.type = QStringLiteral( "seismic" );
    QVERIFY( catalog.addAsset( targetAsset, &err ) );
    CatalogAsset otherAsset;
    otherAsset.id = QStringLiteral( "ast-other" );
    otherAsset.type = QStringLiteral( "well_log" );
    QVERIFY( catalog.addAsset( otherAsset, &err ) );

    DataCatalog::BatchSave batch( &catalog );
    // 1500 non-matching links on targetAsset + 2 seismic_volume links at positions 750 and 1499
    for( int i = 0; i < 1500; ++i )
    {
      EntityAssetLink l;
      l.assetId = ( i % 3 == 0 ) ? otherAsset.id : targetAsset.id;
      l.entityId = QStringLiteral( "ent-%1" ).arg( i );
      l.entityType = QStringLiteral( "seismic_survey" );
      l.role = ( i == 749 || i == 1499 ) ? QStringLiteral( "seismic_volume" ) : QStringLiteral( "horizon" );
      QVERIFY( catalog.addLink( l, &err ) );
    }
    QVERIFY( batch.flush( &err ) );

    QString after;
    int pages = 0;
    QStringList foundEntities;
    for( ;; )
    {
      bool valid = false;
      const CatalogPage<EntityAssetLink> page =
          catalog.assetLinkPage( targetAsset.id, QStringLiteral( "seismic_volume" ), after, 10, 64, &valid );
      QVERIFY( valid );
      QVERIFY( page.rowsVisited <= 64 );
      for( const auto &l : page.items )
        foundEntities.append( l.entityId );
      ++pages;
      if( !page.hasMore )
        break;
      QVERIFY( !page.lastKey.isEmpty() && page.lastKey != after ); // Must advance by scanned candidate!
      after = page.lastKey;
      QVERIFY( pages < 40 );
    }
    QCOMPARE( foundEntities, ( QStringList{ QStringLiteral( "ent-749" ), QStringLiteral( "ent-1499" ) } ) );

    bool badValid = true;
    const auto bad = catalog.assetLinkPage( targetAsset.id, QStringLiteral( "seismic_volume" ),
                                            QStringLiteral( "not-a-cursor" ), 10, 64, &badValid );
    QVERIFY( !badValid );
    QVERIFY( bad.items.isEmpty() );
  }

  void discoversProjectedVolumePreservesNegativeT0AndRejectsUnsupported()
  {
    SeismicProjectFixture fix;
    QVERIFY2( fix.init(), qPrintable( fix.error ) );

    const std::vector<float> trace( 32, 0.5f );
    QVERIFY2( fix.importSegy( QStringLiteral( "twt_neg.sgy" ), makeSegy( 32, 2.0, -16.0, { trace, trace, trace } ),
                              QStringLiteral( "TWT" ), QStringLiteral( "s" ), QStringLiteral( "SRD" ) ),
              qPrintable( fix.error ) );
    QVERIFY2( fix.importSegy( QStringLiteral( "owt.sgy" ), makeSegy( 32, 2.0, 0.0, { trace, trace } ),
                              QStringLiteral( "OWT" ), QStringLiteral( "ms" ), QStringLiteral( "MSL" ) ),
              qPrintable( fix.error ) );
    QVERIFY2( fix.importSegy( QStringLiteral( "unknown_type.sgy" ), makeSegy( 32, 2.0, 0.0, { trace, trace } ),
                              QString(), QStringLiteral( "ms" ), QString() ),
              qPrintable( fix.error ) );
    QVERIFY2( fix.bindHost(), qPrintable( fix.error ) );

    const ToolResult assets = callTool(
        fix.controller->toolRunner(), QStringLiteral( "q1" ), QStringLiteral( "paleo.query_project" ),
        QJsonObject{ { QStringLiteral( "topic" ), QStringLiteral( "assets" ) } } );
    QVERIFY2( assets.ok, qPrintable( assets.raw ) );
    const QJsonArray assetArr = assets.payload.value( QStringLiteral( "assets" ) ).toArray();
    QCOMPARE( assetArr.size(), 3 );

    QJsonObject twtInputRef;
    for( const QJsonValue &v : assetArr )
    {
      const QJsonObject a = v.toObject();
      const QString assetId = a.value( QStringLiteral( "id" ) ).toString();
      const QString versionId = a.value( QStringLiteral( "version_id" ) ).toString();
      const qint64 revBefore = fix.catalog.catalogRevision();
      const ToolResult inp = callTool(
          fix.controller->toolRunner(), QStringLiteral( "inp-" ) + assetId, QString::fromLatin1( kInputsTool ),
          QJsonObject{ { QStringLiteral( "asset_id" ), assetId }, { QStringLiteral( "version_id" ), versionId } } );
      QVERIFY2( inp.ok, qPrintable( inp.raw ) );
      QCOMPARE( fix.catalog.catalogRevision(), revBefore ); // Read-only discovery must not mutate catalog!
      const QJsonArray cands = inp.payload.value( QStringLiteral( "candidates" ) ).toArray();
      QCOMPARE( cands.size(), 1 );
      const QJsonObject c = cands.first().toObject();
      const QString name = a.value( QStringLiteral( "name" ) ).toString();
      if( name.contains( QStringLiteral( "twt_neg" ) ) )
      {
        QVERIFY( c.value( QStringLiteral( "supported" ) ).toBool() );
        twtInputRef = c.value( QStringLiteral( "input_ref" ) ).toObject();
        QCOMPARE( twtInputRef.value( QStringLiteral( "sampling" ) ).toObject().value( QStringLiteral( "time_unit" ) ).toString(),
                  QStringLiteral( "s" ) );
        QVERIFY( twtInputRef.value( QStringLiteral( "sampling" ) ).toObject().value( QStringLiteral( "first_time" ) ).toDouble() < 0.0 );
        QCOMPARE( c.value( QStringLiteral( "trace_count" ) ).toString(), QStringLiteral( "3" ) );
      }
      else if( name.contains( QStringLiteral( "owt" ) ) )
      {
        QVERIFY( !c.value( QStringLiteral( "supported" ) ).toBool() );
        QCOMPARE( c.value( QStringLiteral( "reason" ) ).toString(), QStringLiteral( "owt_unsupported" ) );
      }
      else
      {
        QVERIFY( !c.value( QStringLiteral( "supported" ) ).toBool() );
        QCOMPARE( c.value( QStringLiteral( "reason" ) ).toString(), QStringLiteral( "time_type_unknown" ) );
      }
    }
    QVERIFY( !twtInputRef.isEmpty() );
  }

  // 实际覆盖：同一 asset 上额外 unresolved 的 seismic_volume 链接经游标分页返回
  // （不自动仲裁/不默认选择），catalog 变更后旧游标被判 stale_cursor。
  void unresolvedVolumeLinkPagedAndStaleCursorRejected()
  {
    SeismicProjectFixture fix;
    QVERIFY2( fix.init(), qPrintable( fix.error ) );
    const std::vector<float> trace( 32, 0.25f );
    QVERIFY2( fix.importSegy( QStringLiteral( "multi.sgy" ), makeSegy( 32, 2.0, 0.0, { trace, trace } ) ),
              qPrintable( fix.error ) );

    // Add a second seismic_survey + link on the same asset pointing to a second volume or test cursor paging
    const auto assets = fix.catalog.assets();
    QCOMPARE( assets.size(), 1 );
    const QString assetId = assets.first().id;
    const QString versionId = fix.catalog.currentVersion( assetId ).id;

    // Import a second SEG-Y into Data_service, then explicitly link survey-2 onto assetId to test multi-volume discovery
    QVERIFY2( fix.importSegy( QStringLiteral( "multi2.sgy" ), makeSegy( 32, 2.0, 0.0, { trace, trace, trace } ) ),
              qPrintable( fix.error ) );
    const auto surveys = fix.catalog.entities( QStringLiteral( "seismic_survey" ) );
    QCOMPARE( surveys.size(), 2 );
    // Add unresolved link and check paging with page_size=1
    EntityAssetLink extraLink;
    extraLink.assetId = assetId;
    extraLink.entityId = surveys.at( 1 ).id;
    extraLink.entityType = QStringLiteral( "seismic_survey" );
    extraLink.role = QStringLiteral( "seismic_volume" );
    extraLink.unresolved = true;
    QVERIFY( fix.catalog.addLink( extraLink, &fix.error ) );
    QVERIFY2( fix.bindHost(), qPrintable( fix.error ) );

    const ToolResult p1 = callTool(
        fix.controller->toolRunner(), QStringLiteral( "p1" ), QString::fromLatin1( kInputsTool ),
        QJsonObject{ { QStringLiteral( "asset_id" ), assetId },
                     { QStringLiteral( "version_id" ), versionId },
                     { QStringLiteral( "page_size" ), 1 } } );
    QVERIFY2( p1.ok, qPrintable( p1.raw ) );
    QVERIFY( p1.payload.value( QStringLiteral( "page" ) ).toObject().value( QStringLiteral( "has_more" ) ).toBool() );
    const QString cursor = p1.payload.value( QStringLiteral( "page" ) ).toObject().value( QStringLiteral( "next_cursor" ) ).toString();
    QVERIFY( !cursor.isEmpty() );

    const ToolResult p2 = callTool(
        fix.controller->toolRunner(), QStringLiteral( "p2" ), QString::fromLatin1( kInputsTool ),
        QJsonObject{ { QStringLiteral( "asset_id" ), assetId },
                     { QStringLiteral( "version_id" ), versionId },
                     { QStringLiteral( "page_size" ), 1 },
                     { QStringLiteral( "cursor" ), cursor } } );
    QVERIFY2( p2.ok, qPrintable( p2.raw ) );
    const QJsonObject c2 = p2.payload.value( QStringLiteral( "candidates" ) ).toArray().first().toObject();
    QVERIFY( !c2.value( QStringLiteral( "supported" ) ).toBool() );
    QCOMPARE( c2.value( QStringLiteral( "reason" ) ).toString(), QStringLiteral( "unresolved_link" ) );

    // Mutate catalog -> old cursor becomes stale_cursor
    CatalogAsset dummy;
    dummy.id = fix.catalog.nextAssetId();
    dummy.type = QStringLiteral( "document" );
    QVERIFY( fix.catalog.addAsset( dummy, &fix.error ) );
    const ToolResult stale = callTool(
        fix.controller->toolRunner(), QStringLiteral( "p3" ), QString::fromLatin1( kInputsTool ),
        QJsonObject{ { QStringLiteral( "asset_id" ), assetId },
                     { QStringLiteral( "version_id" ), versionId },
                     { QStringLiteral( "cursor" ), cursor } } );
    QVERIFY( !stale.ok );
    QCOMPARE( stale.payload.value( QStringLiteral( "code" ) ).toString(), QStringLiteral( "stale_cursor" ) );
  }

  // 实际覆盖：Inf 迹线在 prepare 阶段被拒；快照末尾篡改被 verify 拒绝。
  void materializationRejectsInfAndDetectsSnapshotTamper()
  {
    SeismicProjectFixture fix;
    QVERIFY2( fix.init(), qPrintable( fix.error ) );
    std::vector<float> badTrace( 32, 1.0f );
    badTrace[10] = std::numeric_limits<float>::infinity();
    std::vector<float> goodTrace( 32, 1.0f );
    QVERIFY2( fix.importSegy( QStringLiteral( "inf.sgy" ), makeSegy( 32, 2.0, 0.0, { goodTrace, badTrace } ) ),
              qPrintable( fix.error ) );
    QVERIFY2( fix.bindHost(), qPrintable( fix.error ) );

    const QString assetId = fix.catalog.assets().first().id;
    const QString versionId = fix.catalog.currentVersion( assetId ).id;
    const ToolResult inp = callTool(
        fix.controller->toolRunner(), QStringLiteral( "inp" ), QString::fromLatin1( kInputsTool ),
        QJsonObject{ { QStringLiteral( "asset_id" ), assetId }, { QStringLiteral( "version_id" ), versionId } } );
    QVERIFY( inp.ok );
    const QJsonObject inputRef = inp.payload.value( QStringLiteral( "candidates" ) ).toArray().first().toObject().value( QStringLiteral( "input_ref" ) ).toObject();

    const ToolResult prepInf = callTool(
        fix.controller->toolRunner(), QStringLiteral( "prep-inf" ), QString::fromLatin1( kComputeTool ),
        QJsonObject{ { QStringLiteral( "client_request_id" ), QStringLiteral( "r-inf" ) },
                     { QStringLiteral( "publish_intent" ), QStringLiteral( "prepare" ) },
                     { QStringLiteral( "inputs" ),
                       QJsonObject{ { QStringLiteral( "input_ref" ), inputRef },
                                    { QStringLiteral( "trace_index" ), 1 } } },
                     { QStringLiteral( "parameters" ),
                       QJsonObject{ { QStringLiteral( "METHOD" ), QStringLiteral( "bandlimited" ) },
                                    { QStringLiteral( "WAVELET_TYPE" ), QStringLiteral( "ricker" ) },
                                    { QStringLiteral( "WAVELET_FREQ_HZ" ), 30.0 },
                                    { QStringLiteral( "WAVELET_LENGTH_MS" ), 32.0 },
                                    { QStringLiteral( "AMPLITUDE_SCALE" ), 10.0 } } } } );
    QVERIFY2( prepInf.ok, qPrintable( prepInf.raw ) );
    QCOMPARE( prepInf.payload.value( QStringLiteral( "frozen" ) ).toObject().value( QStringLiteral( "missing_count" ) ).toInt(),
              1 );

    // Direct materialization of valid trace -> tamper snapshot -> verify fails
    const auto ver = fix.catalog.versionById( versionId );
    const auto source = fix.session.sourceForVersion( versionId );
    InversionRequest req;
    QCOMPARE( decodeInversionRequest(
                  QJsonObject{ { QStringLiteral( "client_request_id" ), QStringLiteral( "r-ok" ) },
                               { QStringLiteral( "publish_intent" ), QStringLiteral( "prepare" ) },
                               { QStringLiteral( "inputs" ),
                                 QJsonObject{ { QStringLiteral( "input_ref" ), inputRef },
                                              { QStringLiteral( "trace_index" ), 0 } } },
                               { QStringLiteral( "parameters" ),
                                 QJsonObject{ { QStringLiteral( "METHOD" ), QStringLiteral( "bandlimited" ) },
                                              { QStringLiteral( "WAVELET_TYPE" ), QStringLiteral( "ricker" ) },
                                              { QStringLiteral( "WAVELET_FREQ_HZ" ), 30.0 },
                                              { QStringLiteral( "WAVELET_LENGTH_MS" ), 32.0 },
                                              { QStringLiteral( "AMPLITUDE_SCALE" ), 10.0 } } } },
                  &req ),
              QString() );
    TraceInversionPlan plan;
    QCOMPARE( finalizeInversionPlan( req, &plan ), QString() );
    QCOMPARE( materializeTraceInversionPlan( source.modelDirectory, fix.project, source, &plan,
                                             BudgetCallbacks{}, {} ),
              QString() );
    QCOMPARE( verifyTraceInversionSnapshot( fix.project, plan ), QString() );

    const QString snapAbs = QDir( fix.project ).filePath( plan.snapshotPath );
    QFile f( snapAbs );
    QVERIFY( f.open( QIODevice::ReadWrite ) );
    f.seek( f.size() - 4 );
    f.write( "XXXX", 4 );
    f.close();
    QCOMPARE( verifyTraceInversionSnapshot( fix.project, plan ), QStringLiteral( "trace_inversion_snapshot_invalid" ) );
  }
};

int main( int argc, char **argv )
{
  TestK1TraceInversionInputs test;
  return k1_fixture::runHostTest( &test, argc, argv );
}
#include "tst_k1_trace_inversion_inputs.moc"

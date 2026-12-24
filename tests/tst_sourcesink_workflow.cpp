#include <QtTest>

#include "catalog/datacatalog.h"
#include "catalog/frameworkstore.h"
#include "domain/sequenceframework.h"
#include "catalog/sourcesinkstore.h"
#include "workflow/sourcesinkworkflow.h"

#include <QDir>
#include <QFileInfo>
#include <QTemporaryDir>

class TstSourceSinkWorkflow : public QObject
{
  Q_OBJECT
  private slots:
    void requiresFrameworkAndSupportsWorkingCopyCommitPublishExportAndReadOnlyGate()
    {
      QTemporaryDir tmp;
      QVERIFY( tmp.isValid() );
      const QString projDir = tmp.path();

      DataCatalog cat;
      QVERIFY( cat.open( projDir ) );

      SourceSink::SourceSinkWorkflow wf;
      wf.setAutoSyncLayers( false );
      wf.bindProject( &cat, projDir );

      // 1. No framework -> refused with prompt
      QVERIFY( !wf.hasFramework() );
      const auto noFwRes = wf.createOrOpenForUnit( QStringLiteral( "sfu-2" ) );
      QVERIFY( !noFwRes.hasValue() );
      QVERIFY( noFwRes.message().contains( QStringLiteral( "地层格架" ) ) );

      // 2. Create SequenceFramework
      SequenceFramework::Framework fw;
      fw.name = QStringLiteral( "默认格架" );
      SequenceFramework::FrameworkUnit sq;
      sq.id = QStringLiteral( "sfu-1" );
      sq.name = QStringLiteral( "SQ1" );
      sq.level = SequenceFramework::UnitLevel::Sequence;
      sq.topBoundary = QStringLiteral( "T1" );
      sq.baseBoundary = QStringLiteral( "T3" );
      SequenceFramework::FrameworkUnit hst;
      hst.id = QStringLiteral( "sfu-2" );
      hst.parentId = QStringLiteral( "sfu-1" );
      hst.name = QStringLiteral( "HST" );
      hst.level = SequenceFramework::UnitLevel::SystemsTract;
      hst.topBoundary = QStringLiteral( "T1" );
      hst.baseBoundary = QStringLiteral( "T2" );
      fw.units = { sq, hst };

      QString err;
      SequenceFramework::FrameworkStore fwStore( &cat, projDir );
      QVERIFY2( fwStore.save( fw, &err ), qPrintable( err ) );
      QVERIFY( wf.hasFramework() );
      QCOMPARE( wf.availableUnits().size(), 1 );
      QCOMPARE( wf.availableUnits()[0].id, QStringLiteral( "sfu-2" ) );

      // 3. Create for unit sfu-2 -> immediately registers catalog asset + working copy
      const auto createRes = wf.createOrOpenForUnit( QStringLiteral( "sfu-2" ) );
      QVERIFY2( createRes.hasValue(), qPrintable( createRes.message() ) );
      QVERIFY( wf.hasActiveDocument() );
      QVERIFY( !wf.activeAssetId().isEmpty() );
      QCOMPARE( cat.assetById( wf.activeAssetId() ).type, QStringLiteral( "source_sink_system" ) );
      QVERIFY( QFileInfo::exists( wf.activeWorkingCopyPath() ) );
      QVERIFY( !wf.isDirty() );

      // 4. Draw source (Point + azimuthDeg attribute), update azimuth (same attribute), draw sink (Polygon)
      const auto srcRes = wf.addSource( QPointF( 500.0, 900.0 ), 120.0, QStringLiteral( "西北物源" ) );
      QVERIFY2( srcRes.hasValue(), qPrintable( srcRes.message() ) );
      const QString srcId = srcRes.value();
      QCOMPARE( wf.document().sources.size(), 1 );
      QCOMPARE( wf.document().sources[0].azimuthDeg, 120.0 );

      const auto azRes = wf.updateSourceAzimuth( srcId, 165.5 );
      QVERIFY2( azRes.hasValue(), qPrintable( azRes.message() ) );
      QCOMPARE( wf.document().sources[0].azimuthDeg, 165.5 );

      const auto snkRes = wf.addSink( QPolygonF{ { 600, 400 }, { 900, 400 }, { 900, 700 }, { 600, 700 } },
                                      QStringLiteral( "中央汇" ) );
      QVERIFY2( snkRes.hasValue(), qPrintable( snkRes.message() ) );
      QCOMPARE( wf.document().sinks.size(), 1 );

      // 4b. Uncommitted edits in working copy survive reopening via openAsset and createOrOpenForUnit
      QVERIFY( wf.isDirty() );
      {
        SourceSink::SourceSinkWorkflow wfReopen;
        wfReopen.setAutoSyncLayers( false );
        wfReopen.bindProject( &cat, projDir );
        const auto reOpenRes = wfReopen.openAsset( wf.activeAssetId() );
        QVERIFY2( reOpenRes.hasValue(), qPrintable( reOpenRes.message() ) );
        QCOMPARE( wfReopen.document().sources.size(), 1 );
        QCOMPARE( wfReopen.document().sources[0].azimuthDeg, 165.5 );
        QCOMPARE( wfReopen.document().sinks.size(), 1 );
        QVERIFY( wfReopen.isDirty() );
      }
      {
        SourceSink::SourceSinkWorkflow wfReopenUnit;
        wfReopenUnit.setAutoSyncLayers( false );
        wfReopenUnit.bindProject( &cat, projDir );
        const auto reUnitRes = wfReopenUnit.createOrOpenForUnit( QStringLiteral( "sfu-2" ) );
        QVERIFY2( reUnitRes.hasValue(), qPrintable( reUnitRes.message() ) );
        QCOMPARE( wfReopenUnit.document().sources.size(), 1 );
        QCOMPARE( wfReopenUnit.document().sinks.size(), 1 );
        QVERIFY( wfReopenUnit.isDirty() );
      }

      // 5. Commit version (DERIVED)
      const auto commitRes = wf.commitVersion();
      QVERIFY2( commitRes.hasValue(), qPrintable( commitRes.message() ) );
      const QString assetId = commitRes.value().assetId;
      QVERIFY( !assetId.isEmpty() );
      QVERIFY( !wf.isDirty() );
      QCOMPARE( cat.currentVersion( assetId ).stage, QStringLiteral( "DERIVED" ) );

      // 6. Publish version (OUTPUT + map_exports)
      const auto pubRes = wf.publishVersion( true );
      QVERIFY2( pubRes.hasValue(), qPrintable( pubRes.message() ) );
      const CatalogVersion pubVer = cat.currentVersion( pubRes.value().assetId );
      QVERIFY( !pubVer.extra.value( QStringLiteral( "map_exports" ) ).toList().isEmpty() );
      const QVariantMap firstExport = pubVer.extra.value( QStringLiteral( "map_exports" ) ).toList().first().toMap();
      QCOMPARE( firstExport.value( QStringLiteral( "context" ) ).toMap().value( QStringLiteral( "horizon" ) ).toString(),
                QStringLiteral( "T1" ) );
      QCOMPARE( pubVer.stage, QStringLiteral( "OUTPUT" ) );
      QVERIFY( !pubVer.extra.value( QStringLiteral( "map_exports" ) ).toList().isEmpty() );

      // 7. Export vector (GeoJSON)
      const QString gjPath = QDir( projDir ).filePath( QStringLiteral( "export_ss.geojson" ) );
      const auto expRes = wf.exportVector( gjPath, QStringLiteral( "geojson" ) );
      QVERIFY2( expRes.hasValue(), qPrintable( expRes.message() ) );
      QVERIFY( QFileInfo::exists( gjPath ) );

      // 8. Read-only gate refuses edits and commits
      wf.setReadOnly( true );
      const auto roAdd = wf.addSource( QPointF( 1, 2 ), 45.0 );
      QVERIFY( !roAdd.hasValue() );
      QVERIFY( roAdd.message().contains( QStringLiteral( "只读" ) ) );
      QVERIFY( !wf.updateSourceAzimuth( srcId, 10.0 ).hasValue() );
      QVERIFY( !wf.commitVersion().hasValue() );
    }

    void orphanedWorkingCopyIsRecoveredInsteadOfOverwritten()
    {
      QTemporaryDir tmp;
      QVERIFY( tmp.isValid() );
      const QString projDir = tmp.path();

      DataCatalog cat;
      QVERIFY( cat.open( projDir ) );

      SequenceFramework::Framework fw;
      fw.name = QStringLiteral( "默认格架" );
      SequenceFramework::FrameworkUnit u;
      u.id = QStringLiteral( "sfu-draft" );
      u.name = QStringLiteral( "SQ2" );
      u.level = SequenceFramework::UnitLevel::Sequence;
      u.topBoundary = QStringLiteral( "T2" );
      u.baseBoundary = QStringLiteral( "T3" );
      fw.units = { u };

      QString err;
      SequenceFramework::FrameworkStore fwStore( &cat, projDir );
      QVERIFY2( fwStore.save( fw, &err ), qPrintable( err ) );

      // Pre-create an uncommitted working copy on disk with no catalog asset yet
      SourceSink::SourceSinkStore store( &cat, projDir );
      const QString workingPath = store.workingCopyPath( u.id );
      SourceSink::SystemDocument draft;
      draft.title = QStringLiteral( "SQ2 源汇系统" );
      draft.crsWkt = DataCatalog::localGridCrsWkt();
      draft.binding.unitId = u.id;
      draft.binding.unitPath = QStringLiteral( "SQ2" );
      SourceSink::SourceFeature s;
      s.id = QStringLiteral( "src-1" );
      s.name = QStringLiteral( "草稿源" );
      s.point = QPointF( 123.0, 456.0 );
      s.azimuthDeg = 77.5;
      draft.sources.append( s );
      QVERIFY2( SourceSink::SourceSinkStore::writeGpkg( workingPath, draft ).hasValue(),
                "pre-existing draft write failed" );

      // createOrOpenForUnit must recover the draft rather than overwrite it with an empty document
      SourceSink::SourceSinkWorkflow wf;
      wf.setAutoSyncLayers( false );
      wf.bindProject( &cat, projDir );
      const auto res = wf.createOrOpenForUnit( u.id );
      QVERIFY2( res.hasValue(), qPrintable( res.message() ) );
      QVERIFY( !wf.activeAssetId().isEmpty() );
      QCOMPARE( wf.document().sources.size(), 1 );
      QCOMPARE( wf.document().sources[0].name, QStringLiteral( "草稿源" ) );
      QCOMPARE( wf.document().sources[0].azimuthDeg, 77.5 );
    }

    void seismicMarkerImportStaleTrackingAndOneClickRealign()
    {
      QTemporaryDir tmp;
      QVERIFY( tmp.isValid() );
      const QString projDir = tmp.path();
      DataCatalog cat;
      QVERIFY( cat.open( projDir ) );

      SequenceFramework::Framework fw;
      fw.name = QStringLiteral( "主格架" );
      SequenceFramework::FrameworkUnit u;
      u.id = QStringLiteral( "sfu-mk" );
      u.name = QStringLiteral( "SQ1" );
      u.level = SequenceFramework::UnitLevel::Sequence;
      u.topBoundary = QStringLiteral( "T1" );
      u.baseBoundary = QStringLiteral( "T2" );
      fw.units = { u };
      QString err;
      SequenceFramework::FrameworkStore fwStore( &cat, projDir );
      QVERIFY2( fwStore.save( fw, &err ), qPrintable( err ) );

      SourceSink::SourceSinkWorkflow wf;
      wf.setAutoSyncLayers( false );
      wf.bindProject( &cat, projDir );
      QVERIFY2( wf.createOrOpenForUnit( u.id ).hasValue(), "create" );

      SourceSink::SeismicMarkerSeed m1;
      m1.sectionId = QStringLiteral( "sec-1" );
      m1.sectionTitle = QStringLiteral( "IL-100" );
      m1.markerId = QStringLiteral( "mk-1" );
      m1.markerLabel = QStringLiteral( "高点1" );
      m1.mapPoint = QPointF( 100.0, 200.0 );
      m1.twtMs = 1200.0;
      m1.depthM = 1800.0;
      m1.horizonName = QStringLiteral( "T1" );

      SourceSink::SeismicMarkerSeed m2 = m1;
      m2.markerId = QStringLiteral( "mk-2" );
      m2.markerLabel = QStringLiteral( "高点2" );
      m2.mapPoint = QPointF( 300.0, 400.0 );

      const auto singleRes = wf.addSourceFromSeismicMarker( m1, 90.0 );
      QVERIFY2( singleRes.hasValue(), qPrintable( singleRes.message() ) );
      const QString src1Id = singleRes.value();

      // Batch import skips already-linked m1 and adds m2
      const auto batchRes = wf.addSourcesFromSeismicMarkers( { m1, m2 }, 45.0, true );
      QVERIFY2( batchRes.hasValue(), qPrintable( batchRes.message() ) );
      QCOMPARE( batchRes.value().size(), 1 );
      QCOMPARE( wf.document().sources.size(), 2 );

      // Jump signal emits sectionId/markerId/twtMs
      QSignalSpy jumpSpy( &wf, &SourceSink::SourceSinkWorkflow::originJumpRequested );
      QVERIFY( wf.requestJumpToSourceOrigin( src1Id ).hasValue() );
      QCOMPARE( jumpSpy.count(), 1 );
      QCOMPARE( jumpSpy.first().at( 0 ).toString(), QStringLiteral( "sec-1" ) );
      QCOMPARE( jumpSpy.first().at( 1 ).toString(), QStringLiteral( "mk-1" ) );
      QCOMPARE( jumpSpy.first().at( 3 ).toDouble(), 1200.0 );

      // Move m1 upstream -> refresh marks originStale without overwriting point
      SourceSink::SeismicMarkerSeed m1Moved = m1;
      m1Moved.mapPoint = QPointF( 160.0, 240.0 );
      const auto lookupMoved = [&]( const QString &secId, const QString &mkId )
          -> std::optional<SourceSink::SeismicMarkerSeed> {
        if ( secId == QLatin1String( "sec-1" ) && mkId == QLatin1String( "mk-1" ) ) return m1Moved;
        if ( secId == QLatin1String( "sec-1" ) && mkId == QLatin1String( "mk-2" ) ) return m2;
        return std::nullopt;
      };
      QCOMPARE( wf.refreshOriginStaleStates( lookupMoved ), 1 );
      QCOMPARE( wf.document().sources[0].point, QPointF( 100.0, 200.0 ) );
      QVERIFY( wf.document().sources[0].origin.originStale );
      QCOMPARE( wf.document().sources[0].origin.staleReason, QStringLiteral( "marker_moved" ) );

      // Delete m1 upstream -> staleReason becomes marker_deleted
      const auto lookupDeleted = [&]( const QString &secId, const QString &mkId )
          -> std::optional<SourceSink::SeismicMarkerSeed> {
        if ( secId == QLatin1String( "sec-1" ) && mkId == QLatin1String( "mk-2" ) ) return m2;
        return std::nullopt;
      };
      QCOMPARE( wf.refreshOriginStaleStates( lookupDeleted ), 1 );
      QCOMPARE( wf.document().sources[0].origin.staleReason, QStringLiteral( "marker_deleted" ) );

      // Realign updates point and clears originStale
      QVERIFY2( wf.realignSourceToOrigin( src1Id, lookupMoved ).hasValue(), "realign" );
      QCOMPARE( wf.document().sources[0].point, QPointF( 160.0, 240.0 ) );
      QVERIFY( !wf.document().sources[0].origin.originStale );
      QVERIFY( wf.document().sources[0].origin.staleReason.isEmpty() );
    }
};

QTEST_MAIN( TstSourceSinkWorkflow )
#include "tst_sourcesink_workflow.moc"

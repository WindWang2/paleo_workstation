#include <QtTest>

#include "catalog/datacatalog.h"
#include "catalog/frameworkstore.h"
#include "domain/sequenceframework.h"
#include "catalog/sourcesinkstore.h"
#include "qgis/sourcesinkfaciesimport.h"
#include "workflow/sourcesinkworkflow.h"

#include <gdal.h>
#include <ogr_api.h>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSignalSpy>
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

    void legacyV2WorkingCopyUpgradesOnOpenAndSupportsMultiPolygonCommit()
    {
      QTemporaryDir tmp;
      QVERIFY( tmp.isValid() );
      const QString projDir = tmp.path();
      DataCatalog cat;
      QVERIFY( cat.open( projDir ) );

      SequenceFramework::Framework fw;
      fw.name = QStringLiteral( "默认格架" );
      SequenceFramework::FrameworkUnit u;
      u.id = QStringLiteral( "sfu-v2" );
      u.name = QStringLiteral( "D61" );
      u.level = SequenceFramework::UnitLevel::Sequence;
      fw.units = { u };
      SequenceFramework::FrameworkStore fwStore( &cat, projDir );
      QString err;
      QVERIFY2( fwStore.save( fw, &err ), qPrintable( err ) );

      // Seed a v2 asset + legacy wkbPolygon working copy on disk
      SourceSink::SourceSinkStore store( &cat, projDir );
      SourceSink::SystemDocument seed;
      seed.title = QStringLiteral( "D61 源汇" );
      seed.crsWkt = DataCatalog::localGridCrsWkt();
      seed.binding.unitId = u.id;
      seed.binding.unitPath = QStringLiteral( "D61" );
      const auto saveRes = store.saveVersion( QString(), seed, QStringLiteral( "DERIVED" ) );
      QVERIFY2( saveRes.hasValue(), qPrintable( saveRes.message() ) );

      const QString workingPath = store.workingCopyPath( u.id );
      QDir().mkpath( QFileInfo( workingPath ).absolutePath() );
      GDALDriverH drv = GDALGetDriverByName( "GPKG" );
      GDALDatasetH ds = GDALCreate( drv, workingPath.toUtf8().constData(), 0, 0, 0, GDT_Unknown, nullptr );
      QVERIFY( ds != nullptr );
      OGRLayerH snkL = GDALDatasetCreateLayer( ds, "sinks", nullptr, wkbPolygon, nullptr );
      for ( const char *fn : { "feature_id", "name", "link_id", "note", "fill_hex", "stroke_hex" } )
      {
        OGRFieldDefnH fd = OGR_Fld_Create( fn, OFTString );
        QVERIFY( OGR_L_CreateField( snkL, fd, TRUE ) == OGRERR_NONE );
        OGR_Fld_Destroy( fd );
      }
      OGRFeatureH f = OGR_F_Create( OGR_L_GetLayerDefn( snkL ) );
      OGR_F_SetFieldString( f, OGR_F_GetFieldIndex( f, "feature_id" ), "snk-1" );
      OGR_F_SetFieldString( f, OGR_F_GetFieldIndex( f, "name" ), "旧汇" );
      OGRGeometryH poly = OGR_G_CreateGeometry( wkbPolygon );
      OGRGeometryH ext = OGR_G_CreateGeometry( wkbLinearRing );
      for ( const QPointF &pt : QVector<QPointF>{ { 0, 0 }, { 100, 0 }, { 100, 100 }, { 0, 100 }, { 0, 0 } } )
        OGR_G_AddPoint_2D( ext, pt.x(), pt.y() );
      OGR_G_AddGeometryDirectly( poly, ext );
      OGR_F_SetGeometryDirectly( f, poly );
      QVERIFY( OGR_L_CreateFeature( snkL, f ) == OGRERR_NONE );
      OGR_F_Destroy( f );
      GDALClose( ds );
      QVERIFY( SourceSink::SourceSinkStore::needsWorkingCopyUpgrade( workingPath ) );

      SourceSink::SourceSinkWorkflow wf;
      wf.setAutoSyncLayers( false );
      wf.bindProject( &cat, projDir );
      QVERIFY2( wf.openAsset( saveRes.value().assetId ).hasValue(), "openAsset upgrades v2" );
      QVERIFY( !SourceSink::SourceSinkStore::needsWorkingCopyUpgrade( workingPath ) );

      // Add a multi-part sink with hole and commit
      SourceSink::SinkPolygonPart p1;
      p1.exterior = QPolygonF{ { 200, 0 }, { 300, 0 }, { 300, 100 }, { 200, 100 } };
      p1.holes = { QPolygonF{ { 220, 20 }, { 250, 20 }, { 250, 50 }, { 220, 50 } } };
      QVERIFY2( wf.addSinkParts( { p1 }, QStringLiteral( "新多孔汇" ) ).hasValue(), "addSinkParts" );
      QVERIFY2( wf.commitVersion().hasValue(), "commitVersion" );

      SourceSink::SourceSinkWorkflow wf2;
      wf2.setAutoSyncLayers( false );
      wf2.bindProject( &cat, projDir );
      QVERIFY2( wf2.openAsset( saveRes.value().assetId ).hasValue(), "reopen" );
      QCOMPARE( wf2.document().sinks.size(), 2 );
      QCOMPARE( wf2.document().sinks[1].parts[0].holes.size(), 1 );
    }

    void faciesOriginMarksStaleOnNewMapVersionWithoutMutatingGeometry()
    {
      QTemporaryDir tmp;
      QVERIFY( tmp.isValid() );
      const QString projDir = tmp.path();
      DataCatalog cat;
      QVERIFY( cat.open( projDir ) );

      SequenceFramework::Framework fw;
      fw.name = QStringLiteral( "默认格架" );
      SequenceFramework::FrameworkUnit u;
      u.id = QStringLiteral( "sfu-st" );
      u.name = QStringLiteral( "D61" );
      u.level = SequenceFramework::UnitLevel::Sequence;
      fw.units = { u };
      SequenceFramework::FrameworkStore fwStore( &cat, projDir );
      QString err;
      QVERIFY2( fwStore.save( fw, &err ), qPrintable( err ) );

      CatalogAsset mapAsset;
      mapAsset.id = QStringLiteral( "map-d61" );
      mapAsset.type = QStringLiteral( "paleogeographic_map" );
      mapAsset.format = QStringLiteral( "gpkg" );
      mapAsset.displayName = QStringLiteral( "D61相图" );
      QVERIFY( cat.addAsset( mapAsset ) );
      CatalogVersion v1;
      v1.id = QStringLiteral( "mv-1" );
      v1.assetId = mapAsset.id;
      v1.stage = QStringLiteral( "DERIVED" );
      v1.versionNumber = 1;
      QVERIFY( cat.addVersion( v1 ) );

      SourceSink::SourceSinkWorkflow wf;
      wf.setAutoSyncLayers( false );
      wf.bindProject( &cat, projDir );
      QVERIFY2( wf.createOrOpenForUnit( u.id ).hasValue(), "create" );

      SourceSink::SinkPolygonPart p1;
      p1.exterior = QPolygonF{ { 0, 0 }, { 100, 0 }, { 100, 100 }, { 0, 100 } };
      p1.holes = { QPolygonF{ { 20, 20 }, { 40, 20 }, { 40, 40 }, { 20, 40 } } };
      SourceSink::SinkOriginProvenance origin;
      origin.kind = SourceSink::SinkOriginKind::PaleogeographicMap;
      origin.mapAssetId = mapAsset.id;
      origin.mapTitle = mapAsset.displayName;
      origin.mapVersionId = v1.id;
      origin.featureUid = QStringLiteral( "f-1" );
      origin.faciesCode = QStringLiteral( "201" );
      QVERIFY2( wf.addSinkParts( { p1 }, QStringLiteral( "分流河道" ), origin ).hasValue(), "addSinkParts" );
      QVERIFY( !wf.document().sinks[0].origin.originStale );

      // Adding v2 triggers DataCatalog::changed -> marks sink stale without mutating geometry
      CatalogVersion v2;
      v2.id = QStringLiteral( "mv-2" );
      v2.assetId = mapAsset.id;
      v2.stage = QStringLiteral( "DERIVED" );
      v2.versionNumber = 2;
      v2.parentVersionIds = { v1.id };
      QVERIFY( cat.addVersion( v2 ) );

      QVERIFY( wf.document().sinks[0].origin.originStale );
      QCOMPARE( wf.document().sinks[0].origin.staleReason, QStringLiteral( "version_updated" ) );
      QCOMPARE( wf.document().sinks[0].parts.size(), 1 );
      QCOMPARE( wf.document().sinks[0].parts[0].holes.size(), 1 );
      QCOMPARE( wf.document().sinks[0].parts[0].exterior.first(), QPointF( 0, 0 ) );
    }

    void stratigraphicUnitLifecycleAndCrossStratumSinkGuard()
    {
      QTemporaryDir tmp;
      QVERIFY( tmp.isValid() );
      const QString projDir = tmp.path();
      DataCatalog cat;
      QVERIFY( cat.open( projDir ) );

      // 无 SequenceFramework，直接按一级 / 二级地震层段创建源汇系统。
      paleo::strat::UnitSelection l1;
      l1.schemeId = QStringLiteral( "sch-hy" );
      l1.revision = QStringLiteral( "rev-1" );
      l1.intervalId = QStringLiteral( "int-70-72" );
      l1.topBoundary = QStringLiteral( "T70" );
      l1.bottomBoundary = QStringLiteral( "T72" );
      l1.displayName = QStringLiteral( "T70–T72" );

      paleo::strat::UnitSelection l2a = l1;
      l2a.secondaryTop = QStringLiteral( "(70-72)1_charisma" );
      l2a.secondaryBottom = QStringLiteral( "(70-72)7_charisma" );
      l2a.displayName = QStringLiteral( "(70-72)1–(70-72)7" );

      paleo::strat::UnitSelection l2b = l1;
      l2b.secondaryTop = QStringLiteral( "(70-72)7_charisma" );
      l2b.secondaryBottom = QStringLiteral( "(70-72)4_charisma" );
      l2b.displayName = QStringLiteral( "(70-72)7–(70-72)4" );

      SourceSink::SourceSinkWorkflow wf;
      wf.setAutoSyncLayers( false );
      wf.bindProject( &cat, projDir );
      QVERIFY2( wf.createOrOpenForStratigraphicUnit( l1 ).hasValue(), "create L1" );
      const QString l1Asset = wf.activeAssetId();
      QCOMPARE( wf.document().binding.stratLevel, 1 );
      QVERIFY( !wf.document().binding.stale );

      QVERIFY2( wf.createOrOpenForStratigraphicUnit( l2a ).hasValue(), "create L2a" );
      const QString l2aAsset = wf.activeAssetId();
      QVERIFY( l2aAsset != l1Asset );
      QCOMPARE( wf.document().binding.stratLevel, 2 );
      QCOMPARE( wf.document().binding.unitPath, QStringLiteral( "T70–T72 / (70-72)1–(70-72)7" ) );

      // 重新打开后不因缺少 SequenceFramework 误标 stale。
      SourceSink::SourceSinkStore store( &cat, projDir );
      const auto loaded = store.load( l2aAsset );
      QVERIFY2( loaded.hasValue(), qPrintable( loaded.message() ) );
      QVERIFY( !loaded.value().binding.stale );
      QVERIFY( loaded.value().binding.isSecondaryStratUnit() );

      // 取汇兼容性：同层段放行，一级/兄弟二级跨层段拒绝。
      SourceSink::SelectedFaciesSinkSeed sameSeed;
      sameSeed.sourceUnit = l2a;
      sameSeed.sourceHorizon = paleo::strat::analysisLayerKey( l2a );
      QVERIFY( SourceSink::SourceSinkWorkflow::checkFaciesSinkUnitCompatibility(
                   wf.document(), sameSeed ).hasValue() );

      SourceSink::SelectedFaciesSinkSeed l1Seed;
      l1Seed.sourceUnit = l1;
      l1Seed.sourceHorizon = paleo::strat::analysisLayerKey( l1 );
      QVERIFY( !SourceSink::SourceSinkWorkflow::checkFaciesSinkUnitCompatibility(
                    wf.document(), l1Seed ).hasValue() );

      SourceSink::SelectedFaciesSinkSeed siblingSeed;
      siblingSeed.sourceUnit = l2b;
      siblingSeed.sourceHorizon = paleo::strat::analysisLayerKey( l2b );
      QVERIFY( !SourceSink::SourceSinkWorkflow::checkFaciesSinkUnitCompatibility(
                    wf.document(), siblingSeed ).hasValue() );
    }

    void updateSourcePositionRollsBackOnPersistFailure()
    {
      QTemporaryDir tmp;
      QVERIFY( tmp.isValid() );
      const QString projDir = tmp.path();
      DataCatalog cat;
      QVERIFY( cat.open( projDir ) );

      SequenceFramework::Framework fw;
      fw.name = QStringLiteral( "默认格架" );
      SequenceFramework::FrameworkUnit u;
      u.id = QStringLiteral( "sfu-pos" );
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
      const auto srcRes = wf.addSource( QPointF( 500.0, 900.0 ), 120.0, QStringLiteral( "源点" ) );
      QVERIFY2( srcRes.hasValue(), qPrintable( srcRes.message() ) );
      const QString srcId = srcRes.value();
      const QPointF original = wf.document().sources[0].point;

      // 目标路径被目录占位，原子替换必失败：工作副本持久化失败不得留下半改内存坐标。
      QVERIFY( QFile::remove( wf.activeWorkingCopyPath() ) );
      QVERIFY( QDir().mkpath( wf.activeWorkingCopyPath() ) );
      QSignalSpy changed( &wf, &SourceSink::SourceSinkWorkflow::documentChanged );
      const auto moveRes = wf.updateSourcePosition( srcId, QPointF( 700.0, 800.0 ) );
      QVERIFY( !moveRes.hasValue() );
      QCOMPARE( wf.document().sources[0].point, original );
      QCOMPARE( changed.count(), 0 );
    }
};

QTEST_MAIN( TstSourceSinkWorkflow )
#include "tst_sourcesink_workflow.moc"

#include <QtTest>

#include "catalog/datacatalog.h"
#include "catalog/frameworkstore.h"
#include "catalog/sourcesinkstore.h"
#include "domain/sequenceframework.h"

#include <gdal.h>
#include <ogr_api.h>

#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTemporaryDir>

class TstSourceSinkStore : public QObject
{
  Q_OBJECT
  private slots:
    void managedGpkgAndProjectSaveReloadRoundTrip()
    {
      QTemporaryDir tmp;
      QVERIFY( tmp.isValid() );
      const QString projDir = tmp.path();

      // 1. Create catalog & sequence framework
      DataCatalog cat;
      QVERIFY( cat.open( projDir ) );

      SequenceFramework::Framework fw;
      fw.name = QStringLiteral( "主格架" );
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

      SequenceFramework::FrameworkStore fwStore( &cat, projDir );
      QString err;
      QVERIFY2( fwStore.save( fw, &err ), qPrintable( err ) );
      const QString fwAssetId = fwStore.assetId();
      const QString fwVerId = cat.currentVersion( fwAssetId ).id;

      // 2. Build source-sink document bound to sfu-2
      SourceSink::SystemDocument doc;
      doc.title = QStringLiteral( "SQ1 / HST 源汇系统" );
      doc.crsWkt = DataCatalog::localGridCrsWkt();
      const auto bindRes = SourceSink::bindToFrameworkUnit( fw, fwAssetId, fwVerId, QStringLiteral( "sfu-2" ) );
      QVERIFY2( bindRes.hasValue(), qPrintable( bindRes.message() ) );
      doc.binding = bindRes.value();

      SourceSink::SourceFeature s1;
      s1.id = QStringLiteral( "src-1" );
      s1.name = QStringLiteral( "西北部物源" );
      s1.point = QPointF( 1200.0, 3400.0 );
      s1.azimuthDeg = 145.0;
      s1.note = QStringLiteral( "三角洲前缘供给方向" );
      doc.sources.append( s1 );

      SourceSink::SinkFeature k1;
      k1.id = QStringLiteral( "snk-1" );
      k1.name = QStringLiteral( "中央洼槽汇" );
      k1.polygon = QPolygonF{ { 2000, 1500 }, { 2600, 1500 }, { 2600, 2100 }, { 2000, 2100 } };
      doc.sinks.append( k1 );

      // 3. Save version via SourceSinkStore
      SourceSink::SourceSinkStore store( &cat, projDir );
      const auto saveRes = store.saveVersion( QString(), doc, QStringLiteral( "DERIVED" ) );
      QVERIFY2( saveRes.hasValue(), qPrintable( saveRes.message() ) );
      const QString assetId = saveRes.value().assetId;
      const QString verId = saveRes.value().versionId;
      QVERIFY( !assetId.isEmpty() );
      QVERIFY( !verId.isEmpty() );
      QCOMPARE( cat.assetById( assetId ).type, QStringLiteral( "source_sink_system" ) );

      // 4. Reopen catalog from disk (project save/reload round-trip)
      DataCatalog reloaded;
      QVERIFY( reloaded.open( projDir ) );
      SourceSink::SourceSinkStore reloadedStore( &reloaded, projDir );
      QCOMPARE( reloadedStore.assetIdForUnit( QStringLiteral( "sfu-2" ) ), assetId );

      const auto loadRes = reloadedStore.load( assetId );
      QVERIFY2( loadRes.hasValue(), qPrintable( loadRes.message() ) );
      const SourceSink::SystemDocument &loaded = loadRes.value();
      QCOMPARE( loaded.binding.unitId, QStringLiteral( "sfu-2" ) );
      QCOMPARE( loaded.binding.unitPath, QStringLiteral( "SQ1 / HST" ) );
      QCOMPARE( loaded.binding.topHorizon, QStringLiteral( "T1" ) );
      QCOMPARE( loaded.binding.baseHorizon, QStringLiteral( "T2" ) );
      QVERIFY( !loaded.binding.stale );
      QCOMPARE( loaded.sources.size(), 1 );
      QCOMPARE( loaded.sources[0].point, QPointF( 1200.0, 3400.0 ) );
      QCOMPARE( loaded.sources[0].azimuthDeg, 145.0 );
      QCOMPARE( loaded.sinks.size(), 1 );
      QCOMPARE( loaded.sinks[0].polygon.size(), 5 );

      // 5. Verify GPKG stores source as Point + azimuthDeg attribute (not a direction line)
      const QString gpkgAbs = DataCatalog::resolvedVersionPath( projDir, reloaded.currentVersion( assetId ) );
      GDALDatasetH ds = GDALOpenEx( gpkgAbs.toUtf8().constData(), GDAL_OF_VECTOR | GDAL_OF_READONLY, nullptr, nullptr, nullptr );
      QVERIFY( ds != nullptr );
      OGRLayerH srcLayer = GDALDatasetGetLayerByName( ds, "sources" );
      QVERIFY( srcLayer != nullptr );
      QCOMPARE( wkbFlatten( OGR_L_GetGeomType( srcLayer ) ), wkbPoint );
      OGRFeatureH f = OGR_L_GetNextFeature( srcLayer );
      QVERIFY( f != nullptr );
      const int azIdx = OGR_F_GetFieldIndex( f, "azimuthDeg" );
      QVERIFY( azIdx >= 0 );
      QCOMPARE( OGR_F_GetFieldAsDouble( f, azIdx ), 145.0 );
      OGR_F_Destroy( f );
      OGRLayerH snkLayer = GDALDatasetGetLayerByName( ds, "sinks" );
      QVERIFY( snkLayer != nullptr );
      QCOMPARE( wkbFlatten( OGR_L_GetGeomType( snkLayer ) ), wkbPolygon );
      GDALClose( ds );

      // 6. Export vector in GPKG / SHP / GeoJSON and verify azimuthDeg preserved
      const QString outDir = QDir( projDir ).filePath( QStringLiteral( "exports" ) );
      const auto gpkgExp = SourceSink::SourceSinkStore::exportVector(
          loaded, outDir + QStringLiteral( "/out.gpkg" ), QStringLiteral( "gpkg" ) );
      QVERIFY2( gpkgExp.hasValue(), qPrintable( gpkgExp.message() ) );
      QVERIFY( QFileInfo::exists( outDir + QStringLiteral( "/out.gpkg" ) ) );

      const auto shpExp = SourceSink::SourceSinkStore::exportVector(
          loaded, outDir + QStringLiteral( "/out.shp" ), QStringLiteral( "shp" ) );
      QVERIFY2( shpExp.hasValue(), qPrintable( shpExp.message() ) );
      QCOMPARE( shpExp.value().size(), 2 );
      QVERIFY( QFileInfo::exists( outDir + QStringLiteral( "/out_sources.shp" ) ) );
      QVERIFY( QFileInfo::exists( outDir + QStringLiteral( "/out_sinks.shp" ) ) );

      const auto gjExp = SourceSink::SourceSinkStore::exportVector(
          loaded, outDir + QStringLiteral( "/out.geojson" ), QStringLiteral( "geojson" ) );
      QVERIFY2( gjExp.hasValue(), qPrintable( gjExp.message() ) );
      QFile gj( outDir + QStringLiteral( "/out.geojson" ) );
      QVERIFY( gj.open( QIODevice::ReadOnly ) );
      const QJsonObject root = QJsonDocument::fromJson( gj.readAll() ).object();
      const QJsonArray feats = root.value( QStringLiteral( "features" ) ).toArray();
      QCOMPARE( feats.size(), 2 );
      QCOMPARE( feats[0].toObject().value( QStringLiteral( "geometry" ) ).toObject().value( QStringLiteral( "type" ) ).toString(),
                QStringLiteral( "Point" ) );
      QCOMPARE( feats[0].toObject().value( QStringLiteral( "properties" ) ).toObject().value( QStringLiteral( "azimuthDeg" ) ).toDouble(),
                145.0 );
      QCOMPARE( feats[1].toObject().value( QStringLiteral( "geometry" ) ).toObject().value( QStringLiteral( "type" ) ).toString(),
                QStringLiteral( "Polygon" ) );

      // 7. Delete unit from framework -> load marks stale while preserving unitPath
      fw.units.removeLast();
      SequenceFramework::FrameworkStore fwStore2( &reloaded, projDir );
      QVERIFY2( fwStore2.save( fw, &err ), qPrintable( err ) );
      const auto staleRes = reloadedStore.load( assetId );
      QVERIFY2( staleRes.hasValue(), qPrintable( staleRes.message() ) );
      const SourceSink::SystemDocument &staleDoc = staleRes.value();
      QVERIFY( staleDoc.binding.stale );
      QCOMPARE( staleDoc.binding.staleReason, QStringLiteral( "unit_missing" ) );
      QCOMPARE( staleDoc.binding.unitPath, QStringLiteral( "SQ1 / HST" ) );
    }

    void provenanceRoundTripInGpkgGeoJsonAndLegacyV1GpkgRead()
    {
      QTemporaryDir tmp;
      QVERIFY( tmp.isValid() );
      const QString gpkgV2 = tmp.filePath( QStringLiteral( "ss_v2.gpkg" ) );

      SourceSink::SystemDocument doc;
      doc.title = QStringLiteral( "溯源测试" );
      doc.crsWkt = DataCatalog::localGridCrsWkt();
      doc.binding.unitId = QStringLiteral( "sfu-1" );
      doc.binding.unitPath = QStringLiteral( "SQ1" );

      SourceSink::SourceFeature s;
      s.id = QStringLiteral( "src-1" );
      s.name = QStringLiteral( "剖面物源" );
      s.point = QPointF( 300.0, 400.0 );
      s.azimuthDeg = 210.0;
      s.origin.kind = SourceSink::OriginKind::SeismicMarker;
      s.origin.sectionId = QStringLiteral( "sec-42" );
      s.origin.sectionTitle = QStringLiteral( "ARB-01" );
      s.origin.markerId = QStringLiteral( "mk-7" );
      s.origin.markerLabel = QStringLiteral( "异常亮点7" );
      s.origin.twtMs = 1380.2;
      s.origin.depthM = 2045.5;
      s.origin.horizonName = QStringLiteral( "T1" );
      s.origin.originStale = true;
      s.origin.staleReason = QStringLiteral( "marker_moved" );
      doc.sources.append( s );

      QVERIFY2( SourceSink::SourceSinkStore::writeGpkg( gpkgV2, doc ).hasValue(), "writeGpkg v2" );
      const auto readV2 = SourceSink::SourceSinkStore::readGpkg( gpkgV2 );
      QVERIFY2( readV2.hasValue(), qPrintable( readV2.message() ) );
      QCOMPARE( readV2.value().sources.size(), 1 );
      const auto &o = readV2.value().sources[0].origin;
      QCOMPARE( o.kind, SourceSink::OriginKind::SeismicMarker );
      QCOMPARE( o.sectionId, QStringLiteral( "sec-42" ) );
      QCOMPARE( o.sectionTitle, QStringLiteral( "ARB-01" ) );
      QCOMPARE( o.markerId, QStringLiteral( "mk-7" ) );
      QCOMPARE( o.markerLabel, QStringLiteral( "异常亮点7" ) );
      QVERIFY( std::abs( o.twtMs - 1380.2 ) < 1e-6 );
      QVERIFY( std::abs( o.depthM - 2045.5 ) < 1e-6 );
      QCOMPARE( o.horizonName, QStringLiteral( "T1" ) );
      QVERIFY( o.originStale );
      QCOMPARE( o.staleReason, QStringLiteral( "marker_moved" ) );

      // GeoJSON export carries provenance properties
      const QString gjPath = tmp.filePath( QStringLiteral( "v2.geojson" ) );
      QVERIFY( SourceSink::SourceSinkStore::exportVector( doc, gjPath, QStringLiteral( "geojson" ) ).hasValue() );
      QFile gj( gjPath );
      QVERIFY( gj.open( QIODevice::ReadOnly ) );
      const QJsonObject props = QJsonDocument::fromJson( gj.readAll() ).object()
                                    .value( QStringLiteral( "features" ) ).toArray().first().toObject()
                                    .value( QStringLiteral( "properties" ) ).toObject();
      QCOMPARE( props.value( QStringLiteral( "originKind" ) ).toString(), QStringLiteral( "seismic_marker" ) );
      QCOMPARE( props.value( QStringLiteral( "originSectionId" ) ).toString(), QStringLiteral( "sec-42" ) );
      QCOMPARE( props.value( QStringLiteral( "originMarkerId" ) ).toString(), QStringLiteral( "mk-7" ) );
      QCOMPARE( props.value( QStringLiteral( "originStale" ) ).toBool(), true );

      // Synthetic legacy v1 GPKG without origin_* columns reads cleanly as Manual
      const QString gpkgV1 = tmp.filePath( QStringLiteral( "ss_v1.gpkg" ) );
      GDALDriverH drv = GDALGetDriverByName( "GPKG" );
      QVERIFY( drv != nullptr );
      GDALDatasetH ds = GDALCreate( drv, gpkgV1.toUtf8().constData(), 0, 0, 0, GDT_Unknown, nullptr );
      QVERIFY( ds != nullptr );
      OGRLayerH layer = GDALDatasetCreateLayer( ds, "sources", nullptr, wkbPoint, nullptr );
      QVERIFY( layer != nullptr );
      for ( const char *fn : { "feature_id", "name", "link_id", "note", "color_hex" } )
      {
        OGRFieldDefnH fd = OGR_Fld_Create( fn, OFTString );
        QVERIFY( OGR_L_CreateField( layer, fd, TRUE ) == OGRERR_NONE );
        OGR_Fld_Destroy( fd );
      }
      OGRFieldDefnH azFd = OGR_Fld_Create( "azimuthDeg", OFTReal );
      QVERIFY( OGR_L_CreateField( layer, azFd, TRUE ) == OGRERR_NONE );
      OGR_Fld_Destroy( azFd );
      OGRFeatureH feat = OGR_F_Create( OGR_L_GetLayerDefn( layer ) );
      OGR_F_SetFieldString( feat, OGR_F_GetFieldIndex( feat, "feature_id" ), "src-1" );
      OGR_F_SetFieldString( feat, OGR_F_GetFieldIndex( feat, "name" ), "旧源" );
      OGR_F_SetFieldDouble( feat, OGR_F_GetFieldIndex( feat, "azimuthDeg" ), 88.0 );
      OGRGeometryH pt = OGR_G_CreateGeometry( wkbPoint );
      OGR_G_SetPoint_2D( pt, 0, 10.0, 20.0 );
      OGR_F_SetGeometryDirectly( feat, pt );
      QVERIFY( OGR_L_CreateFeature( layer, feat ) == OGRERR_NONE );
      OGR_F_Destroy( feat );
      GDALClose( ds );

      const auto readV1 = SourceSink::SourceSinkStore::readGpkg( gpkgV1 );
      QVERIFY2( readV1.hasValue(), qPrintable( readV1.message() ) );
      QCOMPARE( readV1.value().sources.size(), 1 );
      QCOMPARE( readV1.value().sources[0].azimuthDeg, 88.0 );
      QCOMPARE( readV1.value().sources[0].origin.kind, SourceSink::OriginKind::Manual );
      QVERIFY( !readV1.value().sources[0].origin.originStale );
    }

    void workingCopyPathRejectsTraversalAndUnsafeDraftIds()
    {
      QTemporaryDir tmp;
      QVERIFY( tmp.isValid() );
      SourceSink::SourceSinkStore store( nullptr, tmp.path() );

      const QString ok = store.workingCopyPath( QStringLiteral( "sfu-2" ) );
      QVERIFY( !ok.isEmpty() );
      QVERIFY( ok.endsWith( QStringLiteral( "/artifacts/working/source_sink/sfu-2/source_sink.gpkg" ) ) );

      for ( const QString &bad : { QString(),
                                   QStringLiteral( "   " ),
                                   QStringLiteral( "." ),
                                   QStringLiteral( ".." ),
                                   QStringLiteral( "../escape" ),
                                   QStringLiteral( "a/b" ),
                                   QStringLiteral( "a\\b" ),
                                   QStringLiteral( "/etc/passwd" ),
                                   QStringLiteral( "C:evil" ),
                                   QStringLiteral( "bad\nid" ),
                                   QStringLiteral( " sfu-2 " ) } )
      {
        QVERIFY2( store.workingCopyPath( bad ).isEmpty(), qPrintable( bad ) );
      }

      SourceSink::SystemDocument doc;
      doc.binding.frameworkAssetId = QStringLiteral( "fw-1" );
      doc.binding.unitId = QStringLiteral( "sfu-2" );
      const auto emptyPathRes = SourceSink::SourceSinkStore::writeGpkg( QString(), doc );
      QVERIFY( !emptyPathRes );
      QCOMPARE( emptyPathRes.code(), QStringLiteral( "sourcesink.invalid_path" ) );
    }

    void gpkgRejectsInvalidCrsAndCorruptMetaAndPreservesSinkHoles()
    {
      QTemporaryDir tmp;
      QVERIFY( tmp.isValid() );

      // 1. 非法 CRS WKT 不得静默忽略。
      SourceSink::SystemDocument badCrsDoc;
      badCrsDoc.title = QStringLiteral( "非法 CRS" );
      badCrsDoc.crsWkt = QStringLiteral( "NOT_A_VALID_CRS_WKT" );
      badCrsDoc.binding.frameworkAssetId = QStringLiteral( "fw-1" );
      badCrsDoc.binding.unitId = QStringLiteral( "sfu-2" );
      const auto badCrsRes = SourceSink::SourceSinkStore::writeGpkg( tmp.filePath( QStringLiteral( "bad_crs.gpkg" ) ), badCrsDoc );
      QVERIFY( !badCrsRes );
      QCOMPARE( badCrsRes.code(), QStringLiteral( "sourcesink.invalid_crs" ) );

      // 2. 含孔洞（内环）的汇多边形在 GPKG / JSON / WKT 往返中必须保留内环。
      SourceSink::SystemDocument holeDoc;
      holeDoc.title = QStringLiteral( "含孔洞汇" );
      holeDoc.crsWkt = DataCatalog::localGridCrsWkt();
      holeDoc.binding.frameworkAssetId = QStringLiteral( "fw-1" );
      holeDoc.binding.unitId = QStringLiteral( "sfu-2" );
      SourceSink::SinkFeature sink;
      sink.id = QStringLiteral( "snk-1" );
      sink.name = QStringLiteral( "环形洼槽" );
      sink.polygon = QPolygonF{ { 0, 0 }, { 100, 0 }, { 100, 100 }, { 0, 100 } };
      sink.holes.append( QPolygonF{ { 20, 20 }, { 80, 20 }, { 80, 80 }, { 20, 80 } } );
      holeDoc.sinks.append( sink );

      const QString holeGpkg = tmp.filePath( QStringLiteral( "hole.gpkg" ) );
      const auto writeHole = SourceSink::SourceSinkStore::writeGpkg( holeGpkg, holeDoc );
      QVERIFY2( writeHole.hasValue(), qPrintable( writeHole.message() ) );
      const auto readHole = SourceSink::SourceSinkStore::readGpkg( holeGpkg );
      QVERIFY2( readHole.hasValue(), qPrintable( readHole.message() ) );
      QCOMPARE( readHole.value().sinks.size(), 1 );
      QCOMPARE( readHole.value().sinks[0].holes.size(), 1 );
      QCOMPARE( readHole.value().sinks[0].holes[0].size(), 5 );

      // WKT 往返保留内环。
      const QString wkt = SourceSink::polygonToWkt( sink.polygon, sink.holes );
      const auto ringsRes = SourceSink::wktToPolygonRings( wkt );
      QVERIFY2( ringsRes.hasValue(), qPrintable( ringsRes.message() ) );
      QCOMPARE( ringsRes.value().size(), 2 );

      // 3. source_sink_meta 损坏时 readGpkg 必须显式报错，不得静默吞掉。
      GDALAllRegister();
      GDALDriverH drv = GDALGetDriverByName( "GPKG" );
      QVERIFY( drv != nullptr );
      const QString corruptGpkg = tmp.filePath( QStringLiteral( "corrupt_meta.gpkg" ) );
      GDALDatasetH ds = GDALCreate( drv, corruptGpkg.toUtf8().constData(), 0, 0, 0, GDT_Unknown, nullptr );
      QVERIFY( ds != nullptr );
      OGRLayerH metaLayer = GDALDatasetCreateLayer( ds, "source_sink_meta", nullptr, wkbNone, nullptr );
      QVERIFY( metaLayer != nullptr );
      for ( const char *fn : { "meta_key", "meta_val" } )
      {
        OGRFieldDefnH fd = OGR_Fld_Create( fn, OFTString );
        QVERIFY( OGR_L_CreateField( metaLayer, fd, TRUE ) == OGRERR_NONE );
        OGR_Fld_Destroy( fd );
      }
      OGRFeatureH feat = OGR_F_Create( OGR_L_GetLayerDefn( metaLayer ) );
      OGR_F_SetFieldString( feat, OGR_F_GetFieldIndex( feat, "meta_key" ), "document_json" );
      OGR_F_SetFieldString( feat, OGR_F_GetFieldIndex( feat, "meta_val" ), "{not-valid-json" );
      QVERIFY( OGR_L_CreateFeature( metaLayer, feat ) == OGRERR_NONE );
      OGR_F_Destroy( feat );
      GDALClose( ds );

      const auto corruptRes = SourceSink::SourceSinkStore::readGpkg( corruptGpkg );
      QVERIFY( !corruptRes );
      QCOMPARE( corruptRes.code(), QStringLiteral( "sourcesink.meta_corrupt" ) );
    }
};

QTEST_MAIN( TstSourceSinkStore )
#include "tst_sourcesink_store.moc"

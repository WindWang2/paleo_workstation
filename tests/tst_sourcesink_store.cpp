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
};

QTEST_MAIN( TstSourceSinkStore )
#include "tst_sourcesink_store.moc"

#include <QtTest>

#include "catalog/datacatalog.h"
#include "catalog/sourcesinkstore.h"
#include "qgis/qgiscanvascontroller.h"
#include "qgis/sourcesinklayerops.h"

#include <qgsapplication.h>
#include <qgsmapcanvas.h>
#include <qgsproject.h>

#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QTemporaryDir>

class TstSourceSinkQgis : public QObject
{
  Q_OBJECT
  private slots:
    void initTestCase()
    {
      const QString prefix = qEnvironmentVariable( "QGIS_PREFIX_PATH", QStringLiteral( PALEO_QGIS_PREFIX_DEFAULT ) );
      QgsApplication::setPrefixPath( prefix, true );
      QgsApplication::initQgis();
    }

    void cleanupTestCase()
    {
      QgsProject::instance()->clear();
      QgsApplication::exitQgis();
    }

    void crsTransformRejectsInvalidAndUnregisteredMeterCrs()
    {
      // 1. Same local grid CRS succeeds
      const auto okRes = SourceSink::transformPointToLocalGrid( { 100.0, 200.0 }, DataCatalog::localGridCrsWkt() );
      QVERIFY2( okRes.hasValue(), qPrintable( okRes.message() ) );
      QCOMPARE( okRes.value(), QPointF( 100.0, 200.0 ) );

      // 2. Empty / invalid CRS is rejected (never silently assumed local grid)
      const auto emptyRes = SourceSink::transformPointToLocalGrid( { 100.0, 200.0 }, QString() );
      QVERIFY( !emptyRes.hasValue() );
      QVERIFY( !emptyRes.message().isEmpty() );

      // 3. Different meter-based projected CRS without transform is rejected (meters != same CRS)
      const auto mRes = SourceSink::transformPointToLocalGrid( { 100.0, 200.0 }, QStringLiteral( "EPSG:3857" ) );
      QVERIFY( !mRes.hasValue() );
      QVERIFY( !mRes.message().isEmpty() );
    }

    void layerLoadArrowSymbolBindingAndRenderPng()
    {
      QTemporaryDir tmp;
      QVERIFY( tmp.isValid() );
      const QString gpkg = tmp.filePath( QStringLiteral( "source_sink.gpkg" ) );

      SourceSink::SystemDocument doc;
      doc.title = QStringLiteral( "SQ1 / HST 源汇系统" );
      doc.crsWkt = DataCatalog::localGridCrsWkt();
      doc.binding.unitId = QStringLiteral( "sfu-2" );
      doc.binding.unitPath = QStringLiteral( "SQ1 / HST" );

      SourceSink::SourceFeature s1;
      s1.id = QStringLiteral( "src-1" );
      s1.name = QStringLiteral( "北西物源" );
      s1.point = QPointF( 200.0, 750.0 );
      s1.azimuthDeg = 135.0;
      doc.sources.append( s1 );

      SourceSink::SourceFeature s2;
      s2.id = QStringLiteral( "src-2" );
      s2.name = QStringLiteral( "东北物源" );
      s2.point = QPointF( 820.0, 780.0 );
      s2.azimuthDeg = 225.0;
      doc.sources.append( s2 );

      SourceSink::SinkFeature k1;
      k1.id = QStringLiteral( "snk-1" );
      k1.name = QStringLiteral( "中央湖盆汇" );
      k1.polygon = QPolygonF{ { 350, 250 }, { 700, 220 }, { 760, 480 }, { 420, 520 }, { 320, 380 } };
      doc.sinks.append( k1 );

      const auto wr = SourceSink::SourceSinkStore::writeGpkg( gpkg, doc );
      QVERIFY2( wr.hasValue(), qPrintable( wr.message() ) );

      const auto loadRes = SourceSink::loadIntoProject( gpkg, doc.title, doc.binding.unitId );
      QVERIFY2( loadRes.hasValue(), qPrintable( loadRes.message() ) );
      const SourceSink::LoadedLayerIds &ids = loadRes.value();
      QVERIFY( !ids.sourcesLayerId.isEmpty() );
      QVERIFY( !ids.sinksLayerId.isEmpty() );

      // Verify arrow symbol rotation is data-defined from azimuthDeg attribute
      QString boundField;
      QVERIFY( SourceSink::verifySourceArrowSymbolBinding( ids.sourcesLayerId, &boundField ) );
      QCOMPARE( boundField, QStringLiteral( "azimuthDeg" ) );

      // Render preview PNG via QGIS renderer
      const QString pngPath = tmp.filePath( QStringLiteral( "preview.png" ) );
      const auto renRes = SourceSink::renderGpkgPreviewPng( gpkg, pngPath, 800, 600 );
      QVERIFY2( renRes.hasValue(), qPrintable( renRes.message() ) );
      QImage img( pngPath );
      QVERIFY( !img.isNull() );
      QCOMPARE( img.width(), 800 );
      QCOMPARE( img.height(), 600 );

      const QString copyOut = qEnvironmentVariable( "PALEO_SOURCESINK_SCREENSHOT_OUT" );
      if ( !copyOut.isEmpty() )
      {
        QFile::remove( copyOut );
        QFile::copy( pngPath, copyOut );
      }

      QVERIFY( SourceSink::removeFromProject( doc.binding.unitId ) );
    }

    void layersLoadedIntoCanvasControllerAppearOnPlanarCanvas()
    {
      QTemporaryDir tmp;
      QVERIFY( tmp.isValid() );
      const QString gpkg = tmp.filePath( QStringLiteral( "canvas_ss.gpkg" ) );

      SourceSink::SystemDocument doc;
      doc.title = QStringLiteral( "画布同步验证源汇" );
      doc.crsWkt = DataCatalog::localGridCrsWkt();
      doc.binding.unitId = QStringLiteral( "sfu-canvas" );
      doc.binding.unitPath = QStringLiteral( "SQ1 / TST" );
      SourceSink::SourceFeature s;
      s.id = QStringLiteral( "src-1" );
      s.name = QStringLiteral( "源 1" );
      s.point = QPointF( 300.0, 400.0 );
      s.azimuthDeg = 90.0;
      doc.sources.append( s );
      SourceSink::SinkFeature k;
      k.id = QStringLiteral( "snk-1" );
      k.name = QStringLiteral( "汇 1" );
      k.polygon = QPolygonF{ { 450, 300 }, { 700, 300 }, { 700, 500 }, { 450, 500 } };
      doc.sinks.append( k );

      QVERIFY( SourceSink::SourceSinkStore::writeGpkg( gpkg, doc ).hasValue() );

      QgisCanvasController canvasCtl;
      QgsMapCanvas *canvas = canvasCtl.canvas();
      QVERIFY( canvas != nullptr );

      const auto loadRes = SourceSink::loadIntoProject( gpkg, doc.title, doc.binding.unitId, &canvasCtl );
      QVERIFY2( loadRes.hasValue(), qPrintable( loadRes.message() ) );
      QCoreApplication::processEvents();

      QStringList canvasLayerIds;
      for ( QgsMapLayer *l : canvas->layers() )
        if ( l ) canvasLayerIds.append( l->id() );
      QVERIFY2( canvasLayerIds.contains( loadRes.value().sourcesLayerId ),
                "sources layer must be shown on the planar QgsMapCanvas" );
      QVERIFY2( canvasLayerIds.contains( loadRes.value().sinksLayerId ),
                "sinks layer must be shown on the planar QgsMapCanvas" );

      QVERIFY( SourceSink::removeFromProject( doc.binding.unitId, &canvasCtl ) );
      QCoreApplication::processEvents();
      canvasLayerIds.clear();
      for ( QgsMapLayer *l : canvas->layers() )
        if ( l ) canvasLayerIds.append( l->id() );
      QVERIFY( !canvasLayerIds.contains( loadRes.value().sourcesLayerId ) );
      QVERIFY( !canvasLayerIds.contains( loadRes.value().sinksLayerId ) );
    }
};

QTEST_MAIN( TstSourceSinkQgis )
#include "tst_sourcesink_qgis.moc"

#include <QtTest>

#include "catalog/datacatalog.h"
#include "catalog/sourcesinkstore.h"
#include "qgis/qgiscanvascontroller.h"
#include "qgis/sourcesinklayerops.h"
#include "qgis/sourcesinkrotationedit.h"

#include <qgsapplication.h>
#include <qgsmapcanvas.h>
#include <qgsmapmouseevent.h>
#include <qgsmaptool.h>
#include <qgsmaptopixel.h>
#include <qgsproject.h>

#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QSignalSpy>
#include <QTemporaryDir>


namespace
{

QPoint canvasPxOf( QgsMapCanvas *canvas, const QPointF &mapPt )
{
  return canvas->getCoordinateTransform()->transform( mapPt.x(), mapPt.y() ).toQPointF().toPoint();
}

void sendMouse( QgsMapCanvas *canvas, QEvent::Type type, const QPoint &px, Qt::MouseButton button,
                Qt::MouseButtons buttons )
{
  QgsMapTool *tool = canvas->mapTool();
  if ( !tool )
    return;
  QgsMapMouseEvent e( canvas, type, px, button, buttons, Qt::NoModifier );
  switch ( type )
  {
    case QEvent::MouseButtonPress: tool->canvasPressEvent( &e ); break;
    case QEvent::MouseMove: tool->canvasMoveEvent( &e ); break;
    case QEvent::MouseButtonRelease: tool->canvasReleaseEvent( &e ); break;
    case QEvent::MouseButtonDblClick: tool->canvasDoubleClickEvent( &e ); break;
    default: break;
  }
}

void dragMouse( QgsMapCanvas *canvas, const QPoint &from, const QPoint &to )
{
  sendMouse( canvas, QEvent::MouseButtonPress, from, Qt::LeftButton, Qt::LeftButton );
  sendMouse( canvas, QEvent::MouseMove, to, Qt::NoButton, Qt::LeftButton );
  sendMouse( canvas, QEvent::MouseButtonRelease, to, Qt::LeftButton, Qt::NoButton );
}

} // namespace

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

    void rotationHandleMathClockwiseFromNorthAndWraps()
    {
      using namespace SourceSink;
      // 手柄偏移：0° 向上（屏幕 -y），90° 向右，180° 向下，270° 向左
      const QPointF n = rotationHandlePixelOffset( 0.0, 30.0 );
      QVERIFY( std::abs( n.x() ) < 1e-9 && std::abs( n.y() + 30.0 ) < 1e-9 );
      const QPointF e = rotationHandlePixelOffset( 90.0, 30.0 );
      QVERIFY( std::abs( e.x() - 30.0 ) < 1e-9 && std::abs( e.y() ) < 1e-9 );
      const QPointF s = rotationHandlePixelOffset( 180.0, 30.0 );
      QVERIFY( std::abs( s.x() ) < 1e-9 && std::abs( s.y() - 30.0 ) < 1e-9 );
      const QPointF w = rotationHandlePixelOffset( 270.0, 30.0 );
      QVERIFY( std::abs( w.x() + 30.0 ) < 1e-9 && std::abs( w.y() ) < 1e-9 );
      // 负角/超 360° 输入先归一化
      const QPointF w2 = rotationHandlePixelOffset( -90.0, 30.0 );
      QVERIFY( std::abs( w2.x() + 30.0 ) < 1e-9 && std::abs( w2.y() ) < 1e-9 );

      // 拖曳反算：与偏移互逆
      const QPointF src( 400.0, 300.0 );
      for ( double az : { 0.0, 17.5, 45.0, 90.0, 135.0, 180.0, 225.0, 270.0, 315.0, 359.0 } )
      {
        const QPointF h = src + rotationHandlePixelOffset( az, 40.0 );
        QVERIFY2( std::abs( azimuthFromScreenDrag( src, h, -1.0 ) - az ) < 1e-6,
                  qPrintable( QStringLiteral( "roundtrip failed at %1" ).arg( az ) ) );
      }
      // 跨 0/360：从正北向西偏一点 → 接近 360 而不是负数；向东偏一点 → 接近 0
      QVERIFY( std::abs( azimuthFromScreenDrag( src, src + QPointF( -1.0, -40.0 ), 0.0 ) - 358.5679 ) < 1e-3 );
      QVERIFY( std::abs( azimuthFromScreenDrag( src, src + QPointF( 1.0, -40.0 ), 0.0 ) - 1.4321 ) < 1e-3 );
      QCOMPARE( azimuthFromScreenDrag( src, src + QPointF( 0.0, -40.0 ), 0.0 ), 0.0 );
      // 指针几乎落在源点上：保持原方位
      QCOMPARE( azimuthFromScreenDrag( src, src + QPointF( 0.2, 0.2 ), 123.0 ), 123.0 );
      // Shift 吸附 15°，跨 0 归一
      QCOMPARE( snapAzimuthDeg( 353.0 ), 0.0 );
      QCOMPARE( snapAzimuthDeg( 52.0 ), 45.0 );
      QCOMPARE( snapAzimuthDeg( 8.0 ), 15.0 );
    }

    void editModeRotationHandleSelectDragAndNumericRequest()
    {
      QTemporaryDir tmp;
      QVERIFY( tmp.isValid() );
      const QString gpkg = tmp.filePath( QStringLiteral( "source_sink.gpkg" ) );
      SourceSink::SystemDocument doc;
      doc.title = QStringLiteral( "旋转手柄" );
      doc.crsWkt = DataCatalog::localGridCrsWkt();
      doc.binding.unitId = QStringLiteral( "sfu-rot" );
      SourceSink::SourceFeature s1;
      s1.id = QStringLiteral( "src-1" );
      s1.name = QStringLiteral( "源 1" );
      s1.point = QPointF( 500.0, 500.0 );
      s1.azimuthDeg = 0.0;
      doc.sources.append( s1 );
      QVERIFY( SourceSink::SourceSinkStore::writeGpkg( gpkg, doc ).hasValue() );

      QgisCanvasController canvasCtl;
      QgsMapCanvas *canvas = canvasCtl.canvas();
      QVERIFY( canvas != nullptr );
      canvas->resize( 800, 600 );
      canvas->setDestinationCrs( QgsCoordinateReferenceSystem::fromWkt( DataCatalog::localGridCrsWkt() ) );
      QVERIFY( SourceSink::loadIntoProject( gpkg, doc.title, doc.binding.unitId, &canvasCtl ).hasValue() );
      canvas->setExtent( QgsRectangle( 0, 0, 1000, 1000 ) );
      canvas->refresh();
      QCoreApplication::processEvents();

      SourceSink::SourceSinkCanvasToolHost host;
      QVERIFY( !host.rotationHandleVisible() );
      QVERIFY2( host.startEditSession( &canvasCtl ).hasValue(), "edit session must start" );
      QVERIFY( host.isEditSessionActive() );
      host.setEditSources( { qMakePair( QStringLiteral( "src-1" ), QPointF( 500.0, 500.0 ) ) }, { 0.0 } );
      QVERIFY2( !host.rotationHandleVisible(), "handle must not appear before a source is selected" );

      QSignalSpy azSpy( &host, &SourceSink::SourceSinkCanvasToolHost::editAzimuthChanged );
      QSignalSpy numSpy( &host, &SourceSink::SourceSinkCanvasToolHost::editNumericAzimuthRequested );
      QSignalSpy selSpy( &host, &SourceSink::SourceSinkCanvasToolHost::editSelectionChanged );

      const QPoint srcPx = canvasPxOf( canvas, QPointF( 500.0, 500.0 ) );

      // 点击空白处：不选中
      sendMouse( canvas, QEvent::MouseButtonPress, srcPx + QPoint( 200, 150 ), Qt::LeftButton, Qt::LeftButton );
      sendMouse( canvas, QEvent::MouseButtonRelease, srcPx + QPoint( 200, 150 ), Qt::LeftButton, Qt::NoButton );
      QVERIFY( host.selectedEditSourceId().isEmpty() );
      QVERIFY( !host.rotationHandleVisible() );

      // 点击已有源点：选中并显示手柄，手柄位于箭头尖端外侧正上方（方位 0°）
      sendMouse( canvas, QEvent::MouseButtonPress, srcPx, Qt::LeftButton, Qt::LeftButton );
      sendMouse( canvas, QEvent::MouseButtonRelease, srcPx, Qt::LeftButton, Qt::NoButton );
      QCOMPARE( host.selectedEditSourceId(), QStringLiteral( "src-1" ) );
      QVERIFY2( host.rotationHandleVisible(), "handle must appear for the selected source in edit mode" );
      const QPointF h0 = host.rotationHandlePixelPosition();
      QVERIFY( std::abs( h0.x() - srcPx.x() ) <= 1.5 );
      QVERIFY2( h0.y() < srcPx.y() - 10.0, "azimuth 0 handle must be above the source (screen up = north)" );
      const double radius = srcPx.y() - h0.y();

      // 拖曳手柄到源点正右方 → 90°（正东，顺时针）
      dragMouse( canvas, h0.toPoint(), srcPx + QPoint( static_cast<int>( std::round( radius ) ), 0 ) );
      QCOMPARE( azSpy.count(), 1 );
      QCOMPARE( azSpy.last().at( 0 ).toString(), QStringLiteral( "src-1" ) );
      QVERIFY( std::abs( azSpy.last().at( 1 ).toDouble() - 90.0 ) < 2.0 );

      // 模拟控制器写回后同步：方位 90°，手柄应移到源点右侧
      host.setEditSources( { qMakePair( QStringLiteral( "src-1" ), QPointF( 500.0, 500.0 ) ) }, { 90.0 } );
      const QPointF h90 = host.rotationHandlePixelPosition();
      QVERIFY( h90.x() > srcPx.x() + 10.0 );
      QVERIFY( std::abs( h90.y() - srcPx.y() ) <= 1.5 );

      // 从右侧（90°）拖过正北到左上方 → 跨 0/360，结果应在 (270, 360)
      const QPoint westOfNorth = srcPx + QPoint( -20, -static_cast<int>( std::round( radius ) ) );
      dragMouse( canvas, h90.toPoint(), westOfNorth );
      QCOMPARE( azSpy.count(), 2 );
      const double wrapped = azSpy.last().at( 1 ).toDouble();
      const double expectWrapped = SourceSink::azimuthFromScreenDrag( QPointF( srcPx ), QPointF( westOfNorth ), 0.0 );
      QVERIFY( expectWrapped > 270.0 && expectWrapped < 360.0 );
      QVERIFY2( std::abs( wrapped - expectWrapped ) < 1e-6,
                qPrintable( QStringLiteral( "expected %1 deg across 0/360, got %2" ).arg( expectWrapped ).arg( wrapped ) ) );

      // 双击手柄 → 请求输入度数
      host.setEditSources( { qMakePair( QStringLiteral( "src-1" ), QPointF( 500.0, 500.0 ) ) }, { 90.0 } );
      const QPointF hNow = host.rotationHandlePixelPosition();
      sendMouse( canvas, QEvent::MouseButtonDblClick, hNow.toPoint(), Qt::LeftButton, Qt::LeftButton );
      QCOMPARE( numSpy.count(), 1 );
      QCOMPARE( numSpy.last().at( 0 ).toString(), QStringLiteral( "src-1" ) );

      // 退出编辑模式：手柄消失
      host.stopEditSession();
      QVERIFY( !host.isEditSessionActive() );
      QVERIFY2( !host.rotationHandleVisible(), "handle must disappear outside edit mode" );

      // 绘制源工具激活期间不处于编辑会话
      QVERIFY( host.startSourceCapture( &canvasCtl ).hasValue() );
      QVERIFY( !host.isEditSessionActive() );
      QVERIFY( !host.rotationHandleVisible() );
      host.stopCapture();
      SourceSink::removeFromProject( doc.binding.unitId, &canvasCtl );
    }
};

QTEST_MAIN( TstSourceSinkQgis )
#include "tst_sourcesink_qgis.moc"

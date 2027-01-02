#include <QtTest>

#include "catalog/datacatalog.h"
#include "catalog/sourcesinkstore.h"
#include "metadata/layermanifest.h"
#include "metadata/paleoprojectstore.h"
#include "qgis/constraintcrs.h"
#include "qgis/layervocabulary.h"
#include "qgis/projectnativegrid.h"
#include "qgis/map2dviewhost.h"
#include "qgis/mappingreferencecanvas.h"
#include "qgis/mappingreferenceloader.h"
#include "qgis/mappingfeatureidentity.h"
#include "qgis/nativeeditinghost.h"
#include "qgis/qgisauxiliarylayerhelper.h"
#include "qgis/qgiscanvascontroller.h"
#include "qgis/qgiseditingservice.h"
#include "qgis/qgislayerorganizer.h"
#include "qgis/qgislayerservice.h"
#include "qgis/qgisprojectservice.h"
#include "qgis/sourcesinkfaciesimport.h"
#include "qgis/sourcesinkfeatureeditutils.h"
#include "qgis/sourcesinklayerops.h"
#include "qgis/sourcesinknativesession.h"
#include "qgis/sourcesinkrotationedit.h"

#include <QDragEnterEvent>
#include <QDropEvent>
#include <QMimeData>
#include <QUndoStack>
#include <QUrl>
#include <qgscoordinatereferencesystem.h>
#include <qgscoordinatetransform.h>
#include <qgsfeatureiterator.h>
#include <qgsgeometry.h>
#include <qgslayertree.h>
#include <qgslayertreelayer.h>
#include <qgslayertreeview.h>
#include <qgsvectorlayer.h>

#include <qgsapplication.h>
#include <qgsmapcanvas.h>
#include <qgsmapmouseevent.h>
#include <qgsmaprenderersequentialjob.h>
#include <qgsmapsettings.h>
#include <qgsmaptool.h>
#include <qgsmaptoolcapture.h>
#include <qgsmaptopixel.h>
#include <qgsproject.h>
#include <qgssnappingconfig.h>
#include <qgssnappingutils.h>

#include <gdal.h>
#include <ogr_api.h>
#include <cpl_error.h>

#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QScopeGuard>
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

    void layerOrganizerRanksSubgroups()
    {
      const int companion = QgisLayerOrganizer::groupRank( PaleoLayerVocabulary::kCompanionRefGroup );
      const int ssRef = QgisLayerOrganizer::groupRank( PaleoLayerVocabulary::kSourceSinkRefGroup );
      const int refBase = QgisLayerOrganizer::groupRank( QStringLiteral( "06_Reference" ) );
      const int ssWork = QgisLayerOrganizer::groupRank( PaleoLayerVocabulary::kSourceSinkGroup );
      const int paleoBase = QgisLayerOrganizer::groupRank( QStringLiteral( "05_PaleoMap" ) );
      QVERIFY( companion < ssRef );
      QVERIFY( ssRef < refBase );
      QVERIFY( refBase < ssWork );
      QVERIFY( ssWork < paleoBase );
    }

    void sourceSinkRegistersViaLayerServiceAndKeepsOrderOverOpaqueRaster()
    {
      QTemporaryDir tmp;
      QVERIFY( tmp.isValid() );
      const QString gpkg = tmp.filePath( QStringLiteral( "ss_registered.gpkg" ) );
      SourceSink::SystemDocument doc;
      doc.title = QStringLiteral( "注册源汇" );
      doc.crsWkt = DataCatalog::localGridCrsWkt();
      doc.binding.unitId = QStringLiteral( "u-reg" );
      doc.binding.unitPath = QStringLiteral( "SQ1 / HST" );
      SourceSink::SourceFeature s;
      s.id = QStringLiteral( "src-1" );
      s.name = QStringLiteral( "源" );
      s.point = QPointF( 100.0, 200.0 );
      s.azimuthDeg = 45.0;
      doc.sources.append( s );
      SourceSink::SinkFeature k;
      k.id = QStringLiteral( "snk-1" );
      k.name = QStringLiteral( "汇" );
      k.polygon = QPolygonF{ { 120, 120 }, { 220, 120 }, { 220, 220 }, { 120, 220 } };
      doc.sinks.append( k );
      QVERIFY( SourceSink::SourceSinkStore::writeGpkg( gpkg, doc ).hasValue() );

      QgisProjectService projectSvc;
      QVERIFY( projectSvc.createProject( tmp.filePath( QStringLiteral( "reg.qgz" ) ) ) );
      const auto cleanupProj = qScopeGuard( [&] { projectSvc.project()->clear(); } );
      LayerManifest manifest( tmp.filePath( QStringLiteral( "reg_manifest.sqlite" ) ) );
      QString err;
      QVERIFY2( manifest.open( &err ), qPrintable( err ) );
      QgisLayerService layerSvc( &projectSvc, &manifest );
      QgisLayerOrganizer organizer( &projectSvc, &layerSvc );

      QgsProject *proj = projectSvc.project();
      auto makeDecl = [&gpkg]( const QString &id, const QString &horizon,
                               const QString &group, const QString &layerName ) {
        LayerDeclaration d;
        d.layerId = id;
        d.horizon = horizon;
        d.type = QStringLiteral( "vector" );
        d.source = gpkg + QStringLiteral( "|layername=" ) + layerName;
        d.group = group;
        d.title = id;
        return d;
      };
      QVERIFY2( layerSvc.declare( makeDecl( QStringLiteral( "wells" ), QString(),
                                            QStringLiteral( "00_Data" ),
                                            QStringLiteral( "sources" ) ), &err ),
                qPrintable( err ) );
      QVERIFY2( layerSvc.declare( makeDecl( QStringLiteral( "d61.opaque" ), QStringLiteral( "D61" ),
                                            QStringLiteral( "02_Prediction" ),
                                            QStringLiteral( "sinks" ) ), &err ),
                qPrintable( err ) );
      QVERIFY2( layerSvc.declare( makeDecl( QStringLiteral( "base.opaque" ), QString(),
                                            QStringLiteral( "01_Base" ),
                                            QStringLiteral( "sinks" ) ), &err ),
                qPrintable( err ) );
      QgsMapLayer *wells = layerSvc.instantiate( QStringLiteral( "wells" ), &err );
      QgsMapLayer *horizonOpaque = layerSvc.instantiate( QStringLiteral( "d61.opaque" ), &err );
      QgsMapLayer *baseOpaque = layerSvc.instantiate( QStringLiteral( "base.opaque" ), &err );
      QVERIFY2( wells && horizonOpaque && baseOpaque, qPrintable( err ) );
      organizer.reorganize();
      proj->layerTreeRoot()->setCustomLayerOrder( proj->layerTreeRoot()->layerOrder() );
      proj->layerTreeRoot()->setHasCustomLayerOrder( true );

      const auto res = SourceSink::loadIntoProject( gpkg, doc.title, doc.binding.unitId,
                                                    nullptr, &layerSvc, false );
      QVERIFY2( res.hasValue(), qPrintable( res.message() ) );

      const QString srcKey = QStringLiteral( "source_sink.u-reg.sources" );
      const QString snkKey = QStringLiteral( "source_sink.u-reg.sinks" );
      const LayerDeclaration srcDecl = layerSvc.declaration( srcKey );
      const LayerDeclaration snkDecl = layerSvc.declaration( snkKey );
      QCOMPARE( srcDecl.group, PaleoLayerVocabulary::kSourceSinkGroup );
      QCOMPARE( snkDecl.group, PaleoLayerVocabulary::kSourceSinkGroup );
      QVERIFY( srcDecl.horizon.isEmpty() );
      QVERIFY( snkDecl.horizon.isEmpty() );

      QgsMapLayer *srcLayer = layerSvc.layer( srcKey );
      QgsMapLayer *snkLayer = layerSvc.layer( snkKey );
      QVERIFY( srcLayer && snkLayer );
      QCOMPARE( srcLayer->customProperty( QStringLiteral( "paleo.layerRole" ) ).toString(),
                QStringLiteral( "source_sink_sources" ) );
      QCOMPARE( snkLayer->customProperty( QStringLiteral( "paleo.layerRole" ) ).toString(),
                QStringLiteral( "source_sink_sinks" ) );
      QCOMPARE( srcLayer->customProperty( QStringLiteral( "paleo.unitId" ) ).toString(),
                QStringLiteral( "u-reg" ) );

      // 参考模式（asReference=true）应落入 06_Reference/SourceSink 并默认锁定只读。
      const auto refRes = SourceSink::loadIntoProject( gpkg, doc.title, QStringLiteral( "u-ref" ),
                                                       nullptr, &layerSvc, true );
      QVERIFY2( refRes.hasValue(), qPrintable( refRes.message() ) );
      const QString refSrcKey = QStringLiteral( "source_sink.u-ref.sources" );
      const QString refSnkKey = QStringLiteral( "source_sink.u-ref.sinks" );
      QCOMPARE( layerSvc.declaration( refSrcKey ).group, PaleoLayerVocabulary::kSourceSinkRefGroup );
      auto *refSrc = qobject_cast<QgsVectorLayer *>( layerSvc.layer( refSrcKey ) );
      auto *refSnk = qobject_cast<QgsVectorLayer *>( layerSvc.layer( refSnkKey ) );
      QVERIFY( refSrc && refSnk && refSrc->readOnly() );
      QVERIFY( refSrc->customProperty( QStringLiteral( "paleo.auxiliaryOverlay" ) ).toBool() );

      auto verifyOrder = [&]( const char *phase ) {
        const auto order = proj->layerTreeRoot()->customLayerOrder();
        const int wi = order.indexOf( wells );
        const int rsi = order.indexOf( refSrc );
        const int rki = order.indexOf( refSnk );
        const int si = order.indexOf( srcLayer );
        const int ki = order.indexOf( snkLayer );
        const int hi = order.indexOf( horizonOpaque );
        const int bi = order.indexOf( baseOpaque );
        QVERIFY( wi >= 0 && rsi >= 0 && rki >= 0 && si >= 0 && ki >= 0 && hi >= 0 && bi >= 0 );
        const QString msg = QStringLiteral( "%1: wi=%2 rsi=%3 rki=%4 si=%5 ki=%6 hi=%7 bi=%8" )
                                .arg( QString::fromLatin1( phase ) )
                                .arg( wi )
                                .arg( rsi )
                                .arg( rki )
                                .arg( si )
                                .arg( ki )
                                .arg( hi )
                                .arg( bi );
        QVERIFY2( wi < rsi && rsi < rki && rki < si && si < ki && ki < hi && hi < bi,
                  qPrintable( msg ) );
      };
      verifyOrder( "after_load" );
      organizer.reorganize();
      verifyOrder( "after_reorganize" );
    }

    void canvasAndMap2DViewHostAcceptOverlayDrops()
    {
      QTemporaryDir tmp;
      QVERIFY( tmp.isValid() );
      const QString gj = tmp.filePath( QStringLiteral( "drop_aux.geojson" ) );
      QFile f( gj );
      QVERIFY( f.open( QIODevice::WriteOnly | QIODevice::Truncate ) );
      f.write( R"({"type":"FeatureCollection","features":[{"type":"Feature","properties":{},"geometry":{"type":"Point","coordinates":[1,2]}}]})" );
      f.close();

      QgisProjectService projectSvc;
      QVERIFY( projectSvc.createProject( tmp.filePath( QStringLiteral( "drop.qgz" ) ) ) );
      const auto cleanupProj = qScopeGuard( [&] { projectSvc.project()->clear(); } );
      QgisCanvasController canvasCtl;
      QgsMapCanvas *mainCanvas = canvasCtl.canvas();
      QVERIFY( mainCanvas && mainCanvas->viewport() && mainCanvas->viewport()->acceptDrops() );
      QSignalSpy mainSpy( &canvasCtl, &QgisCanvasController::overlayDropped );

      QMimeData plainMime;
      plainMime.setText( QStringLiteral( "unsupported" ) );
      QDragEnterEvent badEnter( QPoint( 20, 20 ), Qt::CopyAction, &plainMime,
                                Qt::LeftButton, Qt::NoModifier );
      QCoreApplication::sendEvent( mainCanvas->viewport(), &badEnter );
      QVERIFY( !badEnter.isAccepted() );

      QMimeData mime;
      mime.setData( QStringLiteral( "application/x-paleo-asset-ids" ),
                    QByteArray( "asset-1;asset-2" ) );
      mime.setData( QStringLiteral( "application/x-paleo-dataitem" ),
                    QByteArray( "{\"kind\":\"qgis_layer\",\"id\":\"seismic.section_markers\"}" ) );
      mime.setUrls( { QUrl::fromLocalFile( gj ) } );

      QDragEnterEvent enterMain( QPoint( 20, 20 ), Qt::CopyAction, &mime,
                                 Qt::LeftButton, Qt::NoModifier );
      QVERIFY( QCoreApplication::sendEvent( mainCanvas->viewport(), &enterMain ) );
      QVERIFY( enterMain.isAccepted() );
      QDropEvent dropMain( QPointF( 20, 20 ), Qt::CopyAction, &mime,
                           Qt::LeftButton, Qt::NoModifier );
      QVERIFY( QCoreApplication::sendEvent( mainCanvas->viewport(), &dropMain ) );
      QVERIFY( dropMain.isAccepted() );
      QCOMPARE( mainSpy.count(), 1 );
      QCOMPARE( mainSpy.first().at( 0 ).toStringList(),
                ( QStringList{ QStringLiteral( "asset-1" ), QStringLiteral( "asset-2" ) } ) );
      QCOMPARE( mainSpy.first().at( 1 ).toStringList(),
                ( QStringList{ QStringLiteral( "seismic.section_markers" ) } ) );
      QCOMPARE( mainSpy.first().at( 2 ).toStringList(), ( QStringList{ gj } ) );

      Map2DViewHost host( &projectSvc, &canvasCtl );
      QVERIFY( host.acceptDrops() );
      QSignalSpy hostSpy( &host, &Map2DViewHost::overlayDropped );
      QDragEnterEvent enterHost( QPoint( 20, 20 ), Qt::CopyAction, &mime,
                                 Qt::LeftButton, Qt::NoModifier );
      QVERIFY( QCoreApplication::sendEvent( &host, &enterHost ) );
      QVERIFY( enterHost.isAccepted() );
      QDropEvent dropHost( QPointF( 20, 20 ), Qt::CopyAction, &mime,
                           Qt::LeftButton, Qt::NoModifier );
      QVERIFY( QCoreApplication::sendEvent( &host, &dropHost ) );
      QVERIFY( dropHost.isAccepted() );
      QCOMPARE( hostSpy.count(), 1 );

      auto *innerCanvas = host.findChild<QgsMapCanvas *>( QStringLiteral( "map2dViewInnerCanvas" ) );
      QVERIFY( innerCanvas && innerCanvas->viewport() );
      QDragEnterEvent enterInner( QPoint( 20, 20 ), Qt::CopyAction, &mime,
                                  Qt::LeftButton, Qt::NoModifier );
      QVERIFY( QCoreApplication::sendEvent( innerCanvas->viewport(), &enterInner ) );
      QVERIFY( enterInner.isAccepted() );
      QDropEvent dropInner( QPointF( 20, 20 ), Qt::CopyAction, &mime,
                            Qt::LeftButton, Qt::NoModifier );
      QVERIFY( QCoreApplication::sendEvent( innerCanvas->viewport(), &dropInner ) );
      QVERIFY( dropInner.isAccepted() );
      QCOMPARE( hostSpy.count(), 2 );

      QStringList errs;
      const int added = QgisAuxiliaryLayerHelper::applyOverlayDrop(
          &projectSvc, &canvasCtl, nullptr, nullptr, tmp.path(),
          {}, {}, { gj }, true, &errs );
      QCOMPARE( added, 1 );
      QVERIFY( errs.isEmpty() );
    }

    void nativeSessionLiveEditsPreserveLayerIdentityAndNativeUndo()
    {
      QTemporaryDir tmp;
      QVERIFY( tmp.isValid() );
      const QString gpkg = tmp.filePath( QStringLiteral( "live_ss.gpkg" ) );
      SourceSink::SystemDocument doc;
      doc.title = QStringLiteral( "活编辑源汇" );
      doc.crsWkt = DataCatalog::localGridCrsWkt();
      doc.binding.unitId = QStringLiteral( "sfu-live" );
      doc.binding.unitPath = QStringLiteral( "SQ1 / HST" );
      SourceSink::SourceFeature s1;
      s1.id = QStringLiteral( "src-1" );
      s1.name = QStringLiteral( "初始源" );
      s1.point = QPointF( 100.0, 200.0 );
      s1.azimuthDeg = 45.0;
      doc.sources.append( s1 );
      QVERIFY( SourceSink::SourceSinkStore::writeGpkg( gpkg, doc ).hasValue() );

      QgisCanvasController canvasCtl;
      QgsMapCanvas *canvas = canvasCtl.canvas();
      QVERIFY( canvas != nullptr );
      const auto loaded = SourceSink::loadIntoProject( gpkg, doc.title, doc.binding.unitId, &canvasCtl );
      QVERIFY2( loaded.hasValue(), qPrintable( loaded.message() ) );

      QgsProject *proj = canvas->project() ? canvas->project() : QgsProject::instance();
      auto *srcLayer = qobject_cast<QgsVectorLayer *>( proj->mapLayer( loaded.value().sourcesLayerId ) );
      auto *snkLayer = qobject_cast<QgsVectorLayer *>( proj->mapLayer( loaded.value().sinksLayerId ) );
      QVERIFY( srcLayer && snkLayer );
      srcLayer->setOpacity( 0.42 );
      snkLayer->setOpacity( 0.55 );
      const QString srcIdBefore = srcLayer->id();
      const QString snkIdBefore = snkLayer->id();

      SourceSink::SourceSinkNativeSession session;
      QVERIFY( session.attach( doc.binding.unitId, srcIdBefore, snkIdBefore, &canvasCtl, false ) );
      // §2.3 / §3: lazy startEditing — neither layer is editable until first write
      QVERIFY( !srcLayer->isEditable() && !snkLayer->isEditable() );
      QSignalSpy liveSpy( &session, &SourceSink::SourceSinkNativeSession::liveFeaturesChanged );

      SourceSink::SourceFeature s2;
      s2.id = QStringLiteral( "src-2" );
      s2.name = QStringLiteral( "新源" );
      s2.point = QPointF( 300.0, 400.0 );
      s2.azimuthDeg = 90.0;
      QVERIFY2( session.addSourceFeature( s2 ).hasValue(), "addSourceFeature" );
      QVERIFY( srcLayer->isEditable() && !snkLayer->isEditable() );
      QVERIFY2( session.updateSourceAzimuth( QStringLiteral( "src-2" ), 180.0 ).hasValue(), "updateAzimuth" );

      SourceSink::SinkFeature k1;
      k1.id = QStringLiteral( "snk-1" );
      k1.name = QStringLiteral( "新汇" );
      k1.polygon = QPolygonF{ { 200, 200 }, { 400, 200 }, { 400, 350 }, { 200, 350 } };
      QVERIFY2( session.addSinkFeature( k1 ).hasValue(), "addSinkFeature" );
      QVERIFY( snkLayer->isEditable() );

      // Exact same layer pointer, ID, and user opacity — ZERO rebuild!
      QCOMPARE( proj->mapLayer( srcIdBefore ), srcLayer );
      QCOMPARE( proj->mapLayer( snkIdBefore ), snkLayer );
      QVERIFY( std::abs( srcLayer->opacity() - 0.42 ) < 1e-6 );
      QVERIFY( std::abs( snkLayer->opacity() - 0.55 ) < 1e-6 );
      QCOMPARE( srcLayer->featureCount(), 2LL );
      QCOMPARE( snkLayer->featureCount(), 1LL );

      // Native QGIS undo reverts azimuth & added features and notifies liveFeaturesChanged
      QVERIFY( session.undoSources() );
      QVector<SourceSink::SourceFeature> curSrc;
      QVector<SourceSink::SinkFeature> curSnk;
      QVERIFY( session.readLiveFeatures( &curSrc, &curSnk ) );
      QCOMPARE( curSrc.size(), 2 );
      double az2 = -1.0;
      for ( const auto &sf : curSrc )
        if ( sf.id == QLatin1String( "src-2" ) ) az2 = sf.azimuthDeg;
      QVERIFY( std::abs( az2 - 90.0 ) < 1e-6 );
      QVERIFY( liveSpy.count() >= 1 );

      QVERIFY2( session.flushToGpkg( true ).hasValue(), "flushToGpkg" );
      QVERIFY( srcLayer->isEditable() && snkLayer->isEditable() );
      QCOMPARE( proj->mapLayer( srcIdBefore ), srcLayer );
      const auto disk = SourceSink::SourceSinkStore::readGpkg( gpkg );
      QVERIFY2( disk.hasValue(), qPrintable( disk.message() ) );
      QCOMPARE( disk.value().sources.size(), 2 );
      QCOMPARE( disk.value().sinks.size(), 1 );

      session.detach( false );
      SourceSink::removeFromProject( doc.binding.unitId, &canvasCtl );
    }

    void nativeCaptureToolsSupportSnappingAvoidIntersectionsAndValidation()
    {
      QTemporaryDir tmp;
      QVERIFY( tmp.isValid() );
      const QString gpkg = tmp.filePath( QStringLiteral( "capture_ss.gpkg" ) );
      SourceSink::SystemDocument doc;
      doc.title = QStringLiteral( "原生捕获源汇" );
      doc.crsWkt = DataCatalog::localGridCrsWkt();
      doc.binding.unitId = QStringLiteral( "sfu-cap" );
      SourceSink::SourceFeature s;
      s.id = QStringLiteral( "src-1" );
      s.name = QStringLiteral( "锚点源" );
      s.point = QPointF( 500.0, 500.0 );
      s.azimuthDeg = 0.0;
      doc.sources.append( s );
      SourceSink::SinkFeature k;
      k.id = QStringLiteral( "snk-1" );
      k.name = QStringLiteral( "已有汇" );
      k.polygon = QPolygonF{ { 100, 100 }, { 400, 100 }, { 400, 400 }, { 100, 400 } };
      doc.sinks.append( k );
      QVERIFY( SourceSink::SourceSinkStore::writeGpkg( gpkg, doc ).hasValue() );

      QgisCanvasController canvasCtl;
      QgsMapCanvas *canvas = canvasCtl.canvas();
      QVERIFY( canvas != nullptr );
      canvas->resize( 500, 500 );
      canvas->setDestinationCrs( QgsCoordinateReferenceSystem::fromWkt( DataCatalog::localGridCrsWkt() ) );
      const auto loaded = SourceSink::loadIntoProject( gpkg, doc.title, doc.binding.unitId, &canvasCtl );
      QVERIFY2( loaded.hasValue(), qPrintable( loaded.message() ) );
      canvas->setExtent( QgsRectangle( 0, 0, 1000, 1000 ) );
      canvas->refresh();

      QgsProject *proj = canvas->project() ? canvas->project() : QgsProject::instance();
      QgsSnappingConfig cfg( proj );
      cfg.setEnabled( true );
      cfg.setMode( Qgis::SnappingMode::AllLayers );
      cfg.setTypeFlag( Qgis::SnappingType::Vertex );
      cfg.setTolerance( 20.0 );
      cfg.setUnits( Qgis::MapToolUnit::Pixels );
      proj->setSnappingConfig( cfg );
      canvas->snappingUtils()->setConfig( cfg );

      QgsPointLocator::Match warm;
      for ( int i = 0; i < 200 && !warm.isValid(); ++i )
      {
        warm = canvas->snappingUtils()->snapToMap( QgsPointXY( 500.0, 500.0 ) );
        if ( !warm.isValid() ) QTest::qWait( 10 );
      }
      QVERIFY2( warm.isValid(), "snap locator ready" );

      SourceSink::SourceSinkCanvasToolHost host;
      QVERIFY( host.startSourceCapture( &canvasCtl, doc.binding.unitId ).hasValue() );
      QVERIFY( qobject_cast<QgsMapToolCapture *>( canvas->mapTool() ) != nullptr );
      QSignalSpy srcSpy( &host, &SourceSink::SourceSinkCanvasToolHost::sourceCaptured );
      const QPoint nearAnchor = canvasPxOf( canvas, QPointF( 504.0, 496.0 ) );
      const QPoint eastTarget = canvasPxOf( canvas, QPointF( 700.0, 500.0 ) );
      dragMouse( canvas, nearAnchor, eastTarget );
      QCOMPARE( srcSpy.count(), 1 );
      const QPointF snappedPt = srcSpy.first().at( 0 ).toPointF();
      QVERIFY2( std::abs( snappedPt.x() - 500.0 ) < 1e-4 && std::abs( snappedPt.y() - 500.0 ) < 1e-4,
                "SourcePointAzimuthTool must snap to nearby vertex via QgsMapToolCapture" );
      host.stopCapture();

      // Disable snapping for polygon area tests
      cfg.setEnabled( false );
      proj->setSnappingConfig( cfg );
      canvas->snappingUtils()->setConfig( cfg );

      QVERIFY( host.startSinkCapture( &canvasCtl, doc.binding.unitId ).hasValue() );
      QVERIFY( qobject_cast<QgsMapToolCapture *>( canvas->mapTool() ) != nullptr );
      QSignalSpy snkSpy( &host, &SourceSink::SourceSinkCanvasToolHost::sinkCaptured );
      QSignalSpy errSpy( &host, &SourceSink::SourceSinkCanvasToolHost::captureError );

      auto drawPoly = [&]( const QVector<QPointF> &pts ) {
        for ( const QPointF &p : pts )
        {
          const QPoint px = canvasPxOf( canvas, p );
          sendMouse( canvas, QEvent::MouseButtonPress, px, Qt::LeftButton, Qt::LeftButton );
          sendMouse( canvas, QEvent::MouseButtonRelease, px, Qt::LeftButton, Qt::NoButton );
        }
        const QPoint lastPx = canvasPxOf( canvas, pts.last() );
        sendMouse( canvas, QEvent::MouseButtonPress, lastPx, Qt::RightButton, Qt::RightButton );
        sendMouse( canvas, QEvent::MouseButtonRelease, lastPx, Qt::RightButton, Qt::NoButton );
      };

      // 1. Default AllowIntersections: full overlapping rectangle captured
      proj->setAvoidIntersectionsMode( Qgis::AvoidIntersectionsMode::AllowIntersections );
      drawPoly( { { 300, 100 }, { 600, 100 }, { 600, 400 }, { 300, 400 } } );
      QCOMPARE( snkSpy.count(), 1 );
      const QPolygonF allowPoly = snkSpy.last().at( 0 ).value<QPolygonF>();
      QVERIFY( allowPoly.boundingRect().width() > 280.0 );

      // 2. AvoidIntersectionsCurrentLayer: clipped to [400..600]
      proj->setAvoidIntersectionsMode( Qgis::AvoidIntersectionsMode::AvoidIntersectionsCurrentLayer );
      QVERIFY( host.startSinkCapture( &canvasCtl, doc.binding.unitId ).hasValue() );
      drawPoly( { { 300, 100 }, { 600, 100 }, { 600, 400 }, { 300, 400 } } );
      QCOMPARE( snkSpy.count(), 2 );
      const QPolygonF clippedPoly = snkSpy.last().at( 0 ).value<QPolygonF>();
      QVERIFY2( clippedPoly.boundingRect().left() >= 395.0,
                "AvoidIntersectionsCurrentLayer must clip overlap against existing sink" );

      // 3. Self-intersecting bowtie sink is refused with captureError
      proj->setAvoidIntersectionsMode( Qgis::AvoidIntersectionsMode::AllowIntersections );
      QVERIFY( host.startSinkCapture( &canvasCtl, doc.binding.unitId ).hasValue() );
      drawPoly( { { 650, 650 }, { 850, 850 }, { 850, 650 }, { 650, 850 } } );
      QCOMPARE( snkSpy.count(), 2 );
      QVERIFY( errSpy.count() >= 1 );

      host.stopCapture();
      SourceSink::removeFromProject( doc.binding.unitId, &canvasCtl );
    }

    void snapOntoCompanionSeismicMarkerAutoAttachesOriginProvenance()
    {
      QgisCanvasController canvasCtl;
      QgsMapCanvas *canvas = canvasCtl.canvas();
      QVERIFY( canvas != nullptr );
      canvas->resize( 500, 500 );
      const QgsCoordinateReferenceSystem crs = QgsCoordinateReferenceSystem::fromWkt( DataCatalog::localGridCrsWkt() );
      canvas->setDestinationCrs( crs );
      QgsProject *proj = canvas->project() ? canvas->project() : QgsProject::instance();
      const auto cleanupProj = qScopeGuard( [&] { proj->removeAllMapLayers(); } );

      auto *mkLayer = new QgsVectorLayer( QStringLiteral( "Point" ), QStringLiteral( "companion_markers" ),
                                          QStringLiteral( "memory" ) );
      mkLayer->setCrs( crs );
      QVERIFY( mkLayer->isValid() );
      QList<QgsField> fields;
      fields.append( QgsField( QStringLiteral( "featureKey" ), QMetaType::QString ) );
      fields.append( QgsField( QStringLiteral( "label" ), QMetaType::QString ) );
      fields.append( QgsField( QStringLiteral( "role" ), QMetaType::QString ) );
      fields.append( QgsField( QStringLiteral( "sectionId" ), QMetaType::QString ) );
      fields.append( QgsField( QStringLiteral( "markerId" ), QMetaType::QString ) );
      fields.append( QgsField( QStringLiteral( "twtMs" ), QMetaType::Double ) );
      fields.append( QgsField( QStringLiteral( "extraJson" ), QMetaType::QString ) );
      mkLayer->dataProvider()->addAttributes( fields );
      mkLayer->updateFields();

      QgsFeature feat( mkLayer->fields() );
      feat.setGeometry( QgsGeometry::fromPointXY( QgsPointXY( 500.0, 500.0 ) ) );
      feat.setAttribute( QStringLiteral( "featureKey" ), QStringLiteral( "mk-9" ) );
      feat.setAttribute( QStringLiteral( "label" ), QStringLiteral( "亮点9" ) );
      feat.setAttribute( QStringLiteral( "role" ), QStringLiteral( "seismic_marker" ) );
      feat.setAttribute( QStringLiteral( "sectionId" ), QStringLiteral( "sec-9" ) );
      feat.setAttribute( QStringLiteral( "markerId" ), QStringLiteral( "mk-9" ) );
      feat.setAttribute( QStringLiteral( "twtMs" ), 1412.5 );
      feat.setAttribute( QStringLiteral( "extraJson" ),
                         QStringLiteral( R"({"sectionName":"IL-200","markerName":"亮点9","depthM":2100.0,"stratumName":"T2"})" ) );
      QgsFeatureList fl{ feat };
      mkLayer->dataProvider()->addFeatures( fl );
      mkLayer->updateExtents();
      proj->addMapLayer( mkLayer );

      canvas->setExtent( QgsRectangle( 0, 0, 1000, 1000 ) );
      canvas->refresh();

      QgsSnappingConfig cfg( proj );
      cfg.setEnabled( true );
      cfg.setMode( Qgis::SnappingMode::AllLayers );
      cfg.setTypeFlag( Qgis::SnappingType::Vertex );
      cfg.setTolerance( 20.0 );
      cfg.setUnits( Qgis::MapToolUnit::Pixels );
      proj->setSnappingConfig( cfg );
      canvas->snappingUtils()->setConfig( cfg );

      QgsPointLocator::Match warm;
      for ( int i = 0; i < 200 && !warm.isValid(); ++i )
      {
        warm = canvas->snappingUtils()->snapToMap( QgsPointXY( 500.0, 500.0 ) );
        if ( !warm.isValid() ) QTest::qWait( 10 );
      }
      QVERIFY2( warm.isValid(), "companion marker snap locator ready" );

      SourceSink::SourceSinkCanvasToolHost host;
      QVERIFY( host.startSourceCapture( &canvasCtl ).hasValue() );
      qRegisterMetaType<SourceSink::SourceOriginProvenance>( "SourceSink::SourceOriginProvenance" );
      QSignalSpy originSpy( &host, &SourceSink::SourceSinkCanvasToolHost::sourceCapturedWithOrigin );
      const QPoint nearMarker = canvasPxOf( canvas, QPointF( 504.0, 496.0 ) );
      const QPoint eastTarget = canvasPxOf( canvas, QPointF( 700.0, 500.0 ) );
      dragMouse( canvas, nearMarker, eastTarget );
      QCOMPARE( originSpy.count(), 1 );
      const auto origin = originSpy.first().at( 2 ).value<SourceSink::SourceOriginProvenance>();
      QCOMPARE( origin.kind, SourceSink::OriginKind::SeismicMarker );
      QCOMPARE( origin.sectionId, QStringLiteral( "sec-9" ) );
      QCOMPARE( origin.sectionTitle, QStringLiteral( "IL-200" ) );
      QCOMPARE( origin.markerId, QStringLiteral( "mk-9" ) );
      QCOMPARE( origin.markerLabel, QStringLiteral( "亮点9" ) );
      QVERIFY( std::abs( origin.twtMs - 1412.5 ) < 1e-6 );
      QVERIFY( std::abs( origin.depthM - 2100.0 ) < 1e-6 );
      QCOMPARE( origin.horizonName, QStringLiteral( "T2" ) );
      host.stopCapture();
    }

    void referenceLoaderAndCanvasRenderBothSourceArrowAndSinkPolygon()
    {
      QTemporaryDir tmp;
      QVERIFY( tmp.isValid() );
      const QString gpkg = tmp.filePath( QStringLiteral( "ss_ref.gpkg" ) );
      SourceSink::SystemDocument doc;
      doc.title = QStringLiteral( "SQ1 源汇参考" );
      doc.crsWkt = DataCatalog::localGridCrsWkt();
      doc.binding.unitId = QStringLiteral( "sfu-ref" );
      doc.binding.unitPath = QStringLiteral( "SQ1" );
      SourceSink::SourceFeature s;
      s.id = QStringLiteral( "src-1" );
      s.name = QStringLiteral( "北西物源" );
      s.point = QPointF( 200.0, 400.0 );
      s.azimuthDeg = 135.0;
      doc.sources.append( s );
      SourceSink::SinkFeature k;
      k.id = QStringLiteral( "snk-1" );
      k.name = QStringLiteral( "湖盆汇" );
      k.polygon = QPolygonF{ { 300, 100 }, { 500, 100 }, { 500, 300 }, { 300, 300 } };
      doc.sinks.append( k );
      QVERIFY2( SourceSink::SourceSinkStore::writeGpkg( gpkg, doc ).hasValue(), "writeGpkg" );

      LayerDeclaration decl;
      decl.layerId = QStringLiteral( "sourcesink.asset-ref" );
      decl.type = QStringLiteral( "vector" );
      decl.source = gpkg + QStringLiteral( "|layername=sources" );
      decl.title = doc.title;
      decl.group = PaleoLayerVocabulary::kSourceSinkRefGroup;

      QgsMapLayer *loaded = MappingReferenceLoader::load( decl, nullptr, QString() );
      QVERIFY( loaded != nullptr );
      QVERIFY( loaded->customProperty( QStringLiteral( "paleo.sourceSinkRef" ) ).toBool() );

      QgsMapCanvas mainCanvas;
      MappingReferenceCanvas refCanvas( &mainCanvas, QgsProject::instance() );
      QSignalSpy legendSpy( &refCanvas, &MappingReferenceCanvas::legendChanged );
      QVariantMap meta;
      meta.insert( QStringLiteral( "kind" ), QStringLiteral( "source_sink_system" ) );
      refCanvas.setReference( loaded, meta );
      QVERIFY( refCanvas.hasReference() );
      QCOMPARE( refCanvas.canvas()->layers().size(), 2 );
      QVERIFY( !legendSpy.isEmpty() );
      QCOMPARE( legendSpy.last().first().toList().size(), 2 );

      refCanvas.clearReference();
      QVERIFY( !refCanvas.hasReference() );
      QCOMPARE( refCanvas.canvas()->layers().size(), 0 );
    }

    void multiMap2DViewHostIndependentMapThemesDoNotInterfere()
    {
      QTemporaryDir tmp;
      QVERIFY( tmp.isValid() );
      QgisProjectService projectSvc;
      QVERIFY( projectSvc.createProject( tmp.filePath( QStringLiteral( "themes.qgz" ) ) ) );
      QgsProject *proj = projectSvc.project();
      const auto cleanupProj = qScopeGuard( [&] { proj->clear(); } );

      auto *l1 = new QgsVectorLayer( QStringLiteral( "Point" ), QStringLiteral( "L1" ), QStringLiteral( "memory" ) );
      auto *l2 = new QgsVectorLayer( QStringLiteral( "Point" ), QStringLiteral( "L2" ), QStringLiteral( "memory" ) );
      QVERIFY( l1->isValid() && l2->isValid() );
      proj->addMapLayer( l1 );
      proj->addMapLayer( l2 );

      Map2DViewHost hostA( &projectSvc );
      Map2DViewHost hostB( &projectSvc );
      QCoreApplication::processEvents();
      QCOMPARE( hostA.layerCount(), 2 );
      QCOMPARE( hostB.layerCount(), 2 );

      // Pin hostA to "ThemeBoth" (L1 + L2)
      QCOMPARE( hostA.captureCurrentVisibilityAsTheme( QStringLiteral( "ThemeBoth" ) ),
                QStringLiteral( "ThemeBoth" ) );
      QCOMPARE( hostA.activeMapTheme(), QStringLiteral( "ThemeBoth" ) );

      // Hide L2 in project layer tree -> hostA keeps 2 layers, hostB (live) drops to 1
      auto *n1 = proj->layerTreeRoot()->findLayer( l1->id() );
      auto *n2 = proj->layerTreeRoot()->findLayer( l2->id() );
      QVERIFY( n1 && n2 );
      n2->setItemVisibilityChecked( false );
      QCoreApplication::processEvents();
      QCOMPARE( hostA.layerCount(), 2 );
      QCOMPARE( hostB.layerCount(), 1 );

      // Pin hostB to "ThemeOnlyL1" (L1 only), then flip global tree to L2 only
      QCOMPARE( hostB.captureCurrentVisibilityAsTheme( QStringLiteral( "ThemeOnlyL1" ) ),
                QStringLiteral( "ThemeOnlyL1" ) );
      n1->setItemVisibilityChecked( false );
      n2->setItemVisibilityChecked( true );
      QCoreApplication::processEvents();
      QCOMPARE( hostA.layerCount(), 2 );
      QCOMPARE( hostB.layerCount(), 1 );

      // Switch hostB back to following the live tree -> sees only L2 (1 layer)
      QVERIFY( hostB.setMapTheme( QString() ) );
      QVERIFY( hostB.activeMapTheme().isEmpty() );
      QCOMPARE( hostB.layerCount(), 1 );
      QCOMPARE( hostA.layerCount(), 2 );
      QVERIFY( hostA.availableMapThemes().contains( QStringLiteral( "ThemeBoth" ) ) );
      QVERIFY( hostA.availableMapThemes().contains( QStringLiteral( "ThemeOnlyL1" ) ) );
    }

    void map2DViewHostLayerTreeSurvivesThemeSwitch()
    {
      QTemporaryDir tmp;
      QVERIFY( tmp.isValid() );
      QgisProjectService projectSvc;
      QVERIFY( projectSvc.createProject( tmp.filePath( QStringLiteral( "theme_tree.qgz" ) ) ) );
      QgsProject *proj = projectSvc.project();
      const auto cleanupProj = qScopeGuard( [&] { proj->clear(); } );
      auto *l1 = new QgsVectorLayer( QStringLiteral( "Point" ), QStringLiteral( "L1" ), QStringLiteral( "memory" ) );
      QVERIFY( l1->isValid() );
      proj->addMapLayer( l1 );

      Map2DViewHost host( &projectSvc );
      std::unique_ptr<QWidget> tree( host.createLayerTreeWidget( nullptr ) );
      auto *view = tree ? tree->findChild<QgsLayerTreeView *>( QStringLiteral( "map2dLayerList" ) ) : nullptr;
      QVERIFY( view != nullptr );
      QVERIFY( view->model() != nullptr );

      // 主题 A → 跟随主树 → 主题 A：旧镜像析构不得摘掉刚绑定的新模型。
      QCOMPARE( host.captureCurrentVisibilityAsTheme( QStringLiteral( "TreeThemeA" ) ),
                QStringLiteral( "TreeThemeA" ) );
      QCoreApplication::processEvents();
      QVERIFY( view->model() != nullptr );
      QVERIFY( host.setMapTheme( QString() ) );
      QCoreApplication::processEvents();
      QVERIFY2( view->model() != nullptr, "destroyed old mirror must not detach new model" );
      QVERIFY( host.setMapTheme( QStringLiteral( "TreeThemeA" ) ) );
      QCoreApplication::processEvents();
      QVERIFY( view->model() != nullptr );
    }

    void nativeSessionReadOnlyDetachAndMonotonicIds()
    {
      QTemporaryDir tmp;
      QVERIFY( tmp.isValid() );
      QgisCanvasController canvasCtl;
      QgsMapCanvas *canvas = canvasCtl.canvas();
      QVERIFY( canvas != nullptr );

      SourceSink::SystemDocument doc;
      doc.title = QStringLiteral( "RO Test" );
      doc.crsWkt = DataCatalog::localGridCrsWkt();
      doc.binding.unitId = QStringLiteral( "unit-ro-test" );
      SourceSink::SourceFeature s1;
      s1.id = QStringLiteral( "src-live-1" );
      s1.name = QStringLiteral( "S1" );
      s1.point = QPointF( 500000.0, 3500000.0 );
      doc.sources.append( s1 );
      const QString gpkg = tmp.filePath( QStringLiteral( "ss_ro.gpkg" ) );
      QVERIFY( SourceSink::SourceSinkStore::writeGpkg( gpkg, doc ).hasValue() );

      const auto loaded = SourceSink::loadIntoProject( gpkg, doc.title, doc.binding.unitId, &canvasCtl );
      QVERIFY2( loaded.hasValue(), qPrintable( loaded.message() ) );
      QgsProject *proj = canvas->project() ? canvas->project() : QgsProject::instance();
      QVERIFY( proj != nullptr );
      auto *srcLayer = qobject_cast<QgsVectorLayer *>( proj->mapLayer( loaded.value().sourcesLayerId ) );
      auto *snkLayer = qobject_cast<QgsVectorLayer *>( proj->mapLayer( loaded.value().sinksLayerId ) );
      QVERIFY( srcLayer && snkLayer );

      SourceSink::SourceSinkNativeSession session;
      QVERIFY( session.attach( doc.binding.unitId, srcLayer->id(), snkLayer->id(), &canvasCtl, false ) );
      // Lazy edit contract (§2.3): attach does not enter editable state until first write.
      QVERIFY( !srcLayer->isEditable() && !snkLayer->isEditable() );

      // Modify layer then switch to read-only: must exit editable state and lock both layers.
      SourceSink::SourceFeature s2;
      s2.id = QStringLiteral( "src-live-2" );
      s2.name = QStringLiteral( "S2" );
      s2.point = QPointF( 500100.0, 3500100.0 );
      QVERIFY( session.addSourceFeature( s2 ).hasValue() );
      QVERIFY( srcLayer->isEditable() );
      session.setReadOnly( true );
      QVERIFY( session.isReadOnly() );
      QVERIFY( !srcLayer->isEditable() );
      QVERIFY( !snkLayer->isEditable() );
      QVERIFY( srcLayer->readOnly() );
      QVERIFY( snkLayer->readOnly() );

      // Re-enable editing, delete src-live-1 (lazily enters edit mode), and add external feature without feature_id -> must get unique ID.
      session.setReadOnly( false );
      QVERIFY( !srcLayer->readOnly() && !snkLayer->readOnly() );
      QVERIFY( session.removeFeature( QStringLiteral( "src-live-1" ) ).hasValue() );
      QVERIFY( srcLayer->isEditable() );
      srcLayer->beginEditCommand( QStringLiteral( "ext" ) );
      QgsFeature ext( srcLayer->fields() );
      ext.setGeometry( QgsGeometry::fromPointXY( QgsPointXY( 500200.0, 3500200.0 ) ) );
      QVERIFY( srcLayer->addFeature( ext ) );
      srcLayer->endEditCommand();
      QVector<SourceSink::SourceFeature> liveSrc;
      QVector<SourceSink::SinkFeature> liveSnk;
      QVERIFY( session.readLiveFeatures( &liveSrc, &liveSnk ) );
      QCOMPARE( liveSrc.size(), 2 );
      QVERIFY( liveSrc[0].id != liveSrc[1].id );

      // detach(false) must roll back both layers out of editable state.
      QVERIFY( session.detach( false ).hasValue() );
      QVERIFY( !srcLayer->isEditable() );
      QVERIFY( !snkLayer->isEditable() );
      SourceSink::removeFromProject( doc.binding.unitId, &canvasCtl );
    }

    void nativeSessionProvenanceUsesEditBufferWhenEditable()
    {
      QTemporaryDir tmp;
      QVERIFY( tmp.isValid() );
      QgisCanvasController canvasCtl;
      SourceSink::SystemDocument doc;
      doc.title = QStringLiteral( "Provenance EditBuffer Test" );
      doc.crsWkt = DataCatalog::localGridCrsWkt();
      doc.binding.unitId = QStringLiteral( "unit-prov-test" );
      SourceSink::SourceFeature s1;
      s1.id = QStringLiteral( "src-prov-1" );
      s1.name = QStringLiteral( "S1" );
      s1.point = QPointF( 500000.0, 3500000.0 );
      doc.sources.append( s1 );
      SourceSink::SinkFeature k1;
      k1.id = QStringLiteral( "snk-prov-1" );
      k1.name = QStringLiteral( "K1" );
      k1.polygon = QPolygonF{ { 500100.0, 3500100.0 }, { 500200.0, 3500100.0 },
                              { 500200.0, 3500200.0 }, { 500100.0, 3500200.0 } };
      doc.sinks.append( k1 );
      const QString gpkg = tmp.filePath( QStringLiteral( "ss_prov.gpkg" ) );
      QVERIFY( SourceSink::SourceSinkStore::writeGpkg( gpkg, doc ).hasValue() );
      const auto loaded = SourceSink::loadIntoProject( gpkg, doc.title, doc.binding.unitId, &canvasCtl );
      QVERIFY2( loaded.hasValue(), qPrintable( loaded.message() ) );
      QgsProject *proj = canvasCtl.canvas()->project() ? canvasCtl.canvas()->project() : QgsProject::instance();
      auto *srcLayer = qobject_cast<QgsVectorLayer *>( proj->mapLayer( loaded.value().sourcesLayerId ) );
      QVERIFY( srcLayer );

      SourceSink::SourceSinkNativeSession session;
      QVERIFY( session.attach( doc.binding.unitId, srcLayer->id(), loaded.value().sinksLayerId, &canvasCtl, false ) );

      SourceSink::SourceOriginProvenance o1;
      o1.sectionTitle = QStringLiteral( "sec-a" );
      o1.markerLabel = QStringLiteral( "persisted" );
      QVERIFY( session.updateSourceProvenance( s1.id, o1 ).hasValue() );
      QVERIFY( !srcLayer->isEditable() );

      QVERIFY( srcLayer->startEditing() );
      SourceSink::SourceOriginProvenance o2 = o1;
      o2.markerLabel = QStringLiteral( "in-buffer" );
      QVERIFY( session.updateSourceProvenance( s1.id, o2 ).hasValue() );
      QVector<SourceSink::SourceFeature> liveSrc, liveAfter;
      QVector<SourceSink::SinkFeature> liveSnk;
      QVERIFY( session.readLiveFeatures( &liveSrc, &liveSnk ) );
      QVERIFY( liveSrc.value( 0 ).origin.markerLabel == QStringLiteral( "in-buffer" ) );

      // 回滚编辑缓冲：若此前绕过 editBuffer 直写了 provider，此处会读到 "in-buffer"。
      srcLayer->rollBack();
      QVERIFY( session.readLiveFeatures( &liveAfter, &liveSnk ) );
      QCOMPARE( liveAfter.value( 0 ).origin.markerLabel, QStringLiteral( "persisted" ) );

      // 汇路径同口径：非编辑态写 provider，编辑态必须走编辑缓冲并可回滚。
      auto *snkLayer = qobject_cast<QgsVectorLayer *>( proj->mapLayer( loaded.value().sinksLayerId ) );
      QVERIFY( snkLayer );
      SourceSink::SinkOriginProvenance kOrigin;
      kOrigin.kind = SourceSink::SinkOriginKind::PaleogeographicMap;
      kOrigin.mapAssetId = QStringLiteral( "map-asset-1" );
      kOrigin.mapTitle = QStringLiteral( "persisted-title" );
      QVERIFY( session.updateSinkProvenance( k1.id, kOrigin ).hasValue() );
      QVERIFY( !snkLayer->isEditable() );

      QVERIFY( snkLayer->startEditing() );
      SourceSink::SinkOriginProvenance kInBuffer = kOrigin;
      kInBuffer.mapTitle = QStringLiteral( "in-buffer-title" );
      QVERIFY( session.updateSinkProvenance( k1.id, kInBuffer ).hasValue() );
      QVector<SourceSink::SourceFeature> liveSrc2;
      QVector<SourceSink::SinkFeature> liveSnk2;
      QVERIFY( session.readLiveFeatures( &liveSrc2, &liveSnk2 ) );
      QCOMPARE( liveSnk2.value( 0 ).origin.mapTitle, QStringLiteral( "in-buffer-title" ) );

      snkLayer->rollBack();
      QVector<SourceSink::SourceFeature> liveSrc3;
      QVector<SourceSink::SinkFeature> liveSnk3;
      QVERIFY( session.readLiveFeatures( &liveSrc3, &liveSnk3 ) );
      QCOMPARE( liveSnk3.value( 0 ).origin.mapTitle, QStringLiteral( "persisted-title" ) );

      QVERIFY( session.detach( false ).hasValue() );
      SourceSink::removeFromProject( doc.binding.unitId, &canvasCtl );
    }

    void nativeSessionCommitFailureIsAtomicAndKeepsEditBuffers()
    {
      QTemporaryDir tmp;
      QVERIFY( tmp.isValid() );
      QgisCanvasController canvasCtl;
      QgsMapCanvas *canvas = canvasCtl.canvas();
      QVERIFY( canvas != nullptr );

      SourceSink::SystemDocument doc;
      doc.title = QStringLiteral( "Atomic Commit Test" );
      doc.crsWkt = DataCatalog::localGridCrsWkt();
      doc.binding.unitId = QStringLiteral( "unit-atomic-test" );
      SourceSink::SourceFeature initialSource;
      initialSource.id = QStringLiteral( "src-committed" );
      initialSource.name = QStringLiteral( "已提交源" );
      initialSource.point = QPointF( 500000.0, 3500000.0 );
      doc.sources.append( initialSource );
      SourceSink::SinkFeature initialSink;
      initialSink.id = QStringLiteral( "snk-committed" );
      initialSink.name = QStringLiteral( "已提交汇" );
      initialSink.polygon = QPolygonF{ { 500000.0, 3500000.0 }, { 500100.0, 3500000.0 },
                                       { 500100.0, 3500100.0 }, { 500000.0, 3500100.0 } };
      doc.sinks.append( initialSink );
      const QString gpkg = tmp.filePath( QStringLiteral( "ss_atomic.gpkg" ) );
      QVERIFY( SourceSink::SourceSinkStore::writeGpkg( gpkg, doc ).hasValue() );

      // 让汇层 commit 在数据库约束上确定失败：新编辑写入重复的 feature_id。
      GDALDatasetH rawDs = GDALOpenEx( gpkg.toUtf8().constData(), GDAL_OF_UPDATE | GDAL_OF_VECTOR,
                                       nullptr, nullptr, nullptr );
      QVERIFY( rawDs != nullptr );
      CPLErrorReset();
      OGRLayerH sqlRows = GDALDatasetExecuteSQL(
          rawDs, "CREATE UNIQUE INDEX ux_sourcesink_test_sinks_feature_id ON sinks(feature_id)",
          nullptr, "SQLITE" );
      if ( sqlRows )
        GDALDatasetReleaseResultSet( rawDs, sqlRows );
      QVERIFY2( CPLGetLastErrorType() < CE_Failure, CPLGetLastErrorMsg() );

      // CREATE INDEX 对无结果 SQL 也可能返回 nullptr；必须读 sqlite_master 证明约束真的存在，
      // 不能把“没有 CPL 错误”误当成约束注入成功。
      CPLErrorReset();
      OGRLayerH indexRows = GDALDatasetExecuteSQL(
          rawDs, "SELECT name FROM sqlite_master WHERE type='index' AND name='ux_sourcesink_test_sinks_feature_id'",
          nullptr, "SQLITE" );
      QVERIFY2( CPLGetLastErrorType() < CE_Failure, CPLGetLastErrorMsg() );
      QVERIFY( indexRows != nullptr );
      QCOMPARE( OGR_L_GetFeatureCount( indexRows, 1 ), 1 );
      GDALDatasetReleaseResultSet( rawDs, indexRows );
      QCOMPARE( GDALClose( rawDs ), CE_None );

      const auto loaded = SourceSink::loadIntoProject( gpkg, doc.title, doc.binding.unitId, &canvasCtl );
      QVERIFY2( loaded.hasValue(), qPrintable( loaded.message() ) );
      QgsProject *proj = canvas->project() ? canvas->project() : QgsProject::instance();
      QVERIFY( proj != nullptr );
      auto *srcLayer = qobject_cast<QgsVectorLayer *>( proj->mapLayer( loaded.value().sourcesLayerId ) );
      auto *snkLayer = qobject_cast<QgsVectorLayer *>( proj->mapLayer( loaded.value().sinksLayerId ) );
      QVERIFY( srcLayer && snkLayer );

      SourceSink::SourceSinkNativeSession session;
      QVERIFY( session.attach( doc.binding.unitId, srcLayer->id(), snkLayer->id(), &canvasCtl, false ) );

      SourceSink::SourceFeature newSource;
      newSource.id = QStringLiteral( "src-uncommitted" );
      newSource.name = QStringLiteral( "不应落盘源" );
      newSource.point = QPointF( 500200.0, 3500200.0 );
      QVERIFY( session.addSourceFeature( newSource ).hasValue() );
      SourceSink::SinkFeature duplicateSink;
      duplicateSink.id = initialSink.id;
      duplicateSink.name = QStringLiteral( "触发约束失败汇" );
      duplicateSink.polygon = QPolygonF{ { 500200.0, 3500200.0 }, { 500300.0, 3500200.0 },
                                         { 500300.0, 3500300.0 }, { 500200.0, 3500300.0 } };
      QVERIFY( session.addSinkFeature( duplicateSink ).hasValue() );

      // 模拟属性表新增字段并填写值：提交失败按快照恢复后，字段与值都不得丢失。
      QVERIFY( srcLayer->addAttribute( QgsField( QStringLiteral( "user_memo" ), QMetaType::QString ) ) );
      const int memoIdx = srcLayer->fields().indexFromName( QStringLiteral( "user_memo" ) );
      QVERIFY( memoIdx >= 0 );
      bool memoFilled = false;
      QgsFeatureIterator memoIt = srcLayer->getFeatures();
      QgsFeature memoFeature;
      while ( memoIt.nextFeature( memoFeature ) )
      {
        QVERIFY( srcLayer->changeAttributeValue( memoFeature.id(), memoIdx, QStringLiteral( "手工备注" ) ) );
        memoFilled = true;
      }
      QVERIFY( memoFilled );

      const paleo::VoidResult flush = session.flushToGpkg( true );
      QVERIFY( !flush.hasValue() );
      QCOMPARE( flush.code(), QStringLiteral( "sourcesink.flush_failed" ) );
      QVERIFY( !flush.message().isEmpty() );

      // 同一 GPKG 的双层提交必须数据库级原子：源层新增不得因先 commit 而单独落盘。
      const auto disk = SourceSink::SourceSinkStore::readGpkg( gpkg );
      QVERIFY2( disk.hasValue(), qPrintable( disk.message() ) );
      QCOMPARE( disk.value().sources.size(), 1 );
      QCOMPARE( disk.value().sinks.size(), 1 );
      QCOMPARE( disk.value().sources.constFirst().id, initialSource.id );
      QCOMPARE( disk.value().sinks.constFirst().id, initialSink.id );

      // commit 失败不能 rollback 用户编辑缓冲；两层内存编辑都保留，可修正后重试。
      QVERIFY( srcLayer->isEditable() );
      QVERIFY( snkLayer->isEditable() );
      QVERIFY( srcLayer->isModified() );
      QVERIFY( snkLayer->isModified() );
      QVector<SourceSink::SourceFeature> liveSrc;
      QVector<SourceSink::SinkFeature> liveSnk;
      QVERIFY( session.readLiveFeatures( &liveSrc, &liveSnk ) );
      QCOMPARE( liveSrc.size(), 2 );
      QCOMPARE( liveSnk.size(), 2 );

      // 属性表新增字段及其值必须随快照恢复保留（不允许领域快照有损重建吞掉用户列）。
      const int memoIdxAfter = srcLayer->fields().indexFromName( QStringLiteral( "user_memo" ) );
      QVERIFY( memoIdxAfter >= 0 );
      bool memoSurvived = false;
      QgsFeatureIterator memoCheckIt = srcLayer->getFeatures();
      QgsFeature memoCheckFeature;
      while ( memoCheckIt.nextFeature( memoCheckFeature ) )
      {
        if ( memoCheckFeature.attribute( memoIdxAfter ).toString() == QStringLiteral( "手工备注" ) )
          memoSurvived = true;
      }
      QVERIFY( memoSurvived );

      // 用第二个 SQLite/GDAL 写事务锁住同一 GPKG，让只读刷盘的数据库事务确定失败，覆盖 fail-closed 出口。
      GDALDatasetH lockDs = GDALOpenEx( gpkg.toUtf8().constData(), GDAL_OF_UPDATE | GDAL_OF_VECTOR,
                                        nullptr, nullptr, nullptr );
      QVERIFY( lockDs != nullptr );
      CPLErrorReset();
      OGRLayerH beginRows = GDALDatasetExecuteSQL( lockDs, "BEGIN IMMEDIATE", nullptr, "SQLITE" );
      if ( beginRows )
        GDALDatasetReleaseResultSet( lockDs, beginRows );
      QVERIFY2( CPLGetLastErrorType() < CE_Failure, CPLGetLastErrorMsg() );

      // 只读切换复用同一受保护刷盘路径：失败有错误出口，且同样不得静默丢编辑。
      // edit buffer 仍在时 QGIS 拒绝锁定编辑态图层，因此失败的只读切换必须整体不生效：
      // 会话保持可写并与图层实际状态一致，而不是落在“声称只读但图层可写”的假保护态。
      const paleo::VoidResult ro = session.setReadOnly( true );
      QVERIFY( !ro.hasValue() );
      QVERIFY( ro.message().contains( QStringLiteral( "未丢弃编辑缓冲" ) ) );
      QVERIFY( !session.isReadOnly() );
      QVERIFY( !srcLayer->readOnly() );
      QVERIFY( !snkLayer->readOnly() );
      QVERIFY( srcLayer->isEditable() );
      QVERIFY( snkLayer->isEditable() );
      QVERIFY( srcLayer->isModified() );
      QVERIFY( snkLayer->isModified() );
      liveSrc.clear();
      liveSnk.clear();
      QVERIFY( session.readLiveFeatures( &liveSrc, &liveSnk ) );
      QCOMPARE( liveSrc.size(), 2 );
      QCOMPARE( liveSnk.size(), 2 );

      CPLErrorReset();
      OGRLayerH rollbackRows = GDALDatasetExecuteSQL( lockDs, "ROLLBACK", nullptr, "SQLITE" );
      if ( rollbackRows )
        GDALDatasetReleaseResultSet( lockDs, rollbackRows );
      QCOMPARE( GDALClose( lockDs ), CE_None );

      QVERIFY( session.setReadOnly( false ).hasValue() );

      // 修正唯一约束冲突后，用 allowCommit=false 验证实现仍走 QgsVectorLayer::commitChanges
      // 的壳层契约，而不是绕过 veto 直接写 provider。
      const int featureIdIdx = snkLayer->fields().indexOf( QStringLiteral( "feature_id" ) );
      const int nameIdx = snkLayer->fields().indexOf( QStringLiteral( "name" ) );
      QVERIFY( featureIdIdx >= 0 && nameIdx >= 0 );
      bool fixedDuplicate = false;
      QgsFeatureIterator liveIt = snkLayer->getFeatures();
      QgsFeature liveFeature;
      while ( liveIt.nextFeature( liveFeature ) )
      {
        if ( liveFeature.attribute( nameIdx ).toString() == QStringLiteral( "触发约束失败汇" ) )
        {
          QVERIFY( snkLayer->changeAttributeValue( liveFeature.id(), featureIdIdx, QStringLiteral( "snk-fixed" ) ) );
          fixedDuplicate = true;
          break;
        }
      }
      QVERIFY( fixedDuplicate );

      srcLayer->setAllowCommit( false );
      const paleo::VoidResult vetoedFlush = session.flushToGpkg( true );
      QVERIFY( !vetoedFlush.hasValue() );
      srcLayer->setAllowCommit( true );
      const auto vetoedDisk = SourceSink::SourceSinkStore::readGpkg( gpkg );
      QVERIFY( vetoedDisk.hasValue() );
      QCOMPARE( vetoedDisk.value().sources.size(), 1 );
      QCOMPARE( vetoedDisk.value().sinks.size(), 1 );
      liveSrc.clear();
      liveSnk.clear();
      QVERIFY( session.readLiveFeatures( &liveSrc, &liveSnk ) );
      QCOMPARE( liveSrc.size(), 2 );
      QCOMPARE( liveSnk.size(), 2 );

      // 解除 veto 后，同一显式事务路径应能把两层一起落盘；keepEditable 保持编辑态但清掉脏标记。
      QVERIFY( session.flushToGpkg( true ).hasValue() );
      const auto committedDisk = SourceSink::SourceSinkStore::readGpkg( gpkg );
      QVERIFY( committedDisk.hasValue() );
      QCOMPARE( committedDisk.value().sources.size(), 2 );
      QCOMPARE( committedDisk.value().sinks.size(), 2 );
      QVERIFY( srcLayer->isEditable() );
      QVERIFY( snkLayer->isEditable() );
      QVERIFY( !srcLayer->isModified() );
      QVERIFY( !snkLayer->isModified() );

      const paleo::VoidResult readonlyNow = session.setReadOnly( true );
      QVERIFY2( readonlyNow.hasValue(), qPrintable( readonlyNow.message() ) );
      QVERIFY( !srcLayer->isEditable() );
      QVERIFY( !snkLayer->isEditable() );

      QVERIFY( session.detach( false ).hasValue() );
      SourceSink::removeFromProject( doc.binding.unitId, &canvasCtl );
    }

    void restoreLayerEditSnapshotReplacesCaseConflictingRolledBackField()
    {
      QgsVectorLayer layer( QStringLiteral( "Point?field=Name:string" ),
                            QStringLiteral( "case-conflict-restore" ), QStringLiteral( "memory" ) );
      QVERIFY( layer.isValid() );
      QVERIFY( layer.startEditing() );
      const int originalIdx = layer.fields().indexFromName( QStringLiteral( "Name" ) );
      QVERIFY( originalIdx >= 0 );
      QVERIFY( layer.deleteAttribute( originalIdx ) );
      QVERIFY( layer.addAttribute( QgsField( QStringLiteral( "name" ), QMetaType::QString ) ) );

      const SourceSink::LayerEditSnapshot snapshot = SourceSink::captureLayerEditSnapshot( &layer );
      QVERIFY( SourceSink::restoreLayerEditSnapshot( &layer, snapshot ) );

      QVERIFY( layer.fields().indexFromName( QStringLiteral( "Name" ) ) < 0 );
      QVERIFY( layer.fields().indexFromName( QStringLiteral( "name" ) ) >= 0 );
      int caseInsensitiveCount = 0;
      for ( int i = 0; i < layer.fields().count(); ++i )
      {
        if ( layer.fields().at( i ).name().compare( QStringLiteral( "name" ), Qt::CaseInsensitive ) == 0 )
          ++caseInsensitiveCount;
      }
      QCOMPARE( caseInsensitiveCount, 1 );
    }

    void map2DViewHostEnsureExtentVisibleRejectsInvalidCrs()
    {
      QgisProjectService projectSvc;
      Map2DViewHost host( &projectSvc );
      auto *innerCanvas = host.findChild<QgsMapCanvas *>( QStringLiteral( "map2dViewInnerCanvas" ) );
      QVERIFY( innerCanvas != nullptr );
      innerCanvas->setDestinationCrs( QgsCoordinateReferenceSystem( QStringLiteral( "EPSG:32650" ) ) );
      host.setExtentRect( 500000.0, 3500000.0, 501000.0, 3501000.0 );

      double minX = 0.0, minY = 0.0, maxX = 0.0, maxY = 0.0;
      QVERIFY( host.currentExtent( &minX, &minY, &maxX, &maxY ) );

      // 非空但无效的 crsAuthId 不得静默回退为画布 CRS 数值（QG-04-F02）。
      QVERIFY( !host.ensureExtentVisible( 10.0, 20.0, 30.0, 40.0, QStringLiteral( "INVALID:CRS" ) ) );

      double afterMinX = 0.0, afterMinY = 0.0, afterMaxX = 0.0, afterMaxY = 0.0;
      QVERIFY( host.currentExtent( &afterMinX, &afterMinY, &afterMaxX, &afterMaxY ) );
      QCOMPARE( afterMinX, minX );
      QCOMPARE( afterMinY, minY );
      QCOMPARE( afterMaxX, maxX );
      QCOMPARE( afterMaxY, maxY );
    }

    void nativeEditingHoleSplitMergeUniqueIdsAndFullUndo()
    {
      QTemporaryDir tmp;
      QVERIFY( tmp.isValid() );
      const QString gpkg = tmp.filePath( QStringLiteral( "native_ss_v3.gpkg" ) );

      SourceSink::SystemDocument doc;
      doc.title = QStringLiteral( "原生编辑汇测试" );
      doc.crsWkt = DataCatalog::localGridCrsWkt();
      doc.binding.unitId = QStringLiteral( "sfu-ne" );
      SourceSink::SourceFeature s1;
      s1.id = QStringLiteral( "src-1" );
      s1.name = QStringLiteral( "源1" );
      s1.point = QPointF( 100.0, 100.0 );
      s1.azimuthDeg = 90.0;
      doc.sources.append( s1 );
      SourceSink::SinkFeature k1;
      k1.id = QStringLiteral( "snk-1" );
      k1.name = QStringLiteral( "汇1" );
      k1.polygon = QPolygonF{ { 0, 0 }, { 100, 0 }, { 100, 100 }, { 0, 100 } };
      doc.sinks.append( k1 );
      QVERIFY2( SourceSink::SourceSinkStore::writeGpkg( gpkg, doc ).hasValue(), "writeGpkg" );

      QgisCanvasController canvasCtl;
      QgsMapCanvas *canvas = canvasCtl.canvas();
      QVERIFY( canvas != nullptr );
      PaleoProjectStore projStore;
      projStore.setProjectPaths( tmp.filePath( QStringLiteral( "p.qgz" ) ),
                                 tmp.filePath( QStringLiteral( "p.gpkg" ) ),
                                 tmp.filePath( QStringLiteral( "m.sqlite" ) ) );
      QgisEditingService editSvc( &projStore );
      const auto loaded = SourceSink::loadIntoProject( gpkg, doc.title, doc.binding.unitId, &canvasCtl );
      QVERIFY2( loaded.hasValue(), qPrintable( loaded.message() ) );
      QgsProject *proj = canvas->project() ? canvas->project() : QgsProject::instance();
      auto *srcLayer = qobject_cast<QgsVectorLayer *>( proj->mapLayer( loaded.value().sourcesLayerId ) );
      auto *snkLayer = qobject_cast<QgsVectorLayer *>( proj->mapLayer( loaded.value().sinksLayerId ) );
      QVERIFY( srcLayer && snkLayer );
      QVERIFY( QgsWkbTypes::isMultiType( snkLayer->wkbType() ) );

      SourceSink::SourceSinkNativeSession session;
      session.setEditingService( &editSvc );
      QVERIFY( session.attach( doc.binding.unitId, srcLayer->id(), snkLayer->id(), &canvasCtl, false ) );
      QVERIFY( !srcLayer->isEditable() && !snkLayer->isEditable() );

      QVERIFY( editSvc.beginEdit( snkLayer ) );
      QVERIFY( editSvc.isServiceSession( snkLayer ) );
      const int idIdx = snkLayer->fields().indexOf( QStringLiteral( "feature_id" ) );
      QVERIFY( idIdx >= 0 );

      auto collectIds = [&]() {
        QStringList ids;
        QgsFeatureIterator it = snkLayer->getFeatures();
        QgsFeature f;
        while ( it.nextFeature( f ) )
          ids.append( f.attribute( idIdx ).toString() );
        ids.sort();
        return ids;
      };

      // Step 1: dig an interior hole in snk-1 via native edit command
      {
        QgsFeature f;
        QVERIFY( snkLayer->getFeatures().nextFeature( f ) );
        const QgsFeatureId origFid = f.id();
        QgsGeometry holed = f.geometry();
        const QgsPolylineXY holeRing{ { 20, 20 }, { 40, 20 }, { 40, 40 }, { 20, 40 }, { 20, 20 } };
        QCOMPARE( holed.addRing( holeRing ), Qgis::GeometryOperationResult::Success );
        snkLayer->beginEditCommand( QStringLiteral( "挖孔" ) );
        QVERIFY( snkLayer->changeGeometry( origFid, holed ) );
        snkLayer->endEditCommand();
      }
      QCOMPARE( snkLayer->undoStack()->count(), 1 );
      QCOMPARE( collectIds(), QStringList{ QStringLiteral( "snk-1" ) } );

      // Step 2: simulate split (new feature cloning snk-1) -> fresh unique ID in SAME single undo command
      {
        QgsFeature f;
        QVERIFY( snkLayer->getFeatures().nextFeature( f ) );
        QgsFeature copy( snkLayer->fields() );
        copy.setAttributes( f.attributes() );
        for ( int pk : snkLayer->primaryKeyAttributes() )
          copy.setAttribute( pk, QVariant() );
        copy.setGeometry( QgsGeometry::fromMultiPolygonXY(
            { { { { 50, 0 }, { 100, 0 }, { 100, 100 }, { 50, 100 }, { 50, 0 } } } } ) );
        QgsGeometry leftPart = QgsGeometry::fromMultiPolygonXY(
            { { { { 0, 0 }, { 50, 0 }, { 50, 100 }, { 0, 100 }, { 0, 0 } },
                { { 20, 20 }, { 40, 20 }, { 40, 40 }, { 20, 40 }, { 20, 20 } } } } );
        snkLayer->beginEditCommand( QStringLiteral( "分割汇" ) );
        QVERIFY( snkLayer->changeGeometry( f.id(), leftPart ) );
        QVERIFY( snkLayer->addFeature( copy ) );
        snkLayer->endEditCommand();
      }
      QCOMPARE( snkLayer->undoStack()->count(), 2 );
      QStringList afterSplit = collectIds();
      QCOMPARE( afterSplit.size(), 2 );
      afterSplit.removeDuplicates();
      QCOMPARE( afterSplit.size(), 2 );

      // Step 3: paste duplicate with empty feature_id -> gets snk-3 in same single undo command
      {
        QgsFeature dup( snkLayer->fields() );
        dup.setGeometry( QgsGeometry::fromMultiPolygonXY(
            { { { { 120, 0 }, { 150, 0 }, { 150, 50 }, { 120, 50 }, { 120, 0 } } } } ) );
        snkLayer->beginEditCommand( QStringLiteral( "粘贴汇" ) );
        QVERIFY( snkLayer->addFeature( dup ) );
        snkLayer->endEditCommand();
      }
      QCOMPARE( snkLayer->undoStack()->count(), 3 );
      QStringList afterPaste = collectIds();
      QCOMPARE( afterPaste.size(), 3 );
      afterPaste.removeDuplicates();
      QCOMPARE( afterPaste.size(), 3 );

      // Undo ALL the way back to index 0 -> never re-stamps or traps undo!
      snkLayer->undoStack()->undo();
      QCOMPARE( snkLayer->undoStack()->index(), 2 );
      QCOMPARE( snkLayer->featureCount(), 2LL );
      snkLayer->undoStack()->undo();
      QCOMPARE( snkLayer->undoStack()->index(), 1 );
      QCOMPARE( snkLayer->featureCount(), 1LL );
      snkLayer->undoStack()->undo();
      QCOMPARE( snkLayer->undoStack()->index(), 0 );
      QCOMPARE( snkLayer->featureCount(), 1LL );
      QVERIFY( !snkLayer->undoStack()->canUndo() );

      // Redo forward to index 2 and flush to GPKG -> hole + 2 unique IDs persist on disk
      snkLayer->undoStack()->redo();
      snkLayer->undoStack()->redo();
      QCOMPARE( snkLayer->featureCount(), 2LL );
      QVERIFY2( session.flushToGpkg( false ).hasValue(), "flushToGpkg" );
      QVERIFY( !snkLayer->isEditable() );
      // F3-2 回归：flushToGpkg 结束编辑必须释放 busy「edit」并允许再次进入服务会话。
      const QString busyKey = snkLayer->customProperty( QStringLiteral( "paleoLayerId" ) ).toString().isEmpty()
                                  ? snkLayer->id()
                                  : snkLayer->customProperty( QStringLiteral( "paleoLayerId" ) ).toString();
      QString busyReason;
      QVERIFY2( !projStore.layerBusy( busyKey, &busyReason ), qPrintable( busyReason ) );
      QVERIFY( !editSvc.isServiceSession( snkLayer ) );
      QVERIFY2( editSvc.beginEdit( snkLayer ), qPrintable( busyReason ) );
      QVERIFY( editSvc.rollbackEdit( snkLayer ) );

      const auto disk = SourceSink::SourceSinkStore::readGpkg( gpkg );
      QVERIFY2( disk.hasValue(), qPrintable( disk.message() ) );
      QCOMPARE( disk.value().sinks.size(), 2 );
      QVERIFY( disk.value().sinks[0].id != disk.value().sinks[1].id );
      int totalHoles = 0;
      for ( const auto &s : disk.value().sinks )
        for ( const auto &p : SourceSink::effectiveSinkParts( s ) )
          totalHoles += p.holes.size();
      QCOMPARE( totalHoles, 1 );

      session.detach( false );
      SourceSink::removeFromProject( doc.binding.unitId, &canvasCtl );
    }

    void extractSinksFromSelectedFaciesPreservesHolesPartsTransformAndProvenance()
    {
      QTemporaryDir tmp;
      QVERIFY( tmp.isValid() );
      DataCatalog cat;
      QVERIFY( cat.open( tmp.path() ) );

      CatalogAsset asset;
      asset.id = QStringLiteral( "asset-d61" );
      asset.type = QStringLiteral( "paleogeographic_map" );
      asset.format = QStringLiteral( "gpkg" );
      asset.displayName = QStringLiteral( "D61沉积相" );
      QVERIFY( cat.addAsset( asset ) );
      CatalogVersion ver;
      ver.id = QStringLiteral( "ver-d61-1" );
      ver.assetId = asset.id;
      ver.stage = QStringLiteral( "DERIVED" );
      ver.versionNumber = 1;
      ver.extra.insert( QStringLiteral( "layer_id" ), QStringLiteral( "product.ver-d61-1" ) );
      ver.extra.insert( QStringLiteral( "title" ), QStringLiteral( "D61 · 三级相" ) );
      QVERIFY( cat.addVersion( ver ) );

      QgisCanvasController canvasCtl;
      QgsMapCanvas *canvas = canvasCtl.canvas();
      QgsProject *proj = canvas->project() ? canvas->project() : QgsProject::instance();
      const auto cleanupProj = qScopeGuard( [&] { proj->removeAllMapLayers(); } );

      auto *faciesLayer = new QgsVectorLayer(
          QStringLiteral( "MultiPolygon?crs=EPSG:3857&field=feature_uid:string&field=facies_code:integer&field=microfacies:string" ),
          QStringLiteral( "D61相面" ), QStringLiteral( "memory" ) );
      QVERIFY( faciesLayer->isValid() );
      faciesLayer->setCustomProperty( QStringLiteral( "paleoLayerId" ), QStringLiteral( "product.ver-d61-1" ) );

      QgsFeature feat( faciesLayer->fields() );
      feat.setAttribute( 0, QStringLiteral( "uid-d61-hole" ) );
      feat.setAttribute( 1, 201 );
      feat.setAttribute( 2, QStringLiteral( "水下分流河道" ) );
      const QgsMultiPolygonXY mp{
          { { { 0, 0 }, { 1000, 0 }, { 1000, 1000 }, { 0, 1000 }, { 0, 0 } },
            { { 200, 200 }, { 400, 200 }, { 400, 400 }, { 200, 400 }, { 200, 200 } } },
          { { { 1500, 0 }, { 2000, 0 }, { 2000, 500 }, { 1500, 500 }, { 1500, 0 } } } };
      feat.setGeometry( QgsGeometry::fromMultiPolygonXY( mp ) );
      QgsFeatureList fl{ feat };
      QVERIFY( faciesLayer->dataProvider()->addFeatures( fl ) );
      proj->addMapLayer( faciesLayer );
      canvas->setLayers( { faciesLayer } );
      canvas->setCurrentLayer( faciesLayer );
      faciesLayer->selectAll();

      const auto res = SourceSink::extractSinksFromSelectedFacies(
          &canvasCtl, &cat, tmp.path(), QgsCoordinateReferenceSystem( QStringLiteral( "EPSG:3857" ) ).toWkt() );
      QVERIFY2( res.hasValue(), qPrintable( res.message() ) );
      QCOMPARE( res.value().size(), 1 );
      const auto &seed = res.value().first();
      QCOMPARE( seed.name, QStringLiteral( "水下分流河道" ) );
      QCOMPARE( seed.parts.size(), 2 );
      QCOMPARE( seed.parts[0].holes.size(), 1 );
      QCOMPARE( seed.origin.kind, SourceSink::SinkOriginKind::PaleogeographicMap );
      QCOMPARE( seed.origin.mapAssetId, QStringLiteral( "asset-d61" ) );
      QCOMPARE( seed.origin.mapVersionId, QStringLiteral( "ver-d61-1" ) );
      QCOMPARE( seed.origin.featureUid, QStringLiteral( "uid-d61-hole" ) );
      QCOMPARE( seed.origin.faciesCode, QStringLiteral( "201" ) );
    }

    void gpkgRoundTripCanonicalCrsAndRegisteredCanvasRender()
    {
      // 1) ensureCanonicalStoreCrs 不误改标准地理/投影外部参考层，但规范恢复退化 ENGCRS/LOCAL_CS
      const QgsCoordinateReferenceSystem storeCrs = paleo::constraintcrs::storeCrs();
      QVERIFY( storeCrs.isValid() );
      auto externalProj = std::make_unique<QgsVectorLayer>(
          QStringLiteral( "Point?crs=EPSG:32650" ), QStringLiteral( "ext" ), QStringLiteral( "memory" ) );
      QVERIFY( externalProj->isValid() );
      QVERIFY( !paleo::constraintcrs::ensureCanonicalStoreCrs( externalProj.get() ) );
      QCOMPARE( externalProj->crs().authid(), QStringLiteral( "EPSG:32650" ) );

      auto degenerated = std::make_unique<QgsVectorLayer>(
          QStringLiteral( "Point" ), QStringLiteral( "deg" ), QStringLiteral( "memory" ) );
      QVERIFY( degenerated->isValid() );
      degenerated->setCrs( QgsCoordinateReferenceSystem::fromWkt(
          QStringLiteral( R"(LOCAL_CS["Paleo local engineering grid",LOCAL_DATUM["unknown",32767],UNIT["metre",1]])" ) ) );
      QVERIFY( paleo::constraintcrs::ensureCanonicalStoreCrs( degenerated.get() ) );
      QCOMPARE( degenerated->crs(), storeCrs );

      // 2) 写入含 1 源 + 1 汇的 GPKG（本地工程网格 WKT2 ENGCRS），往返加载后 CRS 严格等于 storeCrs()
      QTemporaryDir tmp;
      QVERIFY( tmp.isValid() );
      const QString gpkg = tmp.filePath( QStringLiteral( "p0_registered_render.gpkg" ) );

      SourceSink::SystemDocument doc;
      doc.title = QStringLiteral( "P0配准渲染回归" );
      doc.binding.unitId = QStringLiteral( "unit-p0-reg" );
      doc.crsWkt = DataCatalog::localGridCrsWkt();

      SourceSink::SourceFeature src;
      src.id = QStringLiteral( "src-1" );
      src.name = QStringLiteral( "源 1" );
      src.point = QPointF( 500000.0, 4000000.0 );
      src.azimuthDeg = 124.3;
      doc.sources.append( src );

      SourceSink::SinkFeature snk;
      snk.id = QStringLiteral( "snk-1" );
      snk.name = QStringLiteral( "汇 1" );
      snk.polygon = QPolygonF{
          QPointF( 500500.0, 3999500.0 ),
          QPointF( 501500.0, 3999500.0 ),
          QPointF( 501500.0, 4000500.0 ),
          QPointF( 500500.0, 4000500.0 ),
          QPointF( 500500.0, 3999500.0 ) };
      doc.sinks.append( snk );

      const auto wr = SourceSink::SourceSinkStore::writeGpkg( gpkg, doc );
      QVERIFY2( wr.hasValue(), qPrintable( wr.message() ) );

      QgisCanvasController canvasCtl;
      QgsMapCanvas *canvas = canvasCtl.canvas();
      QgsProject *proj = canvas->project() ? canvas->project() : QgsProject::instance();
      const auto cleanupProj = qScopeGuard( [&] { proj->removeAllMapLayers(); } );

      const auto loaded = SourceSink::loadIntoProject( gpkg, doc.title, doc.binding.unitId, &canvasCtl );
      QVERIFY2( loaded.hasValue(), qPrintable( loaded.message() ) );
      auto *srcLayer = qobject_cast<QgsVectorLayer *>( proj->mapLayer( loaded.value().sourcesLayerId ) );
      auto *snkLayer = qobject_cast<QgsVectorLayer *>( proj->mapLayer( loaded.value().sinksLayerId ) );
      QVERIFY( srcLayer && snkLayer );
      QCOMPARE( srcLayer->crs(), storeCrs );
      QCOMPARE( snkLayer->crs(), storeCrs );

      // 3) 配准画布（EPSG:32650 → EPSG:3857 显式坐标操作）下离屏渲染，必须产出非背景的橙红箭头与蓝色汇面像素
      paleo::mapreference::PreparedProjectGrid grid;
      grid.crs = storeCrs;
      QString gridErr;
      QVERIFY2( paleo::mapreference::prepareNativeProjectGrid(
                    grid, QStringLiteral( "EPSG:32650" ), QStringLiteral( "EPSG:3857" ), &gridErr ),
                qPrintable( gridErr ) );
      const QgsCoordinateReferenceSystem webMercator( QStringLiteral( "EPSG:3857" ) );
      const QgsCoordinateTransform toWeb( storeCrs, webMercator, grid.context );
      QVERIFY( toWeb.isValid() );
      const QgsRectangle webExtent = toWeb.transformBoundingBox(
          QgsRectangle( 499500.0, 3999000.0, 502000.0, 4001000.0 ) );

      QgsMapSettings settings;
      settings.setDestinationCrs( webMercator );
      settings.setTransformContext( grid.context );
      settings.setOutputSize( QSize( 320, 240 ) );
      settings.setBackgroundColor( QColor( 255, 255, 255, 255 ) );
      settings.setExtent( webExtent );
      settings.setLayers( QList<QgsMapLayer *>{ srcLayer, snkLayer } );

      QgsMapRendererSequentialJob job( settings );
      job.start();
      job.waitForFinished();
      const QImage img = job.renderedImage();
      QVERIFY( !img.isNull() );

      int redArrowPixels = 0;
      int blueSinkPixels = 0;
      for ( int y = 0; y < img.height(); ++y )
      {
        for ( int x = 0; x < img.width(); ++x )
        {
          const QColor px = img.pixelColor( x, y );
          if ( px.alpha() == 0 || ( px.red() > 250 && px.green() > 250 && px.blue() > 250 ) )
            continue;
          if ( px.red() > px.blue() + 40 )
            ++redArrowPixels;
          else if ( px.blue() > px.red() + 20 )
            ++blueSinkPixels;
        }
      }
      QVERIFY2( redArrowPixels > 10, "配准画布（EPSG:32650 → EPSG:3857）下未渲染出源箭头像素" );
      QVERIFY2( blueSinkPixels > 50, "配准画布（EPSG:32650 → EPSG:3857）下未渲染出汇多边形像素" );
    }
};

QTEST_MAIN( TstSourceSinkQgis )
#include "tst_sourcesink_qgis.moc"

// 层：QGIS 封装
#include "dashboardsurveymap.h"
#include "previewmapcanvas.h"
#include "../catalog/datacatalog_types.h"
#include "../metadata/localgridcrs.h"
#include <qgscoordinatereferencesystem.h>

#include <qgscategorizedsymbolrenderer.h>
#include <qgsfeature.h>
#include <qgsgeometry.h>
#include <qgsmapcanvas.h>
#include <qgsmaptoolpan.h>
#include <qgsmarkersymbol.h>
#include <qgsmarkersymbollayer.h>
#include <qgspallabeling.h>
#include <qgsrectangle.h>
#include <qgssinglesymbolrenderer.h>
#include <qgstextbuffersettings.h>
#include <qgstextformat.h>
#include <qgsvectorlayer.h>
#include <qgsvectorlayerlabeling.h>

#include <cmath>
#include <memory>

namespace
{
  const char *kWells = "dashboardWellsLayer";

  // 与 datapreviewtabs_internal.h styleSurveyWellLayer/applyPointNameLabels 同图式
  //（Q/HS 1011—2016 表 K.1 探井靶标 + 白晕井名）。井点符号按用户要求收敛
  //（外环 4.2 / 实心 3.0，白晕井名不变）。
  void styleWells( QgsVectorLayer *vl, const DashboardSurveyMap::Style &st )
  {
    const QString hex = st.primary.name();
    QVariantMap ring;
    ring[QStringLiteral( "name" )] = QStringLiteral( "circle" );
    ring[QStringLiteral( "color" )] = QStringLiteral( "255,255,255,0" );
    ring[QStringLiteral( "outline_color" )] = hex;
    ring[QStringLiteral( "outline_width" )] = QStringLiteral( "0.35" );
    ring[QStringLiteral( "size" )] = QStringLiteral( "4.2" );
    std::unique_ptr<QgsMarkerSymbol> sym = QgsMarkerSymbol::createSimple( ring );
    QVariantMap disk;
    disk[QStringLiteral( "name" )] = QStringLiteral( "circle" );
    disk[QStringLiteral( "color" )] = hex;
    disk[QStringLiteral( "outline_style" )] = QStringLiteral( "no" );
    disk[QStringLiteral( "size" )] = QStringLiteral( "3" );
    sym->appendSymbolLayer( QgsSimpleMarkerSymbolLayer::create( disk ) );
    vl->setRenderer( new QgsSingleSymbolRenderer( sym.release() ) );

    vl->setLabelsEnabled( true );
    QgsPalLayerSettings pal;
    pal.fieldName = QStringLiteral( "name" );
    pal.isExpression = false;
    QgsTextFormat fmt;
    fmt.setFont( st.labelFont );
    fmt.setSize( st.labelPt );
    fmt.setSizeUnit( Qgis::RenderUnit::Points );
    fmt.setColor( QColor( QStringLiteral( "#24303E" ) ) );
    QgsTextBufferSettings buf;
    buf.setEnabled( true );
    buf.setSize( 1.5 );
    buf.setColor( Qt::white );
    fmt.setBuffer( buf );
    pal.setFormat( fmt );
    vl->setLabeling( new QgsVectorLayerSimpleLabeling( pal ) );
  }
}

namespace DashboardSurveyMap
{
  QWidget *create( QWidget *parent, const Style &style )
  {
    auto *map = new PreviewMapCanvas( parent );
    QgsMapCanvas *c = map->canvas();
    auto *pan = new QgsMapToolPan( c );
    pan->setParent( c );
    c->setMapTool( pan );

    // #1391：surfaceX/Y 是局部测网米（无基准工程坐标），不是 EPSG:32650——
    // 层与画布钉死 datum-free 局部网格 CRS，与 PreviewMapCanvas 同口径。
    const QgsCoordinateReferenceSystem local =
        QgsCoordinateReferenceSystem::fromWkt( paleo::metadata::localGridCrsWkt() );
    auto *vl = new QgsVectorLayer(
        QStringLiteral( "Point?field=name:string(64)&field=role:string(16)&field=entity_id:string(128)&index=yes" ),
        style.wellsLayerName, QStringLiteral( "memory" ) );
    if ( local.isValid() )
      vl->setCrs( local );
    vl->setParent( map ); // 画布只引用裸指针，层归宿主
    if ( local.isValid() )
      c->setDestinationCrs( local );
    vl->setObjectName( QString::fromLatin1( kWells ) );
    styleWells( vl, style );
    c->setLayers( { vl } );
    c->setExtent( QgsRectangle( 495000, 0, 505000, 10000 ) );
    QObject::connect( c, &QgsMapCanvas::extentsChanged, map, [map, c] {
      if ( map->property( "paleoClampingExtent" ).toBool() )
        return;
      const QRectF home = map->property( "paleoHomeExtent" ).toRectF();
      if ( home.width() <= 0 || home.height() <= 0 )
        return;
      const QgsRectangle cur = c->extent();
      const double maxW = home.width() * 8.0;
      const double maxH = home.height() * 8.0;
      if ( cur.width() > maxW || cur.height() > maxH
           || !std::isfinite( cur.xMinimum() ) || !std::isfinite( cur.yMinimum() ) )
      {
        map->setProperty( "paleoClampingExtent", true );
        const QPointF ctr = home.center();
        c->setExtent( QgsRectangle( ctr.x() - maxW * 0.5, ctr.y() - maxH * 0.5,
                                    ctr.x() + maxW * 0.5, ctr.y() + maxH * 0.5 ) );
        map->setProperty( "paleoClampingExtent", false );
      }
    } );
    return map;
  }

  QWidget *canvasWidget( QWidget *map )
  {
    auto *m = qobject_cast<PreviewMapCanvas *>( map );
    return m ? m->canvas() : nullptr;
  }

  void update( QWidget *map, const QVector<CatalogEntity> &wells, const CatalogEntity *survey,
               const AreaRanges *ranges )
  {
    auto *m = qobject_cast<PreviewMapCanvas *>( map );
    if ( !m )
      return;
    const QgsCoordinateReferenceSystem local =
        QgsCoordinateReferenceSystem::fromWkt( paleo::metadata::localGridCrsWkt() );
    QgsMapCanvas *c = m->canvas();
    auto *vl = m->findChild<QgsVectorLayer *>( QString::fromLatin1( kWells ) );
    if ( !vl )
      return;
    // 内存层 truncate/重灌若与在飞渲染作业并发即堆损坏（0xc0000374）。
    c->stopRendering();
    vl->dataProvider()->truncate();
    QgsRectangle extent;
    for ( const CatalogEntity &well : wells )
    {
      if ( !well.hasSurface || !std::isfinite( well.surfaceX ) || !std::isfinite( well.surfaceY ) )
        continue;
      QgsFeature f( vl->fields() );
      f.setAttribute( QStringLiteral( "name" ), well.name );
      f.setAttribute( QStringLiteral( "role" ), QStringLiteral( "well" ) );
      f.setAttribute( QStringLiteral( "entity_id" ), well.id );
      f.setGeometry( QgsGeometry::fromPointXY( QgsPointXY( well.surfaceX, well.surfaceY ) ) );
      vl->dataProvider()->addFeature( f );
      extent.combineExtentWith( QgsRectangle( well.surfaceX, well.surfaceY, well.surfaceX, well.surfaceY ) );
    }
    vl->updateExtents();

    if ( local.isValid() )
      c->setDestinationCrs( local );

    // 取景范围：数据服务三视图（工区 merged）优先；无服务范围时回退
    // 角点 → 井位并集 → 10 km 默认（角点兜底与全景页同口径，见
    // datapreviewtabs_survey.cpp 取界注释——线号不是坐标）。范围框按
    // 用户要求撤下，AreaRanges 只用于取景，不在地图上绘制。
    const auto rangeRect = []( const RangeRect &r ) {
      return r.valid ? QgsRectangle( r.minX, r.minY, r.maxX, r.maxY ) : QgsRectangle();
    };
    QgsRectangle areaRect = ranges ? rangeRect( ranges->merged ) : QgsRectangle();
    if ( areaRect.isNull() && survey && survey->corners.size() >= 3 )
    {
      QgsRectangle bounds;
      for ( const auto &p : survey->corners )
        if ( std::isfinite( p.first ) && std::isfinite( p.second ) )
          bounds.combineExtentWith( QgsRectangle( p.first, p.second, p.first, p.second ) );
      if ( !bounds.isEmpty() )
        areaRect = bounds;
    }
    if ( !areaRect.isNull() )
      extent.combineExtentWith( areaRect );
    if ( extent.isNull() )
      extent = QgsRectangle( 0, 0, 10000, 10000 );
    else if ( extent.isEmpty() )
      extent.grow( 50.0 );
    const double padX = extent.width() * 0.14;
    const double padBottom = extent.height() * 0.10;
    const double padTop = extent.height() * 0.24;
    extent = QgsRectangle( extent.xMinimum() - padX, extent.yMinimum() - padBottom,
                           extent.xMaximum() + padX, extent.yMaximum() + padTop );
    m->setProperty( "paleoHomeExtent",
                    QRectF( extent.xMinimum(), extent.yMinimum(), extent.width(), extent.height() ) );
    c->setExtent( extent );
    c->refresh();
  }

  void applyTheme( QWidget *map, const QColor &canvasBg, const QColor &labelFg,
                   const QColor &haloBg )
  {
    auto *m = qobject_cast<PreviewMapCanvas *>( map );
    if ( !m )
      return;
    QgsMapCanvas *c = m->canvas();
    if ( !c )
      return;
    c->setCanvasColor( canvasBg );
    if ( auto *vl = m->findChild<QgsVectorLayer *>( QString::fromLatin1( kWells ) ) )
    {
      if ( auto *labeling = dynamic_cast<QgsVectorLayerSimpleLabeling *>( vl->labeling() ) )
      {
        QgsPalLayerSettings pal = labeling->settings();
        QgsTextFormat fmt = pal.format();
        fmt.setColor( labelFg );
        QgsTextBufferSettings buf = fmt.buffer();
        buf.setColor( haloBg );
        fmt.setBuffer( buf );
        pal.setFormat( fmt );
        vl->setLabeling( new QgsVectorLayerSimpleLabeling( pal ) );
      }
      vl->triggerRepaint();
    }
    c->refresh();
  }
}

// 层：QGIS 封装
#include "sourcesinklayerops.h"
#include "constraintcrs.h"
#include "layervocabulary.h"
#include "qgiscanvascontroller.h"
#include "qgiseditingservice.h"
#include "qgislayerorganizer.h"
#include "qgislayerservice.h"
#include "qgisprojectservice.h"
#include "sourcesinkfeatureeditutils.h"
#include "sourcesinkgeom_internal.h"
#include "sourcesinkrotationedit.h"
#include "../domain/sourcesink/sourcesinksystem.h"
#include "../metadata/layermanifest.h"

#include <qgis.h>
#include <qgsadvanceddigitizingdockwidget.h>
#include <qgscoordinatereferencesystem.h>
#include <qgscoordinatetransform.h>
#include <qgscurve.h>
#include <qgscurvepolygon.h>
#include <qgsexception.h>
#include <qgsfillsymbol.h>
#include <qgsfillsymbollayer.h>
#include <qgsgeometry.h>
#include <qgsgeometryvalidator.h>
#include <qgslayertree.h>
#include <qgslayertreegroup.h>
#include <qgslayertreelayer.h>
#include <qgslinestring.h>
#include <qgsmapcanvas.h>
#include <qgsmapmouseevent.h>
#include <qgsmaprenderersequentialjob.h>
#include <qgsmapsettings.h>
#include <qgsmapthemecollection.h>
#include <qgsmaptool.h>
#include <qgsmaptoolcapture.h>
#include <qgsmarkersymbol.h>
#include <qgsmarkersymbollayer.h>
#include <qgspolygon.h>
#include <qgsproject.h>
#include <qgsproperty.h>
#include <qgssinglesymbolrenderer.h>
#include <qgssymbollayer.h>
#include <qgsvectorlayer.h>

#include <QColor>
#include <QImage>
#include <QJsonDocument>
#include <QJsonObject>
#include <QKeyEvent>
#include <QPointer>
#include <cmath>
#include <limits>
#include <memory>

namespace SourceSink
{

namespace
{

QString layerKeySources( const QString &unitId )
{
  return QStringLiteral( "source_sink.%1.sources" ).arg( unitId );
}

QString layerKeySinks( const QString &unitId )
{
  return QStringLiteral( "source_sink.%1.sinks" ).arg( unitId );
}

void applySourceArrowStyle( QgsVectorLayer *layer ) { applySourceArrowStyleImpl( layer ); }
void applySinkPolygonStyle( QgsVectorLayer *layer ) { applySinkPolygonStyleImpl( layer ); }

QgsAdvancedDigitizingDockWidget *resolveSourceSinkCadDock( QgsMapCanvas *canvas )
{
  if ( !canvas )
    return nullptr;
  const QString name = QStringLiteral( "paleo-sourcesink-cad-dock" );
  if ( auto *existing = canvas->findChild<QgsAdvancedDigitizingDockWidget *>( name ) )
    return existing;
  auto *dock = new QgsAdvancedDigitizingDockWidget( canvas, canvas );
  dock->setObjectName( name );
  dock->hide();
  return dock;
}

QgsVectorLayer *findSourceSinkLayer( QgsProject *proj, const QString &unitId, bool sinks )
{
  if ( !proj || unitId.trimmed().isEmpty() )
    return nullptr;
  const QString targetKey = sinks ? layerKeySinks( unitId ) : layerKeySources( unitId );
  const auto all = proj->mapLayers();
  for ( auto it = all.constBegin(); it != all.constEnd(); ++it )
  {
    auto *vl = qobject_cast<QgsVectorLayer *>( it.value() );
    if ( vl && vl->customProperty( QStringLiteral( "paleoLayerId" ) ).toString() == targetKey )
      return vl;
  }
  return nullptr;
}

SourceOriginProvenance extractSeismicMarkerOrigin( const QgsPointLocator::Match &match )
{
  SourceOriginProvenance origin;
  if ( !match.isValid() || !match.layer() )
    return origin;
  QgsVectorLayer *vl = match.layer();
  if ( vl->fields().indexOf( QStringLiteral( "role" ) ) < 0 ||
       vl->fields().indexOf( QStringLiteral( "sectionId" ) ) < 0 ||
       vl->fields().indexOf( QStringLiteral( "markerId" ) ) < 0 )
    return origin;
  const QgsFeature feat = vl->getFeature( match.featureId() );
  if ( !feat.isValid() || feat.attribute( QStringLiteral( "role" ) ).toString() != QLatin1String( "seismic_marker" ) )
    return origin;
  origin.kind = OriginKind::SeismicMarker;
  origin.sectionId = feat.attribute( QStringLiteral( "sectionId" ) ).toString();
  origin.markerId = feat.attribute( QStringLiteral( "markerId" ) ).toString();
  if ( feat.fields().indexOf( QStringLiteral( "label" ) ) >= 0 )
    origin.markerLabel = feat.attribute( QStringLiteral( "label" ) ).toString();
  if ( feat.fields().indexOf( QStringLiteral( "twtMs" ) ) >= 0 )
  {
    bool ok = false;
    const double twt = feat.attribute( QStringLiteral( "twtMs" ) ).toDouble( &ok );
    if ( ok && std::isfinite( twt ) ) origin.twtMs = twt;
  }
  if ( feat.fields().indexOf( QStringLiteral( "extraJson" ) ) >= 0 )
  {
    const QJsonObject extra = QJsonDocument::fromJson(
        feat.attribute( QStringLiteral( "extraJson" ) ).toString().toUtf8() ).object();
    const QString secName = extra.value( QStringLiteral( "sectionName" ) ).toString();
    if ( !secName.isEmpty() ) origin.sectionTitle = secName;
    const QString mkName = extra.value( QStringLiteral( "markerName" ) ).toString();
    if ( !mkName.isEmpty() ) origin.markerLabel = mkName;
    if ( extra.contains( QStringLiteral( "depthM" ) ) && extra.value( QStringLiteral( "depthM" ) ).isDouble() )
    {
      const double d = extra.value( QStringLiteral( "depthM" ) ).toDouble();
      if ( std::isfinite( d ) ) origin.depthM = d;
    }
    origin.horizonName = extra.value( QStringLiteral( "stratumName" ) ).toString();
    if ( origin.horizonName.isEmpty() )
      origin.horizonName = extra.value( QStringLiteral( "unitPath" ) ).toString();
  }
  return origin;
}

// 源绘制工具：基于 QgsMapToolCapture(CapturePoint) 复用原生磁吸与 QgsSnapIndicator；
// 左键落点拖曳定方位（写入 azimuthDeg 属性），松开完成；Esc/右键取消。
class SourcePointAzimuthTool : public QgsMapToolCapture
{
  public:
    using DoneCb = std::function<void( const QPointF &, double, const SourceOriginProvenance & )>;
    using AbortCb = std::function<void()>;

    SourcePointAzimuthTool( QgsMapCanvas *canvas, DoneCb onDone, AbortCb onAbort )
      : QgsMapToolCapture( canvas, resolveSourceSinkCadDock( canvas ), QgsMapToolCapture::CapturePoint )
      , m_canvasGuard( canvas )
      , m_onDone( std::move( onDone ) )
      , m_onAbort( std::move( onAbort ) )
    {
      mToolName = QObject::tr( "绘制源" );
      setCursor( Qt::CrossCursor );
      setCurrentCaptureTechnique( Qgis::CaptureTechnique::StraightSegments );
    }

    ~SourcePointAzimuthTool() override { clearRubber(); }

    void activate() override
    {
      QgsMapToolCapture::activate();
      startCapturing();
    }

    void deactivate() override
    {
      m_dragging = false;
      clearRubber();
      stopCapturing();
      QgsMapToolCapture::deactivate();
    }

    void cadCanvasPressEvent( QgsMapMouseEvent *e ) override
    {
      if ( !e )
        return;
      if ( e->button() == Qt::RightButton )
      {
        m_dragging = false;
        clearRubber();
        stopCapturing();
        if ( m_onAbort )
          m_onAbort();
        return;
      }
      if ( e->button() == Qt::LeftButton )
      {
        const QgsPointXY pt = e->snapPoint();
        m_capturedOrigin = extractSeismicMarkerOrigin( e->mapPointMatch() );
        m_origin = QPointF( pt.x(), pt.y() );
        m_dragging = true;
        clearRubber();
        m_preview = qgis_detail::createSourceDragPreviewItem( mCanvas );
        qgis_detail::updateSourceDragPreviewItem( m_preview, m_origin, m_origin, 0.0 );
      }
    }

    void cadCanvasMoveEvent( QgsMapMouseEvent *e ) override
    {
      if ( !e )
        return;
      QgsMapToolCapture::cadCanvasMoveEvent( e );
      if ( m_dragging && m_preview )
      {
        const QgsPointXY cur = e->snapPoint();
        const QPointF target( cur.x(), cur.y() );
        const double dist = std::hypot( target.x() - m_origin.x(), target.y() - m_origin.y() );
        const double az = dist > 1e-6 ? azimuthFromPoints( m_origin, target ) : 0.0;
        qgis_detail::updateSourceDragPreviewItem( m_preview, m_origin, target, az );
      }
    }

    void cadCanvasReleaseEvent( QgsMapMouseEvent *e ) override
    {
      if ( !m_dragging || !e || e->button() != Qt::LeftButton )
        return;
      const QgsPointXY endPt = e->snapPoint();
      const QPointF target( endPt.x(), endPt.y() );
      const double dist = std::hypot( target.x() - m_origin.x(), target.y() - m_origin.y() );
      const double az = dist > 1e-6 ? azimuthFromPoints( m_origin, target ) : 0.0;
      const SourceOriginProvenance capturedOrigin = m_capturedOrigin;
      m_capturedOrigin = {};
      m_dragging = false;
      clearRubber();
      if ( m_onDone )
        m_onDone( m_origin, az, capturedOrigin );
    }

    void keyPressEvent( QKeyEvent *e ) override
    {
      if ( e && e->key() == Qt::Key_Escape )
      {
        m_dragging = false;
        clearRubber();
        stopCapturing();
        if ( m_onAbort )
          m_onAbort();
        e->accept();
        return;
      }
      QgsMapToolCapture::keyPressEvent( e );
    }

  private:
    void clearRubber()
    {
      if ( !m_canvasGuard )
      {
        m_preview = nullptr;
        return;
      }
      qgis_detail::destroySourceDragPreviewItem( m_preview );
    }

    QPointer<QgsMapCanvas> m_canvasGuard;
    DoneCb m_onDone;
    AbortCb m_onAbort;
    QPointF m_origin;
    SourceOriginProvenance m_capturedOrigin;
    bool m_dragging = false;
    qgis_detail::SourceDragPreviewItem *m_preview = nullptr;
};

// 汇绘制工具：基于 QgsMapToolCapture(CapturePolygon)，原生支持磁吸/追踪/退格撤销点/AvoidIntersections 与拓扑校验。
class SinkNativeCaptureTool : public QgsMapToolCapture
{
  public:
    using DoneCb = std::function<void( const QVector<SinkPolygonPart> & )>;
    using ErrorCb = std::function<void( const QString & )>;
    using AbortCb = std::function<void()>;

    SinkNativeCaptureTool( QgsMapCanvas *canvas, QgsVectorLayer *targetLayer,
                           DoneCb onDone, ErrorCb onError, AbortCb onAbort )
      : QgsMapToolCapture( canvas, resolveSourceSinkCadDock( canvas ), QgsMapToolCapture::CapturePolygon )
      , m_targetLayer( targetLayer )
      , m_onDone( std::move( onDone ) )
      , m_onError( std::move( onError ) )
      , m_onAbort( std::move( onAbort ) )
    {
      mToolName = QObject::tr( "绘制汇" );
      setCursor( Qt::CrossCursor );
      setCurrentCaptureTechnique( Qgis::CaptureTechnique::StraightSegments );
    }

    void activate() override
    {
      QgsMapToolCapture::activate();
      startCapturing();
    }

    void deactivate() override
    {
      stopCapturing();
      QgsMapToolCapture::deactivate();
    }

    void cadCanvasReleaseEvent( QgsMapMouseEvent *e ) override
    {
      const bool cancelClick = e && e->button() == Qt::RightButton && size() < 3;
      QgsMapToolCapture::cadCanvasReleaseEvent( e );
      if ( cancelClick && m_onAbort )
        m_onAbort();
    }

    void keyPressEvent( QKeyEvent *e ) override
    {
      if ( e && e->key() == Qt::Key_Escape )
      {
        stopCapturing();
        if ( m_onAbort )
          m_onAbort();
        e->accept();
        return;
      }
      QgsMapToolCapture::keyPressEvent( e );
    }

  protected:
    void polygonCaptured( const QgsCurvePolygon *polygon ) override
    {
      if ( !polygon || polygon->isEmpty() || !polygon->exteriorRing() )
        return;
      auto flat = std::make_unique<QgsPolygon>();
      flat->setExteriorRing( polygon->exteriorRing()->curveToLine() );
      for ( int i = 0; i < polygon->numInteriorRings(); ++i )
      {
        if ( const QgsCurve *inner = polygon->interiorRing( i ) )
          flat->addInteriorRing( inner->curveToLine() );
      }
      QgsGeometry geom( flat.release() );

      QgsVectorLayer *vl = m_targetLayer.data();
      QgsProject *proj = ( vl && vl->project() ) ? vl->project() : QgsProject::instance();
      if ( proj && vl && proj->avoidIntersectionsMode() != Qgis::AvoidIntersectionsMode::AllowIntersections )
      {
        QList<QgsVectorLayer *> avoidLayers;
        if ( proj->avoidIntersectionsMode() == Qgis::AvoidIntersectionsMode::AvoidIntersectionsCurrentLayer )
          avoidLayers.append( vl );
        else
          avoidLayers = proj->avoidIntersectionsLayers();
        if ( !avoidLayers.isEmpty() )
        {
          const auto res = geom.avoidIntersectionsV2( avoidLayers );
          if ( res == Qgis::GeometryOperationResult::InvalidBaseGeometry )
          {
            stopCapturing();
            if ( m_onError ) m_onError( QObject::tr( "与存在无效几何的要素相交，无法自动裁切重叠" ) );
            return;
          }
          if ( res == Qgis::GeometryOperationResult::GeometryTypeHasChanged || geom.isEmpty() )
          {
            stopCapturing();
            if ( m_onError ) m_onError( QObject::tr( "新绘制的汇被已有面完全覆盖，裁切后几何为空" ) );
            return;
          }
        }
      }

      QVector<QgsGeometry::Error> errors;
      QgsGeometryValidator::validateGeometry( geom, errors );
      if ( !errors.isEmpty() )
      {
        stopCapturing();
        if ( m_onError )
          m_onError( QObject::tr( "绘制的汇多边形无效：%1" ).arg( errors.constFirst().what() ) );
        return;
      }

      // QgsMapToolCapture 已将顶点转换到目标图层 CRS（无目标图层时为画布 CRS）；
      // 按实际源 CRS 仅执行一次到 storeCrs 的显式变换，杜绝退化 CRS 下的双重变换。
      const QgsCoordinateReferenceSystem srcCrs = ( vl && vl->crs().isValid() )
          ? vl->crs()
          : ( canvas() ? canvas()->mapSettings().destinationCrs() : QgsCoordinateReferenceSystem() );
      const QgsCoordinateTransformContext ctx = proj ? proj->transformContext()
          : ( canvas() ? canvas()->mapSettings().transformContext() : QgsCoordinateTransformContext() );
      const paleo::VoidResult xformRes = paleo::constraintcrs::transformGeometryToStoreCrs( geom, srcCrs, ctx );
      if ( !xformRes )
      {
        stopCapturing();
        if ( m_onError ) m_onError( xformRes.message() );
        return;
      }
      const QVector<SinkPolygonPart> parts = qgis_detail::qgsGeometryToSinkParts( geom );
      stopCapturing();
      if ( m_onDone )
        m_onDone( parts );
    }

  private:
    QPointer<QgsVectorLayer> m_targetLayer;
    DoneCb m_onDone;
    ErrorCb m_onError;
    AbortCb m_onAbort;
};

} // namespace


paleo::Result<QPointF> transformPointToLocalGrid( const QPointF &srcPoint, const QString &sourceCrsWkt )
{
  if ( !isValidPoint( srcPoint ) )
    return paleo::Result<QPointF>::error( QStringLiteral( "sourcesink.invalid_point" ),
                                          QStringLiteral( "源点坐标无效" ) );
  const QgsCoordinateReferenceSystem srcCrs = QgsCoordinateReferenceSystem::fromWkt( sourceCrsWkt );
  const QString wktIn = pointToWkt( srcPoint );
  QString wktOut;
  QString crsErr;
  const QgsCoordinateTransformContext ctx = QgsProject::instance()
                                                ? QgsProject::instance()->transformContext()
                                                : QgsCoordinateTransformContext();
  if ( !paleo::constraintcrs::toStoreWkt( wktIn, srcCrs, ctx, &wktOut, &crsErr ) )
    return paleo::Result<QPointF>::error( QStringLiteral( "sourcesink.crs_transform_failed" ), crsErr );
  return wktToPoint( wktOut );
}

paleo::Result<QPolygonF> transformPolygonToLocalGrid( const QPolygonF &srcPoly, const QString &sourceCrsWkt )
{
  const paleo::VoidResult v = validatePolygon( srcPoly );
  if ( !v )
    return paleo::Result<QPolygonF>::error( v.code(), v.message() );
  const QgsCoordinateReferenceSystem srcCrs = QgsCoordinateReferenceSystem::fromWkt( sourceCrsWkt );
  const QString wktIn = polygonToWkt( srcPoly );
  QString wktOut;
  QString crsErr;
  const QgsCoordinateTransformContext ctx = QgsProject::instance()
                                                ? QgsProject::instance()->transformContext()
                                                : QgsCoordinateTransformContext();
  if ( !paleo::constraintcrs::toStoreWkt( wktIn, srcCrs, ctx, &wktOut, &crsErr ) )
    return paleo::Result<QPolygonF>::error( QStringLiteral( "sourcesink.crs_transform_failed" ), crsErr );
  return wktToPolygon( wktOut );
}

paleo::Result<QPointF> transformPointFromCanvas( QgisCanvasController *canvasCtl, const QPointF &canvasPoint )
{
  if ( !canvasCtl || !canvasCtl->canvas() )
    return paleo::Result<QPointF>::error( QStringLiteral( "sourcesink.no_canvas" ),
                                          QStringLiteral( "地图画布未就绪" ) );
  const QgsCoordinateReferenceSystem crs = canvasCtl->canvas()->mapSettings().destinationCrs();
  return transformPointToLocalGrid( canvasPoint, crs.toWkt() );
}

paleo::Result<QPolygonF> transformPolygonFromCanvas( QgisCanvasController *canvasCtl, const QPolygonF &canvasPoly )
{
  if ( !canvasCtl || !canvasCtl->canvas() )
    return paleo::Result<QPolygonF>::error( QStringLiteral( "sourcesink.no_canvas" ),
                                            QStringLiteral( "地图画布未就绪" ) );
  const QgsCoordinateReferenceSystem crs = canvasCtl->canvas()->mapSettings().destinationCrs();
  return transformPolygonToLocalGrid( canvasPoly, crs.toWkt() );
}

static QgsProject *resolveTargetProject( QgisCanvasController *canvasCtl,
                                         QgisLayerService *layerSvc = nullptr )
{
  if ( canvasCtl )
  {
    if ( QgsMapCanvas *c = canvasCtl->canvas() )
    {
      if ( QgsProject *p = c->project() )
        return p;
    }
  }
  if ( layerSvc && layerSvc->projectService() && layerSvc->projectService()->project() )
    return layerSvc->projectService()->project();
  return QgsProject::instance();
}

namespace
{
void stampSourceSinkLayer( QgsVectorLayer *layer, const QString &paleoId, const QString &role,
                           const QString &unitId, bool asReference )
{
  if ( !layer )
    return;
  layer->setCustomProperty( QStringLiteral( "paleoLayerId" ), paleoId );
  layer->setCustomProperty( QStringLiteral( "paleo.layerRole" ), role );
  layer->setCustomProperty( QStringLiteral( "paleo.unitId" ), unitId );
  if ( asReference )
  {
    layer->setCustomProperty( QStringLiteral( "paleo.auxiliaryOverlay" ), true );
    layer->setCustomProperty( QStringLiteral( "paleo.locked" ), true );
    layer->setReadOnly( true );
  }
}

void ensureSourcesAboveSinks( QgsProject *proj, QgsVectorLayer *sinks, QgsVectorLayer *sources )
{
  QgsLayerTree *root = proj ? proj->layerTreeRoot() : nullptr;
  if ( !root || !sinks || !sources )
    return;
  QgsLayerTreeLayer *snkNode = root->findLayer( sinks->id() );
  QgsLayerTreeLayer *srcNode = root->findLayer( sources->id() );
  if ( snkNode )
    snkNode->setItemVisibilityCheckedParentRecursive( true );
  if ( srcNode )
    srcNode->setItemVisibilityCheckedParentRecursive( true );
  if ( snkNode && srcNode && snkNode->parent() && snkNode->parent() == srcNode->parent() )
  {
    auto *parent = qobject_cast<QgsLayerTreeGroup *>( snkNode->parent() );
    if ( parent )
    {
      const auto kids = parent->children();
      const int si = kids.indexOf( srcNode );
      const int ki = kids.indexOf( snkNode );
      if ( si > ki && ki >= 0 )
      {
        QgsLayerTreeNode *copy = srcNode->clone();
        parent->insertChildNode( ki, copy );
        parent->removeChildNode( srcNode );
      }
    }
  }
  QgisLayerOrganizer::slotIntoCustomOrder( root, sinks );
  QgisLayerOrganizer::slotIntoCustomOrder( root, sources );
  if ( root->hasCustomLayerOrder() )
  {
    auto order = root->customLayerOrder();
    const int si = order.indexOf( sources );
    const int ki = order.indexOf( sinks );
    if ( si < 0 || ki < 0 || si > ki )
    {
      order.removeAll( sources );
      order.removeAll( sinks );
      order.prepend( sinks );
      order.prepend( sources );
      root->setCustomLayerOrder( order );
    }
  }
}
} // namespace

paleo::Result<LoadedLayerIds> loadIntoProject( const QString &gpkgPath, const QString &title,
                                               const QString &unitId, QgisCanvasController *canvasCtl,
                                               QgisLayerService *layerSvc, bool asReference )
{
  QgsProject *proj = resolveTargetProject( canvasCtl, layerSvc );
  if ( !proj )
    return paleo::Result<LoadedLayerIds>::error( QStringLiteral( "sourcesink.no_qgs_project" ),
                                                 QStringLiteral( "QgsProject 未初始化" ) );

  const QString keySrcTmp = layerKeySources( unitId );
  const QString keySnkTmp = layerKeySinks( unitId );
  QStringList staleIds;
  const auto existingLayers = proj->mapLayers();
  for ( auto it = existingLayers.constBegin(); it != existingLayers.constEnd(); ++it )
  {
    if ( !it.value() )
      continue;
    const QString pid = it.value()->customProperty( QStringLiteral( "paleoLayerId" ) ).toString();
    if ( pid == keySrcTmp || pid == keySnkTmp )
      staleIds.append( it.key() );
  }
  if ( !staleIds.isEmpty() )
    proj->removeMapLayers( staleIds );

  const QString baseTitle = title.trimmed().isEmpty() ? QStringLiteral( "源汇系统" ) : title.trimmed();
  const QString sinkUri = gpkgPath + QStringLiteral( "|layername=sinks" );
  const QString srcUri = gpkgPath + QStringLiteral( "|layername=sources" );
  const QString sinkKey = layerKeySinks( unitId );
  const QString srcKey = layerKeySources( unitId );
  const QString group = asReference ? PaleoLayerVocabulary::kSourceSinkRefGroup
                                    : PaleoLayerVocabulary::kSourceSinkGroup;
  QgsVectorLayer *sinksRaw = nullptr;
  QgsVectorLayer *sourcesRaw = nullptr;

  if ( layerSvc )
  {
    // 源汇绑定地层格架单元（跨顶底两界限），decl.horizon 必须留空以免切界限时被自动释放。
    LayerDeclaration snkDecl;
    snkDecl.layerId = sinkKey;
    snkDecl.type = QStringLiteral( "vector" );
    snkDecl.source = sinkUri;
    snkDecl.group = group;
    snkDecl.title = baseTitle + QStringLiteral( " · 汇" );

    LayerDeclaration srcDecl;
    srcDecl.layerId = srcKey;
    srcDecl.type = QStringLiteral( "vector" );
    srcDecl.source = srcUri;
    srcDecl.group = group;
    srcDecl.title = baseTitle + QStringLiteral( " · 源" );

    QString err;
    if ( layerSvc->declare( srcDecl, &err ) && layerSvc->declare( snkDecl, &err ) )
    {
      sourcesRaw = qobject_cast<QgsVectorLayer *>( layerSvc->instantiate( srcKey, &err ) );
      sinksRaw = qobject_cast<QgsVectorLayer *>( layerSvc->instantiate( sinkKey, &err ) );
    }
  }

  // manifest 只读或未注入 QgisLayerService 时，平滑回退为直挂 QgsProject（保证只读浏览不断）。
  if ( !sinksRaw || !sourcesRaw )
  {
    removeFromProject( unitId, canvasCtl );
    auto sinksLayer = std::make_unique<QgsVectorLayer>( sinkUri, baseTitle + QStringLiteral( " · 汇" ), QStringLiteral( "ogr" ) );
    auto sourcesLayer = std::make_unique<QgsVectorLayer>( srcUri, baseTitle + QStringLiteral( " · 源" ), QStringLiteral( "ogr" ) );
    if ( !sourcesLayer->isValid() || !sinksLayer->isValid() )
      return paleo::Result<LoadedLayerIds>::error(
          QStringLiteral( "sourcesink.layer_load_failed" ),
          QStringLiteral( "无法从 GPKG 加载源汇图层：%1" ).arg( gpkgPath ) );
    sinksRaw = sinksLayer.release();
    sourcesRaw = sourcesLayer.release();
    proj->addMapLayer( sinksRaw );
    proj->addMapLayer( sourcesRaw );
  }

  paleo::constraintcrs::ensureCanonicalStoreCrs( sinksRaw );
  paleo::constraintcrs::ensureCanonicalStoreCrs( sourcesRaw );
  applySinkPolygonStyle( sinksRaw );
  applySourceArrowStyle( sourcesRaw );
  stampSourceSinkLayer( sinksRaw, sinkKey, QStringLiteral( "source_sink_sinks" ), unitId, asReference );
  stampSourceSinkLayer( sourcesRaw, srcKey, QStringLiteral( "source_sink_sources" ), unitId, asReference );
  ensureSourcesAboveSinks( proj, sinksRaw, sourcesRaw );

  LoadedLayerIds ids;
  ids.sinksLayerId = sinksRaw->id();
  ids.sinksLayerName = sinksRaw->name();
  ids.sourcesLayerId = sourcesRaw->id();
  ids.sourcesLayerName = sourcesRaw->name();

  if ( QgsMapCanvas *c = canvasCtl ? canvasCtl->canvasIfCreated() : nullptr )
  {
    const QString theme = c->theme();
    auto *themes = proj->mapThemeCollection();
    if ( !theme.isEmpty() && themes && themes->hasMapTheme( theme ) )
    {
      auto rec = themes->mapThemeState( theme );
      for ( QgsMapLayer *l : { static_cast<QgsMapLayer *>( sinksRaw ), static_cast<QgsMapLayer *>( sourcesRaw ) } )
      {
        bool found = false;
        for ( const auto &r : rec.layerRecords() )
          if ( r.layer() == l ) { found = true; break; }
        if ( l && !found )
          rec.addLayerRecord( QgsMapThemeCollection::MapThemeLayerRecord( l ) );
      }
      themes->update( theme, rec );
    }
    c->refresh();
  }

  return paleo::Result<LoadedLayerIds>::ok( std::move( ids ) );
}

bool removeFromProject( const QString &unitId, QgisCanvasController *canvasCtl )
{
  QgsProject *proj = resolveTargetProject( canvasCtl );
  if ( !proj || unitId.trimmed().isEmpty() )
    return false;
  const QString keySrc = layerKeySources( unitId );
  const QString keySnk = layerKeySinks( unitId );
  QStringList toRemove;
  const auto layers = proj->mapLayers();
  for ( auto it = layers.constBegin(); it != layers.constEnd(); ++it )
  {
    if ( !it.value() )
      continue;
    const QString pid = it.value()->customProperty( QStringLiteral( "paleoLayerId" ) ).toString();
    if ( pid == keySrc || pid == keySnk )
      toRemove.append( it.key() );
  }
  if ( !toRemove.isEmpty() )
    proj->removeMapLayers( toRemove );
  return !toRemove.isEmpty();
}

bool verifySourceArrowSymbolBinding( const QString &sourcesLayerId, QString *boundFieldOut )
{
  QgsProject *proj = QgsProject::instance();
  if ( !proj )
    return false;
  auto *vl = qobject_cast<QgsVectorLayer *>( proj->mapLayer( sourcesLayerId ) );
  if ( !vl )
    return false;
  auto *renderer = dynamic_cast<QgsSingleSymbolRenderer *>( vl->renderer() );
  if ( !renderer || !renderer->symbol() || renderer->symbol()->symbolLayerCount() < 1 )
    return false;
  QgsSymbolLayer *sl = renderer->symbol()->symbolLayer( 0 );
  if ( !sl )
    return false;
  const QgsProperty prop = sl->dataDefinedProperties().property( QgsSymbolLayer::Property::Angle );
  if ( !prop.isActive() )
    return false;
  if ( boundFieldOut )
    *boundFieldOut = prop.field();
  return prop.field() == QLatin1String( "azimuthDeg" );
}

paleo::VoidResult renderGpkgPreviewPng( const QString &gpkgPath, const QString &outPngPath,
                                        int width, int height )
{
  auto sinksLayer = std::make_unique<QgsVectorLayer>( gpkgPath + QStringLiteral( "|layername=sinks" ),
                                                      QStringLiteral( "sinks" ), QStringLiteral( "ogr" ) );
  auto sourcesLayer = std::make_unique<QgsVectorLayer>( gpkgPath + QStringLiteral( "|layername=sources" ),
                                                        QStringLiteral( "sources" ), QStringLiteral( "ogr" ) );
  if ( !sourcesLayer->isValid() || !sinksLayer->isValid() )
    return paleo::VoidResult::error( QStringLiteral( "sourcesink.render_invalid_gpkg" ),
                                     QStringLiteral( "渲染预览失败：GPKG 图层无效" ) );
  paleo::constraintcrs::ensureCanonicalStoreCrs( sinksLayer.get() );
  paleo::constraintcrs::ensureCanonicalStoreCrs( sourcesLayer.get() );
  applySinkPolygonStyle( sinksLayer.get() );
  applySourceArrowStyle( sourcesLayer.get() );

  QgsRectangle extent = sinksLayer->extent();
  if ( !sourcesLayer->extent().isEmpty() )
    extent.combineExtentWith( sourcesLayer->extent() );
  if ( extent.isEmpty() )
    extent = QgsRectangle( 0, 0, 1000, 1000 );
  extent.scale( 1.25 );

  QgsMapSettings settings;
  settings.setDestinationCrs( paleo::constraintcrs::storeCrs() );
  settings.setOutputSize( QSize( width, height ) );
  settings.setBackgroundColor( QColor( QStringLiteral( "#FAF8F5" ) ) );
  settings.setExtent( extent );
  // 渲染序：列表顶部先绘于最上层 → sources 在 sinks 之上
  settings.setLayers( { sourcesLayer.get(), sinksLayer.get() } );

  QgsMapRendererSequentialJob job( settings );
  job.start();
  job.waitForFinished();
  const QImage img = job.renderedImage();
  if ( img.isNull() || !img.save( outPngPath, "PNG" ) )
    return paleo::VoidResult::error(
        QStringLiteral( "sourcesink.render_save_failed" ),
        QStringLiteral( "保存源汇渲染预览 PNG 失败：%1" ).arg( outPngPath ) );
  return paleo::VoidResult::ok( {} );
}

struct SourceSinkCanvasToolHost::Impl
{
  QPointer<QgisCanvasController> canvasCtl;
  QPointer<QgisEditingService> editingSvc;
  std::function<bool( const QString & )> managedEditStarter;
  QPointer<QgsMapTool> tool;
  SourceSinkRotationEditSession *edit = nullptr;
  QPointer<QgisCanvasController> editCanvasCtl;
};

SourceSinkCanvasToolHost::SourceSinkCanvasToolHost( QObject *parent )
  : QObject( parent ), m_impl( new Impl() )
{
}

SourceSinkCanvasToolHost::~SourceSinkCanvasToolHost()
{
  stopCapture();
  stopEditSession();
  delete m_impl;
  m_impl = nullptr;
}

void SourceSinkCanvasToolHost::setEditingService( QgisEditingService *editingSvc )
{
  if ( !m_impl )
    return;
  m_impl->editingSvc = editingSvc;
  if ( m_impl->edit && !m_impl->managedEditStarter )
    m_impl->edit->setLayerEditStarter( [svc = QPointer<QgisEditingService>( editingSvc )]( QgsVectorLayer *vl ) {
      return svc ? svc->beginEdit( vl, nullptr ) : ( vl && vl->startEditing() );
    } );
}

void SourceSinkCanvasToolHost::setManagedEditStarter( std::function<bool( const QString &layerId )> starter )
{
  if ( !m_impl )
    return;
  m_impl->managedEditStarter = std::move( starter );
  if ( m_impl->edit )
  {
    auto fn = m_impl->managedEditStarter;
    auto svc = m_impl->editingSvc;
    m_impl->edit->setLayerEditStarter( [fn, svc]( QgsVectorLayer *vl ) {
      if ( fn && vl && fn( vl->id() ) ) return true;
      return svc ? svc->beginEdit( vl, nullptr ) : ( vl && vl->startEditing() );
    } );
  }
}

paleo::VoidResult SourceSinkCanvasToolHost::startSourceCapture( QgisCanvasController *canvasCtl,
                                                                const QString &unitId )
{
  if ( !canvasCtl || !canvasCtl->canvas() )
    return paleo::VoidResult::error( QStringLiteral( "sourcesink.no_canvas" ),
                                     QStringLiteral( "地图画布未就绪" ) );
  stopEditSession();
  stopCapture();
  m_impl->canvasCtl = canvasCtl;
  QgsProject *proj = resolveTargetProject( canvasCtl );
  if ( QgsVectorLayer *vl = findSourceSinkLayer( proj, unitId, false ) )
  {
    paleo::constraintcrs::ensureCanonicalStoreCrs( vl );
    canvasCtl->canvas()->setCurrentLayer( vl );
    if ( m_impl->managedEditStarter && !vl->readOnly() )
      (void)m_impl->managedEditStarter( vl->id() );
  }
  auto *tool = new SourcePointAzimuthTool(
      canvasCtl->canvas(),
      [this, ctl = QPointer<QgisCanvasController>( canvasCtl )]( const QPointF &pt, double az,
                                                                 const SourceOriginProvenance &origin ) {
        const auto res = transformPointFromCanvas( ctl.data(), pt );
        if ( !res )
        {
          emit captureError( res.message() );
          return;
        }
        const double normAz = normalizeAzimuthDeg( az );
        emit sourceCaptured( res.value(), normAz );
        emit sourceCapturedWithOrigin( res.value(), normAz, origin );
      },
      [this]() {
        stopCapture();
        emit captureAborted();
      } );
  m_impl->tool = tool;
  canvasCtl->setMapTool( tool );
  return paleo::VoidResult::ok( {} );
}

paleo::VoidResult SourceSinkCanvasToolHost::startSinkCapture( QgisCanvasController *canvasCtl,
                                                              const QString &unitId )
{
  if ( !canvasCtl || !canvasCtl->canvas() )
    return paleo::VoidResult::error( QStringLiteral( "sourcesink.no_canvas" ),
                                     QStringLiteral( "地图画布未就绪" ) );
  stopEditSession();
  stopCapture();
  m_impl->canvasCtl = canvasCtl;
  QgsProject *proj = resolveTargetProject( canvasCtl );
  QgsVectorLayer *vl = findSourceSinkLayer( proj, unitId, true );
  if ( vl )
  {
    paleo::constraintcrs::ensureCanonicalStoreCrs( vl );
    canvasCtl->canvas()->setCurrentLayer( vl );
    if ( m_impl->managedEditStarter && !vl->readOnly() )
      (void)m_impl->managedEditStarter( vl->id() );
  }
  auto *tool = new SinkNativeCaptureTool(
      canvasCtl->canvas(),
      vl,
      [this]( const QVector<SinkPolygonPart> &localParts ) {
        emit sinkPartsCaptured( localParts );
        if ( !localParts.isEmpty() )
          emit sinkCaptured( localParts.first().exterior );
      },
      [this]( const QString &errMsg ) { emit captureError( errMsg ); },
      [this]() {
        stopCapture();
        emit captureAborted();
      } );
  m_impl->tool = tool;
  canvasCtl->setMapTool( tool );
  return paleo::VoidResult::ok( {} );
}

void SourceSinkCanvasToolHost::stopCapture()
{
  if ( !m_impl )
    return;
  if ( m_impl->canvasCtl && m_impl->tool && m_impl->canvasCtl->activeTool() == m_impl->tool )
    m_impl->canvasCtl->deactivateTool();
  if ( m_impl->tool )
  {
    m_impl->tool->deleteLater();
    m_impl->tool = nullptr;
  }
}

bool SourceSinkCanvasToolHost::isCapturing() const
{
  return m_impl && m_impl->canvasCtl && m_impl->tool && m_impl->canvasCtl->activeTool() == m_impl->tool;
}


paleo::VoidResult SourceSinkCanvasToolHost::startEditSession( QgisCanvasController *canvasCtl )
{
  if ( !canvasCtl || !canvasCtl->canvas() )
    return paleo::VoidResult::error( QStringLiteral( "sourcesink.no_canvas" ),
                                     QStringLiteral( "地图画布未就绪" ) );
  stopCapture();
  if ( !m_impl->edit )
  {
    m_impl->edit = new SourceSinkRotationEditSession( this );
    m_impl->edit->setLayerEditStarter(
        [fn = m_impl->managedEditStarter, svc = m_impl->editingSvc]( QgsVectorLayer *vl ) {
          if ( fn && vl && fn( vl->id() ) ) return true;
          return svc ? svc->beginEdit( vl, nullptr ) : ( vl && vl->startEditing() );
        } );
    connect( m_impl->edit, &SourceSinkRotationEditSession::azimuthEdited,
             this, &SourceSinkCanvasToolHost::editAzimuthChanged );
    connect( m_impl->edit, &SourceSinkRotationEditSession::positionEdited,
             this, [this]( const QString &sourceId, const QPointF &canvasPt ) {
               const auto localRes = transformPointFromCanvas( m_impl->editCanvasCtl.data(), canvasPt );
               if ( localRes )
                 emit editPositionChanged( sourceId, localRes.value() );
             } );
    connect( m_impl->edit, &SourceSinkRotationEditSession::numericAzimuthRequested,
             this, &SourceSinkCanvasToolHost::editNumericAzimuthRequested );
    connect( m_impl->edit, &SourceSinkRotationEditSession::selectionChanged,
             this, &SourceSinkCanvasToolHost::editSelectionChanged );
    connect( m_impl->edit, &SourceSinkRotationEditSession::sessionEnded, this, [this]() {
      // 工具被其它地图工具替换：会话自然结束（不在此删除工具，稍后惰性清理）。
      emit editSessionEnded();
    } );
  }
  m_impl->editCanvasCtl = canvasCtl;
  if ( !m_impl->edit->start( canvasCtl->canvas() ) )
    return paleo::VoidResult::error( QStringLiteral( "sourcesink.edit_tool_failed" ),
                                     QStringLiteral( "无法进入源汇编辑模式" ) );
  return paleo::VoidResult::ok( {} );
}

void SourceSinkCanvasToolHost::stopEditSession()
{
  if ( m_impl && m_impl->edit )
  {
    m_impl->edit->stop();
  }
}

bool SourceSinkCanvasToolHost::isEditSessionActive() const
{
  return m_impl && m_impl->edit && m_impl->edit->isActive();
}

void SourceSinkCanvasToolHost::setEditSources( const QVector<QPair<QString, QPointF>> &idsAndLocalPoints,
                                              const QVector<double> &azimuths )
{
  if ( !m_impl || !m_impl->edit )
    return;
  QVector<RotationEditSource> out;
  QgsMapCanvas *canvas = m_impl->editCanvasCtl ? m_impl->editCanvasCtl->canvasIfCreated() : nullptr;
  const QgsCoordinateReferenceSystem canvasCrs = canvas ? canvas->mapSettings().destinationCrs()
                                                        : QgsCoordinateReferenceSystem();
  const QgsCoordinateReferenceSystem storeCrs = paleo::constraintcrs::storeCrs();
  const bool needXform = canvas && canvasCrs.isValid() && storeCrs.isValid() &&
                         !( canvasCrs == storeCrs || canvasCrs.toWkt() == storeCrs.toWkt() );
  for ( int i = 0; i < idsAndLocalPoints.size(); ++i )
  {
    RotationEditSource s;
    s.id = idsAndLocalPoints[i].first;
    s.canvasPoint = idsAndLocalPoints[i].second;
    if ( needXform )
    {
      try
      {
        QgsCoordinateTransform xf( storeCrs, canvasCrs, canvas->mapSettings().transformContext() );
        if ( !xf.isValid() )
          continue;
        const QgsPointXY p = xf.transform( QgsPointXY( s.canvasPoint.x(), s.canvasPoint.y() ) );
        if ( !std::isfinite( p.x() ) || !std::isfinite( p.y() ) )
          continue;
        s.canvasPoint = QPointF( p.x(), p.y() );
      }
      catch ( const QgsCsException & )
      {
        continue;
      }
    }
    s.azimuthDeg = i < azimuths.size() ? normalizeAzimuthDeg( azimuths[i] ) : 0.0;
    out.append( s );
  }
  m_impl->edit->setSources( out );
}

QString SourceSinkCanvasToolHost::selectedEditSourceId() const
{
  return ( m_impl && m_impl->edit ) ? m_impl->edit->selectedSourceId() : QString();
}

void SourceSinkCanvasToolHost::selectEditSource( const QString &sourceId )
{
  if ( m_impl && m_impl->edit )
    m_impl->edit->selectSource( sourceId );
}

bool SourceSinkCanvasToolHost::rotationHandleVisible() const
{
  return m_impl && m_impl->edit && m_impl->edit->handleVisible();
}

QPointF SourceSinkCanvasToolHost::rotationHandlePixelPosition() const
{
  return ( m_impl && m_impl->edit ) ? m_impl->edit->handlePixelPosition() : QPointF();
}

} // namespace SourceSink

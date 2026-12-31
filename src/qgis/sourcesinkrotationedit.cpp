// 层：QGIS 封装
#include "sourcesinkrotationedit.h"
#include "sourcesinkgeom_internal.h"

#include "../domain/sourcesink/sourcesinksystem.h"

#include <qgsfeature.h>
#include <qgsfeaturerequest.h>
#include <qgsmapcanvas.h>
#include <qgsmapcanvasitem.h>
#include <qgsmapmouseevent.h>
#include <qgsmaptool.h>
#include <qgsmaptopixel.h>
#include <qgsrubberband.h>
#include <qgsvectorlayer.h>
#include <qgsvertexmarker.h>

#include <QKeyEvent>
#include <QPainter>

#include <algorithm>
#include <cmath>
#include <limits>
#include <optional>

namespace SourceSink
{

namespace
{

constexpr double kPi = 3.14159265358979323846;
// 箭头符号 8 mm，尖端约在中心外 4 mm；手柄放在尖端外侧。
constexpr double kArrowTipMm = 4.2;
constexpr double kHandleGapPx = 12.0;
constexpr double kHandleHitPx = 11.0;
constexpr double kSourceHitPx = 16.0;

double mmToPx( const QgsMapCanvas *canvas, double mm )
{
  const double dpi = canvas ? canvas->logicalDpiX() : 96.0;
  return mm * ( dpi > 1.0 ? dpi : 96.0 ) / 25.4;
}

double handleRadiusPx( const QgsMapCanvas *canvas )
{
  return mmToPx( canvas, kArrowTipMm ) + kHandleGapPx;
}

QPointF pixelOf( const QgsMapCanvas *canvas, const QPointF &mapPt )
{
  const QgsPointXY p = canvas->mapSettings().mapToPixel().transform( QgsPointXY( mapPt.x(), mapPt.y() ) );
  return QPointF( p.x(), p.y() );
}

QPointF mapOfPixel( const QgsMapCanvas *canvas, const QPointF &px )
{
  const QgsPointXY p = canvas->mapSettings().mapToPixel().toMapCoordinates( px.x(), px.y() );
  return QPointF( p.x(), p.y() );
}

// 方位角度数标签：锚定在手柄外侧，显示「NNN.N°」，双击可输入度数。
class AzimuthBadgeItem final : public QgsMapCanvasItem
{
  public:
    explicit AzimuthBadgeItem( QgsMapCanvas *canvas )
      : QgsMapCanvasItem( canvas )
    {
      m_font.setPointSizeF( 8.5 );
      m_font.setBold( true );
      setZValue( 95 );
    }

    void setBadge( const QgsPointXY &anchor, const QPointF &pixelOffset, const QString &text )
    {
      m_anchor = anchor;
      m_offset = pixelOffset;
      m_text = text;
      const QFontMetricsF fm( m_font );
      const QSizeF ts = fm.size( Qt::TextSingleLine, m_text );
      m_box = QRectF( -( ts.width() / 2.0 + 5.0 ), -( ts.height() / 2.0 + 2.0 ),
                      ts.width() + 10.0, ts.height() + 4.0 );
      updatePosition();
    }

    QRectF pixelRect( const QgsMapCanvas *canvas ) const
    {
      return m_box.translated( pixelOf( canvas, QPointF( m_anchor.x(), m_anchor.y() ) ) + m_offset );
    }

    void updatePosition() override
    {
      prepareGeometryChange();
      setPos( toCanvasCoordinates( m_anchor ) + m_offset );
      update();
    }

    QRectF boundingRect() const override { return m_box.adjusted( -2.0, -2.0, 2.0, 2.0 ); }

  protected:
    void paint( QPainter *painter ) override
    {
      if ( !painter || m_text.isEmpty() )
        return;
      painter->save();
      painter->setRenderHint( QPainter::Antialiasing, true );
      painter->setPen( QPen( QColor( QStringLiteral( "#1F4E79" ) ), 1.0 ) );
      painter->setBrush( QColor( 255, 255, 255, 235 ) );
      painter->drawRoundedRect( m_box, 3.0, 3.0 );
      painter->setFont( m_font );
      painter->setPen( QColor( QStringLiteral( "#1F4E79" ) ) );
      painter->drawText( m_box, Qt::AlignCenter, m_text );
      painter->restore();
    }

  private:
    QgsPointXY m_anchor;
    QPointF m_offset;
    QString m_text;
    QFont m_font;
    QRectF m_box;
};

} // namespace

QPointF rotationHandlePixelOffset( double azimuthDeg, double radiusPx )
{
  const double az = normalizeAzimuthDeg( azimuthDeg );
  const double rad = ( std::isfinite( az ) ? az : 0.0 ) * kPi / 180.0;
  return QPointF( radiusPx * std::sin( rad ), -radiusPx * std::cos( rad ) );
}

double azimuthFromScreenDrag( const QPointF &sourcePx, const QPointF &pointerPx, double fallbackDeg )
{
  const double dx = pointerPx.x() - sourcePx.x();
  const double dy = pointerPx.y() - sourcePx.y();
  if ( !std::isfinite( dx ) || !std::isfinite( dy ) || std::hypot( dx, dy ) < 1.0 )
    return normalizeAzimuthDeg( fallbackDeg );
  // 屏幕 y 向下，北为 -y：atan2(dx, -dy) 即正北 0° 顺时针。
  return normalizeAzimuthDeg( std::atan2( dx, -dy ) * 180.0 / kPi );
}

double snapAzimuthDeg( double azimuthDeg, double stepDeg )
{
  const double az = normalizeAzimuthDeg( azimuthDeg );
  if ( !std::isfinite( az ) || !( stepDeg > 0.0 ) )
    return az;
  return normalizeAzimuthDeg( std::round( az / stepDeg ) * stepDeg );
}

// 编辑模式地图工具。
class SourceSinkRotationEditTool : public QgsMapTool
{
  public:
    explicit SourceSinkRotationEditTool( QgsMapCanvas *canvas, SourceSinkRotationEditSession *session )
      : QgsMapTool( canvas ), m_session( session )
    {
      mToolName = QObject::tr( "编辑源方位" );
      setCursor( Qt::ArrowCursor );
    }

    ~SourceSinkRotationEditTool() override { clearOverlay(); }

    void activate() override
    {
      m_active = true;
      QgsMapTool::activate();
      refreshOverlay();
    }

    void deactivate() override
    {
      const bool wasActive = m_active;
      m_active = false;
      cancelDrag();
      clearOverlay();
      QgsMapTool::deactivate();
      if ( wasActive && m_session && !m_session->isStopping() )
        m_session->notifySessionEnded();
    }

    bool isActiveTool() const { return m_active && canvas() && canvas()->mapTool() == this; }

    void setLayerEditStarter( std::function<bool( QgsVectorLayer * )> starter )
    {
      m_editStarter = std::move( starter );
    }

    void setSources( const QVector<RotationEditSource> &sources )
    {
      m_sources = sources;
      if ( indexOf( m_selectedId ) < 0 )
        m_selectedId.clear();
      if ( !m_dragging )
        refreshOverlay();
    }

    QString selectedSourceId() const { return m_selectedId; }

    void selectSource( const QString &id )
    {
      const QString next = indexOf( id ) >= 0 ? id : QString();
      if ( next == m_selectedId )
        return;
      m_selectedId = next;
      refreshOverlay();
      if ( m_session )
        m_session->notifySelectionChanged( m_selectedId );
    }

    bool handleVisible() const { return m_handle != nullptr; }

    QPointF handlePixelPosition() const
    {
      const int idx = indexOf( m_selectedId );
      if ( !m_handle || idx < 0 || !canvas() )
        return QPointF( std::numeric_limits<double>::quiet_NaN(), std::numeric_limits<double>::quiet_NaN() );
      const QPointF c = pixelOf( canvas(), m_sources[idx].canvasPoint );
      return c + rotationHandlePixelOffset( currentAzimuth( idx ), handleRadiusPx( canvas() ) );
    }

    void canvasPressEvent( QgsMapMouseEvent *e ) override
    {
      if ( !e )
        return;
      if ( e->button() == Qt::MiddleButton && canvas() )
      {
        m_panning = true;
        m_pendingPan = false;
        setCursor( Qt::ClosedHandCursor );
        canvas()->panAction( e );
        return;
      }
      if ( e->button() != Qt::LeftButton )
        return;
      const QPointF px = e->pos();
      const int sel = indexOf( m_selectedId );
      if ( sel >= 0 && m_handle && hitsHandleOrBadge( px, sel ) )
      {
        m_dragging = true;
        m_movingPoint = false;
        m_dragAzimuth = m_sources[sel].azimuthDeg;
        beginLiveEditCommand( m_sources[sel].id, false );
        return;
      }
      const int hit = hitSource( px );
      if ( hit >= 0 )
      {
        selectSource( m_sources[hit].id );
        m_pendingMove = true;
        m_pressPos = px;
        return;
      }
      m_pendingPan = true;
      m_pressPos = px;
    }

    void canvasMoveEvent( QgsMapMouseEvent *e ) override
    {
      if ( !e )
        return;
      if ( m_panning && canvas() )
      {
        canvas()->panAction( e );
        return;
      }
      if ( m_pendingPan && canvas() && std::hypot( e->pos().x() - m_pressPos.x(), e->pos().y() - m_pressPos.y() ) > 4.0 )
      {
        m_pendingPan = false;
        m_panning = true;
        setCursor( Qt::ClosedHandCursor );
        canvas()->panAction( e );
        return;
      }
      const int sel = indexOf( m_selectedId );
      if ( m_pendingMove && sel >= 0 &&
           std::hypot( e->pos().x() - m_pressPos.x(), e->pos().y() - m_pressPos.y() ) > 4.0 )
      {
        m_pendingMove = false;
        m_dragging = true;
        m_movingPoint = true;
        m_dragPoint = m_sources[sel].canvasPoint;
        beginLiveEditCommand( m_sources[sel].id, true );
        setCursor( Qt::SizeAllCursor );
      }
      if ( !m_dragging || sel < 0 )
      {
        if ( sel >= 0 && m_handle && hitsHandleOrBadge( e->pos(), sel ) )
          setCursor( Qt::OpenHandCursor );
        else if ( hitSource( e->pos() ) >= 0 )
          setCursor( Qt::SizeAllCursor );
        else
          setCursor( Qt::ArrowCursor );
        return;
      }
      if ( m_movingPoint )
      {
        const QgsPointXY mp = toMapCoordinates( e->pos() );
        m_dragPoint = QPointF( mp.x(), mp.y() );
        previewLayerPosition( m_sources[sel], m_dragPoint );
        refreshOverlay();
        return;
      }
      double az = azimuthFromScreenDrag( pixelOf( canvas(), m_sources[sel].canvasPoint ), e->pos(),
                                         m_sources[sel].azimuthDeg );
      if ( e->modifiers() & Qt::ShiftModifier )
        az = snapAzimuthDeg( az );
      m_dragAzimuth = az;
      previewLayerAzimuth( m_sources[sel], az );
      refreshOverlay();
    }

    void canvasReleaseEvent( QgsMapMouseEvent *e ) override
    {
      if ( !e )
        return;
      if ( m_panning && ( e->button() == Qt::MiddleButton || e->button() == Qt::LeftButton ) )
      {
        m_panning = false; setCursor( Qt::ArrowCursor );
        if ( canvas() ) canvas()->panActionEnd( e->pos() );
        refreshOverlay(); return;
      }
      if ( e->button() == Qt::RightButton )
      {
        m_pendingPan = false; m_pendingMove = false;
        if ( m_dragging ) cancelDrag(); else selectSource( QString() );
        return;
      }
      if ( e->button() != Qt::LeftButton ) return;
      if ( m_pendingPan ) { m_pendingPan = false; selectSource( QString() ); return; }
      m_pendingMove = false;
      if ( !m_dragging )
        return;
      const int sel = indexOf( m_selectedId );
      const bool wasMoving = m_movingPoint;
      m_dragging = false;
      m_movingPoint = false;
      setCursor( Qt::ArrowCursor );
      if ( sel < 0 )
      {
        rollbackPreview();
        refreshOverlay();
        return;
      }
      const QString id = m_sources[sel].id;
      if ( wasMoving )
      {
        const QPointF pt = m_dragPoint;
        const bool moved = std::hypot( pt.x() - m_sources[sel].canvasPoint.x(),
                                       pt.y() - m_sources[sel].canvasPoint.y() ) > 1e-6;
        finishLiveCommand( moved );
        if ( moved )
        {
          m_sources[sel].canvasPoint = pt;
          if ( m_session )
            m_session->notifyPositionEdited( id, pt );
        }
        refreshOverlay();
        return;
      }
      const double az = normalizeAzimuthDeg( m_dragAzimuth );
      const bool changed = std::abs( az - m_sources[sel].azimuthDeg ) > 1e-9;
      if ( m_liveCommandOpen && m_liveLayer )
      {
        finishLiveCommand( changed );
        if ( changed )
          m_sources[sel].azimuthDeg = az;
      }
      else
      {
        rollbackPreview();
      }
      if ( changed && m_session )
        m_session->notifyAzimuthEdited( id, az );
      refreshOverlay();
    }

    void canvasDoubleClickEvent( QgsMapMouseEvent *e ) override
    {
      if ( !e || e->button() != Qt::LeftButton )
        return;
      m_dragging = false;
      const QPointF px = e->pos();
      int sel = indexOf( m_selectedId );
      if ( sel >= 0 && hitsHandleOrBadge( px, sel ) )
      {
        if ( m_session )
          m_session->notifyNumericAzimuthRequested( m_sources[sel].id );
        return;
      }
      const int hit = hitSource( px );
      if ( hit >= 0 )
      {
        selectSource( m_sources[hit].id );
        if ( m_session )
          m_session->notifyNumericAzimuthRequested( m_sources[hit].id );
      }
    }

    void keyPressEvent( QKeyEvent *e ) override
    {
      if ( !e )
        return;
      const int sel = indexOf( m_selectedId );
      if ( e->key() == Qt::Key_Escape )
      {
        if ( m_dragging )
          cancelDrag();
        else
          selectSource( QString() );
        e->accept();
        return;
      }
      if ( sel >= 0 && ( e->key() == Qt::Key_Left || e->key() == Qt::Key_Right ) )
      {
        const double step = ( e->modifiers() & Qt::ShiftModifier ) ? 15.0 : 1.0;
        const double az = normalizeAzimuthDeg( m_sources[sel].azimuthDeg +
                                               ( e->key() == Qt::Key_Right ? step : -step ) );
        writeLiveAzimuthStep( m_sources[sel].id, az );
        if ( m_session )
          m_session->notifyAzimuthEdited( m_sources[sel].id, az );
        e->accept();
        return;
      }
      QgsMapTool::keyPressEvent( e );
    }

  private:
    int indexOf( const QString &id ) const
    {
      if ( id.isEmpty() )
        return -1;
      for ( int i = 0; i < m_sources.size(); ++i )
        if ( m_sources[i].id == id )
          return i;
      return -1;
    }

    double currentAzimuth( int idx ) const
    {
      return m_dragging ? m_dragAzimuth : m_sources[idx].azimuthDeg;
    }

    int hitSource( const QPointF &px ) const
    {
      if ( !canvas() )
        return -1;
      int best = -1;
      double bestD = kSourceHitPx;
      for ( int i = 0; i < m_sources.size(); ++i )
      {
        const QPointF c = pixelOf( canvas(), m_sources[i].canvasPoint );
        // 也允许点中箭头本身：沿方位方向、半径以内的区域。
        const QPointF tip = c + rotationHandlePixelOffset( m_sources[i].azimuthDeg,
                                                           mmToPx( canvas(), kArrowTipMm ) );
        const double d = std::min( std::hypot( px.x() - c.x(), px.y() - c.y() ),
                                   distanceToSegment( px, c, tip ) + 4.0 );
        if ( d <= bestD )
        {
          bestD = d;
          best = i;
        }
      }
      return best;
    }

    static double distanceToSegment( const QPointF &p, const QPointF &a, const QPointF &b )
    {
      const QPointF ab = b - a;
      const double len2 = ab.x() * ab.x() + ab.y() * ab.y();
      double t = len2 > 0 ? ( ( p.x() - a.x() ) * ab.x() + ( p.y() - a.y() ) * ab.y() ) / len2 : 0.0;
      t = std::max( 0.0, std::min( 1.0, t ) );
      const QPointF q = a + ab * t;
      return std::hypot( p.x() - q.x(), p.y() - q.y() );
    }

    bool hitsHandleOrBadge( const QPointF &px, int sel ) const
    {
      if ( !canvas() || sel < 0 )
        return false;
      const QPointF c = pixelOf( canvas(), m_sources[sel].canvasPoint );
      const QPointF h = c + rotationHandlePixelOffset( currentAzimuth( sel ), handleRadiusPx( canvas() ) );
      if ( std::hypot( px.x() - h.x(), px.y() - h.y() ) <= kHandleHitPx )
        return true;
      return m_badge && m_badge->isVisible() && m_badge->pixelRect( canvas() ).adjusted( -2, -2, 2, 2 ).contains( px );
    }

    void cancelDrag()
    {
      m_movingPoint = false;
      m_pendingMove = false;
      m_pendingPan = false;
      m_panning = false;
      setCursor( Qt::ArrowCursor );
      if ( !m_dragging )
        return;
      m_dragging = false;
      if ( m_liveCommandOpen && m_liveLayer )
      {
        m_liveLayer->destroyEditCommand();
        m_liveLayer->triggerRepaint();
      }
      m_liveCommandOpen = false;
      m_liveLayer = nullptr;
      m_liveFid.reset();
      m_liveAzIdx = -1;
      rollbackPreview();
      refreshOverlay();
    }

    std::optional<qint64> findFid( QgsVectorLayer *vl, const QString &featureId ) const
    {
      if ( !vl )
        return std::nullopt;
      const int idIdx = vl->fields().indexOf( QStringLiteral( "feature_id" ) );
      if ( idIdx < 0 )
        return std::nullopt;
      QgsFeatureIterator it = vl->getFeatures();
      QgsFeature f;
      while ( it.nextFeature( f ) )
        if ( f.attribute( idIdx ).toString() == featureId )
          return f.id();
      return std::nullopt;
    }

    bool ensureLayerEditable( QgsVectorLayer *vl ) const
    {
      if ( !vl || vl->readOnly() )
        return false;
      if ( vl->isEditable() )
        return true;
      return m_editStarter ? m_editStarter( vl ) : vl->startEditing();
    }

    void finishLiveCommand( bool commit )
    {
      if ( m_liveCommandOpen && m_liveLayer )
      {
        if ( commit ) { m_liveLayer->endEditCommand(); m_liveLayer->updateExtents(); m_liveLayer->triggerRepaint(); }
        else m_liveLayer->destroyEditCommand();
      }
      m_liveCommandOpen = false; m_liveLayer = nullptr; m_liveFid.reset(); m_liveAzIdx = -1;
    }

    void beginLiveEditCommand( const QString &featureId, bool moveGeom )
    {
      m_liveCommandOpen = false;
      m_liveLayer = nullptr;
      m_liveFid.reset();
      m_liveAzIdx = -1;
      QgsVectorLayer *vl = findSourceLayer( featureId );
      if ( !vl || !ensureLayerEditable( vl ) )
        return;
      const auto fidOpt = findFid( vl, featureId );
      const int azIdx = vl->fields().indexOf( QStringLiteral( "azimuthDeg" ) );
      if ( !fidOpt || ( !moveGeom && azIdx < 0 ) )
        return;
      vl->beginEditCommand( moveGeom ? QObject::tr( "移动源点位置" ) : QObject::tr( "旋转源方位角" ) );
      m_liveLayer = vl;
      m_liveFid = *fidOpt;
      m_liveAzIdx = azIdx;
      m_liveCommandOpen = true;
    }

    void previewLayerPosition( const RotationEditSource &s, const QPointF &canvasPt )
    {
      Q_UNUSED( s );
      if ( !m_liveCommandOpen || !m_liveLayer || !m_liveFid || !canvas() )
        return;
      QgsPointXY layerPt( canvasPt.x(), canvasPt.y() );
      const auto canvasCrs = canvas()->mapSettings().destinationCrs();
      const auto layerCrs = m_liveLayer->crs();
      if ( canvasCrs.isValid() && layerCrs.isValid() && canvasCrs != layerCrs )
      {
        try
        {
          QgsCoordinateTransform xf( canvasCrs, layerCrs, canvas()->mapSettings().transformContext() );
          if ( xf.isValid() )
            layerPt = xf.transform( layerPt );
        }
        catch ( const QgsCsException & ) { return; }
      }
      QgsGeometry geom = QgsGeometry::fromPointXY( layerPt );
      m_liveLayer->changeGeometry( *m_liveFid, geom );
      m_liveLayer->triggerRepaint();
    }

    void writeLiveAzimuthStep( const QString &featureId, double az )
    {
      QgsVectorLayer *vl = findSourceLayer( featureId );
      if ( !vl || !ensureLayerEditable( vl ) )
        return;
      const auto fidOpt = findFid( vl, featureId );
      const int azIdx = vl->fields().indexOf( QStringLiteral( "azimuthDeg" ) );
      if ( !fidOpt || azIdx < 0 )
        return;
      vl->beginEditCommand( QObject::tr( "微调源方位角" ) );
      vl->changeAttributeValue( *fidOpt, azIdx, az );
      vl->endEditCommand();
      vl->triggerRepaint();
    }

    QgsVectorLayer *findSourceLayer( const QString &featureId ) const
    {
      if ( !canvas() )
        return nullptr;
      const auto layers = canvas()->layers();
      for ( QgsMapLayer *l : layers )
      {
        auto *vl = qobject_cast<QgsVectorLayer *>( l );
        if ( !vl )
          continue;
        const QString key = vl->customProperty( QStringLiteral( "paleoLayerId" ) ).toString();
        if ( !key.startsWith( QLatin1String( "source_sink." ) ) || !key.endsWith( QLatin1String( ".sources" ) ) )
          continue;
        const int idIdx = vl->fields().indexOf( QStringLiteral( "feature_id" ) );
        if ( idIdx < 0 )
          continue;
        QgsFeatureIterator it = vl->getFeatures();
        QgsFeature f;
        while ( it.nextFeature( f ) )
          if ( f.attribute( idIdx ).toString() == featureId )
            return vl;
      }
      return nullptr;
    }

    // 拖曳中实时旋转箭头：若目标层已在活编辑会话中则直写编辑缓冲；否则走临时预览兜底。
    void previewLayerAzimuth( const RotationEditSource &s, double az )
    {
      if ( m_liveCommandOpen && m_liveLayer && m_liveFid && m_liveAzIdx >= 0 )
      {
        m_liveLayer->changeAttributeValue( *m_liveFid, m_liveAzIdx, az );
        m_liveLayer->triggerRepaint();
        return;
      }
      QgsVectorLayer *vl = m_previewLayer ? m_previewLayer.data() : findSourceLayer( s.id );
      if ( !vl )
        return;
      if ( !m_previewLayer )
      {
        if ( vl->isEditable() )
          return;
        if ( !ensureLayerEditable( vl ) )
          return;
        m_previewLayer = vl;
      }
      const auto fidOpt = findFid( vl, s.id );
      const int azIdx = vl->fields().indexOf( QStringLiteral( "azimuthDeg" ) );
      if ( fidOpt && azIdx >= 0 )
        vl->changeAttributeValue( *fidOpt, azIdx, az );
      vl->triggerRepaint();
    }

    void rollbackPreview()
    {
      if ( m_previewLayer )
      {
        m_previewLayer->rollBack();
        m_previewLayer->triggerRepaint();
      }
      m_previewLayer = nullptr;
    }

    void clearOverlay()
    {
      delete m_handle;
      m_handle = nullptr;
      delete m_ring;
      m_ring = nullptr;
      delete m_guide;
      m_guide = nullptr;
      delete m_badge;
      m_badge = nullptr;
    }

    void refreshOverlay()
    {
      const int sel = indexOf( m_selectedId );
      if ( !m_active || sel < 0 || !canvas() )
      {
        clearOverlay();
        return;
      }
      const RotationEditSource &s = m_sources[sel];
      const double az = currentAzimuth( sel );
      const QPointF curPt = ( m_dragging && m_movingPoint ) ? m_dragPoint : s.canvasPoint;
      const QgsPointXY center( curPt.x(), curPt.y() );
      const QPointF c = pixelOf( canvas(), curPt );
      const QPointF hPx = c + rotationHandlePixelOffset( az, handleRadiusPx( canvas() ) );
      const QPointF hMap = mapOfPixel( canvas(), hPx );

      if ( !m_ring )
      {
        m_ring = new QgsVertexMarker( canvas() );
        m_ring->setIconType( QgsVertexMarker::ICON_CIRCLE );
        m_ring->setIconSize( static_cast<int>( std::round( 2.0 * ( mmToPx( canvas(), kArrowTipMm ) + 5.0 ) ) ) );
        m_ring->setColor( QColor( QStringLiteral( "#1F77D0" ) ) );
        m_ring->setFillColor( QColor( 31, 119, 208, 0 ) );
        m_ring->setPenWidth( 2 );
        m_ring->setZValue( 92 );
      }
      m_ring->setCenter( center );

      if ( !m_guide )
      {
        m_guide = new QgsRubberBand( canvas(), Qgis::GeometryType::Line );
        QPen pen( QColor( QStringLiteral( "#1F77D0" ) ), 1.2, Qt::DashLine );
        m_guide->setStrokeColor( pen.color() );
        m_guide->setWidth( 1 );
        m_guide->setLineStyle( Qt::DashLine );
        m_guide->setZValue( 92 );
      }
      m_guide->reset( Qgis::GeometryType::Line );
      m_guide->addPoint( center, false );
      m_guide->addPoint( QgsPointXY( hMap.x(), hMap.y() ), true );

      if ( !m_handle )
      {
        m_handle = new QgsVertexMarker( canvas() );
        m_handle->setIconType( QgsVertexMarker::ICON_CIRCLE );
        m_handle->setIconSize( 13 );
        m_handle->setColor( QColor( QStringLiteral( "#0B3D6E" ) ) );
        m_handle->setFillColor( QColor( QStringLiteral( "#FFD54A" ) ) );
        m_handle->setPenWidth( 2 );
        m_handle->setZValue( 96 );
      }
      m_handle->setCenter( QgsPointXY( hMap.x(), hMap.y() ) );

      if ( !m_badge )
        m_badge = new AzimuthBadgeItem( canvas() );
      const QPointF dir = rotationHandlePixelOffset( az, 1.0 );
      const QPointF labelOffset = rotationHandlePixelOffset( az, handleRadiusPx( canvas() ) ) + dir * 22.0;
      m_badge->setBadge( center, labelOffset,
                         QStringLiteral( "%1°" ).arg( normalizeAzimuthDeg( az ), 0, 'f', 1 ) );
      m_badge->show();
      canvas()->update();
    }

    SourceSinkRotationEditSession *m_session = nullptr;
    QVector<RotationEditSource> m_sources;
    QString m_selectedId;
    bool m_active = false;
    bool m_dragging = false, m_movingPoint = false, m_pendingMove = false, m_pendingPan = false, m_panning = false;
    QPointF m_pressPos, m_dragPoint;
    double m_dragAzimuth = 0.0;
    QgsVertexMarker *m_handle = nullptr;
    QgsVertexMarker *m_ring = nullptr;
    QgsRubberBand *m_guide = nullptr;
    AzimuthBadgeItem *m_badge = nullptr;
    QPointer<QgsVectorLayer> m_previewLayer;
    QPointer<QgsVectorLayer> m_liveLayer;
    std::optional<qint64> m_liveFid;
    int m_liveAzIdx = -1;
    bool m_liveCommandOpen = false;
    std::function<bool( QgsVectorLayer * )> m_editStarter;
};

SourceSinkRotationEditSession::SourceSinkRotationEditSession( QObject *parent )
  : QObject( parent )
{
}

SourceSinkRotationEditSession::~SourceSinkRotationEditSession()
{
  stop();
}

void SourceSinkRotationEditSession::setLayerEditStarter(
    std::function<bool( QgsVectorLayer * )> starter )
{
  m_editStarter = std::move( starter );
  if ( m_tool )
    m_tool->setLayerEditStarter( m_editStarter );
}

void SourceSinkRotationEditSession::notifyAzimuthEdited( const QString &sourceId, double azimuthDeg )
{
  emit azimuthEdited( sourceId, azimuthDeg );
}

void SourceSinkRotationEditSession::notifyPositionEdited( const QString &sourceId, const QPointF &canvasPoint )
{
  emit positionEdited( sourceId, canvasPoint );
}

void SourceSinkRotationEditSession::notifyNumericAzimuthRequested( const QString &sourceId )
{
  emit numericAzimuthRequested( sourceId );
}

void SourceSinkRotationEditSession::notifySelectionChanged( const QString &sourceId )
{
  emit selectionChanged( sourceId );
}

void SourceSinkRotationEditSession::notifySessionEnded()
{
  emit sessionEnded();
}

bool SourceSinkRotationEditSession::start( QgsMapCanvas *canvas )
{
  if ( !canvas )
    return false;
  if ( m_tool && m_canvas == canvas && m_tool->isActiveTool() )
    return true;
  stop();
  m_canvas = canvas;
  m_tool = new SourceSinkRotationEditTool( canvas, this );
  m_tool->setLayerEditStarter( m_editStarter );
  canvas->setMapTool( m_tool );
  return m_tool->isActiveTool();
}

void SourceSinkRotationEditSession::stop()
{
  // m_tool 是 QPointer：画布先销毁时 QGIS 已把工具（画布子对象）删除并置空，
  // 这里不再二次释放（QG-07-F05）。
  if ( !m_tool )
  {
    m_canvas = nullptr;
    return;
  }
  SourceSinkRotationEditTool *tool = m_tool;
  m_tool = nullptr; // 阻止 deactivate 再次通知
  m_stopping = true;
  if ( m_canvas && m_canvas->mapTool() == tool )
    m_canvas->unsetMapTool( tool );
  delete tool;
  m_stopping = false;
  m_canvas = nullptr;
}

bool SourceSinkRotationEditSession::isActive() const
{
  return m_tool && m_tool->isActiveTool();
}

void SourceSinkRotationEditSession::setSources( const QVector<RotationEditSource> &sources )
{
  if ( m_tool )
    m_tool->setSources( sources );
}

QString SourceSinkRotationEditSession::selectedSourceId() const
{
  return m_tool ? m_tool->selectedSourceId() : QString();
}

void SourceSinkRotationEditSession::selectSource( const QString &sourceId )
{
  if ( m_tool )
    m_tool->selectSource( sourceId );
}

bool SourceSinkRotationEditSession::handleVisible() const
{
  return m_tool && m_tool->isActiveTool() && m_tool->handleVisible();
}

QPointF SourceSinkRotationEditSession::handlePixelPosition() const
{
  if ( !m_tool )
    return QPointF( std::numeric_limits<double>::quiet_NaN(), std::numeric_limits<double>::quiet_NaN() );
  return m_tool->handlePixelPosition();
}

namespace qgis_detail
{

class SourceDragPreviewItem final : public QgsMapCanvasItem
{
  public:
    explicit SourceDragPreviewItem( QgsMapCanvas *canvas )
      : QgsMapCanvasItem( canvas )
    {
      m_font.setPointSizeF( 8.5 );
      m_font.setBold( true );
      setZValue( 96 );
    }

    void setDragState( const QPointF &originMap, const QPointF &targetMap, double azimuthDeg )
    {
      m_origin = QgsPointXY( originMap.x(), originMap.y() );
      m_target = QgsPointXY( targetMap.x(), targetMap.y() );
      m_text = QStringLiteral( "%1°" ).arg( normalizeAzimuthDeg( azimuthDeg ), 0, 'f', 1 );
      updatePosition();
    }

    void updatePosition() override
    {
      prepareGeometryChange();
      const QPointF p0 = toCanvasCoordinates( m_origin );
      const QPointF p1 = toCanvasCoordinates( m_target );
      setPos( p0 );
      m_delta = p1 - p0;
      const QFontMetricsF fm( m_font );
      const QSizeF ts = fm.size( Qt::TextSingleLine, m_text );
      const double len = std::hypot( m_delta.x(), m_delta.y() );
      const QPointF dir = len >= 1.0 ? ( m_delta / len ) : QPointF( 0.0, -1.0 );
      const QPointF badgeCenter = m_delta + dir * 20.0;
      m_badgeRect = QRectF( badgeCenter.x() - ts.width() / 2.0 - 5.0,
                            badgeCenter.y() - ts.height() / 2.0 - 2.0,
                            ts.width() + 10.0, ts.height() + 4.0 );
      QRectF bounds( -10.0, -10.0, 20.0, 20.0 );
      bounds = bounds.united( QRectF( m_delta.x() - 18.0, m_delta.y() - 18.0, 36.0, 36.0 ) );
      bounds = bounds.united( m_badgeRect );
      m_bounds = bounds.adjusted( -4.0, -4.0, 4.0, 4.0 );
      update();
    }

    QRectF boundingRect() const override { return m_bounds; }

  protected:
    void paint( QPainter *painter ) override
    {
      if ( !painter )
        return;
      painter->save();
      painter->setRenderHint( QPainter::Antialiasing, true );
      const double len = std::hypot( m_delta.x(), m_delta.y() );
      if ( len >= 1.5 )
      {
        const QPointF u = m_delta / len;
        const QPointF perp( -u.y(), u.x() );
        const double headLen = std::clamp( len * 0.32, 9.0, 15.0 );
        const double headHalfW = headLen * 0.48;
        const QPointF shaftEnd = m_delta - u * ( headLen * 0.65 );
        painter->setPen( QPen( QColor( QStringLiteral( "#6E220E" ) ), 4.2, Qt::SolidLine, Qt::RoundCap ) );
        painter->drawLine( QPointF( 0.0, 0.0 ), shaftEnd );
        painter->setPen( QPen( QColor( QStringLiteral( "#D94E28" ) ), 2.4, Qt::SolidLine, Qt::RoundCap ) );
        painter->drawLine( QPointF( 0.0, 0.0 ), shaftEnd );
        QPolygonF head;
        head << m_delta
             << ( m_delta - u * headLen + perp * headHalfW )
             << ( m_delta - u * headLen - perp * headHalfW );
        painter->setPen( QPen( QColor( QStringLiteral( "#6E220E" ) ), 1.2, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin ) );
        painter->setBrush( QColor( QStringLiteral( "#D94E28" ) ) );
        painter->drawPolygon( head );
      }
      // 起点白色圆心锚点（压在箭杆起点之上）
      painter->setPen( QPen( QColor( QStringLiteral( "#6E220E" ) ), 1.8 ) );
      painter->setBrush( QColor( QStringLiteral( "#FFFFFF" ) ) );
      painter->drawEllipse( QPointF( 0.0, 0.0 ), 4.5, 4.5 );
      if ( !m_text.isEmpty() && len >= 1.5 )
      {
        painter->setPen( QPen( QColor( QStringLiteral( "#6E220E" ) ), 1.0 ) );
        painter->setBrush( QColor( 255, 255, 255, 238 ) );
        painter->drawRoundedRect( m_badgeRect, 3.0, 3.0 );
        painter->setFont( m_font );
        painter->setPen( QColor( QStringLiteral( "#6E220E" ) ) );
        painter->drawText( m_badgeRect, Qt::AlignCenter, m_text );
      }
      painter->restore();
    }

  private:
    QgsPointXY m_origin;
    QgsPointXY m_target;
    QPointF m_delta;
    QString m_text;
    QFont m_font;
    QRectF m_badgeRect;
    QRectF m_bounds{ -14.0, -14.0, 28.0, 28.0 };
};

SourceDragPreviewItem *createSourceDragPreviewItem( QgsMapCanvas *canvas )
{
  return canvas ? new SourceDragPreviewItem( canvas ) : nullptr;
}

void updateSourceDragPreviewItem( SourceDragPreviewItem *item, const QPointF &originMap,
                                  const QPointF &targetMap, double azimuthDeg )
{
  if ( item )
    item->setDragState( originMap, targetMap, azimuthDeg );
}

void destroySourceDragPreviewItem( SourceDragPreviewItem *&item )
{
  delete item;
  item = nullptr;
}

} // namespace qgis_detail

} // namespace SourceSink

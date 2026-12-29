// 层：QGIS 封装
#include "previewmapcanvas.h"
#include "coordinateformat.h"
#include "coordinatetoolsdialog.h"
#include "coordinatemaptool.h"
#include "crsselector.h"
#include "projectmapreference.h"
#include "projectmapreference_canvas.h"
#include "mappingartifactwriter.h"
#include "onlinebasemap.h"
#include "onlinebasemap_canvas.h"

#include "../catalog/datacatalog.h" // localGridCrsWkt（datum-free 工程网格）

#include <QElapsedTimer>
#include <QEvent>
#include <QKeyEvent>
#include <QLabel>
#include <QMouseEvent>
#include <QPixmap>
#include <QResizeEvent>
#include <QVBoxLayout>

#include <qgslayertreemapcanvasbridge.h>
#include <qgsmapcanvas.h>
#include <qgsmaplayer.h>
#include <qgsmaprenderercustompainterjob.h>
#include <qgsmapsettings.h>
#include <qgsproject.h>
#include <qgsrasterdataprovider.h>
#include <qgsrasterlayer.h>
#include <qgsvectorlayer.h>

#include <qgsmessagelog.h>

#include <algorithm>
#include <cmath>

namespace
{
  // 相邻范围判等（浮点容差按视口比例）。
  bool sameExtent( const QgsRectangle &a, const QgsRectangle &b )
  {
    const double tol = std::max( std::abs( a.width() ), 1.0 ) * 1e-9;
    return std::abs( a.xMinimum() - b.xMinimum() ) < tol &&
           std::abs( a.yMinimum() - b.yMinimum() ) < tol &&
           std::abs( a.width() - b.width() ) < tol &&
           std::abs( a.height() - b.height() ) < tol;
  }
} // namespace

PreviewMapCanvas::PreviewMapCanvas( QWidget *parent )
  : QWidget( parent )
{
  setFocusPolicy( Qt::StrongFocus );
  m_trackTimer.start();

  m_canvas = new QgsMapCanvas( this );
  m_canvas->setObjectName( QStringLiteral( "previewMapInnerCanvas" ) );
  paleo::onlinebasemap::enableResponsiveForeground(m_canvas);
  m_canvas->enableAntiAliasing( true );
  m_canvas->setCanvasColor( Qt::white ); // 地图按纸面白底（DESIGN.md 数据符号不随暗色）
  m_canvas->setFocusPolicy( Qt::ClickFocus );
  m_canvas->installEventFilter( this ); // 鼠标移动 → mapPositionTracked（节流）

  // 缺省 CRS：工程 datum-free 局部网格（米）。QGIS 空画布不设 CRS 时会按
  // 首层猜，预览必须钉死——绝不允许隐式 EPSG:4326。
  const QgsCoordinateReferenceSystem local =
      QgsCoordinateReferenceSystem::fromWkt( DataCatalog::localGridCrsWkt() );
  if ( local.isValid() )
    m_canvas->setDestinationCrs( local );

  // 渲染状态接线（D1.6）：renderStarting 开表，mapCanvasRefreshed 结表。
  connect( m_canvas, &QgsMapCanvas::renderStarting, this, [this] {
    m_rendering = true;
    m_renderTimer.restart();
    emit renderStarted();
  } );
  connect( m_canvas, &QgsMapCanvas::mapRefreshCanceled, this, [this] {
    // QGIS clears its canceled job before this signal. A replacement job owns its own status.
    if ( m_teardown || !m_rendering || m_canvas->isDrawing() ) return;
    m_rendering = false;
    emit renderCanceled();
  } );
  connect( m_canvas, &QgsMapCanvas::mapCanvasRefreshed, this, [this] {
    m_rendering = false;
    m_lastRenderMs = m_renderTimer.isValid() ? m_renderTimer.elapsed() : 0;
    const QList<QgsMapLayer *> current = m_canvas->layers();
    m_lastRenderElements = estimateElements( current );
    hidePreviewOverlay(); // 低清/缓存快照让位真渲（D6.1）
    emit renderCompleted( m_lastRenderMs, current.size(), m_lastRenderElements );
  } );
  // 视图历史（D3.3）：交互平移/缩放经 extentsChanged 入栈「变更前」的范围
  // （#78：入栈新范围会让第一次回退变成无操作，且初始视图永远回不去）；
  // 程序式缩放由 setExtentInternal 直接压栈并置抑制位，避免双记。
  connect( m_canvas, &QgsMapCanvas::extentsChanged, this, [this] {
    const QgsRectangle ext = m_canvas->extent();
    if ( !m_suppressHistory )
    {
      if ( m_lastExtent.isNull() )
        m_lastExtent = ext; // 首个范围变化只建立基线，没有可回退的「前一格」
      else
        pushHistory( m_lastExtent );
    }
    m_lastExtent = ext;
    emit extentChanged( ext );
  } );
  connect( m_canvas, &QgsMapCanvas::scaleChanged, this, &PreviewMapCanvas::scaleChanged );

  auto *lay = new QVBoxLayout( this );
  lay->setContentsMargins( 0, 0, 0, 0 );
  lay->setSpacing( 0 );
  lay->addWidget( m_canvas );
}

PreviewMapCanvas::~PreviewMapCanvas()
{
  // D1.9 销毁安全：在飞渲染任务全部取消。工具不在此 unset——
  // QgsMapCanvas::unsetMapTool 会构造 QCursor，进程收尾（平台拆除后）
  // 构造 QCursor 即 qFatal（实测 SIGABRT）；画布析构自带工具回收。
  // #483：置 teardown 后层 destroyed 钩子静默——~QObject 删子对象时
  // 画布（先建）先于层销毁，钩子里同步画布即碰已亡对象。
  m_teardown = true;
  if ( m_canvas )
    m_canvas->stopRendering();
}

void PreviewMapCanvas::setLayers( const QList<QgsMapLayer *> &layers )
{
  // FD-003：整表置换时摘除「旧表 − 新表」层的三层记账——旧实现只加不减，
  // forgetLayer 又对已置换层早退，被置换层的陈旧条目（以裸指针为键）永久
  // 累积；分配器地址复用时，新层经 !contains 守卫直接继承陈旧可见性/透明
  // 度/混合模式。仍在新表中的层不重置（重排/叠加不得清用户显式设置）。
  for ( QgsMapLayer *old : std::as_const( m_layers ) )
  {
    if ( layers.contains( old ) )
      continue;
    m_visible.remove( old );
    m_opacity.remove( old );
    m_blend.remove( old );
  }
  m_layers = layers;
  for ( QgsMapLayer *l : layers )
  {
    if (l && l->providerType() == QLatin1String("gdal")) MappingArtifactWriter::restoreRasterCrs(l);
    MappingArtifactWriter::restoreVectorCrs(l); // 非矢量早退
    watchLayer( l );
    if ( !m_visible.contains( l ) )
      m_visible.insert( l, true );
    if ( !m_opacity.contains( l ) )
      m_opacity.insert( l, 1.0 );
    if ( !m_blend.contains( l ) )
      m_blend.insert( l, QPainter::CompositionMode_SourceOver );
  }
  syncCanvasLayers();
}

void PreviewMapCanvas::addLayer( QgsMapLayer *layer )
{
  if ( !layer || m_layers.contains( layer ) )
    return;
  if (layer->providerType() == QLatin1String("gdal")) MappingArtifactWriter::restoreRasterCrs(layer);
  MappingArtifactWriter::restoreVectorCrs(layer); // 非矢量早退
  watchLayer( layer );
  m_layers.prepend( layer );
  m_visible.insert( layer, true );
  m_opacity.insert( layer, 1.0 );
  m_blend.insert( layer, QPainter::CompositionMode_SourceOver );
  syncCanvasLayers();
}

void PreviewMapCanvas::insertLayer( int index, QgsMapLayer *layer )
{
  if ( !layer || m_layers.contains( layer ) )
    return;
  if (layer->providerType() == QLatin1String("gdal")) MappingArtifactWriter::restoreRasterCrs(layer);
  MappingArtifactWriter::restoreVectorCrs(layer); // 非矢量早退
  watchLayer( layer );
  const int clamped = qBound( 0, index, m_layers.size() );
  m_layers.insert( clamped, layer );
  m_visible.insert( layer, true );
  m_opacity.insert( layer, 1.0 );
  m_blend.insert( layer, QPainter::CompositionMode_SourceOver );
  syncCanvasLayers();
}

void PreviewMapCanvas::removeLayer( QgsMapLayer *layer )
{
  if ( !layer )
    return;
  m_layers.removeOne( layer );
  m_visible.remove( layer );
  m_opacity.remove( layer );
  m_blend.remove( layer );
  // 记账已清；destroyed 钩子保留无害（forgetLayer 对未登记层早退）。
  syncCanvasLayers();
}

void PreviewMapCanvas::watchLayer( QgsMapLayer *layer )
{
  if ( !layer || layer->property( "paleoPreviewWatched" ).toBool() )
    return; // setLayers 反复重设同层只挂一次钩子（属性随层对象生死）
  // 悬垂防线（#483）：层所有权归调用方父子树，外部直接销毁（未经
  // removeLayer）时自动摘除三层记账并同步画布层表——对照 qgislayerservice
  // 的 destroyed 钩子。
  layer->setProperty( "paleoPreviewWatched", true );
  connect( layer, &QObject::destroyed, this, [receiver = static_cast<QObject *>( this )]( QObject *obj ) {
    if ( auto *canvas = qobject_cast<PreviewMapCanvas *>( receiver ) )
      canvas->forgetLayer( obj );
  } );
}

void PreviewMapCanvas::forgetLayer( QObject *layer )
{
  if ( m_teardown )
    return; // 析构期：画布先于层销毁，不得再同步（见 ~PreviewMapCanvas）
  if ( !layer )
    return;
  // #778：destroyed 回调到达时 QgsMapLayer 子对象已析构，obj 只剩 QObject
  // 部分——对它做 static_cast<QgsMapLayer*> 即 UBSan vptr 诊断。这里只按
  // 地址比较、把活层指针从登记表里摘出来，全程不做向下转换（m_layers 里的
  // 活层指针上转成 QObject* 是良构的）。
  const auto it = std::find_if( m_layers.begin(), m_layers.end(), [layer]( const QgsMapLayer *l ) {
    return static_cast<const QObject *>( l ) == layer;
  } );
  if ( it == m_layers.end() )
    return; // 已被 removeLayer 正常移除（或从未登记）
  const QgsMapLayer *key = *it;
  m_layers.erase( it );
  m_visible.remove( key );
  m_opacity.remove( key );
  m_blend.remove( key );
  syncCanvasLayers(); // 画布层表同步摘除，不再持有已亡层
}

void PreviewMapCanvas::moveLayer( int from, int to )
{
  if ( from < 0 || from >= m_layers.size() || to < 0 || to >= m_layers.size() || from == to )
    return;
  QgsMapLayer *l = m_layers.takeAt( from );
  m_layers.insert( to, l );
  syncCanvasLayers();
}

int PreviewMapCanvas::layerCount() const
{
  return m_layers.size();
}

QList<QgsMapLayer *> PreviewMapCanvas::layers() const
{
  return m_layers;
}

int PreviewMapCanvas::indexOfLayer( const QgsMapLayer *layer ) const
{
  for ( int i = 0; i < m_layers.size(); ++i )
    if ( m_layers.at( i ) == layer )
      return i;
  return -1;
}

QgsMapLayer *PreviewMapCanvas::layerAt( int index ) const
{
  return ( index >= 0 && index < m_layers.size() ) ? m_layers.at( index ) : nullptr;
}

void PreviewMapCanvas::setLayerVisible( QgsMapLayer *layer, bool visible )
{
  if ( !layer || !m_visible.contains( layer ) )
    return;
  m_visible[layer] = visible;
  syncCanvasLayers();
}

bool PreviewMapCanvas::isLayerVisible( const QgsMapLayer *layer ) const
{
  return m_visible.value( layer, true );
}

void PreviewMapCanvas::selectBasemap( QgsMapLayer *selected )
{
  if (m_projectBound || (selected && !m_layers.contains(selected))) return;
  // 临时显隐属于此画布，按图层 ID 保存；换源时只保留仍在本画布的层。
  const auto previous = property("paleoPreviewBasemapVisibility").toMap();
  QVariantMap saved;
  if (!selected) {
    for (auto *layer : std::as_const(m_layers))
      if (previous.contains(layer->id())) m_visible[layer] = previous.value(layer->id()).toBool();
  } else {
    for (auto *layer : std::as_const(m_layers)) {
      if (layer == selected || !layer->customProperty(QStringLiteral("paleoBasemap")).toBool()) continue;
      saved.insert(layer->id(), previous.value(layer->id(), m_visible.value(layer, true)));
      m_visible[layer] = false;
    }
    m_visible[selected] = true;
  }
  setProperty("paleoPreviewBasemapVisibility", saved);
  syncCanvasLayers();
  if (m_canvas) m_canvas->refresh();
}

void PreviewMapCanvas::setLayerOpacity( QgsMapLayer *layer, double opacity )
{
  if ( !layer || !m_layers.contains( layer ) )
    return;
  const double clamped = qBound( 0.0, opacity, 1.0 );
  m_opacity[layer] = clamped;
  layer->setOpacity( clamped ); // QGIS 4 原生层透明度（D4.2）
}

double PreviewMapCanvas::layerOpacity( const QgsMapLayer *layer ) const
{
  return m_opacity.value( layer, 1.0 );
}

void PreviewMapCanvas::setLayerBlendMode( QgsMapLayer *layer, QPainter::CompositionMode mode )
{
  if ( !layer || !m_layers.contains( layer ) )
    return;
  m_blend[layer] = mode;
  layer->setBlendMode( mode ); // D4.8
}

QPainter::CompositionMode PreviewMapCanvas::layerBlendMode( const QgsMapLayer *layer ) const
{
  return m_blend.value( layer, QPainter::CompositionMode_SourceOver );
}

void PreviewMapCanvas::syncCanvasLayers()
{
  if ( m_projectBound )
    return; // 桥接模式：项目图层树管 setLayers（测区全景）
  QList<QgsMapLayer *> shown;
  shown.reserve( m_layers.size() );
  for ( QgsMapLayer *l : m_layers )
    if ( m_visible.value( l, true ) )
      shown.append( l );
  if ( m_canvas )
  {
    m_canvas->stopRendering(); // D6.3：换层时中止在飞渲染
    m_canvas->setLayers( shown );
  }
  emit layersChanged();
}

void PreviewMapCanvas::setOverrideCrs( const QgsCoordinateReferenceSystem &crs )
{
  m_overrideCrs = crs;
  if ( m_canvas && crs.isValid() )
    m_canvas->setDestinationCrs( crs );
  emit crsChanged();
}

QgsCoordinateReferenceSystem PreviewMapCanvas::crs() const
{
  if ( m_overrideCrs.isValid() )
    return m_overrideCrs;
  return m_canvas ? m_canvas->mapSettings().destinationCrs()
                  : QgsCoordinateReferenceSystem();
}

QgsRectangle PreviewMapCanvas::fullExtent() const
{
  QgsRectangle ext;
  for ( QgsMapLayer *l : m_layers )
  {
    if ( !m_visible.value( l, true ) || !l )
      continue;
    const QgsRectangle le = l->extent();
    if ( le.isNull() )
      continue;
    // 退化范围（单点/共线层）不视为空——井位单点层是真实场景。
    if (l->customProperty("paleoBasemap").toBool()) continue;
    auto bounds = le;
    if (bounds.isEmpty()) bounds.grow(5);
    const auto mapped = paleo::mapreference::mapExtent(m_canvas, bounds, l->crs());
    if (mapped.isNull()) continue;
    if ( ext.isNull() )
      ext = mapped;
    else
      ext.combineExtentWith( mapped );
  }
  // 完全退化的联合范围（只有点层）扩 10 m 防零视口。
  if ( !ext.isNull() && ( ext.width() <= 0.0 || ext.height() <= 0.0 ) )
  {
    ext.setXMinimum( ext.xMinimum() - 5.0 );
    ext.setXMaximum( ext.xMaximum() + 5.0 );
    ext.setYMinimum( ext.yMinimum() - 5.0 );
    ext.setYMaximum( ext.yMaximum() + 5.0 );
  }
  return ext;
}

QgsRectangle PreviewMapCanvas::currentExtent() const
{
  return m_canvas ? m_canvas->extent() : QgsRectangle();
}

void PreviewMapCanvas::setExtentInternal( const QgsRectangle &rect )
{
  if ( !m_canvas || rect.isEmpty() )
    return;
  const QgsRectangle cur = m_canvas->extent();
  if ( !sameExtent( cur, rect ) )
    pushHistory( cur );
  m_suppressHistory = true; // extentsChanged 里的 pushHistory 会被抑制
  m_canvas->setExtent( rect );
  m_canvas->refresh();
  m_suppressHistory = false;
  m_lastExtent = rect; // 抑制期内基线不更新，这里补上（见 #78）
}

void PreviewMapCanvas::zoomToFullExtent()
{
  QgsRectangle ext = fullExtent();
  if ( ext.isNull() || ext.isEmpty() )
  {
    if ( m_canvas )
      m_canvas->zoomToFullExtent();
    return;
  }
  // Two-line well/facies labels extend beyond the point envelope. Leave
  // enough room above and below edge wells when fitting a labeled point map.
  const bool labeledPoints = std::any_of(m_layers.cbegin(), m_layers.cend(), [this](QgsMapLayer *layer) {
    const auto *vector = qobject_cast<QgsVectorLayer *>(layer);
    return vector && m_visible.value(layer, true) && vector->labelsEnabled() &&
           vector->geometryType() == Qgis::GeometryType::Point;
  });
  ext.scale( labeledPoints ? 1.20 : 1.08 );
  setExtentInternal( ext );
}

void PreviewMapCanvas::zoomToLayer( const QgsMapLayer *layer )
{
  if ( !layer )
    return;
  QgsRectangle ext = layer->extent();
  if ( ext.isNull() )
    return;
  if ( ext.width() <= 0.0 || ext.height() <= 0.0 )
  {
    // 单点/共线层：scale 无效，手动扩边距。
    ext.setXMinimum( ext.xMinimum() - 50.0 );
    ext.setXMaximum( ext.xMaximum() + 50.0 );
    ext.setYMinimum( ext.yMinimum() - 50.0 );
    ext.setYMaximum( ext.yMaximum() + 50.0 );
  }
  else
    ext.scale( 1.08 );
  const QgsRectangle mapped = paleo::mapreference::mapExtent(m_canvas, ext, layer->crs());
  // 无可用 CRS 转换（如未配准工程里的 WGS84 图层）：不用图层原始数字冒充
  // 画布坐标（与 QgisCanvasController::zoomToLayer 同口径，G-02/QG-05-F05）。
  if ( mapped.isEmpty() )
    return;
  setExtentInternal( mapped );
}

void PreviewMapCanvas::zoomToRect( const QgsRectangle &rect )
{
  if ( rect.isEmpty() )
    return;
  QgsRectangle grown = rect;
  grown.scale( 1.05 );
  setExtentInternal( grown );
}

void PreviewMapCanvas::setViewExtent( const QgsRectangle &rect )
{
  if ( rect.isEmpty() )
    return;
  setExtentInternal( rect );
}

void PreviewMapCanvas::pushHistory( const QgsRectangle &extent )
{
  if ( extent.isNull() || extent.isEmpty() )
    return;
  if ( !m_backStack.isEmpty() && sameExtent( m_backStack.top(), extent ) )
    return; // 去重：相邻同范围不入栈
  m_backStack.push( extent );
  if ( m_backStack.size() > 100 )
    m_backStack.remove( 0 ); // 上限 100 步，防长会话膨胀
  m_forwardStack.clear();    // 新分支截断前进栈
}

bool PreviewMapCanvas::canZoomBack() const
{
  return !m_backStack.isEmpty();
}

void PreviewMapCanvas::zoomBack()
{
  if ( m_backStack.isEmpty() || !m_canvas )
    return;
  const QgsRectangle cur = m_canvas->extent();
  const QgsRectangle prev = m_backStack.pop();
  m_forwardStack.push( cur );
  m_suppressHistory = true;
  m_canvas->setExtent( prev );
  m_canvas->refresh();
  m_suppressHistory = false;
  m_lastExtent = prev;
  emit extentChanged( prev );
}

bool PreviewMapCanvas::canZoomForward() const
{
  return !m_forwardStack.isEmpty();
}

void PreviewMapCanvas::zoomForward()
{
  if ( m_forwardStack.isEmpty() || !m_canvas )
    return;
  const QgsRectangle cur = m_canvas->extent();
  const QgsRectangle next = m_forwardStack.pop();
  m_backStack.push( cur );
  m_suppressHistory = true;
  m_canvas->setExtent( next );
  m_canvas->refresh();
  m_suppressHistory = false;
  m_lastExtent = next;
  emit extentChanged( next );
}

void PreviewMapCanvas::clearHistory()
{
  m_backStack.clear();
  m_forwardStack.clear();
  // 基线对齐当前范围：否则清历史后的首次交互会把「当前范围」当回退目标
  // 再入栈一次，回退即成无操作（#78）。
  m_lastExtent = m_canvas ? m_canvas->extent() : QgsRectangle();
}

void PreviewMapCanvas::cancelRendering()
{
  if ( m_canvas )
    m_canvas->stopRendering();
}

QImage PreviewMapCanvas::renderSnapshot( int maxWidthPx ) const
{
  if ( !m_canvas )
    return QImage();
  QgsMapSettings settings = m_canvas->mapSettings();
  const QSize full = settings.outputSize();
  if ( full.isEmpty() )
    return QImage();
  const int targetW = maxWidthPx > 0 ? qMin( maxWidthPx, full.width() ) : 320;
  const double ratio = static_cast<double>( targetW ) / full.width();
  const int targetH = qMax( 1, qRound( full.height() * ratio ) );
  settings.setOutputSize( QSize( targetW, targetH ) );
  settings.setOutputDpi( settings.outputDpi() * ratio );

  QImage img( targetW, targetH, QImage::Format_ARGB32_Premultiplied );
  img.fill( Qt::white );
  {
    QPainter p( &img );
    QgsMapRendererCustomPainterJob job( settings, &p );
    job.start();
    job.waitForFinished();
  }
  return img;
}

void PreviewMapCanvas::showPreviewOverlay( const QImage &image )
{
  if ( !m_canvas || image.isNull() )
    return;
  if ( !m_overlay )
  {
    m_overlay = new QLabel( m_canvas );
    m_overlay->setAttribute( Qt::WA_TransparentForMouseEvents );
    m_overlay->setObjectName( QStringLiteral( "previewSnapshotOverlay" ) );
    m_overlay->setAlignment( Qt::AlignCenter );
    m_overlay->setScaledContents( true );
  }
  m_overlay->setPixmap( QPixmap::fromImage( image ) );
  m_overlay->setGeometry( m_canvas->rect() );
  m_overlay->raise();
  m_overlay->show();
}

void PreviewMapCanvas::hidePreviewOverlay()
{
  if ( m_overlay )
    m_overlay->hide();
}

bool PreviewMapCanvas::overlayVisible() const
{
  return m_overlay && m_overlay->isVisible();
}

QgsPointXY PreviewMapCanvas::toMapCoordinates( const QPoint &pixel ) const
{
  return m_canvas ? m_canvas->mapSettings().mapToPixel().toMapCoordinates( pixel.x(), pixel.y() )
                  : QgsPointXY();
}

QString PreviewMapCanvas::coordinateClipboardText( const QPointF &point, bool geographic,
                                                     QString *error )
{
  if ( error ) error->clear();
  if ( !m_canvas )
  {
    if ( error ) *error = tr( "预览地图尚未就绪，不能复制坐标。" );
    return QString();
  }
  const auto source = crs().isValid() ? crs() : paleo::coordinates::engineeringGrid();
  const auto target = geographic ? paleo::coordinates::crsFromDefinition( QStringLiteral( "EPSG:4326" ) )
                                 : source;
  auto transformed = paleo::coordinates::point();
  if ( !paleo::coordinates::transformPoint( paleo::coordinates::point( point.x(), point.y() ),
                                            source, target, m_canvas->mapSettings().transformContext(),
                                            &transformed, error ) )
    return QString();
  return paleo::coordinates::mapReadout(transformed, target,
                                        m_canvas->mapSettings().transformContext());
}

PaleoCoordinateToolsDialog *PreviewMapCanvas::createCoordinateToolsDialog( QWidget *parent )
{
  return new PaleoCoordinateToolsDialog( m_canvas, parent );
}

PaleoCoordinateMapTool *PreviewMapCanvas::beginCoordinatePick()
{
  if ( !m_canvas ) return nullptr;
  if ( auto *previous = PaleoCoordinateMapTool::fromMapTool( m_canvas->mapTool() ) )
  {
    // 当前 mapTool 仍是拾取工具 ⇒ 上一轮未完成：由旧工具自身补发 cancelled
    // 让宿主的 restore 回调（重开被隐藏的对话框）有机会执行，再拆旧工具——
    // 否则坐标对话框被永久孤儿化（#989：信号所有权在工具，外部不伪发）。
    previous->cancelIfActive();
    previous->deleteLater();
  }
  auto *tool = new PaleoCoordinateMapTool( m_canvas );
  m_canvas->setMapTool( tool->nativeTool() );
  return tool;
}

double PreviewMapCanvas::mapUnitsPerPixel() const
{
  return m_canvas ? m_canvas->mapSettings().mapUnitsPerPixel() : 0.0;
}

double PreviewMapCanvas::scale() const
{
  return m_canvas ? m_canvas->scale() : 0.0;
}

qint64 PreviewMapCanvas::estimateElements( const QList<QgsMapLayer *> &layers )
{
  qint64 total = 0;
  for ( QgsMapLayer *l : layers )
  {
    if ( !l )
      continue;
    if ( auto *vl = qobject_cast<QgsVectorLayer *>( l ) )
      total += vl->featureCount();
    else if ( auto *rl = qobject_cast<QgsRasterLayer *>( l ) )
    {
      if ( rl->dataProvider() )
      {
        const int w = rl->width();
        const int h = rl->height();
        if ( w > 0 && h > 0 )
          total += static_cast<qint64>( w ) * h;
      }
    }
  }
  return total;
}

void PreviewMapCanvas::attachProjectLayers( QgsProject *project )
{
  if ( !m_canvas || !project )
    return;
  m_projectBound = true;
  m_canvas->setProject( project );
  m_canvas->mapSettings().setTransformContext(project->transformContext());
  m_canvas->setDestinationCrs( project->crs() );
  // 桥接管 setLayers（延迟到事件循环，与主画布同语义）。
  auto *bridge = new QgsLayerTreeMapCanvasBridge( project->layerTreeRoot(), m_canvas, m_canvas );
  bridge->setAutoSetupOnFirstLayer(false);
  emit layersChanged();
}

void PreviewMapCanvas::keyPressEvent( QKeyEvent *event )
{
  if ( !m_canvas )
  {
    QWidget::keyPressEvent( event );
    return;
  }
  const QgsRectangle ext = m_canvas->extent();
  switch ( event->key() )
  {
    case Qt::Key_Plus:
    case Qt::Key_Equal:
      m_canvas->zoomWithCenter( width() / 2, height() / 2, true );
      event->accept();
      return;
    case Qt::Key_Minus:
      m_canvas->zoomWithCenter( width() / 2, height() / 2, false );
      event->accept();
      return;
    case Qt::Key_0:
      zoomToFullExtent();
      event->accept();
      return;
    case Qt::Key_Left:
    case Qt::Key_Right:
    case Qt::Key_Up:
    case Qt::Key_Down:
    {
      const double dx = ext.width() * 0.2 *
                        ( event->key() == Qt::Key_Left ? -1.0 : event->key() == Qt::Key_Right ? 1.0 : 0.0 );
      const double dy = ext.height() * 0.2 *
                        ( event->key() == Qt::Key_Down ? -1.0 : event->key() == Qt::Key_Up ? 1.0 : 0.0 );
      QgsRectangle moved = ext;
      moved.setXMinimum( ext.xMinimum() + dx );
      moved.setXMaximum( ext.xMaximum() + dx );
      moved.setYMinimum( ext.yMinimum() + dy );
      moved.setYMaximum( ext.yMaximum() + dy );
      setExtentInternal( moved );
      event->accept();
      return;
    }
    default:
      QWidget::keyPressEvent( event );
      return;
  }
}

// 事件过滤：鼠标移动 → mapPositionTracked（节流 ≤30Hz，D6.5）+ 覆盖层跟随
// 画布尺寸。Esc 的「取消工具」语义在工具管理器里（QgsMapTool::keyPressEvent）。
bool PreviewMapCanvas::eventFilter( QObject *watched, QEvent *event )
{
  if ( watched == m_canvas )
  {
    if ( event->type() == QEvent::MouseMove )
    {
      const qint64 now = m_trackTimer.isValid() ? m_trackTimer.elapsed() : 0;
      if ( now - m_lastTrackMs >= 33 ) // ≤30Hz（m_lastTrackMs 起步 0，首帧即过）
      {
        m_lastTrackMs = now;
        auto *me = static_cast<QMouseEvent *>( event );
        emit mapPositionTracked( toMapCoordinates( me->pos() ) );
      }
    }
    else if ( event->type() == QEvent::Resize && m_overlay && m_overlay->isVisible() )
    {
      m_overlay->setGeometry( m_canvas->rect() );
    }
  }
  return QWidget::eventFilter( watched, event );
}

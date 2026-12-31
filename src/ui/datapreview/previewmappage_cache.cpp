// 层：视图
#include "previewmappage.h"
#include "previewtocpanel.h"
#include "../paleoicons.h"
#include "../../qgis/previewrendercache.h"

#include <QAction>
#include <QEvent>
#include <QLabel>
#include <QSignalBlocker>
#include <QSplitter>
#include <QStackedWidget>
#include <QTabWidget>
#include <QVBoxLayout>
#include <QTimer>
#include <QToolBar>

void PreviewMapPage::setupWorkspaceSplitters()
{
  m_verticalSplitter = new QSplitter( Qt::Vertical, this );
  m_verticalSplitter->setObjectName( QStringLiteral( "previewVerticalSplitter" ) );
  m_verticalSplitter->setChildrenCollapsible( false );
  m_mainSplitter = new QSplitter( Qt::Horizontal, m_verticalSplitter );
  m_mainSplitter->setObjectName( QStringLiteral( "previewMainSplitter" ) );
  m_mainSplitter->setChildrenCollapsible( false );
  m_mainSplitter->addWidget( m_mapStack );
  m_sidePanel = new QWidget( m_mainSplitter );
  m_sidePanel->setObjectName( QStringLiteral( "previewSidePanel" ) );
  m_sidePanel->setMinimumWidth( 260 );
  auto *sideLay = new QVBoxLayout( m_sidePanel );
  sideLay->setContentsMargins( 0, 0, 0, 0 );
  sideLay->setSpacing( 0 );
  sideLay->addWidget( m_sideTabs );
  m_mainSplitter->addWidget( m_sidePanel );
  m_mainSplitter->setStretchFactor( 0, 1 );
  m_mainSplitter->setStretchFactor( 1, 0 );
  m_mainSplitter->setSizes( { 720, 280 } );
  m_analysisTabs = new QTabWidget( this );
  m_analysisTabs->setObjectName( QStringLiteral( "previewAnalysisTabs" ) );
  m_analysisPanel = new QWidget( m_verticalSplitter );
  m_analysisPanel->setObjectName( QStringLiteral( "previewAnalysisPanel" ) );
  auto *analysisLay = new QVBoxLayout( m_analysisPanel );
  analysisLay->setContentsMargins( 0, 0, 0, 0 );
  analysisLay->setSpacing( 0 );
  analysisLay->addWidget( m_analysisTabs );
  m_verticalSplitter->addWidget( m_mainSplitter );
  m_verticalSplitter->addWidget( m_analysisPanel );
  m_verticalSplitter->setStretchFactor( 0, 1 );
  m_verticalSplitter->setStretchFactor( 1, 0 );
  m_analysisPanel->hide();
}

void PreviewMapPage::bindSideDockToggle()
{
  if ( !m_toolBar || !m_sidePanel ) return;
  if ( !m_layersAction ) {
    m_layersAction = new QAction(
        PaleoIcons::qgisTheme( QStringLiteral( "mActionShowAllLayers.svg" ) ),
        QObject::tr( "图层" ), this );
    m_layersAction->setObjectName( QStringLiteral( "previewLayersAction" ) );
    m_layersAction->setCheckable( true );
    m_layersAction->setChecked( !m_sidePanel->isHidden() );
    m_layersAction->setToolTip( QObject::tr( "展开或折叠当前预览地图的图层列表面板" ) );
    connect( m_layersAction, &QAction::toggled, this, [this]( bool checked ) {
      if ( m_sidePanel ) {
        m_sidePanel->setVisible( checked );
        if ( checked && m_sideTabs && m_toc )
          m_sideTabs->setCurrentIndex( 0 );
      }
    } );
    m_toolBar->addAction( m_layersAction );
  }
  m_sidePanel->installEventFilter( this );
}

void PreviewMapPage::setupRenderCache()
{
  m_cacheSettleTimer = new QTimer( this );
  m_cacheSettleTimer->setSingleShot( true );
  m_cacheSettleTimer->setInterval( 300 );
  connect( m_cacheSettleTimer, &QTimer::timeout, this, &PreviewMapPage::storeSettledSnapshot );
  connect( m_canvas, &PreviewMapCanvas::renderStarted, this, &PreviewMapPage::onRenderStarted );
  connect( m_canvas, &PreviewMapCanvas::extentChanged, this, &PreviewMapPage::discardStaleSnapshot );
  connect( m_canvas, &PreviewMapCanvas::renderCanceled, this, [this] {
    m_cacheSettleTimer->stop();
    m_renderMatchesIdentity = false;
    m_renderLabel->clear();
    discardStaleSnapshot();
  } );
  connect( m_canvas, &PreviewMapCanvas::renderCompleted, this, [this] {
    m_snapshotKey.clear(); // The canvas has replaced the overlay with its live frame.
    if ( m_renderMatchesIdentity ) {
      m_completedKey = currentRenderCacheKey();
      m_cacheSettleTimer->start();
    }
  } );
}

void PreviewMapPage::setRenderCacheIdentity( const QString &assetId, const QString &versionId )
{
  if ( m_cacheAssetId == assetId && m_cacheVersionId == versionId ) return;
  m_cacheSettleTimer->stop();
  m_renderMatchesIdentity = false;
  m_completedKey.clear();
  m_awaitingFirstSettledFrame = !assetId.isEmpty();
  m_canvas->installEventFilter( this );
  m_cacheAssetId = assetId;
  m_cacheVersionId = versionId;
  discardStaleSnapshot();
}

bool PreviewMapPage::eventFilter( QObject *watched, QEvent *event )
{
  if ( watched == m_sidePanel && m_layersAction &&
       ( event->type() == QEvent::Show || event->type() == QEvent::Hide ) ) {
    QSignalBlocker b( m_layersAction );
    m_layersAction->setChecked( event->type() == QEvent::Show );
  }
  if ( watched == m_canvas && m_awaitingFirstSettledFrame &&
       ( event->type() == QEvent::Resize || event->type() == QEvent::Show ) ) {
    // Let the canvas finish propagating its final size to QGIS map settings.
    QTimer::singleShot( 0, this, [this] {
      if ( m_awaitingFirstSettledFrame && m_canvas->isVisible() ) primeRenderCache();
    } );
  }
  return QWidget::eventFilter( watched, event );
}

void PreviewMapPage::onRenderStarted()
{
  m_renderLabel->setText( QObject::tr( "渲染中…" ) );
  m_cacheSettleTimer->stop();
  m_renderMatchesIdentity = !m_cacheAssetId.isEmpty();
  // Tab insertion can prime against a 100x30 placeholder. QGIS now has the
  // actual viewport and map extent, and the new frame has not yet been painted.
  if ( m_awaitingFirstSettledFrame && m_canvas->isVisible() )
    primeRenderCache();
}

void PreviewMapPage::primeRenderCache()
{
  discardStaleSnapshot();
  if ( !m_snapshotKey.isEmpty() && m_canvas->overlayVisible() ) return;
  const QString key = currentRenderCacheKey();
  if ( key.isEmpty() )
    return;
  const QImage cached = PreviewRenderCache::instance().lookup( key );
  if ( !cached.isNull() )
  {
    m_snapshotKey = key;
    m_canvas->showPreviewOverlay( cached ); // 命中：缓存图立即上屏（D6.2）
  }
}

void PreviewMapPage::discardStaleSnapshot()
{
  if ( !m_snapshotKey.isEmpty() && m_snapshotKey != currentRenderCacheKey() ) {
    m_canvas->hidePreviewOverlay();
    m_snapshotKey.clear();
  }
}

void PreviewMapPage::adoptStatusCaption( QLabel *caption )
{
  if ( !caption || !m_statusBar )
    return;
  auto *lay = qobject_cast<QHBoxLayout *>( m_statusBar->layout() );
  if ( !lay )
    return;
  if ( QWidget *oldParent = caption->parentWidget(); oldParent && oldParent->layout() )
    oldParent->layout()->removeWidget( caption ); // 从原纵向布局摘除，画布上方不留空行
  caption->setParent( m_statusBar );
  lay->insertWidget( 0, caption );
  caption->show();
}

// 层：视图
#include "editingtoolbar.h"

#include <QAction>
#include <QActionGroup>
#include <QComboBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLayout>
#include <QMenu>
#include <QSettings>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QStatusBar>
#include <QToolBar>
#include <QToolButton>
#include <QUndoStack>
#include <QVariant>

#include <qgsadvanceddigitizingdockwidget.h>
#include <qgsmapcanvas.h>
#include <qgsmaptool.h>
#include <qgsproject.h>
#include <qgsrubberband.h>
#include <qgssnappingutils.h>
#include <qgsvectorlayer.h>

#include "../../qgis/editgesturejournal.h"
#include "../../qgis/faciespartitioneditor.h"
#include "../../qgis/faciespartitiontoolfactory.h"
#include "../../qgis/mapfeaturepicker.h"
#include "../../qgis/nativeeditinghost.h"
#include "../../qgis/nativeedittools.h"
#include "../../qgis/qgiseditingservice.h"
#include "../../qgis/qgistopologyguard.h"
#include "../notifications/paleonotify.h"
#include "../paleoicons.h"
#include "../paleotheme_tokens.h"
#include "editingtools.h"

namespace
{
int comboIndexForLayer( QComboBox *combo, const QgsVectorLayer *layer )
{
  if ( !layer )
    return -1;
  for ( int i = 0; i < combo->count(); ++i )
  {
    if ( qvariant_cast<QgsVectorLayer *>( combo->itemData( i ) ) == layer )
      return i;
  }
  return -1;
}

void selectComboLayer( QComboBox *combo, QgsVectorLayer *layer )
{
  const QSignalBlocker block( combo );
  combo->setCurrentIndex( comboIndexForLayer( combo, layer ) );
}
} // namespace

// ---------------------------------------------------------------------------

PaleoEditingToolbar::PaleoEditingToolbar( QgsMapCanvas *canvas, QWidget *parent )
  : QWidget( parent )
  , mCanvas( canvas )
{
  Q_ASSERT( mCanvas );
  connect( mCanvas, &QObject::destroyed, this, [this] {
    mEditHighlight.release();
    mActiveEditTool = nullptr;
  } );
  mLayerFilter = []( const QgsVectorLayer * ) { return true; };

  initNativeHost();
  buildUi();

  mUndoStack = std::make_unique<PaleoUndoStack>( this );
  mUndoStack->setDirtySwitchPolicy( []( QgsVectorLayer *cur, QgsVectorLayer *next ) {
    return !QgisEditingService::isExclusiveLayer( cur ) &&
           !QgisEditingService::isExclusiveLayer( next );
  } );
  connect( mUndoStack.get(), &PaleoUndoStack::switchRefused, this,
           [this]( const QString &, const QString &reason ) { emit editRefused( reason ); } );
  connect( this, &PaleoEditingToolbar::featureEdited, this, &PaleoEditingToolbar::refreshUndoActions );
  connect( mActionUndo, &QAction::triggered, this, [this] { routeUndo( true ); } );
  connect( mActionRedo, &QAction::triggered, this, [this] { routeUndo( false ); } );

  connect( mUndoStack.get(), &PaleoUndoStack::canUndoChanged, this, &PaleoEditingToolbar::updateActionStates );
  connect( mUndoStack.get(), &PaleoUndoStack::canRedoChanged, this, &PaleoEditingToolbar::updateActionStates );
  connect( mUndoStack.get(), &PaleoUndoStack::indexChanged, this, &PaleoEditingToolbar::updateActionStates );
  updateActionStates();
  watchProject( nullptr );
}

PaleoEditingToolbar::~PaleoEditingToolbar()
{
  // Critical teardown order: deactivate & delete any native map tool (active
  // or deleteLater-retired) BEFORE destroying mNativeHost / mCadDock, because
  // QgsMapToolCapture/QgsVertexTool read them during teardown.
  if ( mActiveEditTool )
  {
    QgsMapTool *tool = mActiveEditTool.data();
    mActiveEditTool = nullptr;
    if ( mCanvas )
      mCanvas->unsetMapTool( tool );
    delete tool;
  }
  const auto retired = std::exchange( mRetiredTools, {} );
  for ( const auto &ptr : retired )
  {
    if ( !ptr )
      continue;
    if ( mCanvas && mCanvas->mapTool() == ptr.data() )
      mCanvas->unsetMapTool( ptr.data() );
    delete ptr.data();
  }
  mJournal.reset();
  mNativeHost.reset();
}

void PaleoEditingToolbar::setLayers( const QList<QgsVectorLayer *> &layers )
{
  for ( const auto &layer : std::as_const( mLayers ) )
    if ( layer )
    {
      disconnect( layer, nullptr, this, nullptr ); mWatchedSessionLayers.remove( layer.data() );
      disconnect( layer->undoStack(), &QUndoStack::indexChanged, this, &PaleoEditingToolbar::refreshUndoActions );
      disconnect( layer->undoStack(), &QUndoStack::indexChanged, this, &PaleoEditingToolbar::updateStateLabel );
    }
  for ( const auto &connection : mHighlightConnections )
    disconnect( connection );
  mHighlightConnections.clear();
  mLayers.clear();
  for ( QgsVectorLayer *layer : layers )
  {
    if ( !layer )
      continue;
    mLayers.append( layer );
    connect( layer, &QObject::destroyed, this, [this, layer, id = layer->id()] {
      mManagedSessions.remove( layer ); mWatchedSessionLayers.remove( layer );
      if ( mActiveEditTool && mActiveToolTargetLayerId == id ) installTool( nullptr );
      if ( mEditLayer.isNull() ) { mHighlightConnections.clear(); mEditHighlight.reset(); }
      { const QSignalBlocker block( mLayerCombo ); mLayerCombo->clear(); }
      refreshCombo(); updateActionStates();
    } );
    connect( layer, &QgsVectorLayer::editCommandEnded, this, &PaleoEditingToolbar::refreshUndoActions );
    connect( layer, &QgsVectorLayer::readOnlyChanged, this, &PaleoEditingToolbar::updateActionStates );
    connect( layer, &QgsVectorLayer::supportsEditingChanged, this, &PaleoEditingToolbar::updateActionStates );
    connect( layer, &QgsVectorLayer::editingStarted, this, &PaleoEditingToolbar::updateActionStates );
    connect( layer, &QgsVectorLayer::editingStopped, this, &PaleoEditingToolbar::updateActionStates );
    connect( layer->undoStack(), &QUndoStack::indexChanged, this, &PaleoEditingToolbar::refreshUndoActions );
    connect( layer->undoStack(), &QUndoStack::indexChanged, this, &PaleoEditingToolbar::updateStateLabel, Qt::UniqueConnection );
    connect( layer, &QgsVectorLayer::beforeCommitChanges, this, [this, layer]( bool stopEditing ) {
      if ( stopEditing && layer == mEditLayer )
        m_saveSummary = QgisEditingService::pendingEditSummary( layer );
    } );
    connect( layer, &QgsVectorLayer::selectionChanged, this, [this] { updateActionStates(); } );
  }
  for ( QgsVectorLayer *vl : std::as_const( mManagedSessions ) ) if ( vl ) trackManagedSession( vl );
  if ( isEditing() )
  {
    mHighlightConnections.append( connect( mEditLayer, &QgsVectorLayer::selectionChanged, this, [this] { updateEditHighlight(); } ) );
    mHighlightConnections.append( connect( mEditLayer, &QgsVectorLayer::geometryChanged, this, [this] { updateEditHighlight(); } ) );
    updateEditHighlight();
  }
  refreshCombo();
  updateActionStates();
}

void PaleoEditingToolbar::setProject( QgsProject *project )
{
  QgsProject *previous = mProject ? mProject.data() : QgsProject::instance();
  if ( !activeManagedLayers().isEmpty() && project != previous )
    finalizeAllSessions( tr( "切换工程：编辑%1" ) );

  mProject = project;
  watchProject( project );
  if ( mNativeHost && project != previous )
    mNativeHost->projectChanged();
  const QSignalBlocker block( mActionTopological );
  const QSignalBlocker blockCross( mActionCrossLayerTopo );
  mActionTopological->setChecked( project ? project->topologicalEditing() : false );
  mActionCrossLayerTopo->setChecked(
      project && project->readNumEntry( QStringLiteral( "paleo" ),
                                        QStringLiteral( "crossLayerTopologicalEditing" ), 0 ) != 0 );
}

void PaleoEditingToolbar::refreshFromProject()
{
  QgsProject *project = mProject ? mProject.data() : QgsProject::instance();
  setLayers( project ? project->layers<QgsVectorLayer *>() : QList<QgsVectorLayer *>() );
  const QSignalBlocker block( mActionTopological );
  const QSignalBlocker blockCross( mActionCrossLayerTopo );
  mActionTopological->setChecked( project && project->topologicalEditing() );
  mActionCrossLayerTopo->setChecked(
      project && project->readNumEntry( QStringLiteral( "paleo" ),
                                        QStringLiteral( "crossLayerTopologicalEditing" ), 0 ) != 0 );
}

void PaleoEditingToolbar::setCustomAddPointHandler( std::function<bool( const QString &paleoLayerId )> handler )
{
  mCustomAddPointHandler = std::move( handler );
}

bool PaleoEditingToolbar::selectLayerByPaleoKey( const QString &paleoLayerId )
{
  if ( paleoLayerId.isEmpty() ) return false;
  QgsProject *proj = mProject ? mProject.data() : QgsProject::instance();
  if ( !proj ) return false;
  for ( QgsMapLayer *l : proj->mapLayers() )
  {
    auto *vl = qobject_cast<QgsVectorLayer *>( l );
    if ( vl && vl->customProperty( QStringLiteral( "paleoLayerId" ) ).toString() == paleoLayerId )
    {
      refreshFromProject();
      setCurrentLayer( vl );
      return true;
    }
  }
  return false;
}

bool PaleoEditingToolbar::startEditingLayerById( const QString &layerId )
{
  if ( layerId.isEmpty() ) return false;
  QgsProject *proj = mProject ? mProject.data() : QgsProject::instance();
  auto *vl = proj ? qobject_cast<QgsVectorLayer *>( proj->mapLayer( layerId ) ) : nullptr;
  if ( !vl ) return false;
  refreshFromProject();
  setCurrentLayer( vl );
  if ( isManagedSession( vl ) )
  {
    trackManagedSession( vl );
    mEditLayer = vl;
    updateActionStates();
    return true;
  }
  return startEditing();
}

void PaleoEditingToolbar::setLayerFilter( LayerFilter filter )
{
  mLayerFilter = filter ? filter : []( const QgsVectorLayer * ) { return true; };
  refreshCombo();
  updateActionStates();
}

void PaleoEditingToolbar::setEditingService( QgisEditingService *service )
{
  if ( mEditingService == service )
    return;
  if ( mEditingService )
    disconnect( mEditingService, nullptr, this, nullptr );

  mEditingService = service;
  if ( mNativeHost )
    mNativeHost->setEditingService( service );
  if ( !mEditingService )
    return;

  mEditingService->setUndoDepth( mUndoDepth->value() );
  connect( mEditingService, &QgisEditingService::availabilityChanged, this, &PaleoEditingToolbar::updateActionStates );
  connect( mEditingService, &QgisEditingService::editFailed, this, &PaleoEditingToolbar::editRefused );
  auto syncExternalEditEnd = [this]( const QString &layerId, bool saved ) {
    for ( QgsVectorLayer *vl : activeManagedLayers() )
    {
      if ( vl && ( vl->id() == layerId ||
                   vl->customProperty( QStringLiteral( "paleoLayerId" ) ).toString() == layerId ) )
      {
        finishSession( vl->id(), saved );
        return;
      }
    }
    if ( mEditLayer && ( mEditLayer->id() == layerId ||
                         mEditLayer->customProperty( QStringLiteral( "paleoLayerId" ) ).toString() == layerId ) )
      finishSession( mEditLayer->id(), saved );
  };

  connect( mEditingService, &QgisEditingService::editCommitted, this,
           [syncExternalEditEnd]( const QString &layerId ) { syncExternalEditEnd( layerId, true ); } );
  connect( mEditingService, &QgisEditingService::editRolledBack, this,
           [syncExternalEditEnd]( const QString &layerId ) { syncExternalEditEnd( layerId, false ); } );
}

QgsVectorLayer *PaleoEditingToolbar::currentLayer() const
{
  QgsVectorLayer *selected = qvariant_cast<QgsVectorLayer *>( mLayerCombo->currentData() );
  for ( const auto &layer : mLayers )
    if ( layer && layer.data() == selected )
      return selected;
  return nullptr;
}
QObject *PaleoEditingToolbar::currentLayerObj() const { return currentLayer(); }
QString PaleoEditingToolbar::currentLayerPaleoId() const
{
  auto *l = currentLayer();
  return l ? l->customProperty( QStringLiteral( "paleoLayerId" ) ).toString() : QString();
}
QString PaleoEditingToolbar::currentLayerName() const
{
  auto *l = currentLayer();
  return l ? l->name() : QString();
}
int PaleoEditingToolbar::currentLayerGeometryKind() const
{
  auto *l = currentLayer();
  if ( !l )
    return -1;
  const auto t = l->geometryType();
  return t == Qgis::GeometryType::Point ? 0
       : t == Qgis::GeometryType::Line ? 1
       : t == Qgis::GeometryType::Polygon ? 2 : -1;
}

void PaleoEditingToolbar::applyFallbackSnapTolerance( int px )
{
  auto *p = mProject ? mProject.data() : QgsProject::instance();
  auto c = mCanvas->snappingUtils()->config();
  if ( p && c.project() != p )
    c.setProject( p );
  c.setEnabled( true );
  c.setMode( Qgis::SnappingMode::AllLayers );
  c.setUnits( Qgis::MapToolUnit::Pixels );
  c.setTypeFlag( Qgis::SnappingType::Vertex | Qgis::SnappingType::Segment );
  c.setTolerance( px );
  mCanvas->snappingUtils()->setConfig( c );
  if ( p )
    p->setSnappingConfig( c );
  QSettings().setValue( QStringLiteral( "editing/snapTolerancePx" ), px );
}

void PaleoEditingToolbar::setCurrentLayer( QgsVectorLayer *layer )
{
  if ( layer && comboIndexForLayer( mLayerCombo, layer ) < 0 )
    return;

  if ( mJournal )
    mJournal->flush();

  // Exclusive sessions (constraint / facies partition) still lock switching.
  if ( mEditLayer && mEditLayer != layer && mEditLayer->isEditable() &&
       QgisEditingService::isExclusiveLayer( mEditLayer ) )
  {
    emit editRefused( tr( "先保存或取消图层 %1 的编辑，再切换图层" ).arg( mEditLayer->name() ) );
    selectComboLayer( mLayerCombo, mEditLayer );
    updateActionStates();
    return;
  }

  // Ordinary / source-sink multi-layer switching: keep background sessions open.
  if ( mEditLayer && mEditLayer != layer )
  {
    installTool( nullptr );
    uncheckTools();
    for ( const auto &conn : mHighlightConnections )
      disconnect( conn );
    mHighlightConnections.clear();
    mEditHighlight.reset();
  }

  if ( mUndoStack->layer() != layer && !mUndoStack->setLayer( layer ) )
  {
    selectComboLayer( mLayerCombo, mUndoStack->layer() );
    updateActionStates();
    return;
  }

  selectComboLayer( mLayerCombo, layer );
  if ( mCanvas )
    mCanvas->setCurrentLayer( layer );

  if ( isManagedSession( layer ) )
  {
    trackManagedSession( layer );
    mEditLayer = layer;
    mHighlightConnections.append( connect( layer, &QgsVectorLayer::selectionChanged, this, [this] { updateEditHighlight(); } ) );
    mHighlightConnections.append( connect( layer, &QgsVectorLayer::geometryChanged, this, [this] { updateEditHighlight(); } ) );
    updateEditHighlight();
  }
  else
  {
    mEditLayer = nullptr;
  }
  refreshCombo( layer != nullptr );
  updateActionStates();
}

bool PaleoEditingToolbar::isEditing() const
{
  return mEditLayer && mEditLayer->isEditable();
}

// ---------------------------------------------------------------------------

void PaleoEditingToolbar::buildUi()
{
  mToolBar = new QToolBar( this );
  mToolBar->setToolButtonStyle( Qt::ToolButtonTextUnderIcon );
  mToolBar->setIconSize( PaleoIcons::toolbarSize() );
  if ( QLayout *toolLayout = mToolBar->layout() )
    toolLayout->setSpacing( PaleoTheme::tokens().spacingXs );

  mLayerCombo = new QComboBox( this );
  mLayerCombo->setPlaceholderText( tr( "选择可编辑图层" ) );
  mStateLabel = new QLabel( this );
  mStateLabel->setObjectName( QStringLiteral( "canvasEditStatus" ) );
  mStateLabel->setTextFormat( Qt::PlainText );

  auto newToolAction = [this]( const QString &text, const QString &hint,
                               const QString &iconName ) -> QAction * {
    QAction *a = new QAction( PaleoIcons::qgisTheme( iconName ), text, this );
    a->setProperty( "hint", hint );
    a->setToolTip( hint );
    a->setCheckable( true );
    mToolBar->addAction( a );
    return a;
  };
  auto newPlainAction = [this]( const QString &text, const QString &hint,
                                const QString &iconName ) -> QAction * {
    QAction *a = new QAction( PaleoIcons::qgisTheme( iconName ), text, this );
    a->setProperty( "hint", hint );
    a->setToolTip( hint );
    mToolBar->addAction( a );
    return a;
  };

  mActionEditMode = newToolAction( tr( "编辑模式" ), tr( "进入编辑；退出时保存或放弃本段编辑" ),
                                   QStringLiteral( "mActionToggleEditing.svg" ) );
  mActionEditMode->setObjectName( QStringLiteral( "actionEditMode" ) );
  connect( mActionEditMode, &QAction::triggered, this, [this]( bool on ) {
    if ( on )
      startEditing();
    else if ( isEditing() )
    {
      if ( !mEditLayer->isModified() )
        cancelEditing();
      else
      {
        const auto choice = PaleoNotify::askSaveDiscard(
            this, PaleoNotify::AskIcon::Question, tr( "退出编辑" ),
            QgisEditingService::pendingEditSummary( mEditLayer ) + QLatin1Char( '\n' ) +
                tr( "本段编辑尚未确认保存。保存编辑，或放弃本段修改？" ),
            tr( "保存" ), tr( "放弃" ), tr( "取消" ) );
        if ( choice == PaleoNotify::SaveChoice::Save )
          saveEditing();
        else if ( choice == PaleoNotify::SaveChoice::Discard )
          cancelEditing();
      }
    }
    updateActionStates();
  } );
  mActionSelect = newToolAction( tr( "选择" ), tr( "单击或框选要素（Shift 追加 / Ctrl 去除）" ),
                                 QStringLiteral( "mActionSelectRectangle.svg" ) );

  buildAddFeatureControl();
  mActionVertexEdit = newToolAction( tr( "节点" ), tr( "编辑当前图层的节点" ),
                                     QStringLiteral( "mActionVertexToolActiveLayer.svg" ) );
  mActionMove = newToolAction( tr( "移动" ), tr( "拖动移动所选要素" ),
                               QStringLiteral( "mActionMoveFeature.svg" ) );
  mActionDeleteFeatures = newToolAction( tr( "删除" ), tr( "单击删除光标下的要素（命中式，不删整个选区）" ),
                                         QStringLiteral( "mActionDeleteSelected.svg" ) );
  mActionReshape = newToolAction( tr( "整形" ), tr( "沿画线重构所选要素的几何" ),
                                  QStringLiteral( "mActionReshape.svg" ) );
  buildPartitionControls();
  buildAdvancedGeometryActions();
  buildNativeEditingMenus();
  buildDeleteSelectionAction();

  mActionTopological = newToolAction( tr( "拓扑" ), tr( "拓扑编辑：共边节点随选区节点一起动/增/删" ),
                                      QStringLiteral( "mIconTopologicalEditing.svg" ) );
  connect( mActionTopological, &QAction::toggled, this, [this]( bool on ) {
    if ( !on && FaciesPartitionEditor::isPartition( currentLayer() ) )
    {
      const QSignalBlocker block( mActionTopological );
      mActionTopological->setChecked( true );
      return;
    }
    QgsProject *project = mProject ? mProject.data() : QgsProject::instance();
    if ( mTopologyGuard )
      mTopologyGuard->setTopologicalEditing( on );
    else if ( project && project->topologicalEditing() != on )
      project->setTopologicalEditing( on );
    if ( project && project != QgsProject::instance() && QgsProject::instance()->topologicalEditing() != on )
      QgsProject::instance()->setTopologicalEditing( on );
    updateActionStates();
  } );

  mActionCrossLayerTopo = newToolAction( tr( "跨层" ), tr( "跨层拓扑：同坐标系普通图层的共点节点一起编辑和撤销" ),
                                         QStringLiteral( "mIconTopologicalEditing.svg" ) );
  mActionCrossLayerTopo->setObjectName( QStringLiteral( "actionCrossLayerTopo" ) );
  connect( mActionCrossLayerTopo, &QAction::toggled, this, [this]( bool on ) {
    QgsProject *project = mProject ? mProject.data() : QgsProject::instance();
    if ( project )
      project->writeEntry( QStringLiteral( "paleo" ), QStringLiteral( "crossLayerTopologicalEditing" ), on );
  } );

  mToolBar->addSeparator();
  mActionSave = newPlainAction( tr( "保存编辑" ), tr( "提交当前图层的编辑" ),
                                QStringLiteral( "mActionSaveEdits.svg" ) );
  mActionCancel = newPlainAction( tr( "放弃编辑" ), tr( "放弃当前图层的编辑" ),
                                  QStringLiteral( "mActionCancelEdits.svg" ) );

  mToolBar->addSeparator();
  mActionUndo = newPlainAction( tr( "撤销" ), tr( "撤销上一步编辑" ),
                                QStringLiteral( "mActionUndo.svg" ) );
  mActionRedo = newPlainAction( tr( "重做" ), tr( "重做被撤销的编辑" ),
                                QStringLiteral( "mActionRedo.svg" ) );

  wireToolActions();
  wireNativeActions();
  installCanvasUndoShortcuts( mCanvas );
  connect( mActionSave, &QAction::triggered, this, &PaleoEditingToolbar::saveEditing );
  connect( mActionCancel, &QAction::triggered, this, [this] {
    QgsVectorLayer *layer = mEditLayer;
    if ( layer && layer->isEditable() && layer->undoStack() && layer->undoStack()->canUndo() )
    {
      if ( !PaleoNotify::ask(
               this, tr( "放弃编辑" ),
               tr( "将放弃图层 %1 的全部未保存编辑（%2 条命令），是否继续？" )
                   .arg( layer->name() )
                   .arg( layer->undoStack()->index() ),
               PaleoNotify::AskButtons::OkCancel, PaleoNotify::AskDefault::Reject ) )
        return;
    }
    cancelEditing();
  } );

  connect( mLayerCombo, &QComboBox::activated, this, [this]( int index ) {
    setCurrentLayer( qvariant_cast<QgsVectorLayer *>( mLayerCombo->itemData( index ) ) );
  } );

  auto *layout = new QHBoxLayout( this );
  const int sm = PaleoTheme::tokens().spacingSm;
  layout->setContentsMargins( sm, sm, sm, sm );
  layout->setSpacing( sm );
  layout->addWidget( mLayerCombo );
  layout->addWidget( mToolBar );
  layout->addStretch( 1 );
  layout->addWidget( mStateLabel );

  mSnapTolerance = new QSpinBox( this );
  mSnapTolerance->setObjectName( QStringLiteral( "editingSnapToleranceSpin" ) );
  mSnapTolerance->setRange( 1, 100 );
  mSnapTolerance->setFont( PaleoTheme::monoFont() );
  mSnapTolerance->setSuffix( tr( " px" ) );
  mSnapTolerance->setAccessibleName( tr( "捕捉容差" ) );
  mSnapTolerance->setToolTip( tr( "井点、层位边界与既有约束顶点/线段的屏幕捕捉容差" ) );
  mSnapTolerance->setValue( QSettings().value( QStringLiteral( "editing/snapTolerancePx" ), 10 ).toInt() );
  mToolBar->addWidget( mSnapTolerance );
  connect( mSnapTolerance, &QSpinBox::valueChanged, this, &PaleoEditingToolbar::onSnapToleranceSpinChanged );

  mUndoDepth = new QSpinBox( this );
  mUndoDepth->setObjectName( QStringLiteral( "editingUndoDepthSpin" ) );
  mUndoDepth->setRange( 1, 10000 );
  mUndoDepth->setFont( PaleoTheme::monoFont() );
  mUndoDepth->setAccessibleName( tr( "撤销栈深度" ) );
  mUndoDepth->setValue( QSettings().value( QStringLiteral( "editing/undoDepth" ), 100 ).toInt() );
  mUndoDepth->setToolTip( tr( "下一段编辑会话的最大撤销命令数；放弃编辑仍恢复整段起始快照" ) );
  mToolBar->addWidget( mUndoDepth );
  connect( mUndoDepth, &QSpinBox::valueChanged, this, [this]( int depth ) {
    QSettings().setValue( QStringLiteral( "editing/undoDepth" ), depth );
    if ( mEditingService )
      mEditingService->setUndoDepth( depth );
  } );
}

void PaleoEditingToolbar::installTool( QgsMapTool *tool, QgsVectorLayer *targetLayer )
{
  mRetiredTools.removeIf( []( const QPointer<QgsMapTool> &p ) { return p.isNull(); } );
  if ( mActiveEditTool )
  {
    auto *old = mActiveEditTool.data();
    mActiveEditTool = nullptr;
    if ( mCanvas )
      mCanvas->unsetMapTool( old );
    mRetiredTools.append( QPointer<QgsMapTool>( old ) );
    old->deleteLater();
  }
  if ( tool )
  {
    connect( tool, &QgsMapTool::messageEmitted, this, [this]( const QString &message, Qgis::MessageLevel level ) {
      if ( level == Qgis::MessageLevel::Warning || level == Qgis::MessageLevel::Critical )
        emit editRefused( message );
    } );
    mActiveEditTool = tool;
    mCanvas->setMapTool( tool );
  }
  mActiveToolTargetLayerId = ( tool && targetLayer ) ? targetLayer->id() : QString();
}

void PaleoEditingToolbar::refreshCombo( bool allowFallback )
{
  pruneManagedSessions();
  QgsMapLayer *canvasLayer = mCanvas ? mCanvas->currentLayer() : nullptr;
  QgsVectorLayer *preferred = mEditLayer ? mEditLayer.data() : qobject_cast<QgsVectorLayer *>( canvasLayer );
  if ( !preferred && !canvasLayer && allowFallback )
    preferred = currentLayer();
  QgsVectorLayer *watched = mUndoStack ? mUndoStack->layer() : nullptr;

  {
    const QSignalBlocker block( mLayerCombo );
    mLayerCombo->clear();
    for ( const auto &candidate : std::as_const( mLayers ) )
    {
      QgsVectorLayer *lyr = candidate.data();
      if ( !lyr )
        continue;
      if ( mLayerFilter && !mLayerFilter( lyr ) )
        continue;
      const QString text = isManagedSession( lyr )
                               ? tr( "● %1" ).arg( lyr->name() )
                               : lyr->name();
      mLayerCombo->addItem( text, QVariant::fromValue( lyr ) );
    }
    int idx = comboIndexForLayer( mLayerCombo, preferred );
    if ( idx < 0 && allowFallback && !canvasLayer && mLayerCombo->count() > 0 )
      idx = 0;
    mLayerCombo->setCurrentIndex( idx );
  }

  QgsVectorLayer *sel = currentLayer();
  if ( !sel && watched && mUndoStack->canUndo() )
    sel = watched;
  if ( isManagedSession( sel ) && mEditLayer != sel )
    mEditLayer = sel;
  if ( sel != watched )
  {
    if ( !mUndoStack->setLayer( sel ) )
    {
      sel = mUndoStack->layer();
      selectComboLayer( mLayerCombo, sel );
    }
    if ( mCanvas && sel )
      mCanvas->setCurrentLayer( sel );
  }
}

void PaleoEditingToolbar::updateActionStates()
{
  pruneManagedSessions();
  QgsVectorLayer *target = editableTarget();
  const bool hasTarget = target && target->isValid() && target->isSpatial();
  const bool foreignEdit = hasTarget && target->isEditable() && !isManagedSession( target );
  const QString noTarget = tr( "先在图层树或图层下拉框选择矢量图层" );
  const QString noEdit = !hasTarget ? noTarget
      : target->readOnly() ? tr( "当前图层为只读，可选择要素，不能修改" )
      : !target->supportsEditing() ? tr( "当前图层的数据源不支持编辑" )
      : foreignEdit ? tr( "图层 %1 已在编辑中" ).arg( target->name() )
      : QgisEditingService::isConstraintLayer( target ) && !mEditingService ? tr( "约束编辑需要工程 store 同步服务" )
      : mEditingService ? mEditingService->availabilityError( target ) : QString();
  const auto gate = []( QAction *action, const QString &reason ) {
    action->setEnabled( reason.isEmpty() );
    action->setToolTip( reason.isEmpty() ? action->property( "hint" ).toString() : reason );
    action->setStatusTip( action->toolTip() );
  };
  gate( mActionEditMode, noEdit );
  {
    QSignalBlocker blocked( mActionEditMode );
    mActionEditMode->setChecked( isEditing() );
  }
  gate( mActionSelect, hasTarget ? QString() : noTarget );
  for ( QAction *action : { mActionAddFeature, mActionDeleteFeatures, mActionTopological } )
    gate( action, noEdit );
  if ( FaciesPartitionEditor::isPartition( target ) )
  {
    if ( !mActionTopological->isChecked() )
      mActionTopological->setChecked( true );
    gate( mActionTopological, tr( "三级相面共用边界，必须保持拓扑编辑" ) );
  }
  gate( mActionCrossLayerTopo, !noEdit.isEmpty() ? noEdit
          : !mActionTopological->isChecked() ? tr( "先开启拓扑编辑，再考虑跨层联动" ) : QString() );
  const auto geometryGate = [&]( QAction *action, Qgis::GeometryType geometry, const QString &reason ) {
    gate( action, !noEdit.isEmpty() ? noEdit
                : target->geometryType() != geometry ? reason : QString() );
  };
  geometryGate( mActionAddPoint, Qgis::GeometryType::Point, tr( "添加点仅适用于点图层" ) );
  geometryGate( mActionAddLine, Qgis::GeometryType::Line, tr( "添加线仅适用于线图层" ) );
  geometryGate( mActionAddPolygon, Qgis::GeometryType::Polygon, tr( "添加面仅适用于面图层" ) );
  if ( QgisEditingService::isConstraintLayer( target ) )
  {
    const QString capture = tr( "约束新增请使用约束页的类型化绘制入口" );
    for ( QAction *a : { mActionAddFeature, mActionAddPoint, mActionAddLine, mActionAddPolygon } )
      gate( a, capture );
    gate( mActionCrossLayerTopo, tr( "约束编辑使用单图层与 store 一致的撤销会话" ) );
  }

  const bool editing = isEditing();
  const QString noSession = tr( "当前没有进行中的编辑会话" );
  mActionSave->setEnabled( editing );
  mActionSave->setToolTip( editing ? mActionSave->property( "hint" ).toString() : noSession );
  mActionCancel->setEnabled( editing );
  mActionCancel->setToolTip( editing ? mActionCancel->property( "hint" ).toString() : noSession );

  refreshUndoActions();
  updateCaptureTechniqueStates( noEdit );
  updateNativeActionStates( noEdit );
  updatePartitionControls( noEdit );
  updateAdvancedGeometryActions( noEdit );
  updateDeleteSelectionAction();
  updateStateLabel();
  emit stateChanged();
}

void PaleoEditingToolbar::updateStateLabel()
{
  QPalette palette = mStateLabel->palette();
  palette.setColor( QPalette::WindowText, PaleoTheme::tokens().textMuted );
  mStateLabel->setPalette( palette );
  QString label;
  int others = 0;
  if ( isEditing() )
  {
    const auto changes = QgisEditingService::pendingEditSummary( mEditLayer );
    label = tr( "编辑中：%1" ).arg( mEditLayer->name() );
    if ( !changes.isEmpty() )
      label += QStringLiteral( " · " ) + changes;
    others = otherManagedSessionCount( mEditLayer );
  }
  else
  {
    label = currentLayer() ? tr( "浏览：%1" ).arg( currentLayer()->name() ) : tr( "未选择矢量图层" );
    others = otherManagedSessionCount( nullptr );
  }
  if ( others > 0 )
    label += tr( " · 另有 %1 个图层未保存" ).arg( others );
  mStateLabel->setText( label );
}

void PaleoEditingToolbar::updateEditHighlight()
{
  if ( !mCanvas || !mEditLayer || !mEditLayer->isEditable() )
  {
    mEditHighlight.reset();
    return;
  }
  if ( !mEditHighlight )
    mEditHighlight = std::make_unique<QgsRubberBand>( mCanvas, Qgis::GeometryType::Line );
  mEditHighlight->reset( Qgis::GeometryType::Line );
  mEditHighlight->setColor( mCanvas->mapSettings().selectionColor() );
  mEditHighlight->setLineStyle( Qt::DashLine );
  for ( const auto &feature : mEditLayer->selectedFeatures() )
    mEditHighlight->addGeometry( feature.geometry(), mEditLayer );
}

QgsVectorLayer *PaleoEditingToolbar::editableTarget() const
{
  QgsVectorLayer *lyr = currentLayer();
  if ( !lyr || ( mLayerFilter && !mLayerFilter( lyr ) ) )
    return nullptr;
  return lyr;
}

void PaleoEditingToolbar::onEditToolTriggered()
{
  QAction *action = qobject_cast<QAction *>( sender() );
  if ( !action )
    return;

  if ( mJournal )
    mJournal->flush();

  QgsVectorLayer *target = editableTarget();
  if ( !target )
  {
    emit editRefused( tr( "先选择一个可编辑图层" ) );
    action->setChecked( false );
    updateActionStates();
    return;
  }
  if ( action != mActionSelect && ( !allowMutation() || !startEditing() ) )
  {
    action->setChecked( false );
    updateActionStates();
    return;
  }
  if ( mActiveEditTool && mCanvas->mapTool() == mActiveEditTool &&
       mActiveEditTool->property( "paleo-action" ).value<QAction *>() == action )
    return;

  paleo::nativeedit::Tool nativeTool{};
  if ( findNativeToolForAction( action, &nativeTool ) )
  {
    activateNativeTool( action, nativeTool );
    return;
  }

  auto wireAborted = [this, action]( auto *t ) -> QgsMapTool * {
    connect( t, &std::remove_pointer_t<decltype( t )>::editAborted, this, [this, action] {
      installTool( nullptr );
      action->setChecked( false );
    } );
    return t;
  };

  QgsMapTool *tool = nullptr;
  QgsAdvancedDigitizingDockWidget *dock = cadDock();
  if ( action == mActionSelect )
    tool = MapFeaturePicker::createSelectionTool( mCanvas );
  else if ( action == mActionAddPoint && mCustomAddPointHandler &&
            mCustomAddPointHandler( target->customProperty( QStringLiteral( "paleoLayerId" ) ).toString() ) )
  {
    action->setChecked( false );
    return;
  }
  else if ( action == mActionAddPoint || action == mActionAddLine ||
            ( action == mActionAddPolygon && !FaciesPartitionEditor::isPartition( target ) ) )
  {
    const auto mode = action == mActionAddPoint ? QgsMapToolCapture::CapturePoint
                    : action == mActionAddLine ? QgsMapToolCapture::CaptureLine
                    : QgsMapToolCapture::CapturePolygon;
    auto *add = new PaleoAddFeatureTool( mCanvas, dock, mode, target );
    add->setOpenFormAfterDigitizing( mActionOpenFormAfterAdd && mActionOpenFormAfterAdd->isChecked() );
    if ( mode != QgsMapToolCapture::CapturePoint )
      add->applyCaptureTechnique( static_cast<Qgis::CaptureTechnique>( mConfiguredTechnique ), mConfiguredShape );
    connect( add, &PaleoAddFeatureTool::commitRefused, this, &PaleoEditingToolbar::editRefused );
    tool = wireAborted( add );
  }
  else if ( action == mActionSplitFacies || action == mActionPaintFacies ||
            ( action == mActionAddPolygon && FaciesPartitionEditor::isPartition( target ) ) )
  {
    tool = FaciesPartitionEditor::createCaptureTool( mCanvas, dock, target,
        action == mActionSplitFacies ? FaciesPartitionEditor::PartitionOperation::Split : FaciesPartitionEditor::PartitionOperation::Paint,
        [host = QPointer<PaleoEditingToolbar>( this )] { return host ? host->choosePaintCode() : 0; },
        [this, action] { installTool( nullptr ); action->setChecked( false ); }, this );
  }
  else if ( action == mActionDeleteFeatures )
    tool = wireAborted( new PaleoDeleteFeatureTool( mCanvas, target ) );

  if ( !tool )
  {
    action->setChecked( false );
    return;
  }

  if ( action != mActionSelect )
    connect( tool, SIGNAL( featureEdited( QString ) ), this, SIGNAL( featureEdited( QString ) ) );
  tool->setProperty( "paleo-action", QVariant::fromValue( action ) );
  tool->setAction( action );
  mCanvas->setCurrentLayer( target );
  installTool( tool, target );
}

bool PaleoEditingToolbar::startEditing()
{
  QgsVectorLayer *target = editableTarget();
  if ( !target )
  {
    emit editRefused( tr( "先选择一个可编辑图层" ) );
    return false;
  }
  if ( QgisEditingService::isConstraintLayer( target ) && !mEditingService )
  {
    emit editRefused( tr( "约束编辑需要工程 store 同步服务" ) );
    return false;
  }
  if ( target->isEditable() )
  {
    if ( isManagedSession( target ) )
    {
      trackManagedSession( target );
      mEditLayer = target;
      mUndoStack->setLayer( target );
      refreshCombo();
      updateActionStates();
      return true;
    }
    emit editRefused( tr( "图层 %1 已在编辑中" ).arg( target->name() ) );
    return false;
  }

  const auto actives = activeManagedLayers();
  for ( QgsVectorLayer *other : actives )
  {
    if ( other && other != target && QgisEditingService::isExclusiveLayer( other ) )
    {
      emit editRefused( tr( "先保存或取消图层 %1 的编辑，再编辑其他图层" ).arg( other->name() ) );
      return false;
    }
  }
  if ( !actives.isEmpty() && QgisEditingService::isExclusiveLayer( target ) )
  {
    emit editRefused( tr( "进入「%1」独占编辑前，请先保存或放弃其他未保存图层" ).arg( target->name() ) );
    return false;
  }

  // Pre-register before startEditing()/beginEdit() so the synchronous
  // editingStarted signal does not see this layer as a foreign session
  // (which would reset capture technique state).
  mManagedSessions.insert( target );
  QString err;
  if ( mEditingService )
  {
    if ( !mEditingService->beginEdit( target, &err ) )
    {
      mManagedSessions.remove( target );
      emit editRefused( err );
      return false;
    }
  }
  else if ( !target->startEditing() )
  {
    mManagedSessions.remove( target );
    emit editRefused( tr( "无法开始编辑图层 %1" ).arg( target->name() ) );
    return false;
  }

  trackManagedSession( target );
  mEditLayer = target;
  mUndoStack->setLayer( target );
  m_saveSummary.clear();
  mHighlightConnections.append( connect( target, &QgsVectorLayer::selectionChanged, this, [this] { updateEditHighlight(); } ) );
  mHighlightConnections.append( connect( target, &QgsVectorLayer::geometryChanged, this, [this] { updateEditHighlight(); } ) );
  updateEditHighlight();
  emit editingStarted( target->id() );
  refreshCombo();
  updateActionStates();
  return true;
}

void PaleoEditingToolbar::finishSession( const QString &id, bool saved )
{
  QgsVectorLayer *closed = nullptr;
  for ( QgsVectorLayer *vl : std::as_const( mManagedSessions ) )
  {
    if ( vl && vl->id() == id )
    {
      closed = vl;
      break;
    }
  }
  const bool wasActive = mEditLayer && mEditLayer->id() == id;
  if ( !wasActive && !closed )
    return;
  QString closedName = wasActive ? mEditLayer->name() : ( closed ? closed->name() : id );
  if ( closed )
    mManagedSessions.remove( closed );
  if ( wasActive )
  {
    for ( const auto &connection : mHighlightConnections )
      disconnect( connection );
    mHighlightConnections.clear();
    mEditHighlight.reset();
    if ( saved && mUndoStatus && !m_saveSummary.isEmpty() )
      mUndoStatus->showMessage( tr( "已保存「%1」：%2" ).arg( closedName, m_saveSummary ), 8000 );
    mEditLayer = nullptr;
    installTool( nullptr );
    uncheckTools();
  }
  emit editingStopped( id, saved );
  refreshCombo();
  updateActionStates();
}

bool PaleoEditingToolbar::saveEditing()
{
  if ( mJournal )
    mJournal->flush();
  QgsVectorLayer *layer = mEditLayer ? mEditLayer.data() : ( isManagedSession( currentLayer() ) ? currentLayer() : nullptr );
  if ( !layer || !layer->isEditable() )
  {
    emit editRefused( tr( "当前没有进行中的编辑会话" ) );
    return false;
  }

  const QString id = layer->id();
  QString err;
  const bool ok = mEditingService ? mEditingService->commitEdit( layer, &err ) : layer->commitChanges();
  if ( !ok )
  {
    emit editRefused( mEditingService ? err : tr( "提交图层 %1 的编辑失败" ).arg( layer->name() ) );
    return false;
  }

  finishSession( id, true );
  return true;
}

bool PaleoEditingToolbar::cancelEditing()
{
  if ( mJournal )
    mJournal->flush();
  QgsVectorLayer *layer = mEditLayer ? mEditLayer.data() : ( isManagedSession( currentLayer() ) ? currentLayer() : nullptr );
  if ( !layer || !layer->isEditable() )
  {
    emit editRefused( tr( "当前没有进行中的编辑会话" ) );
    return false;
  }

  const QString id = layer->id();
  const bool ok = mEditingService ? mEditingService->rollbackEdit( layer ) : layer->rollBack();
  if ( !ok )
  {
    emit editRefused( tr( "回滚图层 %1 失败" ).arg( layer->name() ) );
    return false;
  }

  finishSession( id, false );
  return true;
}

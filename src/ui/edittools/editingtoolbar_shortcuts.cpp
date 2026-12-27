// 层：视图
// PaleoEditingToolbar：画布撤销/重做快捷键（file-budget 拆分自 editingtoolbar.cpp）。
#include "editingtoolbar.h"
#include "../../qgis/editgesturejournal.h"
#include "../../qgis/qgissnappingservice.h"
#include "../../qgis/qgistopologyguard.h"
#include "../shortcuts/shortcutcatalog.h"
#include <QAction>
#include <QSettings>
#include <QShortcut>
#include <QSpinBox>
#include <QStatusBar>

void PaleoEditingToolbar::installCanvasUndoShortcuts(QWidget *canvas)
{
  if ( canvas )
  {
    auto *scUndo = paleo::shortcuts::bindShortcut( QStringLiteral( "map.edit.undo" ), canvas );
    scUndo->setObjectName( QStringLiteral( "scMapEditUndo" ) );
    connect( scUndo, &QShortcut::activated, mActionUndo, &QAction::trigger );
    auto *scRedo = paleo::shortcuts::bindShortcut( QStringLiteral( "map.edit.redo" ), canvas );
    scRedo->setObjectName( QStringLiteral( "scMapEditRedo" ) );
    connect( scRedo, &QShortcut::activated, mActionRedo, &QAction::trigger );
    auto *scSnap = paleo::shortcuts::bindShortcut( QStringLiteral( "map.edit.toggleSnap" ), canvas );
    scSnap->setObjectName( QStringLiteral( "scMapEditToggleSnap" ) );
    connect( scSnap, &QShortcut::activated, this, [this] {
      if ( mSnappingService )
        mSnappingService->toggleEnabled();
    } );
    auto *scTrace = paleo::shortcuts::bindShortcut( QStringLiteral( "map.edit.toggleTracing" ), canvas );
    scTrace->setObjectName( QStringLiteral( "scMapEditToggleTracing" ) );
    connect( scTrace, &QShortcut::activated, this, [this] {
      if ( mSnappingService )
        mSnappingService->toggleTracing();
    } );
  }
}

void PaleoEditingToolbar::setSnappingService( QgisSnappingService *service )
{
  if ( mSnappingService == service )
    return;
  if ( mSnappingService )
    disconnect( mSnappingService, nullptr, this, nullptr );
  mSnappingService = service;
  if ( !mSnappingService )
    return;
  auto syncSpin = [this] {
    if ( !mSnappingService || !mSnapTolerance )
      return;
    if ( mSnappingService->unit() == paleo::editing::SnappingUnit::Pixels )
    {
      // 不阻塞 valueChanged，让 Ribbon 镜像 spinbox 同步；回调内靠标志避免回写服务。
      mSyncingSnapFromService = true;
      mSnapTolerance->setValue( qRound( mSnappingService->tolerance() ) );
      mSyncingSnapFromService = false;
    }
  };
  connect( mSnappingService, &QgisSnappingService::configChanged, this, syncSpin );
  syncSpin();
}

QgisSnappingService *PaleoEditingToolbar::snappingService() const
{
  return mSnappingService;
}

void PaleoEditingToolbar::setTopologyGuard( QgisTopologyGuard *guard )
{
  if ( mTopologyGuard == guard )
    return;
  if ( mTopologyGuard )
    disconnect( mTopologyGuard, nullptr, this, nullptr );
  mTopologyGuard = guard;
  if ( !mTopologyGuard )
    return;
  auto syncTopo = [this]( bool on ) {
    if ( !mActionTopological )
      return;
    const QSignalBlocker b( mActionTopological );
    mActionTopological->setChecked( on );
    updateActionStates();
  };
  connect( mTopologyGuard, &QgisTopologyGuard::topologicalEditingChanged, this, syncTopo );
  syncTopo( mTopologyGuard->topologicalEditing() );
}

QgisTopologyGuard *PaleoEditingToolbar::topologyGuard() const
{
  return mTopologyGuard;
}

void PaleoEditingToolbar::onSnapToleranceSpinChanged( int px )
{
  if ( mSyncingSnapFromService )
    return;
  if ( mSnappingService )
  {
    mSnappingService->setUnit( paleo::editing::SnappingUnit::Pixels );
    mSnappingService->setTolerance( px );
    return;
  }
  applyFallbackSnapTolerance( px );
}

void PaleoEditingToolbar::setSecondaryUndo( PaleoUndoTarget target )
{
  mSecondaryUndo = std::move( target );
  refreshUndoActions();
}

void PaleoEditingToolbar::setUndoRouter( PaleoUndoGroupRouter *router )
{
  if ( mUndoRouter )
    disconnect( mUndoRouter, nullptr, this, nullptr );
  mUndoRouter = router;
  if ( router )
    connect( router, &PaleoUndoGroupRouter::targetChanged, this, &PaleoEditingToolbar::refreshUndoActions );
  refreshUndoActions();
}

PaleoUndoTarget PaleoEditingToolbar::canvasUndoTarget()
{
  const QPointer<PaleoEditingToolbar> self(this);
  return { [self]( bool undo ) { return self ? self->describeCanvasUndo( undo ) : PaleoUndoStep{}; },
           [self]( bool undo ) { return self && self->stepCanvasUndo( undo ); } };
}

PaleoUndoStep PaleoEditingToolbar::describeCanvasUndo( bool undo ) const
{
  if ( mJournal && mUndoStack )
    if ( const auto step = mJournal->peek( mUndoStack->layer(), undo ) )
      return { step->available, step->text };
  if ( mUndoStack && ( undo ? mUndoStack->canUndo() : mUndoStack->canRedo() ) )
    return { true, undo ? mUndoStack->undoText() : mUndoStack->redoText() };
  return mSecondaryUndo.describe ? mSecondaryUndo.describe( undo ) : PaleoUndoStep{};
}

bool PaleoEditingToolbar::stepCanvasUndo( bool undo )
{
  if ( mJournal )
    mJournal->flush();
  if ( mJournal && mUndoStack && mJournal->describe( mUndoStack->layer(), undo ) )
  {
    const auto stepResult = mJournal->step( mUndoStack->layer(), undo );
    if ( !stepResult ) emit editRefused( stepResult.message() );
    const bool done = stepResult.hasValue() && stepResult.value();
    refreshUndoActions();
    return done;
  }
  if ( mUndoStack && ( undo ? mUndoStack->canUndo() : mUndoStack->canRedo() ) )
  {
    undo ? mUndoStack->undo() : mUndoStack->redo();
    return true;
  }
  return mSecondaryUndo.step && mSecondaryUndo.describe &&
         mSecondaryUndo.describe( undo ).available && mSecondaryUndo.step( undo );
}

void PaleoEditingToolbar::routeUndo( bool undo )
{
  if ( mUndoStatus )
    mUndoStatus->clearMessage();
  if ( mUndoRouter )
    mUndoRouter->step( undo );
  else
    stepCanvasUndo( undo );
}

void PaleoEditingToolbar::refreshUndoActions()
{
  const auto sync = [this]( QAction *action, bool undo, const QString &verb, const QString &unavailable ) {
    const auto step = mUndoRouter ? mUndoRouter->describe( undo ) : describeCanvasUndo( undo );
    const auto hint = step.text.isEmpty() ? action->property( "hint" ).toString() : tr( "%1：%2" ).arg( verb, step.text );
    action->setToolTip( step.available || !step.text.isEmpty() ? hint : unavailable );
    action->setEnabled( step.available );
  };
  // Disabling a focused button can move focus synchronously. Query each action
  // immediately before updating it so redo reflects any new scope.
  sync( mActionUndo, true, tr( "撤销" ), tr( "没有可撤销的编辑" ) );
  sync( mActionRedo, false, tr( "重做" ), tr( "没有可重做的编辑" ) );
}

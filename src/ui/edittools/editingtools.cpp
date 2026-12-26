// 层：视图
#include "editingtools.h"
#include "../../qgis/mapfeaturepicker.h"
#include <qgscoordinatetransform.h>
#include <qgsexception.h>
#include "../maptools/capturehelpers.h"

#include "../../qgis/qgiseditingservice.h"

#include <memory>
#include <utility>

#include <QCursor>
#include <QKeyEvent>
#include <QList>
#include <QPair>

#include <qgsadvanceddigitizingdockwidget.h>
#include <qgscurve.h>
#include <qgscurvepolygon.h>
#include <qgsfeature.h>
#include <qgsgeometry.h>
#include <qgslinestring.h>
#include <qgsmapcanvas.h>
#include <qgsmapmouseevent.h>
#include <qgspolygon.h>
#include <qgsproject.h>
#include <qgsrubberband.h>
#include <qgssnapindicator.h>
#include <qgstolerance.h>
#include <qgsvectorlayer.h>
#include <qgsvectorlayereditbuffer.h>
#include <qgswkbtypes.h>

namespace {

// UIS-21：构造时绑定了图层，则只认该层；图层销毁后返回空，绝不回退到
// 画布当前层（否则手势中途删层/换工程会把几何提交到另一层）。
// 构造时未绑定（layer == nullptr）才跟随画布当前矢量层。
QgsVectorLayer *resolvedTargetLayer( const QPointer<QgsVectorLayer> &bound,
                                     bool boundToLayer,
                                     QgsMapCanvas *canvas )
{
  if ( boundToLayer )
    return bound.data();
  return canvas ? qobject_cast<QgsVectorLayer *>( canvas->currentLayer() ) : nullptr;
}

} // namespace

// ---------------------------------------------------------------------------
// PaleoAddFeatureTool
// ---------------------------------------------------------------------------

PaleoAddFeatureTool::PaleoAddFeatureTool( QgsMapCanvas *canvas,
    QgsAdvancedDigitizingDockWidget *cadDock,
    QgsMapToolCapture::CaptureMode mode,
    QgsVectorLayer *layer )
  : QgsMapToolCapture( canvas, CaptureHelpers::resolveCadDock( canvas, cadDock ), mode )
  , mLayer( layer )
  , mBoundToLayer( layer != nullptr )
{
  setToolName( tr( "添加要素" ) );
  setCursor( QCursor( Qt::CrossCursor ) );
  setCurrentCaptureTechnique( Qgis::CaptureTechnique::StraightSegments );
  if ( layer )
  {
    // 绑定层销毁时卸下手势，避免后续捕获提交到别的层。
    connect( layer, &QObject::destroyed, this, [this] {
      mLayer = nullptr;
      if ( isActive() )
        stopCapturing();
    } );
    // 捕获用画布当前层 CRS 转坐标：中途换层即中止，避免几何落错坐标。
    connect( canvas, &QgsMapCanvas::currentLayerChanged, this, [this]( QgsMapLayer *current ) {
      if ( isActive() && current != targetLayer() )
      {
        stopCapturing();
        emit editAborted();
      }
    } );
  }
}

PaleoAddFeatureTool::~PaleoAddFeatureTool() = default;

void PaleoAddFeatureTool::activate()
{
  // Base chain: QgsMapToolEdit arms the canvas cursor, QgsMapToolAdvancedDigitizing
  // registers with the CAD dock, QgsMapToolCapture adds the extra snap layer.
  QgsMapToolCapture::activate();
  startCapturing(); // capture-mode state machine live ahead of the first vertex
}

void PaleoAddFeatureTool::deactivate()
{
  stopCapturing(); // drop rubber bands + capture curve (idempotent)
  QgsMapToolCapture::deactivate();
}

QgsVectorLayer *PaleoAddFeatureTool::targetLayer() const
{
  return resolvedTargetLayer( mLayer, mBoundToLayer, canvas() );
}

void PaleoAddFeatureTool::keyPressEvent( QKeyEvent *e )
{
  if ( e->key() == Qt::Key_Escape )
    emit editAborted(); // §42.15: owner deactivates the tool via unsetMapTool()
  QgsMapToolCapture::keyPressEvent( e ); // Esc → stopCapturing(), e->ignore()
}

void PaleoAddFeatureTool::cadCanvasReleaseEvent( QgsMapMouseEvent *e )
{
  // Right-click commits once the base threshold is met (line ≥2, polygon ≥3);
  // below it the base just stopCapturing()s without invoking a completion
  // hook — surface that as a cancel gesture. Point mode has no threshold (any
  // left click commits via pointCaptured), so right-clicks stay with the base.
  const CaptureMode m = mode();
  const int threshold = m == CaptureLine ? 2 : ( m == CapturePolygon ? 3 : 0 );
  const bool cancelClick = e->button() == Qt::RightButton && threshold > 0 && size() < threshold;
  QgsMapToolCapture::cadCanvasReleaseEvent( e );
  if ( cancelClick )
    emit editAborted();
}

void PaleoAddFeatureTool::pointCaptured( const QgsPoint &point )
{
  // The hook delivers the point already in the target layer's CRS (the capture
  // went through nextPoint()'s map→layer transform), so commit is CRS-safe.
  // Z/M dimensions survive the copy when the layer schema carries them.
  commitFeature( QgsGeometry( new QgsPoint( point ) ) );
  stopCapturing(); // clean capture state/rubber band (idempotent; base also calls it)
}

void PaleoAddFeatureTool::lineCaptured( const QgsCurve *line )
{
  // The base calls lineCaptured( curveToAdd.release() ): ownership passes here.
  const std::unique_ptr<const QgsCurve> ownedLine( line );
  if ( !line || line->isEmpty() )
    return;

  // Straight-segment capture arrives wrapped in (possibly) compound curves;
  // flatten to a plain QgsLineString unless the layer stores curves natively,
  // so the committed WKB type matches the layer schema (the memory provider
  // accepts anything, file providers may not).
  if ( targetLayer() && !QgsWkbTypes::isCurvedType( targetLayer()->wkbType() ) )
    commitFeature( QgsGeometry( ownedLine->curveToLine() ) ); // curveToLine: factory, QgsGeometry adopts
  else
    commitFeature( QgsGeometry( ownedLine->clone() ) );
  stopCapturing(); // clean capture state/rubber band (idempotent; base also calls it)
}

void PaleoAddFeatureTool::polygonCaptured( const QgsCurvePolygon *polygon )
{
  // Borrowed pointer: the base calls polygonCaptured( poly.get() ) and keeps
  // ownership (contrast lineCaptured), so clone before committing.
  if ( !polygon || polygon->isEmpty() || !polygon->exteriorRing() )
    return;

  if ( targetLayer() && QgsWkbTypes::isCurvedType( targetLayer()->wkbType() ) )
  {
    commitFeature( QgsGeometry( polygon->clone() ) );
  }
  else
  {
    // Flatten the rings to a plain QgsPolygon: straight-segment capture yields
    // compound-curve rings, and a non-curved layer schema expects linear rings
    // (setExteriorRing/addInteriorRing take ownership of the curveToLine copies
    // and close open rings).
    std::unique_ptr<QgsPolygon> flat( new QgsPolygon() );
    flat->setExteriorRing( polygon->exteriorRing()->curveToLine() );
    for ( int i = 0; i < polygon->numInteriorRings(); ++i )
    {
      const QgsCurve *ring = polygon->interiorRing( i );
      if ( ring )
        flat->addInteriorRing( ring->curveToLine() );
    }
    commitFeature( QgsGeometry( flat.release() ) );
  }
  stopCapturing(); // clean capture state/rubber band (idempotent; base also calls it)
}

bool PaleoAddFeatureTool::commitFeature( QgsGeometry geometry )
{
  QgsVectorLayer *vl = targetLayer();
  if ( !vl || !vl->isEditable() )
  {
    // The host (PaleoEditingToolbar) owns edit sessions; a refusal is a
    // warning, NOT an editAborted() — no user gesture failed here.
    emit messageEmitted( vl ? tr( "无法添加要素：%1 不在编辑状态" ).arg( vl->name() )
                            : tr( "无法添加要素：没有目标图层" ),
                         Qgis::MessageLevel::Warning );
    return false;
  }
  if ( canvas() && canvas()->currentLayer() != vl )
  {
    emit messageEmitted( tr( "无法添加要素：画布当前图层已切换" ), Qgis::MessageLevel::Warning );
    return false;
  }

  // 避免重叠门（按工程 AvoidIntersectionsMode 原生裁切；默认 AllowIntersections 无副作用）。
  QgsProject *proj = vl->project() ? vl->project() : QgsProject::instance();
  const QString avoidErr =
      QgisEditingService::applyAvoidIntersections( proj, vl, &geometry );
  if ( !avoidErr.isEmpty() )
  {
    emit messageEmitted( avoidErr, Qgis::MessageLevel::Warning );
    return false;
  }

  // 拓扑提交门（QGIS_NATIVE_ADOPTION）：非法几何（自相交环等）如实拒入
  // edit buffer——原生 QgsGeometryValidator 错误文本，不静默修形。
  const QString geomErr =
      QgisEditingService::geometryCommitError( geometry, tr( "绘制的要素" ) );
  if ( !geomErr.isEmpty() )
  {
    emit messageEmitted( geomErr, Qgis::MessageLevel::Warning );
    return false;
  }

  QgsFeature feature( vl->fields() );
  feature.setGeometry( geometry );
  vl->beginEditCommand( tr( "添加要素" ) );
  if ( vl->addFeature( feature ) )
  {
    vl->endEditCommand(); // one edit command per gesture → one native undo step
    ++mCommittedCount;
    emit featureEdited( vl->id() );
    return true;
  }
  vl->destroyEditCommand(); // addFeature refused (e.g. geometry-type mismatch)
  emit messageEmitted( tr( "无法添加要素：%1 未接受该几何" ).arg( vl->name() ),
                       Qgis::MessageLevel::Warning );
  return false;
}

// ---------------------------------------------------------------------------
// PaleoReshapeTool
// ---------------------------------------------------------------------------

PaleoReshapeTool::PaleoReshapeTool( QgsMapCanvas *canvas,
                                    QgsAdvancedDigitizingDockWidget *cadDock,
                                    QgsVectorLayer *layer )
  : QgsMapToolCapture( canvas, CaptureHelpers::resolveCadDock( canvas, cadDock ), CaptureLine )
  , mLayer( layer )
  , mBoundToLayer( layer != nullptr )
{
  setToolName( tr( "整形要素" ) );
  setCursor( QCursor( Qt::CrossCursor ) );
  setCurrentCaptureTechnique( Qgis::CaptureTechnique::StraightSegments );
  if ( layer )
  {
    connect( layer, &QObject::destroyed, this, [this] {
      mLayer = nullptr;
      if ( isActive() )
        stopCapturing();
    } );
    connect( canvas, &QgsMapCanvas::currentLayerChanged, this, [this]( QgsMapLayer *current ) {
      if ( isActive() && current != targetLayer() )
      {
        stopCapturing();
        emit editAborted();
      }
    } );
  }
}

PaleoReshapeTool::~PaleoReshapeTool() = default;

void PaleoReshapeTool::activate()
{
  // Same base chain as PaleoAddFeatureTool::activate().
  QgsMapToolCapture::activate();
  startCapturing(); // capture-mode state machine live ahead of the first vertex
}

void PaleoReshapeTool::deactivate()
{
  stopCapturing(); // drop rubber bands + capture curve (idempotent)
  QgsMapToolCapture::deactivate();
}

QgsVectorLayer *PaleoReshapeTool::targetLayer() const
{
  return resolvedTargetLayer( mLayer, mBoundToLayer, canvas() );
}

void PaleoReshapeTool::keyPressEvent( QKeyEvent *e )
{
  if ( e->key() == Qt::Key_Escape )
    emit editAborted(); // §42.15: owner deactivates the tool via unsetMapTool()
  QgsMapToolCapture::keyPressEvent( e ); // Esc → stopCapturing(), e->ignore()
}

void PaleoReshapeTool::cadCanvasReleaseEvent( QgsMapMouseEvent *e )
{
  // Right-click commits the reshape line once ≥2 vertices exist (base path);
  // with fewer it is a cancel gesture — the base just stopCapturing()s without
  // emitting lineCaptured(), so surface that as editAborted().
  const bool cancelClick = e->button() == Qt::RightButton && size() < 2;
  QgsMapToolCapture::cadCanvasReleaseEvent( e );
  if ( cancelClick )
    emit editAborted();
}

void PaleoReshapeTool::lineCaptured( const QgsCurve *line )
{
  // The base calls lineCaptured( curveToAdd.release() ): ownership passes here.
  const std::unique_ptr<const QgsCurve> ownedLine( line );
  if ( !line || line->isEmpty() )
    return;

  QgsVectorLayer *vl = targetLayer();
  if ( !vl || !vl->isEditable() )
  {
    emit messageEmitted( vl ? tr( "无法整形：%1 不在编辑状态" ).arg( vl->name() )
                            : tr( "无法整形：没有目标图层" ),
                         Qgis::MessageLevel::Warning );
    return;
  }
  if ( canvas() && canvas()->currentLayer() != vl )
  {
    emit messageEmitted( tr( "无法整形：画布当前图层已切换" ), Qgis::MessageLevel::Warning );
    return;
  }

  const QgsFeatureIds selected = vl->selectedFeatureIds();
  if ( selected.isEmpty() )
  {
    emit messageEmitted( tr( "请先选择要整形的要素" ), Qgis::MessageLevel::Warning );
    return;
  }

  // Flatten the (possibly compound) capture curve: reshapeGeometry() takes a
  // plain QgsLineString, and the capture curve is already stored in the layer
  // CRS by the base's nextPoint() transform — no reprojection needed here.
  const std::unique_ptr<QgsLineString> reshapeLine( ownedLine->curveToLine() );
  const QgsRectangle lineBBox = reshapeLine->boundingBox();

  QgsProject *proj = vl->project() ? vl->project() : QgsProject::instance();
  vl->beginEditCommand( tr( "整形要素" ) );
  int changed = 0;
  QString firstError;
  for ( QgsFeatureId fid : selected )
  {
    const QgsFeature feature = vl->getFeature( fid );
    const QgsGeometry original = feature.geometry();
    if ( original.isNull() )
      continue;

    if ( !original.boundingBoxIntersects( lineBBox ) )
      continue;

    QgsGeometry updated( original );
    if ( updated.reshapeGeometry( *reshapeLine ) != Qgis::GeometryOperationResult::Success )
      continue;

    const QString avoidErr =
        QgisEditingService::applyAvoidIntersections( proj, vl, &updated, { fid } );
    if ( !avoidErr.isEmpty() )
    {
      if ( firstError.isEmpty() )
        firstError = avoidErr;
      continue;
    }

    const QString geomErr =
        QgisEditingService::geometryCommitError( updated, tr( "整形后的要素" ) );
    if ( !geomErr.isEmpty() )
    {
      if ( firstError.isEmpty() )
        firstError = geomErr;
      continue;
    }

    if ( vl->changeGeometry( fid, updated ) )
      ++changed;
  }

  if ( changed > 0 )
  {
    vl->endEditCommand();
    mReshapedCount += changed;
    emit featureEdited( vl->id() );
    if ( !firstError.isEmpty() )
      emit messageEmitted( firstError, Qgis::MessageLevel::Warning );
  }
  else
  {
    vl->destroyEditCommand();
    if ( firstError.isEmpty() )
      firstError = tr( "整形线没有改到任何所选要素" );
    emit messageEmitted( firstError, Qgis::MessageLevel::Warning );
  }
  stopCapturing();
}

// ---------------------------------------------------------------------------
// PaleoMoveTool
// ---------------------------------------------------------------------------

PaleoMoveTool::PaleoMoveTool( QgsMapCanvas *canvas, QgsVectorLayer *layer )
  : QgsMapToolEdit( canvas ) // NOT QgsMapToolAdvancedDigitizing: events arrive at the plain canvas* hooks
  , mLayer( layer )
  , mBoundToLayer( layer != nullptr )
  , mSnapIndicator( canvas ? std::make_unique<QgsSnapIndicator>( canvas ) : nullptr )
{
  setToolName( tr( "移动要素" ) );
  setCursor( QCursor( Qt::SizeAllCursor ) );
  if ( layer )
  {
    connect( layer, &QObject::destroyed, this, [this] {
      mLayer = nullptr;
      clearDragState();
    } );
  }
}

PaleoMoveTool::~PaleoMoveTool()
{
  clearDragState(); // drop snapshot geometries + preview band before bases tear down
}

void PaleoMoveTool::activate()
{
  QgsMapToolEdit::activate();
}

void PaleoMoveTool::deactivate()
{
  clearDragState(); // never leak a half-flown drag into the next activation
  QgsMapToolEdit::deactivate();
}

QgsVectorLayer *PaleoMoveTool::targetLayer() const
{
  return resolvedTargetLayer( mLayer, mBoundToLayer, canvas() );
}

void PaleoMoveTool::canvasPressEvent( QgsMapMouseEvent *e )
{
  QgsMapToolEdit::canvasPressEvent( e ); // empty base hook; chained for parity
  if ( e->button() != Qt::LeftButton )
    return;

  QgsVectorLayer *vl = targetLayer();
  if ( !vl || !vl->isEditable() )
  {
    // The host owns edit sessions; a refusal is a warning, not an abort.
    emit messageEmitted( vl ? tr( "无法移动要素：%1 不在编辑状态" ).arg( vl->name() )
                            : tr( "无法移动要素：没有目标图层" ),
                         Qgis::MessageLevel::Warning );
    return;
  }

  const QgsFeatureIds selected = vl->selectedFeatureIds();
  if ( selected.isEmpty() )
  {
    emit messageEmitted( tr( "请先选择要移动的要素" ), Qgis::MessageLevel::Warning );
    return;
  }

  // Drag origin + per-fid geometry snapshots in the layer CRS: the preview and
  // the commit translate copies of these; the edit buffer only ever sees
  // changeGeometry() results, so an aborted drag leaves no trace.
  clearDragState(); // paranoia: gestures never stack
  const QgsPointXY snappedMap = e->snapPoint();
  if ( mSnapIndicator )
    mSnapIndicator->setMatch( e->mapPointMatch() );
  mStartPoint = new QgsPointXY( toLayerCoordinates( vl, snappedMap ) );
  mLastPoint = new QgsPointXY( *mStartPoint );
  for ( QgsFeatureId fid : selected )
  {
    const QgsFeature feature = vl->getFeature( fid );
    if ( !feature.hasGeometry() )
      continue;
    mSnapshots.append( qMakePair( fid, new QgsGeometry( feature.geometry() ) ) );
  }
  if ( mSnapshots.isEmpty() )
  {
    delete mStartPoint;
    delete mLastPoint;
    mStartPoint = nullptr;
    mLastPoint = nullptr;
    emit messageEmitted( tr( "所选要素没有可移动的几何" ), Qgis::MessageLevel::Warning );
    return;
  }

  // createRubberBand() hands ownership to the caller; clearDragState()/the
  // destructor delete it, so it never outlives the tool.
  mPreviewBand = createRubberBand( vl->geometryType() );
  mPreviewBand->show();
  mDragging = true;
}

void PaleoMoveTool::canvasMoveEvent( QgsMapMouseEvent *e )
{
  QgsMapToolEdit::canvasMoveEvent( e );
  const QgsPointXY snappedMap = e->snapPoint();
  if ( mSnapIndicator )
    mSnapIndicator->setMatch( e->mapPointMatch() );
  if ( !mDragging )
    return;

  QgsVectorLayer *vl = targetLayer();
  if ( !vl )
    return;

  *mLastPoint = toLayerCoordinates( vl, snappedMap );
  const double dx = mLastPoint->x() - mStartPoint->x();
  const double dy = mLastPoint->y() - mStartPoint->y();

  mPreviewBand->reset( vl->geometryType() );
  for ( const QPair<qint64, QgsGeometry *> &snapshot : std::as_const( mSnapshots ) )
  {
    QgsGeometry translated( *snapshot.second );
    translated.translate( dx, dy );
    mPreviewBand->addGeometry( translated, vl );
  }
}

void PaleoMoveTool::canvasReleaseEvent( QgsMapMouseEvent *e )
{
  QgsMapToolEdit::canvasReleaseEvent( e );
  if ( !mDragging || e->button() != Qt::LeftButton )
    return;

  const QgsPointXY snappedMap = e->snapPoint();
  if ( mSnapIndicator )
    mSnapIndicator->setMatch( QgsPointLocator::Match() );

  QgsVectorLayer *vl = targetLayer();
  if ( !vl || !vl->isEditable() )
  {
    emit messageEmitted( vl ? tr( "无法移动要素：%1 已不在编辑状态" ).arg( vl->name() )
                            : tr( "无法移动要素：没有目标图层" ),
                         Qgis::MessageLevel::Warning );
    clearDragState();
    return;
  }

  const QgsPointXY end = toLayerCoordinates( vl, snappedMap );
  const double dx = end.x() - mStartPoint->x();
  const double dy = end.y() - mStartPoint->y();
  if ( qgsDoubleNear( dx, 0.0 ) && qgsDoubleNear( dy, 0.0 ) )
  {
    clearDragState();
    return;
  }

  vl->beginEditCommand( tr( "移动要素" ) );
  int moved = 0;
  QString firstError;
  for ( const QPair<qint64, QgsGeometry *> &snapshot : std::as_const( mSnapshots ) )
  {
    QgsGeometry translated( *snapshot.second );
    translated.translate( dx, dy );
    const QString geomErr =
        QgisEditingService::geometryCommitError( translated, tr( "移动后的要素" ) );
    if ( !geomErr.isEmpty() )
    {
      if ( firstError.isEmpty() )
        firstError = geomErr;
      continue;
    }
    if ( vl->changeGeometry( snapshot.first, translated ) )
      ++moved;
  }

  if ( moved > 0 )
  {
    vl->endEditCommand();
    mMovedCount += moved;
    emit featureEdited( vl->id() );
    if ( !firstError.isEmpty() )
      emit messageEmitted( firstError, Qgis::MessageLevel::Warning );
  }
  else
  {
    vl->destroyEditCommand();
    if ( !firstError.isEmpty() )
      emit messageEmitted( firstError, Qgis::MessageLevel::Warning );
  }
  clearDragState();
}

void PaleoMoveTool::keyPressEvent( QKeyEvent *e )
{
  if ( e->key() == Qt::Key_Escape )
  {
    // Cancel the in-flight drag: preview torn down, edit buffer untouched.
    // Also emitted with nothing in flight — the owner tears the tool down.
    clearDragState();
    emit editAborted(); // §42.15: owner deactivates the tool via unsetMapTool()
  }
  QgsMapToolEdit::keyPressEvent( e );
}

void PaleoMoveTool::clearDragState()
{
  delete mStartPoint;
  delete mLastPoint;
  mStartPoint = nullptr;
  mLastPoint = nullptr;
  for ( const QPair<qint64, QgsGeometry *> &snapshot : std::as_const( mSnapshots ) )
    delete snapshot.second;
  mSnapshots.clear();
  delete mPreviewBand; // caller-owned per createRubberBand(); delete, not hide
  mPreviewBand = nullptr;
  mDragging = false;
  if ( mSnapIndicator )
    mSnapIndicator->setMatch( QgsPointLocator::Match() );
}

// ---------------------------------------------------------------------------
// PaleoDeleteFeatureTool
// ---------------------------------------------------------------------------

PaleoDeleteFeatureTool::PaleoDeleteFeatureTool( QgsMapCanvas *canvas, QgsVectorLayer *layer )
  : QgsMapToolEdit( canvas ) // NOT QgsMapToolAdvancedDigitizing: plain canvas* hooks
  , mLayer( layer )
  , mBoundToLayer( layer != nullptr )
  , mPicker(std::make_unique<MapFeaturePicker>(canvas, this))
{
  setToolName( tr( "删除要素" ) );
  setCursor( QCursor( Qt::ArrowCursor ) );
  if ( layer )
  {
    connect( layer, &QObject::destroyed, this, [this] {
      mLayer = nullptr;
      mPicker->clear();
    } );
  }
}

PaleoDeleteFeatureTool::~PaleoDeleteFeatureTool() = default;

void PaleoDeleteFeatureTool::activate()
{
  QgsMapToolEdit::activate();
}

void PaleoDeleteFeatureTool::deactivate()
{
  mPicker->clear();
  QgsMapToolEdit::deactivate();
}

void PaleoDeleteFeatureTool::canvasMoveEvent(QgsMapMouseEvent *event) {
  mPicker->hover(targetLayer(), event->pixelPoint());
}

QgsVectorLayer *PaleoDeleteFeatureTool::targetLayer() const
{
  return resolvedTargetLayer( mLayer, mBoundToLayer, canvas() );
}

void PaleoDeleteFeatureTool::canvasReleaseEvent( QgsMapMouseEvent *e )
{
  QgsMapToolEdit::canvasReleaseEvent( e ); // empty base hook; chained for parity
  if ( e->button() != Qt::LeftButton )
    return;

  QgsVectorLayer *vl = targetLayer();
  if ( !vl || !vl->isEditable() )
  {
    // The host owns edit sessions; a refusal is a warning, not an abort.
    emit messageEmitted( vl ? tr( "无法删除要素：%1 不在编辑状态" ).arg( vl->name() )
                            : tr( "无法删除要素：没有目标图层" ),
                         Qgis::MessageLevel::Warning );
    return;
  }

  const auto result = mPicker->choose(vl, e->pixelPoint(), true, [this, vl](qint64 id) {
    vl->beginEditCommand(tr("删除要素"));
    if (!vl->deleteFeature(id)) {
      vl->destroyEditCommand();
      emit messageEmitted(tr("删除要素失败"), Qgis::MessageLevel::Warning);
      return;
    }
    vl->endEditCommand();
    ++mDeletedCount;
    emit featureEdited(vl->id());
    emit messageEmitted(tr("已删除 %1 个要素").arg(1), Qgis::MessageLevel::Info);
  });
  if (result == MapFeaturePicker::Result::Empty)
    emit messageEmitted(tr("点击位置没有可删除的要素"), Qgis::MessageLevel::Warning);
  else if (result == MapFeaturePicker::Result::Failed && canvas() && canvas()->currentLayer() != vl)
    emit messageEmitted(tr("无法删除要素：画布当前图层已切换"), Qgis::MessageLevel::Warning);
}

void PaleoDeleteFeatureTool::keyPressEvent( QKeyEvent *e )
{
  if ( e->key() == Qt::Key_Escape )
    emit editAborted(); // §42.15: owner deactivates the tool via unsetMapTool()
  QgsMapToolEdit::keyPressEvent( e );
}

// ---------------------------------------------------------------------------
// PaleoSplitFeatureTool
// ---------------------------------------------------------------------------

PaleoSplitFeatureTool::PaleoSplitFeatureTool( QgsMapCanvas *canvas,
                                              QgsAdvancedDigitizingDockWidget *cadDock,
                                              QgsVectorLayer *layer )
  : QgsMapToolCapture( canvas, CaptureHelpers::resolveCadDock( canvas, cadDock ), CaptureLine )
  , mLayer( layer )
  , mBoundToLayer( layer != nullptr )
{
  setToolName( tr( "分割要素" ) );
  setCursor( QCursor( Qt::CrossCursor ) );
  setCurrentCaptureTechnique( Qgis::CaptureTechnique::StraightSegments );
  if ( layer )
  {
    connect( layer, &QObject::destroyed, this, [this] {
      mLayer = nullptr;
      if ( isActive() )
        stopCapturing();
    } );
  }
  if ( canvas )
  {
    // #1631：捕获按画布当前层 CRS 转坐标，中途换层即中止草图，避免跨 CRS 错位写入。
    connect( canvas, &QgsMapCanvas::currentLayerChanged, this, [this]( QgsMapLayer *current ) {
      if ( !isActive() )
        return;
      if ( ( mBoundToLayer && current != targetLayer() ) || ( !mBoundToLayer && size() > 0 ) )
      {
        stopCapturing();
        emit editAborted();
      }
    } );
  }
}

PaleoSplitFeatureTool::~PaleoSplitFeatureTool() = default;

void PaleoSplitFeatureTool::activate()
{
  QgsMapToolCapture::activate();
  startCapturing();
}

void PaleoSplitFeatureTool::deactivate()
{
  stopCapturing();
  QgsMapToolCapture::deactivate();
}

QgsVectorLayer *PaleoSplitFeatureTool::targetLayer() const
{
  return resolvedTargetLayer( mLayer, mBoundToLayer, canvas() );
}

void PaleoSplitFeatureTool::keyPressEvent( QKeyEvent *e )
{
  if ( e->key() == Qt::Key_Escape )
    emit editAborted();
  QgsMapToolCapture::keyPressEvent( e );
}

void PaleoSplitFeatureTool::cadCanvasReleaseEvent( QgsMapMouseEvent *e )
{
  const bool cancelClick = e->button() == Qt::RightButton && size() < 2;
  QgsMapToolCapture::cadCanvasReleaseEvent( e );
  if ( cancelClick )
    emit editAborted();
}

void PaleoSplitFeatureTool::lineCaptured( const QgsCurve *line )
{
  const std::unique_ptr<const QgsCurve> ownedLine( line );
  if ( !line || line->isEmpty() )
    return;

  QgsVectorLayer *vl = targetLayer();
  if ( !vl || !vl->isEditable() || vl->geometryType() == Qgis::GeometryType::Point )
  {
    emit messageEmitted( vl ? tr( "无法分割：%1 不可编辑或为点图层" ).arg( vl->name() )
                            : tr( "无法分割：没有目标图层" ),
                         Qgis::MessageLevel::Warning );
    stopCapturing();
    return;
  }
  if ( canvas() && canvas()->currentLayer() != vl )
  {
    emit messageEmitted( tr( "无法分割：画布当前图层已切换" ), Qgis::MessageLevel::Warning );
    stopCapturing();
    return;
  }

  QgsProject *proj = vl->project() ? vl->project() : QgsProject::instance();
  const bool topo = proj && proj->topologicalEditing();
  QgsFeatureMap preAdded;
  QgsGeometryMap preChanged;
  if ( QgsVectorLayerEditBuffer *buf = vl->editBuffer() )
  {
    preAdded = buf->addedFeatures();
    preChanged = buf->changedGeometries();
  }

  vl->beginEditCommand( tr( "分割要素" ) );
  QgsPointSequence topoPoints;
  const Qgis::GeometryOperationResult res =
      vl->splitFeatures( ownedLine.get(), topoPoints, false, topo );
  if ( res != Qgis::GeometryOperationResult::Success )
  {
    vl->destroyEditCommand();
    const QString msg = ( res == Qgis::GeometryOperationResult::NothingHappened )
        ? tr( "分割线未穿过任何可分割要素" )
        : tr( "分割要素失败" );
    emit messageEmitted( msg, Qgis::MessageLevel::Warning );
    stopCapturing();
    return;
  }

  if ( QgsVectorLayerEditBuffer *buf = vl->editBuffer() )
  {
    const QgsGeometryMap afterChanged = buf->changedGeometries();
    for ( auto it = afterChanged.cbegin(); it != afterChanged.cend(); ++it )
    {
      if ( preChanged.contains( it.key() ) &&
           preChanged.value( it.key() ).equals( it.value() ) )
        continue;
      const QString err = QgisEditingService::geometryCommitError( it.value(), tr( "分割后的要素" ) );
      if ( !err.isEmpty() )
      {
        vl->destroyEditCommand();
        emit messageEmitted( err, Qgis::MessageLevel::Warning );
        stopCapturing();
        return;
      }
    }
    const QgsFeatureMap afterAdded = buf->addedFeatures();
    for ( auto it = afterAdded.cbegin(); it != afterAdded.cend(); ++it )
    {
      const bool existed = preAdded.contains( it.key() );
      if ( existed && preAdded.value( it.key() ).geometry().equals( it.value().geometry() ) )
        continue;
      const QString err = QgisEditingService::geometryCommitError(
          it.value().geometry(), existed ? tr( "分割后的要素" ) : tr( "分割新增的要素" ) );
      if ( !err.isEmpty() )
      {
        vl->destroyEditCommand();
        emit messageEmitted( err, Qgis::MessageLevel::Warning );
        stopCapturing();
        return;
      }
    }
  }

  vl->endEditCommand();
  ++mSplitCount;
  emit featureEdited( vl->id() );
  stopCapturing();
}

// ---------------------------------------------------------------------------
// PaleoRingTool
// ---------------------------------------------------------------------------

PaleoRingTool::PaleoRingTool( QgsMapCanvas *canvas,
                              QgsAdvancedDigitizingDockWidget *cadDock,
                              QgsVectorLayer *layer )
  : QgsMapToolCapture( canvas, CaptureHelpers::resolveCadDock( canvas, cadDock ), CapturePolygon )
  , mLayer( layer )
  , mBoundToLayer( layer != nullptr )
{
  setToolName( tr( "添加内环" ) );
  setCursor( QCursor( Qt::CrossCursor ) );
  setCurrentCaptureTechnique( Qgis::CaptureTechnique::StraightSegments );
  if ( layer )
  {
    connect( layer, &QObject::destroyed, this, [this] {
      mLayer = nullptr;
      if ( isActive() )
        stopCapturing();
    } );
  }
  if ( canvas )
  {
    // #1631：捕获按画布当前层 CRS 转坐标，中途换层即中止草图，避免跨 CRS 错位写入。
    connect( canvas, &QgsMapCanvas::currentLayerChanged, this, [this]( QgsMapLayer *current ) {
      if ( !isActive() )
        return;
      if ( ( mBoundToLayer && current != targetLayer() ) || ( !mBoundToLayer && size() > 0 ) )
      {
        stopCapturing();
        emit editAborted();
      }
    } );
  }
}

PaleoRingTool::~PaleoRingTool() = default;

void PaleoRingTool::activate()
{
  QgsMapToolCapture::activate();
  startCapturing();
}

void PaleoRingTool::deactivate()
{
  stopCapturing();
  QgsMapToolCapture::deactivate();
}

QgsVectorLayer *PaleoRingTool::targetLayer() const
{
  return resolvedTargetLayer( mLayer, mBoundToLayer, canvas() );
}

void PaleoRingTool::keyPressEvent( QKeyEvent *e )
{
  if ( e->key() == Qt::Key_Escape )
    emit editAborted();
  QgsMapToolCapture::keyPressEvent( e );
}

void PaleoRingTool::cadCanvasReleaseEvent( QgsMapMouseEvent *e )
{
  const bool cancelClick = e->button() == Qt::RightButton && size() < 3;
  QgsMapToolCapture::cadCanvasReleaseEvent( e );
  if ( cancelClick )
    emit editAborted();
}

void PaleoRingTool::polygonCaptured( const QgsCurvePolygon *polygon )
{
  if ( !polygon || polygon->isEmpty() || !polygon->exteriorRing() )
    return;

  QgsVectorLayer *vl = targetLayer();
  if ( !vl || !vl->isEditable() || vl->geometryType() != Qgis::GeometryType::Polygon )
  {
    emit messageEmitted( vl ? tr( "无法添加内环：%1 不可编辑或不是面图层" ).arg( vl->name() )
                            : tr( "无法添加内环：没有目标图层" ),
                         Qgis::MessageLevel::Warning );
    stopCapturing();
    return;
  }
  if ( canvas() && canvas()->currentLayer() != vl )
  {
    emit messageEmitted( tr( "无法添加内环：画布当前图层已切换" ), Qgis::MessageLevel::Warning );
    stopCapturing();
    return;
  }

  std::unique_ptr<QgsLineString> ringLine( polygon->exteriorRing()->curveToLine() );
  if ( !ringLine || ringLine->isEmpty() )
  {
    stopCapturing();
    return;
  }
  ringLine->close();

  auto candidatePoly = std::make_unique<QgsPolygon>();
  candidatePoly->setExteriorRing( ringLine->clone() );
  const QString candErr =
      QgisEditingService::geometryCommitError( QgsGeometry( candidatePoly.release() ),
                                               tr( "绘制的内环" ) );
  if ( !candErr.isEmpty() )
  {
    emit messageEmitted( candErr, Qgis::MessageLevel::Warning );
    stopCapturing();
    return;
  }

  QgsPointSequence ringPts;
  ringLine->points( ringPts );
  vl->beginEditCommand( tr( "添加内环" ) );
  QgsFeatureId affectedFid = FID_NULL;
  const Qgis::GeometryOperationResult res = vl->addRing( ringPts, &affectedFid );
  if ( res != Qgis::GeometryOperationResult::Success )
  {
    vl->destroyEditCommand();
    QString msg;
    switch ( res )
    {
      case Qgis::GeometryOperationResult::AddRingNotInExistingFeature:
        msg = tr( "内环必须完全位于已有面要素内部" );
        break;
      case Qgis::GeometryOperationResult::AddRingCrossesExistingRings:
        msg = tr( "内环与现有环相交，无法挖孔" );
        break;
      case Qgis::GeometryOperationResult::AddRingNotClosed:
        msg = tr( "内环未闭合" );
        break;
      case Qgis::GeometryOperationResult::AddRingNotValid:
        msg = tr( "内环几何无效" );
        break;
      default:
        msg = tr( "添加内环失败" );
        break;
    }
    emit messageEmitted( msg, Qgis::MessageLevel::Warning );
    stopCapturing();
    return;
  }

  if ( !FID_IS_NULL( affectedFid ) )
  {
    const QgsFeature updatedFeat = vl->getFeature( affectedFid );
    if ( updatedFeat.isValid() )
    {
      const QString err =
          QgisEditingService::geometryCommitError( updatedFeat.geometry(), tr( "挖孔后的要素" ) );
      if ( !err.isEmpty() )
      {
        vl->destroyEditCommand();
        emit messageEmitted( err, Qgis::MessageLevel::Warning );
        stopCapturing();
        return;
      }
    }
  }

  vl->endEditCommand();
  ++mRingCount;
  emit featureEdited( vl->id() );
  stopCapturing();
}

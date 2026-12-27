// 层：视图
#include "editingtools.h"
#include "../../qgis/mapfeaturepicker.h"
#include "../../qgis/qgiseditingservice.h"
#include "../maptools/capturehelpers.h"

#include <memory>

#include <QCursor>
#include <QDialog>
#include <QKeyEvent>

#include <qgsabstractgeometry.h>
#include <qgsadvanceddigitizingdockwidget.h>
#include <qgsattributedialog.h>
#include <qgsfeature.h>
#include <qgsgeometry.h>
#include <qgsmapcanvas.h>
#include <qgsmapmouseevent.h>
#include <qgsmaptoolshaperegistry.h>
#include <qgsproject.h>
#include <qgsvectorlayer.h>
#include <qgsvectorlayerutils.h>
#include <qgswkbtypes.h>

namespace {

QgsVectorLayer *resolvedTargetLayer( const QPointer<QgsVectorLayer> &bound,
                                     bool boundToLayer,
                                     QgsMapCanvas *canvas )
{
  if ( boundToLayer )
    return bound.data();
  return canvas ? qobject_cast<QgsVectorLayer *>( canvas->currentLayer() ) : nullptr;
}

QgsGeometry flattenIfNeeded( const QgsVectorLayer *vl, QgsGeometry geometry )
{
  if ( !vl || geometry.isNull() )
    return geometry;
  if ( !QgsWkbTypes::isCurvedType( vl->wkbType() ) && QgsWkbTypes::isCurvedType( geometry.wkbType() ) )
  {
    if ( const QgsAbstractGeometry *abs = geometry.constGet() )
      return QgsGeometry( abs->segmentize() );
  }
  return geometry;
}

} // namespace

// ---------------------------------------------------------------------------
// PaleoAddFeatureTool (rebased on QgsMapToolDigitizeFeature)
// ---------------------------------------------------------------------------

PaleoAddFeatureTool::PaleoAddFeatureTool( QgsMapCanvas *canvas,
    QgsAdvancedDigitizingDockWidget *cadDock,
    QgsMapToolCapture::CaptureMode mode,
    QgsVectorLayer *layer )
  : QgsMapToolDigitizeFeature( canvas, CaptureHelpers::resolveCadDock( canvas, cadDock ), mode )
  , mLayer( layer )
  , mBoundToLayer( layer != nullptr )
{
  setToolName( tr( "添加要素" ) );
  setCursor( QCursor( Qt::CrossCursor ) );
  setCurrentCaptureTechnique( Qgis::CaptureTechnique::StraightSegments );
  if ( layer )
  {
    setCheckGeometryType( true );
    setLayer( layer );
    connect( layer, &QObject::destroyed, this, [this] {
      mLayer = nullptr;
      setLayer( nullptr );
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
  else
  {
    setCheckGeometryType( true );
  }

  connect( this, &QgsMapToolDigitizeFeature::digitizingCompleted,
           this, &PaleoAddFeatureTool::onDigitizingCompleted );
  connect( this, &QgsMapToolDigitizeFeature::digitizingCanceled, this, [this] {
    if ( QgsVectorLayer *vl = targetLayer(); vl && vl->isEditable() )
      emit editAborted();
  } );
}

PaleoAddFeatureTool::~PaleoAddFeatureTool() = default;

void PaleoAddFeatureTool::activate()
{
  QgsMapToolDigitizeFeature::activate();
  if ( mTechnique == Qgis::CaptureTechnique::Shape && mShapeMeta )
  {
    setCurrentCaptureTechnique( mTechnique );
    setCurrentShapeMapTool( mShapeMeta );
  }
  else
  {
    setCurrentCaptureTechnique( mTechnique );
  }
}

void PaleoAddFeatureTool::deactivate()
{
  stopCapturing();
  QgsMapToolDigitizeFeature::deactivate();
}

QgsVectorLayer *PaleoAddFeatureTool::targetLayer() const
{
  return resolvedTargetLayer( mLayer, mBoundToLayer, canvas() );
}

void PaleoAddFeatureTool::applyCaptureTechnique( Qgis::CaptureTechnique technique,
                                                 const QgsMapToolShapeMetadata *shapeMeta )
{
  mTechnique = technique;
  mShapeMeta = ( technique == Qgis::CaptureTechnique::Shape ) ? shapeMeta : nullptr;
  setCurrentCaptureTechnique( mTechnique );
  if ( mTechnique == Qgis::CaptureTechnique::Shape && mShapeMeta )
    setCurrentShapeMapTool( mShapeMeta );
}

void PaleoAddFeatureTool::setOpenFormAfterDigitizing( bool enabled )
{
  mOpenFormAfterDigitizing = enabled;
}

void PaleoAddFeatureTool::setAttributeFormHandler( AttributeFormHandler handler )
{
  mAttributeFormHandler = std::move( handler );
}

void PaleoAddFeatureTool::setCommitGuard( CommitGuard guard )
{
  mCommitGuard = std::move( guard );
}

void PaleoAddFeatureTool::keyPressEvent( QKeyEvent *e )
{
  const bool wasCapturing = isCapturing();
  if ( e->key() == Qt::Key_Escape && !wasCapturing )
  {
    emit editAborted();
    e->accept();
    return;
  }
  QgsMapToolDigitizeFeature::keyPressEvent( e );
}

void PaleoAddFeatureTool::cadCanvasReleaseEvent( QgsMapMouseEvent *e )
{
  const CaptureMode m = mode();
  const int threshold = m == CaptureLine ? 2 : ( m == CapturePolygon ? 3 : 0 );
  const bool cancelClick = e->button() == Qt::RightButton &&
                           mTechnique != Qgis::CaptureTechnique::Shape &&
                           threshold > 0 && size() < threshold;
  QgsMapToolDigitizeFeature::cadCanvasReleaseEvent( e );
  if ( cancelClick && targetLayer() && targetLayer()->isEditable() )
    emit editAborted();
}

void PaleoAddFeatureTool::onDigitizingCompleted( const QgsFeature &digitizedFeature )
{
  QgsVectorLayer *vl = targetLayer();
  if ( !vl || !vl->isEditable() )
  {
    const QString msg = vl ? tr( "无法添加要素：%1 不在编辑状态" ).arg( vl->name() )
                           : tr( "无法添加要素：没有目标图层" );
    emit messageEmitted( msg, Qgis::MessageLevel::Warning );
    emit commitRefused( msg );
    return;
  }
  if ( canvas() && canvas()->currentLayer() != vl )
  {
    const QString msg = tr( "无法添加要素：画布当前图层已切换" );
    emit messageEmitted( msg, Qgis::MessageLevel::Warning );
    emit commitRefused( msg );
    return;
  }
  QString guardReason;
  if ( mCommitGuard && !mCommitGuard( &guardReason ) )
  {
    if ( !guardReason.isEmpty() )
    {
      emit messageEmitted( guardReason, Qgis::MessageLevel::Warning );
      emit commitRefused( guardReason );
    }
    return;
  }

  QgsGeometry geometry = flattenIfNeeded( vl, digitizedFeature.geometry() );
  if ( geometry.isNull() || geometry.isEmpty() )
  {
    const QString msg = tr( "绘制的要素几何为空，未添加要素" );
    emit messageEmitted( msg, Qgis::MessageLevel::Warning );
    emit commitRefused( msg );
    return;
  }

  QgsProject *proj = vl->project() ? vl->project() : QgsProject::instance();
  const QString avoidErr = QgisEditingService::applyAvoidIntersections( proj, vl, &geometry );
  if ( !avoidErr.isEmpty() )
  {
    emit messageEmitted( avoidErr, Qgis::MessageLevel::Warning );
    emit commitRefused( avoidErr );
    return;
  }

  const QString geomErr = QgisEditingService::geometryCommitError( geometry, tr( "绘制的要素" ) );
  if ( !geomErr.isEmpty() )
  {
    emit messageEmitted( geomErr, Qgis::MessageLevel::Warning );
    emit commitRefused( geomErr );
    return;
  }

  QgsFeature feature = QgsVectorLayerUtils::createFeature( vl, geometry );
  if ( mOpenFormAfterDigitizing && vl->fields().count() > 0 )
  {
    bool accepted = false;
    if ( mAttributeFormHandler )
    {
      accepted = mAttributeFormHandler( vl, feature );
    }
    else
    {
      QgsAttributeDialog dlg( vl, &feature, false, canvas(), true );
      dlg.setMode( QgsAttributeEditorContext::AddFeatureMode );
      accepted = ( dlg.exec() == QDialog::Accepted );
    }
    if ( !accepted )
    {
      emit editAborted();
      return;
    }
  }

  vl->beginEditCommand( tr( "添加要素" ) );
  if ( vl->addFeature( feature ) )
  {
    vl->endEditCommand();
    ++mCommittedCount;
    if ( canvas() )
      canvas()->refresh();
    emit featureEdited( vl->id() );
    return;
  }
  vl->destroyEditCommand();
  const QString msg = tr( "无法添加要素：%1 未接受该几何" ).arg( vl->name() );
  emit messageEmitted( msg, Qgis::MessageLevel::Warning );
  emit commitRefused( msg );
}

// ---------------------------------------------------------------------------
// PaleoDeleteFeatureTool
// ---------------------------------------------------------------------------

PaleoDeleteFeatureTool::PaleoDeleteFeatureTool( QgsMapCanvas *canvas, QgsVectorLayer *layer )
  : QgsMapToolEdit( canvas )
  , mLayer( layer )
  , mBoundToLayer( layer != nullptr )
  , mPicker( std::make_unique<MapFeaturePicker>( canvas, this ) )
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

void PaleoDeleteFeatureTool::canvasMoveEvent( QgsMapMouseEvent *event )
{
  mPicker->hover( targetLayer(), event->pixelPoint() );
}

QgsVectorLayer *PaleoDeleteFeatureTool::targetLayer() const
{
  return resolvedTargetLayer( mLayer, mBoundToLayer, canvas() );
}

void PaleoDeleteFeatureTool::canvasReleaseEvent( QgsMapMouseEvent *e )
{
  QgsMapToolEdit::canvasReleaseEvent( e );
  if ( e->button() != Qt::LeftButton )
    return;

  QgsVectorLayer *vl = targetLayer();
  if ( !vl || !vl->isEditable() )
  {
    emit messageEmitted( vl ? tr( "无法删除要素：%1 不在编辑状态" ).arg( vl->name() )
                            : tr( "无法删除要素：没有目标图层" ),
                         Qgis::MessageLevel::Warning );
    return;
  }

  const auto result = mPicker->choose( vl, e->pixelPoint(), true, [this, vl]( qint64 id ) {
    vl->beginEditCommand( tr( "删除要素" ) );
    if ( !vl->deleteFeature( id ) )
    {
      vl->destroyEditCommand();
      emit messageEmitted( tr( "删除要素失败" ), Qgis::MessageLevel::Warning );
      return;
    }
    vl->endEditCommand();
    ++mDeletedCount;
    emit featureEdited( vl->id() );
    emit messageEmitted( tr( "已删除 %1 个要素" ).arg( 1 ), Qgis::MessageLevel::Info );
  } );
  if ( result == MapFeaturePicker::Result::Empty )
    emit messageEmitted( tr( "点击位置没有可删除的要素" ), Qgis::MessageLevel::Warning );
  else if ( result == MapFeaturePicker::Result::Failed && canvas() && canvas()->currentLayer() != vl )
    emit messageEmitted( tr( "无法删除要素：画布当前图层已切换" ), Qgis::MessageLevel::Warning );
}

void PaleoDeleteFeatureTool::keyPressEvent( QKeyEvent *e )
{
  if ( e->key() == Qt::Key_Escape )
    emit editAborted();
  QgsMapToolEdit::keyPressEvent( e );
}

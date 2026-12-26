// 层：视图
#include "typedconstraintdrawcontroller.h"
#include "notifications/paleonotify.h"

#include "../qgis/qgiscanvascontroller.h"
#include "../qgis/constraintcrs.h"
#include "../workflow/workflows.h"
#include "../metadata/paleoprojectstore.h"
#include "maptools/paleomaptools.h"
#include "maptools/paleoshapetools.h"

#include <qgsadvanceddigitizingdockwidget.h>
#include <qgsmapcanvas.h>

// 层：视图
// m2(B) 三入口（物源线/展布线/控制点）——结构镜像 ConstraintDrawController
// （§42），差异仅在提交：type 列写地质类型词表而不是 shape。

TypedConstraintDrawController::TypedConstraintDrawController( QgisCanvasController *canvasCtl,
                                                              ConstraintWorkflow *wf,
                                                              QObject *parent )
  : QObject( parent )
  , m_canvasCtl( canvasCtl )
  , m_wf( wf )
{
}

void TypedConstraintDrawController::shareCadDock( QgsAdvancedDigitizingDockWidget *dock )
{
  if ( m_ownCadDock && m_cadDock && m_cadDock != dock )
    m_cadDock->deleteLater(); // 换共享 dock，弃自建
  m_ownCadDock = false;
  m_cadDock = dock;
}

void TypedConstraintDrawController::startCapture( const QString &horizon, const QString &shape,
                                                  const QString &constraintType, int faciesCode, const QVariantMap &lineParams )
{
  if ( m_tool )
    teardown(); // replace any live capture; the owner clicked a new entry

  if ( horizon.isEmpty() )
  {
    emit captureFailed( tr( "没有活动层位——无法绘制类型化约束" ) );
    return;
  }
  if ( !m_canvasCtl || !m_wf )
  {
    emit captureFailed( tr( "类型化约束绘制尚未完成接线" ) );
    return;
  }
  if ( constraintType.isEmpty() )
  {
    emit captureFailed( tr( "类型化约束需要一个约束类型" ) );
    return;
  }

  if (auto *store = m_wf->projectStore(); store && store->isReadOnly())
  {
    emit captureFailed(tr("工程为只读，不能绘制约束"));
    return;
  }
  QgsMapCanvas *canvas = m_canvasCtl->canvas();
  if ( !m_cadDock )
  {
    m_cadDock = new QgsAdvancedDigitizingDockWidget( canvas, canvas );
    m_ownCadDock = true;
  }

  if ( shape == QLatin1String( "line" ) )
    m_tool = new PaleoDrawConstraintTool( canvas, m_cadDock );
  else if ( shape == QLatin1String( "point" ) )
    m_tool = new PaleoDrawPointTool( canvas, m_cadDock );
  else
  {
    emit captureFailed( tr( "不支持的类型化约束形状「%1」" ).arg( shape ) );
    return;
  }

  m_horizon = horizon;
  m_shape = shape;
  m_constraintType = constraintType;
  m_faciesCode = faciesCode;
  m_lineParams = lineParams;

  connect( m_tool, SIGNAL( constraintDrawn( QString ) ),
           this, SLOT( onDrawn( QString ) ) );
  connect( m_tool, SIGNAL( drawAborted() ),
           this, SLOT( onAborted() ) );

  // #1102：外部换工具时经 mapToolSet 的 oldTool 认出本工具被卸，走 onAborted
  // 收尾；否则 m_tool 陈旧，teardown 会把画布上的外来工具 unset 掉。
  disconnect( m_toolWatch );
  m_toolWatch = connect( canvas, &QgsMapCanvas::mapToolSet, this,
                         [this]( QgsMapTool *newTool, QgsMapTool *oldTool ) {
                           if ( oldTool == m_tool && newTool != m_tool )
                             onAborted();
                         } );

  m_canvasCtl->setMapTool( m_tool );
}

void TypedConstraintDrawController::cancel()
{
  if ( m_tool )
    teardown();
  emit captureCancelled();
}

void TypedConstraintDrawController::onDrawn( const QString &wkt )
{
  // 提交时 type 列落地质类型（物源线/展布线/控制点），facies code 与 horizon
  // 语义同通用约束。同 layerId 声明（constraints.<horizon>）照用。
  QString err;
  QString constraintId;
  // P1-C：工具输出画布 CRS 坐标；入库前显式变换到约束库 CRS（本地工程
  // 网格），配准工程走工程转换上下文里的显式坐标操作。失败如实报错不入库。
  QString storeWkt;
  QgsMapCanvas *canvas = m_canvasCtl ? m_canvasCtl->canvas() : nullptr;
  if ( !paleo::constraintcrs::toStoreWkt(
           wkt, canvas ? canvas->mapSettings().destinationCrs() : QgsCoordinateReferenceSystem(),
           canvas ? canvas->mapSettings().transformContext() : QgsCoordinateTransformContext(), &storeWkt,
           &err ) )
  {
    teardown();
    emit captureFailed( err );
    return;
  }
  const bool ok = m_wf->drawConstraint( m_horizon, storeWkt, m_constraintType, m_faciesCode,
                                       &err, &constraintId, m_lineParams );
  const QString horizon = m_horizon;
  const QString type = m_constraintType;
  teardown();
  if ( ok )
  {
    // #742：已落盘但图层没加载。不得 emit captureFinished——那条信号会让
    // 主窗口把约束显示到地图上，用户会以为绘制已经落到图上。
    if ( !err.isEmpty() )
    {
      PaleoNotify::warning( m_canvasCtl ? m_canvasCtl->canvasIfCreated() : nullptr,
                            tr( "类型化约束未显示到地图" ), err );
      return;
    }
    emit captureFinished( horizon, type, constraintId );
  }
  else
    emit captureFailed( err.isEmpty() ? tr( "类型化约束提交失败" ) : err );
}

void TypedConstraintDrawController::onAborted()
{
  teardown();
  emit captureCancelled();
}

void TypedConstraintDrawController::teardown()
{
  if ( !m_tool )
    return;
  QgsMapTool *tool = m_tool;
  m_tool = nullptr;
  m_horizon.clear();
  m_shape.clear();
  m_constraintType.clear();
  m_faciesCode = -1;
  m_lineParams.clear();
  disconnect( m_toolWatch );
  // 只在画布当前工具仍是本控制器的工具时才 unset——已被外部换走时不得踢用户工具（#1102）。
  if ( m_canvasCtl && m_canvasCtl->activeTool() == tool )
    m_canvasCtl->setMapTool( nullptr );
  tool->deleteLater();
}

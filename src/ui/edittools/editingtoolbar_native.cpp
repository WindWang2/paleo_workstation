// 层：视图
#include "editingtoolbar.h"
#include "editingtools.h"

#include "../../qgis/editgesturejournal.h"
#include "../../qgis/faciespartitioneditor.h"
#include "../../qgis/nativeeditinghost.h"
#include "../../qgis/nativeedittools.h"
#include "../../qgis/qgiseditingservice.h"
#include "../paleoicons.h"
#include "../shortcuts/shortcutcatalog.h"

#include <QAction>
#include <QActionGroup>
#include <QMenu>
#include <QSignalBlocker>
#include <QStatusBar>
#include <QToolBar>
#include <QToolButton>
#include <QVariant>

#include <qgsadvanceddigitizingdockwidget.h>
#include <qgsclipboard.h>
#include <qgsgui.h>
#include <qgsmapcanvas.h>
#include <qgsmaptoolshaperegistry.h>
#include <qgsproject.h>
#include <qgsvectorlayer.h>
#include "vertextool/qgsvertexeditor.h"

namespace
{
using paleo::nativeedit::Operation;
using paleo::nativeedit::Tool;

void gateWithReason( QAction *action, const QString &reason )
{
  if ( !action )
    return;
  const QString base = action->property( "hint" ).toString();
  action->setEnabled( reason.isEmpty() );
  action->setToolTip( reason.isEmpty() ? base
                                       : ( base.isEmpty() ? reason
                                                          : QObject::tr( "%1（不可用：%2）" ).arg( base, reason ) ) );
  action->setStatusTip( action->toolTip() );
}
} // namespace

QgsAdvancedDigitizingDockWidget *PaleoEditingToolbar::cadDock() const
{
  auto *self = const_cast<PaleoEditingToolbar *>( this );
  if ( !self->mCadDock )
  {
    self->mCadDock = new QgsAdvancedDigitizingDockWidget( self->mCanvas, self->mCanvas );
    self->mCadDock->setObjectName( QStringLiteral( "paleo-editing-cad-dock" ) );
    self->mCadDock->hide();
  }
  self->syncDockToggles();
  return self->mCadDock;
}

QgsVertexEditor *PaleoEditingToolbar::vertexEditorDock() const
{
  auto *self = const_cast<PaleoEditingToolbar *>( this );
  QgsVertexEditor *dock = self->mNativeHost ? self->mNativeHost->vertexEditorDock() : nullptr;
  if ( dock && !self->mVertexDockSignalsWired && self->mActionVertexEditorPanel )
  {
    self->mVertexDockSignalsWired = true;
    connect( dock, &QDockWidget::visibilityChanged, self, [self]( bool vis ) {
      const QSignalBlocker block( self->mActionVertexEditorPanel );
      self->mActionVertexEditorPanel->setChecked( vis );
    } );
    connect( dock, &QgsDockWidget::closedStateChanged, self, [self]( bool wasClosed ) {
      const QSignalBlocker block( self->mActionVertexEditorPanel );
      self->mActionVertexEditorPanel->setChecked( !wasClosed );
    } );
  }
  return dock;
}

QWidget *PaleoEditingToolbar::cadDockWidget() const
{
  return cadDock();
}

QWidget *PaleoEditingToolbar::vertexEditorWidget() const
{
  return vertexEditorDock();
}

QWidget *PaleoEditingToolbar::userInputBar() const
{
  return mNativeHost ? mNativeHost->userInputBar() : nullptr;
}

void PaleoEditingToolbar::initNativeHost()
{
  paleo::nativeedit::registerShapeTools();
  mNativeHost = std::make_unique<QgisNativeEditingHost>( mCanvas, cadDock(), nullptr );
  mNativeHost->setCrossLayerEnabled( [this] {
    return mActionTopological && mActionTopological->isChecked() &&
           mActionCrossLayerTopo && mActionCrossLayerTopo->isChecked();
  } );
  connect( mNativeHost.get(), &QgisNativeEditingHost::messagePushed, this,
           [this]( const QString &, const QString &text, int level ) {
             if ( level == static_cast<int>( Qgis::MessageLevel::Warning ) ||
                  level == static_cast<int>( Qgis::MessageLevel::Critical ) )
               emit editRefused( text );
             else if ( mUndoStatus )
               mUndoStatus->showMessage( text, 4000 );
           } );
  if ( QgsClipboard *clip = mNativeHost->clipboard() )
    connect( clip, &QgsClipboard::changed, this, &PaleoEditingToolbar::updateActionStates );

  mJournal = std::make_unique<QgisEditGestureJournal>( nullptr );
  mJournal->setGuard( []( QgsVectorLayer *vl ) -> QString {
    if ( vl && FaciesPartitionEditor::isPartition( vl ) )
    {
      QString err;
      if ( !FaciesPartitionEditor::validate( vl, &err ) )
        return err;
    }
    return QString();
  } );
  connect( mJournal.get(), &QgisEditGestureJournal::gestureRejected, this,
           [this]( const QString &reason ) {
             emit editRefused( reason );
             if ( mCanvas )
               mCanvas->refresh();
             updateStateLabel();
             refreshUndoActions();
             updateActionStates();
           } );
  connect( mJournal.get(), &QgisEditGestureJournal::gestureCommitted, this,
           [this]( const QStringList &layerIds, const QString & ) {
             for ( const QString &id : layerIds )
               emit featureEdited( id );
             updateStateLabel();
             refreshUndoActions();
             updateActionStates();
           } );
}

void PaleoEditingToolbar::buildCaptureTechniqueMenu( QMenu *addMenu )
{
  addMenu->addSeparator();
  mCaptureTechniqueMenu = addMenu->addMenu( PaleoIcons::qgisTheme( QStringLiteral( "mActionDigitizeWithSegment.svg" ) ),
                                            tr( "绘制方式" ) );
  mCaptureTechniqueMenu->setToolTipsVisible( true );
  mTechniqueGroup = new QActionGroup( this );
  mTechniqueGroup->setExclusive( true );

  auto addTech = [this]( const QString &objName, const QString &text, const QString &hint,
                         const QString &icon, Qgis::CaptureTechnique tech ) {
    auto *a = new QAction( PaleoIcons::qgisTheme( icon ), text, this );
    a->setObjectName( objName );
    a->setProperty( "hint", hint );
    a->setToolTip( hint );
    a->setCheckable( true );
    a->setData( static_cast<int>( tech ) );
    mCaptureTechniqueMenu->addAction( a );
    mTechniqueGroup->addAction( a );
    auto apply = [this, tech] {
      mConfiguredTechnique = static_cast<int>( tech );
      if ( tech != Qgis::CaptureTechnique::Shape )
        mConfiguredShape = nullptr;
      applyTechniqueToActiveTool();
    };
    connect( a, &QAction::triggered, this, apply );
    connect( a, &QAction::toggled, this, [apply]( bool on ) {
      if ( on )
        apply();
    } );
    return a;
  };

  mActionTechStraight = addTech( QStringLiteral( "actionCaptureStraight" ), tr( "直线" ),
                                 tr( "使用直线段逐点绘制" ), QStringLiteral( "mActionDigitizeWithSegment.svg" ),
                                 Qgis::CaptureTechnique::StraightSegments );
  mActionTechStraight->setChecked( true );
  mActionTechCircular = addTech( QStringLiteral( "actionCaptureCircular" ), tr( "圆弧" ),
                                 tr( "使用圆弧弦段绘制曲线" ), QStringLiteral( "mActionDigitizeWithCurve.svg" ),
                                 Qgis::CaptureTechnique::CircularString );
  mActionTechStreaming = addTech( QStringLiteral( "actionCaptureStreaming" ), tr( "流式" ),
                                  tr( "移动鼠标连续采样节点" ), QStringLiteral( "mActionStreamingDigitize.svg" ),
                                  Qgis::CaptureTechnique::Streaming );
  mActionTechBezier = addTech( QStringLiteral( "actionCaptureBezier" ), tr( "贝塞尔" ),
                               tr( "使用锚点与切线手柄绘制贝塞尔曲线" ), QStringLiteral( "mActionDigitizeWithBezier.svg" ),
                               Qgis::CaptureTechnique::PolyBezier );
  mActionTechNurbs = addTech( QStringLiteral( "actionCaptureNurbs" ), tr( "NURBS" ),
                              tr( "使用控制点绘制 NURBS 曲线" ), QStringLiteral( "mActionDigitizeWithNURBS.svg" ),
                              Qgis::CaptureTechnique::NurbsCurve );

  mActionTechShape = new QAction( PaleoIcons::qgisTheme( QStringLiteral( "mActionDigitizeShape.svg" ) ),
                                  tr( "形状" ), this );
  mActionTechShape->setObjectName( QStringLiteral( "actionCaptureShape" ) );
  mActionTechShape->setProperty( "hint", tr( "使用圆、椭圆、矩形或正多边形等参数化形状绘制" ) );
  mActionTechShape->setToolTip( mActionTechShape->property( "hint" ).toString() );
  mShapeMenu = mCaptureTechniqueMenu->addMenu( mActionTechShape->icon(), tr( "形状" ) );
  mShapeMenu->setObjectName( QStringLiteral( "captureShapeMenu" ) );
  mShapeMenu->setToolTipsVisible( true );
  mActionTechShape->setMenu( mShapeMenu );
  connect( mActionTechShape, &QAction::triggered, this, [this] {
    if ( mShapeMenu && !mShapeMenu->actions().isEmpty() )
      mShapeMenu->actions().first()->trigger();
  } );
  populateShapeMenu();

  addMenu->addSeparator();
  mActionOpenFormAfterAdd = addMenu->addAction( PaleoIcons::qgisTheme( QStringLiteral( "mIconFormSelect.svg" ) ),
                                                tr( "绘制后填写属性" ) );
  mActionOpenFormAfterAdd->setObjectName( QStringLiteral( "actionOpenFormAfterAdd" ) );
  mActionOpenFormAfterAdd->setCheckable( true );
  mActionOpenFormAfterAdd->setChecked( false );
  mActionOpenFormAfterAdd->setProperty( "hint", tr( "完成几何绘制后弹出属性表单填写属性" ) );
  mActionOpenFormAfterAdd->setToolTip( mActionOpenFormAfterAdd->property( "hint" ).toString() );
  connect( mActionOpenFormAfterAdd, &QAction::toggled, this, [this]( bool on ) {
    if ( auto *add = qobject_cast<PaleoAddFeatureTool *>( mActiveEditTool.data() ) )
      add->setOpenFormAfterDigitizing( on );
  } );
}

void PaleoEditingToolbar::populateShapeMenu()
{
  if ( !mShapeMenu )
    return;
  mShapeMenu->clear();
  QgsMapToolShapeRegistry *reg = QgsGui::mapToolShapeRegistry();
  if ( !reg )
    return;
  for ( QgsMapToolShapeMetadata *meta : reg->mapToolMetadatas() )
  {
    if ( !meta )
      continue;
    QAction *a = mShapeMenu->addAction( meta->icon(), meta->name() );
    a->setCheckable( true );
    a->setData( meta->id() );
    a->setProperty( "paleoCommandId", QStringLiteral( "edit.capture.shape" ) );
    a->setToolTip( meta->name() );
    mTechniqueGroup->addAction( a );
    connect( a, &QAction::triggered, this, [this, meta] {
      mConfiguredTechnique = static_cast<int>( Qgis::CaptureTechnique::Shape );
      mConfiguredShape = meta;
      applyTechniqueToActiveTool();
    } );
  }
}

bool PaleoEditingToolbar::triggerShapeById( const QString &shapeId )
{
  if ( !mShapeMenu )
    return false;
  for ( QAction *a : mShapeMenu->actions() )
  {
    if ( a->data().toString() == shapeId )
    {
      a->trigger();
      return true;
    }
  }
  return false;
}

void PaleoEditingToolbar::applyTechniqueToActiveTool()
{
  auto *add = qobject_cast<PaleoAddFeatureTool *>( mActiveEditTool.data() );
  if ( !add || add->mode() == QgsMapToolCapture::CapturePoint )
    return;
  add->applyCaptureTechnique( static_cast<Qgis::CaptureTechnique>( mConfiguredTechnique ), mConfiguredShape );
}

void PaleoEditingToolbar::buildNativeEditingMenus()
{
  auto makeCheck = [this]( const QString &name, const QString &text, const QString &hint, const QString &icon ) {
    auto *a = new QAction( PaleoIcons::qgisTheme( icon ), text, this );
    a->setObjectName( name );
    a->setProperty( "hint", hint );
    a->setToolTip( hint );
    a->setCheckable( true );
    return a;
  };
  auto makePlain = [this]( const QString &name, const QString &text, const QString &hint, const QString &icon ) {
    auto *a = new QAction( PaleoIcons::qgisTheme( icon ), text, this );
    a->setObjectName( name );
    a->setProperty( "hint", hint );
    a->setToolTip( hint );
    return a;
  };

  mActionVertexAllLayers = makeCheck( QStringLiteral( "actionVertexAllLayers" ), tr( "节点（所有图层）" ),
                                      tr( "同时编辑所有可编辑图层的节点" ), QStringLiteral( "mActionVertexTool.svg" ) );
  mActionVertexEditorPanel = makeCheck( QStringLiteral( "actionVertexEditorPanel" ), tr( "节点表" ),
                                        tr( "显示或隐藏右侧节点坐标表" ), QStringLiteral( "mIconVertexCoordinates.svg" ) );
  mActionCopyMove = makeCheck( QStringLiteral( "actionCopyMoveFeature" ), tr( "复制并移动要素" ),
                               tr( "拖动生成副本并移动到目标位置" ), QStringLiteral( "mActionMoveFeatureCopy.svg" ) );
  mActionSplitParts = makeCheck( QStringLiteral( "actionSplitParts" ), tr( "分割部件" ),
                                 tr( "画线将多部件要素切分为多个部件" ), QStringLiteral( "mActionSplitParts.svg" ) );
  mActionMergeFeatures = makePlain( QStringLiteral( "actionMergeFeatures" ), tr( "合并所选要素" ),
                                    tr( "将所选要素的几何合并为一个要素" ), QStringLiteral( "mActionMergeFeatures.svg" ) );
  mActionMergeAttributes = makePlain( QStringLiteral( "actionMergeAttributes" ), tr( "合并所选要素属性" ),
                                      tr( "统一所选要素的属性值（保留各自几何）" ), QStringLiteral( "mActionMergeFeatureAttributes.svg" ) );

  mActionRotate = makeCheck( QStringLiteral( "actionRotateFeature" ), tr( "旋转要素" ),
                             tr( "绕基准点旋转所选要素" ), QStringLiteral( "mActionRotateFeature.svg" ) );
  mActionScale = makeCheck( QStringLiteral( "actionScaleFeature" ), tr( "缩放要素" ),
                            tr( "绕基准点缩放所选要素" ), QStringLiteral( "mActionScaleFeature.svg" ) );
  mActionSimplify = makeCheck( QStringLiteral( "actionSimplifyFeature" ), tr( "简化要素" ),
                               tr( "拖动或框选简化要素几何" ), QStringLiteral( "mActionSimplify.svg" ) );
  mActionOffsetCurve = makeCheck( QStringLiteral( "actionOffsetCurve" ), tr( "偏移曲线" ),
                                  tr( "将线要素或面边界按偏移量平移" ), QStringLiteral( "mActionOffsetCurve.svg" ) );
  mActionReverseLine = makeCheck( QStringLiteral( "actionReverseLine" ), tr( "反转线方向" ),
                                  tr( "点击线要素反转其节点顺序" ), QStringLiteral( "mActionReverseLine.svg" ) );
  mActionTrimExtend = makeCheck( QStringLiteral( "actionTrimExtendFeature" ), tr( "修剪/延伸要素" ),
                                 tr( "将线或面边界修剪/延伸到目标线段" ), QStringLiteral( "mActionTrimExtendFeature.svg" ) );
  mActionFillRing = makeCheck( QStringLiteral( "actionFillRing" ), tr( "填充环" ),
                               tr( "在面要素内绘制新环并自动填充为新面" ), QStringLiteral( "mActionFillRing.svg" ) );
  mActionDeleteRing = makeCheck( QStringLiteral( "actionDeleteRing" ), tr( "删除环" ),
                                 tr( "点击面要素内环将其删除" ), QStringLiteral( "mActionDeleteRing.svg" ) );
  mActionAddPart = makeCheck( QStringLiteral( "actionAddPart" ), tr( "添加部件" ),
                              tr( "为当前选中的多部件要素追加新部件" ), QStringLiteral( "mActionAddPart.svg" ) );
  mActionDeletePart = makeCheck( QStringLiteral( "actionDeletePart" ), tr( "删除部件" ),
                                 tr( "点击多部件要素的某个部件将其删除" ), QStringLiteral( "mActionDeletePart.svg" ) );

  mActionCutFeatures = makePlain( QStringLiteral( "actionCutFeatures" ), tr( "剪切要素" ),
                                  tr( "剪切所选要素到剪贴板" ), QStringLiteral( "mActionEditCut.svg" ) );
  mActionCopyFeatures = makePlain( QStringLiteral( "actionCopyFeatures" ), tr( "复制要素" ),
                                   tr( "复制所选要素到剪贴板" ), QStringLiteral( "mActionEditCopy.svg" ) );
  mActionPasteFeatures = makePlain( QStringLiteral( "actionPasteFeatures" ), tr( "粘贴要素" ),
                                    tr( "将剪贴板中的要素粘贴到当前图层" ), QStringLiteral( "mActionEditPaste.svg" ) );
  mActionCad = makeCheck( QStringLiteral( "actionCadDock" ), tr( "CAD" ),
                          tr( "打开/关闭高级数字化 (CAD) 面板 (F4)" ), QStringLiteral( "cadtools/cad.svg" ) );
  mToolBar->addAction( mActionCad );
}

void PaleoEditingToolbar::wireNativeActions()
{
  connect( mActionMergeFeatures, &QAction::triggered, this, [this] { runNativeOperation( Operation::MergeFeatures ); } );
  connect( mActionMergeAttributes, &QAction::triggered, this, [this] { runNativeOperation( Operation::MergeAttributes ); } );
  connect( mActionCutFeatures, &QAction::triggered, this, [this] { runNativeOperation( Operation::Cut ); } );
  connect( mActionCopyFeatures, &QAction::triggered, this, [this] { runNativeOperation( Operation::Copy ); } );
  connect( mActionPasteFeatures, &QAction::triggered, this, [this] { runNativeOperation( Operation::Paste ); } );

  connect( mActionCad, &QAction::toggled, this, [this]( bool on ) {
    QgsAdvancedDigitizingDockWidget *dock = cadDock();
    if ( !dock )
      return;
    dock->setUserVisible( on );
    if ( dock->isHidden() == on )
      dock->setVisible( on );
  } );
  paleo::shortcuts::bindAction( QStringLiteral( "map.edit.cad" ), mActionCad );
  connect( mActionVertexEditorPanel, &QAction::toggled, this, [this]( bool on ) {
    QgsVertexEditor *dock = vertexEditorDock();
    if ( !dock )
      return;
    dock->setUserVisible( on );
    if ( dock->isHidden() == on )
      dock->setVisible( on );
  } );
  syncDockToggles();
}

void PaleoEditingToolbar::syncDockToggles()
{
  if ( mCadDock && !mDockSignalsWired && mActionCad )
  {
    mDockSignalsWired = true;
    connect( mCadDock, &QDockWidget::visibilityChanged, this, [this]( bool vis ) {
      const QSignalBlocker block( mActionCad );
      mActionCad->setChecked( vis );
    } );
    connect( mCadDock, &QgsDockWidget::closedStateChanged, this, [this]( bool wasClosed ) {
      const QSignalBlocker block( mActionCad );
      mActionCad->setChecked( !wasClosed );
    } );
  }
}

QList<QAction *> PaleoEditingToolbar::allCheckableToolActions() const
{
  return { mActionSelect, mActionAddPoint, mActionAddLine, mActionAddPolygon,
           mActionVertexEdit, mActionVertexAllLayers, mActionMove, mActionCopyMove,
           mActionDeleteFeatures, mActionSplitFeature, mActionSplitParts,
           mActionRotate, mActionScale, mActionSimplify, mActionReshape,
           mActionOffsetCurve, mActionReverseLine, mActionTrimExtend,
           mActionAddRing, mActionFillRing, mActionDeleteRing,
           mActionAddPart, mActionDeletePart, mActionSplitFacies, mActionPaintFacies };
}

QAction *PaleoEditingToolbar::findNativeToolForAction( QAction *action, Tool *outTool ) const
{
  const struct Entry { QAction *act; Tool tool; } table[] = {
    { mActionVertexEdit, Tool::VertexActiveLayer },
    { mActionVertexAllLayers, Tool::VertexAllLayers },
    { mActionMove, Tool::Move },
    { mActionCopyMove, Tool::CopyMove },
    { mActionRotate, Tool::Rotate },
    { mActionScale, Tool::Scale },
    { mActionSimplify, Tool::Simplify },
    { mActionReshape, Tool::Reshape },
    { mActionOffsetCurve, Tool::OffsetCurve },
    { mActionReverseLine, Tool::ReverseLine },
    { mActionTrimExtend, Tool::TrimExtend },
    { mActionSplitFeature, Tool::SplitFeatures },
    { mActionSplitParts, Tool::SplitParts },
    { mActionAddRing, Tool::AddRing },
    { mActionFillRing, Tool::FillRing },
    { mActionDeleteRing, Tool::DeleteRing },
    { mActionAddPart, Tool::AddPart },
    { mActionDeletePart, Tool::DeletePart },
  };
  for ( const auto &e : table )
  {
    if ( e.act == action )
    {
      if ( outTool )
        *outTool = e.tool;
      return action;
    }
  }
  return nullptr;
}

bool PaleoEditingToolbar::activateNativeTool( QAction *action, Tool toolEnum )
{
  QgsVectorLayer *target = editableTarget();
  const QString reason = paleo::nativeedit::unavailableReason( toolEnum, target );
  if ( !reason.isEmpty() )
  {
    emit editRefused( reason );
    action->setChecked( false );
    updateActionStates();
    return false;
  }
  if ( toolEnum == Tool::VertexActiveLayer && FaciesPartitionEditor::isPartition( target ) )
  {
    QgsProject *proj = mProject ? mProject.data() : QgsProject::instance();
    if ( proj && !proj->topologicalEditing() )
      proj->setTopologicalEditing( true );
    if ( proj && proj != QgsProject::instance() && !QgsProject::instance()->topologicalEditing() )
      QgsProject::instance()->setTopologicalEditing( true );
    if ( mActionTopological && !mActionTopological->isChecked() )
      mActionTopological->setChecked( true );
  }
  QgsMapTool *tool = paleo::nativeedit::createTool( toolEnum, mCanvas );
  if ( !tool )
  {
    action->setChecked( false );
    return false;
  }
  tool->setProperty( "paleo-action", QVariant::fromValue( action ) );
  tool->setAction( action );
  mCanvas->setCurrentLayer( target );
  installTool( tool, target );
  return true;
}

bool PaleoEditingToolbar::runNativeOperation( Operation op )
{
  QgsVectorLayer *target = currentLayer();
  if ( !target )
  {
    emit editRefused( tr( "先选择一个可编辑图层" ) );
    return false;
  }
  const bool needsEdit = ( op != Operation::Copy );
  if ( needsEdit )
  {
    if ( !allowMutation() || !startEditing() )
      return false;
  }
  if ( mJournal )
    mJournal->flush();
  const auto opResult = paleo::nativeedit::run( op, target, window() );
  if ( !opResult )
  {
    emit editRefused( opResult.message() );
    updateActionStates();
    return false;
  }
  const bool ok = opResult.value();
  if ( !ok )
  {
    updateActionStates();
    return false;
  }
  if ( needsEdit )
    emit featureEdited( target->id() );
  if ( mCanvas )
    mCanvas->refresh();
  updateActionStates();
  return true;
}

void PaleoEditingToolbar::updateCaptureTechniqueStates( const QString &noEdit )
{
  QgsVectorLayer *target = currentLayer();
  const bool partition = target && FaciesPartitionEditor::isPartition( target );
  const bool constraint = target && QgisEditingService::isConstraintLayer( target );
  const bool point = target && target->geometryType() == Qgis::GeometryType::Point;

  QString curveReason = noEdit;
  if ( curveReason.isEmpty() && constraint )
    curveReason = tr( "约束图层请使用约束页入口" );
  else if ( curveReason.isEmpty() && partition )
    curveReason = tr( "相面分区仅支持直线与流式绘制" );
  else if ( curveReason.isEmpty() && point )
    curveReason = tr( "点图层仅支持点拾取" );

  const QString basicReason = !noEdit.isEmpty() ? noEdit
                            : constraint ? tr( "约束图层请使用约束页入口" )
                            : point ? tr( "点图层仅支持点拾取" )
                            : QString();

  if ( mCaptureTechniqueMenu )
    mCaptureTechniqueMenu->setEnabled( noEdit.isEmpty() && !constraint );
  gateWithReason( mActionTechStraight, !noEdit.isEmpty() ? noEdit : ( constraint ? tr( "约束图层请使用约束页入口" ) : QString() ) );
  gateWithReason( mActionTechStreaming, basicReason );
  gateWithReason( mActionTechCircular, curveReason );
  gateWithReason( mActionTechBezier, curveReason );
  gateWithReason( mActionTechNurbs, curveReason );
  gateWithReason( mActionTechShape, curveReason );
  if ( mShapeMenu )
    mShapeMenu->setEnabled( curveReason.isEmpty() );
  gateWithReason( mActionOpenFormAfterAdd, !noEdit.isEmpty() ? noEdit : ( constraint ? tr( "约束图层请使用约束页入口" ) : QString() ) );

  if ( !curveReason.isEmpty() &&
       static_cast<Qgis::CaptureTechnique>( mConfiguredTechnique ) != Qgis::CaptureTechnique::StraightSegments &&
       static_cast<Qgis::CaptureTechnique>( mConfiguredTechnique ) != Qgis::CaptureTechnique::Streaming )
  {
    mConfiguredTechnique = static_cast<int>( Qgis::CaptureTechnique::StraightSegments );
    mConfiguredShape = nullptr;
    if ( mActionTechStraight )
      mActionTechStraight->setChecked( true );
  }
}

void PaleoEditingToolbar::updateNativeActionStates( const QString &noEdit )
{
  QgsVectorLayer *target = currentLayer();
  const struct ToolEntry { QAction *act; Tool tool; } tools[] = {
    { mActionVertexEdit, Tool::VertexActiveLayer },
    { mActionVertexAllLayers, Tool::VertexAllLayers },
    { mActionMove, Tool::Move },
    { mActionCopyMove, Tool::CopyMove },
    { mActionRotate, Tool::Rotate },
    { mActionScale, Tool::Scale },
    { mActionSimplify, Tool::Simplify },
    { mActionReshape, Tool::Reshape },
    { mActionOffsetCurve, Tool::OffsetCurve },
    { mActionReverseLine, Tool::ReverseLine },
    { mActionTrimExtend, Tool::TrimExtend },
    { mActionSplitFeature, Tool::SplitFeatures },
    { mActionSplitParts, Tool::SplitParts },
    { mActionAddRing, Tool::AddRing },
    { mActionFillRing, Tool::FillRing },
    { mActionDeleteRing, Tool::DeleteRing },
    { mActionAddPart, Tool::AddPart },
    { mActionDeletePart, Tool::DeletePart },
  };
  for ( const auto &e : tools )
  {
    const QString why = !noEdit.isEmpty() ? noEdit : paleo::nativeedit::unavailableReason( e.tool, target );
    gateWithReason( e.act, why );
  }

  const struct OpEntry { QAction *act; Operation op; bool needsEdit; } ops[] = {
    { mActionMergeFeatures, Operation::MergeFeatures, true },
    { mActionMergeAttributes, Operation::MergeAttributes, true },
    { mActionCutFeatures, Operation::Cut, true },
    { mActionCopyFeatures, Operation::Copy, false },
    { mActionPasteFeatures, Operation::Paste, true },
  };
  const QgsClipboard *clip = mNativeHost ? mNativeHost->clipboard() : nullptr;
  for ( const auto &e : ops )
  {
    QString why = e.needsEdit ? noEdit : QString();
    if ( why.isEmpty() )
    {
      if ( e.op == Operation::Paste && target && !target->isEditable() &&
           !QgisEditingService::isExclusiveLayer( target ) )
        why = ( clip && !clip->isEmpty() ) ? QString() : tr( "剪贴板为空，请先复制或剪切要素" );
      else
        why = paleo::nativeedit::unavailableReason( e.op, target );
    }
    gateWithReason( e.act, why );
  }
}

void PaleoEditingToolbar::pruneManagedSessions()
{
  for ( auto it = mManagedSessions.begin(); it != mManagedSessions.end(); )
  {
    QgsVectorLayer *vl = *it;
    if ( !vl || !vl->isEditable() )
      it = mManagedSessions.erase( it );
    else
      ++it;
  }
}

void PaleoEditingToolbar::trackManagedSession( QgsVectorLayer *layer )
{
  if ( !layer )
    return;
  mManagedSessions.insert( layer );
  if ( mWatchedSessionLayers.contains( layer ) )
    return;
  mWatchedSessionLayers.insert( layer );
  connect( layer, &QgsVectorLayer::editingStopped, this, [this, layer] {
    mManagedSessions.remove( layer );
  } );
  connect( layer, &QObject::destroyed, this, [this, layer] {
    mManagedSessions.remove( layer );
    mWatchedSessionLayers.remove( layer );
  } );
}

bool PaleoEditingToolbar::isManagedSession( const QgsVectorLayer *layer ) const
{
  if ( !layer || !layer->isEditable() )
    return false;
  if ( mManagedSessions.contains( const_cast<QgsVectorLayer *>( layer ) ) )
    return true;
  return mEditingService && mEditingService->isServiceSession( layer );
}

QList<QgsVectorLayer *> PaleoEditingToolbar::activeManagedLayers() const
{
  QList<QgsVectorLayer *> out;
  for ( QgsVectorLayer *vl : std::as_const( mManagedSessions ) )
  {
    if ( vl && vl->isEditable() && !out.contains( vl ) )
      out.append( vl );
  }
  if ( mEditingService )
  {
    for ( QgsVectorLayer *vl : mEditingService->activeServiceSessions() )
    {
      if ( vl && vl->isEditable() && !out.contains( vl ) )
        out.append( vl );
    }
  }
  return out;
}

int PaleoEditingToolbar::otherManagedSessionCount( const QgsVectorLayer *exclude ) const
{
  int count = 0;
  for ( QgsVectorLayer *vl : activeManagedLayers() )
  {
    if ( vl && vl != exclude )
      ++count;
  }
  return count;
}

void PaleoEditingToolbar::finalizeSession( QgsVectorLayer *layer, const QString &reason )
{
  if ( !layer || !layer->isEditable() )
    return;
  if ( mJournal )
    mJournal->flush();
  const QString id = layer->id();
  QString err;
  bool saved = mEditingService ? mEditingService->commitEdit( layer, &err ) : layer->commitChanges();
  if ( !saved )
  {
    if ( !( mEditingService ? mEditingService->rollbackEdit( layer ) : layer->rollBack() ) )
      emit editRefused( tr( "回滚图层 %1 失败" ).arg( layer->name() ) );
  }
  finishSession( id, saved );
  emit editRefused( reason.arg( saved ? tr( "已提交" ) : tr( "已放弃" ) ) );
}

void PaleoEditingToolbar::finalizeSession( const QString &reason )
{
  finalizeSession( mEditLayer.data(), reason );
}

void PaleoEditingToolbar::finalizeAllSessions( const QString &reason )
{
  const auto sessions = activeManagedLayers();
  for ( QgsVectorLayer *vl : sessions )
    finalizeSession( vl, reason );
}

void PaleoEditingToolbar::watchProject( QgsProject *project )
{
  QgsProject *watched = project ? project : QgsProject::instance();
  if ( mWatchedProject == watched )
    return;
  if ( mWatchedProject )
  {
    disconnect( mWatchedProject.data(),
                qOverload<const QStringList &>( &QgsProject::layersWillBeRemoved ), this, nullptr );
    disconnect( mWatchedProject.data(), &QgsProject::cleared, this, nullptr );
  }
  mWatchedProject = watched;
  if ( !watched )
    return;
  if ( mJournal )
    mJournal->watchProject( watched );

  connect( watched, qOverload<const QStringList &>( &QgsProject::layersWillBeRemoved ), this,
           [this]( const QStringList &ids ) {
             const auto sessions = activeManagedLayers();
             for ( QgsVectorLayer *vl : sessions )
             {
               if ( vl && ids.contains( vl->id() ) )
                 finalizeSession( vl, tr( "编辑图层被移除：编辑%1" ) );
             }
           } );
  connect( watched, &QgsProject::cleared, this, [this] {
    const auto sessions = activeManagedLayers();
    mManagedSessions.clear();
    if ( sessions.isEmpty() && !mEditLayer )
    {
      updateActionStates();
      return;
    }
    const QString activeId = mEditLayer ? mEditLayer->id() : QString();
    mEditLayer = nullptr;
    installTool( nullptr );
    uncheckTools();
    for ( QgsVectorLayer *vl : sessions )
      if ( vl )
        emit editingStopped( vl->id(), false );
    if ( !activeId.isEmpty() && sessions.isEmpty() )
      emit editingStopped( activeId, false );
    emit editRefused( tr( "工程已清空：编辑已丢弃" ) );
    refreshCombo();
    updateActionStates();
  } );
}

void PaleoEditingToolbar::buildDeleteSelectionAction()
{
  auto *menu = new QMenu( mToolBar );
  mDeleteSelection = menu->addAction( QString() );
  mDeleteSelection->setObjectName( QStringLiteral( "deleteSelectedFeatures" ) );
  mActionDeleteFeatures->setMenu( menu );
  if ( auto *button = qobject_cast<QToolButton *>( mToolBar->widgetForAction( mActionDeleteFeatures ) ) )
    button->setPopupMode( QToolButton::MenuButtonPopup );
  connect( mDeleteSelection, &QAction::triggered, this, [this] {
    runNativeOperation( paleo::nativeedit::Operation::DeleteSelected );
  } );
}

void PaleoEditingToolbar::updateDeleteSelectionAction()
{
  auto *layer = currentLayer();
  const auto count = layer ? layer->selectedFeatureCount() : 0;
  mDeleteSelection->setText( tr( "删除所选 %1 项" ).arg( count ) );
  const QString why = paleo::nativeedit::unavailableReason( paleo::nativeedit::Operation::DeleteSelected, layer );
  const bool ok = mActionDeleteFeatures->isEnabled() && why.isEmpty() && count > 0;
  mDeleteSelection->setEnabled( ok );
  mDeleteSelection->setToolTip( !mActionDeleteFeatures->isEnabled() ? mActionDeleteFeatures->toolTip()
                              : count ? tr( "删除所选要素" )
                              : ( why.isEmpty() ? tr( "请先在当前图层选择要素" ) : why ) );
}

void PaleoEditingToolbar::buildAddFeatureControl()
{
  mActionAddFeature = new QAction( PaleoIcons::qgisTheme( QStringLiteral( "mActionAdd.svg" ) ),
                                   tr( "添加" ), this );
  const QString addHint = tr( "添加要素：点 / 线 / 面" );
  mActionAddFeature->setProperty( "hint", addHint );
  mActionAddFeature->setToolTip( addHint );
  QMenu *addMenu = new QMenu( mToolBar );
  auto newCaptureAction = [this, addMenu]( const QString &text, const QString &hint,
                                           const QString &iconName ) -> QAction * {
    QAction *a = new QAction( PaleoIcons::qgisTheme( iconName ), text, this );
    a->setProperty( "hint", hint );
    a->setToolTip( hint );
    a->setCheckable( true );
    addMenu->addAction( a );
    return a;
  };
  mActionAddPoint = newCaptureAction( tr( "添加点" ), tr( "单击添加点；Esc 结束工具" ),
                                      QStringLiteral( "mActionCapturePoint.svg" ) );
  mActionAddLine = newCaptureAction( tr( "添加线" ), tr( "左键添加节点，右键完成线；Esc 结束工具" ),
                                     QStringLiteral( "mActionCaptureLine.svg" ) );
  mActionAddPolygon = newCaptureAction( tr( "添加面" ), tr( "左键添加节点，右键完成面；Esc 结束工具" ),
                                        QStringLiteral( "mActionCapturePolygon.svg" ) );
  buildCaptureTechniqueMenu( addMenu );
  mActionAddFeature->setMenu( addMenu );
  addMenu->setToolTipsVisible( true );
  mActionAddFeature->setCheckable( true );
  connect( mCanvas, &QgsMapCanvas::mapToolSet, this, [this]( QgsMapTool *tool, QgsMapTool * ) {
    QAction *active = tool ? tool->action() : nullptr;
    for ( QAction *action : allCheckableToolActions() )
      action->setChecked( action == active );
    const bool capture = active == mActionAddPoint || active == mActionAddLine || active == mActionAddPolygon;
    mActionAddFeature->setChecked( capture );
    mActionAddFeature->setText( capture ? active->text() : tr( "添加" ) );
  } );
  QToolButton *addButton = new QToolButton( mToolBar );
  addButton->setDefaultAction( mActionAddFeature );
  addButton->setMenu( addMenu );
  addButton->setPopupMode( QToolButton::MenuButtonPopup );
  connect( mActionAddFeature, &QAction::triggered, this, [this] {
    for ( auto *action : { mActionAddPoint, mActionAddLine, mActionAddPolygon } )
      if ( action->isEnabled() )
      {
        action->trigger();
        break;
      }
  } );
  addButton->setToolButtonStyle( Qt::ToolButtonTextUnderIcon );
  mToolBar->addWidget( addButton );
}

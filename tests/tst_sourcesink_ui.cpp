#include <QtTest>

#include "catalog/datacatalog.h"
#include "catalog/frameworkstore.h"
#include "domain/sequenceframework.h"
#include "io/dataimportservice.h"
#include "qgis/qgiscanvascontroller.h"
#include "qgis/sourcesinklayerops.h"
#include "qgis/sourcesinknativesession.h"
#include "qgis/sourcesinkrotationedit.h"
#include "catalog/sourcesinkstore.h"
#include "services/commandspec.h"
#include "services/previewdoc.h"
#include "ui/pages/datalist.h"
#include "ui/pages/mappingbasemapselector.h"
#include "ui/pages/mappingreferencepanel.h"
#include "ui/pages/mappingworkbenchpage.h"
#include "ui/seismicsection/seismicsectionview.h"
#include "ui/paleotheme.h"
#include "ui/sourcesinkdrawcontroller.h"
#include "ui/sourcesinkinspectorwidget.h"
#include "ui/sourcesinkmarkerimportdialog.h"
#include "ui/workbench/workbenchactioncatalog.h"
#include "workflow/mappingworkbench.h"
#include "qgis/qgislayerservice.h"
#include "qgis/qgisprojectservice.h"
#include "qgis/qgistopologyguard.h"
#include "metadata/layermanifest.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDir>
#include <QDoubleSpinBox>
#include <QGraphicsItem>
#include <QGraphicsScene>
#include <QLineEdit>
#include <QPushButton>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QApplication>
#include <QDialog>
#include <QTimer>
#include <QTreeWidget>

#include <cmath>
#include <limits>

#include <qgsmapcanvas.h>
#include <qgsmapmouseevent.h>
#include <qgsmaptool.h>
#include <qgsmaptopixel.h>
#include <qgsproject.h>
#include <qgsrectangle.h>
#include <qgsvectorlayer.h>

namespace
{

QTreeWidgetItem *findItemByText( QTreeWidget *tree, const QString &text )
{
  QTreeWidgetItemIterator it( tree );
  while ( *it )
  {
    if ( ( *it )->text( 0 ) == text )
      return *it;
    ++it;
  }
  return nullptr;
}

} // namespace


namespace
{

QPointF rotationHandlePixel( QgsMapCanvas *canvas )
{
  // 旋转手柄位于 z=96，图标 13 px、笔宽 2 px，中心即拖曳起点。
  if ( canvas && canvas->scene() )
  {
    for ( QGraphicsItem *item : canvas->scene()->items() )
    {
      if ( item->isVisible() && item->zValue() == 96 && item->boundingRect() == QRectF( -7.5, -7.5, 15.0, 15.0 ) )
        return item->scenePos();
    }
  }
  return QPointF( std::numeric_limits<double>::quiet_NaN(), std::numeric_limits<double>::quiet_NaN() );
}

void sendCanvasMouse( QgsMapCanvas *canvas, QEvent::Type type, const QPoint &px, Qt::MouseButton button,
                      Qt::MouseButtons buttons )
{
  QgsMapTool *tool = canvas->mapTool();
  if ( !tool )
    return;
  QgsMapMouseEvent e( canvas, type, px, button, buttons, Qt::NoModifier );
  switch ( type )
  {
    case QEvent::MouseButtonPress: tool->canvasPressEvent( &e ); break;
    case QEvent::MouseMove: tool->canvasMoveEvent( &e ); break;
    case QEvent::MouseButtonRelease: tool->canvasReleaseEvent( &e ); break;
    case QEvent::MouseButtonDblClick: tool->canvasDoubleClickEvent( &e ); break;
    default: break;
  }
}

} // namespace

class TstSourceSinkUi : public QObject
{
  Q_OBJECT
  private slots:
    void ribbonCommandsAreRegisteredUnderComposeSourceSink()
    {
      const QStringList ids = {
          QStringLiteral( "compose.sourcesink.new" ),
          QStringLiteral( "compose.sourcesink.drawSource" ),
          QStringLiteral( "compose.sourcesink.drawSink" ),
          QStringLiteral( "compose.sourcesink.importSinkFromFacies" ),
          QStringLiteral( "compose.sourcesink.importFromSeismic" ),
          QStringLiteral( "compose.sourcesink.open" ),
          QStringLiteral( "compose.sourcesink.editAzimuth" ),
          QStringLiteral( "compose.sourcesink.saveVersion" ),
          QStringLiteral( "compose.sourcesink.publish" ),
          QStringLiteral( "compose.sourcesink.exportVector" ),
      };
      for ( const QString &id : ids )
      {
        const auto spec = paleo::command::CommandRegistry::spec( id );
        QCOMPARE( spec.commandId, id );
        QCOMPARE( spec.ribbonGroup, QStringLiteral( "古地理编图/源汇" ) );
      }
    }

    void drawControllerAndDataListShowSourceSinkRootAndReadOnlyGate()
    {
      QTemporaryDir tmp;
      QVERIFY( tmp.isValid() );
      const QString projDir = tmp.path();

      DataImportService importSvc;
      importSvc.setProjectDir( projDir );
      DataCatalog *cat = importSvc.catalog();
      QVERIFY( cat != nullptr );

      // Setup SequenceFramework
      SequenceFramework::Framework fw;
      fw.name = QStringLiteral( "主格架" );
      SequenceFramework::FrameworkUnit sq;
      sq.id = QStringLiteral( "sfu-1" );
      sq.name = QStringLiteral( "SQ1" );
      sq.level = SequenceFramework::UnitLevel::Sequence;
      sq.topBoundary = QStringLiteral( "T1" );
      sq.baseBoundary = QStringLiteral( "T3" );
      SequenceFramework::FrameworkUnit hst;
      hst.id = QStringLiteral( "sfu-2" );
      hst.parentId = QStringLiteral( "sfu-1" );
      hst.name = QStringLiteral( "HST" );
      hst.level = SequenceFramework::UnitLevel::SystemsTract;
      hst.topBoundary = QStringLiteral( "T1" );
      hst.baseBoundary = QStringLiteral( "T2" );
      fw.units = { sq, hst };

      SequenceFramework::FrameworkStore fwStore( cat, projDir );
      QString err;
      QVERIFY2( fwStore.save( fw, &err ), qPrintable( err ) );

      // Draw controller creates document for sfu-2, adds source+sink, edits azimuth attribute, commits & publishes
      SourceSink::SourceSinkWorkflow wf;
      wf.setAutoSyncLayers( false );
      SourceSink::SourceSinkDrawController ctl( &wf );
      ctl.bindProject( cat, projDir, nullptr );

      const auto openRes = ctl.createOrOpenForUnit( QStringLiteral( "sfu-2" ) );
      QVERIFY2( openRes.hasValue(), qPrintable( openRes.message() ) );
      QVERIFY( !ctl.workflow()->activeAssetId().isEmpty() );

      // Immediately visible in DataListPanel 「源汇系统」 right after create (before manual commit)
      {
        PreviewDocService immediateDoc( &importSvc );
        DataListPanel immediatePanel( nullptr, nullptr );
        immediatePanel.setDocService( &immediateDoc );
        immediatePanel.refreshAssetTable();
        auto *immediateTree = immediatePanel.findChild<QTreeWidget *>( QStringLiteral( "dataTree" ) );
        QVERIFY( immediateTree != nullptr );
        QTreeWidgetItem *immediateRoot = findItemByText( immediateTree, QStringLiteral( "源汇系统" ) );
        QVERIFY( immediateRoot != nullptr );
        QCOMPARE( immediateRoot->childCount(), 1 );
        QCOMPARE( immediateRoot->child( 0 )->text( 0 ), QStringLiteral( "SQ1 / HST" ) );
      }
      const auto sRes = ctl.workflow()->addSource( QPointF( 200.0, 750.0 ), 135.0,
                                                   QStringLiteral( "北西物源" ) );
      QVERIFY2( sRes.hasValue(), qPrintable( sRes.message() ) );
      const QString &sId = sRes.value();
      const auto azRes = ctl.editSourceAzimuth( sId, 150.0 );
      QVERIFY2( azRes.hasValue(), qPrintable( azRes.message() ) );
      QCOMPARE( ctl.workflow()->document().sources[0].azimuthDeg, 150.0 );

      const auto kRes = ctl.workflow()->addSink(
          QPolygonF{ { 350, 250 }, { 700, 220 }, { 760, 480 }, { 420, 520 }, { 320, 380 } },
          QStringLiteral( "中央湖盆汇" ) );
      QVERIFY2( kRes.hasValue(), qPrintable( kRes.message() ) );

      // Exercise user-facing commit & publish & vector export entries
      QVERIFY( ctl.promptCommitVersion( nullptr ) );
      const QString assetId = ctl.workflow()->activeAssetId();
      QVERIFY( !assetId.isEmpty() );
      QCOMPARE( cat->currentVersion( assetId ).stage, QStringLiteral( "DERIVED" ) );

      QVERIFY( ctl.promptPublishVersion( nullptr ) );
      QCOMPARE( cat->currentVersion( assetId ).stage, QStringLiteral( "OUTPUT" ) );

      const QString exportGeoJson = tmp.filePath( QStringLiteral( "ui_export.geojson" ) );
      const auto expRes = ctl.exportVector( exportGeoJson, QStringLiteral( "geojson" ) );
      QVERIFY2( expRes.hasValue(), qPrintable( expRes.message() ) );
      QVERIFY( !expRes.value().isEmpty() );

      // Read-only gate refuses drawing and azimuth edits
      ctl.setReadOnly( true );
      const auto roSrc = ctl.startDrawSource();
      QVERIFY( !roSrc.hasValue() );
      QVERIFY( roSrc.message().contains( QStringLiteral( "只读" ) ) );
      QVERIFY( !ctl.startDrawSink().hasValue() );
      QVERIFY( !ctl.editSourceAzimuth( sId, 10.0 ).hasValue() );

      // DataListPanel shows independent root 「源汇系统」 grouped by unitPath ("SQ1 / HST")
      PreviewDocService previewDoc( &importSvc );
      DataListPanel panel( nullptr, nullptr );
      panel.setDocService( &previewDoc );
      panel.refreshAssetTable();

      auto *tree = panel.findChild<QTreeWidget *>( QStringLiteral( "dataTree" ) );
      QVERIFY( tree != nullptr );

      QTreeWidgetItem *ssRoot = findItemByText( tree, QStringLiteral( "源汇系统" ) );
      QVERIFY2( ssRoot != nullptr, "DataListPanel should display independent root 「源汇系统」" );
      QCOMPARE( ssRoot->childCount(), 1 );

      QTreeWidgetItem *unitGroup = ssRoot->child( 0 );
      QCOMPARE( unitGroup->text( 0 ), QStringLiteral( "SQ1 / HST" ) );
      QCOMPARE( unitGroup->childCount(), 1 );

      QTreeWidgetItem *leaf = unitGroup->child( 0 );
      QCOMPARE( leaf->data( 0, Qt::UserRole ).toString(), assetId );
      QCOMPARE( leaf->data( 0, Qt::UserRole + 2 ).toString(), QStringLiteral( "source_sink" ) );
      QVERIFY( leaf->text( 1 ).contains( QStringLiteral( "源 1 / 汇 1" ) ) );

      // Activating the leaf emits sourceSinkActivated(assetId)
      QSignalSpy spy( &panel, &DataListPanel::sourceSinkActivated );
      emit tree->itemActivated( leaf, 0 );
      QCOMPARE( spy.count(), 1 );
      QCOMPARE( spy.first().first().toString(), assetId );

      // Published version with map_exports also appears under 「工区图件输出」 with title & activates source-sink
      QTreeWidgetItem *outRoot = findItemByText( tree, QStringLiteral( "工区图件输出" ) );
      QVERIFY( outRoot != nullptr );
      QVERIFY( outRoot->childCount() >= 1 );
      QTreeWidgetItem *outGroup = outRoot->child( 0 );
      QCOMPARE( outGroup->text( 0 ), QStringLiteral( "T1" ) );
      QCOMPARE( outGroup->childCount(), 1 );
      QTreeWidgetItem *outLeaf = outGroup->child( 0 );
      QCOMPARE( outLeaf->text( 0 ), QStringLiteral( "SQ1 / HST 源汇系统" ) );
      QCOMPARE( outLeaf->data( 0, Qt::UserRole ).toString(), assetId );
      QSignalSpy outSpy( &panel, &DataListPanel::sourceSinkActivated );
      emit tree->itemActivated( outLeaf, 0 );
      QCOMPARE( outSpy.count(), 1 );
      QCOMPARE( outSpy.first().first().toString(), assetId );
    }

    void editModeRotationHandleWritesAzimuthThroughControllerAndPersists()
    {
      QTemporaryDir tmp;
      QVERIFY( tmp.isValid() );
      const QString projDir = tmp.path();
      DataImportService importSvc;
      importSvc.setProjectDir( projDir );
      DataCatalog *cat = importSvc.catalog();
      QVERIFY( cat != nullptr );

      SequenceFramework::Framework fw;
      fw.name = QStringLiteral( "主格架" );
      SequenceFramework::FrameworkUnit sq;
      sq.id = QStringLiteral( "sfu-1" );
      sq.name = QStringLiteral( "SQ1" );
      sq.level = SequenceFramework::UnitLevel::Sequence;
      sq.topBoundary = QStringLiteral( "T1" );
      sq.baseBoundary = QStringLiteral( "T3" );
      fw.units = { sq };
      SequenceFramework::FrameworkStore fwStore( cat, projDir );
      QString err;
      QVERIFY2( fwStore.save( fw, &err ), qPrintable( err ) );

      QgisCanvasController canvasCtl;
      QgsMapCanvas *canvas = canvasCtl.canvas();
      QVERIFY( canvas != nullptr );
      canvas->resize( 800, 600 );

      SourceSink::SourceSinkWorkflow wf;
      SourceSink::SourceSinkDrawController ctl( &wf );
      ctl.bindProject( cat, projDir, &canvasCtl );
      QVERIFY( !ctl.isEditMode() );

      QVERIFY2( ctl.createOrOpenForUnit( QStringLiteral( "sfu-1" ) ).hasValue(), "create" );
      QVERIFY2( ctl.isEditMode(), "opening/creating a source-sink system must enter edit mode" );
      const auto addRes = wf.addSource( QPointF( 500.0, 500.0 ), 0.0, QStringLiteral( "源 1" ) );
      QVERIFY2( addRes.hasValue(), qPrintable( addRes.message() ) );
      const QString &sid = addRes.value();
      canvas->setExtent( QgsRectangle( 0, 0, 1000, 1000 ) );
      canvas->refresh();
      QCoreApplication::processEvents();
      QVERIFY( !ctl.isRotationHandleVisible() );

      const QString shot = qEnvironmentVariable( "PALEO_SS_ROTATION_SHOT" );
      if ( !shot.isEmpty() )
      {
        canvas->show();
        QCoreApplication::processEvents();
        canvas->setExtent( QgsRectangle( 0, 0, 1000, 1000 ) );
        canvas->refresh();
        QTest::qWait( 500 );
      }
      const QPoint srcPx = canvas->getCoordinateTransform()->transform( 500.0, 500.0 ).toQPointF().toPoint();
      sendCanvasMouse( canvas, QEvent::MouseButtonPress, srcPx, Qt::LeftButton, Qt::LeftButton );
      sendCanvasMouse( canvas, QEvent::MouseButtonRelease, srcPx, Qt::LeftButton, Qt::NoButton );
      QCOMPARE( ctl.selectedEditSourceId(), sid );
      QVERIFY2( ctl.isRotationHandleVisible(), "selecting an existing source in edit mode shows the rotation handle" );
      if ( !shot.isEmpty() )
      {
        QTest::qWait( 500 );
        QVERIFY( canvas->grab().save( shot ) );
      }

      // 拖曳手柄到源点正下方 → 180°（正南）
      // 直接拖曳实际显示的旋转手柄，避免试探性拖曳命中箭头而移动源点。
      QVERIFY2( ctl.isRotationHandleVisible(), "selecting an existing source in edit mode shows the rotation handle" );
      const QPointF handle = rotationHandlePixel( canvas );
      QVERIFY( std::isfinite( handle.x() ) && std::isfinite( handle.y() ) );
      QVERIFY( handle.y() < srcPx.y() );
      const QPoint target( srcPx.x(), srcPx.y() + 80 );
      sendCanvasMouse( canvas, QEvent::MouseButtonPress, handle.toPoint(), Qt::LeftButton, Qt::LeftButton );
      sendCanvasMouse( canvas, QEvent::MouseMove, target, Qt::NoButton, Qt::LeftButton );
      sendCanvasMouse( canvas, QEvent::MouseButtonRelease, target, Qt::LeftButton, Qt::NoButton );
      QCOMPARE( wf.document().sources[0].point, QPointF( 500.0, 500.0 ) );
      QVERIFY2( std::abs( wf.document().sources[0].azimuthDeg - 180.0 ) < 1e-6,
                "dragging the rotation handle downward must write azimuthDeg = 180" );
      QVERIFY( ctl.isRotationHandleVisible() );

      // 度数设置路径写同一属性：控制器 editSourceAzimuth（「编辑源方位」对话框 / 双击度数标签共用）
      QVERIFY( ctl.editSourceAzimuth( sid, 370.0 ).hasValue() );
      QCOMPARE( wf.document().sources[0].azimuthDeg, 10.0 );

      // 保存版本 + 导出保留 azimuthDeg
      const auto commit = ctl.commitVersion();
      QVERIFY2( commit.hasValue(), qPrintable( commit.message() ) );
      const QString out = tmp.filePath( QStringLiteral( "rot_export.geojson" ) );
      QVERIFY( ctl.exportVector( out, QStringLiteral( "geojson" ) ).hasValue() );
      QFile f( out );
      QVERIFY( f.open( QIODevice::ReadOnly ) );
      const QByteArray bytes = f.readAll();
      QVERIFY2( bytes.contains( "\"azimuthDeg\": 10" ) || bytes.contains( "\"azimuthDeg\":10" ), bytes.constData() );

      // 工作副本重新读取仍为 10°
      const auto rr = SourceSink::SourceSinkStore::readGpkg( wf.activeWorkingCopyPath() );
      QVERIFY( rr.hasValue() );
      QCOMPARE( rr.value().sources.size(), 1 );
      QCOMPARE( rr.value().sources[0].azimuthDeg, 10.0 );

      // 绘制源期间暂停编辑手柄，结束绘制后恢复编辑模式
      QVERIFY( ctl.startDrawSource().hasValue() );
      QVERIFY( !ctl.isEditMode() );
      QVERIFY( !ctl.isRotationHandleVisible() );
      ctl.stopDrawing();
      QVERIFY2( ctl.isEditMode(), "edit mode must resume after drawing ends" );

      // 只读：退出编辑模式，不显示手柄
      ctl.setReadOnly( true );
      QVERIFY( !ctl.isEditMode() );
      QVERIFY( !ctl.isRotationHandleVisible() );
    }

    void liveSessionZeroLayerRebuildOnRotationAndNativeUndo()
    {
      QTemporaryDir tmp;
      QVERIFY( tmp.isValid() );
      const QString projDir = tmp.path();
      DataImportService importSvc;
      importSvc.setProjectDir( projDir );
      DataCatalog *cat = importSvc.catalog();
      QVERIFY( cat != nullptr );

      SequenceFramework::Framework fw;
      fw.name = QStringLiteral( "主格架" );
      SequenceFramework::FrameworkUnit sq;
      sq.id = QStringLiteral( "sfu-live-ui" );
      sq.name = QStringLiteral( "SQ1" );
      sq.level = SequenceFramework::UnitLevel::Sequence;
      sq.topBoundary = QStringLiteral( "T1" );
      sq.baseBoundary = QStringLiteral( "T3" );
      fw.units = { sq };
      SequenceFramework::FrameworkStore fwStore( cat, projDir );
      QString err;
      QVERIFY2( fwStore.save( fw, &err ), qPrintable( err ) );

      QgisCanvasController canvasCtl;
      QgsMapCanvas *canvas = canvasCtl.canvas();
      QVERIFY( canvas != nullptr );
      canvas->resize( 800, 600 );

      SourceSink::SourceSinkWorkflow wf;
      SourceSink::SourceSinkDrawController ctl( &wf );
      ctl.bindProject( cat, projDir, &canvasCtl );
      QVERIFY2( ctl.createOrOpenForUnit( QStringLiteral( "sfu-live-ui" ) ).hasValue(), "create" );
      QVERIFY( wf.nativeSession() && wf.nativeSession()->isAttached() );

      QgsProject *proj = canvas->project() ? canvas->project() : QgsProject::instance();
      const QString srcLayerId = wf.nativeSession()->sourcesLayerId();
      const QString snkLayerId = wf.nativeSession()->sinksLayerId();
      QgsMapLayer *srcLayerPtr = proj->mapLayer( srcLayerId );
      QgsMapLayer *snkLayerPtr = proj->mapLayer( snkLayerId );
      QVERIFY( srcLayerPtr && snkLayerPtr );

      const auto sRes = wf.addSource( QPointF( 500.0, 500.0 ), 0.0, QStringLiteral( "源 1" ) );
      QVERIFY2( sRes.hasValue(), qPrintable( sRes.message() ) );
      const auto kRes = wf.addSink(
          QPolygonF{ { 200, 200 }, { 400, 200 }, { 400, 400 }, { 200, 400 } }, QStringLiteral( "汇 1" ) );
      QVERIFY2( kRes.hasValue(), qPrintable( kRes.message() ) );

      // Zero layer recreation across addSource & addSink
      QCOMPARE( proj->mapLayer( srcLayerId ), srcLayerPtr );
      QCOMPARE( proj->mapLayer( snkLayerId ), snkLayerPtr );

      // Drag rotation handle directly inside live edit buffer (1 native undo command)
      canvas->setExtent( QgsRectangle( 0, 0, 1000, 1000 ) );
      canvas->refresh();
      QCoreApplication::processEvents();
      const QPoint srcPx = canvas->getCoordinateTransform()->transform( 500.0, 500.0 ).toQPointF().toPoint();
      sendCanvasMouse( canvas, QEvent::MouseButtonPress, srcPx, Qt::LeftButton, Qt::LeftButton );
      sendCanvasMouse( canvas, QEvent::MouseButtonRelease, srcPx, Qt::LeftButton, Qt::NoButton );
      // 直接拖曳实际显示的旋转手柄，避免试探性拖曳命中箭头而移动源点。
      QVERIFY2( ctl.isRotationHandleVisible(), "selecting an existing source in edit mode shows the rotation handle" );
      const QPointF handle = rotationHandlePixel( canvas );
      QVERIFY( std::isfinite( handle.x() ) && std::isfinite( handle.y() ) );
      QVERIFY( handle.y() < srcPx.y() );
      const QPoint target( srcPx.x() + 80, srcPx.y() );
      sendCanvasMouse( canvas, QEvent::MouseButtonPress, handle.toPoint(), Qt::LeftButton, Qt::LeftButton );
      sendCanvasMouse( canvas, QEvent::MouseMove, target, Qt::NoButton, Qt::LeftButton );
      sendCanvasMouse( canvas, QEvent::MouseButtonRelease, target, Qt::LeftButton, Qt::NoButton );
      QCOMPARE( wf.document().sources[0].point, QPointF( 500.0, 500.0 ) );
      QVERIFY( std::abs( wf.document().sources[0].azimuthDeg - 90.0 ) < 2.0 );
      QCOMPARE( proj->mapLayer( srcLayerId ), srcLayerPtr );

      // Native undo reverts dragged rotation angle and syncs wf.document() back to 0°
      QVERIFY( wf.nativeSession()->undoSources() );
      QVERIFY( std::abs( wf.document().sources[0].azimuthDeg - 0.0 ) < 1e-6 );

      // commitVersion flushes live buffers in-place without rebuilding layers
      QVERIFY( ctl.commitVersion().hasValue() );
      QCOMPARE( proj->mapLayer( srcLayerId ), srcLayerPtr );
      QCOMPARE( proj->mapLayer( snkLayerId ), snkLayerPtr );
    }

    void markerImportDialogAndReverseOriginJumpAndSeismicMenu()
    {
      SourceSink::SeismicMarkerSeed m1;
      m1.sectionId = QStringLiteral( "sec-1" );
      m1.sectionTitle = QStringLiteral( "IL-100" );
      m1.markerId = QStringLiteral( "mk-1" );
      m1.markerLabel = QStringLiteral( "亮点甲" );
      m1.category = QStringLiteral( "亮点" );
      m1.mapPoint = QPointF( 100.0, 200.0 );
      m1.twtMs = 1300.0;
      m1.horizonName = QStringLiteral( "T1" );

      SourceSink::SeismicMarkerSeed m2 = m1;
      m2.sectionId = QStringLiteral( "sec-2" );
      m2.sectionTitle = QStringLiteral( "XL-200" );
      m2.markerId = QStringLiteral( "mk-2" );
      m2.markerLabel = QStringLiteral( "构造高点乙" );
      m2.category = QStringLiteral( "构造高点" );
      m2.mapPoint = QPointF( 300.0, 400.0 );

      const QSet<QString> linked{ SourceSink::SourceSinkMarkerImportDialog::originKey( m1.sectionId, m1.markerId ) };
      SourceSink::SourceSinkMarkerImportDialog dlg( { m1, m2 }, linked );
      QCOMPARE( dlg.visibleRowCount(), 2 );
      // m1 is already linked so only m2 is checked by default
      QCOMPARE( dlg.selectedSeeds().size(), 1 );
      QCOMPARE( dlg.selectedSeeds().first().markerId, QStringLiteral( "mk-2" ) );

      auto *hideLinked = dlg.findChild<QCheckBox *>( QStringLiteral( "ssImportHideLinkedCheck" ) );
      auto *filterEdit = dlg.findChild<QLineEdit *>( QStringLiteral( "ssImportFilterEdit" ) );
      auto *azSpin = dlg.findChild<QDoubleSpinBox *>( QStringLiteral( "ssImportAzimuthSpin" ) );
      QVERIFY( hideLinked && filterEdit && azSpin );
      hideLinked->setChecked( true );
      QCOMPARE( dlg.visibleRowCount(), 1 );
      filterEdit->setText( QStringLiteral( "不存在" ) );
      QCOMPARE( dlg.visibleRowCount(), 0 );
      filterEdit->clear();
      hideLinked->setChecked( false );
      QCOMPARE( dlg.visibleRowCount(), 2 );
      azSpin->setValue( 135.0 );
      QCOMPARE( dlg.defaultAzimuthDeg(), 135.0 );

      // Controller addSourceFromSeismicMarker + reverse jump + realign
      QTemporaryDir tmp;
      QVERIFY( tmp.isValid() );
      DataImportService importSvc;
      importSvc.setProjectDir( tmp.path() );
      DataCatalog *cat = importSvc.catalog();
      SequenceFramework::Framework fw;
      fw.name = QStringLiteral( "主格架" );
      SequenceFramework::FrameworkUnit u;
      u.id = QStringLiteral( "sfu-ui-mk" );
      u.name = QStringLiteral( "SQ1" );
      u.level = SequenceFramework::UnitLevel::Sequence;
      u.topBoundary = QStringLiteral( "T1" );
      u.baseBoundary = QStringLiteral( "T2" );
      fw.units = { u };
      QString err;
      SequenceFramework::FrameworkStore fwStore( cat, tmp.path() );
      QVERIFY2( fwStore.save( fw, &err ), qPrintable( err ) );

      SourceSink::SourceSinkWorkflow wf;
      wf.setAutoSyncLayers( false );
      SourceSink::SourceSinkDrawController ctl( &wf );
      ctl.bindProject( cat, tmp.path(), nullptr );
      QVERIFY( ctl.createOrOpenForUnit( u.id ).hasValue() );

      QVector<SourceSink::SeismicMarkerSeed> liveSeeds{ m1, m2 };
      ctl.setSeismicMarkerProvider( [&liveSeeds]() { return liveSeeds; } );
      QString jumpedSec, jumpedMk;
      double jumpedTwt = 0.0;
      ctl.setOriginJumpHandler( [&]( const QString &secId, const QString &mkId, const QPointF &, double twt ) {
        jumpedSec = secId;
        jumpedMk = mkId;
        jumpedTwt = twt;
      } );

      const auto addRes = ctl.addSourceFromSeismicMarker( m1.sectionId, m1.markerId );
      QVERIFY2( addRes.hasValue(), qPrintable( addRes.message() ) );
      const QString &srcId = addRes.value();
      QVERIFY( ctl.jumpToSourceOrigin( srcId ).hasValue() );
      QCOMPARE( jumpedSec, QStringLiteral( "sec-1" ) );
      QCOMPARE( jumpedMk, QStringLiteral( "mk-1" ) );
      QCOMPARE( jumpedTwt, 1300.0 );

      liveSeeds[0].mapPoint = QPointF( 180.0, 260.0 );
      QCOMPARE( ctl.refreshOriginStaleStates(), 1 );
      QVERIFY( wf.document().sources[0].origin.originStale );
      QVERIFY( ctl.realignSourceToOrigin( srcId ).hasValue() );
      QCOMPARE( wf.document().sources[0].point, QPointF( 180.0, 260.0 ) );
      QVERIFY( !wf.document().sources[0].origin.originStale );

      // SeismicSectionView exposes addMarkerAsSourceRequested signal
      const int sigIdx = seismic::SeismicSectionView::staticMetaObject.indexOfSignal(
          "addMarkerAsSourceRequested(QString,QString)" );
      QVERIFY( sigIdx >= 0 );
    }

    void sourceSinkAppearsInWorkbenchBaseMapSelectorReferencePanelAndOverlayChip()
    {
      QVERIFY2( paleo::workbenchcmd::catalogIntegrity().isEmpty(),
                qPrintable( paleo::workbenchcmd::catalogIntegrity().join( '\n' ) ) );
      QVERIFY( paleo::workbenchcmd::find( QStringLiteral( "overlaySourceSinkRef" ) ) != nullptr );

      QTemporaryDir tmp;
      QVERIFY( tmp.isValid() );
      const QString projDir = tmp.path();
      DataImportService importSvc;
      importSvc.setProjectDir( projDir );
      DataCatalog *cat = importSvc.catalog();
      QVERIFY( cat != nullptr );

      SequenceFramework::Framework fw;
      fw.name = QStringLiteral( "主格架" );
      SequenceFramework::FrameworkUnit u;
      u.id = QStringLiteral( "sfu-wb" );
      u.name = QStringLiteral( "SQ1" );
      u.level = SequenceFramework::UnitLevel::Sequence;
      u.topBoundary = QStringLiteral( "T1" );
      u.baseBoundary = QStringLiteral( "T2" );
      fw.units = { u };
      QString err;
      SequenceFramework::FrameworkStore fwStore( cat, projDir );
      QVERIFY2( fwStore.save( fw, &err ), qPrintable( err ) );

      SourceSink::SourceSinkWorkflow ssWf;
      ssWf.setAutoSyncLayers( false );
      ssWf.bindProject( cat, projDir );
      QVERIFY2( ssWf.createOrOpenForUnit( u.id ).hasValue(), "create source-sink" );
      QVERIFY2( ssWf.addSource( QPointF( 100, 200 ), 45.0, QStringLiteral( "源A" ) ).hasValue(), "addSource" );
      QVERIFY2( ssWf.commitVersion().hasValue(), "commit" );
      const QString assetId = ssWf.activeAssetId();
      const QString wbLayerId = QStringLiteral( "sourcesink.%1" ).arg( assetId );

      QgisProjectService projectSvc;
      QVERIFY( projectSvc.createProject( tmp.filePath( QStringLiteral( "wb.qgz" ) ) ) );
      const auto cleanupProj = qScopeGuard( [&] { projectSvc.project()->clear(); } );
      LayerManifest manifest( tmp.filePath( QStringLiteral( "wb_manifest.sqlite" ) ) );
      QVERIFY2( manifest.open( &err ), qPrintable( err ) );
      QgisLayerService layerSvc( &projectSvc, &manifest );

      MappingWorkbench wb( &layerSvc, nullptr, &projectSvc, nullptr );
      wb.bindCatalog( cat, projDir );

      // products() includes unified sourcesink.<assetId> row
      const QVariantList prods = wb.products( QStringLiteral( "T1" ) );
      bool foundProd = false;
      for ( const auto &v : prods )
        if ( v.toMap().value( QStringLiteral( "id" ) ).toString() == wbLayerId )
          foundProd = true;
      QVERIFY( foundProd );

      // baseMapCandidates() includes category "source_sink" as reference_only
      const QVariantList cands = wb.baseMapCandidates( QStringLiteral( "T1" ) );
      bool foundCand = false;
      for ( const auto &v : cands )
      {
        const auto m = v.toMap();
        if ( m.value( QStringLiteral( "id" ) ).toString() == wbLayerId )
        {
          foundCand = true;
          QCOMPARE( m.value( QStringLiteral( "category" ) ).toString(), QStringLiteral( "source_sink" ) );
          QVERIFY( m.value( QStringLiteral( "reference_only" ) ).toBool() );
        }
      }
      QVERIFY( foundCand );

      // MappingBaseMapSelector lists "source_sink" category and emits show
      MappingBaseMapSelector selector( &wb );
      selector.setHorizon( QStringLiteral( "T1" ) );
      auto *catCombo = selector.findChild<QComboBox *>( QStringLiteral( "baseMapCategory" ) );
      auto *showBtn = selector.findChild<QPushButton *>( QStringLiteral( "baseMapShow" ) );
      auto *startBtn = selector.findChild<QPushButton *>( QStringLiteral( "baseMapStart" ) );
      QVERIFY( catCombo && showBtn && startBtn );
      const int ssCatIdx = catCombo->findData( QStringLiteral( "source_sink" ) );
      QVERIFY( ssCatIdx >= 0 );
      catCombo->setCurrentIndex( ssCatIdx );
      QVERIFY( showBtn->isEnabled() );
      QVERIFY( !startBtn->isEnabled() );
      QSignalSpy selSpy( &selector, &MappingBaseMapSelector::commandRequested );
      showBtn->click();
      QCOMPARE( selSpy.count(), 1 );
      QCOMPARE( selSpy.first().at( 0 ).toString(), QStringLiteral( "show" ) );
      QCOMPARE( selSpy.first().at( 1 ).toMap().value( QStringLiteral( "layer" ) ).toString(), wbLayerId );

      // MappingReferencePanel classifies sourcesink.<assetId> under 源汇系统
      QgsMapCanvas mainCanvas;
      MappingReferencePanel refPanel( &mainCanvas, projectSvc.project() );
      refPanel.setSources( wb.products( QString() ), QStringLiteral( "T1" ) );
      auto *refCombo = refPanel.findChild<QComboBox *>( QStringLiteral( "referenceSource" ) );
      QVERIFY( refCombo != nullptr );
      const int refIdx = refCombo->findData( wbLayerId );
      QVERIFY( refIdx >= 0 );
      QVERIFY( refCombo->itemText( refIdx ).startsWith( QStringLiteral( "源汇系统" ) ) );

      // MappingWorkbenchPage compose mode shows recommendation chip and emits overlaySourceSinkRef
      MappingWorkbenchPage page( QStringLiteral( "compose" ), &wb );
      page.setHorizon( QStringLiteral( "T1" ) );
      auto *chip = page.findChild<QPushButton *>( QStringLiteral( "workbench.overlaySourceSinkRef" ) );
      QVERIFY( chip != nullptr );
      QVERIFY( !chip->isHidden() );
      QSignalSpy pageSpy( &page, &MappingWorkbenchPage::commandRequested );
      chip->click();
      QCOMPARE( pageSpy.count(), 1 );
      QCOMPARE( pageSpy.first().at( 0 ).toString(), QStringLiteral( "overlaySourceSinkRef" ) );
      QCOMPARE( pageSpy.first().at( 1 ).toMap().value( QStringLiteral( "layer" ) ).toString(), wbLayerId );

      // overlaySourceSinkReference loads both sources & sinks as locked read-only layers in 06_Reference/SourceSink
      const auto ovRes = wb.overlaySourceSinkReference( wbLayerId );
      QVERIFY2( ovRes.hasValue(), qPrintable( ovRes.message() ) );
      QVERIFY( layerSvc.layer( QStringLiteral( "source_sink.%1.sources" ).arg( u.id ) ) != nullptr );
      QVERIFY( layerSvc.layer( QStringLiteral( "source_sink.%1.sinks" ).arg( u.id ) ) != nullptr );
      QCOMPARE( layerSvc.declaration( QStringLiteral( "source_sink.%1.sources" ).arg( u.id ) ).group,
                QStringLiteral( "06_Reference/SourceSink" ) );
      // Unmatched horizon hides the chip
      page.setHorizon( QStringLiteral( "T99" ) );
      QVERIFY( chip->isHidden() );
    }

    void sourceSinkInspectorWidgetEditsAzimuthProvenanceJumpRealignAndTopology()
    {
      QTemporaryDir tmp;
      QVERIFY( tmp.isValid() );
      const QString projDir = tmp.path();
      DataImportService importSvc;
      importSvc.setProjectDir( projDir );
      DataCatalog *cat = importSvc.catalog();
      QVERIFY( cat != nullptr );

      SequenceFramework::Framework fw;
      fw.name = QStringLiteral( "主格架" );
      SequenceFramework::FrameworkUnit u;
      u.id = QStringLiteral( "sfu-insp" );
      u.name = QStringLiteral( "SQ1" );
      u.level = SequenceFramework::UnitLevel::Sequence;
      u.topBoundary = QStringLiteral( "T1" );
      u.baseBoundary = QStringLiteral( "T2" );
      fw.units = { u };
      QString err;
      SequenceFramework::FrameworkStore fwStore( cat, projDir );
      QVERIFY2( fwStore.save( fw, &err ), qPrintable( err ) );

      QgisCanvasController canvasCtl;
      QgsProject *proj = canvasCtl.canvas()->project() ? canvasCtl.canvas()->project() : QgsProject::instance();
      QgisTopologyGuard topoGuard;
      topoGuard.bindProject( proj );

      SourceSink::SourceSinkWorkflow wf;
      SourceSink::SourceSinkDrawController ctl( &wf );
      ctl.bindProject( cat, projDir, &canvasCtl );
      QVERIFY2( ctl.createOrOpenForUnit( u.id ).hasValue(), "create" );

      SourceSink::SeismicMarkerSeed seed;
      seed.sectionId = QStringLiteral( "sec-i" );
      seed.sectionTitle = QStringLiteral( "IL-300" );
      seed.markerId = QStringLiteral( "mk-i" );
      seed.markerLabel = QStringLiteral( "高点I" );
      seed.mapPoint = QPointF( 250.0, 350.0 );
      seed.twtMs = 1480.0;
      seed.horizonName = QStringLiteral( "T1" );
      QVector<SourceSink::SeismicMarkerSeed> seeds{ seed };
      ctl.setSeismicMarkerProvider( [&seeds]() { return seeds; } );
      QString jumpedSec, jumpedMk;
      ctl.setOriginJumpHandler( [&]( const QString &sId, const QString &mId, const QPointF &, double ) {
        jumpedSec = sId;
        jumpedMk = mId;
      } );

      const auto sRes = ctl.addSourceFromSeismicMarker( seed.sectionId, seed.markerId );
      QVERIFY2( sRes.hasValue(), qPrintable( sRes.message() ) );
      const auto kRes = wf.addSink( QPolygonF{ { 100, 100 }, { 200, 100 }, { 200, 200 }, { 100, 200 } },
                                    QStringLiteral( "汇I" ) );
      QVERIFY2( kRes.hasValue(), qPrintable( kRes.message() ) );

      SourceSink::SourceSinkInspectorWidget insp( &ctl );
      insp.setTopologyGuard( &topoGuard );
      auto *srcTree = insp.findChild<QTreeWidget *>( QStringLiteral( "ssInspectorSourcesTree" ) );
      auto *snkTree = insp.findChild<QTreeWidget *>( QStringLiteral( "ssInspectorSinksTree" ) );
      auto *azSpin = insp.findChild<QDoubleSpinBox *>( QStringLiteral( "ssInspectorAzimuthSpin" ) );
      auto *applyBtn = insp.findChild<QPushButton *>( QStringLiteral( "ssInspectorApplyAzimuthBtn" ) );
      auto *provCard = insp.findChild<QWidget *>( QStringLiteral( "ssInspectorProvenanceCard" ) );
      auto *jumpBtn = insp.findChild<QPushButton *>( QStringLiteral( "ssInspectorJumpOriginBtn" ) );
      auto *realignBtn = insp.findChild<QPushButton *>( QStringLiteral( "ssInspectorRealignOriginBtn" ) );
      auto *delSrcBtn = insp.findChild<QPushButton *>( QStringLiteral( "ssInspectorDeleteSourceBtn" ) );
      auto *delSnkBtn = insp.findChild<QPushButton *>( QStringLiteral( "ssInspectorDeleteSinkBtn" ) );
      auto *importFaciesBtn = insp.findChild<QPushButton *>( QStringLiteral( "ssInspectorImportFaciesBtn" ) );
      auto *sinkDetail = insp.findChild<QLabel *>( QStringLiteral( "ssInspectorSinkDetail" ) );
      QVERIFY( srcTree && snkTree && azSpin && applyBtn && provCard && jumpBtn && realignBtn &&
               delSrcBtn && delSnkBtn && importFaciesBtn && sinkDetail );
      QVERIFY( importFaciesBtn->isEnabled() );
      QCOMPARE( srcTree->topLevelItemCount(), 1 );
      QCOMPARE( snkTree->topLevelItemCount(), 1 );
      QVERIFY( !provCard->isHidden() );
      QVERIFY( !realignBtn->isEnabled() );

      // Inline azimuth edit
      azSpin->setValue( 225.0 );
      applyBtn->click();
      QCOMPARE( wf.document().sources[0].azimuthDeg, 225.0 );

      // Jump to seismic origin
      jumpBtn->click();
      QCOMPARE( jumpedSec, QStringLiteral( "sec-i" ) );
      QCOMPARE( jumpedMk, QStringLiteral( "mk-i" ) );

      // Upstream marker move enables realign button; clicking realigns & clears stale
      seeds[0].mapPoint = QPointF( 290.0, 380.0 );
      QCOMPARE( ctl.refreshOriginStaleStates(), 1 );
      QVERIFY( realignBtn->isEnabled() );
      realignBtn->click();
      QCOMPARE( wf.document().sources[0].point, QPointF( 290.0, 380.0 ) );
      QVERIFY( !wf.document().sources[0].origin.originStale );

      // Topology check runs cleanly on live sinks layer
      insp.runTopologyCheck();
      QCOMPARE( insp.topologyIssueCount(), 0 );

      // Multi-part / hole sink with stale paleomap origin shows "来源已更新" and part/hole count
      CatalogAsset mapAsset;
      mapAsset.id = QStringLiteral( "ui-map-d61" );
      mapAsset.type = QStringLiteral( "paleogeographic_map" );
      mapAsset.format = QStringLiteral( "gpkg" );
      mapAsset.displayName = QStringLiteral( "D61相图" );
      QVERIFY( cat->addAsset( mapAsset ) );
      CatalogVersion mv1;
      mv1.id = QStringLiteral( "ui-mv-1" );
      mv1.assetId = mapAsset.id;
      mv1.stage = QStringLiteral( "DERIVED" );
      mv1.versionNumber = 1;
      QVERIFY( cat->addVersion( mv1 ) );

      SourceSink::SinkPolygonPart hp;
      hp.exterior = QPolygonF{ { 300, 100 }, { 420, 100 }, { 420, 220 }, { 300, 220 } };
      hp.holes = { QPolygonF{ { 330, 130 }, { 360, 130 }, { 360, 160 }, { 330, 160 } } };
      SourceSink::SinkOriginProvenance snkOrigin;
      snkOrigin.kind = SourceSink::SinkOriginKind::PaleogeographicMap;
      snkOrigin.mapAssetId = mapAsset.id;
      snkOrigin.mapTitle = mapAsset.displayName;
      snkOrigin.mapVersionId = mv1.id;
      snkOrigin.featureUid = QStringLiteral( "uid-ui-1" );
      snkOrigin.faciesCode = QStringLiteral( "201" );
      QVERIFY2( wf.addSinkParts( { hp }, QStringLiteral( "河道汇" ), snkOrigin ).hasValue(), "addSinkParts" );

      CatalogVersion mv2;
      mv2.id = QStringLiteral( "ui-mv-2" );
      mv2.assetId = mapAsset.id;
      mv2.stage = QStringLiteral( "DERIVED" );
      mv2.versionNumber = 2;
      mv2.parentVersionIds = { mv1.id };
      QVERIFY( cat->addVersion( mv2 ) );

      QCOMPARE( snkTree->topLevelItemCount(), 2 );
      snkTree->setCurrentItem( snkTree->topLevelItem( 1 ) );
      QVERIFY( snkTree->topLevelItem( 1 )->text( 1 ).contains( QStringLiteral( "1部/1孔" ) ) );
      QVERIFY( snkTree->topLevelItem( 1 )->text( 2 ).contains( QStringLiteral( "来源已更新" ) ) );
      QVERIFY( sinkDetail->text().contains( QStringLiteral( "来源已更新" ) ) );
      if ( const QString dir = qEnvironmentVariable( "PALEO_UI_SCREENSHOT_DIR" ); !dir.isEmpty() )
      {
        QVERIFY( QDir().mkpath( dir ) );
        insp.resize( 380, 720 );
        insp.show();
        PaleoTheme::applyTheme( PaleoTheme::Theme::Light );
        QTest::qWait( 80 );
        insp.grab().save( QDir( dir ).filePath( QStringLiteral( "batch4_light_sourcesink_inspector.png" ) ) );
        PaleoTheme::applyTheme( PaleoTheme::Theme::Dark );
        QTest::qWait( 80 );
        insp.grab().save( QDir( dir ).filePath( QStringLiteral( "batch4_dark_sourcesink_inspector.png" ) ) );
        PaleoTheme::applyTheme( PaleoTheme::Theme::Light );
      }

      // Delete sink & source
      delSnkBtn->click();
      QCOMPARE( wf.document().sinks.size(), 1 );
      delSrcBtn->click();
      QCOMPARE( wf.document().sources.size(), 0 );
    }

    // UI 优化 P1：「编辑源方位」不再使用原生 QInputDialog；多源点时选源点与输方位合并为一个表单。
    void editAzimuthPromptsUsePaleoPromptAndCollapseChainedDialogs()
    {
      QTemporaryDir tmp;
      QVERIFY( tmp.isValid() );
      const QString projDir = tmp.path();
      DataImportService importSvc;
      importSvc.setProjectDir( projDir );
      DataCatalog *cat = importSvc.catalog();
      QVERIFY( cat != nullptr );

      SequenceFramework::Framework fw;
      fw.name = QStringLiteral( "主格架" );
      SequenceFramework::FrameworkUnit sq;
      sq.id = QStringLiteral( "sfu-1" );
      sq.name = QStringLiteral( "SQ1" );
      sq.level = SequenceFramework::UnitLevel::Sequence;
      sq.topBoundary = QStringLiteral( "T1" );
      sq.baseBoundary = QStringLiteral( "T3" );
      fw.units = { sq };
      SequenceFramework::FrameworkStore fwStore( cat, projDir );
      QString err;
      QVERIFY2( fwStore.save( fw, &err ), qPrintable( err ) );

      SourceSink::SourceSinkWorkflow wf;
      wf.setAutoSyncLayers( false );
      SourceSink::SourceSinkDrawController ctl( &wf );
      ctl.bindProject( cat, projDir, nullptr );
      QVERIFY( ctl.createOrOpenForUnit( QStringLiteral( "sfu-1" ) ).hasValue() );
      const auto a = ctl.workflow()->addSource( QPointF( 100.0, 100.0 ), 30.0, QStringLiteral( "源A" ) );
      const auto b = ctl.workflow()->addSource( QPointF( 300.0, 300.0 ), 200.0, QStringLiteral( "源B" ) );
      QVERIFY( a.hasValue() && b.hasValue() );

      struct Seen { QString objectName; bool legacy = false; QString accept; double spin = -1.0; bool switched = false; };
      Seen seen;
      QTimer::singleShot( 0, &ctl, [&seen] {
        auto *modal = QApplication::activeModalWidget();
        if ( !modal )
          return;
        seen.legacy = modal->inherits( "QInputDialog" );
        seen.objectName = modal->objectName();
        if ( auto *accept = modal->findChild<QPushButton *>( QStringLiteral( "paleoDialogAccept" ) ) )
        {
          seen.accept = accept->text();
          if ( auto *source = modal->findChild<QComboBox *>( QStringLiteral( "paleoPromptField.source" ) ) )
          {
            source->setCurrentIndex( 1 );
            if ( auto *spin = modal->findChild<QDoubleSpinBox *>( QStringLiteral( "paleoPromptField.azimuth" ) ) )
            {
              seen.switched = qFuzzyCompare( spin->value(), 200.0 );
              spin->setValue( 245.0 );
            }
          }
          accept->click();
          return;
        }
        if ( auto *d = qobject_cast<QDialog *>( modal ) )
          d->reject();
      } );
      QVERIFY( ctl.promptEditSourceAzimuth( nullptr ) );
      QVERIFY( !seen.legacy );
      QCOMPARE( seen.objectName, QStringLiteral( "paleoPromptForm" ) );
      QCOMPARE( seen.accept, QStringLiteral( "应用" ) );
      QVERIFY2( seen.switched, "切换源点后方位框应显示该源点当前方位" );
      for ( const auto &s : ctl.workflow()->document().sources )
      {
        if ( s.id == b.value() )
          QCOMPARE( s.azimuthDeg, 245.0 );
        if ( s.id == a.value() )
          QCOMPARE( s.azimuthDeg, 30.0 );
      }

      Seen single;
      QTimer::singleShot( 0, &ctl, [&single] {
        auto *modal = QApplication::activeModalWidget();
        if ( !modal )
          return;
        single.legacy = modal->inherits( "QInputDialog" );
        single.objectName = modal->objectName();
        if ( auto *spin = modal->findChild<QDoubleSpinBox *>( QStringLiteral( "paleoPromptDoubleSpin" ) ) )
          spin->setValue( 75.0 );
        if ( auto *accept = modal->findChild<QPushButton *>( QStringLiteral( "paleoDialogAccept" ) ) )
        {
          single.accept = accept->text();
          accept->click();
          return;
        }
        if ( auto *d = qobject_cast<QDialog *>( modal ) )
          d->reject();
      } );
      QVERIFY( ctl.promptEditSourceAzimuthFor( a.value(), nullptr ) );
      QVERIFY( !single.legacy );
      QCOMPARE( single.objectName, QStringLiteral( "paleoPromptDouble" ) );
      QCOMPARE( single.accept, QStringLiteral( "应用" ) );
      for ( const auto &s : ctl.workflow()->document().sources )
        if ( s.id == a.value() )
          QCOMPARE( s.azimuthDeg, 75.0 );
    }

    void controllerAndInspectorFollowTwoLevelStratigraphicUnit()
    {
      QTemporaryDir tmp;
      QVERIFY( tmp.isValid() );
      const QString projDir = tmp.path();
      DataImportService importSvc;
      importSvc.setProjectDir( projDir );
      DataCatalog *cat = importSvc.catalog();
      QVERIFY( cat != nullptr );

      paleo::strat::UnitSelection l1;
      l1.schemeId = QStringLiteral( "sch-ui" );
      l1.revision = QStringLiteral( "rev-1" );
      l1.intervalId = QStringLiteral( "int-70-72" );
      l1.topBoundary = QStringLiteral( "T70" );
      l1.bottomBoundary = QStringLiteral( "T72" );
      l1.displayName = QStringLiteral( "T70–T72" );

      paleo::strat::UnitSelection l2 = l1;
      l2.secondaryTop = QStringLiteral( "(70-72)1_charisma" );
      l2.secondaryBottom = QStringLiteral( "(70-72)7_charisma" );
      l2.displayName = QStringLiteral( "(70-72)1–(70-72)7" );

      paleo::strat::UnitSelection activeUnit = l1;
      QgisCanvasController canvasCtl;
      SourceSink::SourceSinkWorkflow wf;
      wf.setAutoSyncLayers( false );
      SourceSink::SourceSinkDrawController ctl( &wf );
      ctl.bindProject( cat, projDir, &canvasCtl );
      ctl.setStratigraphicUnitProvider( [&activeUnit]() { return activeUnit; } );

      SourceSink::SourceSinkInspectorWidget insp( &ctl );
      auto *unitLabel = insp.findChild<QLabel *>( QStringLiteral( "ssInspectorUnitLabel" ) );
      auto *bindBtn = insp.findChild<QPushButton *>( QStringLiteral( "ssInspectorBindCurrentUnitBtn" ) );
      QVERIFY( unitLabel != nullptr );
      QVERIFY( bindBtn != nullptr );

      // Initially no doc open, prompt shows selected L1 unit + bind button
      insp.refresh();
      QVERIFY( unitLabel->text().contains( QStringLiteral( "[一级]" ) ) );
      QVERIFY( unitLabel->text().contains( QStringLiteral( "T70–T72" ) ) );
      QVERIFY( !bindBtn->isHidden() );

      // Clicking bind button creates L1 source-sink bound to L1
      bindBtn->click();
      QVERIFY( wf.hasActiveDocument() );
      QCOMPARE( wf.document().binding.stratLevel, 1 );
      const QString l1AssetId = wf.activeAssetId();
      QVERIFY( bindBtn->isHidden() );

      // Switching activeUnit to L2 closes clean L1 doc automatically
      activeUnit = l2;
      ctl.onActiveStratigraphicUnitChanged( l2 );
      QVERIFY( !wf.hasActiveDocument() );
      QVERIFY( unitLabel->text().contains( QStringLiteral( "[二级]" ) ) );
      QVERIFY( unitLabel->text().contains( QStringLiteral( "(70-72)1–(70-72)7" ) ) );
      QVERIFY( !bindBtn->isHidden() );

      // Creating L2 source-sink binds to L2; switching back to L1 reopens existing L1 doc
      QVERIFY2( ctl.createOrOpenForStratigraphicUnit( l2 ).hasValue(), "create L2" );
      QCOMPARE( wf.document().binding.stratLevel, 2 );
      const QString l2AssetId = wf.activeAssetId();
      QVERIFY( l2AssetId != l1AssetId );

      activeUnit = l1;
      ctl.onActiveStratigraphicUnitChanged( l1 );
      QVERIFY( wf.hasActiveDocument() );
      QCOMPARE( wf.activeAssetId(), l1AssetId );
      QVERIFY( bindBtn->isHidden() );

      // Dirty L1 doc must NOT be silently closed when switching to L2; inspector warns instead
      QVERIFY( wf.addSource( QPointF( 10, 20 ), 45.0, QStringLiteral( "脏源" ) ).hasValue() );
      QVERIFY( wf.isDirty() );
      activeUnit = l2;
      ctl.onActiveStratigraphicUnitChanged( l2 );
      QVERIFY( wf.hasActiveDocument() );
      QCOMPARE( wf.activeAssetId(), l1AssetId );
      QVERIFY( unitLabel->text().contains( QStringLiteral( "不一致" ) ) );
      QVERIFY( !bindBtn->isHidden() );
    }
};

QTEST_MAIN( TstSourceSinkUi )
#include "tst_sourcesink_ui.moc"

// 层：视图
#include "sourcesinkdrawcontroller.h"
#include "sourcesinkmarkerimportdialog.h"
#include "notifications/paleonotify.h"
#include "paleoprompt.h"

#include "../catalog/datacatalog.h"
#include "../catalog/sourcesinkstore.h"
#include "../qgis/qgiscanvascontroller.h"
#include "../qgis/sourcesinklayerops.h"

#include <QDialog>
#include <QGuiApplication>
#include <QMessageBox>
#include <QPushButton>
#include "paleofiledialog.h"
#include <QFileInfo>
#include <QScopedValueRollback>
#include <QSet>

namespace SourceSink
{

SourceSinkDrawController::SourceSinkDrawController( SourceSinkWorkflow *workflow, QObject *parent )
  : QObject( parent )
  , m_wf( workflow )
  , m_toolHost( new SourceSinkCanvasToolHost( this ) )
{
  if ( m_wf )
  {
    connect( m_wf, &SourceSinkWorkflow::statusMessage, this, &SourceSinkDrawController::statusMessage );
    connect( m_wf, &SourceSinkWorkflow::documentChanged, this, &SourceSinkDrawController::documentChanged );
    connect( m_wf, &SourceSinkWorkflow::documentChanged, this, [this]() { syncEditSources(); } );
    connect( m_wf, &SourceSinkWorkflow::versionCommitted, this, &SourceSinkDrawController::versionCommitted );
    connect( m_wf, &SourceSinkWorkflow::originJumpRequested, this,
             [this]( const QString &sectionId, const QString &markerId,
                     const QPointF &localPoint, double twtMs ) {
               if ( m_originJumpHandler )
                 m_originJumpHandler( sectionId, markerId, localPoint, twtMs );
               emit originJumpRequested( sectionId, markerId, localPoint, twtMs );
             } );
  }

  connect( m_toolHost, &SourceSinkCanvasToolHost::sourceCapturedWithOrigin, this,
           [this]( const QPointF &localPt, double azimuthDeg, const SourceOriginProvenance &origin ) {
             if ( !m_wf )
               return;
             const QString name = origin.isSeismicMarker() ? origin.markerLabel : QString();
             const auto res = m_wf->addSource( localPt, azimuthDeg, name, QString(), QString(), origin );
             if ( !res && !res.message().isEmpty() )
               emit statusMessage( res.message() );
             else if ( res && origin.isSeismicMarker() )
               emit statusMessage( tr( "已从地震标注点「%1」创建源点并记录溯源（方位角 %2°）" )
                                       .arg( origin.markerLabel ).arg( azimuthDeg, 0, 'f', 1 ) );
           } );
  connect( m_toolHost, &SourceSinkCanvasToolHost::sinkPartsCaptured, this,
           [this]( const QVector<SinkPolygonPart> &localParts ) {
             if ( !m_wf || localParts.isEmpty() )
               return;
             const auto res = m_wf->addSinkParts( localParts );
             if ( !res && !res.message().isEmpty() )
               emit statusMessage( res.message() );
           } );
  connect( m_toolHost, &SourceSinkCanvasToolHost::captureAborted, this, [this]() {
    emit drawingStateChanged( false );
    emit statusMessage( tr( "已结束源汇绘制" ) );
    resumeEditModeAfterDrawing();
  } );
  connect( m_toolHost, &SourceSinkCanvasToolHost::editAzimuthChanged, this,
           [this]( const QString &sourceId, double azimuthDeg ) {
             const auto res = editSourceAzimuth( sourceId, azimuthDeg );
             if ( !res && !res.message().isEmpty() )
               emit statusMessage( res.message() );
           } );
  connect( m_toolHost, &SourceSinkCanvasToolHost::editPositionChanged, this,
           [this]( const QString &sourceId, const QPointF &localPt ) {
             if ( !m_wf ) return;
             const auto res = m_wf->updateSourcePosition( sourceId, localPt );
             if ( !res && !res.message().isEmpty() )
               emit statusMessage( res.message() );
           } );
  connect( m_toolHost, &SourceSinkCanvasToolHost::editNumericAzimuthRequested, this,
           [this]( const QString &sourceId ) {
             promptEditSourceAzimuthFor( sourceId, nullptr );
           } );
  connect( m_toolHost, &SourceSinkCanvasToolHost::editSelectionChanged, this,
           [this]( const QString &sourceId ) {
             if ( !m_wf || sourceId.isEmpty() )
               return;
             for ( const SourceFeature &s : m_wf->document().sources )
             {
               if ( s.id == sourceId )
               {
                 emit statusMessage( tr( "已选中源点 %1（方位角 %2°）：拖曳黄色旋转手柄调整方向，双击手柄或度数标签输入度数，←/→ 微调 1°" )
                                         .arg( s.name ).arg( s.azimuthDeg, 0, 'f', 1 ) );
                 break;
               }
             }
           } );
  connect( m_toolHost, &SourceSinkCanvasToolHost::editSessionEnded, this, [this]() {
    if ( m_editModeWanted && !isDrawing() )
    {
      m_editModeWanted = false;
      emit editModeChanged( false );
    }
  } );
  connect( m_toolHost, &SourceSinkCanvasToolHost::captureError, this, [this]( const QString &msg ) {
    emit statusMessage( msg );
  } );
}

SourceSinkDrawController::~SourceSinkDrawController()
{
  stopDrawing();
}

void SourceSinkDrawController::bindProject( DataCatalog *catalog, const QString &projectDir,
                                            QgisCanvasController *canvasCtl,
                                            QgisLayerService *layerSvc,
                                            QgisEditingService *editingSvc )
{
  stopDrawing();
  leaveEditMode();
  m_canvasCtl = canvasCtl;
  setEditingService( editingSvc );
  if ( m_wf )
  {
    m_wf->setCanvasController( canvasCtl );
    m_wf->setLayerService( layerSvc );
    m_wf->bindProject( catalog, projectDir );
  }
}

void SourceSinkDrawController::setEditingService( QgisEditingService *editingSvc )
{
  if ( m_wf ) m_wf->setEditingService( editingSvc );
  if ( m_toolHost ) m_toolHost->setEditingService( editingSvc );
}

void SourceSinkDrawController::setManagedEditStarter( std::function<bool( const QString &layerId )> starter )
{
  m_hasManagedToolbar = static_cast<bool>( starter );
  if ( m_wf ) m_wf->setManagedEditStarter( starter );
  if ( m_toolHost ) m_toolHost->setManagedEditStarter( std::move( starter ) );
}

void SourceSinkDrawController::setLayerSelector( std::function<void( const QString &paleoLayerId )> selector )
{
  m_layerSelector = std::move( selector );
}

void SourceSinkDrawController::setDirtyUnitSwitchPrompter(
    std::function<DirtyUnitSwitchChoice( const QString &, const QString & )> prompter )
{
  m_dirtySwitchPrompter = std::move( prompter );
}

bool SourceSinkDrawController::createOrOpenLayersFromTree( QWidget *parent, const QString &kind )
{
  if ( !m_wf ) return false;
  if ( !m_wf->hasActiveDocument() && !promptNewOrOpen( parent ) ) return false;
  const QString unitId = m_wf->document().binding.unitId;
  const QString targetKey = ( kind == QLatin1String( "sinks" ) )
                                ? QStringLiteral( "source_sink.%1.sinks" ).arg( unitId )
                                : QStringLiteral( "source_sink.%1.sources" ).arg( unitId );
  if ( m_layerSelector ) m_layerSelector( targetKey );
  emit statusMessage( kind == QLatin1String( "sinks" )
                          ? tr( "已就绪汇图层：点击顶部铅笔「编辑」开关即可直接绘制汇多边形" )
                          : tr( "已就绪源图层：点击顶部铅笔「编辑」开关即可直接绘制源箭头" ) );
  return true;
}

paleo::Result<QStringList> SourceSinkDrawController::importSinksFromSelectedFacies( QWidget *parent )
{
  if ( !m_wf )
    return paleo::Result<QStringList>::error( QStringLiteral( "sourcesink.no_workflow" ),
                                              QStringLiteral( "源汇工作流未初始化" ) );
  if ( !m_wf->hasActiveDocument() && parent && !promptNewOrOpen( parent ) )
    return paleo::Result<QStringList>::error( QStringLiteral( "sourcesink.no_document" ),
                                              QStringLiteral( "请先新建或打开一个源汇系统" ) );
  const auto res = m_wf->importSinksFromSelectedFacies();
  if ( !res && !res.message().isEmpty() )
  {
    emit statusMessage( res.message() );
    if ( parent )
      PaleoNotify::warning( parent, tr( "从古地理图取汇" ), res.message() );
  }
  return res;
}

paleo::VoidResult SourceSinkDrawController::setReadOnly( bool readOnly )
{
  paleo::VoidResult r = paleo::VoidResult::ok( {} );
  if ( m_wf )
    r = m_wf->setReadOnly( readOnly );
  if ( readOnly )
  {
    // 刷盘失败时只读切换整体不生效（工作流/会话/图层保持可写），
    // 此时不能拆画布编辑工具，否则 UI 落在“实际可写但工具被停”的不一致态。
    if ( !r )
      return r;
    stopDrawing();
    // 只读期间暂停画布编辑工具，但保留编辑意图，恢复可写后回到编辑模式。
    const bool was = m_toolHost && m_toolHost->isEditSessionActive();
    if ( m_toolHost )
      m_toolHost->stopEditSession();
    if ( was )
      emit editModeChanged( false );
  }
  else if ( m_wf && m_wf->hasActiveDocument() )
  {
    resumeEditModeAfterDrawing();
  }
  return r;
}

bool SourceSinkDrawController::isReadOnly() const
{
  return !m_wf || m_wf->isReadOnly();
}

void SourceSinkDrawController::setStratigraphicUnitProvider(
    std::function<paleo::strat::UnitSelection()> provider )
{
  m_stratUnitProvider = std::move( provider );
  emit stratigraphicUnitChanged();
}

paleo::strat::UnitSelection SourceSinkDrawController::activeStratigraphicUnit() const
{
  return m_stratUnitProvider ? m_stratUnitProvider() : paleo::strat::UnitSelection{};
}

void SourceSinkDrawController::onActiveStratigraphicUnitChanged(
    const paleo::strat::UnitSelection &unit )
{
  if ( unit.isValid() && m_wf && m_wf->catalog() && !m_wf->projectDir().isEmpty() )
  {
    const QString unitKey = paleo::strat::layerToken( unit );
    if ( m_wf->hasActiveDocument() && m_wf->document().binding.unitId == unitKey )
    {
      emit documentChanged();
      emit stratigraphicUnitChanged();
      return;
    }
    bool allowSwitch = !m_wf->isDirty();
    if ( !allowSwitch && ( m_dirtySwitchPrompter || QGuiApplication::platformName() != QLatin1String( "offscreen" ) ) )
    {
      const QString curTitle = m_wf->document().title, nextLabel = stratigraphicDisplayPath( unit );
      DirtyUnitSwitchChoice choice = DirtyUnitSwitchChoice::Stay;
      if ( m_dirtySwitchPrompter ) choice = m_dirtySwitchPrompter( curTitle, nextLabel );
      else {
        QMessageBox box( QMessageBox::Question, tr( "切换地层单元" ),
                         tr( "当前源汇系统「%1」存在未保存修改，切换到「%2」前如何处理？" ).arg( curTitle, nextLabel ) );
        auto *saveBtn = box.addButton( tr( "保存并切换" ), QMessageBox::AcceptRole );
        auto *discardBtn = box.addButton( tr( "放弃修改并切换" ), QMessageBox::DestructiveRole );
        box.addButton( tr( "留在当前层段" ), QMessageBox::RejectRole );
        box.exec();
        if ( box.clickedButton() == saveBtn ) choice = DirtyUnitSwitchChoice::SaveAndSwitch;
        else if ( box.clickedButton() == discardBtn ) choice = DirtyUnitSwitchChoice::DiscardAndSwitch;
      }
      if ( choice == DirtyUnitSwitchChoice::SaveAndSwitch ) allowSwitch = commitVersion().hasValue();
      else if ( choice == DirtyUnitSwitchChoice::DiscardAndSwitch ) { stopDrawing(); leaveEditMode(); m_wf->discardAndCloseActiveDocument(); allowSwitch = true; }
    }
    if ( allowSwitch )
    {
      SourceSinkStore store( m_wf->catalog(), m_wf->projectDir() );
      const QString existingId = store.assetIdForUnit( unitKey );
      if ( !existingId.isEmpty() ) { stopDrawing(); leaveEditMode(); (void)openAsset( existingId ); }
      else if ( m_wf->hasActiveDocument() ) { stopDrawing(); leaveEditMode(); m_wf->closeActiveDocumentIfClean(); }
    }
  }
  emit stratigraphicUnitChanged();
}

void SourceSinkDrawController::setFrameworkUnitProvider( std::function<QString()> provider )
{
  m_unitProvider = std::move( provider );
}

void SourceSinkDrawController::setSeismicMarkerProvider(
    std::function<QVector<SeismicMarkerSeed>()> provider )
{
  m_markerProvider = std::move( provider );
}

void SourceSinkDrawController::setOriginJumpHandler(
    std::function<void( const QString &, const QString &, const QPointF &, double )> handler )
{
  m_originJumpHandler = std::move( handler );
}

paleo::VoidResult SourceSinkDrawController::createOrOpenForStratigraphicUnit(
    const paleo::strat::UnitSelection &unit )
{
  if ( !m_wf )
    return paleo::VoidResult::error( QStringLiteral( "sourcesink.no_workflow" ), QStringLiteral( "源汇工作流未初始化" ) );
  const paleo::VoidResult res = m_wf->createOrOpenForStratigraphicUnit( unit );
  if ( res ) {
    (void)refreshOriginStaleStates();
    if ( m_hasManagedToolbar ) { if ( m_layerSelector ) m_layerSelector( QStringLiteral( "source_sink.%1.sources" ).arg( m_wf->document().binding.unitId ) ); }
    else (void)enterEditMode();
  }
  return res;
}

paleo::VoidResult SourceSinkDrawController::createOrOpenForUnit( const QString &unitId )
{
  if ( !m_wf )
    return paleo::VoidResult::error( QStringLiteral( "sourcesink.no_workflow" ), QStringLiteral( "源汇工作流未初始化" ) );
  const paleo::VoidResult res = m_wf->createOrOpenForUnit( unitId );
  if ( res ) {
    (void)refreshOriginStaleStates();
    if ( m_hasManagedToolbar ) { if ( m_layerSelector ) m_layerSelector( QStringLiteral( "source_sink.%1.sources" ).arg( m_wf->document().binding.unitId ) ); }
    else (void)enterEditMode();
  }
  return res;
}

paleo::VoidResult SourceSinkDrawController::openAsset( const QString &assetId )
{
  if ( !m_wf )
    return paleo::VoidResult::error( QStringLiteral( "sourcesink.no_workflow" ), QStringLiteral( "源汇工作流未初始化" ) );
  const paleo::VoidResult res = m_wf->openAsset( assetId );
  if ( res ) {
    (void)refreshOriginStaleStates();
    if ( m_hasManagedToolbar ) { if ( m_layerSelector ) m_layerSelector( QStringLiteral( "source_sink.%1.sources" ).arg( m_wf->document().binding.unitId ) ); }
    else (void)enterEditMode();
  }
  return res;
}

paleo::VoidResult SourceSinkDrawController::startDrawSource()
{
  if ( isReadOnly() )
  {
    const QString msg = tr( "工程处于只读状态，禁止绘制源点" );
    emit statusMessage( msg );
    return paleo::VoidResult::error( QStringLiteral( "sourcesink.read_only" ), msg );
  }
  if ( !m_wf || !m_wf->hasActiveDocument() )
  {
    const QString msg = tr( "请先选择地层格架单元并新建或打开源汇系统" );
    emit statusMessage( msg );
    return paleo::VoidResult::error( QStringLiteral( "sourcesink.no_document" ), msg );
  }
  const paleo::VoidResult res =
      m_toolHost->startSourceCapture( m_canvasCtl.data(), m_wf->document().binding.unitId );
  if ( !res )
  {
    if ( !res.message().isEmpty() )
      emit statusMessage( res.message() );
    return res;
  }
  emit drawingStateChanged( true );
  emit statusMessage( tr( "绘制源：左键落点并拖曳确定方位（写入 azimuthDeg 属性），右键或 Esc 退出" ) );
  return paleo::VoidResult::ok( {} );
}

paleo::VoidResult SourceSinkDrawController::startDrawSink()
{
  if ( isReadOnly() )
  {
    const QString msg = tr( "工程处于只读状态，禁止绘制汇多边形" );
    emit statusMessage( msg );
    return paleo::VoidResult::error( QStringLiteral( "sourcesink.read_only" ), msg );
  }
  if ( !m_wf || !m_wf->hasActiveDocument() )
  {
    const QString msg = tr( "请先选择地层格架单元并新建或打开源汇系统" );
    emit statusMessage( msg );
    return paleo::VoidResult::error( QStringLiteral( "sourcesink.no_document" ), msg );
  }
  const paleo::VoidResult res =
      m_toolHost->startSinkCapture( m_canvasCtl.data(), m_wf->document().binding.unitId );
  if ( !res )
  {
    if ( !res.message().isEmpty() )
      emit statusMessage( res.message() );
    return res;
  }
  emit drawingStateChanged( true );
  emit statusMessage( tr( "绘制汇：左键逐点绘制多边形，右键完成，Esc 退出" ) );
  return paleo::VoidResult::ok( {} );
}

void SourceSinkDrawController::stopDrawing()
{
  if ( m_toolHost && m_toolHost->isCapturing() )
  {
    m_toolHost->stopCapture();
    emit drawingStateChanged( false );
    resumeEditModeAfterDrawing();
  }
}

bool SourceSinkDrawController::isDrawing() const
{
  return m_toolHost && m_toolHost->isCapturing();
}

paleo::VoidResult SourceSinkDrawController::editSourceAzimuth( const QString &sourceId, double azimuthDeg )
{
  if ( !m_wf )
    return paleo::VoidResult::error( QStringLiteral( "sourcesink.no_workflow" ),
                                     QStringLiteral( "源汇工作流未初始化" ) );
  return m_wf->updateSourceAzimuth( sourceId, azimuthDeg );
}

paleo::Result<QString> SourceSinkDrawController::addSourceFromSeismicMarker( const QString &sectionId,
                                                                             const QString &markerId,
                                                                             QWidget *parent )
{
  if ( isReadOnly() )
  {
    const QString msg = tr( "工程处于只读状态，禁止添加源点" );
    emit statusMessage( msg );
    return paleo::Result<QString>::error( QStringLiteral( "sourcesink.read_only" ), msg );
  }
  if ( !m_wf )
    return paleo::Result<QString>::error( QStringLiteral( "sourcesink.no_workflow" ),
                                          QStringLiteral( "源汇工作流未初始化" ) );
  if ( !m_wf->hasActiveDocument() && !ensureFrameworkAndDocument( parent ) )
    return paleo::Result<QString>::error( QStringLiteral( "sourcesink.no_document" ),
                                          tr( "请先选择地层格架单元并新建或打开源汇系统" ) );
  if ( !m_markerProvider )
    return paleo::Result<QString>::error( QStringLiteral( "sourcesink.no_marker_provider" ),
                                          tr( "未接线地震标注数据源" ) );
  const QVector<SeismicMarkerSeed> seeds = m_markerProvider();
  for ( const SeismicMarkerSeed &seed : seeds )
  {
    if ( seed.sectionId == sectionId && seed.markerId == markerId )
    {
      const auto res = m_wf->addSourceFromSeismicMarker( seed, 0.0 );
      if ( res )
      {
        (void)enterEditMode();
        selectEditSource( res.value() );
      }
      else if ( !res.message().isEmpty() )
      {
        emit statusMessage( res.message() );
      }
      return res;
    }
  }
  const QString msg = tr( "未找到对应的地震剖面标注点" );
  emit statusMessage( msg );
  return paleo::Result<QString>::error( QStringLiteral( "sourcesink.origin_marker_missing" ), msg );
}

int SourceSinkDrawController::refreshOriginStaleStates()
{
  if ( !m_wf || !m_wf->hasActiveDocument() || !m_markerProvider || m_refreshingOrigins )
    return 0;
  QScopedValueRollback<bool> guard( m_refreshingOrigins, true );
  const QVector<SeismicMarkerSeed> seeds = m_markerProvider();
  const auto lookup = [&seeds]( const QString &secId,
                                const QString &mkId ) -> std::optional<SeismicMarkerSeed> {
    for ( const SeismicMarkerSeed &seed : seeds )
      if ( seed.sectionId == secId && seed.markerId == mkId )
        return seed;
    return std::nullopt;
  };
  return m_wf->refreshOriginStaleStates( lookup );
}

paleo::VoidResult SourceSinkDrawController::realignSourceToOrigin( const QString &sourceId )
{
  if ( !m_wf )
    return paleo::VoidResult::error( QStringLiteral( "sourcesink.no_workflow" ),
                                     QStringLiteral( "源汇工作流未初始化" ) );
  if ( !m_markerProvider )
    return paleo::VoidResult::error( QStringLiteral( "sourcesink.no_marker_provider" ),
                                     tr( "未接线地震标注数据源" ) );
  const QVector<SeismicMarkerSeed> seeds = m_markerProvider();
  const auto lookup = [&seeds]( const QString &secId,
                                const QString &mkId ) -> std::optional<SeismicMarkerSeed> {
    for ( const SeismicMarkerSeed &seed : seeds )
      if ( seed.sectionId == secId && seed.markerId == mkId )
        return seed;
    return std::nullopt;
  };
  const paleo::VoidResult res = m_wf->realignSourceToOrigin( sourceId, lookup );
  if ( !res && !res.message().isEmpty() )
    emit statusMessage( res.message() );
  return res;
}

paleo::VoidResult SourceSinkDrawController::jumpToSourceOrigin( const QString &sourceId )
{
  if ( !m_wf )
    return paleo::VoidResult::error( QStringLiteral( "sourcesink.no_workflow" ),
                                     QStringLiteral( "源汇工作流未初始化" ) );
  const paleo::VoidResult res = m_wf->requestJumpToSourceOrigin( sourceId );
  if ( !res && !res.message().isEmpty() )
    emit statusMessage( res.message() );
  return res;
}

bool SourceSinkDrawController::promptImportFromSeismicMarkers( QWidget *parent )
{
  if ( isReadOnly() )
  {
    const QString msg = tr( "工程处于只读状态，禁止引入地震源点" );
    emit statusMessage( msg );
    return false;
  }
  if ( !m_wf || ( !m_wf->hasActiveDocument() && !ensureFrameworkAndDocument( parent ) ) )
    return false;
  if ( !m_markerProvider )
  {
    emit statusMessage( tr( "未接线地震标注数据源" ) );
    return false;
  }
  const QVector<SeismicMarkerSeed> candidates = m_markerProvider();
  if ( candidates.isEmpty() )
  {
    const QString msg = tr( "当前工程尚无可供引入的地震剖面标注点" );
    emit statusMessage( msg );
    return false;
  }
  QSet<QString> linked;
  for ( const SourceFeature &s : m_wf->document().sources )
  {
    if ( s.origin.isSeismicMarker() )
      linked.insert( SourceSinkMarkerImportDialog::originKey( s.origin.sectionId, s.origin.markerId ) );
  }
  SourceSinkMarkerImportDialog dlg( candidates, linked, m_wf->document().binding.unitId, parent );
  if ( dlg.exec() != QDialog::Accepted )
    return false;
  const QVector<SeismicMarkerSeed> chosen = dlg.selectedSeeds();
  if ( chosen.isEmpty() )
    return false;
  const auto res = m_wf->addSourcesFromSeismicMarkers( chosen, dlg.defaultAzimuthDeg(), true );
  if ( !res )
  {
    PaleoNotify::warning( parent, tr( "引入地震源点失败" ), res.message() );
    emit statusMessage( res.message() );
    return false;
  }
  if ( !res.value().isEmpty() )
  {
    (void)enterEditMode();
    selectEditSource( res.value().first() );
  }
  return true;
}


paleo::VoidResult SourceSinkDrawController::enterEditMode()
{
  if ( isReadOnly() )
  {
    const QString msg = tr( "工程处于只读状态，源汇系统以只读方式打开，不显示旋转手柄" );
    return paleo::VoidResult::error( QStringLiteral( "sourcesink.read_only" ), msg );
  }
  if ( !m_wf || !m_wf->hasActiveDocument() )
    return paleo::VoidResult::error( QStringLiteral( "sourcesink.no_document" ),
                                     tr( "请先打开或新建一个源汇系统" ) );
  m_editModeWanted = true;
  if ( isDrawing() || !m_canvasCtl )
    return paleo::VoidResult::ok( {} ); // 绘制中稍后恢复；无画布（测试/无界面）时仅记录编辑意图
  const bool wasActive = m_toolHost->isEditSessionActive();
  const paleo::VoidResult res = m_toolHost->startEditSession( m_canvasCtl.data() );
  if ( !res )
  {
    m_editModeWanted = false;
    return res;
  }
  syncEditSources();
  if ( !wasActive )
  {
    emit editModeChanged( true );
    emit statusMessage( tr( "源汇编辑模式：点击源点显示旋转手柄，拖曳手柄调整方向，双击手柄或度数标签输入度数" ) );
  }
  return paleo::VoidResult::ok( {} );
}

void SourceSinkDrawController::leaveEditMode()
{
  const bool was = m_editModeWanted;
  m_editModeWanted = false;
  if ( m_toolHost && m_toolHost->isEditSessionActive() )
    m_toolHost->stopEditSession();
  if ( was )
    emit editModeChanged( false );
}

bool SourceSinkDrawController::isEditMode() const
{
  return m_editModeWanted && m_toolHost && m_toolHost->isEditSessionActive();
}

bool SourceSinkDrawController::isRotationHandleVisible() const
{
  return m_toolHost && m_toolHost->rotationHandleVisible();
}

QString SourceSinkDrawController::selectedEditSourceId() const
{
  return m_toolHost ? m_toolHost->selectedEditSourceId() : QString();
}

void SourceSinkDrawController::selectEditSource( const QString &sourceId )
{
  if ( m_toolHost )
    m_toolHost->selectEditSource( sourceId );
}

void SourceSinkDrawController::syncEditSources()
{
  if ( !m_toolHost || !m_wf )
    return;
  QVector<QPair<QString, QPointF>> pts;
  QVector<double> azs;
  if ( m_wf->hasActiveDocument() )
  {
    for ( const SourceFeature &s : m_wf->document().sources )
    {
      pts.append( qMakePair( s.id, s.point ) );
      azs.append( s.azimuthDeg );
    }
  }
  m_toolHost->setEditSources( pts, azs );
}

void SourceSinkDrawController::resumeEditModeAfterDrawing()
{
  if ( !m_editModeWanted || isDrawing() || isReadOnly() || !m_wf || !m_wf->hasActiveDocument() )
    return;
  if ( !m_canvasCtl )
    return;
  if ( m_toolHost->startEditSession( m_canvasCtl.data() ) )
  {
    syncEditSources();
    emit editModeChanged( true );
  }
}

bool SourceSinkDrawController::promptEditSourceAzimuthFor( const QString &sourceId, QWidget *parent )
{
  if ( isReadOnly() )
  {
    const QString msg = tr( "工程处于只读状态，禁止修改源方位角" );
    emit statusMessage( msg );
    return false;
  }
  if ( !m_wf || !m_wf->hasActiveDocument() )
    return false;
  for ( const SourceFeature &s : m_wf->document().sources )
  {
    if ( s.id != sourceId )
      continue;
    PaleoPrompt::DoubleOptions azOpt;
    azOpt.value = s.azimuthDeg;
    azOpt.minimum = -360.0;
    azOpt.maximum = 720.0;
    azOpt.decimals = 1;
    azOpt.suffix = tr( "°" );
    azOpt.acceptText = tr( "应用" );
    const auto newAz = PaleoPrompt::getDouble(
        parent, tr( "编辑源方位角" ),
        tr( "源点「%1」方位角属性 azimuthDeg（0°–360°，正北 0° 顺时针）：" ).arg( s.name ), azOpt );
    if ( !newAz )
      return false;
    const paleo::VoidResult res = editSourceAzimuth( s.id, *newAz );
    if ( !res )
    {
      PaleoNotify::warning( parent, tr( "编辑源方位角失败" ), res.message() );
      emit statusMessage( res.message() );
      return false;
    }
    return true;
  }
  emit statusMessage( tr( "未找到源点：%1" ).arg( sourceId ) );
  return false;
}

paleo::Result<CommitResult> SourceSinkDrawController::commitVersion()
{
  if ( !m_wf )
    return paleo::Result<CommitResult>::error( QStringLiteral( "sourcesink.no_workflow" ),
                                               QStringLiteral( "源汇工作流未初始化" ) );
  return m_wf->commitVersion();
}

paleo::Result<CommitResult> SourceSinkDrawController::publishVersion( bool registerMapExport )
{
  if ( !m_wf )
    return paleo::Result<CommitResult>::error( QStringLiteral( "sourcesink.no_workflow" ),
                                               QStringLiteral( "源汇工作流未初始化" ) );
  return m_wf->publishVersion( registerMapExport );
}

paleo::Result<QStringList> SourceSinkDrawController::exportVector( const QString &destPath,
                                                                   const QString &format ) const
{
  if ( !m_wf )
    return paleo::Result<QStringList>::error( QStringLiteral( "sourcesink.no_workflow" ),
                                              QStringLiteral( "源汇工作流未初始化" ) );
  return m_wf->exportVector( destPath, format );
}

QString SourceSinkDrawController::chooseFrameworkUnitInteractive( QWidget *parent )
{
  if ( m_unitProvider )
  {
    const QString preset = m_unitProvider().trimmed();
    if ( !preset.isEmpty() )
      return preset;
  }
  if ( !m_wf )
    return QString();
  const auto units = m_wf->availableUnits();
  if ( units.isEmpty() )
    return QString();
  if ( units.size() == 1 )
    return units.first().id;

  QStringList labels;
  QStringList ids;
  QSet<QString> usedLabels;
  for ( const auto &u : units )
  {
    const QString path = m_wf->unitDisplayPath( u.id );
    QString label = path.isEmpty() ? u.name : path;
    if ( usedLabels.contains( label ) ) // 重名标签追加唯一 id，避免 indexOf 回查选错
      label += QStringLiteral( "（%1）" ).arg( u.id );
    usedLabels.insert( label );
    labels.append( label );
    ids.append( u.id );
  }
  PaleoPrompt::ItemOptions unitOpt;
  unitOpt.acceptText = tr( "选择" );
  const auto picked = PaleoPrompt::getItem(
      parent, tr( "选择地层格架单元" ),
      tr( "源汇系统归属在具体地层格架单元下，请选择单元：" ),
      labels, unitOpt );
  if ( !picked )
    return QString();
  const int idx = labels.indexOf( *picked );
  return ( idx >= 0 && idx < ids.size() ) ? ids[idx] : QString();
}

bool SourceSinkDrawController::ensureFrameworkAndDocument( QWidget *parent )
{
  const paleo::strat::UnitSelection activeUnit = activeStratigraphicUnit();
  if ( activeUnit.isValid() )
  {
    const paleo::VoidResult res = createOrOpenForStratigraphicUnit( activeUnit );
    if ( !res )
    {
      PaleoNotify::warning( parent, tr( "源汇系统" ), res.message() );
      emit statusMessage( res.message() );
      return false;
    }
    return true;
  }
  if ( !m_wf || !m_wf->hasFramework() )
  {
    const QString msg = tr( "请先在顶部选择地震层段（一级/二级），或在「地层对比 / 地层格架」中创建地层格架并划分单元。" );
    emit statusMessage( msg );
    return false;
  }
  const QString unitId = chooseFrameworkUnitInteractive( parent );
  if ( unitId.isEmpty() )
    return false;
  const paleo::VoidResult res = createOrOpenForUnit( unitId );
  if ( !res )
  {
    PaleoNotify::warning( parent, tr( "源汇系统" ), res.message() );
    emit statusMessage( res.message() );
    return false;
  }
  return true;
}

bool SourceSinkDrawController::promptNewOrOpen( QWidget *parent )
{
  return ensureFrameworkAndDocument( parent );
}

bool SourceSinkDrawController::promptOpenExisting( QWidget *parent )
{
  const DataCatalog *cat = m_wf ? m_wf->catalog() : nullptr;
  if ( !cat )
  {
    emit statusMessage( tr( "请先打开工程" ) );
    return false;
  }
  QStringList labels;
  QStringList assetIds;
  QSet<QString> usedLabels;
  for ( const CatalogAsset &a : cat->assets() )
  {
    if ( a.type != QLatin1String( kAssetType ) )
      continue;
    const CatalogVersion v = cat->currentVersion( a.id );
    const QString unitPath = v.extra.value( QStringLiteral( "unitPath" ) ).toString();
    QString label = unitPath.isEmpty() ? a.displayName
                                       : QStringLiteral( "%1（%2）" ).arg( a.displayName, unitPath );
    if ( usedLabels.contains( label ) ) // 重名标签追加唯一 id，避免 indexOf 回查选错
      label += QStringLiteral( "（%1）" ).arg( a.id );
    usedLabels.insert( label );
    labels.append( label );
    assetIds.append( a.id );
  }
  if ( assetIds.isEmpty() )
    return ensureFrameworkAndDocument( parent );

  PaleoPrompt::ItemOptions openOpt;
  openOpt.acceptText = tr( "打开" );
  const auto picked = PaleoPrompt::getItem(
      parent, tr( "打开 / 编辑源汇系统" ),
      tr( "选择要打开编辑的源汇系统：" ),
      labels, openOpt );
  if ( !picked )
    return false;
  const int idx = labels.indexOf( *picked );
  if ( idx < 0 || idx >= assetIds.size() )
    return false;
  const paleo::VoidResult res = openAsset( assetIds[idx] );
  if ( !res )
  {
    PaleoNotify::warning( parent, tr( "打开源汇系统失败" ), res.message() );
    emit statusMessage( res.message() );
    return false;
  }
  return true;
}

bool SourceSinkDrawController::promptEditSourceAzimuth( QWidget *parent )
{
  if ( isReadOnly() )
  {
    const QString msg = tr( "工程处于只读状态，禁止修改源方位角" );
    emit statusMessage( msg );
    return false;
  }
  if ( !m_wf || !m_wf->hasActiveDocument() )
  {
    const QString msg = tr( "请先打开或新建一个源汇系统" );
    emit statusMessage( msg );
    return false;
  }
  const auto &sources = m_wf->document().sources;
  if ( sources.isEmpty() )
  {
    const QString msg = tr( "当前源汇系统尚无源点，请先点击「绘制源」添加源点" );
    emit statusMessage( msg );
    return false;
  }

  int idx = 0;
  double newAz = 0.0;
  if ( sources.size() > 1 )
  {
    // P1：原先「先选源点、再输方位」连弹两个原生输入框，合并为一个两字段表单。
    QStringList labels;
    QVector<double> azimuths;
    for ( const auto &s : sources )
    {
      labels.append( tr( "%1 · %2（当前 %3°）" )
                         .arg( s.id, s.name )
                         .arg( s.azimuthDeg, 0, 'f', 1 ) );
      azimuths.append( s.azimuthDeg );
    }
    auto sourceField = PaleoPrompt::Field::makeItem( QStringLiteral( "source" ), tr( "源点" ), labels, 0 );
    auto azField = PaleoPrompt::Field::makeReal(
        QStringLiteral( "azimuth" ), tr( "方位角 azimuthDeg" ), azimuths.first(), -360.0, 720.0, 1, tr( "°" ) );
    azField.dependsOn = QStringLiteral( "source" );
    azField.numberFor = [azimuths]( int index ) {
      return ( index >= 0 && index < azimuths.size() ) ? azimuths.at( index ) : 0.0;
    };
    PaleoPrompt::FormOptions formOpt;
    formOpt.subtitle = tr( "源方向作为点属性 azimuthDeg 存储（0°–360°，正北 0° 顺时针）" );
    formOpt.acceptText = tr( "应用" );
    const auto form = PaleoPrompt::getForm( parent, tr( "编辑源方位角" ), { sourceField, azField }, formOpt );
    if ( !form )
      return false;
    idx = form->itemIndex( QStringLiteral( "source" ) );
    if ( idx < 0 || idx >= sources.size() )
      return false;
    newAz = form->real( QStringLiteral( "azimuth" ) );
  }
  else
  {
    const SourceFeature &only = sources.first();
    PaleoPrompt::DoubleOptions azOpt;
    azOpt.value = only.azimuthDeg;
    azOpt.minimum = -360.0;
    azOpt.maximum = 720.0;
    azOpt.decimals = 1;
    azOpt.suffix = tr( "°" );
    azOpt.acceptText = tr( "应用" );
    const auto az = PaleoPrompt::getDouble(
        parent, tr( "编辑源方位角" ),
        tr( "源点「%1」方位角属性 azimuthDeg（0°–360°，正北 0° 顺时针）：" ).arg( only.name ), azOpt );
    if ( !az )
      return false;
    newAz = *az;
  }

  const SourceFeature &target = sources[idx];
  const paleo::VoidResult res = editSourceAzimuth( target.id, newAz );
  if ( !res )
  {
    PaleoNotify::warning( parent, tr( "编辑源方位角失败" ), res.message() );
    emit statusMessage( res.message() );
    return false;
  }
  return true;
}

bool SourceSinkDrawController::promptCommitVersion( QWidget *parent )
{
  if ( isReadOnly() )
  {
    const QString msg = tr( "工程处于只读状态，禁止保存源汇版本" );
    emit statusMessage( msg );
    return false;
  }
  if ( !m_wf || !m_wf->hasActiveDocument() )
  {
    const QString msg = tr( "请先打开或新建一个源汇系统" );
    emit statusMessage( msg );
    return false;
  }
  const auto res = commitVersion();
  if ( !res )
  {
    PaleoNotify::warning( parent, tr( "保存源汇版本失败" ), res.message() );
    emit statusMessage( res.message() );
    return false;
  }
  return true;
}

bool SourceSinkDrawController::promptPublishVersion( QWidget *parent )
{
  if ( isReadOnly() )
  {
    const QString msg = tr( "工程处于只读状态，禁止发布源汇成果" );
    emit statusMessage( msg );
    return false;
  }
  if ( !m_wf || !m_wf->hasActiveDocument() )
  {
    const QString msg = tr( "请先打开或新建一个源汇系统" );
    emit statusMessage( msg );
    return false;
  }
  const auto res = publishVersion( true );
  if ( !res )
  {
    PaleoNotify::warning( parent, tr( "发布源汇成果失败" ), res.message() );
    emit statusMessage( res.message() );
    return false;
  }
  return true;
}

bool SourceSinkDrawController::promptExportVector( QWidget *parent )
{
  if ( !m_wf || !m_wf->hasActiveDocument() )
  {
    emit statusMessage( tr( "请先打开或新建一个源汇系统" ) );
    return false;
  }
  QString selectedFilter;
  const QString path = PaleoFileDialog::getSaveFileName(
      parent, tr( "导出源汇系统矢量" ), QStringLiteral( "source_sink.gpkg" ),
      tr( "GeoPackage (*.gpkg);;GeoJSON (*.geojson);;ESRI Shapefile (*.shp)" ),
      &selectedFilter );
  if ( path.isEmpty() )
    return false;
  QString fmt = QFileInfo( path ).suffix().toLower();
  if ( fmt.isEmpty() )
  {
    if ( selectedFilter.contains( QStringLiteral( "geojson" ), Qt::CaseInsensitive ) )
      fmt = QStringLiteral( "geojson" );
    else if ( selectedFilter.contains( QStringLiteral( "shp" ), Qt::CaseInsensitive ) )
      fmt = QStringLiteral( "shp" );
    else
      fmt = QStringLiteral( "gpkg" );
  }
  const auto res = m_wf->exportVector( path, fmt );
  if ( !res )
  {
    PaleoNotify::warning( parent, tr( "导出源汇矢量失败" ), res.message() );
    emit statusMessage( res.message() );
    return false;
  }
  emit statusMessage( tr( "已导出源汇矢量：%1" ).arg( res.value().join( QStringLiteral( ", " ) ) ) );
  return true;
}

} // namespace SourceSink

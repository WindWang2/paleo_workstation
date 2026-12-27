// 层：视图
#include "sourcesinkinspectorwidget.h"

#include "../qgis/qgistopologyguard.h"
#include "../qgis/sourcesinknativesession.h"
#include "paleotheme.h"
#include "sourcesinkdrawcontroller.h"

#include <QDoubleSpinBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QPushButton>
#include <QSignalBlocker>
#include <QTreeWidget>
#include <QVBoxLayout>
#include <QWidget>

#include <cmath>

namespace SourceSink
{

namespace
{
constexpr int kRoleFeatureId = Qt::UserRole;
constexpr int kRoleMapX = Qt::UserRole + 1;
constexpr int kRoleMapY = Qt::UserRole + 2;

QString topologyKindLabel( paleo::editing::TopologyIssueKind kind )
{
  using K = paleo::editing::TopologyIssueKind;
  switch ( kind )
  {
    case K::InvalidGeometry: return SourceSinkInspectorWidget::tr( "无效几何" );
    case K::SelfIntersection: return SourceSinkInspectorWidget::tr( "自相交" );
    case K::UnclosedRing: return SourceSinkInspectorWidget::tr( "未闭合环" );
    case K::DuplicateVertex: return SourceSinkInspectorWidget::tr( "重复节点" );
    case K::Overlap: return SourceSinkInspectorWidget::tr( "多边形重叠" );
    case K::Sliver: return SourceSinkInspectorWidget::tr( "细小碎片" );
  }
  return SourceSinkInspectorWidget::tr( "拓扑问题" );
}

const SourceFeature *findSource( const SystemDocument &doc, const QString &id )
{
  for ( const SourceFeature &s : doc.sources )
    if ( s.id == id )
      return &s;
  return nullptr;
}

const SinkFeature *findSink( const SystemDocument &doc, const QString &id )
{
  for ( const SinkFeature &k : doc.sinks )
    if ( k.id == id )
      return &k;
  return nullptr;
}
} // namespace

SourceSinkInspectorWidget::SourceSinkInspectorWidget( SourceSinkDrawController *controller,
                                                      QWidget *parent )
  : QWidget( parent )
  , m_controller( controller )
{
  setObjectName( QStringLiteral( "sourceSinkInspectorWidget" ) );
  buildUi();
  wireSignals();
  refresh();
}

void SourceSinkInspectorWidget::buildUi()
{
  const auto &tok = PaleoTheme::tokens();
  auto *root = new QVBoxLayout( this );
  root->setContentsMargins( 0, tok.spacingXs, 0, 0 );
  root->setSpacing( tok.spacingSm );

  // ---- 1. 头部摘要与快捷操作 ----
  m_titleLabel = new QLabel( this );
  m_titleLabel->setObjectName( QStringLiteral( "ssInspectorTitle" ) );
  QFont titleFont = PaleoTheme::bodyFont( tok.bodyPt );
  titleFont.setBold( true );
  m_titleLabel->setFont( titleFont );
  m_titleLabel->setWordWrap( true );
  root->addWidget( m_titleLabel );

  m_unitLabel = new QLabel( this );
  m_unitLabel->setObjectName( QStringLiteral( "ssInspectorUnitLabel" ) );
  m_unitLabel->setWordWrap( true );
  PaleoTheme::applyThemedStyleSheet( m_unitLabel, [] {
    return QStringLiteral( "QLabel { color: %1; }" ).arg( PaleoTheme::tokens().textMuted.name() );
  } );
  root->addWidget( m_unitLabel );

  m_bindCurrentUnitBtn = new QPushButton( tr( "新建/切换到当前地层源汇" ), this );
  m_bindCurrentUnitBtn->setObjectName( QStringLiteral( "ssInspectorBindCurrentUnitBtn" ) );
  m_bindCurrentUnitBtn->hide();
  root->addWidget( m_bindCurrentUnitBtn );

  auto *quickRow = new QHBoxLayout();
  quickRow->setSpacing( tok.spacingXs );
  m_drawSourceBtn = new QPushButton( tr( "绘制源" ), this );
  m_drawSourceBtn->setObjectName( QStringLiteral( "ssInspectorDrawSourceBtn" ) );
  m_drawSinkBtn = new QPushButton( tr( "绘制汇" ), this );
  m_drawSinkBtn->setObjectName( QStringLiteral( "ssInspectorDrawSinkBtn" ) );
  m_importSeismicBtn = new QPushButton( tr( "引入源点" ), this );
  m_importSeismicBtn->setObjectName( QStringLiteral( "ssInspectorImportSeismicBtn" ) );
  m_importFaciesBtn = new QPushButton( tr( "从古地理图取汇" ), this );
  m_importFaciesBtn->setObjectName( QStringLiteral( "ssInspectorImportFaciesBtn" ) );
  quickRow->addWidget( m_drawSourceBtn );
  quickRow->addWidget( m_drawSinkBtn );
  quickRow->addWidget( m_importSeismicBtn );
  root->addLayout( quickRow );
  root->addWidget( m_importFaciesBtn );

  // ---- 2. 源列表 + 内联方位编辑 + 溯源卡片 ----
  m_sourcesTree = new QTreeWidget( this );
  m_sourcesTree->setObjectName( QStringLiteral( "ssInspectorSourcesTree" ) );
  m_sourcesTree->setRootIsDecorated( false );
  m_sourcesTree->setAlternatingRowColors( true );
  m_sourcesTree->setMaximumHeight( 150 );
  m_sourcesTree->setHeaderLabels( { tr( "源名称" ), tr( "方位角" ), tr( "来源" ) } );
  m_sourcesTree->header()->setSectionResizeMode( 0, QHeaderView::Stretch );
  m_sourcesTree->header()->setSectionResizeMode( 1, QHeaderView::ResizeToContents );
  m_sourcesTree->header()->setSectionResizeMode( 2, QHeaderView::ResizeToContents );
  root->addWidget( m_sourcesTree );

  auto *azRow = new QHBoxLayout();
  azRow->setSpacing( tok.spacingXs );
  m_azimuthSpin = new QDoubleSpinBox( this );
  m_azimuthSpin->setObjectName( QStringLiteral( "ssInspectorAzimuthSpin" ) );
  m_azimuthSpin->setRange( 0.0, 359.9 );
  m_azimuthSpin->setDecimals( 1 );
  m_azimuthSpin->setSingleStep( 5.0 );
  m_azimuthSpin->setSuffix( QStringLiteral( "°" ) );
  m_azimuthSpin->setFont( PaleoTheme::monoFont() );
  m_applyAzimuthBtn = new QPushButton( tr( "应用方位" ), this );
  m_applyAzimuthBtn->setObjectName( QStringLiteral( "ssInspectorApplyAzimuthBtn" ) );
  m_deleteSourceBtn = new QPushButton( tr( "删除源" ), this );
  m_deleteSourceBtn->setObjectName( QStringLiteral( "ssInspectorDeleteSourceBtn" ) );
  azRow->addWidget( m_azimuthSpin, 1 );
  azRow->addWidget( m_applyAzimuthBtn );
  azRow->addWidget( m_deleteSourceBtn );
  root->addLayout( azRow );

  m_provenanceCard = new QWidget( this );
  m_provenanceCard->setObjectName( QStringLiteral( "ssInspectorProvenanceCard" ) );
  PaleoTheme::applyThemedStyleSheet( m_provenanceCard, [] {
    const auto &t = PaleoTheme::tokens();
    return QStringLiteral(
        "QWidget#ssInspectorProvenanceCard { background: %1; border: 1px solid %2; border-radius: %3px; }")
        .arg( t.surfaceAlt.name(), t.border.name() )
        .arg( t.radiusMd );
  } );
  auto *provLay = new QVBoxLayout( m_provenanceCard );
  provLay->setContentsMargins( tok.spacingSm, tok.spacingXs, tok.spacingSm, tok.spacingXs );
  provLay->setSpacing( tok.spacingXs );
  m_provenanceDetailLabel = new QLabel( m_provenanceCard );
  m_provenanceDetailLabel->setObjectName( QStringLiteral( "ssInspectorProvenanceDetail" ) );
  m_provenanceDetailLabel->setWordWrap( true );
  m_provenanceStatusLabel = new QLabel( m_provenanceCard );
  m_provenanceStatusLabel->setObjectName( QStringLiteral( "ssInspectorProvenanceStatus" ) );
  m_provenanceStatusLabel->setWordWrap( true );
  auto *provBtnRow = new QHBoxLayout();
  provBtnRow->setSpacing( tok.spacingXs );
  m_jumpOriginBtn = new QPushButton( tr( "跳转剖面定位" ), m_provenanceCard );
  m_jumpOriginBtn->setObjectName( QStringLiteral( "ssInspectorJumpOriginBtn" ) );
  m_realignOriginBtn = new QPushButton( tr( "一键重新对齐" ), m_provenanceCard );
  m_realignOriginBtn->setObjectName( QStringLiteral( "ssInspectorRealignOriginBtn" ) );
  provBtnRow->addWidget( m_jumpOriginBtn );
  provBtnRow->addWidget( m_realignOriginBtn );
  provLay->addWidget( m_provenanceDetailLabel );
  provLay->addWidget( m_provenanceStatusLabel );
  provLay->addLayout( provBtnRow );
  m_provenanceCard->hide();
  root->addWidget( m_provenanceCard );

  // ---- 3. 汇列表与拓扑质检 ----
  m_sinksTree = new QTreeWidget( this );
  m_sinksTree->setObjectName( QStringLiteral( "ssInspectorSinksTree" ) );
  m_sinksTree->setRootIsDecorated( false );
  m_sinksTree->setAlternatingRowColors( true );
  m_sinksTree->setMaximumHeight( 120 );
  m_sinksTree->setHeaderLabels( { tr( "汇名称" ), tr( "形态" ), tr( "来源" ) } );
  m_sinksTree->header()->setSectionResizeMode( 0, QHeaderView::Stretch );
  m_sinksTree->header()->setSectionResizeMode( 1, QHeaderView::ResizeToContents );
  m_sinksTree->header()->setSectionResizeMode( 2, QHeaderView::ResizeToContents );
  root->addWidget( m_sinksTree );

  m_sinkDetailLabel = new QLabel( this );
  m_sinkDetailLabel->setObjectName( QStringLiteral( "ssInspectorSinkDetail" ) );
  m_sinkDetailLabel->setWordWrap( true );
  m_sinkDetailLabel->hide();
  root->addWidget( m_sinkDetailLabel );

  auto *sinkRow = new QHBoxLayout();
  sinkRow->setSpacing( tok.spacingXs );
  m_deleteSinkBtn = new QPushButton( tr( "删除汇" ), this );
  m_deleteSinkBtn->setObjectName( QStringLiteral( "ssInspectorDeleteSinkBtn" ) );
  m_topoCheckBtn = new QPushButton( tr( "检查汇拓扑" ), this );
  m_topoCheckBtn->setObjectName( QStringLiteral( "ssInspectorTopoCheckBtn" ) );
  sinkRow->addWidget( m_deleteSinkBtn );
  sinkRow->addWidget( m_topoCheckBtn );
  root->addLayout( sinkRow );

  m_topoSummaryLabel = new QLabel( this );
  m_topoSummaryLabel->setObjectName( QStringLiteral( "ssInspectorTopoSummary" ) );
  m_topoSummaryLabel->setWordWrap( true );
  m_topoSummaryLabel->hide();
  root->addWidget( m_topoSummaryLabel );

  m_topoTree = new QTreeWidget( this );
  m_topoTree->setObjectName( QStringLiteral( "ssInspectorTopologyTree" ) );
  m_topoTree->setRootIsDecorated( false );
  m_topoTree->setMaximumHeight( 110 );
  m_topoTree->setHeaderLabels( { tr( "类型" ), tr( "说明" ) } );
  m_topoTree->header()->setSectionResizeMode( 0, QHeaderView::ResizeToContents );
  m_topoTree->header()->setSectionResizeMode( 1, QHeaderView::Stretch );
  m_topoTree->hide();
  root->addWidget( m_topoTree );
}

void SourceSinkInspectorWidget::wireSignals()
{
  if ( m_controller )
  {
    connect( m_controller, &SourceSinkDrawController::documentChanged,
             this, &SourceSinkInspectorWidget::refresh );
    connect( m_controller, &SourceSinkDrawController::stratigraphicUnitChanged,
             this, &SourceSinkInspectorWidget::refresh );
    connect( m_controller, &SourceSinkDrawController::editModeChanged,
             this, &SourceSinkInspectorWidget::updateActionStates );
  }
  connect( m_bindCurrentUnitBtn, &QPushButton::clicked, this, [this] {
    if ( !m_controller ) return;
    const auto unit = m_controller->activeStratigraphicUnit();
    if ( unit.isValid() )
      (void)m_controller->createOrOpenForStratigraphicUnit( unit );
  } );
  connect( m_drawSourceBtn, &QPushButton::clicked, this, [this] {
    if ( m_controller ) (void)m_controller->startDrawSource();
  } );
  connect( m_drawSinkBtn, &QPushButton::clicked, this, [this] {
    if ( m_controller ) (void)m_controller->startDrawSink();
  } );
  connect( m_importSeismicBtn, &QPushButton::clicked, this, [this] {
    if ( m_controller ) (void)m_controller->promptImportFromSeismicMarkers( this );
  } );
  connect( m_importFaciesBtn, &QPushButton::clicked, this, [this] {
    if ( m_controller ) (void)m_controller->importSinksFromSelectedFacies( this );
  } );
  connect( m_sourcesTree, &QTreeWidget::currentItemChanged, this, [this] {
    if ( m_syncing ) return;
    const QString id = selectedSourceId();
    if ( m_controller && !id.isEmpty() )
      m_controller->selectEditSource( id );
    updateSourceDetailPanel();
  } );
  connect( m_sinksTree, &QTreeWidget::currentItemChanged, this, [this] {
    if ( !m_syncing )
    {
      updateSinkDetailPanel();
      updateActionStates();
    }
  } );
  connect( m_applyAzimuthBtn, &QPushButton::clicked, this, [this] {
    const QString id = selectedSourceId();
    if ( m_controller && !id.isEmpty() )
      (void)m_controller->editSourceAzimuth( id, m_azimuthSpin->value() );
  } );
  connect( m_deleteSourceBtn, &QPushButton::clicked, this, [this] {
    const QString id = selectedSourceId();
    if ( m_controller && m_controller->workflow() && !id.isEmpty() )
      (void)m_controller->workflow()->removeFeature( id );
  } );
  connect( m_deleteSinkBtn, &QPushButton::clicked, this, [this] {
    const QString id = selectedSinkId();
    if ( m_controller && m_controller->workflow() && !id.isEmpty() )
      (void)m_controller->workflow()->removeFeature( id );
  } );
  connect( m_jumpOriginBtn, &QPushButton::clicked, this, [this] {
    const QString id = selectedSourceId();
    if ( m_controller && !id.isEmpty() )
      (void)m_controller->jumpToSourceOrigin( id );
  } );
  connect( m_realignOriginBtn, &QPushButton::clicked, this, [this] {
    const QString id = selectedSourceId();
    if ( m_controller && !id.isEmpty() )
      (void)m_controller->realignSourceToOrigin( id );
  } );
  connect( m_topoCheckBtn, &QPushButton::clicked,
           this, &SourceSinkInspectorWidget::runTopologyCheck );
  connect( m_topoTree, &QTreeWidget::itemDoubleClicked, this,
           [this]( QTreeWidgetItem *item, int ) {
             if ( !item ) return;
             const double mx = item->data( 0, kRoleMapX ).toDouble();
             const double my = item->data( 0, kRoleMapY ).toDouble();
             if ( std::isfinite( mx ) && std::isfinite( my ) )
               emit locateMapPointRequested( mx, my );
           } );
}

void SourceSinkInspectorWidget::setTopologyGuard( QgisTopologyGuard *guard )
{
  m_topologyGuard = guard;
  updateActionStates();
}

void SourceSinkInspectorWidget::setReadOnly( bool readOnly )
{
  m_readOnly = readOnly;
  updateActionStates();
  updateSourceDetailPanel();
}

void SourceSinkInspectorWidget::refresh()
{
  const bool hasDoc = m_controller && m_controller->workflow() &&
                      m_controller->workflow()->hasActiveDocument();
  const auto activeUnit = m_controller ? m_controller->activeStratigraphicUnit()
                                       : paleo::strat::UnitSelection{};
  const QString activeKey = activeUnit.isValid() ? paleo::strat::layerToken( activeUnit ) : QString();
  const QString activeLabel = activeUnit.isValid() ? stratigraphicDisplayPath( activeUnit ) : QString();
  const QString activeBadge = activeUnit.isValid()
                                  ? ( activeUnit.isSecondaryInterval() ? tr( "[二级]" ) : tr( "[一级]" ) )
                                  : QString();
  if ( !hasDoc )
  {
    m_titleLabel->setText( tr( "未打开源汇系统" ) );
    if ( activeUnit.isValid() )
    {
      m_unitLabel->setText( tr( "当前选定地层：%1 %2（点击绘制或新建将绑定到此地层）" )
                                .arg( activeBadge, activeLabel ) );
      m_bindCurrentUnitBtn->setText( tr( "新建/打开 %1 源汇" ).arg( activeLabel ) );
      m_bindCurrentUnitBtn->setEnabled( !m_readOnly && m_controller && !m_controller->isReadOnly() );
      m_bindCurrentUnitBtn->show();
    }
    else
    {
      m_unitLabel->setText( tr( "可在顶部选择地层或在功能区/工区数据中新建或打开源汇系统" ) );
      m_bindCurrentUnitBtn->hide();
    }
    m_sourcesTree->clear();
    m_sinksTree->clear();
    m_provenanceCard->hide();
    if ( m_sinkDetailLabel ) m_sinkDetailLabel->hide();
    updateActionStates();
    return;
  }
  const auto &doc = m_controller->workflow()->document();
  m_titleLabel->setText( doc.title.isEmpty() ? tr( "源汇系统" ) : doc.title );
  const QString unitText = doc.binding.unitPath.isEmpty() ? doc.binding.unitId : doc.binding.unitPath;
  const QString levelBadge = doc.binding.stratLevel == 2 ? tr( "[二级]" )
                             : doc.binding.stratLevel == 1 ? tr( "[一级]" )
                             : tr( "[格架]" );
  const bool mismatch = activeUnit.isValid() && doc.binding.unitId != activeKey;
  if ( mismatch )
  {
    m_unitLabel->setText( tr( "⚠ %1 %2 · 源 %3 / 汇 %4（与当前选定地层 %5 %6 不一致）" )
                              .arg( levelBadge, unitText )
                              .arg( doc.sources.size() )
                              .arg( doc.sinks.size() )
                              .arg( activeBadge, activeLabel ) );
    m_bindCurrentUnitBtn->setText( tr( "切换到当前地层：%1" ).arg( activeLabel ) );
    m_bindCurrentUnitBtn->setEnabled( !m_readOnly && m_controller && !m_controller->isReadOnly() );
    m_bindCurrentUnitBtn->show();
  }
  else
  {
    m_unitLabel->setText( tr( "%1 %2 · 源 %3 / 汇 %4" )
                              .arg( levelBadge, unitText )
                              .arg( doc.sources.size() )
                              .arg( doc.sinks.size() ) );
    m_bindCurrentUnitBtn->hide();
  }
  refreshSources();
  refreshSinks();
  updateSourceDetailPanel();
  updateSinkDetailPanel();
  updateActionStates();
}

void SourceSinkInspectorWidget::refreshSources()
{
  const QString prevId = selectedSourceId();
  m_syncing = true;
  m_sourcesTree->clear();
  const auto &doc = m_controller->workflow()->document();
  QTreeWidgetItem *restoreItem = nullptr;
  for ( const SourceFeature &s : doc.sources )
  {
    auto *item = new QTreeWidgetItem( m_sourcesTree );
    item->setText( 0, s.name.isEmpty() ? s.id : s.name );
    item->setText( 1, QStringLiteral( "%1°" ).arg( QString::number( normalizeAzimuthDeg( s.azimuthDeg ), 'f', 1 ) ) );
    item->setFont( 1, PaleoTheme::monoFont() );
    if ( s.origin.isSeismicMarker() )
    {
      const QString mk = s.origin.markerLabel.isEmpty() ? s.origin.markerId : s.origin.markerLabel;
      if ( s.origin.originStale && s.origin.staleReason == QLatin1String( "marker_deleted" ) )
      {
        item->setText( 2, tr( "标注已删" ) );
        PaleoTheme::setItemTextColor( item, 2, PaleoTheme::ItemTextColor::Error );
      }
      else if ( s.origin.originStale )
      {
        item->setText( 2, tr( "待对齐 · %1" ).arg( mk ) );
        PaleoTheme::setItemTextColor( item, 2, PaleoTheme::ItemTextColor::Warning );
      }
      else
      {
        item->setText( 2, tr( "地震 · %1" ).arg( mk ) );
      }
    }
    else
    {
      item->setText( 2, tr( "手绘" ) );
      PaleoTheme::setItemTextColor( item, 2, PaleoTheme::ItemTextColor::Muted );
    }
    item->setData( 0, kRoleFeatureId, s.id );
    if ( s.id == prevId ) restoreItem = item;
  }
  if ( !restoreItem && m_sourcesTree->topLevelItemCount() > 0 )
    restoreItem = m_sourcesTree->topLevelItem( 0 );
  if ( restoreItem )
    m_sourcesTree->setCurrentItem( restoreItem );
  m_syncing = false;
}

void SourceSinkInspectorWidget::refreshSinks()
{
  const QString prevId = selectedSinkId();
  m_syncing = true;
  m_sinksTree->clear();
  const auto &doc = m_controller->workflow()->document();
  QTreeWidgetItem *restoreItem = nullptr;
  for ( const SinkFeature &k : doc.sinks )
  {
    auto *item = new QTreeWidgetItem( m_sinksTree );
    item->setText( 0, k.name.isEmpty() ? k.id : k.name );
    const auto parts = effectiveSinkParts( k );
    int holeCount = 0;
    int vertCount = 0;
    for ( const auto &p : parts )
    {
      vertCount += p.exterior.size() >= 2 && p.exterior.first() == p.exterior.last()
                       ? p.exterior.size() - 1
                       : p.exterior.size();
      holeCount += p.holes.size();
    }
    const QString shapeText = ( parts.size() > 1 || holeCount > 0 )
                                  ? tr( "%1部/%2孔" ).arg( parts.size() ).arg( holeCount )
                                  : QString::number( vertCount );
    item->setText( 1, shapeText );
    item->setFont( 1, PaleoTheme::monoFont() );
    if ( k.origin.isPaleogeographicMap() )
    {
      if ( k.origin.originStale && k.origin.staleReason == QLatin1String( "asset_missing" ) )
      {
        item->setText( 2, tr( "来源已缺失" ) );
        PaleoTheme::setItemTextColor( item, 2, PaleoTheme::ItemTextColor::Error );
      }
      else if ( k.origin.originStale )
      {
        item->setText( 2, tr( "来源已更新" ) );
        PaleoTheme::setItemTextColor( item, 2, PaleoTheme::ItemTextColor::Warning );
      }
      else
      {
        item->setText( 2, tr( "相图" ) );
      }
    }
    else
    {
      item->setText( 2, tr( "手绘" ) );
      PaleoTheme::setItemTextColor( item, 2, PaleoTheme::ItemTextColor::Muted );
    }
    item->setData( 0, kRoleFeatureId, k.id );
    if ( k.id == prevId ) restoreItem = item;
  }
  if ( !restoreItem && m_sinksTree->topLevelItemCount() > 0 )
    restoreItem = m_sinksTree->topLevelItem( 0 );
  if ( restoreItem )
    m_sinksTree->setCurrentItem( restoreItem );
  m_syncing = false;
}

void SourceSinkInspectorWidget::updateSourceDetailPanel()
{
  const bool hasDoc = m_controller && m_controller->workflow() &&
                      m_controller->workflow()->hasActiveDocument();
  const SourceFeature *src = hasDoc ? findSource( m_controller->workflow()->document(), selectedSourceId() ) : nullptr;
  if ( !src )
  {
    m_provenanceCard->hide();
    updateActionStates();
    return;
  }
  const QSignalBlocker block( m_azimuthSpin );
  m_azimuthSpin->setValue( normalizeAzimuthDeg( src->azimuthDeg ) );

  if ( !src->origin.isSeismicMarker() )
  {
    m_provenanceCard->hide();
    updateActionStates();
    return;
  }
  const auto &o = src->origin;
  QStringList parts;
  if ( !o.sectionTitle.isEmpty() ) parts << o.sectionTitle;
  if ( !o.markerLabel.isEmpty() ) parts << o.markerLabel;
  if ( std::isfinite( o.twtMs ) ) parts << QStringLiteral( "TWT %1 ms" ).arg( QString::number( o.twtMs, 'f', 1 ) );
  if ( std::isfinite( o.depthM ) ) parts << QStringLiteral( "%1 m" ).arg( QString::number( o.depthM, 'f', 1 ) );
  if ( !o.horizonName.isEmpty() ) parts << o.horizonName;
  m_provenanceDetailLabel->setText( tr( "溯源：%1" ).arg( parts.join( QStringLiteral( " · " ) ) ) );

  const bool deleted = o.originStale && o.staleReason == QLatin1String( "marker_deleted" );
  if ( deleted )
  {
    m_provenanceStatusLabel->setText( tr( "状态：上游地震标注已删除（保留当前坐标）" ) );
    PaleoTheme::applyThemedStyleSheet( m_provenanceStatusLabel, [] {
      return QStringLiteral( "QLabel { color: %1; }" ).arg( PaleoTheme::tokens().errorText.name() );
    } );
  }
  else if ( o.originStale )
  {
    m_provenanceStatusLabel->setText( tr( "状态：上游地震标注已移动，可一键重新对齐" ) );
    PaleoTheme::applyThemedStyleSheet( m_provenanceStatusLabel, [] {
      return QStringLiteral( "QLabel { color: %1; }" ).arg( PaleoTheme::tokens().warningText.name() );
    } );
  }
  else
  {
    m_provenanceStatusLabel->setText( tr( "状态：已与上游地震标注坐标一致" ) );
    PaleoTheme::applyThemedStyleSheet( m_provenanceStatusLabel, [] {
      return QStringLiteral( "QLabel { color: %1; }" ).arg( PaleoTheme::tokens().successText.name() );
    } );
  }
  const bool writable = !m_readOnly && !( m_controller && m_controller->isReadOnly() );
  m_jumpOriginBtn->setEnabled( !deleted );
  m_realignOriginBtn->setEnabled( writable && o.originStale && !deleted );
  m_provenanceCard->show();
  updateActionStates();
}

void SourceSinkInspectorWidget::updateSinkDetailPanel()
{
  if ( !m_sinkDetailLabel )
    return;
  const bool hasDoc = m_controller && m_controller->workflow() &&
                      m_controller->workflow()->hasActiveDocument();
  const SinkFeature *snk = hasDoc ? findSink( m_controller->workflow()->document(), selectedSinkId() ) : nullptr;
  if ( !snk || !snk->origin.isPaleogeographicMap() )
  {
    m_sinkDetailLabel->hide();
    return;
  }
  const auto &o = snk->origin;
  QStringList info;
  if ( !o.mapTitle.isEmpty() ) info << o.mapTitle;
  if ( !o.mapVersionId.isEmpty() ) info << o.mapVersionId;
  if ( !o.faciesCode.isEmpty() ) info << tr( "相码 %1" ).arg( o.faciesCode );
  if ( !o.featureUid.isEmpty() ) info << tr( "要素 %1" ).arg( o.featureUid );
  QString status = tr( "已同步" );
  if ( o.originStale )
    status = o.staleReason == QLatin1String( "asset_missing" ) ? tr( "来源已缺失" ) : tr( "来源已更新" );
  m_sinkDetailLabel->setText( tr( "来源：%1 · %2" ).arg( info.join( QStringLiteral( " · " ) ), status ) );
  const auto &t = PaleoTheme::tokens();
  QPalette pal = m_sinkDetailLabel->palette();
  const QColor c = !o.originStale
                       ? t.textMuted
                       : ( o.staleReason == QLatin1String( "asset_missing" ) ? t.errorText : t.warningText );
  pal.setColor( QPalette::WindowText, c );
  m_sinkDetailLabel->setPalette( pal );
  m_sinkDetailLabel->show();
}

void SourceSinkInspectorWidget::updateActionStates()
{
  const bool hasDoc = m_controller && m_controller->workflow() &&
                      m_controller->workflow()->hasActiveDocument();
  const bool writable = hasDoc && !m_readOnly && !m_controller->isReadOnly();
  const bool hasSrc = !selectedSourceId().isEmpty();
  const bool hasSnk = !selectedSinkId().isEmpty();
  const bool hasSinksLayer = hasDoc && m_topologyGuard &&
                             m_controller->workflow()->nativeSession() &&
                             !m_controller->workflow()->nativeSession()->sinksLayerId().isEmpty();
  const QString blocked = !hasDoc
                              ? tr( "请先选择地层格架单元并新建或打开源汇系统" )
                              : tr( "工程处于只读状态，不能修改源汇" );
  const auto arm = []( QWidget *widget, bool enabled, const QString &usage,
                       const QString &reason ) {
    if ( !widget )
      return;
    widget->setAttribute( Qt::WA_AlwaysShowToolTips );
    widget->setEnabled( enabled );
    widget->setToolTip( enabled ? usage : reason );
  };
  arm( m_drawSourceBtn, writable,
       tr( "在地图上点击绘制源点并拖拽设定物源方位" ), blocked );
  arm( m_drawSinkBtn, writable, tr( "在地图上绘制汇水区多边形" ), blocked );
  arm( m_importSeismicBtn, writable,
       tr( "从地震剖面标注点批量引入源点" ), blocked );
  arm( m_importFaciesBtn, writable,
       tr( "从当前相面图层的选中要素生成汇，保留内环与多部件" ), blocked );
  const QString srcReason = writable ? tr( "请先选中一个源" ) : blocked;
  arm( m_azimuthSpin, writable && hasSrc, tr( "编辑当前源的物源方位角" ), srcReason );
  arm( m_applyAzimuthBtn, writable && hasSrc,
       tr( "把方位角写入当前选中的源" ), srcReason );
  arm( m_deleteSourceBtn, writable && hasSrc, tr( "删除当前选中的源" ), srcReason );
  const QString snkReason = writable ? tr( "请先选中一个汇" ) : blocked;
  arm( m_deleteSinkBtn, writable && hasSnk, tr( "删除当前选中的汇" ), snkReason );
  QString topoReason = tr( "汇图层尚未加载，不能检查拓扑" );
  if ( !hasDoc )
    topoReason = tr( "未打开源汇系统，不能检查汇拓扑" );
  else if ( !m_topologyGuard )
    topoReason = tr( "拓扑检查未接入" );
  arm( m_topoCheckBtn, hasSinksLayer,
       tr( "检查汇多边形的自相交、重叠和未闭合" ), topoReason );
}

QString SourceSinkInspectorWidget::selectedSourceId() const
{
  const QTreeWidgetItem *item = m_sourcesTree ? m_sourcesTree->currentItem() : nullptr;
  return item ? item->data( 0, kRoleFeatureId ).toString() : QString();
}

QString SourceSinkInspectorWidget::selectedSinkId() const
{
  const QTreeWidgetItem *item = m_sinksTree ? m_sinksTree->currentItem() : nullptr;
  return item ? item->data( 0, kRoleFeatureId ).toString() : QString();
}

void SourceSinkInspectorWidget::runTopologyCheck()
{
  m_topoTree->clear();
  if ( !m_topologyGuard || !m_controller || !m_controller->workflow() ||
       !m_controller->workflow()->nativeSession() )
  {
    m_topoSummaryLabel->hide();
    m_topoTree->hide();
    return;
  }
  const QString sinksLayerId = m_controller->workflow()->nativeSession()->sinksLayerId();
  if ( sinksLayerId.isEmpty() )
  {
    m_topoSummaryLabel->setText( tr( "汇图层尚未加载" ) );
    m_topoSummaryLabel->show();
    m_topoTree->hide();
    return;
  }
  const auto issues = m_topologyGuard->runLayerTopologyCheck( sinksLayerId );
  for ( const auto &iss : issues )
  {
    auto *item = new QTreeWidgetItem( m_topoTree );
    item->setText( 0, topologyKindLabel( iss.kind ) );
    item->setText( 1, iss.message );
    item->setData( 0, kRoleMapX, iss.mapX );
    item->setData( 0, kRoleMapY, iss.mapY );
  }
  m_topoSummaryLabel->setText( issues.isEmpty()
                                   ? tr( "拓扑检查通过（0 项问题）" )
                                   : tr( "发现 %1 项拓扑问题（双击定位）" ).arg( issues.size() ) );
  m_topoSummaryLabel->show();
  m_topoTree->setVisible( !issues.isEmpty() );
}

int SourceSinkInspectorWidget::topologyIssueCount() const
{
  return m_topoTree ? m_topoTree->topLevelItemCount() : 0;
}

} // namespace SourceSink

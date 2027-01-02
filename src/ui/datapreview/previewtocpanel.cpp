// 层：视图
// token 例外：DESIGN 数据符号例外：矢量符号编辑器的默认颜色，写入 QGIS renderer。（tools/ui-token-exceptions.json 精确计数）。
#include "previewtocpanel.h"
#include <QPointer>

#include "previewmapstates.h"
#include "../../qgis/qgisnativelayerops.h"

#include "../notifications/paleonotify.h"
#include "../paleoemptystate.h"
#include "../paleoicons.h"
#include "../common/layouthelpers.h"
#include "../paleotheme.h"

#include <QAction>
#include <QCheckBox>
#include <QColorDialog>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QPushButton>
#include <QSet>
#include <QSlider>
#include <QStackedWidget>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>

#include <qgsfillsymbol.h>
#include <qgslayertree.h>
#include <qgslayertreegroup.h>
#include <qgslayertreelayer.h>
#include <qgslayertreemodel.h>
#include <qgslayertreeview.h>
#include <qgslayertreeviewdefaultactions.h>
#include <qgslinesymbol.h>
#include <qgsmapcanvas.h>
#include <qgsmaplayer.h>
#include <qgsmarkersymbol.h>
#include <qgsrasterlayer.h>
#include <qgssinglesymbolrenderer.h>
#include <qgsvectorlayer.h>

namespace
{
QString formatExtent( const QgsRectangle &ext )
{
  if ( ext.isEmpty() )
    return QObject::tr( "—" );
  return QObject::tr( "%1 × %2" )
      .arg( QString::number( ext.width(), 'f', 0 ), QString::number( ext.height(), 'f', 0 ) );
}

void syncManualRangeTip( QDoubleSpinBox *minSpin, QDoubleSpinBox *maxSpin, bool manual )
{
  const QString blocked = QObject::tr( "切到「手动」拉伸后才能改值域" );
  minSpin->setEnabled( manual );
  maxSpin->setEnabled( manual );
  minSpin->setToolTip( manual ? QObject::tr( "手动拉伸的下限" ) : blocked );
  maxSpin->setToolTip( manual ? QObject::tr( "手动拉伸的上限" ) : blocked );
}
} // namespace

PreviewTocPanel::PreviewTocPanel( QWidget *parent )
  : QWidget( parent )
{
  auto *lay = new QVBoxLayout( this );
  lay->setContentsMargins(PaleoTheme::tokens().spacingSm, PaleoTheme::tokens().spacingSm, PaleoTheme::tokens().spacingSm, PaleoTheme::tokens().spacingSm);
  lay->setSpacing(PaleoTheme::tokens().spacingXs);

  setupLayerTree( this, lay );

  // ---- 符号快调堆叠（D4.3/D4.4/D4.5）----
  m_quickPanel = new QStackedWidget( this );
  m_quickPanel->setObjectName( QStringLiteral( "previewTocQuickStack" ) );

  auto *emptyPage = new QLabel( QObject::tr( "选择一个图层查看快调" ), m_quickPanel );
  emptyPage->setAlignment( Qt::AlignCenter );
  PaleoTheme::styleMutedCaption(emptyPage);
  m_quickPanel->addWidget( emptyPage );

  // 页 1：栅格快调（D4.3 色带/拉伸/反转 + 手动值域）
  {
    auto *page = new QWidget( m_quickPanel );
    auto *form = new QFormLayout( page );
    form->setContentsMargins(0, PaleoTheme::tokens().spacingXs, 0, PaleoTheme::tokens().spacingXs);
    // 窄侧栏（240px 级 dock）：长标签换行到字段上方、字段占满行宽
    // （mappingworkbenchpage 表单同款策略），消除 1100×700 下的标题拥挤。
    form->setFieldGrowthPolicy( QFormLayout::AllNonFixedFieldsGrow );
    form->setRowWrapPolicy( QFormLayout::DontWrapRows ); // 标签留在字段左侧，避免短标签独占一行

    m_rampCombo = new QComboBox( page );
    m_rampCombo->setObjectName( QStringLiteral( "tocRampCombo" ) );
    for ( const auto &p : PreviewRasterAnalysis::rampPresets() )
      m_rampCombo->addItem( p.name, p.id );
    form->addRow( QObject::tr( "色带" ), m_rampCombo );

    m_stretchCombo = new QComboBox( page );
    m_stretchCombo->setObjectName( QStringLiteral( "tocStretchCombo" ) );
    m_stretchCombo->addItem( QObject::tr( "全值域" ),
                             int( PreviewRasterAnalysis::Stretch::MinMax ) );
    m_stretchCombo->addItem( QObject::tr( "2%–98%" ),
                             int( PreviewRasterAnalysis::Stretch::Percent2To98 ) );
    m_stretchCombo->addItem( QObject::tr( "直方图均衡" ),
                             int( PreviewRasterAnalysis::Stretch::HistEq ) );
    m_stretchCombo->addItem( QObject::tr( "手动" ),
                             int( PreviewRasterAnalysis::Stretch::Manual ) );
    form->addRow( QObject::tr( "拉伸" ), m_stretchCombo );

    m_invertCheck = new QCheckBox( QObject::tr( "反转色带" ), page );
    m_invertCheck->setObjectName( QStringLiteral( "tocInvertCheck" ) );
    form->addRow( QString(), m_invertCheck );

    auto *rangeRow = new QWidget( page );
    rangeRow->setSizePolicy( QSizePolicy::Ignored, QSizePolicy::Preferred );
    auto *rangeLay = new QHBoxLayout( rangeRow );
    rangeLay->setContentsMargins( 0, 0, 0, 0 ); rangeLay->setSpacing( PaleoTheme::tokens().spacingXs );
    m_minSpin = new QDoubleSpinBox( rangeRow ); m_minSpin->setObjectName( QStringLiteral( "tocMinSpin" ) );
    m_maxSpin = new QDoubleSpinBox( rangeRow ); m_maxSpin->setObjectName( QStringLiteral( "tocMaxSpin" ) );
    for ( auto *s : { m_minSpin, m_maxSpin } )
    {
      s->setRange( -1e9, 1e9 ); s->setDecimals( 3 ); s->setMinimumWidth( 0 );
      s->setSizePolicy( QSizePolicy::Ignored, QSizePolicy::Fixed ); s->setButtonSymbols( QAbstractSpinBox::NoButtons );
      s->setEnabled( false ); s->setToolTip( QObject::tr( "切到「手动」拉伸后才能改值域" ) );
      s->setFont( PaleoTheme::monoFont() );
    }
    rangeLay->addWidget( m_minSpin, 1 );
    rangeLay->addWidget( new QLabel( QStringLiteral( "–" ), rangeRow ), 0 );
    rangeLay->addWidget( m_maxSpin, 1 );
    form->addRow( QObject::tr( "手动值域" ), rangeRow );
    m_quickPanel->addWidget( page );
  }

  // 页 2：矢量快调（D4.4 分类字段/单色切换）
  {
    auto *page = new QWidget( m_quickPanel );
    auto *form = new QFormLayout( page );
    form->setContentsMargins(0, PaleoTheme::tokens().spacingXs, 0, PaleoTheme::tokens().spacingXs);
    // 窄侧栏（240px 级 dock）：长标签换行到字段上方、字段占满行宽
    // （mappingworkbenchpage 表单同款策略），消除 1100×700 下的标题拥挤。
    form->setFieldGrowthPolicy( QFormLayout::AllNonFixedFieldsGrow );
    form->setRowWrapPolicy( QFormLayout::WrapLongRows );

    m_fieldCombo = new QComboBox( page );
    m_fieldCombo->setObjectName( QStringLiteral( "tocFieldCombo" ) );
    form->addRow( QObject::tr( "字段" ), m_fieldCombo );

    m_categorizedCheck = new QCheckBox( QObject::tr( "按字段分类渲染" ), page );
    m_categorizedCheck->setObjectName( QStringLiteral( "tocCategorizedCheck" ) ); m_colorBtn = new QPushButton( QObject::tr( "单色符号…" ), page );
    m_colorBtn->setObjectName( QStringLiteral( "tocColorBtn" ) );
    m_colorBtn->setProperty( "color", QColor( QStringLiteral( "#1B73D0" ) ) );
    auto *vectorActions = new QHBoxLayout;
    vectorActions->setContentsMargins( 0, 0, 0, 0 ); vectorActions->setSpacing( PaleoTheme::tokens().spacingXs );
    vectorActions->addWidget( m_categorizedCheck ); vectorActions->addWidget( m_colorBtn, 1 );
    form->addRow( vectorActions );
    m_quickPanel->addWidget( page );
  }

  lay->addWidget( m_quickPanel, 3 );

  // 属性速览（D4.5：源路径/类型/范围/单元大小）——放在快调堆叠下方、随
  // 选中层恒显，不占堆叠页：stacked 页 setVisible(true) 会压到当前页上，
  // 文字与「字段」行重叠（2026-10-11 用户截图反馈）。
  m_propsLabel = new QLabel( this );
  m_propsLabel->setObjectName( QStringLiteral( "tocPropsLabel" ) );
  m_propsLabel->setWordWrap( true ); m_propsLabel->setSizePolicy( QSizePolicy::Ignored, QSizePolicy::Preferred );
  m_propsLabel->setTextFormat( Qt::RichText );
  m_propsLabel->setAlignment( Qt::AlignTop | Qt::AlignLeft );
  m_propsLabel->setVisible( false );
  lay->addWidget( m_propsLabel );

  // ---- 通用层调节（透明度 D4.2 / 混合 D4.8，选中层任意类型可用）----
  {
    auto *box = new QWidget( this );
    auto *form = new QFormLayout( box );
    form->setContentsMargins(0, PaleoTheme::tokens().spacingXs, 0, PaleoTheme::tokens().spacingXs);
    // 窄侧栏（240px 级 dock）：长标签换行到字段上方、字段占满行宽
    // （mappingworkbenchpage 表单同款策略），消除 1100×700 下的标题拥挤。
    form->setFieldGrowthPolicy( QFormLayout::AllNonFixedFieldsGrow );
    form->setRowWrapPolicy( QFormLayout::WrapLongRows );

    m_opacitySlider = new QSlider( Qt::Horizontal, box );
    m_opacitySlider->setObjectName( QStringLiteral( "tocOpacitySlider" ) );
    m_opacitySlider->setRange( 0, 100 );
    m_opacitySlider->setValue( 100 );
    form->addRow( QObject::tr( "透明度" ), m_opacitySlider );

    m_blendCombo = new QComboBox( box );
    m_blendCombo->setObjectName( QStringLiteral( "tocBlendCombo" ) );
    m_blendCombo->addItem( QObject::tr( "正常" ), int( QPainter::CompositionMode_SourceOver ) );
    m_blendCombo->addItem( QObject::tr( "正片叠底" ), int( QPainter::CompositionMode_Multiply ) );
    m_blendCombo->addItem( QObject::tr( "叠加" ), int( QPainter::CompositionMode_Overlay ) );
    m_blendCombo->addItem( QObject::tr( "滤色" ), int( QPainter::CompositionMode_Screen ) );
    m_blendCombo->addItem( QObject::tr( "变暗" ), int( QPainter::CompositionMode_Darken ) );
    m_blendCombo->addItem( QObject::tr( "变亮" ), int( QPainter::CompositionMode_Lighten ) );
    form->addRow( QObject::tr( "混合" ), m_blendCombo );
    lay->addWidget( box );
  }

  // ---- 底部动作行 ----
  m_attrTableBtn = new QPushButton( QObject::tr( "属性表" ), this );
  m_attrTableBtn->setObjectName( QStringLiteral( "tocAttrTableBtn" ) );
  m_attrTableBtn->setEnabled( false );
  m_attrTableBtn->setToolTip( QObject::tr( "未选中矢量图层，不能打开属性表" ) );
  connect( m_attrTableBtn, &QPushButton::clicked, this, [this] {
    if ( auto *vl = qobject_cast<QgsVectorLayer *>( currentLayer() ) )
      emit attributeTableRequested( vl ); // D7.3
  } );
  m_removeBtn = new QPushButton( QObject::tr( "移除图层" ), this );
  m_removeBtn->setObjectName( QStringLiteral( "tocRemoveBtn" ) );
  m_removeBtn->setEnabled( false );
  m_removeBtn->setToolTip( QObject::tr( "仅从预览移除，不动数据目录" ) );
  connect( m_removeBtn, &QPushButton::clicked, this, [this] {
    if ( QgsMapLayer *l = currentLayer() )
      emit layerRemoveRequested( l ); // D4.6
  } );
  lay->addLayout( paleo::ui::makeCompactActionRow( { m_attrTableBtn, m_removeBtn }, Qt::AlignLeft, false ) );

  // ---- 图例（D2.4）----
  m_legendBox = new QWidget( this );
  m_legendBox->setObjectName( QStringLiteral( "previewLegendBox" ) );
  auto *legendLay = new QVBoxLayout( m_legendBox );
  legendLay->setContentsMargins(0, PaleoTheme::tokens().spacingSm, 0, 0);
  auto *legendTitle = new QLabel( QObject::tr( "图例" ), m_legendBox );
  PaleoTheme::styleSectionTitle(legendTitle);
  legendLay->addWidget( legendTitle );
  m_legendContent = new QLabel( m_legendBox );
  m_legendContent->setObjectName( QStringLiteral( "previewLegendContent" ) );
  m_legendContent->setTextFormat( Qt::RichText );
  m_legendContent->setWordWrap( true );
  legendLay->addWidget( m_legendContent );
  m_legendBox->setVisible( false );
  lay->addWidget( m_legendBox );

  // ---- 即时应用接线 ----
  const auto rasterChanged = [this] {
    if ( m_suppressSignals )
      return;
    if ( sender() == m_minSpin || sender() == m_maxSpin ) m_manualRangeEdited = true;
    if ( auto *rl = qobject_cast<QgsRasterLayer *>( currentLayer() ) )
      applyRasterStyle( rl );
    saveMemory();
  };
  connect( m_rampCombo, &QComboBox::currentIndexChanged, this, rasterChanged );
  connect( m_stretchCombo, &QComboBox::currentIndexChanged, this, [this, rasterChanged]( int ) {
    const bool manual = m_stretchCombo->currentData().toInt() == int( PreviewRasterAnalysis::Stretch::Manual );
    if ( !m_suppressSignals ) m_manualRangeEdited = manual;
    syncManualRangeTip( m_minSpin, m_maxSpin, manual );
    rasterChanged();
  } );
  connect( m_invertCheck, &QCheckBox::toggled, this, rasterChanged );
  connect( m_minSpin, &QDoubleSpinBox::valueChanged, this, rasterChanged );
  connect( m_maxSpin, &QDoubleSpinBox::valueChanged, this, rasterChanged );

  connect( m_categorizedCheck, &QCheckBox::toggled, this, [this] {
    if ( m_suppressSignals )
      return;
    if ( auto *vl = qobject_cast<QgsVectorLayer *>( currentLayer() ) )
      applyVectorStyle( vl );
    saveMemory();
  } );
  connect( m_fieldCombo, &QComboBox::currentTextChanged, this, [this]( const QString & ) {
    if ( m_suppressSignals || !m_categorizedCheck->isChecked() )
      return;
    if ( auto *vl = qobject_cast<QgsVectorLayer *>( currentLayer() ) )
      applyVectorStyle( vl );
    saveMemory();
  } );
  connect( m_colorBtn, &QPushButton::clicked, this, [this] {
    if ( m_suppressSignals )
      return;
    const QColor c = QColorDialog::getColor( m_colorBtn->property( "color" ).value<QColor>(),
                                             this, QObject::tr( "单色符号" ) );
    if ( !c.isValid() )
      return;
    m_colorBtn->setProperty( "color", c );
    if ( auto *vl = qobject_cast<QgsVectorLayer *>( currentLayer() ) )
      applyVectorStyle( vl );
    saveMemory();
  } );

  connect( m_opacitySlider, &QSlider::valueChanged, this,
           &PreviewTocPanel::applyOpacityFromSlider );
  connect( m_blendCombo, &QComboBox::currentIndexChanged, this, [this]( int ) {
    if ( m_suppressSignals )
      return;
    if ( QgsMapLayer *l = currentLayer() )
      emit layerBlendChanged( l, m_blendCombo->currentData().toInt() ); // D4.8
    saveMemory();
  } );

  rebuildQuickPanel();
}

PreviewTocPanel::~PreviewTocPanel()
{
  m_suppressSignals = true;
  delete m_treeView;
  m_treeView = nullptr;
  m_model = nullptr;
  m_root.reset();
}

void PreviewTocPanel::setCanvas( QgsMapCanvas *canvas ) { m_canvas = canvas; }
QWidget *PreviewTocPanel::treeViewWidget() const { return m_treeView; }

PreviewTocPanel::RowInfo *PreviewTocPanel::findRow( const QgsMapLayer *layer )
{
  if ( !layer )
    return nullptr;
  for ( RowInfo &r : m_rows )
    if ( r.layer == layer )
      return &r;
  return nullptr;
}

const PreviewTocPanel::RowInfo *PreviewTocPanel::findRow( const QgsMapLayer *layer ) const
{
  if ( !layer )
    return nullptr;
  for ( const RowInfo &r : m_rows )
    if ( r.layer == layer )
      return &r;
  return nullptr;
}

void PreviewTocPanel::setupLayerTree( QWidget *parent, QVBoxLayout *lay ) {
  auto *headerRow = new QHBoxLayout;
  headerRow->setContentsMargins( 0, 0, 0, 0 );
  headerRow->setSpacing( PaleoTheme::tokens().spacingXs );
  auto *title = new QLabel( QObject::tr( "图层" ), parent );
  PaleoTheme::styleSectionTitle( title );
  headerRow->addWidget( title );
  headerRow->addStretch( 1 );
  auto *toolsToggle = new QToolButton( parent );
  toolsToggle->setObjectName( QStringLiteral( "previewTocToolsToggle" ) );
  toolsToggle->setText( QStringLiteral( "⋯" ) );
  toolsToggle->setAutoRaise( true );
  toolsToggle->setCheckable( true );
  toolsToggle->setToolTip( QObject::tr( "展开或收起 QGIS 图层管理工具栏" ) );
  headerRow->addWidget( toolsToggle );
  lay->addLayout( headerRow );

  m_filterEdit = new QLineEdit( parent );
  m_filterEdit->setObjectName( QStringLiteral( "previewTocFilterEdit" ) );
  m_filterEdit->setPlaceholderText( QObject::tr( "筛选图层…" ) );
  m_filterEdit->setClearButtonEnabled( true );
  connect( m_filterEdit, &QLineEdit::textChanged, this, [this] { applyFilter(); } );
  lay->addWidget( m_filterEdit );

  m_root = std::make_unique<QgsLayerTree>();
  m_treeView = new QgsLayerTreeView( parent );
  m_treeView->setObjectName( QStringLiteral( "previewTocList" ) );
  m_treeView->setMinimumHeight( 140 );
  m_treeView->setContextMenuPolicy( Qt::CustomContextMenu );
  m_model = new QgsLayerTreeModel( m_root.get(), m_treeView );
  m_model->setFlag( QgsLayerTreeModel::AllowNodeReorder );
  m_model->setFlag( QgsLayerTreeModel::AllowNodeRename );
  m_model->setFlag( QgsLayerTreeModel::AllowNodeChangeVisibility );
  m_model->setFlag( QgsLayerTreeModel::AllowLegendChangeState );
  m_treeView->setModel( m_model );

  QWidget *toolBar = buildTreeToolbar();
  toolBar->setVisible( false );
  connect( toolsToggle, &QToolButton::toggled, toolBar, &QWidget::setVisible );
  lay->addWidget( toolBar );

  m_listEmptyLabel = new PaleoEmptyStateLabel( tr( "预览打开后图层会列在这里" ), m_treeView );
  m_listEmptyLabel->setObjectName( QStringLiteral( "previewTocEmptyLabel" ) );

  connect( m_root.get(), &QgsLayerTreeNode::visibilityChanged, this, [this]( QgsLayerTreeNode *node ) {
    if ( m_suppressSignals || !node ) return;
    if ( auto *ln = qobject_cast<QgsLayerTreeLayer *>( node ) ) {
      if ( RowInfo *r = findRow( ln->layer() ) ) {
        r->visible = ln->isVisible();
        emit layerVisibilityChanged( r->layer, r->visible );
        saveMemory();
      }
    } else if ( auto *grp = qobject_cast<QgsLayerTreeGroup *>( node ) ) {
      bool changed = false;
      for ( QgsLayerTreeLayer *c : grp->findLayers() ) {
        if ( RowInfo *r = c ? findRow( c->layer() ) : nullptr; r && r->visible != c->isVisible() ) {
          r->visible = c->isVisible();
          emit layerVisibilityChanged( r->layer, r->visible );
          changed = true;
        }
      }
      if ( changed ) saveMemory();
    }
  } );
  connect( m_model, &QAbstractItemModel::rowsInserted, this, [this] { if ( !m_suppressSignals ) queueOrderSync(); } );
  connect( m_model, &QAbstractItemModel::rowsRemoved, this, [this] { if ( !m_suppressSignals ) queueOrderSync(); } );
  connect( m_treeView, &QgsLayerTreeView::currentLayerChanged, this, [this]( QgsMapLayer * ) { rebuildQuickPanel(); } );
  connect( m_treeView, &QAbstractItemView::doubleClicked, this, [this]( const QModelIndex &idx ) {
    if ( QgsMapLayer *l = QgisNativeLayerOps::layerForTreeIndex( m_treeView, idx ) ) openLayerProperties( l );
  } );
  connect( m_treeView, &QWidget::customContextMenuRequested, this, [this]( const QPoint &p ) { showContextMenu( p ); } );
  lay->addWidget( m_treeView, 2 );
}

QWidget *PreviewTocPanel::buildTreeToolbar() {
  auto *bar = new QWidget( this );
  auto *hl = new QHBoxLayout( bar );
  hl->setContentsMargins( 0, 0, 0, 0 );
  hl->setSpacing( PaleoTheme::tokens().spacingXs );
  auto *acts = m_treeView->defaultActions();
  auto addBtn = [bar, hl]( const QString &obj, QAction *act ) {
    auto *b = new QToolButton( bar );
    b->setObjectName( obj );
    b->setDefaultAction( act );
    b->setAutoRaise( true );
    b->setToolButtonStyle( Qt::ToolButtonIconOnly );
    hl->addWidget( b );
  };
  QAction *addGrp = acts->actionAddGroup( this );
  addGrp->setText( QObject::tr( "添加组" ) );
  addGrp->setIcon( PaleoIcons::qgisTheme( QStringLiteral( "mActionAddGroup.svg" ) ) );
  addBtn( QStringLiteral( "previewTocAddGroupBtn" ), addGrp );
  auto *rmAct = new QAction( PaleoIcons::qgisTheme( QStringLiteral( "mActionRemoveLayer.svg" ) ), QObject::tr( "移除" ), this );
  connect( rmAct, &QAction::triggered, this, [this] {
    QgsLayerTreeNode *node = m_treeView ? m_treeView->currentNode() : nullptr;
    if ( auto *ln = qobject_cast<QgsLayerTreeLayer *>( node ); ln && ln->layer() ) {
      emit layerRemoveRequested( ln->layer() );
    } else if ( auto *grp = qobject_cast<QgsLayerTreeGroup *>( node ); grp && grp != m_root.get() && grp->parent() ) {
      QList<QgsMapLayer *> layers;
      for ( QgsLayerTreeLayer *c : grp->findLayers() )
        if ( c && c->layer() ) layers.append( c->layer() );
      for ( QgsMapLayer *l : layers ) emit layerRemoveRequested( l );
      if ( grp->parent() ) qobject_cast<QgsLayerTreeGroup *>( grp->parent() )->removeChildNode( grp );
    }
  } );
  addBtn( QStringLiteral( "previewTocRemoveBtn" ), rmAct );
  auto *upAct = new QAction( PaleoIcons::qgisTheme( QStringLiteral( "mActionArrowUp.svg" ) ), QObject::tr( "上移" ), this );
  connect( upAct, &QAction::triggered, this, [this] { if ( int i = currentNodeIndex(); i > 0 ) moveCurrentNode( i - 1 ); } );
  addBtn( QStringLiteral( "previewTocMoveUpBtn" ), upAct );
  auto *downAct = new QAction( PaleoIcons::qgisTheme( QStringLiteral( "mActionArrowDown.svg" ) ), QObject::tr( "下移" ), this );
  connect( downAct, &QAction::triggered, this, [this] {
    int cnt = 0;
    if ( int i = currentNodeIndex( &cnt ); i >= 0 && i + 1 < cnt ) moveCurrentNode( i + 1 );
  } );
  addBtn( QStringLiteral( "previewTocMoveDownBtn" ), downAct );
  auto *expAct = new QAction( PaleoIcons::qgisTheme( QStringLiteral( "mActionExpandTree.svg" ) ), QObject::tr( "展开全部" ), this );
  connect( expAct, &QAction::triggered, m_treeView, &QgsLayerTreeView::expandAllNodes );
  addBtn( QStringLiteral( "previewTocExpandBtn" ), expAct );
  auto *colAct = new QAction( PaleoIcons::qgisTheme( QStringLiteral( "mActionCollapseTree.svg" ) ), QObject::tr( "折叠全部" ), this );
  connect( colAct, &QAction::triggered, m_treeView, &QgsLayerTreeView::collapseAllNodes );
  addBtn( QStringLiteral( "previewTocCollapseBtn" ), colAct );
  hl->addStretch( 1 );
  return bar;
}

void PreviewTocPanel::openLayerProperties( QgsMapLayer *layer ) {
  if ( QgisNativeLayerOps::openNativePropertiesDialog( layer, m_canvas, this ) ) {
    rebuildQuickPanel();
    if ( auto *rl = qobject_cast<QgsRasterLayer *>( layer ) ) emit rasterStyleChanged( rl );
    if ( m_canvas ) m_canvas->refresh();
  }
}

void PreviewTocPanel::showContextMenu( const QPoint &pos ) {
  if ( !m_treeView ) return;
  QMenu menu( m_treeView );
  menu.setToolTipsVisible( true );
  auto *acts = m_treeView->defaultActions();
  if ( m_canvas ) {
    menu.addAction( acts->actionZoomToLayers( m_canvas, &menu ) );
    menu.addAction( acts->actionZoomToSelection( m_canvas, &menu ) );
  }
  menu.addAction( acts->actionShowFeatureCount( &menu ) );
  menu.addSeparator();
  connect( menu.addAction( QObject::tr( "上移" ) ), &QAction::triggered, this, [this] { if ( int i = currentNodeIndex(); i > 0 ) moveCurrentNode( i - 1 ); } );
  connect( menu.addAction( QObject::tr( "下移" ) ), &QAction::triggered, this, [this] {
    int cnt = 0; if ( int i = currentNodeIndex( &cnt ); i >= 0 && i + 1 < cnt ) moveCurrentNode( i + 1 ); } );
  connect( menu.addAction( QObject::tr( "置顶（最上层）" ) ), &QAction::triggered, this, [this] { if ( currentNodeIndex() > 0 ) moveCurrentNode( 0 ); } );
  menu.addSeparator();
  menu.addAction( acts->actionAddGroup( &menu ) );
  menu.addAction( acts->actionRenameGroupOrLayer( &menu ) );
  if ( QgsMapLayer *l = currentLayer() ) {
    QAction *props = menu.addAction( QObject::tr( "属性…" ) );
    props->setObjectName( QStringLiteral( "previewTocPropertiesAction" ) );
    connect( props, &QAction::triggered, this, [this, l] { openLayerProperties( l ); } );
    connect( menu.addAction( QObject::tr( "移除图层" ) ), &QAction::triggered, this, [this, l] { emit layerRemoveRequested( l ); } );
    if ( auto *vl = qobject_cast<QgsVectorLayer *>( l ) )
      connect( menu.addAction( QObject::tr( "打开属性表" ) ), &QAction::triggered, this, [this, vl] { emit attributeTableRequested( vl ); } );
  }
  QgisNativeLayerOps::populateNativeLayerActions( &menu, m_treeView, m_canvas, nullptr, this, false, true, {}, [this] { emit liveStylingRequested(); } );
  menu.addSeparator();
  connect( menu.addAction( QObject::tr( "展开全部" ) ), &QAction::triggered, m_treeView, &QgsLayerTreeView::expandAllNodes );
  connect( menu.addAction( QObject::tr( "折叠全部" ) ), &QAction::triggered, m_treeView, &QgsLayerTreeView::collapseAllNodes );
  menu.exec( m_treeView->viewport()->mapToGlobal( pos ) );
}

int PreviewTocPanel::currentNodeIndex( int *outCount ) const {
  if ( !m_treeView ) return -1;
  QgsLayerTreeNode *node = m_treeView->currentNode();
  auto *parent = node ? qobject_cast<QgsLayerTreeGroup *>( node->parent() ) : nullptr;
  if ( !node || !parent ) return -1;
  const auto children = parent->children();
  if ( outCount ) *outCount = static_cast<int>( children.size() );
  return static_cast<int>( children.indexOf( node ) );
}

void PreviewTocPanel::moveCurrentNode( int targetRow ) {
  if ( !m_treeView ) return;
  QgsLayerTreeNode *node = m_treeView->currentNode();
  auto *parent = node ? qobject_cast<QgsLayerTreeGroup *>( node->parent() ) : nullptr;
  if ( !node || !parent ) return;
  const auto children = parent->children();
  const int from = static_cast<int>( children.indexOf( node ) );
  if ( from < 0 || targetRow < 0 || targetRow >= children.size() || from == targetRow ) return;
  QgsLayerTreeNode *clone = node->clone();
  parent->insertChildNode( targetRow > from ? targetRow + 1 : targetRow, clone );
  parent->removeChildNode( node );
  m_treeView->setCurrentNode( clone );
  syncOrderFromTree();
}

void PreviewTocPanel::queueOrderSync() {
  if ( m_suppressSignals || m_orderSyncQueued ) return;
  m_orderSyncQueued = true;
  QTimer::singleShot( 0, this, [this] { m_orderSyncQueued = false; syncOrderFromTree(); } );
}

void PreviewTocPanel::syncOrderFromTree() {
  if ( m_suppressSignals || !m_root ) return;
  QList<RowInfo> reordered;
  QSet<QgsMapLayer *> seen;
  for ( QgsLayerTreeLayer *n : m_root->findLayers() ) {
    QgsMapLayer *l = n ? n->layer() : nullptr;
    if ( !l || seen.contains( l ) ) continue;
    if ( const RowInfo *r = findRow( l ) ) {
      RowInfo copy = *r;
      copy.visible = n->isVisible();
      reordered.append( copy );
      seen.insert( l );
    }
  }
  if ( reordered.size() != m_rows.size() ) return;
  bool changed = false;
  for ( int i = 0; i < reordered.size() && !changed; ++i )
    changed = ( reordered.at( i ).layer != m_rows.at( i ).layer );
  if ( !changed ) return;
  m_rows = reordered;
  emit layerOrderChanged( layersTopToBottom() );
  saveMemory();
}

bool PreviewTocPanel::filterGroup( QgsLayerTreeGroup *group, const QString &needle ) {
  if ( !m_treeView || !group || !m_model ) return false;
  bool anyVisible = false;
  const QModelIndex parentIdx = m_model->node2index( group );
  const auto children = group->children();
  for ( int i = 0; i < children.size(); ++i ) {
    QgsLayerTreeNode *child = children.at( i );
    bool visible = true;
    if ( auto *sub = qobject_cast<QgsLayerTreeGroup *>( child ) ) {
      visible = filterGroup( sub, needle ) || needle.isEmpty();
    } else if ( auto *lyr = qobject_cast<QgsLayerTreeLayer *>( child ); lyr && !needle.isEmpty() ) {
      visible = lyr->name().contains( needle, Qt::CaseInsensitive ) ||
                ( lyr->layer() && ( lyr->layer()->name().contains( needle, Qt::CaseInsensitive ) ||
                                    lyr->layer()->id().contains( needle, Qt::CaseInsensitive ) ) );
    }
    m_treeView->setRowHidden( i, parentIdx, !visible );
    anyVisible |= visible;
  }
  return anyVisible;
}

void PreviewTocPanel::applyFilter()
{
  if ( m_root && m_filterEdit )
    filterGroup( m_root.get(), m_filterEdit->text().trimmed() );
}

void PreviewTocPanel::setAssetKey( const QString &assetKey )
{
  m_assetKey = assetKey;
}

void PreviewTocPanel::addLayerAtBottom( QgsMapLayer *layer, const QString &name,
                                        const QString &sourcePath )
{
  addLayer( layer, name, sourcePath );
  for ( int i = 0; i < m_rows.size(); ++i )
    if ( m_rows[i].layer == layer && i != m_rows.size() - 1 )
    {
      m_rows.append( m_rows.takeAt( i ) );
      if ( m_root )
      {
        if ( QgsLayerTreeLayer *n = m_root->findLayer( layer->id() ) )
        {
          m_suppressSignals = true;
          auto *parent = qobject_cast<QgsLayerTreeGroup *>( n->parent() );
          if ( parent )
          {
            QgsLayerTreeNode *clone = n->clone();
            parent->addChildNode( clone );
            parent->removeChildNode( n );
          }
          m_suppressSignals = false;
        }
      }
      rebuildList();
      break;
    }
}

void PreviewTocPanel::addLayer( QgsMapLayer *layer, const QString &name, const QString &sourcePath,
                                bool defaultVisible )
{
  if ( !layer || !m_root )
    return;
  if ( findRow( layer ) )
    return; // 幂等
  RowInfo row;
  row.layer = layer;
  row.name = name.isEmpty() ? layer->name() : name;
  row.sourcePath = sourcePath;
  // D4.7 记忆恢复：同资产重开时沿用上次的可见位与透明度。
  bool visible = defaultVisible;
  double opacity = 1.0;
  if ( !m_assetKey.isEmpty() )
  {
    const auto states = PreviewStateMemory::tocStates( m_assetKey );
    if ( states.contains( row.name ) )
    {
      visible = states.value( row.name ).visible;
      opacity = qBound( 0.0, states.value( row.name ).opacity, 1.0 );
    }
  }
  row.visible = visible;
  row.opacity = opacity;
  m_rows.prepend( row );

  m_suppressSignals = true;
  if ( QgsLayerTreeLayer *node = m_root->insertLayer( 0, layer ) )
  {
    node->setName( row.name );
    node->setItemVisibilityChecked( visible );
    node->setCustomProperty( QStringLiteral( "paleoSourcePath" ), sourcePath );
  }
  m_suppressSignals = false;

  rebuildList();
  if ( !visible )
    emit layerVisibilityChanged( layer, false );
  // 透明度同理：新建图层默认 1.0，记忆值不同才让宿主刷画布（不发就是不动）。
  if ( opacity < 1.0 )
    emit layerOpacityChanged( layer, opacity );
  // 注意：这里不 saveMemory——增量加层期间整表重写会把「尚未加回的层」
  // 的记忆清掉（实测 D4.7 回归）。落盘时机：用户驱动的变化与页析构。
}

void PreviewTocPanel::removeLayer( QgsMapLayer *layer )
{
  for ( int i = 0; i < m_rows.size(); ++i )
    if ( m_rows.at( i ).layer == layer )
    {
      // 单层出记忆（其余层状态保留）。
      if ( !m_assetKey.isEmpty() )
        PreviewStateMemory::removeTocLayer( m_assetKey, m_rows.at( i ).name );
      m_rows.removeAt( i );
      break;
    }
  if ( m_root && layer )
  {
    m_suppressSignals = true;
    m_root->removeLayer( layer );
    m_suppressSignals = false;
  }
  rebuildList();
}

void PreviewTocPanel::clear()
{
  m_rows.clear();
  if ( m_root )
  {
    m_suppressSignals = true;
    m_root->clear();
    m_suppressSignals = false;
  }
  rebuildList();
  saveMemory();
}

int PreviewTocPanel::layerCount() const
{
  return m_rows.size();
}

QList<QgsMapLayer *> PreviewTocPanel::layersTopToBottom() const
{
  QList<QgsMapLayer *> out;
  for ( const RowInfo &r : m_rows )
    out.append( r.layer );
  return out;
}

QgsMapLayer *PreviewTocPanel::currentLayer() const
{
  return m_treeView ? m_treeView->currentLayer() : nullptr;
}

void PreviewTocPanel::setLayerVisibleInUi( QgsMapLayer *layer, bool visible )
{
  RowInfo *r = findRow( layer );
  if ( !r )
    return;
  r->visible = visible;
  if ( m_root )
  {
    if ( QgsLayerTreeLayer *n = m_root->findLayer( layer->id() ) )
    {
      m_suppressSignals = true;
      n->setItemVisibilityChecked( visible );
      m_suppressSignals = false;
    }
  }
  saveMemory();
}

void PreviewTocPanel::setLegendEntries( const QVector<LegendEntry> &entries )
{
  m_legendEntries = entries;
  QString html;
  for ( const LegendEntry &e : entries )
    html += PaleoTheme::metricStyleSheet(QStringLiteral( "<p style=\"margin:{spacing.xs}px 0;\"><span style=\""
                            "background-color:%1;color:%1;\">&nbsp;&nbsp;&nbsp;</span> %2</p>" ))
                .arg( e.color.name(), e.name.toHtmlEscaped() );
  m_legendContent->setText( html );
  m_legendBox->setVisible( !entries.isEmpty() );
}

void PreviewTocPanel::rebuildList()
{
  applyFilter();
  if ( !m_rows.isEmpty() )
  {
    if ( m_listEmptyLabel )
      m_listEmptyLabel->hide();
    if ( m_treeView && !m_treeView->currentLayer() )
      m_treeView->setCurrentLayer( m_rows.first().layer );
    if ( m_treeView ) {
      m_treeView->doItemsLayout();
      QTimer::singleShot( 0, m_treeView, [tv = QPointer<QgsLayerTreeView>( m_treeView )] {
        if ( tv ) tv->doItemsLayout();
      } );
    }
  }
  else
  {
    if ( m_listEmptyLabel )
      m_listEmptyLabel->show();
  }
  rebuildQuickPanel();
}

void PreviewTocPanel::rebuildQuickPanel()
{
  QgsMapLayer *l = currentLayer();
  m_removeBtn->setEnabled( l != nullptr );
  const bool vectorLayer = qobject_cast<QgsVectorLayer *>( l ) != nullptr;
  m_attrTableBtn->setEnabled( vectorLayer );
  m_attrTableBtn->setToolTip( vectorLayer
                                  ? QObject::tr( "打开全表浏览（分页/排序/列过滤）" )
                                  : ( l ? QObject::tr( "当前层不是矢量，没有属性表" )
                                        : QObject::tr( "未选中图层，不能打开属性表" ) ) );
  if ( !l )
  {
    m_quickPanel->setCurrentIndex( 0 );
    m_propsLabel->setVisible( false );
    return;
  }
  m_suppressSignals = true;
  if ( auto *rl = qobject_cast<QgsRasterLayer *>( l );
       rl && !rl->customProperty(QStringLiteral("paleoBasemap")).toBool() )
  {
    m_quickPanel->setCurrentIndex( 1 ); m_manualRangeEdited = false;
    // 底图保留原生 RGB 样式。全球 XYZ 不能按分析栅格扫描统计/直方图。
    const QPointer<QgsRasterLayer> selected = rl;
    PreviewRasterAnalysis::requestSummary(
        rl->source(), m_tasks, this,
        [this, selected](const PreviewRasterAnalysis::BandSummary &sum) {
          if (!selected || currentLayer() != selected || m_manualRangeEdited)
            return;
          const bool suppressed = m_suppressSignals;
          m_suppressSignals = true;
          if (!sum.valid) {
            // 读取失败/取消也必须清值：留着 min/max 描述的是上一图层（诚实状态）。
            m_minSpin->setValue(0);
            m_maxSpin->setValue(0);
            const QString tip = m_minSpin->isEnabled()
                                    ? QObject::tr("统计不可用：栅格读取失败")
                                    : QObject::tr("切到「手动」拉伸后才能改值域");
            m_minSpin->setToolTip(tip);
            m_maxSpin->setToolTip(tip);
          } else {
            m_minSpin->setValue(sum.min);
            m_maxSpin->setValue(sum.max);
            syncManualRangeTip(m_minSpin, m_maxSpin, m_minSpin->isEnabled());
          }
          m_suppressSignals = suppressed;
        });
  }
  else if ( auto *vl = qobject_cast<QgsVectorLayer *>( l ) )
  {
    m_quickPanel->setCurrentIndex( 2 );
    m_fieldCombo->clear();
    const QgsFields fields = vl->fields();
    for ( const QgsField &f : fields )
      m_fieldCombo->addItem( f.name() );
    m_categorizedCheck->setChecked( false );
  }
  else
  {
    m_quickPanel->setCurrentIndex( 0 );
  }

  // 透明度滑杆回填当前层的记账值（D4.7 记忆恢复后选中层即见上次设定）。
  if ( const RowInfo *row = findRow( l ) )
    m_opacitySlider->setValue(
        qRound( qBound( 0.0, row->opacity, 1.0 ) * 100.0 ) );

  // 属性速览（D4.5：源路径/类型/范围/单元大小）。
  QString typeText;
  QString extraText;
  if ( auto *rl = qobject_cast<QgsRasterLayer *>( l ) )
  {
    typeText = QObject::tr( "栅格" );
    if ( rl->width() > 0 && !rl->extent().isEmpty() )
      extraText = QObject::tr( "单元 %1 m" )
                      .arg( QString::number( rl->extent().width() / rl->width(), 'f', 2 ) );
  }
  else if ( auto *vl = qobject_cast<QgsVectorLayer *>( l ) )
  {
    typeText = QObject::tr( "矢量（%1 要素）" ).arg( vl->featureCount() );
  }
  const QString sourceText =
      (l->providerType() == QLatin1String("memory") &&
       (l->source().contains(QLatin1String("crs=WKT:")) || l->source().contains(QLatin1String("ENGCRS["))))
          ? QObject::tr("内存图层（%1）").arg(l->crs().userFriendlyIdentifier())
          : l->source();
  QString wrappableSource = sourceText.toHtmlEscaped();
  wrappableSource.replace( QLatin1Char( '/' ), QStringLiteral( "/\u200B" ) );
  wrappableSource.replace( QLatin1Char( '\\' ), QStringLiteral( "\\\u200B" ) );
  m_propsLabel->setText( QStringLiteral( "<b>%1</b><br>%2: %3<br>%4: %5<br>%6: %7" )
                             .arg( l->name().toHtmlEscaped(), QObject::tr( "类型" ), typeText,
                                   QObject::tr( "范围" ), formatExtent( l->extent() ),
                                   QObject::tr( "源" ), wrappableSource ) +
                             ( extraText.isEmpty() ? QString() : QStringLiteral( "<br>%1" ).arg( extraText ) ) );
  m_propsLabel->setVisible( true );
  m_suppressSignals = false;
}

void PreviewTocPanel::applyRasterStyle( QgsRasterLayer *rl )
{
  if (!rl || rl->customProperty(QStringLiteral("paleoBasemap")).toBool()) return;
  const QString rampId = m_rampCombo->currentData().toString();
  const auto *preset = PreviewRasterAnalysis::rampPreset( rampId );
  if ( !preset ) return;
  const auto stretch = PreviewRasterAnalysis::Stretch( m_stretchCombo->currentData().toInt() );
  const auto generation = ++m_styleGeneration;
  const QPointer<QgsRasterLayer> selected = rl;
  const double manualLo = m_minSpin->value(), manualHi = m_maxSpin->value();
  if ( stretch == PreviewRasterAnalysis::Stretch::Manual && !( manualLo < manualHi ) ) {
    PaleoNotify::warning( this, QObject::tr( "色带未更新" ), QStringLiteral( "手动拉伸值域无效：下限必须小于上限，色带和拉伸没有应用" ) ); return; }
  const bool invert = m_invertCheck->isChecked();
  PreviewRasterAnalysis::requestHistogram(
      rl->source(), 64, m_tasks, this,
      [this, selected, generation, stretch, manualLo, manualHi, invert,
       preset](const PreviewRasterAnalysis::Histogram &hist) {
        if (!selected || currentLayer() != selected ||
            generation != m_styleGeneration)
          return;
        if (!hist.valid)
        {
          // 直方图读取失败：保留当前渲染，不套 0..1 假拉伸。
          const QString name = selected->name().isEmpty() ? QObject::tr("当前栅格") : selected->name();
          PaleoNotify::warning(
              this, QObject::tr("色带未更新"),
              QObject::tr("「%1」的直方图读取失败，色带和拉伸没有应用").arg(name));
          const bool suppressed = m_suppressSignals;
          m_suppressSignals = true;
          m_rampCombo->setCurrentIndex(m_committedRamp);
          m_stretchCombo->setCurrentIndex(m_committedStretch);
          m_invertCheck->setChecked(m_committedInvert);
          const bool manual = m_stretchCombo->currentData().toInt() ==
                              int(PreviewRasterAnalysis::Stretch::Manual);
          syncManualRangeTip(m_minSpin, m_maxSpin, manual);
          if (manual)
          {
            m_minSpin->setValue(m_committedManualMin);
            m_maxSpin->setValue(m_committedManualMax);
          }
          m_suppressSignals = suppressed;
          return;
        }
        auto *rl = selected.data();

        const bool quantile = stretch == PreviewRasterAnalysis::Stretch::HistEq;
        double lo = 0.0;
        double hi = 1.0;
        if (quantile) {
          const auto b = PreviewRasterAnalysis::stretchBounds(
              hist, PreviewRasterAnalysis::Stretch::MinMax);
          lo = b.first;
          hi = b.second;
        } else {
          const auto b = PreviewRasterAnalysis::stretchBounds(
              hist, stretch, manualLo, manualHi);
          lo = b.first;
          hi = b.second;
        }
        PreviewRasterAnalysis::applyPseudoColorRenderer(
            rl, 1, lo, hi, *preset, invert,
            quantile ? PreviewRasterAnalysis::Classification::Quantile
                     : PreviewRasterAnalysis::Classification::Continuous);
        m_committedRamp = m_rampCombo->currentIndex();
        m_committedStretch = m_stretchCombo->currentIndex();
        m_committedInvert = m_invertCheck->isChecked();
        m_committedManualMin = m_minSpin->value();
        m_committedManualMax = m_maxSpin->value();
        emit rasterStyleChanged(rl);
      });
}

void PreviewTocPanel::applyOpacityFromSlider( int value )
{
  if ( m_suppressSignals )
    return;
  // 记账先行：saveMemory 读 row.opacity——不同步就存错（D4.7 随资产记忆）。
  if ( QgsMapLayer *l = currentLayer() )
  {
    if ( RowInfo *row = findRow( l ) )
      row->opacity = value / 100.0;
    emit layerOpacityChanged( l, value / 100.0 ); // D4.2
  }
  saveMemory();
}

void PreviewTocPanel::applyVectorStyle( QgsVectorLayer *vl )
{
  if ( !vl )
    return;
  if ( m_categorizedCheck->isChecked() )
  {
    if ( vectorStyleApplier )
      vectorStyleApplier( vl, m_fieldCombo->currentText(), true, QColor() );
    return;
  }
  // 单色：按几何类型建简单符号（D4.4 单色/分类切换）。
  const QColor c = m_colorBtn->property( "color" ).value<QColor>();
  if ( !c.isValid() )
    return;
  QVariantMap props;
  std::unique_ptr<QgsSymbol> sym;
  if ( vl->geometryType() == Qgis::GeometryType::Point )
  {
    props[QStringLiteral( "name" )] = QStringLiteral( "circle" );
    props[QStringLiteral( "color" )] = c.name();
    props[QStringLiteral( "size" )] = QStringLiteral( "4" );
    sym = QgsMarkerSymbol::createSimple( props );
  }
  else if ( vl->geometryType() == Qgis::GeometryType::Line )
  {
    props[QStringLiteral( "line_color" )] = c.name();
    props[QStringLiteral( "line_width" )] = QStringLiteral( "1.2" );
    sym = QgsLineSymbol::createSimple( props );
  }
  else
  {
    props[QStringLiteral( "color" )] = c.name();
    props[QStringLiteral( "outline_color" )] = c.darker( 150 ).name();
    sym = QgsFillSymbol::createSimple( props );
  }
  vl->setRenderer( new QgsSingleSymbolRenderer( sym.release() ) );
  vl->triggerRepaint();
}

void PreviewTocPanel::saveMemory() const
{
  if ( m_assetKey.isEmpty() )
    return;
  QStringList order;
  QHash<QString, PreviewStateMemory::TocLayerState> states;
  for ( const RowInfo &r : m_rows )
  {
    PreviewStateMemory::TocLayerState st;
    st.visible = r.visible;
    st.opacity = r.opacity;
    order.append( r.name );
    states.insert( r.name, st );
  }
  PreviewStateMemory::saveToc( m_assetKey, order, states );
}

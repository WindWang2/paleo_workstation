// 层：视图
// token 例外：DESIGN 数据符号例外：矢量符号编辑器的默认颜色，写入 QGIS renderer。（tools/ui-token-exceptions.json 精确计数）。
#include "previewtocpanel.h"
#include <QPointer>

#include "previewmapstates.h"

#include "../notifications/paleonotify.h"
#include "../paleoemptystate.h"
#include "../paleotheme.h"

#include <QCheckBox>
#include <QColorDialog>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QStackedLayout>
#include <QListWidget>
#include <QPushButton>
#include <QSet>
#include <QSlider>
#include <QStackedWidget>
#include <QTimer>
#include <QVBoxLayout>

#include <qgsfillsymbol.h>
#include <qgslinesymbol.h>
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

  auto *title = new QLabel( QObject::tr( "图层" ), this );
  PaleoTheme::styleSectionTitle(title);
  lay->addWidget( title );

  // 列表空态指引（goal/ui-experience-polish：列表空时不静默）——共享
  // PaleoEmptyStateLabel 叠在列表上居中，rebuildList 按行数显隐。
  m_list = new QListWidget( this );
  m_list->setObjectName( QStringLiteral( "previewTocList" ) );
  m_listEmptyLabel = new PaleoEmptyStateLabel(
      tr( "预览打开后图层会列在这里" ), m_list );
  m_listEmptyLabel->setObjectName( QStringLiteral( "previewTocEmptyLabel" ) );
  m_list->setDragDropMode( QAbstractItemView::InternalMove ); // D4.1 拖拽排序
  m_list->setSelectionMode( QAbstractItemView::SingleSelection );
  connect( m_list, &QListWidget::itemChanged, this, [this]( QListWidgetItem *item ) {
    if ( m_suppressSignals || !item )
      return;
    const int row = m_list->row( item );
    if ( row < 0 || row >= m_rows.size() )
      return;
    // 记账与 UI 同步（saveMemory 读的是 row.visible——不同步就存错）。
    m_rows[row].visible = item->checkState() == Qt::Checked;
    emit layerVisibilityChanged( m_rows.at( row ).layer, m_rows[row].visible );
    saveMemory();
  } );
  connect( m_list, &QListWidget::currentRowChanged, this, [this]( int ) { rebuildQuickPanel(); } );
  connect( m_list->model(), &QAbstractItemModel::rowsMoved, this, [this] {
    if ( !m_suppressSignals )
      syncRowsFromListOrder();
  } );
  lay->addWidget( m_list, 2 );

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
    form->setRowWrapPolicy( QFormLayout::WrapLongRows );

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
    auto *rangeLay = new QHBoxLayout( rangeRow );
    rangeLay->setContentsMargins( 0, 0, 0, 0 );
    m_minSpin = new QDoubleSpinBox( rangeRow );
    m_minSpin->setObjectName( QStringLiteral( "tocMinSpin" ) );
    m_maxSpin = new QDoubleSpinBox( rangeRow );
    m_maxSpin->setObjectName( QStringLiteral( "tocMaxSpin" ) );
    for ( auto *s : { m_minSpin, m_maxSpin } )
    {
      s->setRange( -1e12, 1e12 );
      s->setDecimals( 3 );
      s->setEnabled( false ); s->setToolTip( QObject::tr( "切到「手动」拉伸后才能改值域" ) );
      s->setFont( PaleoTheme::monoFont() );
    }
    rangeLay->addWidget( m_minSpin );
    rangeLay->addWidget( new QLabel( QStringLiteral( "–" ), rangeRow ) );
    rangeLay->addWidget( m_maxSpin );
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
    m_categorizedCheck->setObjectName( QStringLiteral( "tocCategorizedCheck" ) );
    form->addRow( QString(), m_categorizedCheck );

    m_colorBtn = new QPushButton( QObject::tr( "单色符号…" ), page );
    m_colorBtn->setObjectName( QStringLiteral( "tocColorBtn" ) );
    m_colorBtn->setProperty( "color", QColor( QStringLiteral( "#1B73D0" ) ) );
    form->addRow( QString(), m_colorBtn );
    m_quickPanel->addWidget( page );
  }

  lay->addWidget( m_quickPanel, 3 );

  // 属性速览（D4.5：源路径/类型/范围/单元大小）——放在快调堆叠下方、随
  // 选中层恒显，不占堆叠页：stacked 页 setVisible(true) 会压到当前页上，
  // 文字与「字段」行重叠（2026-10-11 用户截图反馈）。
  m_propsLabel = new QLabel( this );
  m_propsLabel->setObjectName( QStringLiteral( "tocPropsLabel" ) );
  m_propsLabel->setWordWrap( true );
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
  {
    auto *row = new QWidget( this );
    auto *rowLay = new QHBoxLayout( row );
    rowLay->setContentsMargins( 0, 0, 0, 0 );
    rowLay->setSpacing(PaleoTheme::tokens().spacingSm);

    m_attrTableBtn = new QPushButton( QObject::tr( "属性表" ), row );
    m_attrTableBtn->setObjectName( QStringLiteral( "tocAttrTableBtn" ) );
    m_attrTableBtn->setEnabled( false );
    m_attrTableBtn->setToolTip( QObject::tr( "未选中矢量图层，不能打开属性表" ) );
    connect( m_attrTableBtn, &QPushButton::clicked, this, [this] {
      if ( auto *vl = qobject_cast<QgsVectorLayer *>( currentLayer() ) )
        emit attributeTableRequested( vl ); // D7.3
    } );
    rowLay->addWidget( m_attrTableBtn );

    m_removeBtn = new QPushButton( QObject::tr( "移除图层" ), row );
    m_removeBtn->setObjectName( QStringLiteral( "tocRemoveBtn" ) );
    m_removeBtn->setEnabled( false );
    m_removeBtn->setToolTip( QObject::tr( "仅从预览移除，不动数据目录" ) );
    connect( m_removeBtn, &QPushButton::clicked, this, [this] {
      if ( QgsMapLayer *l = currentLayer() )
        emit layerRemoveRequested( l ); // D4.6
    } );
    rowLay->addWidget( m_removeBtn );
    lay->addWidget( row );
  }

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
    if ( auto *rl = qobject_cast<QgsRasterLayer *>( currentLayer() ) )
      applyRasterStyle( rl );
    saveMemory();
  };
  connect( m_rampCombo, &QComboBox::currentIndexChanged, this, rasterChanged );
  connect( m_stretchCombo, &QComboBox::currentIndexChanged, this, [this, rasterChanged]( int ) {
    const bool manual = m_stretchCombo->currentData().toInt() ==
                        int( PreviewRasterAnalysis::Stretch::Manual );
    syncManualRangeTip( m_minSpin, m_maxSpin,
                        manual );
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

void PreviewTocPanel::setAssetKey( const QString &assetKey )
{
  m_assetKey = assetKey;
}

void PreviewTocPanel::addLayerAtBottom( QgsMapLayer *layer, const QString &name, const QString &sourcePath )
{
  addLayer( layer, name, sourcePath );
  for ( int i = 0; i < m_rows.size(); ++i )
    if ( m_rows[i].layer == layer && i != m_rows.size() - 1 )
    {
      m_rows.append( m_rows.takeAt( i ) );
      rebuildList();
      break;
    }
}

void PreviewTocPanel::addLayer( QgsMapLayer *layer, const QString &name, const QString &sourcePath,
                                bool defaultVisible )
{
  if ( !layer )
    return;
  for ( const RowInfo &r : m_rows )
    if ( r.layer == layer )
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
  rebuildList();
}

void PreviewTocPanel::clear()
{
  m_rows.clear();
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
  const int row = m_list->currentRow();
  return ( row >= 0 && row < m_rows.size() ) ? m_rows.at( row ).layer : nullptr;
}

void PreviewTocPanel::setLayerVisibleInUi( QgsMapLayer *layer, bool visible )
{
  for ( int i = 0; i < m_rows.size(); ++i )
    if ( m_rows.at( i ).layer == layer )
    {
      m_rows[i].visible = visible;
      if ( QListWidgetItem *item = m_list->item( i ) )
      {
        m_suppressSignals = true;
        item->setCheckState( visible ? Qt::Checked : Qt::Unchecked );
        m_suppressSignals = false;
      }
      saveMemory();
      return;
    }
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

void PreviewTocPanel::syncRowsFromListOrder()
{
  if ( m_suppressSignals || m_list == nullptr )
    return;
  QList<RowInfo> reordered;
  QSet<int> seen;
  reordered.reserve( m_list->count() );
  for ( int i = 0; i < m_list->count(); ++i )
  {
    QListWidgetItem *item = m_list->item( i );
    bool ok = false;
    const int idx = item != nullptr ? item->data( Qt::UserRole ).toInt( &ok ) : -1;
    if ( item == nullptr || !ok || idx < 0 || idx >= m_rows.size() || seen.contains( idx ) )
    {
      QTimer::singleShot( 0, this, [this] { rebuildList(); } );
      return;
    }
    seen.insert( idx );
    reordered.append( m_rows.at( idx ) );
  }
  if ( reordered.size() != m_rows.size() )
  {
    QTimer::singleShot( 0, this, [this] { rebuildList(); } );
    return;
  }
  m_rows = reordered;
  m_suppressSignals = true;
  for ( int i = 0; i < m_list->count(); ++i )
    m_list->item( i )->setData( Qt::UserRole, i );
  m_suppressSignals = false;
  emit layerOrderChanged( layersTopToBottom() );
  saveMemory();
}

void PreviewTocPanel::rebuildList()
{
  m_suppressSignals = true;
  m_list->clear();
  for ( int i = 0; i < m_rows.size(); ++i )
  {
    const RowInfo &r = m_rows.at( i );
    auto *item = new QListWidgetItem( r.name, m_list );
    item->setFlags( Qt::ItemIsSelectable | Qt::ItemIsEnabled | Qt::ItemIsUserCheckable |
                    Qt::ItemIsDragEnabled );
    item->setCheckState( r.visible ? Qt::Checked : Qt::Unchecked );
    item->setData( Qt::UserRole, i );
    item->setToolTip( r.sourcePath );
  }
  m_suppressSignals = false;
  // goal/ui-experience-polish：TOC 列表静默空态补指引（同页快调占位同款）。
  if ( m_list->count() > 0 )
  {
    m_list->setCurrentRow( 0 );
    if ( m_listEmptyLabel )
      m_listEmptyLabel->hide();
  }
  else
  {
    if ( m_listEmptyLabel )
      m_listEmptyLabel->show();
    rebuildQuickPanel();
  }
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
    m_quickPanel->setCurrentIndex( 1 );
    // 底图保留原生 RGB 样式。全球 XYZ 不能按分析栅格扫描统计/直方图。
    const QPointer<QgsRasterLayer> selected = rl;
    PreviewRasterAnalysis::requestSummary(
        rl->source(), m_tasks, this,
        [this, selected](const PreviewRasterAnalysis::BandSummary &sum) {
          if (!selected || currentLayer() != selected)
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
  {
    const int row = m_list->currentRow();
    if ( row >= 0 && row < m_rows.size() )
      m_opacitySlider->setValue(
          qRound( qBound( 0.0, m_rows.at( row ).opacity, 1.0 ) * 100.0 ) );
  }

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
  m_propsLabel->setText( QStringLiteral( "<b>%1</b><br>%2: %3<br>%4: %5<br>%6: %7" )
                             .arg( l->name().toHtmlEscaped(), QObject::tr( "类型" ), typeText,
                                   QObject::tr( "范围" ), formatExtent( l->extent() ),
                                   QObject::tr( "源" ), l->source().toHtmlEscaped() ) +
                             ( extraText.isEmpty() ? QString() : QStringLiteral( "<br>%1" ).arg( extraText ) ) );
  m_propsLabel->setVisible( true );
  m_suppressSignals = false;
}

void PreviewTocPanel::applyRasterStyle( QgsRasterLayer *rl )
{
  if (!rl || rl->customProperty(QStringLiteral("paleoBasemap")).toBool()) return;
  const QString rampId = m_rampCombo->currentData().toString();
  const auto *preset = PreviewRasterAnalysis::rampPreset( rampId );
  if ( !preset )
    return;
  const auto stretch = PreviewRasterAnalysis::Stretch( m_stretchCombo->currentData().toInt() );
  const auto generation = ++m_styleGeneration;
  const QPointer<QgsRasterLayer> selected = rl;
  const double manualLo = m_minSpin->value(), manualHi = m_maxSpin->value();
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
          const QString name = selected->name().isEmpty() ? QObject::tr("当前栅格")
                                                          : selected->name();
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
  if ( const int row = m_list->currentRow(); row >= 0 && row < m_rows.size() )
    m_rows[row].opacity = value / 100.0;
  if ( QgsMapLayer *l = currentLayer() )
    emit layerOpacityChanged( l, value / 100.0 ); // D4.2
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

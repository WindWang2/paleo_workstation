// 层：视图
#include "subintervalselectorbar.h"

#include "../linkage/selectioncontext.h"
#include "../domain/horizonhierarchy.h"
#include "../services/areainventory.h"
#include "../services/stratigraphicsubintervals.h"
#include "../services/subintervalfactors.h"
#include "paleoicons.h"
#include "paleotheme.h"

#include <QAbstractItemView>
#include <QComboBox>
#include <QCompleter>
#include <QFrame>
#include <QHBoxLayout>
#include <QIcon>
#include <QLabel>
#include <QLineEdit>
#include <QToolButton>
#include <QVBoxLayout>

using paleo::strat::UnitSelection;

namespace {

QFrame *makeGroupSeparator( QWidget *parent )
{
  auto *sep = new QFrame( parent );
  sep->setFrameShape( QFrame::VLine );
  sep->setFixedWidth( 1 );
  PaleoTheme::applyThemedStyleSheet( sep, [] {
    return QStringLiteral( "QFrame { background: %1; border: none; }" )
        .arg( PaleoTheme::tokens().border.name() );
  } );
  return sep;
}

void styleMutedLabel( QLabel *lab )
{
  PaleoTheme::applyThemedStyleSheet( lab, [] {
    return QStringLiteral( "QLabel { color: %1; }" ).arg( PaleoTheme::tokens().textMuted.name() );
  } );
}

QString schemeDisplayName( const paleo::data::StratigraphicScheme &scheme )
{
  return QString::fromStdString( paleo::data::framework::schemeDisplayName( scheme.name ) );
}

QString shortRevision( const QString &rev )
{
  return rev.size() > 10 ? rev.left( 8 ) + QStringLiteral( "…" ) : rev;
}

void enableSearchableCombo( QComboBox *box )
{
  if ( !box )
    return;
  box->setEditable( true );
  box->setInsertPolicy( QComboBox::NoInsert );
  if ( QCompleter *c = box->completer() )
  {
    c->setCaseSensitivity( Qt::CaseInsensitive );
    c->setFilterMode( Qt::MatchContains );
    c->setCompletionMode( QCompleter::PopupCompletion );
  }
  if ( QLineEdit *edit = box->lineEdit() )
    edit->setClearButtonEnabled( true );
}

QToolButton *makePageButton( QWidget *parent, const QString &objectName, const QString &iconName,
                             const QString &tip )
{
  auto *btn = new QToolButton( parent );
  btn->setObjectName( objectName );
  btn->setAutoRaise( true );
  btn->setIcon( PaleoIcons::qgisTheme( iconName ) );
  btn->setIconSize( PaleoIcons::toolbarSize() );
  btn->setToolTip( tip );
  btn->setVisible( false );
  return btn;
}

QLabel *makeIconLabel( QWidget *parent, const QString &objectName, const QString &iconName,
                       const QString &tip )
{
  auto *lab = new QLabel( parent );
  lab->setObjectName( objectName );
  lab->setToolTip( tip );
  if ( const QIcon ic = PaleoIcons::qgisTheme( iconName ); !ic.isNull() )
    lab->setPixmap( ic.pixmap( PaleoIcons::toolbarSize() ) );
  return lab;
}

} // namespace

SubIntervalSelectorBar::SubIntervalSelectorBar( SelectionContext *selection, QWidget *parent )
  : QWidget( parent )
  , m_selection( selection )
{
  setObjectName( QStringLiteral( "subIntervalSelectorBar" ) );
  setAccessibleName( tr( "层段分析选择" ) );

  auto *root = new QVBoxLayout( this );
  // 画布顶部唯一一行：水平 spacingMd，垂直零留白以贴合 32px WorkspaceContextBar。
  const PaleoTheme::ThemeTokens &tk = PaleoTheme::tokens();
  root->setContentsMargins( tk.spacingMd, 0, tk.spacingMd, 0 );
  root->setSpacing( tk.spacingXs );

  QHBoxLayout *lay2 = nullptr;
  QWidget *row = buildRowContainers( &lay2 ); // 主段/次段，窄画布折两行
  auto *lay = qobject_cast<QHBoxLayout *>( row->layout() );

  m_modeLabel = new QLabel( tr( "层段" ), row );
  m_modeLabel->setObjectName( QStringLiteral( "subIntervalModeLabel" ) );
  m_modeLabel->setToolTip( tr( "层段分析模式：选择地层方案、修订和相邻界限之间的层段；"
                               "与「界限」切换（地震层位 = 地层界限，非地层单元）独立，不切换地图图层或中断编辑。" ) );
  {
    QFont f = m_modeLabel->font();
    f.setWeight( QFont::DemiBold );
    m_modeLabel->setFont( f );
  }
  lay->addWidget( m_modeLabel );
  lay->addWidget( makeGroupSeparator( row ) );

  m_schemeIcon = makeIconLabel( row, QStringLiteral( "subIntervalSchemeIcon" ),
                                QStringLiteral( "mIconPolygonLayer.svg" ),
                                tr( "地层解释方案" ) );
  lay->addWidget( m_schemeIcon );
  m_schemeCombo = new QComboBox( row );
  m_schemeCombo->setObjectName( QStringLiteral( "subIntervalSchemeCombo" ) );
  m_schemeCombo->setAccessibleName( tr( "地层方案" ) );
  m_schemeCombo->setToolTip( tr( "地层解释方案。可输入关键字过滤；列表超过一页时可翻页。"
                                 "切换后分析选择写入该方案稳定 ID；无提交方案时显示工程草稿。" ) );
  // whatsThis 留给 help::applyWhatsThis 目录回填，避免构造期文案遮蔽目录真值。
  const int cjkW = fontMetrics().horizontalAdvance( QStringLiteral( "地" ) );
  const int maxComboW = cjkW * 16 + 64;
  m_schemeCombo->setMinimumContentsLength( 8 ); // 可编辑+清除钮占位，留足中文方案名
  m_schemeCombo->setIconSize( PaleoIcons::toolbarSize() );
  m_schemeCombo->setSizeAdjustPolicy( QComboBox::AdjustToMinimumContentsLengthWithIcon );
  m_schemeCombo->setMaximumWidth( maxComboW );
  if ( QAbstractItemView *v = m_schemeCombo->view() )
    v->setMinimumWidth( cjkW * 20 );
  // 可编辑框内置清除钮与下拉箭头，留足最小宽度以免方案名被挤成 1–2 字。
  m_schemeCombo->setMinimumWidth( cjkW * 8 + 64 );
  enableSearchableCombo( m_schemeCombo );
  connect( m_schemeCombo, QOverload<int>::of( &QComboBox::currentIndexChanged ), this,
           &SubIntervalSelectorBar::onSchemeChanged );
  if ( QLineEdit *edit = m_schemeCombo->lineEdit() )
    connect( edit, &QLineEdit::textEdited, this, &SubIntervalSelectorBar::onSchemeFilterEdited );
  lay->addWidget( m_schemeCombo );
  m_schemePrev = makePageButton( row, QStringLiteral( "subIntervalSchemePrev" ),
                                 QStringLiteral( "mActionArrowLeft.svg" ),
                                 tr( "上一页方案" ) );
  connect( m_schemePrev, &QToolButton::clicked, this, [this] {
    --m_schemePage;
    refillSchemeComboPage();
  } );
  lay->addWidget( m_schemePrev );
  m_schemeNext = makePageButton( row, QStringLiteral( "subIntervalSchemeNext" ),
                                 QStringLiteral( "mActionArrowRight.svg" ),
                                 tr( "下一页方案" ) );
  connect( m_schemeNext, &QToolButton::clicked, this, [this] {
    ++m_schemePage;
    refillSchemeComboPage();
  } );
  lay->addWidget( m_schemeNext );
  m_schemePageLabel = new QLabel( row );
  m_schemePageLabel->setObjectName( QStringLiteral( "subIntervalSchemePageLabel" ) );
  m_schemePageLabel->setVisible( false );
  lay->addWidget( m_schemePageLabel );

  m_revisionIcon = makeIconLabel( row, QStringLiteral( "subIntervalRevisionIcon" ),
                                  QStringLiteral( "mActionHistory.svg" ),
                                  tr( "解释修订快照" ) );
  lay->addWidget( m_revisionIcon );
  m_revisionCombo = new QComboBox( row );
  m_revisionCombo->setObjectName( QStringLiteral( "subIntervalRevisionCombo" ) );
  m_revisionCombo->setAccessibleName( tr( "解释修订" ) );
  m_revisionCombo->setToolTip( tr( "方案修订快照（不可变）。可输入关键字过滤；超多修订时分页。"
                                   "选择后 UnitSelection.revision 写入该修订；分析成果按修订对齐。" ) );
  // whatsThis 留给 help::applyWhatsThis 目录回填，避免构造期文案遮蔽目录真值。
  m_revisionCombo->setMinimumContentsLength( 7 );
  m_revisionCombo->setIconSize( PaleoIcons::toolbarSize() );
  m_revisionCombo->setSizeAdjustPolicy( QComboBox::AdjustToMinimumContentsLengthWithIcon );
  m_revisionCombo->setMaximumWidth( cjkW * 14 + 64 );
  if ( QAbstractItemView *v = m_revisionCombo->view() )
    v->setMinimumWidth( cjkW * 28 );
  m_revisionCombo->setMinimumWidth( cjkW * 7 + 64 );
  enableSearchableCombo( m_revisionCombo );
  connect( m_revisionCombo, QOverload<int>::of( &QComboBox::currentIndexChanged ), this,
           &SubIntervalSelectorBar::onRevisionChanged );
  if ( QLineEdit *edit = m_revisionCombo->lineEdit() )
    connect( edit, &QLineEdit::textEdited, this, &SubIntervalSelectorBar::onRevisionFilterEdited );
  lay->addWidget( m_revisionCombo );
  m_revisionPrev = makePageButton( row, QStringLiteral( "subIntervalRevisionPrev" ),
                                   QStringLiteral( "mActionArrowLeft.svg" ),
                                   tr( "上一页修订" ) );
  connect( m_revisionPrev, &QToolButton::clicked, this, [this] {
    --m_revisionPage;
    refillRevisionComboPage();
  } );
  lay->addWidget( m_revisionPrev );
  m_revisionNext = makePageButton( row, QStringLiteral( "subIntervalRevisionNext" ),
                                   QStringLiteral( "mActionArrowRight.svg" ),
                                   tr( "下一页修订" ) );
  connect( m_revisionNext, &QToolButton::clicked, this, [this] {
    ++m_revisionPage;
    refillRevisionComboPage();
  } );
  lay->addWidget( m_revisionNext );
  m_revisionPageLabel = new QLabel( row );
  m_revisionPageLabel->setObjectName( QStringLiteral( "subIntervalRevisionPageLabel" ) );
  m_revisionPageLabel->setVisible( false );
  lay->addWidget( m_revisionPageLabel );
  m_splitSeparator = makeGroupSeparator( row );
  lay->addWidget( m_splitSeparator ); // 单行时分隔两段；折行后隐藏
  row = m_secondaryRow;
  lay = lay2;

  m_parent = new QComboBox( row );
  m_parent->setObjectName( QStringLiteral( "subIntervalParentCombo" ) );
  m_parent->setAccessibleName( tr( "分析层段" ) );
  m_parent->setPlaceholderText( tr( "选择层段" ) );
  m_parent->setToolTip( tr( "选择相邻两条地震界限之间的层段。" ) );
  m_parent->setMinimumContentsLength( 7 );
  m_parent->setSizeAdjustPolicy( QComboBox::AdjustToContents );
  connect( m_parent, QOverload<int>::of( &QComboBox::currentIndexChanged ), this,
           &SubIntervalSelectorBar::onParentChanged );
  lay->addWidget( m_parent );
  buildSecondaryCombo( row, lay );

  m_status = new QLabel( row );
  m_status->setObjectName( QStringLiteral( "subIntervalStatus" ) );
  m_status->setTextInteractionFlags( Qt::TextSelectableByMouse );
  styleMutedLabel( m_status );
  // 状态文字可被截断（全文在 tooltip），不拿它的最小宽挤压前面的按钮。
  m_status->setSizePolicy( QSizePolicy::Ignored, QSizePolicy::Preferred );
  lay->addWidget( m_status, 1 );
  root->addWidget( m_rowContainer );

  if ( m_selection )
  {
    connect( m_selection, &SelectionContext::activeUnitChanged, this,
             &SubIntervalSelectorBar::syncFromContext );
    syncFromContext( m_selection->activeUnit() );
  }
  setStatusText( readinessText() );
}

void SubIntervalSelectorBar::setStatusText( const QString &text )
{
  m_status->setText( text );
  m_status->setToolTip( text );
}

void SubIntervalSelectorBar::insertLeadingWidget( QWidget *widget )
{
  auto *row = findChild<QWidget *>( QStringLiteral( "subIntervalSelectorRow" ) );
  auto *lay = row ? qobject_cast<QHBoxLayout *>( row->layout() ) : nullptr;
  if ( !lay || !widget )
    return;
  widget->setParent( row );
  lay->insertWidget( 0, widget );
  lay->insertWidget( 1, makeGroupSeparator( row ) );
}

QString SubIntervalSelectorBar::currentDisplayName() const
{
  return m_current.displayName;
}

void SubIntervalSelectorBar::reloadFromBoundaries( const QStringList &orderedBoundaries,
                                                   const QString &schemeId, const QString &schemeName )
{
  m_fallbackBoundaries = orderedBoundaries;
  m_fromDataService = false;
  m_scheme = paleo::strat::draftScheme( schemeId, schemeName, orderedBoundaries, {} );
  rebuildSchemeCombo();
  rebuildRevisionCombo();
  rebuildParentCombo();
  // A refreshed draft may retain a valid choice, but a different project or
  // a removed interval must also clear the shared prediction context.
  const auto candidate = paleo::strat::makeSelection( m_scheme, m_current.intervalId );
  if ( !m_current.isValid() || !( candidate == m_current ) )
  {
    m_block = true;
    m_parent->setCurrentIndex( -1 );
    m_block = false;
    applySelection( {}, m_current.isValid() );
  }
  else
    setStatusText( readinessText() );
  if ( orderedBoundaries.size() < 2 )
    emit readinessMessage( tr( "界限不足两条，无法构成层段。请在工程参数中配置层序界限。" ) );
}

void SubIntervalSelectorBar::reloadFromProject( const QString &projectDir,
                                                const QStringList &fallbackBoundaries )
{
  m_projectDir = projectDir;
  m_fallbackBoundaries = fallbackBoundaries;
  paleo::data::StratigraphicScheme loaded;
  QString err;
  paleo::strat::SchemeSelectorChoices choices;
  if ( !projectDir.isEmpty()
       && paleo::strat::loadProjectSchemeFromDir( projectDir, {}, {}, loaded, nullptr, &err, &choices ) )
  {
    QStringList primaries;
    for ( const auto &b : loaded.boundaries )
      primaries.append( QString::fromStdString( b.name ) );
    m_secondaryByParent = paleo::inventory::secondaryHorizonsByParent( projectDir, primaries );
    m_fromDataService = true;
    applyLoadedScheme( loaded, true ); // 写入 SelectionContext（含 schemeId/revision）
    rebuildSchemeCombo( &choices );
    rebuildRevisionCombo( &choices );
    emit readinessMessage( tr( "已加载地层方案「%1」修订 %2" )
                               .arg( schemeDisplayName( loaded ),
                                     shortRevision( QString::fromStdString( loaded.revision.value ) ) ) );
    return;
  }
  m_secondaryByParent.clear();
  if ( !err.isEmpty() )
    emit readinessMessage( err );
  reloadFromBoundaries( fallbackBoundaries );
}

void SubIntervalSelectorBar::setSecondaryHorizons( const QMap<QString, QStringList> &secondaryByParent )
{
  m_secondaryByParent = secondaryByParent;
  rebuildSecondaryCombo();
}

void SubIntervalSelectorBar::buildSecondaryCombo( QWidget *row, QHBoxLayout *lay )
{
  m_secondary = new QComboBox( row );
  m_secondary->setObjectName( QStringLiteral( "subIntervalSecondaryCombo" ) );
  m_secondary->setAccessibleName( tr( "二级层段" ) );
  m_secondary->setMinimumContentsLength( 10 );
  m_secondary->setSizeAdjustPolicy( QComboBox::AdjustToContents );
  m_secondary->setMaximumWidth( fontMetrics().horizontalAdvance( QStringLiteral( "地" ) ) * 16 + 32 );
  m_secondary->setEnabled( false );
  m_secondary->setToolTip( tr( "当前一级层段暂无二级地震层位（如 horizon_charisma），使用一级整段。" ) );
  connect( m_secondary, QOverload<int>::of( &QComboBox::currentIndexChanged ), this,
           &SubIntervalSelectorBar::onSecondaryChanged );
  lay->addWidget( m_secondary );
}

void SubIntervalSelectorBar::refreshProjectResults()
{
  if (m_projectDir.isEmpty()) return;
  if (!m_fromDataService) { reloadFromProject(m_projectDir, m_fallbackBoundaries); return; }
  paleo::data::StratigraphicScheme loaded;
  QString error;
  paleo::strat::SchemeSelectorChoices choices;
  if (!paleo::strat::loadProjectSchemeFromDir(m_projectDir, m_current.schemeId, m_current.revision,
                                             loaded, nullptr, &error, &choices)) {
    emit readinessMessage(error); return;
  }
  rebuildSchemeCombo( &choices );
  rebuildRevisionCombo( &choices );
}

void SubIntervalSelectorBar::setSchemeSnapshot( const paleo::data::StratigraphicScheme &scheme )
{
  m_fromDataService = !scheme.id.empty();
  applyLoadedScheme( scheme, false );
  rebuildSchemeCombo();
  rebuildRevisionCombo();
}

void SubIntervalSelectorBar::applyLoadedScheme( const paleo::data::StratigraphicScheme &scheme, bool broadcast )
{
  m_scheme = scheme;
  rebuildParentCombo();
  const QString iid = m_parent ? m_parent->currentData().toString() : QString();
  applySelection( paleo::strat::makeSelection( m_scheme, iid ), broadcast );
}

void SubIntervalSelectorBar::rebuildSchemeCombo( const paleo::strat::SchemeSelectorChoices *choices )
{
  if ( !m_schemeCombo )
    return;
  m_schemeChoices.clear();
  m_schemeFilter.clear();
  m_schemePage = 0;
  if ( m_fromDataService && !m_projectDir.isEmpty() )
  {
    QVector<paleo::strat::SchemeChoice> schemes;
    QString err;
    if ( choices ) schemes = choices->schemes;
    else paleo::strat::listProjectSchemesFromDir( m_projectDir, schemes, &err );
    for ( const auto &c : schemes )
    {
      SubIntervalLabeledChoice row;
      row.id = c.id;
      row.label = c.name.isEmpty() ? c.id : c.name;
      m_schemeChoices.push_back( row );
    }
  }
  if ( m_schemeChoices.isEmpty() )
  {
    SubIntervalLabeledChoice row;
    row.id = QString::fromStdString( m_scheme.id );
    const QString name = schemeDisplayName( m_scheme );
    row.label = name.isEmpty() ? tr( "工程草稿" ) : name;
    m_schemeChoices.push_back( row );
  }
  refillSchemeComboPage( true );
}

void SubIntervalSelectorBar::rebuildRevisionCombo( const paleo::strat::SchemeSelectorChoices *choices )
{
  if ( !m_revisionCombo )
    return;
  m_revisionChoices.clear();
  m_revisionFilter.clear();
  m_revisionPage = 0;
  const QString schemeId = m_schemeCombo ? m_schemeCombo->currentData().toString()
                                         : QString::fromStdString( m_scheme.id );
  if ( m_fromDataService && !m_projectDir.isEmpty() && !schemeId.isEmpty() )
  {
    QVector<paleo::strat::SchemeRevisionChoice> revs;
    QString err;
    if ( choices ) revs = choices->revisions;
    else paleo::strat::listProjectSchemeRevisionsFromDir( m_projectDir, schemeId, revs, &err );
    for ( const auto &r : revs )
    {
      SubIntervalLabeledChoice row;
      row.id = r.revision;
      row.label = shortRevision( r.revision );
      if ( !r.note.isEmpty() )
        row.label += QStringLiteral( " · " ) + r.note;
      else if ( !r.created.isEmpty() )
        row.label += QStringLiteral( " · " ) + r.created;
      m_revisionChoices.push_back( row );
    }
  }
  if ( m_revisionChoices.isEmpty() )
  {
    SubIntervalLabeledChoice row;
    row.id = QString::fromStdString( m_scheme.revision.value );
    row.label = row.id.isEmpty() ? tr( "（草稿）" ) : shortRevision( row.id );
    m_revisionChoices.push_back( row );
  }
  refillRevisionComboPage( true );
}

void SubIntervalSelectorBar::refillSchemeComboPage( bool jumpToCurrent )
{
  if ( !m_schemeCombo )
    return;
  QVector<paleo::strat::LabeledIdChoice> all;
  all.reserve( m_schemeChoices.size() );
  for ( const auto &c : m_schemeChoices )
    all.push_back( { c.label, c.id } );
  const QString keep = QString::fromStdString( m_scheme.id );
  // 仅重建/清空过滤时跳到含当前方案的页；翻页按钮路径不得覆盖调用方页号。
  if ( jumpToCurrent && m_schemeFilter.trimmed().isEmpty() && !keep.isEmpty() )
  {
    int found = -1;
    for ( int i = 0; i < all.size(); ++i )
    {
      if ( all.at( i ).id == keep )
      {
        found = i;
        break;
      }
    }
    if ( found >= 0 )
      m_schemePage = found / paleo::strat::kSchemeRevisionPageSize;
  }
  const auto page = paleo::strat::pageLabeledChoices( all, m_schemeFilter, m_schemePage );
  m_schemePage = page.pageIndex;
  m_block = true;
  m_schemeCombo->clear();
  const QIcon ic = PaleoIcons::qgisTheme( QStringLiteral( "mIconPolygonLayer.svg" ) );
  for ( const auto &c : page.items )
  {
    m_schemeCombo->addItem( ic, c.label, c.id );
    m_schemeCombo->setItemData( m_schemeCombo->count() - 1, c.label, Qt::ToolTipRole );
  }
  const int idx = m_schemeCombo->findData( keep );
  if ( idx >= 0 )
  {
    m_schemeCombo->setCurrentIndex( idx );
    m_schemeCombo->setToolTip( m_schemeCombo->itemText( idx ) );
  }
  else
    m_schemeCombo->setCurrentIndex( -1 );
  m_block = false;
  updateSchemePageChrome();
  if ( QLineEdit *edit = m_schemeCombo->lineEdit() )
  {
    edit->setPlaceholderText( tr( "搜索方案…" ) );
    if ( !m_schemeFilter.isEmpty() )
      edit->setText( m_schemeFilter );
    else if ( !edit->hasFocus() )
      edit->setCursorPosition( 0 );
  }
}

void SubIntervalSelectorBar::refillRevisionComboPage( bool jumpToCurrent )
{
  if ( !m_revisionCombo )
    return;
  QVector<paleo::strat::LabeledIdChoice> all;
  all.reserve( m_revisionChoices.size() );
  for ( const auto &c : m_revisionChoices )
    all.push_back( { c.label, c.id } );
  const QString keep = QString::fromStdString( m_scheme.revision.value );
  if ( jumpToCurrent && m_revisionFilter.trimmed().isEmpty() && !keep.isEmpty() )
  {
    int found = -1;
    for ( int i = 0; i < all.size(); ++i )
    {
      if ( all.at( i ).id == keep )
      {
        found = i;
        break;
      }
    }
    if ( found >= 0 )
      m_revisionPage = found / paleo::strat::kSchemeRevisionPageSize;
  }
  const auto page = paleo::strat::pageLabeledChoices( all, m_revisionFilter, m_revisionPage );
  m_revisionPage = page.pageIndex;
  m_block = true;
  m_revisionCombo->clear();
  const QIcon ic = PaleoIcons::qgisTheme( QStringLiteral( "mActionHistory.svg" ) );
  for ( const auto &c : page.items )
  {
    m_revisionCombo->addItem( ic, c.label, c.id );
    m_revisionCombo->setItemData( m_revisionCombo->count() - 1, c.label, Qt::ToolTipRole );
  }
  const int idx = m_revisionCombo->findData( keep );
  if ( idx >= 0 )
  {
    m_revisionCombo->setCurrentIndex( idx );
    m_revisionCombo->setToolTip( m_revisionCombo->itemText( idx ) );
  }
  else
    m_revisionCombo->setCurrentIndex( -1 );
  m_block = false;
  updateRevisionPageChrome();
  if ( QLineEdit *edit = m_revisionCombo->lineEdit() )
  {
    edit->setPlaceholderText( tr( "搜索修订…" ) );
    if ( !m_revisionFilter.isEmpty() )
      edit->setText( m_revisionFilter );
    else if ( !edit->hasFocus() )
      edit->setCursorPosition( 0 );
  }
}

void SubIntervalSelectorBar::updateSchemePageChrome()
{
  QVector<paleo::strat::LabeledIdChoice> all;
  for ( const auto &c : m_schemeChoices )
    all.push_back( { c.label, c.id } );
  const auto page = paleo::strat::pageLabeledChoices( all, m_schemeFilter, m_schemePage );
  const bool multi = page.pageCount > 1;
  if ( m_schemePrev )
  {
    m_schemePrev->setVisible( multi );
    m_schemePrev->setEnabled( multi && page.pageIndex > 0 );
  }
  if ( m_schemeNext )
  {
    m_schemeNext->setVisible( multi );
    m_schemeNext->setEnabled( multi && page.pageIndex + 1 < page.pageCount );
  }
  if ( m_schemePageLabel )
  {
    m_schemePageLabel->setVisible( multi || !m_schemeFilter.isEmpty() );
    if ( page.filteredTotal == 0 )
      m_schemePageLabel->setText( tr( "无匹配方案" ) );
    else if ( multi )
      m_schemePageLabel->setText( tr( "%1/%2页 · 共%3" )
                                      .arg( page.pageIndex + 1 )
                                      .arg( page.pageCount )
                                      .arg( page.filteredTotal ) );
    else
      m_schemePageLabel->setText( tr( "共%1" ).arg( page.filteredTotal ) );
  }
}

void SubIntervalSelectorBar::updateRevisionPageChrome()
{
  QVector<paleo::strat::LabeledIdChoice> all;
  for ( const auto &c : m_revisionChoices )
    all.push_back( { c.label, c.id } );
  const auto page = paleo::strat::pageLabeledChoices( all, m_revisionFilter, m_revisionPage );
  const bool multi = page.pageCount > 1;
  if ( m_revisionPrev )
  {
    m_revisionPrev->setVisible( multi );
    m_revisionPrev->setEnabled( multi && page.pageIndex > 0 );
  }
  if ( m_revisionNext )
  {
    m_revisionNext->setVisible( multi );
    m_revisionNext->setEnabled( multi && page.pageIndex + 1 < page.pageCount );
  }
  if ( m_revisionPageLabel )
  {
    m_revisionPageLabel->setVisible( multi || !m_revisionFilter.isEmpty() );
    if ( page.filteredTotal == 0 )
      m_revisionPageLabel->setText( tr( "无匹配修订" ) );
    else if ( multi )
      m_revisionPageLabel->setText( tr( "%1/%2页 · 共%3" )
                                        .arg( page.pageIndex + 1 )
                                        .arg( page.pageCount )
                                        .arg( page.filteredTotal ) );
    else
      m_revisionPageLabel->setText( tr( "共%1" ).arg( page.filteredTotal ) );
  }
}

void SubIntervalSelectorBar::rebuildParentCombo()
{
  if ( m_selection )
  {
    QSet<QString> boundaries, retired;
    for ( const auto &boundary : m_scheme.boundaries )
    {
      boundaries.insert( QString::fromStdString( boundary.id.value ) );
      boundaries.insert( QString::fromStdString( boundary.name ) );
    }
    for ( const auto &sub : m_scheme.subIntervals )
      retired.insert( QString::fromStdString( sub.id.value ) );
    m_selection->setAnalysisHorizonIdentities( boundaries, retired );
  }
  m_block = true;
  const QString keep = m_parent->currentData().toString();
  m_parent->clear();
  const auto opts = paleo::strat::selectorOptions( m_scheme );
  for ( const auto &p : opts )
    m_parent->addItem( p.label, p.intervalId );
  int idx = m_parent->findData( keep );
  if ( idx < 0 && m_current.isValid() )
    idx = m_parent->findData( m_current.intervalId );
  if ( idx < 0 && m_parent->count() > 0 )
    idx = 0;
  if ( idx >= 0 )
    m_parent->setCurrentIndex( idx );
  m_block = false;
  rebuildSecondaryCombo();
}

void SubIntervalSelectorBar::rebuildSecondaryCombo()
{
  if ( !m_secondary )
    return;
  const QString parentId = m_parent ? m_parent->currentData().toString() : QString();
  const UnitSelection parentSel = paleo::strat::makeSelection( m_scheme, parentId );
  const QString parentKey = parentSel.isValid() && !parentSel.topBoundary.isEmpty() && !parentSel.bottomBoundary.isEmpty()
                                ? ( parentSel.topBoundary + QStringLiteral( "–" ) + parentSel.bottomBoundary )
                                : QString();
  const QStringList secs = parentKey.isEmpty() ? QStringList{} : m_secondaryByParent.value( parentKey );
  const auto pairs = parentKey.isEmpty()
                         ? QVector<paleo::horizon::HorizonBoundaryPair>{}
                         : paleo::horizon::deriveSecondaryIntervals( parentSel.topBoundary,
                                                                     parentSel.bottomBoundary, secs );
  const bool prevBlock = m_block;
  m_block = true;
  m_secondary->clear();
  m_secondary->addItem( parentKey.isEmpty() ? tr( "整段" ) : tr( "整段（%1）" ).arg( parentKey ), QString() );
  if ( pairs.isEmpty() )
  {
    m_secondary->setEnabled( false );
    m_secondary->setToolTip( tr( "当前一级层段暂无二级地震层位（如 horizon_charisma），使用一级整段。" ) );
  }
  else
  {
    for ( const auto &p : pairs )
    {
      const QString shortLabel = paleo::horizon::shortHorizonDisplayName( p.top )
                                 + QStringLiteral( "–" )
                                 + paleo::horizon::shortHorizonDisplayName( p.bottom );
      const QString payload = p.top + QChar( 0x1f ) + p.bottom;
      m_secondary->addItem( shortLabel, payload );
      m_secondary->setItemData( m_secondary->count() - 1, p.displayLabel(), Qt::ToolTipRole );
    }
    m_secondary->setEnabled( true );
    m_secondary->setToolTip( tr( "选择一级整段，或由二级地震层位切分的相邻二级层段（按 TWT 顺序）。" ) );
    if ( m_current.isSecondaryInterval() && m_current.intervalId == parentId )
    {
      const int hit = m_secondary->findData( m_current.secondaryTop + QChar( 0x1f ) + m_current.secondaryBottom );
      if ( hit >= 0 )
        m_secondary->setCurrentIndex( hit );
    }
  }
  m_block = prevBlock;
}

QString SubIntervalSelectorBar::readinessText() const
{
  if ( m_scheme.boundaries.empty() )
    return tr( "未加载界限" );
  if ( m_scheme.intervals.empty() )
    return tr( "界限不足" );
  const QString schemeBit = m_fromDataService
                                ? tr( "%1 · %2" )
                                      .arg( schemeDisplayName( m_scheme ),
                                            shortRevision( QString::fromStdString( m_scheme.revision.value ) ) )
                                : tr( "草稿" );
  if ( !m_current.isValid() )
    return tr( "%1 · 未选层段" ).arg( schemeBit );
  return tr( "%1 · %2" ).arg( schemeBit, m_current.displayName );
}

bool SubIntervalSelectorBar::loadSelectedScheme( bool broadcast )
{
  if ( !m_fromDataService || m_projectDir.isEmpty() || !m_schemeCombo || !m_revisionCombo )
    return false;
  const QString sid = m_schemeCombo->currentData().toString();
  const QString rev = m_revisionCombo->currentData().toString();
  paleo::data::StratigraphicScheme loaded;
  QString err;
  if ( !paleo::strat::loadProjectSchemeFromDir( m_projectDir, sid, rev, loaded, nullptr, &err ) )
  {
    if ( !err.isEmpty() )
      emit readinessMessage( err );
    return false;
  }
  applyLoadedScheme( loaded, broadcast );
  return true;
}

void SubIntervalSelectorBar::onSchemeFilterEdited( const QString &text )
{
  if ( m_block )
    return;
  m_schemeFilter = text;
  m_schemePage = 0;
  refillSchemeComboPage( text.trimmed().isEmpty() );
}

void SubIntervalSelectorBar::onRevisionFilterEdited( const QString &text )
{
  if ( m_block )
    return;
  m_revisionFilter = text;
  m_revisionPage = 0;
  refillRevisionComboPage( text.trimmed().isEmpty() );
}

void SubIntervalSelectorBar::onSchemeChanged( int index )
{
  if ( m_block || index < 0 )
    return;
  m_schemeFilter.clear();
  rebuildRevisionCombo();
  if ( loadSelectedScheme( true ) )
    rebuildRevisionCombo(); // 按已加载修订（空 revision = head）重新填充并选中，避免下拉空白
  else if ( !m_fromDataService )
    rebuildParentCombo();
}

void SubIntervalSelectorBar::onRevisionChanged( int index )
{
  if ( m_block || index < 0 )
    return;
  m_revisionFilter.clear();
  loadSelectedScheme( true );
}

void SubIntervalSelectorBar::onParentChanged( int index )
{
  if ( m_block ) return;
  const QString id = m_parent->itemData( index ).toString();
  rebuildSecondaryCombo();
  applySelection( paleo::strat::makeSelection( m_scheme, id ), true );
}

void SubIntervalSelectorBar::onSecondaryChanged( int index )
{
  if ( m_block || !m_secondary || !m_parent ) return;
  const QString parentId = m_parent->currentData().toString();
  UnitSelection sel = paleo::strat::makeSelection( m_scheme, parentId );
  if ( !sel.isValid() )
    return;
  const QString payload = m_secondary->itemData( index ).toString();
  if ( !payload.isEmpty() )
  {
    const QStringList parts = payload.split( QChar( 0x1f ) );
    if ( parts.size() == 2 )
    {
      sel.secondaryTop = parts[0];
      sel.secondaryBottom = parts[1];
      sel.displayName = paleo::horizon::shortHorizonDisplayName( parts[0] )
                        + QStringLiteral( "–" )
                        + paleo::horizon::shortHorizonDisplayName( parts[1] );
    }
  }
  applySelection( sel, true );
}

void SubIntervalSelectorBar::applySelection( const UnitSelection &sel, bool broadcast )
{
  m_current = sel;
  setStatusText( readinessText() );
  if ( broadcast && m_selection )
    m_selection->setActiveUnit( sel );
  emit unitSelectionCommitted( sel );
}

void SubIntervalSelectorBar::syncFromContext( const UnitSelection &unit )
{
  if ( unit == m_current )
    return;
  m_current = unit;
  if ( m_parent )
  {
    m_block = true;
    m_parent->setCurrentIndex( unit.isValid() ? m_parent->findData( unit.intervalId ) : -1 );
    m_block = false;
    rebuildSecondaryCombo();
  }
  setStatusText( readinessText() );
}

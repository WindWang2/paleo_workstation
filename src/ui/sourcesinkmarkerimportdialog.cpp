// 层：视图
#include "sourcesinkmarkerimportdialog.h"

#include "paleotheme.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QSignalBlocker>
#include <QTreeWidget>
#include <QVBoxLayout>

#include <cmath>

namespace SourceSink
{

namespace
{
constexpr int kRoleIndex = Qt::UserRole;
constexpr int kRoleSectionId = Qt::UserRole + 1;
constexpr int kRoleLinked = Qt::UserRole + 2;
constexpr int kRoleSearchText = Qt::UserRole + 3;
} // namespace

QString SourceSinkMarkerImportDialog::originKey( const QString &sectionId, const QString &markerId )
{
  return sectionId.trimmed() + QLatin1Char( ':' ) + markerId.trimmed();
}

SourceSinkMarkerImportDialog::SourceSinkMarkerImportDialog(
    const QVector<SeismicMarkerSeed> &candidates,
    const QSet<QString> &alreadyLinkedKeys,
    const QString &activeUnitId,
    QWidget *parent )
  : QDialog( parent )
  , m_candidates( candidates )
  , m_alreadyLinkedKeys( alreadyLinkedKeys )
  , m_activeUnitId( activeUnitId.trimmed() )
{
  setObjectName( QStringLiteral( "sourceSinkMarkerImportDialog" ) );
  setWindowTitle( tr( "从地震标注点批量引入源" ) );
  resize( 820, 480 );

  const auto &tok = PaleoTheme::tokens();
  auto *root = new QVBoxLayout( this );
  root->setContentsMargins( tok.spacingMd, tok.spacingMd, tok.spacingMd, tok.spacingMd );
  root->setSpacing( tok.spacingSm );

  auto *filterBar = new QHBoxLayout();
  filterBar->setSpacing( tok.spacingSm );
  filterBar->addWidget( new QLabel( tr( "所属剖面：" ), this ) );

  m_sectionCombo = new QComboBox( this );
  m_sectionCombo->setObjectName( QStringLiteral( "ssImportSectionCombo" ) );
  m_sectionCombo->setMinimumWidth( 160 );
  filterBar->addWidget( m_sectionCombo );

  m_filterEdit = new QLineEdit( this );
  m_filterEdit->setObjectName( QStringLiteral( "ssImportFilterEdit" ) );
  m_filterEdit->setPlaceholderText( tr( "按标注名、类别或层位筛选…" ) );
  m_filterEdit->setClearButtonEnabled( true );
  filterBar->addWidget( m_filterEdit, 1 );

  m_hideLinkedCheck = new QCheckBox( tr( "隐藏已引入" ), this );
  m_hideLinkedCheck->setObjectName( QStringLiteral( "ssImportHideLinkedCheck" ) );
  filterBar->addWidget( m_hideLinkedCheck );
  root->addLayout( filterBar );

  m_tree = new QTreeWidget( this );
  m_tree->setObjectName( QStringLiteral( "ssImportMarkerTree" ) );
  m_tree->setRootIsDecorated( false );
  m_tree->setAlternatingRowColors( true );
  m_tree->setSortingEnabled( false );
  m_tree->setHeaderLabels( {
      tr( "标注点" ),
      tr( "所属剖面" ),
      tr( "类别" ),
      tr( "层位 / 单元" ),
      tr( "TWT (ms)" ),
      tr( "平面坐标" ),
      tr( "状态" ),
  } );
  m_tree->header()->setSectionResizeMode( 0, QHeaderView::Stretch );
  m_tree->header()->setSectionResizeMode( 1, QHeaderView::ResizeToContents );
  m_tree->header()->setSectionResizeMode( 2, QHeaderView::ResizeToContents );
  m_tree->header()->setSectionResizeMode( 3, QHeaderView::ResizeToContents );
  m_tree->header()->setSectionResizeMode( 4, QHeaderView::ResizeToContents );
  m_tree->header()->setSectionResizeMode( 5, QHeaderView::ResizeToContents );
  m_tree->header()->setSectionResizeMode( 6, QHeaderView::ResizeToContents );
  root->addWidget( m_tree, 1 );

  auto *actionBar = new QHBoxLayout();
  actionBar->setSpacing( tok.spacingSm );
  m_selectAllBtn = new QPushButton( tr( "全选可见" ), this );
  m_selectAllBtn->setObjectName( QStringLiteral( "ssImportSelectAllBtn" ) );
  m_clearAllBtn = new QPushButton( tr( "取消全选" ), this );
  m_clearAllBtn->setObjectName( QStringLiteral( "ssImportClearAllBtn" ) );
  actionBar->addWidget( m_selectAllBtn );
  actionBar->addWidget( m_clearAllBtn );
  actionBar->addSpacing( tok.spacingMd );
  actionBar->addWidget( new QLabel( tr( "默认方位角：" ), this ) );

  m_azimuthSpin = new QDoubleSpinBox( this );
  m_azimuthSpin->setObjectName( QStringLiteral( "ssImportAzimuthSpin" ) );
  m_azimuthSpin->setRange( 0.0, 359.9 );
  m_azimuthSpin->setDecimals( 1 );
  m_azimuthSpin->setSingleStep( 5.0 );
  m_azimuthSpin->setSuffix( QStringLiteral( "°" ) );
  m_azimuthSpin->setValue( 0.0 );
  actionBar->addWidget( m_azimuthSpin );
  actionBar->addStretch( 1 );

  m_buttons = new QDialogButtonBox( QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this );
  m_buttons->button( QDialogButtonBox::Ok )->setText( tr( "引入所选源点" ) );
  m_buttons->button( QDialogButtonBox::Cancel )->setText( tr( "取消" ) );
  actionBar->addWidget( m_buttons );
  root->addLayout( actionBar );

  populateSections();
  populateRows();
  applyFilters();
  updateButtonState();

  connect( m_sectionCombo, QOverload<int>::of( &QComboBox::currentIndexChanged ),
           this, &SourceSinkMarkerImportDialog::applyFilters );
  connect( m_filterEdit, &QLineEdit::textChanged,
           this, &SourceSinkMarkerImportDialog::applyFilters );
  connect( m_hideLinkedCheck, &QCheckBox::toggled,
           this, &SourceSinkMarkerImportDialog::applyFilters );
  connect( m_tree, &QTreeWidget::itemChanged,
           this, &SourceSinkMarkerImportDialog::updateButtonState );
  connect( m_selectAllBtn, &QPushButton::clicked, this, [this]() { setAllVisibleChecked( true ); } );
  connect( m_clearAllBtn, &QPushButton::clicked, this, [this]() { setAllVisibleChecked( false ); } );
  connect( m_buttons, &QDialogButtonBox::accepted, this, &QDialog::accept );
  connect( m_buttons, &QDialogButtonBox::rejected, this, &QDialog::reject );
}

void SourceSinkMarkerImportDialog::populateSections()
{
  m_sectionCombo->clear();
  m_sectionCombo->addItem( tr( "全部剖面" ), QString() );
  QSet<QString> seen;
  for ( const SeismicMarkerSeed &seed : m_candidates )
  {
    const QString secId = seed.sectionId.trimmed();
    if ( secId.isEmpty() || seen.contains( secId ) )
      continue;
    seen.insert( secId );
    const QString label = seed.sectionTitle.trimmed().isEmpty() ? secId : seed.sectionTitle.trimmed();
    m_sectionCombo->addItem( label, secId );
  }
}

void SourceSinkMarkerImportDialog::populateRows()
{
  const QSignalBlocker blocker( m_tree );
  m_tree->clear();

  bool hasUnitMatch = false;
  if ( !m_activeUnitId.isEmpty() )
  {
    for ( const SeismicMarkerSeed &seed : m_candidates )
    {
      const bool linked = m_alreadyLinkedKeys.contains( originKey( seed.sectionId, seed.markerId ) );
      if ( !linked && seed.unitId == m_activeUnitId )
      {
        hasUnitMatch = true;
        break;
      }
    }
  }

  for ( int i = 0; i < m_candidates.size(); ++i )
  {
    const SeismicMarkerSeed &seed = m_candidates[i];
    const bool linked = m_alreadyLinkedKeys.contains( originKey( seed.sectionId, seed.markerId ) );
    const bool validPt = isValidPoint( seed.mapPoint );
    const QString stratumText = !seed.horizonName.trimmed().isEmpty()
                                    ? seed.horizonName.trimmed()
                                    : seed.unitPath.trimmed();
    const QString twtText = std::isfinite( seed.twtMs )
                                ? QString::number( seed.twtMs, 'f', 1 )
                                : QStringLiteral( "—" );
    const QString coordText = validPt
                                  ? QStringLiteral( "(%1, %2)" )
                                        .arg( QString::number( seed.mapPoint.x(), 'f', 1 ),
                                              QString::number( seed.mapPoint.y(), 'f', 1 ) )
                                  : tr( "缺平面坐标" );
    const QString statusText = linked ? tr( "已引入" )
                                      : ( validPt ? tr( "可引入" ) : tr( "无坐标" ) );

    auto *item = new QTreeWidgetItem( m_tree );
    item->setText( 0, seed.markerLabel.isEmpty() ? seed.markerId : seed.markerLabel );
    item->setText( 1, seed.sectionTitle.isEmpty() ? seed.sectionId : seed.sectionTitle );
    item->setText( 2, seed.category );
    item->setText( 3, stratumText );
    item->setText( 4, twtText );
    item->setText( 5, coordText );
    item->setText( 6, statusText );

    item->setData( 0, kRoleIndex, i );
    item->setData( 0, kRoleSectionId, seed.sectionId );
    item->setData( 0, kRoleLinked, linked );
    item->setData( 0, kRoleSearchText,
                   QStringLiteral( "%1 %2 %3 %4" )
                       .arg( seed.markerLabel, seed.sectionTitle, seed.category, stratumText )
                       .toLower() );

    Qt::ItemFlags flags = Qt::ItemIsSelectable | Qt::ItemIsEnabled;
    if ( validPt )
      flags |= Qt::ItemIsUserCheckable;
    item->setFlags( flags );

    const bool defaultChecked = validPt && !linked && ( !hasUnitMatch || seed.unitId == m_activeUnitId );
    item->setCheckState( 0, defaultChecked ? Qt::Checked : Qt::Unchecked );
    if ( linked || !validPt )
      PaleoTheme::setItemTextColor( item, 6, PaleoTheme::ItemTextColor::Muted );
  }
}

void SourceSinkMarkerImportDialog::applyFilters()
{
  const QString secFilter = m_sectionCombo->currentData().toString();
  const QString kw = m_filterEdit->text().trimmed().toLower();
  const bool hideLinked = m_hideLinkedCheck->isChecked();

  for ( int i = 0; i < m_tree->topLevelItemCount(); ++i )
  {
    QTreeWidgetItem *item = m_tree->topLevelItem( i );
    const bool secMatch = secFilter.isEmpty() || item->data( 0, kRoleSectionId ).toString() == secFilter;
    const bool kwMatch = kw.isEmpty() || item->data( 0, kRoleSearchText ).toString().contains( kw );
    const bool linkMatch = !hideLinked || !item->data( 0, kRoleLinked ).toBool();
    item->setHidden( !( secMatch && kwMatch && linkMatch ) );
  }
  updateButtonState();
}

void SourceSinkMarkerImportDialog::setAllVisibleChecked( bool checked )
{
  const QSignalBlocker blocker( m_tree );
  for ( int i = 0; i < m_tree->topLevelItemCount(); ++i )
  {
    QTreeWidgetItem *item = m_tree->topLevelItem( i );
    if ( item->isHidden() || !( item->flags() & Qt::ItemIsUserCheckable ) )
      continue;
    if ( checked && item->data( 0, kRoleLinked ).toBool() )
      continue;
    item->setCheckState( 0, checked ? Qt::Checked : Qt::Unchecked );
  }
  updateButtonState();
}

int SourceSinkMarkerImportDialog::visibleRowCount() const
{
  int count = 0;
  for ( int i = 0; i < m_tree->topLevelItemCount(); ++i )
    if ( !m_tree->topLevelItem( i )->isHidden() )
      ++count;
  return count;
}

QVector<SeismicMarkerSeed> SourceSinkMarkerImportDialog::selectedSeeds() const
{
  QVector<SeismicMarkerSeed> out;
  for ( int i = 0; i < m_tree->topLevelItemCount(); ++i )
  {
    const QTreeWidgetItem *item = m_tree->topLevelItem( i );
    if ( item->checkState( 0 ) != Qt::Checked )
      continue;
    bool idxOk = false;
    const int idx = item->data( 0, kRoleIndex ).toInt( &idxOk );
    if ( idxOk && idx >= 0 && idx < m_candidates.size() )
      out.append( m_candidates[idx] );
  }
  return out;
}

double SourceSinkMarkerImportDialog::defaultAzimuthDeg() const
{
  return m_azimuthSpin ? normalizeAzimuthDeg( m_azimuthSpin->value() ) : 0.0;
}

void SourceSinkMarkerImportDialog::updateButtonState()
{
  if ( !m_buttons )
    return;
  int checkedCount = 0;
  for ( int i = 0; i < m_tree->topLevelItemCount(); ++i )
  {
    if ( m_tree->topLevelItem( i )->checkState( 0 ) == Qt::Checked )
      ++checkedCount;
  }
  if ( QPushButton *ok = m_buttons->button( QDialogButtonBox::Ok ) )
  {
    ok->setEnabled( checkedCount > 0 );
    ok->setText( checkedCount > 0 ? tr( "引入所选源点 (%1)" ).arg( checkedCount )
                                  : tr( "引入所选源点" ) );
  }
}

} // namespace SourceSink

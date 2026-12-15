// 层：视图
#include "vdbdownloadpage.h"
#include "../paleotheme.h"

#include <QAbstractItemView>
#include <QComboBox>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QIntValidator>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QSignalBlocker>
#include <QSizePolicy>
#include <QTableWidget>
#include <QVBoxLayout>

namespace paleo::vdb {

QWidget *VdbDownloadPage::buildPackagesPane() {
  auto *pane = new QWidget(this);
  pane->setObjectName(QStringLiteral("vdbPackagePane"));
  auto *layout = new QVBoxLayout(pane);
  layout->setContentsMargins(0, 0, 0, 0);
  layout->setSpacing(PaleoTheme::tokens().spacingSm);

  auto *title = new QLabel(tr("数据上传记录"), pane);
  title->setFont(PaleoTheme::bodyFont(PaleoTheme::tokens().titlePt));
  layout->addWidget(title);

  auto *filterGrid = new QGridLayout;
  filterGrid->setContentsMargins(0, 0, 0, 0);
  filterGrid->setSpacing(PaleoTheme::tokens().spacingXs);
  m_source = new QComboBox(pane);
  m_source->setObjectName(QStringLiteral("vdbSourceFilter"));
  m_source->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
  m_source->setMinimumContentsLength(4);
  m_creator = new QLineEdit(pane);
  m_creator->setObjectName(QStringLiteral("vdbCreatorFilter"));
  m_creator->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
  m_creator->setPlaceholderText(tr("上传人"));
  m_packageSearch = new QPushButton(tr("查询"), pane);
  m_packageSearch->setObjectName(QStringLiteral("vdbPackageSearch"));
  filterGrid->addWidget(m_source, 0, 0);
  filterGrid->addWidget(m_creator, 0, 1);
  filterGrid->addWidget(m_packageSearch, 0, 2);
  filterGrid->setColumnStretch(0, 1);
  filterGrid->setColumnStretch(1, 1);
  layout->addLayout(filterGrid);

  m_packageTable = new QTableWidget(0, 4, pane);
  m_packageTable->setObjectName(QStringLiteral("vdbPackageTable"));
  m_packageTable->setHorizontalHeaderLabels({tr("数据包名称"), tr("来源软件"), tr("上传人"), tr("上传时间")});
  m_packageTable->setSelectionBehavior(QAbstractItemView::SelectRows);
  m_packageTable->setSelectionMode(QAbstractItemView::SingleSelection);
  m_packageTable->setEditTriggers(QAbstractItemView::NoEditTriggers);
  m_packageTable->verticalHeader()->setVisible(true);
  m_packageTable->horizontalHeader()->setSectionResizeMode(QHeaderView::Interactive);
  m_packageTable->horizontalHeader()->setStretchLastSection(true);
  m_packageTable->setMinimumHeight(64);
  layout->addWidget(m_packageTable, 1);

  auto *pager = new QGridLayout;
  pager->setContentsMargins(0, 0, 0, 0);
  pager->setSpacing(PaleoTheme::tokens().spacingXs);
  m_packageTotalLabel = new QLabel(tr("共 0 条"), pane);
  m_packagePrev = new QPushButton(tr("<"), pane);
  m_packagePrev->setObjectName(QStringLiteral("vdbPackagePrev"));
  m_packagePageLabel = new QLabel(QStringLiteral("1/1"), pane);
  m_packagePageLabel->setObjectName(QStringLiteral("vdbPackagePageLabel"));
  m_packageNext = new QPushButton(tr(">"), pane);
  m_packageNext->setObjectName(QStringLiteral("vdbPackageNext"));
  m_packageJump = new QLineEdit(pane);
  m_packageJump->setObjectName(QStringLiteral("vdbPackageJump"));
  m_packageJump->setValidator(new QIntValidator(1, 999999, m_packageJump));
  m_packageJump->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
  m_packageJump->setMaximumWidth(46);
  m_packageJump->setPlaceholderText(tr("页"));
  m_packageJumpBtn = new QPushButton(tr("跳转"), pane);
  m_packageJumpBtn->setObjectName(QStringLiteral("vdbPackageJumpButton"));

  pager->addWidget(m_packageTotalLabel, 0, 0, 1, 2);
  pager->addWidget(m_packagePrev, 0, 2);
  pager->addWidget(m_packagePageLabel, 0, 3);
  pager->addWidget(m_packageNext, 0, 4);
  pager->addWidget(m_packageJump, 1, 2, 1, 2);
  pager->addWidget(m_packageJumpBtn, 1, 4);
  pager->setColumnStretch(0, 1);
  layout->addLayout(pager);

  connect(m_packageSearch, &QPushButton::clicked, this, [this] { requestPackagePage(1); });
  connect(m_creator, &QLineEdit::returnPressed, this, [this] { requestPackagePage(1); });
  connect(m_source, &QComboBox::currentIndexChanged, this, [this] {
    if (!m_loadingCatalog) requestPackagePage(1);
  });
  connect(m_packagePrev, &QPushButton::clicked, this, [this] { requestPackagePage(m_packagePage - 1); });
  connect(m_packageNext, &QPushButton::clicked, this, [this] { requestPackagePage(m_packagePage + 1); });
  const auto jumpPkg = [this] {
    bool ok = false;
    const int target = m_packageJump->text().trimmed().toInt(&ok);
    if (ok && target >= 1) requestPackagePage(target);
  };
  connect(m_packageJumpBtn, &QPushButton::clicked, this, jumpPkg);
  connect(m_packageJump, &QLineEdit::returnPressed, this, jumpPkg);
  connect(m_packageTable, &QTableWidget::itemSelectionChanged, this, &VdbDownloadPage::onPackageRowChanged);

  return pane;
}

void VdbDownloadPage::requestPackagePage(int page) {
  const int target = qMax(1, page);
  const QString software = m_source ? m_source->currentData().toString() : QString();
  const QString creator = m_creator ? m_creator->text().trimmed() : QString();
  emit packagesRequested(target, kVdbPageSize, software, creator);
}

void VdbDownloadPage::setPackages(const QVector<VdbPackage> &packages, qint64 total, int currentPage, int pageSize,
                                  bool emitSelected) {
  m_packages = packages;
  m_packageTotal = qMax<qint64>(total >= 0 ? total : packages.size(), packages.size());
  m_packagePage = qMax(1, currentPage);
  const int safeSize = qMax(1, pageSize);
  m_packagePageCount = qMax(1, int((m_packageTotal + safeSize - 1) / safeSize));

  const QSignalBlocker blocker(m_packageTable);
  m_packageTable->setRowCount(packages.size());
  const int rowHeight = PaleoTheme::tableRowHeight(PaleoTheme::currentDensity());
  const int startNumber = (m_packagePage - 1) * safeSize + 1;
  int matchRow = -1;
  for (int row = 0; row < packages.size(); ++row) {
    const VdbPackage &pkg = packages.at(row);
    m_packageTable->setRowHeight(row, rowHeight);
    m_packageTable->setVerticalHeaderItem(row, new QTableWidgetItem(QString::number(startNumber + row)));
    auto *nameItem = new QTableWidgetItem(pkg.packageName.isEmpty() ? pkg.id : pkg.packageName);
    nameItem->setData(Qt::UserRole, pkg.id);
    nameItem->setToolTip(pkg.packageName);
    const QString swText = pkg.softwareVersion.isEmpty()
                               ? pkg.software
                               : QStringLiteral("%1 (%2)").arg(pkg.software, pkg.softwareVersion);
    m_packageTable->setItem(row, 0, nameItem);
    m_packageTable->setItem(row, 1, new QTableWidgetItem(swText));
    m_packageTable->setItem(row, 2, new QTableWidgetItem(pkg.creator));
    m_packageTable->setItem(row, 3, new QTableWidgetItem(pkg.createDate));
    if (!m_selectedPackageId.isEmpty() && pkg.id == m_selectedPackageId) matchRow = row;
  }

  updatePackagePager();

  if (packages.isEmpty()) {
    m_selectedPackageId.clear();
    return;
  }
  const int selectRow = matchRow >= 0 ? matchRow : 0;
  const QString newPkgId = packages.at(selectRow).id;
  {
    const QSignalBlocker selBlocker(m_packageTable);
    m_packageTable->selectRow(selectRow);
  }
  if (newPkgId != m_selectedPackageId) {
    m_selectedPackageId = newPkgId;
    if (emitSelected) emit packageSelected(m_selectedPackageId);
  }
}

void VdbDownloadPage::updatePackagePager() {
  if (m_packageTotalLabel) m_packageTotalLabel->setText(tr("共 %1 条").arg(m_packageTotal));
  if (m_packagePageLabel)
    m_packagePageLabel->setText(QStringLiteral("%1/%2").arg(m_packagePage).arg(m_packagePageCount));
  if (m_packagePrev) m_packagePrev->setEnabled(!m_busy && m_connected && m_packagePage > 1);
  if (m_packageNext) m_packageNext->setEnabled(!m_busy && m_connected && m_packagePage < m_packagePageCount);
}

void VdbDownloadPage::onPackageRowChanged() {
  const auto items = m_packageTable->selectedItems();
  if (items.isEmpty()) return;
  const int row = items.first()->row();
  if (row < 0 || row >= m_packages.size()) return;
  const QString pkgId = m_packages.at(row).id;
  if (pkgId.isEmpty() || pkgId == m_selectedPackageId) return;
  m_selectedPackageId = pkgId;
  emit packageSelected(m_selectedPackageId);
}

QString VdbDownloadPage::currentPackageId() const { return m_selectedPackageId; }

} // namespace paleo::vdb

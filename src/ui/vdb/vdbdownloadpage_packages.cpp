// 层：视图
#include "vdbdownloadpage.h"
#include "../paleotheme_tokens.h"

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
  const auto &tokens = PaleoTheme::tokens();
  layout->setContentsMargins(0, 0, tokens.spacingXs, 0);
  layout->setSpacing(tokens.spacingSm);

  auto *title = new QLabel(tr("数据上传记录"), pane);
  title->setFont(PaleoTheme::bodyFont(tokens.titlePt));
  layout->addWidget(title);

  m_pkgFilterGrid = new QGridLayout;
  m_pkgFilterGrid->setContentsMargins(0, 0, 0, 0);
  m_pkgFilterGrid->setSpacing(tokens.spacingXs);
  m_pkgSoftwareLabel = new QLabel(tr("专业软件"), pane);
  m_source = new QComboBox(pane);
  m_source->setObjectName(QStringLiteral("vdbSourceFilter"));
  m_source->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
  m_source->setMinimumContentsLength(4);
  m_pkgCreatorLabel = new QLabel(tr("上传用户"), pane);
  m_creator = new QLineEdit(pane);
  m_creator->setObjectName(QStringLiteral("vdbCreatorFilter"));
  m_creator->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
  m_creator->setPlaceholderText(tr("上传人"));
  m_packageSearch = new QPushButton(tr("查询"), pane);
  m_packageSearch->setObjectName(QStringLiteral("vdbPackageSearch"));
  m_packageSearch->setAutoDefault(false);
  m_packageSearch->setDefault(false);
  layout->addLayout(m_pkgFilterGrid);

  m_packageTable = new QTableWidget(0, 4, pane);
  m_packageTable->setObjectName(QStringLiteral("vdbPackageTable"));
  m_packageTable->setHorizontalHeaderLabels({tr("专业软件"), tr("软件版本"), tr("上传时间"), tr("上传用户")});
  m_packageTable->setSelectionBehavior(QAbstractItemView::SelectRows);
  m_packageTable->setSelectionMode(QAbstractItemView::SingleSelection);
  m_packageTable->setEditTriggers(QAbstractItemView::NoEditTriggers);
  m_packageTable->verticalHeader()->setVisible(true);
  auto *pkgHeader = m_packageTable->horizontalHeader();
  pkgHeader->setMinimumSectionSize(44);
  pkgHeader->setStretchLastSection(false);
  pkgHeader->setSectionResizeMode(0, QHeaderView::Stretch);
  pkgHeader->setSectionResizeMode(1, QHeaderView::ResizeToContents);
  pkgHeader->setSectionResizeMode(2, QHeaderView::ResizeToContents);
  pkgHeader->setSectionResizeMode(3, QHeaderView::ResizeToContents);
  m_packageTable->setMinimumHeight(60);
  layout->addWidget(m_packageTable, 1);

  m_pkgPagerGrid = new QGridLayout;
  m_pkgPagerGrid->setContentsMargins(0, 0, 0, 0);
  m_pkgPagerGrid->setSpacing(tokens.spacingXs);
  m_packageTotalLabel = new QLabel(tr("共 0 条"), pane);
  m_packageTotalLabel->setObjectName(QStringLiteral("vdbPackageTotalLabel"));
  m_packagePrev = new QPushButton(tr("<"), pane);
  m_packagePrev->setObjectName(QStringLiteral("vdbPackagePrev"));
  m_packagePrev->setAutoDefault(false);
  m_packagePrev->setDefault(false);
  m_packagePageLabel = new QLabel(QStringLiteral("1/1"), pane);
  m_packagePageLabel->setObjectName(QStringLiteral("vdbPackagePageLabel"));
  m_packagePageLabel->setAlignment(Qt::AlignCenter);
  m_packageNext = new QPushButton(tr(">"), pane);
  m_packageNext->setObjectName(QStringLiteral("vdbPackageNext"));
  m_packageNext->setAutoDefault(false);
  m_packageNext->setDefault(false);
  m_packageJump = new QLineEdit(pane);
  m_packageJump->setObjectName(QStringLiteral("vdbPackageJump"));
  m_packageJump->setValidator(new QIntValidator(1, 999999, m_packageJump));
  constexpr int kJumpInputWidth = 52;
  m_packageJump->setFixedWidth(kJumpInputWidth);
  m_packageJump->setAlignment(Qt::AlignCenter);
  m_packageJump->setPlaceholderText(tr("页码"));
  m_packageJumpBtn = new QPushButton(tr("跳转"), pane);
  m_packageJumpBtn->setObjectName(QStringLiteral("vdbPackageJumpButton"));
  m_packageJumpBtn->setAutoDefault(false);
  m_packageJumpBtn->setDefault(false);
  layout->addLayout(m_pkgPagerGrid);
  reflowPackagePane(true);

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

void VdbDownloadPage::reflowPackagePane(bool stacked) {
  if (m_packageTable) m_packageTable->setMinimumHeight(stacked ? 60 : 220);
  if (m_pkgSoftwareLabel) m_pkgSoftwareLabel->setVisible(!stacked);
  if (m_pkgCreatorLabel) m_pkgCreatorLabel->setVisible(!stacked);
  if (m_pkgFilterGrid) {
    while (QLayoutItem *it = m_pkgFilterGrid->takeAt(0)) delete it;
    for (int c = 0; c < 6; ++c) m_pkgFilterGrid->setColumnStretch(c, 0);
    if (stacked) {
      m_pkgFilterGrid->addWidget(m_source, 0, 0);
      m_pkgFilterGrid->addWidget(m_creator, 0, 1);
      m_pkgFilterGrid->addWidget(m_packageSearch, 0, 2);
      m_pkgFilterGrid->setColumnStretch(0, 1);
      m_pkgFilterGrid->setColumnStretch(1, 1);
    } else {
      m_pkgFilterGrid->addWidget(m_pkgSoftwareLabel, 0, 0);
      m_pkgFilterGrid->addWidget(m_source, 0, 1);
      m_pkgFilterGrid->addWidget(m_pkgCreatorLabel, 0, 2);
      m_pkgFilterGrid->addWidget(m_creator, 0, 3);
      m_pkgFilterGrid->addWidget(m_packageSearch, 0, 4);
      m_pkgFilterGrid->setColumnStretch(1, 1);
      m_pkgFilterGrid->setColumnStretch(3, 1);
    }
    m_pkgFilterGrid->invalidate();
    m_pkgFilterGrid->activate();
  }
  if (m_pkgPagerGrid) {
    while (QLayoutItem *it = m_pkgPagerGrid->takeAt(0)) delete it;
    for (int c = 0; c < 8; ++c) m_pkgPagerGrid->setColumnStretch(c, 0);
    if (stacked) {
      m_pkgPagerGrid->addWidget(m_packageTotalLabel, 0, 0, 1, 2);
      m_pkgPagerGrid->addWidget(m_packagePrev, 0, 2);
      m_pkgPagerGrid->addWidget(m_packagePageLabel, 0, 3);
      m_pkgPagerGrid->addWidget(m_packageNext, 0, 4);
      m_pkgPagerGrid->addWidget(m_packageJump, 1, 2, 1, 2, Qt::AlignRight);
      m_pkgPagerGrid->addWidget(m_packageJumpBtn, 1, 4);
      m_pkgPagerGrid->setColumnStretch(0, 1);
    } else {
      m_pkgPagerGrid->addWidget(m_packageTotalLabel, 0, 0);
      m_pkgPagerGrid->setColumnStretch(1, 1);
      m_pkgPagerGrid->addWidget(m_packagePrev, 0, 2);
      m_pkgPagerGrid->addWidget(m_packagePageLabel, 0, 3);
      m_pkgPagerGrid->addWidget(m_packageNext, 0, 4);
      m_pkgPagerGrid->addWidget(m_packageJump, 0, 5);
      m_pkgPagerGrid->addWidget(m_packageJumpBtn, 0, 6);
    }
    m_pkgPagerGrid->invalidate();
    m_pkgPagerGrid->activate();
  }
}

void VdbDownloadPage::requestPackagePage(int page) {
  int target = qMax(1, page);
  if (m_packagePageCount > 0) target = qMin(target, m_packagePageCount);
  const QString software = m_source ? m_source->currentData().toString() : QString();
  const QString creator = m_creator ? m_creator->text().trimmed() : QString();
  emit packagesRequested(target, kVdbPageSize, software, creator);
}

void VdbDownloadPage::setPackages(const QVector<VdbPackage> &packages, qint64 total, int currentPage, int pageSize,
                                  bool emitSelected) {
  m_packages = packages;
  m_packageTotal = qMax<qint64>(total >= 0 ? total : packages.size(), packages.size());
  const int safeSize = qMax(1, pageSize);
  m_packagePageCount = qMax(1, int((m_packageTotal + safeSize - 1) / safeSize));
  m_packagePage = qBound(1, currentPage, m_packagePageCount);

  const QSignalBlocker blocker(m_packageTable);
  m_packageTable->setRowCount(packages.size());
  const int rowHeight = PaleoTheme::tableRowHeight(PaleoTheme::currentDensity());
  const int startNumber = (m_packagePage - 1) * safeSize + 1;
  int matchRow = -1;
  for (int row = 0; row < packages.size(); ++row) {
    const VdbPackage &pkg = packages.at(row);
    m_packageTable->setRowHeight(row, rowHeight);
    m_packageTable->setVerticalHeaderItem(row, new QTableWidgetItem(QString::number(startNumber + row)));
    auto *swItem = new QTableWidgetItem(pkg.software.isEmpty() ? pkg.packageName : pkg.software);
    swItem->setData(Qt::UserRole, pkg.id);
    if (!pkg.packageName.isEmpty()) swItem->setToolTip(pkg.packageName);
    m_packageTable->setItem(row, 0, swItem);
    m_packageTable->setItem(row, 1, new QTableWidgetItem(pkg.softwareVersion));
    m_packageTable->setItem(row, 2, new QTableWidgetItem(pkg.createDate));
    m_packageTable->setItem(row, 3, new QTableWidgetItem(pkg.creator));
    if (!m_selectedPackageId.isEmpty() && pkg.id == m_selectedPackageId) matchRow = row;
  }

  updatePackagePager();

  if (packages.isEmpty()) {
    const bool hadSelected = !m_selectedPackageId.isEmpty();
    m_selectedPackageId.clear();
    if (hadSelected && emitSelected) emit packageSelected(QString());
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

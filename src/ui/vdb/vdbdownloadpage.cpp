// 层：视图
#include "vdbdownloadpage.h"
#include "../paleotheme.h"
#include "vdbdatasettree.h"
#include "vdbwidgets.h"

#include <QAbstractItemView>
#include <QCheckBox>
#include <QComboBox>
#include <QEvent>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QIntValidator>
#include <QLabel>
#include <QLineEdit>
#include <QProgressBar>
#include <QPushButton>
#include <QResizeEvent>
#include <QScrollArea>
#include <QSet>
#include <QShowEvent>
#include <QSignalBlocker>
#include <QSplitter>
#include <QStackedWidget>
#include <QTableWidget>
#include <QTimer>
#include <QTreeWidget>
#include <QVBoxLayout>

namespace paleo::vdb {
namespace {

constexpr int kColCheck = 0;
constexpr int kColName = 1;
constexpr int kColDataset = 2;
constexpr int kColBot = 3;
constexpr int kColObject = 4;
constexpr int kColWorkArea = 5;
constexpr int kColSource = 6;
constexpr int kColStatus = 7;
constexpr int kColLocate = 8;
constexpr int kWideThreshold = 1100;

QString statusLabel(VdbTransferStage stage) {
  switch (stage) {
  case VdbTransferStage::Queued: return VdbDownloadPage::tr("排队中");
  case VdbTransferStage::Converting: return VdbDownloadPage::tr("转换中");
  case VdbTransferStage::Downloading: return VdbDownloadPage::tr("下载中");
  case VdbTransferStage::Importing: return VdbDownloadPage::tr("导入中");
  case VdbTransferStage::Imported: return VdbDownloadPage::tr("已导入");
  case VdbTransferStage::AlreadyInProject: return VdbDownloadPage::tr("工程中已存在");
  case VdbTransferStage::Failed: return VdbDownloadPage::tr("失败");
  case VdbTransferStage::Cancelled: return VdbDownloadPage::tr("已取消");
  default: return VdbDownloadPage::tr("未下载");
  }
}

void setItemStageColor(QTableWidgetItem *item, VdbTransferStage stage) {
  if (stage == VdbTransferStage::Imported || stage == VdbTransferStage::AlreadyInProject)
    PaleoTheme::setItemTextColor(item, PaleoTheme::ItemTextColor::Success);
  else if (stage == VdbTransferStage::Failed)
    PaleoTheme::setItemTextColor(item, PaleoTheme::ItemTextColor::Error);
  else if (stage == VdbTransferStage::Queued || stage == VdbTransferStage::Converting ||
           stage == VdbTransferStage::Downloading || stage == VdbTransferStage::Importing)
    PaleoTheme::setItemTextColor(item, PaleoTheme::ItemTextColor::Warning);
  else
    PaleoTheme::setItemTextColor(item, PaleoTheme::ItemTextColor::Muted);
}

QWidget *findScrollViewport(const QWidget *page) {
  for (QWidget *p = page->parentWidget(); p; p = p->parentWidget())
    if (auto *area = qobject_cast<QScrollArea *>(p)) return area->viewport();
  return nullptr;
}

} // namespace

VdbDownloadPage::VdbDownloadPage(QWidget *parent) : QWidget(parent) {
  setObjectName(QStringLiteral("vdbDownloadPage"));
  m_rootGrid = new QGridLayout(this);
  m_rootGrid->setContentsMargins(0, 0, 0, 0);
  m_rootGrid->setSpacing(PaleoTheme::tokens().spacingSm);

  m_packagesPane = buildPackagesPane();
  m_datasetsPane = buildDatasetsPane();
  m_rightPane = buildRightPane();

  m_mainSplitter = new QSplitter(Qt::Vertical, this);
  m_mainSplitter->setChildrenCollapsible(false);
  m_mainSplitter->setHandleWidth(PaleoTheme::tokens().spacingXs);
  m_mainSplitter->addWidget(m_packagesPane);
  m_mainSplitter->addWidget(m_datasetsPane);
  m_mainSplitter->addWidget(m_rightPane);
  m_mainSplitter->setStretchFactor(0, 3);
  m_mainSplitter->setStretchFactor(1, 2);
  m_mainSplitter->setStretchFactor(2, 6);
  m_mainSplitter->installEventFilter(this);
  m_rootGrid->addWidget(m_mainSplitter, 0, 0);

  m_progressDelay = new QTimer(this);
  m_progressDelay->setSingleShot(true);
  m_progressDelay->setInterval(1000);
  connect(m_progressDelay, &QTimer::timeout, this, [this] {
    if (m_busy && m_progressBarWrap) {
      m_progress->setRange(0, 0);
      m_progressBarWrap->setVisible(true);
    }
  });

  reflowActionGrid(true);
  updateBadge();
  updateEmptyState();
  updatePager();
  updatePackagePager();
}

QWidget *VdbDownloadPage::buildRightPane() {
  auto *pane = new QWidget(this);
  pane->setObjectName(QStringLiteral("vdbResultsArea"));
  auto *layout = new QVBoxLayout(pane);
  layout->setContentsMargins(0, 0, 0, 0);
  layout->setSpacing(PaleoTheme::tokens().spacingSm);

  m_warning = new QLabel(pane);
  m_warning->setObjectName(QStringLiteral("vdbSelectionWarning"));
  m_warning->setWordWrap(true);
  m_warning->setVisible(false);
  PaleoTheme::applyThemedStyleSheet(m_warning, [] {
    const auto &t = PaleoTheme::tokens();
    return QStringLiteral("QLabel { color: %1; }").arg(t.warning.name().toUpper());
  });
  layout->addWidget(m_warning);

  layout->addWidget(buildFiltersBar());
  layout->addWidget(buildResultsArea(), 1);
  return pane;
}

QWidget *VdbDownloadPage::buildResultsArea() {
  auto *box = new QWidget(this);
  auto *layout = new QVBoxLayout(box);
  layout->setContentsMargins(0, 0, 0, 0);
  layout->setSpacing(PaleoTheme::tokens().spacingSm);

  auto *header = new QHBoxLayout;
  header->setContentsMargins(0, 0, 0, 0);
  header->setSpacing(PaleoTheme::tokens().spacingSm);
  auto *title = new QLabel(tr("数据列表"), box);
  title->setFont(PaleoTheme::bodyFont(PaleoTheme::tokens().titlePt));
  m_badge = new QLabel(box);
  m_badge->setObjectName(QStringLiteral("vdbSelectionBadge"));
  header->addWidget(title);
  header->addStretch(1);
  header->addWidget(m_badge);
  layout->addLayout(header);

  m_resources = new QTableWidget(0, 9, box);
  m_resources->setObjectName(QStringLiteral("vdbResourceTable"));
  m_resources->setHorizontalHeaderLabels({QString(), tr("数据名称"), tr("数据集"), tr("对象类型"),
                                          tr("对象名称"), tr("工区"), tr("来源"), tr("状态"), tr("定位")});
  m_resources->setSelectionBehavior(QAbstractItemView::SelectRows);
  m_resources->setEditTriggers(QAbstractItemView::NoEditTriggers);
  m_resources->verticalHeader()->setVisible(true);
  auto *hdr = m_resources->horizontalHeader();
  hdr->setMinimumSectionSize(28);
  hdr->setSectionResizeMode(QHeaderView::ResizeToContents);
  hdr->setSectionResizeMode(kColCheck, QHeaderView::Fixed);
  hdr->setSectionResizeMode(kColName, QHeaderView::Stretch);
  hdr->setSectionResizeMode(kColDataset, QHeaderView::Interactive);
  hdr->setSectionResizeMode(kColObject, QHeaderView::Interactive);
  hdr->setSectionResizeMode(kColLocate, QHeaderView::Fixed);
  hdr->resizeSection(kColCheck, 32);
  hdr->resizeSection(kColDataset, 108);
  hdr->resizeSection(kColObject, 96);
  hdr->resizeSection(kColLocate, 68);
  hdr->setStretchLastSection(false);
  m_resources->setMinimumHeight(72);

  m_empty = new QLabel(box);
  m_empty->setObjectName(QStringLiteral("vdbEmptyState"));
  m_empty->setAlignment(Qt::AlignCenter);
  m_empty->setWordWrap(true);

  m_content = new QStackedWidget(box);
  m_content->addWidget(m_resources);
  m_content->addWidget(m_empty);
  layout->addWidget(m_content, 1);

  m_resPagerGrid = new QGridLayout;
  m_resPagerGrid->setContentsMargins(0, 0, 0, 0);
  m_resPagerGrid->setSpacing(PaleoTheme::tokens().spacingXs);
  m_resTotalLabel = new QLabel(tr("共 0 条"), box);
  m_resTotalLabel->setObjectName(QStringLiteral("vdbResourceTotalLabel"));
  m_previous = new QPushButton(tr("上一页"), box);
  m_previous->setObjectName(QStringLiteral("vdbPreviousPage"));
  m_previous->setAutoDefault(false);
  m_previous->setDefault(false);
  m_pageLabel = new QLabel(QStringLiteral("1/1"), box);
  m_pageLabel->setObjectName(QStringLiteral("vdbPageLabel"));
  m_pageLabel->setAlignment(Qt::AlignCenter);
  m_next = new QPushButton(tr("下一页"), box);
  m_next->setObjectName(QStringLiteral("vdbNextPage"));
  m_next->setAutoDefault(false);
  m_next->setDefault(false);
  m_pageJump = new QLineEdit(box);
  m_pageJump->setObjectName(QStringLiteral("vdbResourceJump"));
  m_pageJump->setValidator(new QIntValidator(1, 999999, m_pageJump));
  constexpr int kJumpInputWidth = 52;
  m_pageJump->setFixedWidth(kJumpInputWidth);
  m_pageJump->setAlignment(Qt::AlignCenter);
  m_pageJump->setPlaceholderText(tr("页码"));
  m_pageJumpBtn = new QPushButton(tr("跳转"), box);
  m_pageJumpBtn->setObjectName(QStringLiteral("vdbResourceJumpButton"));
  m_pageJumpBtn->setAutoDefault(false);
  m_pageJumpBtn->setDefault(false);
  layout->addLayout(m_resPagerGrid);
  reflowResourcePager(true);

  m_progressBarWrap = new QWidget(box);
  auto *progLayout = new QHBoxLayout(m_progressBarWrap);
  progLayout->setContentsMargins(0, 0, 0, 0);
  progLayout->setSpacing(PaleoTheme::tokens().spacingSm);
  m_progressText = new QLabel(m_progressBarWrap);
  m_progress = new QProgressBar(m_progressBarWrap);
  m_progress->setObjectName(QStringLiteral("vdbDownloadProgress"));
  m_cancelDownload = new QPushButton(tr("取消"), m_progressBarWrap);
  m_cancelDownload->setObjectName(QStringLiteral("vdbCancelDownloadButton"));
  m_cancelDownload->setAutoDefault(false);
  m_cancelDownload->setDefault(false);
  progLayout->addWidget(m_progressText);
  progLayout->addWidget(m_progress, 1);
  progLayout->addWidget(m_cancelDownload);
  m_progressBarWrap->setVisible(false);
  layout->addWidget(m_progressBarWrap);

  m_actionGrid = new QGridLayout;
  m_actionGrid->setContentsMargins(0, 0, 0, 0);
  m_actionGrid->setSpacing(PaleoTheme::tokens().spacingXs);
  m_selectAll = new QPushButton(tr("本页全选"), box);
  m_selectAll->setObjectName(QStringLiteral("vdbSelectAll"));
  m_selectAll->setAutoDefault(false);
  m_selectAll->setDefault(false);
  m_clearSelection = new QPushButton(tr("取消全选"), box);
  m_clearSelection->setObjectName(QStringLiteral("vdbClearSelectionButton"));
  m_clearSelection->setAutoDefault(false);
  m_clearSelection->setDefault(false);
  m_preview = new QPushButton(tr("预览"), box);
  m_preview->setObjectName(QStringLiteral("vdbPreviewDownloadButton"));
  m_preview->setAutoDefault(false);
  m_preview->setDefault(false);
  m_download = new QPushButton(tr("下载"), box);
  m_download->setObjectName(QStringLiteral("vdbDownloadButton"));
  vdbMarkPrimaryButton(m_download);
  layout->addLayout(m_actionGrid);

  connect(m_resources, &QTableWidget::itemChanged, this, [this](QTableWidgetItem *item) {
    if (item && item->column() == kColCheck) updateBadge();
  });
  connect(m_previous, &QPushButton::clicked, this, [this] { setPage(m_page - 1); });
  connect(m_next, &QPushButton::clicked, this, [this] { setPage(m_page + 1); });
  const auto jumpRes = [this] {
    bool ok = false;
    const int target = m_pageJump->text().trimmed().toInt(&ok);
    if (ok && target >= 1) setPage(target);
  };
  connect(m_pageJumpBtn, &QPushButton::clicked, this, jumpRes);
  connect(m_pageJump, &QLineEdit::returnPressed, this, jumpRes);
  connect(m_selectAll, &QPushButton::clicked, this, &VdbDownloadPage::selectAll);
  connect(m_clearSelection, &QPushButton::clicked, this, &VdbDownloadPage::clearSelection);
  connect(m_cancelDownload, &QPushButton::clicked, this, &VdbDownloadPage::cancelDownloadRequested);
  connect(m_preview, &QPushButton::clicked, this, [this] {
    emit previewRequested({m_selectedPackageId, targetCrs(), selectedResources()});
  });
  connect(m_download, &QPushButton::clicked, this, [this] {
    emit downloadRequested({m_selectedPackageId, targetCrs(), selectedResources()});
  });

  return box;
}

void VdbDownloadPage::setResources(const QVector<VdbResource> &resources, qint64 total) {
  Page pageData;
  pageData.rows = resources;
  pageData.total = total;
  if (total >= 0) pageData.pageCount = qMax(1, int((total + kVdbPageSize - 1) / kVdbPageSize));
  pageData.mayHaveMore = total < 0 && resources.size() >= kVdbPageSize;
  setResources(pageData);
}

void VdbDownloadPage::setResources(const Page &pageData) {
  m_errorText.clear();
  m_rows = pageData.rows;
  m_pageCount = pageData.pageCount;
  m_fullPage = pageData.mayHaveMore;
  m_resourceTotal = pageData.total >= 0 ? pageData.total : m_rows.size();
  if (m_resourceTotal < m_rows.size()) m_resourceTotal = m_rows.size();

  const QSignalBlocker blocker(m_resources);
  m_resources->setRowCount(m_rows.size());
  const int rowHeight = PaleoTheme::tableRowHeight(PaleoTheme::currentDensity());
  const int startNumber = (m_page - 1) * kVdbPageSize + 1;
  for (int row = 0; row < m_rows.size(); ++row) {
    m_resources->setRowHeight(row, rowHeight);
    m_resources->setVerticalHeaderItem(row, new QTableWidgetItem(QString::number(startNumber + row)));
    fillRow(row, m_rows.at(row), true);
    updateRowStatus(row);
  }
  updateBadge();
  updateEmptyState();
  updatePager();
}

void VdbDownloadPage::fillRow(int row, const VdbResource &resource, bool checked) {
  auto *check = new QTableWidgetItem;
  check->setFlags((check->flags() | Qt::ItemIsUserCheckable | Qt::ItemIsEnabled) & ~Qt::ItemIsEditable);
  check->setCheckState(checked ? Qt::Checked : Qt::Unchecked);
  check->setData(Qt::UserRole, resource.resourceId);

  VdbDataset ds;
  ds.typeId = resource.typeId;
  ds.typeCode = resource.typeCode;
  ds.typeName = resource.typeName;
  const QString datasetText = vdbDatasetDisplayName(ds);
  auto *datasetItem = new QTableWidgetItem(datasetText);
  datasetItem->setData(Qt::UserRole, resource.typeCode);
  m_resources->setItem(row, kColCheck, check);
  m_resources->setItem(row, kColName, new QTableWidgetItem(resource.resourceName));
  m_resources->setItem(row, kColDataset, datasetItem);
  m_resources->setItem(row, kColBot, new QTableWidgetItem(vdbBotDisplayName(resource.bot)));
  m_resources->setItem(row, kColObject, new QTableWidgetItem(resource.bo));
  m_resources->setItem(row, kColWorkArea, new QTableWidgetItem(resource.workArea));
  m_resources->setItem(row, kColSource, new QTableWidgetItem(resource.source));
  m_resources->setItem(row, kColStatus, new QTableWidgetItem);
}

void VdbDownloadPage::updateRowStatus(int row) {
  if (row < 0 || row >= m_rows.size()) return;
  const QString id = m_rows.at(row).resourceId;
  const VdbTransferStage stage = m_stages.value(id, VdbTransferStage::Queued);
  auto *statusItem = m_resources->item(row, kColStatus);
  if (!m_stages.contains(id)) {
    statusItem->setText(tr("未下载"));
    statusItem->setToolTip(QString()); // 清掉上一轮失败原因残留
    PaleoTheme::setItemTextColor(statusItem, PaleoTheme::ItemTextColor::Muted);
  } else {
    statusItem->setText(statusLabel(stage));
    statusItem->setToolTip(m_messages.value(id));
    setItemStageColor(statusItem, stage);
  }
  m_resources->removeCellWidget(row, kColLocate);
  const QString assetId = m_assetIds.value(id);
  const bool canLocate = !assetId.isEmpty() && (stage == VdbTransferStage::Imported || stage == VdbTransferStage::AlreadyInProject);
  auto *btn = new QPushButton(tr("定位"), m_resources);
  btn->setAutoDefault(false);
  btn->setDefault(false);
  btn->setEnabled(canLocate);
  const bool imported = stage == VdbTransferStage::Imported || stage == VdbTransferStage::AlreadyInProject;
  btn->setToolTip(canLocate ? tr("在工程中定位这条已导入的数据")
                            : (imported ? tr("没有可定位的工程资产") : tr("导入到工程后才能定位")));
  if (canLocate)
    connect(btn, &QPushButton::clicked, this, [this, assetId] { emit locateRequested(assetId); });
  m_resources->setCellWidget(row, kColLocate, btn);
}

void VdbDownloadPage::setResults(const QVector<VdbDownloadResult> &results) {
  for (const VdbDownloadResult &res : results) {
    if (res.resourceId.isEmpty()) continue;
    VdbTransferStage stage = VdbTransferStage::Failed;
    if (res.outcome == VdbDownloadOutcome::Imported) stage = VdbTransferStage::Imported;
    else if (res.outcome == VdbDownloadOutcome::AlreadyInProject) stage = VdbTransferStage::AlreadyInProject;
    else if (res.outcome == VdbDownloadOutcome::Cancelled) stage = VdbTransferStage::Cancelled;
    m_stages.insert(res.resourceId, stage);
    if (!res.message.isEmpty()) m_messages.insert(res.resourceId, res.message);
    if (!res.assetId.isEmpty()) m_assetIds.insert(res.resourceId, res.assetId);
  }
  for (int row = 0; row < m_rows.size(); ++row) updateRowStatus(row);
  if (!m_downloading && m_progressBarWrap) m_progressBarWrap->setVisible(false);
}

void VdbDownloadPage::setTransfers(const QVector<VdbTransferRecord> &records) {
  m_stages.clear();
  m_messages.clear();
  m_assetIds.clear();
  for (const VdbTransferRecord &rec : records) {
    if (rec.direction != VdbDirection::Download || rec.resourceId.isEmpty()) continue;
    m_stages.insert(rec.resourceId, rec.stage);
    if (!rec.errorText.isEmpty()) m_messages.insert(rec.resourceId, rec.errorText);
    if (!rec.assetId.isEmpty()) m_assetIds.insert(rec.resourceId, rec.assetId);
  }
  for (int row = 0; row < m_rows.size(); ++row) updateRowStatus(row);
}

void VdbDownloadPage::setDownloadProgress(int completed, int total, int succeeded, int failed, const QString &detail) {
  if (!m_progressBarWrap) return;
  if (m_progressDelay) m_progressDelay->stop();
  if (total <= 0) {
    m_progressBarWrap->setVisible(false);
    return;
  }
  m_downloading = true;
  m_progressBarWrap->setVisible(true);
  m_progress->setRange(0, total);
  m_progress->setValue(qBound(0, completed, total));
  QString msg = tr("已完成 %1/%2  成功: %3  失败: %4").arg(completed).arg(total).arg(succeeded).arg(failed);
  if (!detail.isEmpty()) msg += QStringLiteral("  ") + detail;
  m_progressText->setText(msg);
  m_cancelDownload->setEnabled(completed < total);
}

void VdbDownloadPage::resetDownloadProgress() {
  m_downloading = false;
  if (m_progressDelay) m_progressDelay->stop();
  if (m_progressBarWrap) m_progressBarWrap->setVisible(false);
}

void VdbDownloadPage::resetResults() {
  m_stages.clear();
  m_messages.clear();
  m_assetIds.clear();
  resetDownloadProgress();
  for (int row = 0; row < m_rows.size(); ++row) updateRowStatus(row);
}

void VdbDownloadPage::setConnected(bool connected) {
  m_connected = connected;
  setProperty("vdbConnected", connected);
  if (!connected) m_permissionDenied = false;
  updateEmptyState();
  updateBadge();
  updatePager();
  updatePackagePager();
}

void VdbDownloadPage::setProjectOpen(bool open, bool hasGeoreference, const QString &projectCrs) {
  m_projectOpen = open;
  m_hasGeoreference = hasGeoreference;
  m_projectCrs = projectCrs;
  updateBadge();
}

void VdbDownloadPage::setBusy(bool busy) {
  m_busy = busy;
  setProperty("vdbBusy", busy);
  if (busy) {
    if (m_progressDelay && !m_progressBarWrap->isVisible()) m_progressDelay->start();
  } else {
    m_downloading = false;
    if (m_progressDelay) m_progressDelay->stop();
    if (m_progressBarWrap) m_progressBarWrap->setVisible(false);
  }
  updateBadge();
  updatePager();
  updatePackagePager();
}

void VdbDownloadPage::showError(const QString &text) {
  m_errorText = text;
  // 失败提示不能被已经排上的筛选刷新盖成「请在左侧选择数据集」。
  if (m_requeryTimer) m_requeryTimer->stop();
  clearResults();
}

void VdbDownloadPage::clearResults() {
  m_rows.clear();
  m_page = 1;
  m_pageCount = 0;
  m_fullPage = false;
  m_resourceTotal = 0;
  m_resources->setRowCount(0);
  updateBadge();
  updateEmptyState();
  updatePager();
}

void VdbDownloadPage::updateBadge() {
  const int count = selectedResources().size();
  m_badge->setText(tr("已选 %1 条").arg(count));
  const bool canAct = count > 0 && m_connected && !m_busy;
  if (m_preview) m_preview->setEnabled(canAct);
  if (m_download) {
    m_download->setEnabled(canAct && m_projectOpen);
    m_download->setToolTip(m_projectOpen ? QString() : tr("没有打开的工程，请先打开工程"));
  }
  if (m_selectAll) m_selectAll->setEnabled(!m_rows.isEmpty() && !m_busy);
  if (m_clearSelection) m_clearSelection->setEnabled(count > 0 && !m_busy);
}

void VdbDownloadPage::updateEmptyState() {
  if (!m_connected) {
    m_empty->setText(tr("尚未连接 VDB 平台，请先配置并验证连接"));
    m_content->setCurrentWidget(m_empty);
    return;
  }
  if (!m_errorText.isEmpty()) {
    m_empty->setText(m_errorText);
    m_content->setCurrentWidget(m_empty);
    return;
  }
  if (m_permissionDenied) {
    m_empty->setText(tr("平台未授权任何数据集"));
    m_content->setCurrentWidget(m_empty);
    return;
  }
  if (m_rows.isEmpty()) {
    m_empty->setText(checkedVdbDatasetIds(m_datasets).isEmpty() ? tr("没有符合筛选条件的资源，请在左侧选择数据集")
                                                                 : tr("没有符合筛选条件的资源"));
    m_content->setCurrentWidget(m_empty);
    return;
  }
  m_content->setCurrentWidget(m_resources);
}

void VdbDownloadPage::updatePager() {
  if (m_resTotalLabel)
    m_resTotalLabel->setText(tr("共 %1 条").arg(qMax<qint64>(0, m_resourceTotal)));
  if (m_pageCount > 0)
    m_pageLabel->setText(QStringLiteral("%1/%2").arg(m_page).arg(m_pageCount));
  else
    m_pageLabel->setText(tr("第 %1 页").arg(m_page));
  m_previous->setEnabled(!m_busy && m_connected && m_page > 1);
  const bool hasNext = m_pageCount > 0 ? m_page < m_pageCount : m_fullPage;
  m_next->setEnabled(!m_busy && m_connected && hasNext);
}

void VdbDownloadPage::setPage(int page) {
  if (page < 1) return;
  if (m_pageCount > 0 && page > m_pageCount) return;
  // 平台未给总数时只允许第 1 页或已知满页的下一页，避免跳到无界页号。
  if (m_pageCount == 0 && page > 1 && !(m_fullPage && page == m_page + 1)) return;
  m_page = page;
  updatePager();
  emitResourceQueries();
}

void VdbDownloadPage::selectAll() {
  const QSignalBlocker blocker(m_resources);
  for (int row = 0; row < m_resources->rowCount(); ++row)
    if (auto *item = m_resources->item(row, kColCheck)) item->setCheckState(Qt::Checked);
  updateBadge();
}

void VdbDownloadPage::clearSelection() {
  const QSignalBlocker blocker(m_resources);
  for (int row = 0; row < m_resources->rowCount(); ++row)
    if (auto *item = m_resources->item(row, kColCheck)) item->setCheckState(Qt::Unchecked);
  updateBadge();
}

QVector<VdbResource> VdbDownloadPage::selectedResources() const {
  QVector<VdbResource> out;
  for (int row = 0; row < m_resources->rowCount() && row < m_rows.size(); ++row) {
    const auto *item = m_resources->item(row, kColCheck);
    if (item && item->checkState() == Qt::Checked) out.append(m_rows.at(row));
  }
  return out;
}

QString VdbDownloadPage::targetCrs() const {
  return m_projectOpen && m_hasGeoreference && !m_projectCrs.trimmed().isEmpty()
             ? vdbNormalizeCrsCode(m_projectCrs)
             : QString();
}

int VdbDownloadPage::page() const { return m_page; }
int VdbDownloadPage::pageCount() const { return m_pageCount; }

QString VdbDownloadPage::resourceName(const QString &resourceId) const {
  for (const VdbResource &r : m_rows)
    if (r.resourceId == resourceId) return r.resourceName;
  return {};
}

void VdbDownloadPage::showEvent(QShowEvent *event) {
  QWidget::showEvent(event);
  QWidget *host = findScrollViewport(this);
  if (host && host != m_scrollHost) {
    if (m_scrollHost) m_scrollHost->removeEventFilter(this);
    m_scrollHost = host;
    m_scrollHost->installEventFilter(this);
  }
  reflow();
}

void VdbDownloadPage::hideEvent(QHideEvent *event) {
  QWidget::hideEvent(event);
  relayout(true);
}

void VdbDownloadPage::resizeEvent(QResizeEvent *event) {
  QWidget::resizeEvent(event);
  reflow();
}

bool VdbDownloadPage::eventFilter(QObject *watched, QEvent *event) {
  if ((watched == m_scrollHost || watched == m_mainSplitter) && event->type() == QEvent::Resize) reflow();
  return QWidget::eventFilter(watched, event);
}

void VdbDownloadPage::reflow() {
  const int w = vdbAvailableWidth(this, m_scrollHost);
  if (w <= 0) return;
  const bool stacked = w < kWideThreshold;
  relayout(stacked);
  if (!stacked && m_mainSplitter && m_mainSplitter->width() >= kWideThreshold) {
    const QList<int> cur = m_mainSplitter->sizes();
    const int sw = m_mainSplitter->width();
    if (cur.size() == 3 && cur.at(2) < sw * 46 / 100) {
      const int left = sw * 34 / 100;
      const int mid = sw * 15 / 100;
      m_mainSplitter->setSizes({left, mid, sw - left - mid});
    }
  }
}

void VdbDownloadPage::relayout(bool stacked) {
  if (m_stacked == stacked || !m_mainSplitter) return;
  m_stacked = stacked;
  m_mainSplitter->setOrientation(stacked ? Qt::Vertical : Qt::Horizontal);
  if (m_resources) m_resources->setMinimumHeight(stacked ? 72 : 220);
  reflowPackagePane(stacked);
  reflowFilters(stacked);
  reflowResourcePager(stacked);
  reflowActionGrid(stacked);
  if (m_actionGrid) { m_actionGrid->invalidate(); m_actionGrid->activate(); }
  for (QWidget *w : {m_packagesPane, m_datasetsPane, m_rightPane,
                      m_filtersTitle ? m_filtersTitle->parentWidget() : static_cast<QWidget *>(nullptr),
                      m_resTotalLabel ? m_resTotalLabel->parentWidget() : static_cast<QWidget *>(nullptr)}) {
    if (w && w->layout()) { w->layout()->invalidate(); w->layout()->activate(); }
    if (w) w->updateGeometry();
  }
  m_mainSplitter->updateGeometry();
  if (m_rootGrid) { m_rootGrid->invalidate(); m_rootGrid->activate(); }
  updateGeometry();
}

void VdbDownloadPage::reflowResourcePager(bool stacked) {
  if (!m_resPagerGrid) return;
  while (QLayoutItem *it = m_resPagerGrid->takeAt(0)) delete it;
  for (int c = 0; c < 8; ++c) m_resPagerGrid->setColumnStretch(c, 0);
  if (stacked) {
    m_resPagerGrid->addWidget(m_resTotalLabel, 0, 0);
    m_resPagerGrid->addWidget(m_previous, 0, 1);
    m_resPagerGrid->addWidget(m_pageLabel, 0, 2);
    m_resPagerGrid->addWidget(m_next, 0, 3);
    m_resPagerGrid->addWidget(m_pageJump, 1, 1, 1, 2, Qt::AlignRight);
    m_resPagerGrid->addWidget(m_pageJumpBtn, 1, 3);
    m_resPagerGrid->setColumnStretch(0, 1);
  } else {
    m_resPagerGrid->addWidget(m_resTotalLabel, 0, 0);
    m_resPagerGrid->setColumnStretch(1, 1);
    m_resPagerGrid->addWidget(m_previous, 0, 2);
    m_resPagerGrid->addWidget(m_pageLabel, 0, 3);
    m_resPagerGrid->addWidget(m_next, 0, 4);
    m_resPagerGrid->addWidget(m_pageJump, 0, 5);
    m_resPagerGrid->addWidget(m_pageJumpBtn, 0, 6);
  }
  m_resPagerGrid->invalidate();
  m_resPagerGrid->activate();
}

void VdbDownloadPage::reflowActionGrid(bool stacked) {
  if (!m_actionGrid) return;
  while (QLayoutItem *it = m_actionGrid->takeAt(0)) delete it;
  if (stacked) {
    m_actionGrid->addWidget(m_selectAll, 0, 0);
    m_actionGrid->addWidget(m_clearSelection, 0, 1);
    m_actionGrid->addWidget(m_preview, 1, 0);
    m_actionGrid->addWidget(m_download, 1, 1);
    m_actionGrid->setColumnStretch(0, 1);
    m_actionGrid->setColumnStretch(1, 1);
    m_actionGrid->setColumnStretch(2, 0);
  } else {
    m_actionGrid->addWidget(m_selectAll, 0, 0);
    m_actionGrid->addWidget(m_clearSelection, 0, 1);
    m_actionGrid->addWidget(m_preview, 0, 3);
    m_actionGrid->addWidget(m_download, 0, 4);
    m_actionGrid->setColumnStretch(0, 0);
    m_actionGrid->setColumnStretch(1, 0);
    m_actionGrid->setColumnStretch(2, 1);
  }
}

} // namespace paleo::vdb

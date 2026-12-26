// 层：视图
#include "vdbuploadpage.h"
#include "../paleotheme.h"
#include "vdbdatasettree.h"
#include "vdbwidgets.h"

#include <QAbstractItemView>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QProgressBar>
#include <QPushButton>
#include <QSet>
#include <QSignalBlocker>
#include <QStackedWidget>
#include <QTableWidget>
#include <QVBoxLayout>

namespace paleo::vdb {
namespace {

constexpr int kColCheck = 0;
constexpr int kColName = 1;
constexpr int kColDataset = 2;
constexpr int kColBot = 3;
constexpr int kColObject = 4;
constexpr int kColWorkArea = 5;
constexpr int kColFilePath = 6;
constexpr int kColSize = 7;
constexpr int kColProject = 8;
constexpr int kColStatus = 9;
constexpr int kColEdit = 10;
constexpr int kColDelete = 11;

QString stageLabel(VdbTransferStage stage) {
  switch (stage) {
  case VdbTransferStage::PendingUpload: return VdbUploadPage::tr("待上传");
  case VdbTransferStage::Uploading: return VdbUploadPage::tr("上传中");
  case VdbTransferStage::UploadedAwaitingSubmit: return VdbUploadPage::tr("待提交");
  case VdbTransferStage::Submitting: return VdbUploadPage::tr("提交中");
  case VdbTransferStage::ConvertingUpload: return VdbUploadPage::tr("平台入库中");
  case VdbTransferStage::UploadSucceeded: return VdbUploadPage::tr("上传成功");
  case VdbTransferStage::Failed: return VdbUploadPage::tr("失败");
  case VdbTransferStage::NeedsReview: return VdbUploadPage::tr("结果待核对");
  case VdbTransferStage::Cancelled: return VdbUploadPage::tr("已取消");
  default: return VdbUploadPage::tr("待提交");
  }
}

QString formatBytes(qint64 bytes) {
  if (bytes <= 0) return VdbUploadPage::tr("待生成");
  if (bytes < 1024) return QStringLiteral("%1 B").arg(bytes);
  if (bytes < 1024 * 1024) return QStringLiteral("%1 KB").arg(double(bytes) / 1024.0, 0, 'f', 1);
  return QStringLiteral("%1 MB").arg(double(bytes) / (1024.0 * 1024.0), 0, 'f', 2);
}

} // namespace

QWidget *VdbUploadPage::buildList() {
  auto *box = new QWidget(this);
  box->setObjectName(QStringLiteral("vdbUploadList"));
  auto *layout = new QVBoxLayout(box);
  const auto &tokens = PaleoTheme::tokens();
  layout->setContentsMargins(tokens.spacingXs, 0, 0, 0);
  layout->setSpacing(tokens.spacingSm);

  auto *title = new QLabel(tr("数据列表"), box);
  title->setFont(PaleoTheme::bodyFont(PaleoTheme::tokens().titlePt));
  layout->addWidget(title);

  m_table = new QTableWidget(0, 12, box);
  m_table->setObjectName(QStringLiteral("vdbUploadTable"));
  m_table->setMinimumHeight(120);
  m_table->setHorizontalHeaderLabels({QString(), tr("数据名称（必填）"), tr("数据集（必填）"),
                                      tr("对象类型"), tr("对象名称"), tr("工区"), tr("文件路径"),
                                      tr("大小"), tr("项目"), tr("状态"), tr("编辑"), tr("删除")});
  if (auto *hName = m_table->horizontalHeaderItem(kColName))
    hName->setToolTip(tr("必填。红色表示数据名称必须填写，缺少时不能提交"));
  if (auto *hDataset = m_table->horizontalHeaderItem(kColDataset))
    hDataset->setToolTip(tr("必填。红色表示数据集必须填写，缺少时不能提交"));
  recolorRequiredHeaders();
  m_table->setSelectionBehavior(QAbstractItemView::SelectRows);
  m_table->setEditTriggers(QAbstractItemView::NoEditTriggers);
  auto *hdr = m_table->horizontalHeader();
  hdr->setMinimumSectionSize(28);
  hdr->setStretchLastSection(false);
  hdr->setSectionResizeMode(QHeaderView::Interactive);
  hdr->setSectionResizeMode(kColCheck, QHeaderView::Fixed);
  hdr->setSectionResizeMode(kColName, QHeaderView::Stretch);
  hdr->setSectionResizeMode(kColBot, QHeaderView::ResizeToContents);
  hdr->setSectionResizeMode(kColFilePath, QHeaderView::Stretch);
  hdr->setSectionResizeMode(kColSize, QHeaderView::ResizeToContents);
  hdr->setSectionResizeMode(kColStatus, QHeaderView::ResizeToContents);
  hdr->setSectionResizeMode(kColEdit, QHeaderView::Fixed);
  hdr->setSectionResizeMode(kColDelete, QHeaderView::Fixed);
  hdr->resizeSection(kColCheck, 32);
  hdr->resizeSection(kColDataset, 100);
  hdr->resizeSection(kColObject, 84);
  hdr->resizeSection(kColWorkArea, 76);
  hdr->resizeSection(kColProject, 76);
  hdr->resizeSection(kColEdit, 60);
  hdr->resizeSection(kColDelete, 60);

  m_empty = new QLabel(tr("在左侧勾选数据集或从项目添加要上传的数据"), box);
  m_empty->setObjectName(QStringLiteral("vdbUploadEmptyState"));
  m_empty->setAlignment(Qt::AlignCenter);
  m_empty->setWordWrap(true);

  m_content = new QStackedWidget(box);
  m_content->setObjectName(QStringLiteral("vdbUploadContent"));
  m_content->addWidget(m_table);
  m_content->addWidget(m_empty);
  layout->addWidget(m_content, 1);

  m_summary = new QLabel(tr("共: 0 条，已勾选: 0 条"), box);
  m_summary->setObjectName(QStringLiteral("vdbUploadSummary"));
  m_summary->setWordWrap(true);
  m_summary->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
  layout->addWidget(m_summary);

  m_blocker = new QLabel(box);
  m_blocker->setObjectName(QStringLiteral("vdbUploadBlocker"));
  m_blocker->setWordWrap(true);
  m_blocker->setVisible(false);
  PaleoTheme::applyThemedStyleSheet(m_blocker, [] {
    const auto &t = PaleoTheme::tokens();
    return QStringLiteral("QLabel { color: %1; }").arg(t.error.name().toUpper());
  });
  layout->addWidget(m_blocker);

  m_progress = new QProgressBar(box);
  m_progress->setObjectName(QStringLiteral("vdbUploadProgress"));
  m_progress->setRange(0, 0);
  m_progress->setVisible(false);
  layout->addWidget(m_progress);

  m_actionGrid = new QGridLayout;
  m_actionGrid->setContentsMargins(0, 0, 0, 0);
  m_actionGrid->setSpacing(PaleoTheme::tokens().spacingXs);
  m_selectAll = new QPushButton(tr("全选"), box);
  m_selectAll->setObjectName(QStringLiteral("vdbUploadSelectAll"));
  m_selectAll->setAutoDefault(false);
  m_selectAll->setDefault(false);
  m_clearAll = new QPushButton(tr("取消全选"), box);
  m_clearAll->setObjectName(QStringLiteral("vdbUploadClearAll"));
  m_clearAll->setAutoDefault(false);
  m_clearAll->setDefault(false);
  m_removeSucceeded = new QPushButton(tr("移除上传成功数据"), box);
  m_removeSucceeded->setObjectName(QStringLiteral("vdbUploadRemoveSucceeded"));
  m_removeSucceeded->setAutoDefault(false);
  m_removeSucceeded->setDefault(false);
  m_cancel = new QPushButton(tr("取消"), box);
  m_cancel->setObjectName(QStringLiteral("vdbUploadCancel"));
  m_cancel->setAutoDefault(false);
  m_cancel->setDefault(false);
  m_cancel->setEnabled(false);
  m_cancel->setToolTip(tr("当前没有进行中的上传"));
  m_preview = new QPushButton(tr("预览"), box);
  m_preview->setObjectName(QStringLiteral("vdbUploadPreview"));
  m_preview->setAutoDefault(false);
  m_preview->setDefault(false);
  m_submit = new QPushButton(tr("提交"), box);
  m_submit->setObjectName(QStringLiteral("vdbSubmitButton"));
  vdbMarkPrimaryButton(m_submit);
  layout->addLayout(m_actionGrid);

  connect(m_table, &QTableWidget::itemChanged, this, [this](QTableWidgetItem *item) {
    if (!item || item->column() != kColCheck) return;
    const int row = item->row();
    if (row >= 0 && row < m_checked.size()) m_checked[row] = item->checkState() == Qt::Checked;
    updateActions();
  });
  connect(m_selectAll, &QPushButton::clicked, this, [this] { selectAllRows(true); });
  connect(m_clearAll, &QPushButton::clicked, this, [this] { selectAllRows(false); });
  connect(m_removeSucceeded, &QPushButton::clicked, this, &VdbUploadPage::removeSucceededRows);
  connect(m_cancel, &QPushButton::clicked, this, &VdbUploadPage::cancelUploadRequested);
  connect(m_preview, &QPushButton::clicked, this, [this] {
    const auto selected = checkedItems();
    if (!selected.isEmpty()) {
      emit previewBatchRequested(selected);
      if (selected.size() == 1) emit previewRequested(selected.first());
    }
  });
  connect(m_submit, &QPushButton::clicked, this, &VdbUploadPage::confirmAndSubmit);

  return box;
}

void VdbUploadPage::recolorRequiredHeaders() {
  // 表头项不进 refreshItemTextColors，换主题时由 changeEvent 再刷一次。
  if (!m_table) return;
  for (const int column : {kColName, kColDataset}) {
    if (auto *header = m_table->horizontalHeaderItem(column))
      PaleoTheme::setItemTextColor(header, PaleoTheme::ItemTextColor::Error);
  }
}

void VdbUploadPage::addItems(const QVector<VdbUploadEntry> &items, const QStringList &notes) {
  m_notes = notes;
  m_runStatusText.clear();
  QSet<QString> existing;
  for (const VdbUploadEntry &entry : m_items)
    existing.insert(recordKey(entry.wellId, entry.dataset, entry.versionId));
  const QString crs = selectedCrs();
  for (VdbUploadEntry entry : items) {
    const QString key = recordKey(entry.wellId, entry.dataset, entry.versionId);
    if (existing.contains(key)) continue;
    existing.insert(key);
    if (entry.dataset == QLatin1String("VDB_1") && entry.crs.isEmpty() && !crs.isEmpty())
      entry.crs = crs;
    m_items.append(entry);
    m_checked.append(true);
    m_runStatuses.append(QString());
    m_runOutcomes.append(-1);
  }
  rebuildRows();
  emit itemsChanged(m_items);
}

void VdbUploadPage::setItems(const QVector<VdbUploadEntry> &items) {
  m_notes.clear();
  m_runStatusText.clear();
  m_items = items;
  m_checked = QVector<bool>(items.size(), true);
  m_runStatuses = QStringList(items.size(), QString());
  m_runOutcomes = QVector<int>(items.size(), -1);
  rebuildRows();
  emit itemsChanged(m_items);
}

void VdbUploadPage::replaceItemsAt(const QVector<int> &rows, const QVector<VdbUploadEntry> &updated) {
  if (updated.size() == m_items.size()) {
    m_items = updated;
  } else {
    for (int i = 0; i < rows.size() && i < updated.size(); ++i) {
      const int row = rows.at(i);
      if (row >= 0 && row < m_items.size()) m_items[row] = updated.at(i);
    }
  }
  for (int row : rows) updateRow(row);
  updateActions();
  emit itemsChanged(m_items);
}

void VdbUploadPage::clearItems() {
  m_notes.clear();
  m_runStatusText.clear();
  m_items.clear();
  m_checked.clear();
  m_runStatuses.clear();
  m_runOutcomes.clear();
  rebuildRows();
}

void VdbUploadPage::setTransfers(const QVector<VdbTransferRecord> &records) {
  m_records.clear();
  for (const VdbTransferRecord &rec : records) {
    if (rec.direction != VdbDirection::Upload) continue;
    m_records.insert(recordKey(rec.wellId, rec.typeCode, rec.versionId), rec);
  }
  for (int row = 0; row < m_items.size(); ++row) updateRow(row);
  updateActions();
}

void VdbUploadPage::finishRun(const QVector<VdbUploadResult> &results) {
  if (results.isEmpty()) return;
  QHash<QString, VdbUploadResult> byTransferId;
  QHash<QString, VdbUploadResult> byResId;
  QHash<QString, VdbUploadResult> byResName;
  QHash<QString, VdbUploadResult> byWell;
  for (const VdbUploadResult &r : results) {
    if (!r.transferId.isEmpty()) byTransferId.insert(r.transferId, r);
    if (!r.resourceId.isEmpty()) byResId.insert(r.resourceId, r);
    if (!r.resourceName.isEmpty()) byResName.insert(r.resourceName, r);
    else if (!r.wellName.isEmpty()) byWell.insert(r.wellName, r);
  }
  int succeeded = 0;
  int failed = 0;
  int waiting = 0;
  int cancelled = 0;
  for (int row = 0; row < m_items.size(); ++row) {
    if (row < m_checked.size() && !m_checked.at(row)) continue;
    const auto &entry = m_items.at(row);
    const auto rec = m_records.value(recordKey(entry.wellId, entry.dataset, entry.versionId));
    const VdbUploadResult *match = nullptr;
    if (!rec.id.isEmpty() && byTransferId.contains(rec.id)) match = &byTransferId[rec.id];
    else if (!rec.resourceId.isEmpty() && byResId.contains(rec.resourceId)) match = &byResId[rec.resourceId];
    else if (!entry.displayName.isEmpty() && byResName.contains(entry.displayName)) match = &byResName[entry.displayName];
    else if (entry.displayName.isEmpty() && byWell.contains(entry.wellName)) match = &byWell[entry.wellName];
    if (!match) continue;
    if (match->outcome == VdbUploadOutcome::Succeeded) {
      ++succeeded;
      m_runOutcomes[row] = 0;
      m_runStatuses[row] = tr("上传成功");
      m_checked[row] = false;
    } else if (match->outcome == VdbUploadOutcome::Failed) {
      ++failed;
      m_runOutcomes[row] = 1;
      m_runStatuses[row] = match->message.isEmpty() ? tr("失败") : tr("失败：%1").arg(match->message);
    } else if (match->outcome == VdbUploadOutcome::NeedsReview ||
               match->outcome == VdbUploadOutcome::AwaitingResult) {
      ++waiting;
      m_runOutcomes[row] = 2;
      m_runStatuses[row] = match->outcome == VdbUploadOutcome::NeedsReview ? tr("结果待核对") : tr("处理中");
    } else {
      ++cancelled;
      m_runOutcomes[row] = 3;
      m_runStatuses[row] = tr("已取消");
    }
  }
  m_runStatusText = tr("成功 %1 · 失败 %2 · 待核对/处理中 %3 · 取消 %4")
                        .arg(succeeded).arg(failed).arg(waiting).arg(cancelled);
  rebuildRows();
}

void VdbUploadPage::rebuildRows() {
  const QSignalBlocker blocker(m_table);
  m_table->setRowCount(m_items.size());
  const int rowHeight = PaleoTheme::tableRowHeight(PaleoTheme::currentDensity());
  for (int row = 0; row < m_items.size(); ++row) {
    m_table->setRowHeight(row, rowHeight);
    m_table->setVerticalHeaderItem(row, new QTableWidgetItem(QString::number(row + 1)));
    auto *chk = new QTableWidgetItem;
    chk->setFlags((chk->flags() | Qt::ItemIsUserCheckable | Qt::ItemIsEnabled) & ~Qt::ItemIsEditable);
    const bool isChecked = row < m_checked.size() ? m_checked.at(row) : true;
    chk->setCheckState(isChecked ? Qt::Checked : Qt::Unchecked);
    m_table->setItem(row, kColCheck, chk);

    for (int c = kColName; c <= kColStatus; ++c) m_table->setItem(row, c, new QTableWidgetItem);

    auto *editBtn = new QPushButton(tr("编辑"), m_table);
    editBtn->setAutoDefault(false);
    editBtn->setDefault(false);
    connect(editBtn, &QPushButton::clicked, this, [this, row] { emit editItemRequested(row); });
    m_table->setCellWidget(row, kColEdit, editBtn);

    auto *delBtn = new QPushButton(tr("删除"), m_table);
    delBtn->setAutoDefault(false);
    delBtn->setDefault(false);
    connect(delBtn, &QPushButton::clicked, this, [this, row] { removeRowAt(row); });
    m_table->setCellWidget(row, kColDelete, delBtn);

    updateRow(row);
  }
  updateActions();
}

void VdbUploadPage::updateRow(int row) {
  if (row < 0 || row >= m_items.size()) return;
  const QSignalBlocker blocker(m_table);
  const VdbUploadEntry &entry = m_items.at(row);
  if (auto *chk = m_table->item(row, kColCheck)) {
    const bool checked = row < m_checked.size() ? m_checked.at(row) : true;
    chk->setCheckState(checked ? Qt::Checked : Qt::Unchecked);
  }
  m_table->item(row, kColName)->setText(entry.displayName.isEmpty() ? entry.wellName : entry.displayName);
  m_table->item(row, kColDataset)->setText(m_datasetNames.value(entry.dataset, entry.dataset));
  m_table->item(row, kColBot)->setText(entry.objectType.isEmpty() ? tr("自动") : vdbBotDisplayName(entry.objectType));
  m_table->item(row, kColObject)->setText(entry.objectName.isEmpty() ? entry.wellName : entry.objectName);
  m_table->item(row, kColWorkArea)->setText(entry.workArea);
  m_table->item(row, kColFilePath)->setText(entry.filePath);
  m_table->item(row, kColFilePath)->setToolTip(entry.filePath);
  m_table->item(row, kColSize)->setText(formatBytes(entry.bytes));
  m_table->item(row, kColProject)->setText(entry.projectName);

  auto *statusItem = m_table->item(row, kColStatus);
  const QString blockerText = blockerOf(entry);
  const int runOut = row < m_runOutcomes.size() ? m_runOutcomes.at(row) : -1;
  const QString key = recordKey(entry.wellId, entry.dataset, entry.versionId);

  if (runOut >= 0) {
    statusItem->setText(m_runStatuses.at(row));
    statusItem->setToolTip(QString());
    PaleoTheme::setItemTextColor(statusItem, runOut == 0 ? PaleoTheme::ItemTextColor::Success
                                                         : (runOut == 1 ? PaleoTheme::ItemTextColor::Error
                                                                        : PaleoTheme::ItemTextColor::Warning));
  } else if (!blockerText.isEmpty()) {
    statusItem->setText(tr("缺层底 MD"));
    statusItem->setToolTip(blockerText);
    PaleoTheme::setItemTextColor(statusItem, PaleoTheme::ItemTextColor::Error);
  } else if (m_records.contains(key)) {
    const auto &rec = m_records.value(key);
    statusItem->setText(stageLabel(rec.stage));
    statusItem->setToolTip(rec.errorText);
    PaleoTheme::setItemTextColor(statusItem, rec.stage == VdbTransferStage::UploadSucceeded
                                                 ? PaleoTheme::ItemTextColor::Success
                                                 : (rec.stage == VdbTransferStage::Failed
                                                        ? PaleoTheme::ItemTextColor::Error
                                                        : PaleoTheme::ItemTextColor::Warning));
  } else {
    statusItem->setText(tr("待上传"));
    statusItem->setToolTip(QString());
    PaleoTheme::setItemTextColor(statusItem, PaleoTheme::ItemTextColor::Muted);
  }
}

void VdbUploadPage::selectAllRows(bool checked) {
  const QSignalBlocker blocker(m_table);
  for (int row = 0; row < m_table->rowCount() && row < m_checked.size(); ++row) {
    m_checked[row] = checked;
    if (auto *item = m_table->item(row, kColCheck))
      item->setCheckState(checked ? Qt::Checked : Qt::Unchecked);
  }
  updateActions();
}

void VdbUploadPage::removeRowAt(int row) {
  if (row < 0 || row >= m_items.size()) return;
  m_items.removeAt(row);
  if (row < m_checked.size()) m_checked.removeAt(row);
  if (row < m_runStatuses.size()) m_runStatuses.removeAt(row);
  if (row < m_runOutcomes.size()) m_runOutcomes.removeAt(row);
  rebuildRows();
  emit itemsChanged(m_items);
}

void VdbUploadPage::removeSucceededRows() {
  for (int i = m_items.size() - 1; i >= 0; --i) {
    if (i < m_runOutcomes.size() && m_runOutcomes.at(i) == 0) {
      m_items.removeAt(i);
      m_checked.removeAt(i);
      m_runStatuses.removeAt(i);
      m_runOutcomes.removeAt(i);
    }
  }
  rebuildRows();
  emit itemsChanged(m_items);
}

QString VdbUploadPage::blockerOf(const VdbUploadEntry &item) const {
  if (!isStratification(item) || item.unfilledLayers.isEmpty() || item.hasBottomMd) return {};
  return tr("缺层底 MD：%1").arg(item.unfilledLayers.join(QStringLiteral("、")));
}

QVector<int> VdbUploadPage::checkedRows() const {
  QVector<int> rows;
  for (int i = 0; i < m_items.size() && i < m_checked.size(); ++i)
    if (m_checked.at(i)) rows.append(i);
  return rows;
}

QVector<VdbUploadEntry> VdbUploadPage::checkedItems() const {
  QVector<VdbUploadEntry> out;
  const QString crs = selectedCrs();
  for (const int row : checkedRows()) {
    VdbUploadEntry entry = m_items.at(row);
    if (entry.dataset == QLatin1String("VDB_1") && entry.crs.isEmpty() && !crs.isEmpty())
      entry.crs = crs;
    out.append(entry);
  }
  return out;
}

QVector<VdbUploadEntry> VdbUploadPage::items() const { return m_items; }

void VdbUploadPage::updateActions() {
  const auto selected = checkedRows();
  const bool hasItems = !m_items.isEmpty();
  m_content->setCurrentWidget(hasItems ? static_cast<QWidget *>(m_table) : static_cast<QWidget *>(m_empty));
  if (!hasItems) {
    m_empty->setText(!m_projectOpen ? tr("请先打开工程")
                                    : (!m_runStatusText.isEmpty() ? m_runStatusText
                                                                  : tr("在左侧勾选数据集或从项目添加要上传的数据")));
  }

  QStringList blockers;
  bool hasUnauthorized = false;
  for (const int row : selected) {
    const auto &entry = m_items.at(row);
    const QString b = blockerOf(entry);
    if (!b.isEmpty()) blockers.append(tr("%1 %2：%3").arg(entry.wellName, entry.dataset, b));
    if (!m_authorized.isEmpty() && !m_authorized.contains(entry.dataset)) hasUnauthorized = true;
  }
  const QStringList allMessages = blockers + m_notes;
  const bool hasBlockers = !blockers.isEmpty();
  m_blocker->setVisible(!allMessages.isEmpty());
  m_blocker->setText(allMessages.join(QStringLiteral("\n")));

  bool anySucceeded = false;
  for (const int out : m_runOutcomes)
    if (out == 0) { anySucceeded = true; break; }

  QString summary = tr("共: %1 条，已勾选: %2 条").arg(m_items.size()).arg(selected.size());
  if (!m_runStatusText.isEmpty()) summary += QStringLiteral(" · ") + m_runStatusText;
  m_summary->setText(summary);

  m_add->setEnabled(m_projectOpen && !m_busy);
  m_add->setToolTip(m_projectOpen ? QString() : tr("没有打开的工程，请先打开工程"));
  m_batchEdit->setEnabled(!selected.isEmpty() && !m_busy);
  m_selectAll->setEnabled(hasItems && !m_busy);
  m_clearAll->setEnabled(!selected.isEmpty() && !m_busy);
  m_removeSucceeded->setEnabled(anySucceeded && !m_busy);
  m_preview->setEnabled(m_projectOpen && !selected.isEmpty() && !m_busy);
  m_submit->setEnabled(m_projectOpen && m_connected && !selected.isEmpty() && !hasBlockers &&
                       !hasUnauthorized && !m_busy);
  m_submit->setToolTip(!m_projectOpen
                           ? tr("没有打开的工程，请先打开工程")
                           : (m_busy ? tr("正在传输，请等待当前任务完成")
                                     : (!m_connected
                                            ? tr("尚未连接平台")
                                            : (hasBlockers ? blockers.join(QStringLiteral("\n"))
                                                           : (hasUnauthorized ? tr("含平台未授权的数据集") : QString())))));
}

void VdbUploadPage::reflowActions(bool stacked) {
  if (!m_actionGrid) return;
  while (QLayoutItem *it = m_actionGrid->takeAt(0)) delete it;
  for (int c = 0; c < 8; ++c) m_actionGrid->setColumnStretch(c, 0);
  if (stacked) {
    m_actionGrid->addWidget(m_selectAll, 0, 0);
    m_actionGrid->addWidget(m_clearAll, 0, 1);
    m_actionGrid->addWidget(m_removeSucceeded, 1, 0, 1, 2);
    m_actionGrid->addWidget(m_cancel, 2, 0);
    m_actionGrid->addWidget(m_preview, 2, 1);
    m_actionGrid->addWidget(m_submit, 3, 0, 1, 2);
    m_actionGrid->setColumnStretch(0, 1);
    m_actionGrid->setColumnStretch(1, 1);
  } else {
    m_actionGrid->addWidget(m_selectAll, 0, 0);
    m_actionGrid->addWidget(m_clearAll, 0, 1);
    m_actionGrid->setColumnStretch(2, 1);
    m_actionGrid->addWidget(m_cancel, 0, 3);
    m_actionGrid->addWidget(m_removeSucceeded, 0, 4);
    m_actionGrid->addWidget(m_preview, 0, 5);
    m_actionGrid->addWidget(m_submit, 0, 6);
  }
}

void VdbUploadPage::confirmAndSubmit() {
  const auto selected = checkedItems();
  if (selected.isEmpty()) return;
  const QString software = receiverSoftware();
  const QStringList recs = m_receivers;
  const QString effectiveSoftware = recs.isEmpty() ? QString() : software;
  const QString msg = effectiveSoftware.isEmpty()
                          ? tr("确认向 VDB 平台上传选中的 %1 条数据吗？").arg(selected.size())
                          : tr("确认将选中的 %1 条数据直发给 %2 吗？").arg(selected.size()).arg(m_receivers.join(QStringLiteral("、")));
  if (m_confirm && !m_confirm(tr("确认上传"), msg)) return;
  emit uploadRequested(selected, effectiveSoftware, recs);
}

} // namespace paleo::vdb

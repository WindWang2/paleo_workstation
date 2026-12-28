// 层：视图
#include "vdbbatchprogressdialog.h"

#include "../common/screenfit.h"
#include "../paleotheme.h"

#include <QAbstractItemView>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QProgressBar>
#include <QPushButton>
#include <QSignalBlocker>
#include <QStyle>
#include <QTableWidget>
#include <QTimer>
#include <QVBoxLayout>

namespace paleo::vdb {
namespace {

constexpr int kColName = 0;
constexpr int kColStatus = 1;
// Download: Name, Status, Submit, Convert, Transfer(Download), Import, Total (7 cols)
constexpr int kDlColSubmit = 2;
constexpr int kDlColConvert = 3;
constexpr int kDlColTransfer = 4;
constexpr int kDlColImport = 5;
constexpr int kDlColTotal = 6;
// Upload: Name, Status, Transfer(Upload), Submit, Convert(Server Ingest), Total (6 cols)
constexpr int kUlColTransfer = 2;
constexpr int kUlColSubmit = 3;
constexpr int kUlColConvert = 4;
constexpr int kUlColTotal = 5;

PaleoTheme::ItemTextColor phaseColor(VdbBatchPhase phase) {
  switch (phase) {
  case VdbBatchPhase::Succeeded: return PaleoTheme::ItemTextColor::Success;
  case VdbBatchPhase::Failed: return PaleoTheme::ItemTextColor::Error;
  case VdbBatchPhase::NeedsReview: return PaleoTheme::ItemTextColor::Warning;
  case VdbBatchPhase::Submitting:
  case VdbBatchPhase::Converting:
  case VdbBatchPhase::Transferring:
  case VdbBatchPhase::Importing:
    return PaleoTheme::ItemTextColor::Primary;
  case VdbBatchPhase::Waiting:
  case VdbBatchPhase::Cancelled:
    return PaleoTheme::ItemTextColor::Muted;
  }
  return PaleoTheme::ItemTextColor::Muted;
}

bool isActivePhase(VdbBatchPhase phase) {
  return phase == VdbBatchPhase::Submitting ||
         phase == VdbBatchPhase::Converting ||
         phase == VdbBatchPhase::Transferring ||
         phase == VdbBatchPhase::Importing;
}

qint64 activePhaseDurationMs(const VdbBatchItemProgress &item) {
  switch (item.phase) {
  case VdbBatchPhase::Submitting: return item.submitMs;
  case VdbBatchPhase::Converting: return item.convertMs;
  case VdbBatchPhase::Transferring: return item.transferMs;
  case VdbBatchPhase::Importing: return item.importMs;
  default: return -1;
  }
}

void setMonoCell(QTableWidgetItem *item, const QString &text) {
  item->setFont(PaleoTheme::monoFont());
  item->setTextAlignment(Qt::AlignRight | Qt::AlignVCenter);
  item->setText(text);
}

} // namespace

VdbBatchProgressDialog::VdbBatchProgressDialog(VdbDirection direction, QWidget *parent)
    : QDialog(parent, Qt::Window | Qt::WindowTitleHint | Qt::WindowSystemMenuHint |
                          Qt::WindowMinMaxButtonsHint | Qt::WindowCloseButtonHint),
      m_direction(direction) {
  setObjectName(direction == VdbDirection::Download ? QStringLiteral("vdbBatchDownloadDialog")
                                                    : QStringLiteral("vdbBatchUploadDialog"));
  setWindowTitle(direction == VdbDirection::Download ? tr("批量下载进度") : tr("批量上传进度"));
  setModal(false);
  setSizeGripEnabled(true);
  paleo::ui::resizeWithinScreen(this, 960, 540);

  const auto &tokens = PaleoTheme::tokens();
  auto *root = new QVBoxLayout(this);
  root->setContentsMargins(tokens.spacingMd, tokens.spacingMd, tokens.spacingMd, tokens.spacingMd);
  root->setSpacing(tokens.spacingSm);

  auto *header = new QHBoxLayout;
  header->setSpacing(tokens.spacingSm);
  m_summaryLabel = new QLabel(this);
  m_summaryLabel->setObjectName(QStringLiteral("vdbBatchSummary"));
  m_summaryLabel->setFont(PaleoTheme::bodyFont(tokens.titlePt));
  m_summaryLabel->setWordWrap(true);
  m_elapsedLabel = new QLabel(this);
  m_elapsedLabel->setObjectName(QStringLiteral("vdbBatchElapsed"));
  m_elapsedLabel->setFont(PaleoTheme::monoFont());
  m_elapsedLabel->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
  m_elapsedLabel->setMinimumWidth(m_elapsedLabel->fontMetrics().horizontalAdvance(QStringLiteral("总耗时 999 ms")) + 8);
  m_elapsedLabel->setSizePolicy(QSizePolicy::Minimum, QSizePolicy::Preferred);
  PaleoTheme::styleTextRole(m_elapsedLabel, PaleoTheme::TextRole::Muted);
  m_percentLabel = new QLabel(QStringLiteral("0%"), this);
  m_percentLabel->setObjectName(QStringLiteral("vdbBatchPercent"));
  QFont pctFont = PaleoTheme::monoFont(tokens.titlePt);
  pctFont.setWeight(QFont::DemiBold);
  m_percentLabel->setFont(pctFont);
  m_percentLabel->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
  m_percentLabel->setMinimumWidth(m_percentLabel->fontMetrics().horizontalAdvance(QStringLiteral("100%")) + 4);
  header->addWidget(m_summaryLabel, 1);
  header->addWidget(m_elapsedLabel);
  header->addWidget(m_percentLabel);
  root->addLayout(header);

  m_progressBar = new QProgressBar(this);
  m_progressBar->setObjectName(QStringLiteral("vdbBatchProgressBar"));
  m_progressBar->setRange(0, 100);
  m_progressBar->setValue(0);
  m_progressBar->setTextVisible(false);
  PaleoTheme::applyThemedStyleSheet(m_progressBar, [] {
    const auto &t = PaleoTheme::tokens();
    return PaleoTheme::metricStyleSheet(QStringLiteral(
               "QProgressBar { background: %1; border: 1px solid %2; border-radius: {rounded.sm}px; height: 10px; }"
               "QProgressBar::chunk { background: %3; border-radius: {rounded.sm}px; }"))
        .arg(t.surfaceAlt.name().toUpper(), t.border.name().toUpper(), t.primary.name().toUpper());
  });
  root->addWidget(m_progressBar);

  m_phaseStrip = new QLabel(this);
  m_phaseStrip->setObjectName(QStringLiteral("vdbBatchPhaseStrip"));
  m_phaseStrip->setWordWrap(true);
  PaleoTheme::styleMutedCaption(m_phaseStrip);
  root->addWidget(m_phaseStrip);

  m_table = new QTableWidget(0, m_direction == VdbDirection::Download ? 7 : 6, this);
  m_table->setObjectName(QStringLiteral("vdbBatchTable"));
  m_table->setSelectionBehavior(QAbstractItemView::SelectRows);
  m_table->setEditTriggers(QAbstractItemView::NoEditTriggers);
  m_table->verticalHeader()->setVisible(true);
  setupTableHeaders();
  root->addWidget(m_table, 1);

  auto *footer = new QHBoxLayout;
  footer->setSpacing(tokens.spacingSm);
  m_hintLabel = new QLabel(tr("关闭窗口不会中断后台传输"), this);
  m_hintLabel->setObjectName(QStringLiteral("vdbBatchHint"));
  PaleoTheme::styleMutedCaption(m_hintLabel);
  m_actionButton = new QPushButton(tr("取消"), this);
  m_actionButton->setObjectName(QStringLiteral("vdbBatchActionButton"));
  m_actionButton->setAutoDefault(false);
  m_actionButton->setDefault(false);
  m_actionButton->setProperty("vdbPrimary", false);
  PaleoTheme::applyThemedStyleSheet(m_actionButton, [] {
    const auto &t = PaleoTheme::tokens();
    return PaleoTheme::metricStyleSheet(QStringLiteral(
               "QPushButton[vdbPrimary=\"true\"] { background: %1; color: %2; border: 1px solid %1;"
               " border-radius: {rounded.sm}px; padding: {spacing.xs}px {spacing.md}px; font-weight: 600; }"
               "QPushButton[vdbPrimary=\"true\"]:hover { background: %3; border-color: %3; }"
               "QPushButton[vdbPrimary=\"true\"]:disabled { background: %4; color: %5; border-color: %4; }"))
        .arg(t.primary.name().toUpper(), t.onPrimary.name().toUpper(),
             t.primaryHover.name().toUpper(), t.surfaceAltRaised.name().toUpper(),
             t.textDisabled.name().toUpper()) + PaleoTheme::focusRingStyleSheet();
  });
  footer->addWidget(m_hintLabel, 1);
  footer->addWidget(m_actionButton);
  root->addLayout(footer);

  connect(m_actionButton, &QPushButton::clicked, this, [this] {
    if (m_finished) {
      accept();
      return;
    }
    m_actionButton->setEnabled(false);
    m_actionButton->setText(tr("取消中…"));
    emit cancelRequested(m_jobId);
  });

  m_tickTimer = new QTimer(this);
  m_tickTimer->setInterval(200);
  connect(m_tickTimer, &QTimer::timeout, this, [this] {
    if (!m_hasSnapshot || m_finished || !isVisible()) {
      m_tickTimer->stop();
      return;
    }
    const qint64 deltaMs = qMax<qint64>(0, m_snapshotClock.elapsed());
    VdbBatchProgressSnapshot live = m_lastSnapshot;
    live.elapsedMs += deltaMs;
    for (auto &item : live.items) {
      if (!isActivePhase(item.phase)) continue;
      switch (item.phase) {
      case VdbBatchPhase::Submitting: item.submitMs = qMax<qint64>(0, item.submitMs) + deltaMs; break;
      case VdbBatchPhase::Converting: item.convertMs = qMax<qint64>(0, item.convertMs) + deltaMs; break;
      case VdbBatchPhase::Transferring: item.transferMs = qMax<qint64>(0, item.transferMs) + deltaMs; break;
      case VdbBatchPhase::Importing: item.importMs = qMax<qint64>(0, item.importMs) + deltaMs; break;
      default: break;
      }
      item.totalMs = qMax<qint64>(0, item.totalMs) + deltaMs;
    }
    renderSnapshot(live);
  });
}

void VdbBatchProgressDialog::showEvent(QShowEvent *event) {
  QDialog::showEvent(event);
  if (m_hasSnapshot && !m_finished && m_tickTimer && !m_tickTimer->isActive()) m_tickTimer->start();
}

void VdbBatchProgressDialog::hideEvent(QHideEvent *event) {
  if (m_tickTimer) m_tickTimer->stop();
  QDialog::hideEvent(event);
}

void VdbBatchProgressDialog::setupTableHeaders() {
  auto *hdr = m_table->horizontalHeader();
  hdr->setMinimumSectionSize(64);
  hdr->setStretchLastSection(false);
  if (m_direction == VdbDirection::Download) {
    m_table->setHorizontalHeaderLabels({tr("名称"), tr("当前状态"), tr("提交请求耗时"),
                                        tr("服务端转换耗时"), tr("下载文件耗时"),
                                        tr("导入耗时"), tr("总耗时")});
  } else {
    m_table->setHorizontalHeaderLabels({tr("名称"), tr("当前状态"), tr("上传文件耗时"),
                                        tr("提交请求耗时"), tr("服务端入库耗时"), tr("总耗时")});
  }
  hdr->setSectionResizeMode(QHeaderView::ResizeToContents);
  hdr->setSectionResizeMode(kColName, QHeaderView::Stretch);
  hdr->setSectionResizeMode(kColStatus, QHeaderView::Interactive);
  hdr->resizeSection(kColStatus, 148);
}

QString VdbBatchProgressDialog::formatDurationMs(qint64 ms) {
  if (ms < 0) return QStringLiteral("—");
  if (ms < 1000) return tr("%1 ms").arg(ms);
  const double sec = double(ms) / 1000.0;
  if (sec < 60.0) return tr("%1 s").arg(QString::number(sec, 'f', 1));
  const qint64 minutes = ms / 60000;
  const qint64 remSec = (ms % 60000) / 1000;
  return tr("%1m %2s").arg(minutes).arg(remSec, 2, 10, QLatin1Char('0'));
}

QString VdbBatchProgressDialog::phaseLabel(const VdbBatchItemProgress &item, VdbDirection direction) {
  const auto withElapsed = [](const QString &base, qint64 ms) {
    return ms >= 0 ? QStringLiteral("%1 (%2)").arg(base, formatDurationMs(ms)) : base;
  };
  switch (item.phase) {
  case VdbBatchPhase::Waiting: return tr("排队中");
  case VdbBatchPhase::Submitting: return withElapsed(tr("提交中"), activePhaseDurationMs(item));
  case VdbBatchPhase::Converting:
    return withElapsed(direction == VdbDirection::Download ? tr("服务端转换中") : tr("服务端入库中"),
                       activePhaseDurationMs(item));
  case VdbBatchPhase::Transferring: {
    const QString base = direction == VdbDirection::Download ? tr("下载文件中") : tr("上传文件中");
    const qint64 elapsed = activePhaseDurationMs(item);
    if (item.bytesTotal > 0 && item.bytesDone > 0 && item.bytesDone < item.bytesTotal) {
      const double pct = qBound(0.0, 100.0 * double(item.bytesDone) / double(item.bytesTotal), 100.0);
      return elapsed >= 0
                 ? QStringLiteral("%1 (%2%, %3)").arg(base, QString::number(pct, 'f', 1), formatDurationMs(elapsed))
                 : QStringLiteral("%1 (%2%)").arg(base, QString::number(pct, 'f', 1));
    }
    return withElapsed(base, elapsed);
  }
  case VdbBatchPhase::Importing:
    return withElapsed(direction == VdbDirection::Download ? tr("导入中") : tr("提交中"),
                       activePhaseDurationMs(item));
  case VdbBatchPhase::Succeeded:
    return item.detail.isEmpty() ? tr("成功") : tr("成功（%1）").arg(item.detail);
  case VdbBatchPhase::Failed: return tr("失败");
  case VdbBatchPhase::Cancelled: return tr("已取消");
  case VdbBatchPhase::NeedsReview: return tr("待复核");
  }
  return {};
}

void VdbBatchProgressDialog::applySnapshot(const VdbBatchProgressSnapshot &snapshot) {
  m_jobId = snapshot.jobId;
  m_finished = snapshot.finished;
  m_lastSnapshot = snapshot;
  m_hasSnapshot = true;
  m_snapshotClock.restart();
  renderSnapshot(snapshot);
  if (m_tickTimer) {
    if (!m_finished && isVisible()) {
      if (!m_tickTimer->isActive()) m_tickTimer->start();
    } else {
      m_tickTimer->stop();
    }
  }
}

void VdbBatchProgressDialog::renderSnapshot(const VdbBatchProgressSnapshot &snapshot) {
  updateSummary(snapshot);
  updatePhaseStrip(snapshot);
  updateTable(snapshot);
  updateFooter(snapshot);
}

void VdbBatchProgressDialog::updateSummary(const VdbBatchProgressSnapshot &snapshot) {
  const int pct = snapshot.total > 0
                      ? qBound(0, int((qint64(snapshot.completed) * 100) / snapshot.total), 100)
                      : (snapshot.finished ? 100 : 0);
  m_progressBar->setRange(0, 100);
  m_progressBar->setValue(snapshot.finished && !snapshot.cancelled ? 100 : pct);
  m_percentLabel->setText(QStringLiteral("%1%").arg(snapshot.finished && !snapshot.cancelled ? 100 : pct));
  m_elapsedLabel->setText(tr("总耗时 %1").arg(formatDurationMs(snapshot.elapsedMs)));

  QString summary;
  if (snapshot.finished) {
    const QString action = m_direction == VdbDirection::Download ? tr("批量下载") : tr("批量上传");
    summary = snapshot.cancelled
                  ? tr("%1已取消：成功 %2，失败 %3").arg(action).arg(snapshot.succeeded).arg(snapshot.failed)
                  : tr("%1完成：成功 %2，失败 %3").arg(action).arg(snapshot.succeeded).arg(snapshot.failed);
  } else {
    summary = tr("已完成 %1/%2，成功 %3，失败 %4")
                  .arg(snapshot.completed)
                  .arg(snapshot.total)
                  .arg(snapshot.succeeded)
                  .arg(snapshot.failed);
  }
  if (snapshot.pendingReview > 0)
    summary += tr("，待复核 %1").arg(snapshot.pendingReview);
  m_summaryLabel->setText(summary);
  if (snapshot.finished) {
    const auto role = snapshot.failed > 0
                          ? PaleoTheme::TextRole::Error
                          : (snapshot.pendingReview > 0 || snapshot.cancelled
                                 ? PaleoTheme::TextRole::Warning
                                 : PaleoTheme::TextRole::Success);
    PaleoTheme::styleTextRole(m_summaryLabel, role);
  } else {
    PaleoTheme::styleTextRole(m_summaryLabel, PaleoTheme::TextRole::Normal);
  }
}

void VdbBatchProgressDialog::updatePhaseStrip(const VdbBatchProgressSnapshot &snapshot) {
  int waiting = 0, submitting = 0, converting = 0, transferring = 0, importing = 0;
  int succeeded = 0, failed = 0, review = 0, cancelled = 0;
  for (const auto &item : snapshot.items) {
    switch (item.phase) {
    case VdbBatchPhase::Waiting: ++waiting; break;
    case VdbBatchPhase::Submitting: ++submitting; break;
    case VdbBatchPhase::Converting: ++converting; break;
    case VdbBatchPhase::Transferring: ++transferring; break;
    case VdbBatchPhase::Importing: ++importing; break;
    case VdbBatchPhase::Succeeded: ++succeeded; break;
    case VdbBatchPhase::Failed: ++failed; break;
    case VdbBatchPhase::NeedsReview: ++review; break;
    case VdbBatchPhase::Cancelled: ++cancelled; break;
    }
  }
  QStringList parts;
  if (m_direction == VdbDirection::Download) {
    parts = {tr("总下载数：%1 条").arg(snapshot.total),
             tr("成功：%1 条").arg(succeeded),
             tr("失败：%1 条").arg(failed),
             tr("等待中：%1 条").arg(waiting)};
    if (submitting > 0) parts.append(tr("提交中：%1 条").arg(submitting));
    if (converting > 0) parts.append(tr("转换中：%1 条").arg(converting));
    parts.append(tr("下载中：%1 条").arg(transferring));
    parts.append(tr("导入中：%1 条").arg(importing));
  } else {
    parts = {tr("总上传数：%1 条").arg(snapshot.total),
             tr("成功：%1 条").arg(succeeded),
             tr("失败：%1 条").arg(failed),
             tr("等待中：%1 条").arg(waiting),
             tr("上传中：%1 条").arg(transferring),
             tr("提交中：%1 条").arg(submitting),
             tr("入库中：%1 条").arg(converting)};
    if (review > 0) parts.append(tr("待复核：%1 条").arg(review));
  }
  if (cancelled > 0) parts.append(tr("已取消：%1 条").arg(cancelled));
  if (snapshot.concurrency > 1) parts.append(tr("并发线程：%1").arg(snapshot.concurrency));
  m_phaseStrip->setText(parts.join(QStringLiteral("  ·  ")));
}

void VdbBatchProgressDialog::updateTable(const VdbBatchProgressSnapshot &snapshot) {
  const QSignalBlocker blocker(m_table);
  const int cols = m_table->columnCount();
  const int rowHeight = PaleoTheme::tableRowHeight(PaleoTheme::currentDensity());
  if (m_table->rowCount() != snapshot.items.size()) {
    m_table->setRowCount(snapshot.items.size());
    for (int r = 0; r < snapshot.items.size(); ++r) {
      m_table->setRowHeight(r, rowHeight);
      m_table->setVerticalHeaderItem(r, new QTableWidgetItem(QString::number(r + 1)));
      for (int c = 0; c < cols; ++c) m_table->setItem(r, c, new QTableWidgetItem);
    }
  }
  for (int r = 0; r < snapshot.items.size(); ++r) {
    const VdbBatchItemProgress &item = snapshot.items.at(r);
    auto *nameCell = m_table->item(r, kColName);
    nameCell->setText(item.name);
    nameCell->setToolTip(item.dataset.isEmpty() ? item.name : QStringLiteral("%1 (%2)").arg(item.name, item.dataset));

    auto *statusCell = m_table->item(r, kColStatus);
    statusCell->setText(phaseLabel(item, m_direction));
    statusCell->setToolTip(item.detail);
    PaleoTheme::setItemTextColor(statusCell, phaseColor(item.phase));

    if (m_direction == VdbDirection::Download) {
      setMonoCell(m_table->item(r, kDlColSubmit), formatDurationMs(item.submitMs));
      setMonoCell(m_table->item(r, kDlColConvert), formatDurationMs(item.convertMs));
      setMonoCell(m_table->item(r, kDlColTransfer), formatDurationMs(item.transferMs));
      setMonoCell(m_table->item(r, kDlColImport), formatDurationMs(item.importMs));
      setMonoCell(m_table->item(r, kDlColTotal), formatDurationMs(item.totalMs));
    } else {
      setMonoCell(m_table->item(r, kUlColTransfer), formatDurationMs(item.transferMs));
      setMonoCell(m_table->item(r, kUlColSubmit), formatDurationMs(item.submitMs));
      setMonoCell(m_table->item(r, kUlColConvert), formatDurationMs(item.convertMs));
      setMonoCell(m_table->item(r, kUlColTotal), formatDurationMs(item.totalMs));
    }
  }
}

void VdbBatchProgressDialog::updateFooter(const VdbBatchProgressSnapshot &snapshot) {
  if (snapshot.finished) {
    m_hintLabel->setText(tr("全部条目已结束"));
    m_actionButton->setEnabled(true);
    m_actionButton->setText(tr("确定"));
    m_actionButton->setDefault(true);
    m_actionButton->setAutoDefault(true);
  } else {
    m_hintLabel->setText(tr("关闭窗口不会中断后台传输"));
    m_actionButton->setDefault(false);
    m_actionButton->setAutoDefault(false);
    if (m_actionButton->text() != tr("取消中…")) {
      m_actionButton->setEnabled(true);
      m_actionButton->setText(tr("取消"));
    }
  }
  if (m_actionButton->property("vdbPrimary").toBool() != snapshot.finished) {
    m_actionButton->setProperty("vdbPrimary", snapshot.finished);
    m_actionButton->style()->unpolish(m_actionButton);
    m_actionButton->style()->polish(m_actionButton);
    m_actionButton->update();
  }
}

qint64 VdbBatchProgressDialog::jobId() const { return m_jobId; }
bool VdbBatchProgressDialog::isFinished() const { return m_finished; }
VdbDirection VdbBatchProgressDialog::direction() const { return m_direction; }

} // namespace paleo::vdb

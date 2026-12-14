// 层：视图
#include "vdbdownloadpage.h"
#include "../paleotheme.h"
#include "vdberrortext.h"

#include <QAbstractItemView>
#include <QComboBox>
#include <QEvent>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QProgressBar>
#include <QPushButton>
#include <QRegularExpression>
#include <QResizeEvent>
#include <QScrollArea>
#include <QSet>
#include <QShowEvent>
#include <QSignalBlocker>
#include <QStackedWidget>
#include <QTableWidget>
#include <QTimer>
#include <QTreeWidget>
#include <QVBoxLayout>

Q_DECLARE_METATYPE(paleo::vdb::VdbResource)

namespace paleo::vdb {
namespace {

constexpr int kDebounceMs = 300;       // 关键字输入防抖
constexpr int kProgressDelayMs = 1000; // 进度条超过 1 秒才显示
constexpr int kStatusColumn = 5;
constexpr int kLocateColumn = 6;
constexpr int kStackedBelowWidth = 980; // 可用宽度不到这个数：三栏上下排

bool isWellbore(const VdbResource &resource) {
  return resource.bot.contains(QStringLiteral("wellbore"), Qt::CaseInsensitive) ||
         resource.bot.contains(QStringLiteral("井筒"));
}

// 井筒对象名归到它所属的井：去掉结尾的 -WB1 / _SIDE / 井筒2 一类后缀。
QString wellGroupKey(const QString &bo) {
  static const QRegularExpression suffix(QStringLiteral("(?i)(?:[-_ ]?(?:WB|WELLBORE|SIDE|井筒)\\d*)+$"));
  QString key = bo;
  key.remove(suffix);
  while (key.endsWith(QLatin1Char('-')) || key.endsWith(QLatin1Char('_')) || key.endsWith(QLatin1Char(' ')))
    key.chop(1);
  return key;
}

VdbTransferStage stageOf(const VdbDownloadResult &result) {
  switch (result.outcome) {
  case VdbDownloadOutcome::Imported: return VdbTransferStage::Imported;
  case VdbDownloadOutcome::AlreadyInProject: return VdbTransferStage::AlreadyInProject;
  case VdbDownloadOutcome::Cancelled: return VdbTransferStage::Cancelled;
  case VdbDownloadOutcome::Failed: return VdbTransferStage::Failed;
  }
  return VdbTransferStage::Failed;
}

void markPrimaryButton(QPushButton *button) {
  button->setDefault(true);
  button->setAutoDefault(true);
  PaleoTheme::applyThemedStyleSheet(button, [] {
    const auto &t = PaleoTheme::tokens();
    return PaleoTheme::metricStyleSheet(QStringLiteral(
               "QPushButton { background: %1; color: %2; border: 1px solid %1;"
               " border-radius: {rounded.sm}px; padding: {spacing.xs}px {spacing.md}px; font-weight: 600; }"
               "QPushButton:hover { background: %3; border-color: %3; }"
               "QPushButton:disabled { background: %4; color: %5; border-color: %4; }"))
        .arg(t.primary.name().toUpper(), t.onPrimary.name().toUpper(),
             t.primaryHover.name().toUpper(), t.surfaceAltRaised.name().toUpper(),
             t.textDisabled.name().toUpper()) + PaleoTheme::focusRingStyleSheet();
  });
}

} // namespace

VdbDownloadPage::VdbDownloadPage(QWidget *parent) : QWidget(parent) {
  setObjectName(QStringLiteral("vdbDownloadPage"));
  auto *outer = new QVBoxLayout(this);
  const auto &tokens = PaleoTheme::tokens();
  outer->setContentsMargins(tokens.spacingMd, tokens.spacingMd, tokens.spacingMd, tokens.spacingMd);
  outer->setSpacing(tokens.spacingSm);
  m_grid = new QGridLayout;
  m_grid->setHorizontalSpacing(tokens.spacingMd);
  m_grid->setVerticalSpacing(tokens.spacingSm);
  outer->addLayout(m_grid, 1);
  m_filters = buildFilters();
  m_filters->setObjectName(QStringLiteral("vdbFilters"));
  m_datasetColumn = buildDatasets();
  m_datasetColumn->setObjectName(QStringLiteral("vdbDatasetColumn"));
  buildResults();
  m_grid->addWidget(m_filters, 0, 0);
  m_grid->addWidget(m_datasetColumn, 0, 1);
  m_grid->addWidget(m_results, 0, 2);
  // 筛选栏只需要放下「标签 + 下拉框」，余量给数据集和资源清单——资源清单是操作面，占大头。
  m_grid->setColumnStretch(0, 1);
  m_grid->setColumnStretch(1, 1);
  m_grid->setColumnStretch(2, 3);
  // 并排时数据集那栏不塌成一条：保住最小宽度。
  m_grid->setColumnMinimumWidth(1, 200);

  auto *debounce = new QTimer(this);
  debounce->setObjectName(QStringLiteral("vdbFilterDebounce"));
  debounce->setSingleShot(true);
  debounce->setInterval(kDebounceMs);
  connect(debounce, &QTimer::timeout, this, [this] {
    m_page = 1; // 筛选变了：回到第 1 页
    requery();
  });
  const auto schedule = [debounce] { debounce->start(); };
  for (QComboBox *combo : {m_source, m_package, m_workArea, m_object})
    connect(combo, &QComboBox::currentIndexChanged, this, schedule);
  connect(m_search, &QLineEdit::textChanged, this, schedule);
  connect(m_datasets, &QTreeWidget::itemChanged, this, schedule);

  auto *progressDelay = new QTimer(this);
  progressDelay->setObjectName(QStringLiteral("vdbProgressDelay"));
  progressDelay->setSingleShot(true);
  progressDelay->setInterval(kProgressDelayMs);
  connect(progressDelay, &QTimer::timeout, this, [this] {
    if (property("vdbBusy").toBool()) m_progress->show();
  });
  connect(m_resources, &QTableWidget::itemChanged, this, [this](QTableWidgetItem *) { updateBadge(); });
  connect(m_previous, &QPushButton::clicked, this, [this] { setPage(m_page - 1); });
  connect(m_next, &QPushButton::clicked, this, [this] { setPage(m_page + 1); });
  connect(m_selectAll, &QPushButton::clicked, this, &VdbDownloadPage::selectAll);
  connect(m_invert, &QPushButton::clicked, this, &VdbDownloadPage::invertSelection);
  connect(m_download, &QPushButton::clicked, this, [this] {
    VdbDownloadRequest request;
    request.packageId = m_package->currentData().toString();
    request.crs = targetCrs();
    request.resources = selectedResources();
    if (!request.resources.isEmpty()) emit downloadRequested(request);
  });

  setProperty("vdbConnected", false);
  setProperty("vdbProjectOpen", false);
  updateBadge();
  updatePager();
  updateEmptyState();
}

QWidget *VdbDownloadPage::buildResults() {
  auto *results = new QWidget(this);
  results->setObjectName(QStringLiteral("vdbResults"));
  m_results = results;
  auto *resultLayout = new QVBoxLayout(results);
  resultLayout->setContentsMargins(0, 0, 0, 0);
  resultLayout->setSpacing(PaleoTheme::tokens().spacingSm);
  auto *resultTitle = new QLabel(tr("资源清单"), results);
  resultTitle->setFont(PaleoTheme::bodyFont(PaleoTheme::tokens().titlePt));
  resultLayout->addWidget(resultTitle);

  m_content = new QStackedWidget(results);
  m_content->setObjectName(QStringLiteral("vdbResourceContent"));
  m_resources = new QTableWidget(m_content);
  m_resources->setObjectName(QStringLiteral("vdbResourceTable"));
  m_resources->setColumnCount(7);
  m_resources->setHorizontalHeaderLabels(
      {QString(), tr("资源名称"), tr("对象"), tr("数据集"), tr("坐标系"), tr("状态"), tr("定位")});
  m_resources->setSelectionBehavior(QAbstractItemView::SelectRows);
  m_resources->setSelectionMode(QAbstractItemView::ExtendedSelection);
  m_resources->setEditTriggers(QAbstractItemView::NoEditTriggers);
  m_resources->verticalHeader()->hide();
  // 勾选列只放一个复选框，名称列拿剩余的宽度，其余几列按各自最长的内容给够（状态列最长的是
  // 「工程中已存在」）。最后几列不平分余量：1600 宽的窗口里资源清单只有七百多，名称列被挤到最小，
  // 状态和定位落到横向滚动条后面。
  auto *header = m_resources->horizontalHeader();
  header->setStretchLastSection(false);
  header->setSectionResizeMode(QHeaderView::Interactive);
  header->setSectionResizeMode(0, QHeaderView::Fixed);
  header->setSectionResizeMode(1, QHeaderView::Stretch);
  header->resizeSection(0, 40);
  header->resizeSection(2, 130);
  header->resizeSection(3, 84);
  header->resizeSection(4, 92);
  header->resizeSection(kStatusColumn, 92);
  header->resizeSection(kLocateColumn, 60);

  auto *emptyPage = new QWidget(m_content);
  auto *emptyLayout = new QVBoxLayout(emptyPage);
  m_empty = new QLabel(emptyPage);
  m_empty->setObjectName(QStringLiteral("vdbEmptyState"));
  m_empty->setAlignment(Qt::AlignCenter);
  m_empty->setWordWrap(true);
  PaleoTheme::applyThemedStyleSheet(m_empty, [] { return PaleoTheme::mutedCaptionStyleSheet(); });
  emptyLayout->addStretch(1);
  emptyLayout->addWidget(m_empty, 0, Qt::AlignCenter);
  emptyLayout->addStretch(1);
  m_content->addWidget(m_resources);
  m_content->addWidget(emptyPage);
  resultLayout->addWidget(m_content, 1);

  auto *pages = new QHBoxLayout;
  pages->setSpacing(PaleoTheme::tokens().spacingSm);
  pages->addStretch(1);
  m_previous = new QPushButton(tr("上一页"), results);
  m_previous->setObjectName(QStringLiteral("vdbPreviousPage"));
  m_pageLabel = new QLabel(results);
  m_pageLabel->setObjectName(QStringLiteral("vdbPageLabel"));
  m_next = new QPushButton(tr("下一页"), results);
  m_next->setObjectName(QStringLiteral("vdbNextPage"));
  pages->addWidget(m_previous);
  pages->addWidget(m_pageLabel);
  pages->addWidget(m_next);
  resultLayout->addLayout(pages);

  m_warning = new QLabel(tr("两个井筒的数据会并列进入同一口井"), results);
  m_warning->setObjectName(QStringLiteral("vdbSelectionWarning"));
  m_warning->setWordWrap(true);
  m_warning->hide();
  PaleoTheme::applyThemedStyleSheet(m_warning, [] {
    return PaleoTheme::metricStyleSheet(QStringLiteral("QLabel { color: %1; }"))
        .arg(PaleoTheme::tokens().warningText.name().toUpper());
  });
  resultLayout->addWidget(m_warning);

  m_progress = new QProgressBar(results);
  m_progress->setObjectName(QStringLiteral("vdbDownloadProgress"));
  m_progress->setRange(0, 0);
  m_progress->setTextVisible(false);
  m_progress->hide();
  resultLayout->addWidget(m_progress);

  // 操作条：宽的时候一行（左边目标坐标系和已选数，右边三个按钮）；窄的时候按钮折到第二行（reflow）。
  auto *actions = new QHBoxLayout;
  actions->setSpacing(PaleoTheme::tokens().spacingSm);
  actions->addWidget(new QLabel(tr("目标坐标系"), results));
  m_targetCrs = new QComboBox(results);
  m_targetCrs->setObjectName(QStringLiteral("vdbTargetCrs"));
  m_targetCrs->addItem(tr("沿用来源"), QString());
  actions->addWidget(m_targetCrs);
  connect(m_targetCrs, &QComboBox::currentIndexChanged, this, [this] { m_targetCrsChosen = true; });
  m_badge = new QLabel(results);
  m_badge->setObjectName(QStringLiteral("vdbSelectionBadge"));
  m_badge->setAlignment(Qt::AlignCenter);
  PaleoTheme::applyThemedStyleSheet(m_badge, [] {
    return PaleoTheme::capsuleStyleSheet(PaleoTheme::CapsuleKind::Neutral);
  });
  actions->addWidget(m_badge);
  actions->addStretch(1);
  m_buttonRow = new QWidget(results);
  m_buttonRow->setObjectName(QStringLiteral("vdbActionButtons"));
  auto *buttonRow = new QHBoxLayout(m_buttonRow);
  buttonRow->setContentsMargins(0, 0, 0, 0);
  buttonRow->setSpacing(PaleoTheme::tokens().spacingSm);
  m_selectAll = new QPushButton(tr("全选"), m_buttonRow);
  m_selectAll->setObjectName(QStringLiteral("vdbSelectAll"));
  m_invert = new QPushButton(tr("反选"), m_buttonRow);
  m_invert->setObjectName(QStringLiteral("vdbInvertSelection"));
  m_download = new QPushButton(tr("下载并导入"), m_buttonRow);
  m_download->setObjectName(QStringLiteral("vdbDownloadButton"));
  markPrimaryButton(m_download);
  buttonRow->addWidget(m_selectAll);
  buttonRow->addWidget(m_invert);
  buttonRow->addWidget(m_download);
  m_actionLine = actions;
  actions->addWidget(m_buttonRow, 0, Qt::AlignVCenter);
  auto *actionLines = new QVBoxLayout;
  actionLines->setContentsMargins(0, 0, 0, 0);
  actionLines->setSpacing(PaleoTheme::tokens().spacingSm);
  actionLines->addLayout(actions);
  m_actionLines = actionLines;
  resultLayout->addLayout(actionLines);
  return results;
}

void VdbDownloadPage::showEvent(QShowEvent *event) {
  QWidget::showEvent(event);
  // 可用宽度看外层滚动区的可视宽度：停靠栏把面板放进滚动区（paleodockmanager.cpp 的 DockScrollArea），
  // 并排时页面有自己的最小宽度，只看自身宽度的话窄停靠栏里页面永远「够宽」，不会去改上下排。
  if (!m_scrollHost)
    for (QWidget *ancestor = parentWidget(); ancestor; ancestor = ancestor->parentWidget())
      if (auto *scroll = qobject_cast<QScrollArea *>(ancestor)) {
        m_scrollHost = scroll->viewport();
        m_scrollHost->installEventFilter(this);
        break;
      }
  reflow();
}

void VdbDownloadPage::resizeEvent(QResizeEvent *event) {
  QWidget::resizeEvent(event);
  reflow();
}

bool VdbDownloadPage::eventFilter(QObject *watched, QEvent *event) {
  if (watched == m_scrollHost && event->type() == QEvent::Resize) reflow();
  return QWidget::eventFilter(watched, event);
}

void VdbDownloadPage::reflow() {
  // 没有工程时面板是右侧的普通停靠栏，只有三百多像素宽；放不下三栏就上下排（DESIGN.md：窄处重排、
  // 不横向截断）。并排时页面自己的最小宽度有九百多，所以判的是可用宽度，不是页面宽度。
  const bool stacked = (m_scrollHost ? m_scrollHost->width() : width()) < kStackedBelowWidth;
  if (stacked == m_stacked) return;
  m_stacked = stacked;
  m_grid->removeWidget(m_datasetColumn);
  m_grid->removeWidget(m_results);
  m_actionLine->removeWidget(m_buttonRow);
  m_actionLines->removeWidget(m_buttonRow);
  for (int row = 0; row < 3; ++row) m_grid->setRowStretch(row, 0);
  for (int column = 0; column < 3; ++column) m_grid->setColumnStretch(column, 0);
  if (stacked) {
    m_grid->addWidget(m_datasetColumn, 1, 0);
    m_grid->addWidget(m_results, 2, 0);
    m_grid->setColumnStretch(0, 1);
    m_grid->setColumnMinimumWidth(1, 0);
    m_grid->setRowStretch(1, 1); // 余下的高度给数据集树和资源清单
    m_grid->setRowStretch(2, 2);
    m_actionLines->addWidget(m_buttonRow, 0, Qt::AlignRight);
  } else {
    m_grid->addWidget(m_datasetColumn, 0, 1);
    m_grid->addWidget(m_results, 0, 2);
    m_grid->setColumnStretch(0, 1);
    m_grid->setColumnStretch(1, 1);
    m_grid->setColumnStretch(2, 3);
    m_grid->setColumnMinimumWidth(1, 200);
    m_actionLine->addWidget(m_buttonRow, 0, Qt::AlignVCenter);
  }
  m_grid->invalidate();
  m_actionLines->invalidate();
  updateGeometry();
}

void VdbDownloadPage::setResources(const QVector<VdbResource> &resources, qint64 total) {
  Page page;
  page.rows = resources;
  if (total > 0)
    page.pageCount = int((total + kVdbPageSize - 1) / kVdbPageSize);
  else
    page.mayHaveMore = resources.size() >= kVdbPageSize; // 平台没给总数：本页满了就认为还有下一页
  setResources(page);
}

void VdbDownloadPage::setResources(const Page &page) {
  m_errorText.clear();
  m_pageCount = page.pageCount;
  m_fullPage = page.mayHaveMore;
  // 对象筛选锁定单口井时，每个数据集默认勾第一个井筒的行（设计 §5.3-5）；按工区浏览时不默认勾。
  const bool pinned = !m_object->currentData().toString().isEmpty();
  QSet<QString> defaulted;
  const QSignalBlocker blocker(m_resources);
  m_resources->setRowCount(int(page.rows.size()));
  for (int i = 0; i < page.rows.size(); ++i) {
    const VdbResource &resource = page.rows.at(i);
    const QString key = wellGroupKey(resource.bo) + QLatin1Char('|') + resource.typeCode;
    fillRow(i, resource, pinned && !defaulted.contains(key));
    defaulted.insert(key);
  }
  updatePager();
  updateBadge();
  updateEmptyState();
}

void VdbDownloadPage::setResults(const QVector<VdbDownloadResult> &results) {
  for (const VdbDownloadResult &result : results) {
    if (result.resourceId.isEmpty()) continue;
    m_stages.insert(result.resourceId, stageOf(result));
    if (!result.message.isEmpty()) m_messages.insert(result.resourceId, result.message);
    if (!result.assetId.isEmpty()) m_assetIds.insert(result.resourceId, result.assetId);
  }
  const QSignalBlocker blocker(m_resources);
  for (int i = 0; i < m_resources->rowCount(); ++i) updateRowStatus(i);
}

void VdbDownloadPage::setTransfers(const QVector<VdbTransferRecord> &records) {
  // 整表重设，不是增量：传输记录增改、换工程之后，各行状态以当前工程的记录为准。
  clearResults();
  for (const VdbTransferRecord &record : records) {
    if (record.resourceId.isEmpty()) continue;
    m_stages.insert(record.resourceId, record.stage);
    if (!record.errorText.isEmpty()) m_messages.insert(record.resourceId, record.errorText);
    if (!record.assetId.isEmpty()) m_assetIds.insert(record.resourceId, record.assetId);
  }
  const QSignalBlocker blocker(m_resources);
  for (int i = 0; i < m_resources->rowCount(); ++i) updateRowStatus(i);
}

void VdbDownloadPage::resetResults() {
  clearResults();
  const QSignalBlocker blocker(m_resources);
  for (int i = 0; i < m_resources->rowCount(); ++i) updateRowStatus(i);
}

void VdbDownloadPage::clearResults() {
  m_stages.clear();
  m_messages.clear();
  m_assetIds.clear();
}

void VdbDownloadPage::setConnected(bool connected) {
  setProperty("vdbConnected", connected);
  for (QComboBox *combo : {m_source, m_package, m_workArea, m_object, m_targetCrs}) combo->setEnabled(connected);
  m_search->setEnabled(connected);
  m_datasets->setEnabled(connected);
  m_resources->setEnabled(connected);
  updateBadge();
  updateEmptyState();
}

void VdbDownloadPage::setProjectOpen(bool open, bool hasGeoreference, const QString &projectCrs) {
  setProperty("vdbProjectOpen", open);
  // 默认“工程坐标系”；工程没有大地参考时不提供这一项，只能沿用来源（设计 §5.3-4）。
  // 用户选过就按用户的选择（只有下拉框自己变了才算，重设选项时信号是挡掉的）；关工程之后这个
  // 选择不属于下一个工程，回到默认。“沿用来源”和“还没选过”在数据上都是空串，靠 m_targetCrsChosen 分。
  if (!open) m_targetCrsChosen = false;
  const QSignalBlocker blocker(m_targetCrs);
  const QString previous = m_targetCrs->currentData().toString();
  m_targetCrs->clear();
  m_targetCrs->addItem(tr("沿用来源"), QString());
  if (hasGeoreference && !projectCrs.isEmpty())
    m_targetCrs->addItem(tr("工程坐标系（%1）").arg(projectCrs), projectCrs);
  const int index = m_targetCrs->findData(previous);
  m_targetCrs->setCurrentIndex(m_targetCrsChosen && index >= 0 ? index : (m_targetCrs->count() > 1 ? 1 : 0));
  updateBadge();
}

void VdbDownloadPage::setBusy(bool busy) {
  setProperty("vdbBusy", busy);
  auto *delay = findChild<QTimer *>("vdbProgressDelay");
  if (!busy) {
    m_progress->hide();
    if (delay) delay->stop();
  } else if (delay) {
    delay->start();
  }
  updateBadge();
}

void VdbDownloadPage::showError(const QString &text) {
  m_errorText = text;
  {
    const QSignalBlocker blocker(m_resources);
    m_resources->setRowCount(0);
  }
  // 表已经空了：分页器回到第 1 页，不留在出错前的页码和页数上（改筛选条件会重新查第 1 页）。
  m_page = 1;
  m_pageCount = 0;
  m_fullPage = false;
  updatePager();
  updateBadge();
  updateEmptyState();
}

QVector<VdbResource> VdbDownloadPage::selectedResources() const {
  QVector<VdbResource> result;
  for (int i = 0; i < m_resources->rowCount(); ++i) {
    QTableWidgetItem *item = m_resources->item(i, 0);
    if (item->checkState() == Qt::Checked) result.append(item->data(Qt::UserRole).value<VdbResource>());
  }
  return result;
}

QString VdbDownloadPage::targetCrs() const { return m_targetCrs->currentData().toString(); }
int VdbDownloadPage::page() const { return m_page; }
int VdbDownloadPage::pageCount() const { return m_pageCount; }
// 结果里只带资源号；通知要点名时拿它换回资源行上的名字。
QString VdbDownloadPage::resourceName(const QString &resourceId) const {
  for (int row = 0; row < m_resources->rowCount(); ++row) {
    const auto *check = m_resources->item(row, 0);
    if (check && check->data(Qt::UserRole).value<VdbResource>().resourceId == resourceId)
      return m_resources->item(row, 1)->text();
  }
  return {};
}

void VdbDownloadPage::setPage(int page) {
  if (page < 1 || page == m_page) return;
  if (m_pageCount > 0 && page > m_pageCount) return;
  m_page = page;
  updatePager();
  requery();
}

void VdbDownloadPage::selectAll() {
  const QSignalBlocker blocker(m_resources);
  for (int i = 0; i < m_resources->rowCount(); ++i) m_resources->item(i, 0)->setCheckState(Qt::Checked);
  updateBadge();
}

void VdbDownloadPage::invertSelection() {
  const QSignalBlocker blocker(m_resources);
  for (int i = 0; i < m_resources->rowCount(); ++i) {
    QTableWidgetItem *item = m_resources->item(i, 0);
    item->setCheckState(item->checkState() == Qt::Checked ? Qt::Unchecked : Qt::Checked);
  }
  updateBadge();
}

void VdbDownloadPage::fillRow(int row, const VdbResource &resource, bool checked) {
  auto *check = new QTableWidgetItem;
  check->setData(Qt::UserRole, QVariant::fromValue(resource));
  check->setFlags(Qt::ItemIsEnabled | Qt::ItemIsUserCheckable | Qt::ItemIsSelectable);
  check->setCheckState(checked ? Qt::Checked : Qt::Unchecked);
  m_resources->setItem(row, 0, check);
  m_resources->setItem(row, 1, new QTableWidgetItem(resource.resourceName));
  m_resources->setItem(row, 2, new QTableWidgetItem(resource.bo));
  m_resources->setItem(row, 3, new QTableWidgetItem(resource.typeCode));
  m_resources->setItem(row, 4, new QTableWidgetItem(resource.crs));
  m_resources->setItem(row, kStatusColumn, new QTableWidgetItem);
  auto *locate = new QPushButton(tr("定位"), m_resources);
  locate->setObjectName(QStringLiteral("vdbLocateButton"));
  connect(locate, &QPushButton::clicked, this, [this, id = resource.resourceId] {
    if (m_assetIds.contains(id)) emit locateRequested(m_assetIds.value(id));
  });
  m_resources->setCellWidget(row, kLocateColumn, locate);
  m_resources->setRowHeight(row, PaleoTheme::tableRowHeight(PaleoTheme::currentDensity()));
  updateRowStatus(row);
}

void VdbDownloadPage::updateRowStatus(int row) {
  const QString id = m_resources->item(row, 0)->data(Qt::UserRole).value<VdbResource>().resourceId;
  // 没有传输记录的资源显示“—”（设计 §5.2）。
  const bool known = m_stages.contains(id);
  auto *status = m_resources->item(row, kStatusColumn);
  status->setText(known ? vdbStageText(m_stages.value(id)) : tr("—"));
  status->setToolTip(known ? m_messages.value(id) : QString());
  if (auto *locate = qobject_cast<QPushButton *>(m_resources->cellWidget(row, kLocateColumn)))
    locate->setEnabled(m_assetIds.contains(id));
}

void VdbDownloadPage::updatePager() {
  m_pageLabel->setText(m_pageCount > 0 ? tr("第 %1/%2 页").arg(m_page).arg(m_pageCount)
                                       : tr("第 %1 页").arg(m_page));
  // 平台没给总数时，本页满了就认为还有下一页。
  m_next->setEnabled(m_page < m_pageCount || (m_pageCount == 0 && m_fullPage));
  m_previous->setEnabled(m_page > 1);
}

void VdbDownloadPage::updateEmptyState() {
  if (m_resources->rowCount() > 0) {
    m_content->setCurrentIndex(0);
    return;
  }
  m_content->setCurrentIndex(1);
  if (!property("vdbConnected").toBool())
    m_empty->setText(tr("尚未连接平台。请在上方连接设置中验证平台和本机代理。"));
  else if (!m_errorText.isEmpty())
    m_empty->setText(m_errorText);
  else if (m_permissionDenied)
    m_empty->setText(tr("平台未授权本期支持的数据集，请联系平台管理员。"));
  else
    m_empty->setText(tr("没有符合筛选条件的数据。请调整筛选条件后重试。"));
}

void VdbDownloadPage::updateBadge() {
  const auto selected = selectedResources();
  m_badge->setText(tr("已选 %1 项").arg(selected.size()));
  const bool projectOpen = property("vdbProjectOpen").toBool();
  const bool busy = property("vdbBusy").toBool();
  m_download->setEnabled(property("vdbConnected").toBool() && projectOpen && !busy && !selected.isEmpty());
  if (!projectOpen) m_download->setToolTip(tr("没有打开的工程"));
  else if (!property("vdbConnected").toBool()) m_download->setToolTip(tr("尚未连接平台"));
  else if (busy) m_download->setToolTip(tr("正在传输，请等待当前操作完成"));
  else if (selected.isEmpty()) m_download->setToolTip(tr("请先选择要下载的资源"));
  else m_download->setToolTip(QString());

  // 同一口井勾了两个井筒：提示两个井筒的数据会并列进入同一口井（设计 §5.3-5）。
  QHash<QString, QString> wells;
  bool mixedWellbores = false;
  for (const VdbResource &resource : selected) {
    if (!isWellbore(resource)) continue;
    const QString key = wellGroupKey(resource.bo);
    if (key.isEmpty()) continue;
    const auto previous = wells.constFind(key);
    if (previous != wells.cend() && previous.value() != resource.bo) mixedWellbores = true;
    wells.insert(key, resource.bo);
  }
  m_warning->setVisible(mixedWellbores);
}

} // namespace paleo::vdb
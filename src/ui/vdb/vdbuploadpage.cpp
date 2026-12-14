// 层：视图
#include "vdbuploadpage.h"

#include "../paleotheme.h"
#include "vdberrortext.h"
#include "vdbwidgets.h"

#include <QComboBox>
#include <QEvent>
#include <QGridLayout>
#include <QHeaderView>
#include <QHideEvent>
#include <QLabel>
#include <QProgressBar>
#include <QPushButton>
#include <QResizeEvent>
#include <QScrollArea>
#include <QSet>
#include <QShowEvent>
#include <QSignalBlocker>
#include <QStringList>
#include <QTimer>
#include <QTreeWidget>
#include <QVBoxLayout>

namespace paleo::vdb {
namespace {

constexpr int kStackedBelowWidth = 980; // 可用宽度不到这个数：数据集树和清单上下排（同下载页）
constexpr int kProgressDelayMs = 1000;  // 进度条超过 1 秒才显示

// 一期支持上传的五类，左栏按这个次序列。
constexpr const char *const kUploadDatasets[] = {"VDB_1", "VDB_3", "VDB_4", "VDB_16", "VDB_5"};

bool uploadDataset(const QString &typeCode) {
  for (const char *code : kUploadDatasets)
    if (typeCode == QLatin1String(code)) return true;
  return false;
}

} // namespace

VdbUploadPage::VdbUploadPage(QWidget *parent) : QWidget(parent) {
  setObjectName(QStringLiteral("vdbUploadPage"));
  m_confirm = vdbModalConfirm(this);
  auto *outer = new QVBoxLayout(this);
  const auto &tokens = PaleoTheme::tokens();
  outer->setContentsMargins(tokens.spacingMd, tokens.spacingMd, tokens.spacingMd, tokens.spacingMd);
  outer->setSpacing(tokens.spacingSm);
  outer->addWidget(buildHeader());
  m_grid = new QGridLayout;
  m_grid->setHorizontalSpacing(tokens.spacingMd);
  m_grid->setVerticalSpacing(tokens.spacingSm);
  outer->addLayout(m_grid, 1);
  m_datasetColumn = buildDatasetColumn();
  m_datasetColumn->setObjectName(QStringLiteral("vdbUploadDatasetColumn"));
  m_list = buildList();
  m_list->setObjectName(QStringLiteral("vdbUploadList"));
  relayout(true);

  auto *progressDelay = new QTimer(this);
  progressDelay->setObjectName(QStringLiteral("vdbUploadProgressDelay"));
  progressDelay->setSingleShot(true);
  progressDelay->setInterval(kProgressDelayMs);
  connect(progressDelay, &QTimer::timeout, this, [this] {
    if (property("vdbBusy").toBool()) m_progress->show();
  });
  setProperty("vdbConnected", false);
  setProperty("vdbProjectOpen", false);
  updateDatasetTree();
  updateReceivers();
  updateActions();
}

QWidget *VdbUploadPage::buildHeader() {
  auto *header = new QWidget(this);
  header->setObjectName(QStringLiteral("vdbUploadHeader"));
  m_headerLayout = new QGridLayout(header);
  auto *layout = m_headerLayout;
  layout->setContentsMargins(0, 0, 0, 0);
  layout->setHorizontalSpacing(PaleoTheme::tokens().spacingSm);
  layout->setVerticalSpacing(PaleoTheme::tokens().spacingXs);
  layout->addWidget(new QLabel(tr("接收软件"), header), 0, 0);
  m_receiverSoftware = new QComboBox(header);
  m_receiverSoftware->setObjectName(QStringLiteral("vdbReceiverSoftware"));
  m_receiverSoftware->addItem(tr("常规回传"), QString());
  layout->addWidget(m_receiverSoftware, 0, 1);
  m_receiversButton = new QPushButton(tr("接收人…"), header);
  m_receiversButton->setObjectName(QStringLiteral("vdbReceiversButton"));
  m_receiversLabel = new QLabel(header);
  m_receiversLabel->setObjectName(QStringLiteral("vdbReceiversLabel"));
  m_receiversLabel->setWordWrap(true);
  PaleoTheme::applyThemedStyleSheet(m_receiversLabel, [] { return PaleoTheme::mutedCaptionStyleSheet(); });
  // “接收人…”和它的说明摆在哪一行由 relayout 定：并排时接在接收软件后面，上下排时另起一行。
  connect(m_receiverSoftware, &QComboBox::currentIndexChanged, this, [this] {
    updateReceivers();
    updateActions();
  });
  // 页面自己不开对话框：接线层开，结果经 setReceivers 推回来。
  connect(m_receiversButton, &QPushButton::clicked, this, [this] { emit receiversRequested(m_receivers); });
  return header;
}

QWidget *VdbUploadPage::buildDatasetColumn() {
  auto *column = new QWidget(this);
  auto *layout = new QVBoxLayout(column);
  layout->setContentsMargins(0, 0, 0, 0);
  layout->setSpacing(PaleoTheme::tokens().spacingSm);
  auto *title = new QLabel(tr("可上传的数据"), column);
  title->setFont(PaleoTheme::bodyFont(PaleoTheme::tokens().titlePt));
  layout->addWidget(title);
  m_datasets = new QTreeWidget(column);
  m_datasets->setObjectName(QStringLiteral("vdbUploadDatasets"));
  m_datasets->setHeaderLabels({tr("数据集"), tr("可上传")});
  m_datasets->setRootIsDecorated(false);
  m_datasets->header()->setStretchLastSection(false);
  m_datasets->header()->setSectionResizeMode(0, QHeaderView::Stretch);
  m_datasets->header()->setSectionResizeMode(1, QHeaderView::Fixed);
  m_datasets->header()->resizeSection(1, 72);
  layout->addWidget(m_datasets, 1);
  return column;
}

void VdbUploadPage::showEvent(QShowEvent *event) {
  QWidget::showEvent(event);
  // 可用宽度看外层滚动区的可视宽度，没有就看页面栈的宽度（同下载页：并排时页面自己的最小宽度够宽，
  // 只看自身宽度不会上下排；藏着的页留着上一次的宽度，刚显示时按它判会先并排摆一次）。
  if (!m_scrollHost)
    for (QWidget *ancestor = parentWidget(); ancestor; ancestor = ancestor->parentWidget())
      if (auto *scroll = qobject_cast<QScrollArea *>(ancestor)) {
        m_scrollHost = scroll->viewport();
        m_scrollHost->installEventFilter(this);
        break;
      }
  reflow();
}

// 藏起来之前回到上下排：切到这一页时外层先按它现有的最小尺寸把窗口摆好，之后才轮到 showEvent——带着并排时
// 的最小宽度进来，窗口会先被撑宽一次，缩不回去。
void VdbUploadPage::hideEvent(QHideEvent *event) {
  QWidget::hideEvent(event);
  if (!m_stacked) relayout(true);
}

void VdbUploadPage::resizeEvent(QResizeEvent *event) {
  QWidget::resizeEvent(event);
  reflow();
}

bool VdbUploadPage::eventFilter(QObject *watched, QEvent *event) {
  if (watched == m_scrollHost && event->type() == QEvent::Resize) reflow();
  return QWidget::eventFilter(watched, event);
}

void VdbUploadPage::reflow() {
  const bool stacked = vdbAvailableWidth(this, m_scrollHost) < kStackedBelowWidth;
  if (stacked == m_stacked) return;
  relayout(stacked);
}

// 窄停靠栏只给三百多像素宽，扣掉边距只剩二百多：这时数据集树、清单上下排，页头的“接收人…”另起一行，
// 表单一项一行；可用宽度够了（中央页签）恢复并排（同下载页，设计 §5.2）。
void VdbUploadPage::relayout(bool stacked) {
  m_stacked = stacked;
  m_headerLayout->addWidget(m_receiversButton, stacked ? 1 : 0, stacked ? 1 : 2);
  m_headerLayout->addWidget(m_receiversLabel, stacked ? 1 : 0, stacked ? 2 : 3);
  m_headerLayout->setColumnStretch(stacked ? 2 : 3, 1);
  m_headerLayout->setColumnStretch(stacked ? 3 : 2, 0);

  // 并排时一行三项，“应用到选中行”接在第二行末；上下排时一项一行，按钮单独一行靠右。
  const int perRow = stacked ? 1 : 3;
  for (int i = 0; i < m_formLabels.size(); ++i) {
    const int row = i / perRow, column = i % perRow;
    m_form->addWidget(m_formLabels.at(i), row, column * 2);
    m_form->addWidget(m_formWidgets.at(i), row, column * 2 + 1);
  }
  m_form->addWidget(m_apply, stacked ? int(m_formLabels.size()) : 1, stacked ? 0 : 4, 1, stacked ? 2 : 4,
                    Qt::AlignRight | Qt::AlignVCenter);
  for (int column = 1; column < 6; column += 2) // 输入框所在列吃余量；上下排时只有第 1 列有输入框
    m_form->setColumnStretch(column, !stacked || column == 1 ? 1 : 0);

  m_grid->removeWidget(m_datasetColumn);
  m_grid->removeWidget(m_list);
  for (int row = 0; row < 2; ++row) m_grid->setRowStretch(row, 0);
  for (int column = 0; column < 2; ++column) m_grid->setColumnStretch(column, 0);
  if (stacked) {
    m_grid->addWidget(m_datasetColumn, 0, 0);
    m_grid->addWidget(m_list, 1, 0);
    m_grid->setColumnStretch(0, 1);
    m_grid->setColumnMinimumWidth(0, 0);
    m_grid->setRowStretch(1, 1); // 余下的高度给清单
  } else {
    m_grid->addWidget(m_datasetColumn, 0, 0);
    m_grid->addWidget(m_list, 0, 1);
    m_grid->setColumnStretch(0, 1);
    m_grid->setColumnStretch(1, 3);
    m_grid->setColumnMinimumWidth(0, 200); // 数据集树只需要放下两列，余量给清单——清单是操作面，占大头
  }
  m_grid->invalidate();
  // 页头、清单里挪了控件、页面这层也变了：各块自己那层布局缓存着最小尺寸，得先作废；再让每一块告诉外层
  // 自己变了——外层只认这一声，少了哪一声都会按旧的缓存摆窗口（切到这一页时它先于 showEvent 摆）。
  for (QLayout *block : QList<QLayout *>{m_headerLayout, m_list->layout(), layout()}) {
    if (!block) continue;
    block->invalidate();
    block->parentWidget()->updateGeometry();
  }
}

void VdbUploadPage::setCatalog(const VdbCatalogSnapshot &snapshot) {
  m_datasetNames.clear();
  m_authorized.clear();
  for (const VdbDataset &dataset : snapshot.uploadDatasets) {
    if (dataset.typeCode.isEmpty()) continue;
    if (!dataset.typeName.isEmpty()) m_datasetNames.insert(dataset.typeCode, dataset.typeName);
    if (!m_authorized.contains(dataset.typeCode)) m_authorized.append(dataset.typeCode);
  }
  m_directDeliveryError = snapshot.directDeliveryError;
  {
    const QSignalBlocker blocker(m_receiverSoftware);
    const QString previous = m_receiverSoftware->currentData().toString();
    m_receiverSoftware->clear();
    m_receiverSoftware->addItem(tr("常规回传"), QString());
    for (const VdbChoice &choice : snapshot.relatedSoftware) {
      const QString name = choice.name.isEmpty() ? choice.code : choice.name;
      if (name.isEmpty() || m_receiverSoftware->findData(choice.id) >= 0) continue;
      m_receiverSoftware->addItem(name, choice.id);
    }
    const int index = m_receiverSoftware->findData(previous);
    m_receiverSoftware->setCurrentIndex(index >= 0 ? index : 0);
  }
  // 平台没给名单：下拉框上写明原因，只留常规回传。换了平台，之前选的接收人不作数。
  m_receiverSoftware->setToolTip(m_directDeliveryError.has() ? vdbErrorText(m_directDeliveryError) : QString());
  m_receivers.clear();
  updateDatasetTree();
  updateReceivers();
  updateActions();
}

// 左栏：五类各一行，写着当前工程能传的条数；传不了的原因、没授权、没连接、没工程都写在行的提示里。
// 平台上传目录里另有、本期不支持的数据集排在后面，置灰。
void VdbUploadPage::updateDatasetTree() {
  const bool connected = property("vdbConnected").toBool();
  const bool projectOpen = property("vdbProjectOpen").toBool();
  QHash<QString, int> able, unable;
  QHash<QString, QStringList> reasons;
  for (const VdbUploadable &row : m_uploadable) {
    if (row.available) {
      ++able[row.dataset];
    } else {
      ++unable[row.dataset];
      if (!reasons[row.dataset].contains(row.reason)) reasons[row.dataset].append(row.reason);
    }
  }
  const QSignalBlocker blocker(m_datasets);
  m_datasets->clear();
  for (const char *code : kUploadDatasets) {
    const QString type = QString::fromLatin1(code);
    auto *item = new QTreeWidgetItem(m_datasets);
    item->setText(0, m_datasetNames.value(type, vdbUploadDatasetName(type)));
    item->setText(1, QString::number(able.value(type)));
    item->setData(0, Qt::UserRole, type);
    QStringList tips;
    if (!connected) tips << tr("尚未连接平台");
    else if (!m_authorized.contains(type)) tips << tr("平台未授权上传");
    if (!projectOpen) tips << tr("没有打开的工程");
    else if (!m_uploadableError.isEmpty()) tips << m_uploadableError;
    tips += reasons.value(type);
    const QString tip = tips.join(QLatin1Char('\n'));
    item->setToolTip(0, tip);
    item->setToolTip(1, tip);
    item->setDisabled(!connected || !m_authorized.contains(type));
  }
  for (auto it = m_datasetNames.cbegin(); it != m_datasetNames.cend(); ++it) {
    if (uploadDataset(it.key())) continue;
    auto *item = new QTreeWidgetItem(m_datasets);
    item->setText(0, it.value());
    item->setData(0, Qt::UserRole, it.key());
    item->setToolTip(0, tr("本期暂不支持"));
    item->setDisabled(true);
  }
}

void VdbUploadPage::setUploadable(const QVector<VdbUploadable> &uploadable, const QString &error) {
  m_uploadable = uploadable;
  m_uploadableError = error;
  updateDatasetTree();
  updateActions();
}

void VdbUploadPage::updateReceivers() {
  const bool direct = !receiverSoftware().isEmpty();
  const bool busy = property("vdbBusy").toBool();
  m_receiversButton->setEnabled(direct && !busy);
  m_receiversButton->setToolTip(!direct
                                    ? tr("只有直发给目标软件才需要选接收人")
                                    : (busy ? tr("正在传输，请等待当前这一趟结束") : QString()));
  // 常规回传不带接收人：标签藏起来，提交时也不把之前选过的带出去。
  const QString text = direct && !m_receivers.isEmpty() ? tr("接收人：%1").arg(m_receivers.join(tr("、"))) : QString();
  m_receiversLabel->setText(text);
}

void VdbUploadPage::setReceivers(const QStringList &userNames) {
  m_receivers = userNames;
  updateReceivers();
  updateActions();
}

void VdbUploadPage::setConnected(bool connected) {
  setProperty("vdbConnected", connected);
  updateDatasetTree();
  updateActions();
}

void VdbUploadPage::setProjectOpen(bool open) {
  setProperty("vdbProjectOpen", open);
  if (!open) { // 上一个工程的清单和说明都不留
    clearItems();
    m_summary->clear();
  }
  updateDatasetTree();
  updateActions();
}

void VdbUploadPage::setBusy(bool busy) {
  setProperty("vdbBusy", busy);
  auto *delay = findChild<QTimer *>("vdbUploadProgressDelay");
  if (!busy) {
    m_progress->hide();
    if (delay) delay->stop();
  } else if (delay) {
    delay->start();
  }
  updateReceivers();
  updateActions();
}

void VdbUploadPage::setConfirm(const VdbConfirm &confirm) { m_confirm = confirm; }

void VdbUploadPage::setTransfers(const QVector<VdbTransferRecord> &records) {
  m_records.clear();
  for (const VdbTransferRecord &record : records)
    if (record.direction == VdbDirection::Upload && !record.wellId.isEmpty() && !record.typeCode.isEmpty())
      m_records.insert(recordKey(record.wellId, record.typeCode, record.versionId), record);
  rebuildRows();
  updateActions();
}

// 一趟结束：清单清空（再提交一次就是另一批资源号，要重来请去传输记录里重试），留一句结果。
void VdbUploadPage::finishRun(const QVector<VdbUploadResult> &results) {
  int succeeded = 0, failed = 0, review = 0, waiting = 0;
  for (const VdbUploadResult &result : results) {
    switch (result.outcome) {
    case VdbUploadOutcome::Succeeded: ++succeeded; break;
    case VdbUploadOutcome::Failed: ++failed; break;
    case VdbUploadOutcome::NeedsReview: ++review; break;
    case VdbUploadOutcome::AwaitingResult: ++waiting; break;
    case VdbUploadOutcome::Cancelled: break;
    }
  }
  QStringList parts;
  if (succeeded) parts << tr("已上传 %1 项").arg(succeeded);
  if (failed) parts << tr("失败 %1 项").arg(failed);
  if (review) parts << tr("%1 项待核对").arg(review);
  if (waiting) parts << tr("%1 项平台已受理、结果待查询").arg(waiting);
  QString summary = parts.isEmpty() ? tr("这一趟没有上传任何数据。") : parts.join(tr("，")) + tr("。");
  if (failed || review || waiting) summary += tr("清单已清空；没完成的在“传输记录”里重试或核对。");
  clearItems();
  m_summary->setText(summary);
  updateActions();
}

// 点“提交”先问一次（设计 §14 U6）：条数、数据集分布、接收方式。上传不可撤回。
void VdbUploadPage::confirmAndSubmit() {
  const QString software = receiverSoftware();
  QHash<QString, int> counts;
  QStringList order, others; // 一期支持的五类按左栏的次序排，其余排在后面
  for (const VdbUploadEntry &item : m_items) {
    if (++counts[item.dataset] == 1 && !uploadDataset(item.dataset)) others.append(item.dataset);
  }
  for (const char *code : kUploadDatasets)
    if (counts.contains(QLatin1String(code))) order.append(QLatin1String(code));
  others.sort();
  order += others;
  QStringList distribution;
  for (const QString &code : order)
    distribution << tr("%1 %2").arg(vdbUploadDatasetName(code)).arg(counts.value(code));
  QString text = tr("将上传 %1 项：%2。").arg(m_items.size()).arg(distribution.join(tr("、")));
  text += QLatin1Char('\n');
  text += software.isEmpty() ? tr("接收方式：常规回传。")
                             : tr("接收方式：直发给 %1，接收人：%2。")
                                   .arg(m_receiverSoftware->currentText(), m_receivers.join(tr("、")));
  text += QLatin1Char('\n') + tr("上传之后不能撤回。");
  if (!m_confirm || !m_confirm(tr("确认上传到 VDB"), text)) return;
  emit uploadRequested(m_items, software, software.isEmpty() ? QStringList() : m_receivers);
}

QVector<VdbUploadEntry> VdbUploadPage::items() const { return m_items; }
QString VdbUploadPage::receiverSoftware() const { return m_receiverSoftware->currentData().toString(); }
QStringList VdbUploadPage::receivers() const { return m_receivers; }

QString VdbUploadPage::recordKey(const QString &wellId, const QString &dataset, const QString &versionId) {
  return wellId + QLatin1Char('|') + dataset + QLatin1Char('|') + versionId;
}

bool VdbUploadPage::isStratification(const VdbUploadEntry &item) { return item.dataset == QLatin1String("VDB_3"); }

} // namespace paleo::vdb

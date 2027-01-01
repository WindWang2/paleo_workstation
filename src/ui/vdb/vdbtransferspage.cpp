// 层：视图
#include "vdbtransferspage.h"
#include "../common/layouthelpers.h"

#include "../paleotheme.h"
#include "vdberrortext.h"

#include <QAbstractItemView>
#include <QComboBox>
#include <QDateTime>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QPushButton>
#include <QSignalBlocker>
#include <QStackedWidget>
#include <QTableWidget>
#include <QVBoxLayout>

#include <algorithm>
#include <functional>

namespace paleo::vdb {
namespace {

constexpr int kTime = 0, kDirection = 1, kName = 2, kDataset = 3;
constexpr int kObject = 4, kStage = 5, kError = 6, kAction = 7;

QDateTime moment(const VdbTransferRecord &record) {
  return record.updated.isValid() ? record.updated : record.created;
}

// 一行的状态摘要：没变就不重画（传输途中记录一条一条地更新，整表重画会让别的行也跟着重建按钮）。
QString signature(const VdbTransferRecord &record, bool inFlight) {
  return QStringList{record.id, QString::number(int(record.direction)), QString::number(int(record.stage)),
                     inFlight ? QStringLiteral("1") : QString(), record.errorType, record.errorText,
                     record.objectName, record.wellbore, record.resourceName,
                     QString::number(moment(record).toMSecsSinceEpoch())}
      .join(QLatin1Char('|'));
}

// 阶段格的文字色：失败红、待复核橙、成功绿，都配着文字（DESIGN.md Colors）。其余用正文色。
PaleoTheme::ItemTextColor colourOf(VdbTransferStage stage) {
  switch (stage) {
  case VdbTransferStage::Failed: return PaleoTheme::ItemTextColor::Error;
  case VdbTransferStage::NeedsReview: return PaleoTheme::ItemTextColor::Warning;
  case VdbTransferStage::Imported:
  case VdbTransferStage::UploadSucceeded: return PaleoTheme::ItemTextColor::Success;
  default: return PaleoTheme::ItemTextColor::Normal;
  }
}

} // namespace

VdbTransferRecordsPage::VdbTransferRecordsPage(QWidget *parent) : QWidget(parent) {
  setObjectName(QStringLiteral("vdbRecordsPage"));
  m_confirm = vdbModalConfirm(this);
  auto *outer = new QVBoxLayout(this);
  const auto &tokens = PaleoTheme::tokens();
  outer->setContentsMargins(tokens.spacingMd, tokens.spacingMd, tokens.spacingMd, tokens.spacingMd);
  outer->setSpacing(tokens.spacingSm);

  auto *filters = new QHBoxLayout;
  filters->setSpacing(tokens.spacingSm);
  filters->addWidget(new QLabel(tr("方向"), this));
  m_direction = new QComboBox(this);
  m_direction->setObjectName(QStringLiteral("vdbRecordsDirection"));
  m_direction->addItem(tr("全部"));
  m_direction->addItem(tr("下载"));
  m_direction->addItem(tr("上传"));
  filters->addWidget(m_direction);
  filters->addStretch(1);
  outer->addLayout(filters);

  m_content = new QStackedWidget(this);
  m_table = new QTableWidget(m_content);
  m_table->setObjectName(QStringLiteral("vdbTransferTable"));
  m_table->setColumnCount(8);
  m_table->setHorizontalHeaderLabels({tr("时间"), tr("方向"), tr("数据名称"), tr("数据集"), tr("对象"),
                                      tr("阶段"), tr("错误"), tr("操作")});
  m_table->setSelectionBehavior(QAbstractItemView::SelectRows);
  m_table->setSelectionMode(QAbstractItemView::ExtendedSelection);
  m_table->setEditTriggers(QAbstractItemView::NoEditTriggers);
  m_table->verticalHeader()->hide();
  auto *header = m_table->horizontalHeader();
  header->setMinimumSectionSize(44);
  header->setStretchLastSection(false);
  header->setSectionResizeMode(QHeaderView::Interactive);
  header->setSectionResizeMode(kName, QHeaderView::Stretch);
  header->resizeSection(kTime, 136);
  header->resizeSection(kDirection, 56);
  header->resizeSection(kDataset, 76);
  header->resizeSection(kObject, 120);
  header->resizeSection(kStage, 88);
  header->resizeSection(kError, 200);
  header->resizeSection(kAction, 96);
  m_content->addWidget(m_table);

  auto *emptyPage = new QWidget(m_content);
  auto *emptyLayout = new QVBoxLayout(emptyPage);
  m_empty = new QLabel(emptyPage);
  m_empty->setObjectName(QStringLiteral("vdbRecordsEmptyState"));
  m_empty->setAlignment(Qt::AlignCenter);
  m_empty->setWordWrap(true);
  PaleoTheme::styleMutedCaption(m_empty);
  emptyLayout->addStretch(1);
  // 不给对齐标志：带对齐的条目只拿 sizeHint 的高度（一行），窄下来折出的行会被裁。上下居中交给两段弹力，
  // 左右居中是标签自己的对齐。
  emptyLayout->addWidget(m_empty);
  emptyLayout->addStretch(1);
  m_content->addWidget(emptyPage);
  outer->addWidget(m_content, 1);

  connect(m_direction, &QComboBox::currentIndexChanged, this, [this] { reload(); });
  setProjectOpen(false);
}

VdbTransferRecordsPage::Action VdbTransferRecordsPage::actionOf(const VdbTransferRecord &record,
                                                               bool inFlight) {
  if (inFlight) return Action::Cancel;
  if (record.direction != VdbDirection::Upload) return Action::None;
  switch (record.stage) {
  case VdbTransferStage::NeedsReview: return Action::Review;
  case VdbTransferStage::Submitting:
  case VdbTransferStage::ConvertingUpload: return Action::Requery;
  case VdbTransferStage::UploadSucceeded: return Action::None;
  default: return Action::Retry;
  }
}

void VdbTransferRecordsPage::setTransfers(const QVector<VdbTransferRecord> &records,
                                          const QStringList &inFlight) {
  m_records = records;
  m_inFlight = QSet<QString>(inFlight.cbegin(), inFlight.cend());
  reload();
}

void VdbTransferRecordsPage::setProjectOpen(bool open) {
  setProperty("vdbProjectOpen", open);
  reload();
}

void VdbTransferRecordsPage::setConfirm(const VdbConfirm &confirm) { m_confirm = confirm; }

// 新的在前。筛选只影响显示，不影响记录本身。
QVector<VdbTransferRecord> VdbTransferRecordsPage::visibleRecords() const {
  QVector<VdbTransferRecord> out;
  const int filter = m_direction->currentIndex(); // 0 全部、1 下载、2 上传
  for (const VdbTransferRecord &record : m_records) {
    if (filter == 1 && record.direction != VdbDirection::Download) continue;
    if (filter == 2 && record.direction != VdbDirection::Upload) continue;
    out.append(record);
  }
  std::stable_sort(out.begin(), out.end(), [](const VdbTransferRecord &a, const VdbTransferRecord &b) {
    return moment(a) > moment(b);
  });
  return out;
}

void VdbTransferRecordsPage::reload() {
  const QVector<VdbTransferRecord> rows = visibleRecords();
  QStringList ids;
  for (const VdbTransferRecord &record : rows) ids.append(record.id);
  const QSignalBlocker blocker(m_table);
  // 空态的文字每次都写：刚建好、一直没有记录时行列表前后都是空的，会走下面「行没变」那条近路，写不到。
  m_empty->setText(property("vdbProjectOpen").toBool()
                       ? tr("还没有传输记录。下载或上传之后，这里会逐条列出。")
                       : tr("没有打开的工程。"));
  // 空态切换先于「行没变」近路：初始即空（构造/无工程）时也要显示空态页。
  m_content->setCurrentIndex(rows.isEmpty() ? 1 : 0);
  if (ids == m_ids) { // 行没变：只重画状态变了的行
    for (int row = 0; row < rows.size(); ++row) {
      const bool inFlight = m_inFlight.contains(rows.at(row).id);
      const QString state = signature(rows.at(row), inFlight);
      if (state != m_signatures.value(row)) fillRow(row, rows.at(row), inFlight);
      m_signatures[row] = state;
    }
    return;
  }
  m_ids = ids;
  m_signatures.clear();
  m_table->setRowCount(0); // 连各行“操作”格里的按钮一起清掉
  m_table->setRowCount(int(rows.size()));
  for (int row = 0; row < rows.size(); ++row) {
    const bool inFlight = m_inFlight.contains(rows.at(row).id);
    fillRow(row, rows.at(row), inFlight);
    m_signatures.append(signature(rows.at(row), inFlight));
  }
}

void VdbTransferRecordsPage::fillRow(int row, const VdbTransferRecord &record, bool inFlight) {
  const bool fresh = !m_table->item(row, kTime);
  if (fresh) // 新行：先把各格建齐，下面只取不再建（重复建会把写好的文字冲掉）
    for (int column = 0; column < kAction; ++column) m_table->setItem(row, column, new QTableWidgetItem);
  const auto cell = [this, row](int column) { return m_table->item(row, column); };
  cell(kTime)->setText(moment(record).toLocalTime().toString(QStringLiteral("yyyy-MM-dd HH:mm")));
  cell(kTime)->setData(Qt::UserRole, record.id);
  cell(kDirection)->setText(record.direction == VdbDirection::Upload ? tr("上传") : tr("下载"));
  cell(kName)->setText(record.resourceName);
  cell(kDataset)->setText(record.typeCode);
  cell(kObject)->setText(record.objectName.isEmpty() ? record.resourceName : record.objectName);
  cell(kObject)->setToolTip(record.wellbore.isEmpty() || record.wellbore == record.objectName
                                ? QString()
                                : tr("井筒：%1").arg(record.wellbore));
  cell(kStage)->setText(vdbStageText(record.stage));
  cell(kStage)->setToolTip(record.errorText);
  PaleoTheme::setItemTextColor(cell(kStage), colourOf(record.stage));
  // “待复核”这一行要用户在两个按钮里选一个：错误格里先用中文写明出了什么事，引擎的英文原文挪到悬浮
  // 提示里（设计 §8 要的“原文”还在）。其余的行照旧显示原文。
  const bool review = record.stage == VdbTransferStage::NeedsReview;
  cell(kError)->setText(review ? vdbErrorText({VdbErrorKind::SubmissionUnknown, record.errorText})
                               : record.errorText);
  QString tip = record.errorType.isEmpty() ? QString() : tr("错误类型：%1").arg(record.errorType);
  if (review && !record.errorText.isEmpty())
    tip += (tip.isEmpty() ? QString() : QStringLiteral("\n")) + record.errorText;
  cell(kError)->setToolTip(tip);
  if (fresh) m_table->setRowHeight(row, PaleoTheme::tableRowHeight(PaleoTheme::currentDensity()));
  fillActions(row, record.id, actionOf(record, inFlight));
}

void VdbTransferRecordsPage::fillActions(int row, const QString &transferId, Action action) {
  m_table->removeCellWidget(row, kAction);
  if (action == Action::None) return;
  auto *cell = new QWidget(m_table);
  auto *layout = new QHBoxLayout(cell);
  const auto &tokens = PaleoTheme::tokens();
  layout->setContentsMargins(tokens.spacingXs, 0, tokens.spacingXs, 0);
  layout->setSpacing(tokens.spacingXs);
  layout->setAlignment(Qt::AlignVCenter);
  const auto add = [cell, layout, this](const QString &text, const std::function<void()> &slot) {
    auto *button = new QPushButton(text, cell);
    button->setAutoDefault(false);
    button->setDefault(false);
    paleo::ui::compactButton(button);
    connect(button, &QPushButton::clicked, this, [slot] { slot(); });
    layout->addWidget(button);
  };
  switch (action) {
  case Action::None: break;
  case Action::Cancel: add(tr("取消"), [this, transferId] { emit cancelRequested(transferId); }); break;
  case Action::Retry: add(tr("重试"), [this, transferId] { emit retryRequested(transferId); }); break;
  case Action::Requery:
    add(tr("重新查询"), [this, transferId] { emit retryRequested(transferId); });
    break;
  case Action::Review:
    add(tr("确认平台未收到，重新提交"), [this, transferId] { confirmReview(transferId, false); });
    add(tr("确认平台已收到，标记完成"), [this, transferId] { confirmReview(transferId, true); });
    break;
  }
  layout->addStretch(1);
  m_table->setCellWidget(row, kAction, cell);
  if (action != Action::Review) return;
  // 两个核对按钮是这一列里最宽的一格。格子比内容窄时布局会把两个按钮都压扁、末字被切掉：列放不下就加宽
  // （只加不减）。按这一格的真实尺寸量——换字体、换语言、系统大字号都对，写死一个数不行。画网格线时
  // 格子比列窄 1 像素，算进去。
  const int needed = cell->sizeHint().width() + (m_table->showGrid() ? 1 : 0);
  auto *header = m_table->horizontalHeader();
  if (header->sectionSize(kAction) < needed) header->resizeSection(kAction, needed);
}

// 两个核对按钮都先确认（设计 §5.5）：选错了要么平台上多一份，要么把没收到的那份记成成功。
void VdbTransferRecordsPage::confirmReview(const QString &transferId, bool platformReceived) {
  const QString title = platformReceived ? tr("确认平台已收到这条数据？") : tr("确认平台没有收到这条数据？");
  const QString text = platformReceived
                           ? tr("确认之后这条记录记为上传成功，本地的暂存文件会清掉。请先在平台侧核对。")
                           : tr("确认之后沿用原来的资源号和文件号重新提交。平台上如果其实已经有这一份，"
                                "会出现重复，请先在平台侧核对。");
  if (!m_confirm || !m_confirm(title, text)) return;
  emit reviewRequested(transferId, platformReceived);
}

} // namespace paleo::vdb

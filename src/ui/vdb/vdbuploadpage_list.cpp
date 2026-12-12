// 层：视图
#include "vdbuploadpage.h"

#include "../paleotheme.h"
#include "vdberrortext.h"
#include "vdbwidgets.h"

#include <QAbstractItemView>
#include <QComboBox>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QItemSelectionModel>
#include <QLabel>
#include <QLineEdit>
#include <QProgressBar>
#include <QPushButton>
#include <QSignalBlocker>
#include <QStackedWidget>
#include <QTableWidget>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <functional>

namespace paleo::vdb {
namespace {

constexpr int kName = 0, kDataset = 1, kObjectName = 2, kWellbore = 3, kWorkArea = 4, kSize = 5, kStatus = 6;

QString objectNameOf(const VdbUploadEntry &item) {
  return item.objectName.trimmed().isEmpty() ? item.wellName : item.objectName.trimmed();
}

QString wellboreOf(const VdbUploadEntry &item) {
  return item.wellboreName.trimmed().isEmpty() ? item.wellName : item.wellboreName.trimmed();
}

// 测井有原件大小；其余数据集的文件在传输线程里才生成，事先没有（写一个破折号）。
QString sizeText(qint64 bytes) {
  if (bytes <= 0) return QStringLiteral("—");
  if (bytes < 1024 * 1024) return QStringLiteral("%1 KB").arg(QString::number(bytes / 1024.0, 'f', 1));
  return QStringLiteral("%1 MB").arg(QString::number(bytes / (1024.0 * 1024.0), 'f', 1));
}

double number(const QString &text) {
  bool ok = false;
  const double value = text.trimmed().toDouble(&ok);
  return ok && std::isfinite(value) ? value : qQNaN();
}

PaleoTheme::ItemTextColor colourOf(VdbTransferStage stage) {
  switch (stage) {
  case VdbTransferStage::Failed: return PaleoTheme::ItemTextColor::Error;
  case VdbTransferStage::NeedsReview: return PaleoTheme::ItemTextColor::Warning;
  default: return PaleoTheme::ItemTextColor::Normal;
  }
}

} // namespace

QWidget *VdbUploadPage::buildList() {
  auto *list = new QWidget(this);
  auto *layout = new QVBoxLayout(list);
  layout->setContentsMargins(0, 0, 0, 0);
  layout->setSpacing(PaleoTheme::tokens().spacingSm);

  auto *heading = new QHBoxLayout;
  heading->setSpacing(PaleoTheme::tokens().spacingSm);
  auto *title = new QLabel(tr("待上传清单"), list);
  title->setFont(PaleoTheme::bodyFont(PaleoTheme::tokens().titlePt));
  heading->addWidget(title);
  m_badge = new QLabel(list); // “共 n 项”跟着标题走：操作条只放按钮，窄停靠栏里一行放得下
  m_badge->setObjectName(QStringLiteral("vdbUploadBadge"));
  m_badge->setAlignment(Qt::AlignCenter);
  PaleoTheme::applyThemedStyleSheet(m_badge, [] {
    return PaleoTheme::capsuleStyleSheet(PaleoTheme::CapsuleKind::Neutral);
  });
  heading->addWidget(m_badge);
  heading->addStretch(1);
  m_add = new QPushButton(tr("从项目添加"), list);
  m_add->setObjectName(QStringLiteral("vdbAddButton"));
  heading->addWidget(m_add);
  layout->addLayout(heading);

  m_content = new QStackedWidget(list);
  m_content->setObjectName(QStringLiteral("vdbUploadContent"));
  m_table = new QTableWidget(m_content);
  m_table->setObjectName(QStringLiteral("vdbUploadTable"));
  m_table->setColumnCount(7);
  m_table->setHorizontalHeaderLabels({tr("数据名称"), tr("数据集"), tr("对象名称"), tr("井筒名"), tr("工区"),
                                      tr("大小"), tr("状态")});
  m_table->setSelectionBehavior(QAbstractItemView::SelectRows);
  m_table->setSelectionMode(QAbstractItemView::ExtendedSelection);
  m_table->setEditTriggers(QAbstractItemView::NoEditTriggers);
  m_table->verticalHeader()->hide();
  auto *header = m_table->horizontalHeader();
  header->setStretchLastSection(false);
  header->setSectionResizeMode(QHeaderView::Interactive);
  header->setSectionResizeMode(kName, QHeaderView::Stretch);
  header->resizeSection(kDataset, 72);
  header->resizeSection(kObjectName, 130);
  header->resizeSection(kWellbore, 130);
  header->resizeSection(kWorkArea, 110);
  header->resizeSection(kSize, 80);
  header->resizeSection(kStatus, 110);
  m_content->addWidget(m_table);

  auto *emptyPage = new QWidget(m_content);
  auto *emptyLayout = new QVBoxLayout(emptyPage);
  m_empty = new QLabel(emptyPage);
  m_empty->setObjectName(QStringLiteral("vdbUploadEmptyState"));
  m_empty->setAlignment(Qt::AlignCenter);
  m_empty->setWordWrap(true);
  PaleoTheme::applyThemedStyleSheet(m_empty, [] { return PaleoTheme::mutedCaptionStyleSheet(); });
  emptyLayout->addStretch(1);
  emptyLayout->addWidget(m_empty); // 不给对齐标志（同传输记录页）：带对齐的条目只拿一行的高度，折出来的行会被裁
  emptyLayout->addStretch(1);
  m_content->addWidget(emptyPage);
  layout->addWidget(m_content, 1);

  // 补填与修改：选中一行时表单里是它的值，改完点“应用到选中行”（回车也一样）；选了多行时空着的项不动。
  // 各项摆在哪一格由 relayout 按宽度定。
  m_form = new QGridLayout;
  m_form->setHorizontalSpacing(PaleoTheme::tokens().spacingSm);
  m_form->setVerticalSpacing(PaleoTheme::tokens().spacingXs);
  m_objectName = new QLineEdit(list);
  m_objectName->setObjectName(QStringLiteral("vdbObjectName"));
  m_wellbore = new QLineEdit(list);
  m_wellbore->setObjectName(QStringLiteral("vdbWellboreName"));
  m_workArea = new QLineEdit(list);
  m_workArea->setObjectName(QStringLiteral("vdbWorkArea"));
  m_bottomMd = new QLineEdit(list);
  m_bottomMd->setObjectName(QStringLiteral("vdbBottomMd"));
  m_strataLevel = new QComboBox(list);
  m_strataLevel->setObjectName(QStringLiteral("vdbStrataLevel"));
  m_strataLevel->addItem(tr("不改"));
  for (const char *level : {QT_TRANSLATE_NOOP("paleo::vdb::VdbUploadPage", "界"),
                            QT_TRANSLATE_NOOP("paleo::vdb::VdbUploadPage", "系"),
                            QT_TRANSLATE_NOOP("paleo::vdb::VdbUploadPage", "统"),
                            QT_TRANSLATE_NOOP("paleo::vdb::VdbUploadPage", "组"),
                            QT_TRANSLATE_NOOP("paleo::vdb::VdbUploadPage", "段"),
                            QT_TRANSLATE_NOOP("paleo::vdb::VdbUploadPage", "亚段")})
    m_strataLevel->addItem(tr(level));
  m_apply = new QPushButton(tr("应用到选中行"), list);
  m_apply->setObjectName(QStringLiteral("vdbApplyButton"));
  const auto field = [&](const QString &label, QWidget *widget) {
    m_formLabels << new QLabel(label, list);
    m_formWidgets << widget;
  };
  field(tr("对象名称"), m_objectName);
  field(tr("井筒名"), m_wellbore);
  field(tr("工区"), m_workArea);
  field(tr("层底 MD"), m_bottomMd);
  field(tr("地层级别"), m_strataLevel);
  for (QLineEdit *edit : {m_objectName, m_wellbore, m_workArea, m_bottomMd})
    connect(edit, &QLineEdit::returnPressed, this, &VdbUploadPage::applyForm);
  layout->addLayout(m_form);

  m_blocker = new QLabel(list); // 没补齐的必填项、进不了清单的条目：表单级的错误写在页面里（设计 §5.7）
  m_blocker->setObjectName(QStringLiteral("vdbUploadBlocker"));
  m_blocker->setWordWrap(true);
  PaleoTheme::applyThemedStyleSheet(m_blocker, [] {
    return PaleoTheme::metricStyleSheet(QStringLiteral("QLabel { color: %1; }"))
        .arg(PaleoTheme::tokens().errorText.name().toUpper());
  });
  m_summary = new QLabel(list); // 上一趟的结果
  m_summary->setObjectName(QStringLiteral("vdbUploadSummary"));
  m_summary->setWordWrap(true);
  PaleoTheme::applyThemedStyleSheet(m_summary, [] { return PaleoTheme::mutedCaptionStyleSheet(); });
  layout->addWidget(m_blocker);
  layout->addWidget(m_summary);

  m_progress = new QProgressBar(list);
  m_progress->setObjectName(QStringLiteral("vdbUploadProgress"));
  m_progress->setRange(0, 0);
  m_progress->setTextVisible(false);
  m_progress->hide();
  layout->addWidget(m_progress);

  auto *actions = new QHBoxLayout;
  actions->setSpacing(PaleoTheme::tokens().spacingSm);
  m_remove = new QPushButton(tr("移除选中"), list);
  m_remove->setObjectName(QStringLiteral("vdbRemoveButton"));
  m_preview = new QPushButton(tr("预览文件"), list);
  m_preview->setObjectName(QStringLiteral("vdbPreviewButton"));
  m_submit = new QPushButton(tr("提交"), list);
  m_submit->setObjectName(QStringLiteral("vdbSubmitButton"));
  vdbMarkPrimaryButton(m_submit);
  actions->addStretch(1);
  actions->addWidget(m_remove);
  actions->addWidget(m_preview);
  actions->addWidget(m_submit);
  layout->addLayout(actions);

  connect(m_add, &QPushButton::clicked, this, [this] { emit pickRequested(); });
  connect(m_apply, &QPushButton::clicked, this, &VdbUploadPage::applyForm);
  connect(m_remove, &QPushButton::clicked, this, &VdbUploadPage::removeSelected);
  connect(m_preview, &QPushButton::clicked, this, [this] {
    const QList<int> rows = selectedRows();
    if (rows.size() == 1) emit previewRequested(m_items.at(rows.first()));
  });
  connect(m_submit, &QPushButton::clicked, this, &VdbUploadPage::confirmAndSubmit);
  connect(m_table, &QTableWidget::itemSelectionChanged, this, [this] {
    loadForm();
    updateActions();
  });
  return list;
}

void VdbUploadPage::addItems(const QVector<VdbUploadEntry> &items, const QStringList &notes) {
  int added = 0;
  for (const VdbUploadEntry &item : items) { // 同一批数据（井、数据集、测井文件都相同）只留一行
    const QString key = recordKey(item.wellId, item.dataset, item.versionId);
    const bool duplicate = std::any_of(m_items.cbegin(), m_items.cend(), [&](const VdbUploadEntry &existing) {
      return recordKey(existing.wellId, existing.dataset, existing.versionId) == key;
    });
    if (!duplicate) {
      m_items.append(item);
      ++added;
    }
  }
  m_notes += notes; // 进不了清单的条目（选好之后工程变了）：原因写在清单上面
  m_summary->clear();
  rebuildRows();
  updateActions();
  if (added > 0) emit itemsChanged(m_items);
}

void VdbUploadPage::setItems(const QVector<VdbUploadEntry> &items) {
  m_items = items;
  rebuildRows();
  updateActions();
}

void VdbUploadPage::clearItems() {
  m_items.clear();
  m_notes.clear();
  rebuildRows();
}

void VdbUploadPage::rebuildRows() {
  const QSignalBlocker blocker(m_table);
  m_table->setRowCount(int(m_items.size()));
  for (int row = 0; row < m_items.size(); ++row) updateRow(row);
  m_content->setCurrentIndex(m_items.isEmpty() ? 1 : 0);
}

// 一行：清单里的值，加上状态格——缺层底的标红写明缺哪一层；其余取当前工程里它那条上传记录的阶段；
// 还没有记录的是“待上传”。
void VdbUploadPage::updateRow(int row) {
  const VdbUploadEntry &item = m_items.at(row);
  const bool fresh = !m_table->item(row, kName);
  if (fresh) // 新行：先把各格建齐，下面只取不再建（重复建会把写好的文字冲掉）
    for (int column = 0; column < m_table->columnCount(); ++column) m_table->setItem(row, column, new QTableWidgetItem);
  const auto cell = [this, row](int column) { return m_table->item(row, column); };
  cell(kName)->setText(item.displayName.isEmpty() ? item.wellName + QLatin1Char(' ') + item.dataset
                                                  : item.displayName);
  cell(kDataset)->setText(item.dataset);
  cell(kDataset)->setToolTip(vdbUploadDatasetName(item.dataset));
  cell(kObjectName)->setText(objectNameOf(item));
  cell(kWellbore)->setText(wellboreOf(item));
  cell(kWorkArea)->setText(item.workArea);
  cell(kSize)->setText(sizeText(item.bytes));
  auto *status = cell(kStatus);
  const QString blocker = blockerOf(item);
  const auto record = m_records.constFind(recordKey(item.wellId, item.dataset, item.versionId));
  if (!blocker.isEmpty()) {
    status->setText(tr("缺层底 MD"));
    status->setToolTip(blocker);
    PaleoTheme::setItemTextColor(status, PaleoTheme::ItemTextColor::Error);
  } else if (record != m_records.cend()) {
    status->setText(vdbStageText(record->stage));
    status->setToolTip(record->errorText);
    PaleoTheme::setItemTextColor(status, colourOf(record->stage));
  } else {
    status->setText(tr("待上传"));
    status->setToolTip(QString());
    PaleoTheme::setItemTextColor(status, PaleoTheme::ItemTextColor::Normal);
  }
  if (fresh) m_table->setRowHeight(row, PaleoTheme::tableRowHeight(PaleoTheme::currentDensity()));
}

QString VdbUploadPage::blockerOf(const VdbUploadEntry &item) const {
  if (!isStratification(item) || item.hasBottomMd) return {};
  if (item.unfilledLayers.isEmpty()) return tr("缺层底 MD");
  return tr("缺层底 MD：%1").arg(item.unfilledLayers.join(tr("、")));
}

QList<int> VdbUploadPage::selectedRows() const {
  QList<int> rows;
  if (m_table->selectionModel())
    for (const QModelIndex &index : m_table->selectionModel()->selectedRows()) rows.append(index.row());
  std::sort(rows.begin(), rows.end());
  return rows;
}

// 选中行变了：表单里是选中行的值。选了多行而某一项各行不一样时，那一项空着（应用时不动）。
void VdbUploadPage::loadForm() {
  const QList<int> rows = selectedRows();
  const QSignalBlocker blockName(m_objectName), blockWellbore(m_wellbore), blockArea(m_workArea);
  const QSignalBlocker blockBottom(m_bottomMd), blockLevel(m_strataLevel);
  const QList<QLineEdit *> edits{m_objectName, m_wellbore, m_workArea, m_bottomMd};
  if (rows.isEmpty()) {
    const QString why = tr("请先在清单里选中一行");
    for (QLineEdit *edit : edits) {
      edit->clear();
      edit->setDisabled(true);
      edit->setToolTip(why);
    }
    m_strataLevel->setCurrentIndex(0);
    m_strataLevel->setDisabled(true);
    m_strataLevel->setToolTip(why);
    m_apply->setDisabled(true);
    m_apply->setToolTip(why);
    return;
  }
  const bool single = rows.size() == 1;
  const VdbUploadEntry &first = m_items.at(rows.first());
  const auto same = [&rows, this](const std::function<QString(const VdbUploadEntry &)> &get) {
    const QString value = get(m_items.at(rows.first()));
    for (int row : rows)
      if (get(m_items.at(row)) != value) return QString();
    return value;
  };
  m_objectName->setText(same(objectNameOf));
  m_wellbore->setText(same(wellboreOf));
  m_workArea->setText(same([](const VdbUploadEntry &item) { return item.workArea; }));
  bool strat = false;
  for (int row : rows) strat = strat || isStratification(m_items.at(row));
  if (strat) {
    // 多行时层底 MD、地层级别留空：改哪一层的底、用哪个级别，要一条一条看。
    m_bottomMd->setText(single && first.hasBottomMd ? QString::number(first.bottomMd, 'g', 10) : QString());
    int index = 0;
    if (single) { // 行上的级别不在六个里（别的软件写进去的）也列出来，照实显示
      index = m_strataLevel->findText(first.strataLevel);
      if (index < 0 && !first.strataLevel.isEmpty()) {
        m_strataLevel->addItem(first.strataLevel);
        index = m_strataLevel->count() - 1;
      }
    }
    m_strataLevel->setCurrentIndex(index);
  } else {
    m_bottomMd->clear();
    m_strataLevel->setCurrentIndex(0);
  }
  const QString onlyStrata = tr("只有分层需要补填层底 MD 和地层级别");
  for (QLineEdit *edit : edits) {
    edit->setEnabled(true);
    edit->setToolTip(QString());
  }
  m_bottomMd->setEnabled(strat);
  m_bottomMd->setToolTip(strat ? QString() : onlyStrata);
  m_strataLevel->setEnabled(strat);
  m_strataLevel->setToolTip(strat ? QString() : onlyStrata);
  m_apply->setEnabled(true);
  m_apply->setToolTip(single ? tr("把上面的值写到选中的这一行（回车也一样）")
                             : tr("把上面填了的项写到选中的每一行，空着的项不改"));
}

// 把表单里的值写到选中的行。选了多行时空着的项不改；单行时层底 MD 填的不是数，等于没补（行上照旧标红）。
void VdbUploadPage::applyForm() {
  const QList<int> rows = selectedRows();
  if (rows.isEmpty() || property("vdbBusy").toBool()) return;
  const bool single = rows.size() == 1;
  const QString object = m_objectName->text().trimmed();
  const QString wellbore = m_wellbore->text().trimmed();
  const QString area = m_workArea->text().trimmed();
  const QString bottomText = m_bottomMd->text().trimmed();
  const double bottom = number(bottomText);
  for (int row : rows) {
    VdbUploadEntry &item = m_items[row];
    if (single || !object.isEmpty()) item.objectName = object;
    if (single || !wellbore.isEmpty()) item.wellboreName = wellbore;
    if (single || !area.isEmpty()) item.workArea = area;
    if (!isStratification(item)) continue;
    if (single || !bottomText.isEmpty()) {
      item.hasBottomMd = std::isfinite(bottom);
      item.bottomMd = std::isfinite(bottom) ? bottom : 0;
    }
    if (m_strataLevel->currentIndex() > 0) item.strataLevel = m_strataLevel->currentText();
  }
  rebuildRows();
  updateActions();
  emit itemsChanged(m_items);
}

void VdbUploadPage::removeSelected() {
  const QList<int> rows = selectedRows();
  if (rows.isEmpty() || property("vdbBusy").toBool()) return;
  for (int i = rows.size() - 1; i >= 0; --i) m_items.removeAt(rows.at(i));
  rebuildRows();
  updateActions();
  emit itemsChanged(m_items);
}

// 各按钮能不能用、不能用的原因（DESIGN.md：禁用控件带原因提示），缺层底的条目在清单下面点名。
void VdbUploadPage::updateActions() {
  const bool projectOpen = property("vdbProjectOpen").toBool();
  const bool connected = property("vdbConnected").toBool();
  const bool busy = property("vdbBusy").toBool();
  const QList<int> rows = selectedRows();
  const QString waiting = tr("正在传输，请等待当前这一趟结束");

  QStringList blockers; // 缺层底的条目：挡提交
  for (const VdbUploadEntry &item : m_items) {
    const QString why = blockerOf(item);
    if (!why.isEmpty()) blockers << tr("%1：%2").arg(item.displayName, why);
  }
  // 进不了清单的条目（选好之后工程变了）只把原因写出来：它们不在清单里，不挡其余的提交。
  const QStringList listed = blockers + m_notes;
  m_blocker->setText(listed.join(tr("；")));
  m_blocker->setVisible(!listed.isEmpty());
  m_summary->setVisible(!m_summary->text().isEmpty());
  m_badge->setText(tr("共 %1 项").arg(m_items.size()));

  m_add->setEnabled(projectOpen && connected && !busy);
  m_add->setToolTip(!projectOpen ? tr("没有打开的工程")
                                 : (!connected ? tr("尚未连接平台") : (busy ? waiting : QString())));

  QString reason;
  if (!projectOpen) reason = tr("没有打开的工程");
  else if (!connected) reason = tr("尚未连接平台");
  else if (busy) reason = waiting;
  else if (m_items.isEmpty()) reason = tr("请先从项目添加要上传的数据");
  else if (!blockers.isEmpty()) reason = blockers.first();
  else if (!receiverSoftware().isEmpty() && m_receivers.isEmpty()) reason = tr("直发给目标软件要选接收人");
  m_submit->setEnabled(reason.isEmpty());
  m_submit->setToolTip(reason);

  m_remove->setEnabled(!busy && !rows.isEmpty());
  m_remove->setToolTip(busy ? waiting : (rows.isEmpty() ? tr("请先在清单里选中要移除的行") : QString()));
  m_preview->setEnabled(!busy && rows.size() == 1);
  m_preview->setToolTip(busy ? waiting
                             : (rows.size() == 1 ? tr("看这一条将生成的文件（JSON 或 LAS）的开头")
                                                 : tr("选中一条后可以预览它将生成的文件")));

  m_empty->setText(!projectOpen ? tr("没有打开的工程。")
                     : (!connected ? tr("尚未连接平台。请先在上方连接设置中验证平台和本机代理。")
                                   : tr("清单是空的。点“从项目添加”选择要上传的数据。")));
}

} // namespace paleo::vdb

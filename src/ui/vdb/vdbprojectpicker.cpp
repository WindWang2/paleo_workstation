// 层：视图
#include "vdbprojectpicker.h"

#include "../paleotheme.h"
#include "vdbwidgets.h"

#include <QHash>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QScopeGuard>
#include <QSignalBlocker>
#include <QTreeWidget>
#include <QVBoxLayout>

namespace paleo::vdb {
namespace {

bool selectable(const QTreeWidgetItem *item) { return item->flags() & Qt::ItemIsUserCheckable; }

} // namespace

VdbProjectPicker::VdbProjectPicker(QWidget *parent) : QDialog(parent) {
  setObjectName(QStringLiteral("vdbProjectPicker"));
  setWindowTitle(tr("从项目添加"));
  const auto &tokens = PaleoTheme::tokens();
  auto *layout = new QVBoxLayout(this);
  layout->setContentsMargins(tokens.spacingMd, tokens.spacingMd, tokens.spacingMd, tokens.spacingMd);
  layout->setSpacing(tokens.spacingSm);

  m_note = new QLabel(this);
  m_note->setObjectName(QStringLiteral("vdbPickerNote"));
  m_note->setWordWrap(true);
  m_note->hide();
  PaleoTheme::applyThemedStyleSheet(m_note, [] {
    return PaleoTheme::metricStyleSheet(QStringLiteral("QLabel { color: %1; }"))
        .arg(PaleoTheme::tokens().errorText.name().toUpper());
  });
  layout->addWidget(m_note);

  m_search = new QLineEdit(this);
  m_search->setObjectName(QStringLiteral("vdbPickerSearch"));
  m_search->setPlaceholderText(tr("搜索井名"));
  m_search->setClearButtonEnabled(true);
  layout->addWidget(m_search);

  m_tree = new QTreeWidget(this);
  m_tree->setObjectName(QStringLiteral("vdbPickerTree"));
  m_tree->setHeaderLabels({tr("数据"), tr("说明")});
  m_tree->header()->setStretchLastSection(false);
  m_tree->header()->setSectionResizeMode(0, QHeaderView::Stretch);
  m_tree->header()->setSectionResizeMode(1, QHeaderView::Interactive);
  m_tree->setColumnWidth(1, 320);
  layout->addWidget(m_tree, 1);

  auto *buttons = new QHBoxLayout;
  buttons->setSpacing(tokens.spacingSm);
  buttons->addStretch(1);
  auto *cancel = new QPushButton(tr("取消"), this);
  cancel->setAutoDefault(false);
  cancel->setDefault(false);
  m_accept = new QPushButton(tr("添加"), this);
  m_accept->setObjectName(QStringLiteral("vdbPickerAccept"));
  vdbMarkPrimaryButton(m_accept);
  buttons->addWidget(cancel);
  buttons->addWidget(m_accept);
  layout->addLayout(buttons);

  connect(m_tree, &QTreeWidget::itemChanged, this, &VdbProjectPicker::syncChecks);
  connect(m_search, &QLineEdit::textChanged, this, &VdbProjectPicker::filter);
  connect(cancel, &QPushButton::clicked, this, &QDialog::reject);
  connect(m_accept, &QPushButton::clicked, this, [this] {
    emit picked(chosen());
    accept();
  });
  resize(620, 480);
}

void VdbProjectPicker::setUploadable(const QVector<VdbExchangeWorkflow::Uploadable> &uploadable,
                                     const QString &error) {
  m_uploadable = uploadable;
  m_syncing = true;
  const auto guard = qScopeGuard([this] { m_syncing = false; });
  m_tree->clear();
  QHash<QString, QTreeWidgetItem *> wells;
  for (int index = 0; index < uploadable.size(); ++index) {
    const auto &row = uploadable.at(index);
    auto *well = wells.value(row.wellId, nullptr);
    if (!well) { // 井这一行：勾它等于勾这口井所有能传的
      well = new QTreeWidgetItem(m_tree);
      well->setText(0, row.wellName);
      well->setFlags(well->flags() | Qt::ItemIsUserCheckable);
      well->setCheckState(0, Qt::Unchecked);
      wells.insert(row.wellId, well);
    }
    auto *child = new QTreeWidgetItem(well);
    child->setText(0, row.displayName);
    child->setData(0, Qt::UserRole, index);
    if (row.available) {
      child->setFlags(child->flags() | Qt::ItemIsUserCheckable);
      child->setCheckState(0, Qt::Unchecked);
      child->setText(1, tr("可上传"));
      child->setToolTip(0, row.displayName);
    } else {
      // 缺必填来源：置灰，原因在“说明”列里看得见，悬停也有（DESIGN.md：禁用控件带原因提示）。
      child->setFlags(Qt::NoItemFlags); // Qt 给新项的缺省标志带“可勾选”，这里一并去掉
      child->setText(1, row.reason);
      child->setToolTip(0, row.reason);
      child->setToolTip(1, row.reason);
    }
  }
  m_tree->expandAll();
  for (QTreeWidgetItem *well : wells) refreshWell(well);
  // 读不出来：原因写在上面，没有可加的。空工程也一样说清楚。
  const bool empty = error.isEmpty() && uploadable.isEmpty();
  m_note->setText(error.isEmpty() ? (empty ? tr("工程里没有可以上传的数据。") : QString()) : error);
  m_note->setVisible(!m_note->text().isEmpty());
  m_accept->setEnabled(error.isEmpty() && !uploadable.isEmpty());
  m_accept->setToolTip(m_accept->isEnabled() ? QString() : m_note->text());
  filter(m_search->text());
}

QVector<VdbExchangeWorkflow::Uploadable> VdbProjectPicker::chosen() const {
  QVector<VdbExchangeWorkflow::Uploadable> out;
  for (int w = 0; w < m_tree->topLevelItemCount(); ++w) {
    const QTreeWidgetItem *well = m_tree->topLevelItem(w);
    for (int i = 0; i < well->childCount(); ++i) {
      const QTreeWidgetItem *child = well->child(i);
      if (!selectable(child) || child->checkState(0) != Qt::Checked) continue;
      const int index = child->data(0, Qt::UserRole).toInt();
      if (index >= 0 && index < m_uploadable.size() && m_uploadable.at(index).available)
        out.append(m_uploadable.at(index));
    }
  }
  return out;
}

// 勾/取消一口井等于勾/取消它下面所有能传的（置灰的不动）；勾了一条之后井这一行跟着变成全选或半选。
void VdbProjectPicker::syncChecks(QTreeWidgetItem *item) {
  if (m_syncing) return;
  m_syncing = true;
  const auto guard = qScopeGuard([this] { m_syncing = false; });
  if (item->childCount() > 0) {
    const bool on = item->checkState(0) == Qt::Checked;
    for (int i = 0; i < item->childCount(); ++i)
      if (selectable(item->child(i))) item->child(i)->setCheckState(0, on ? Qt::Checked : Qt::Unchecked);
    return;
  }
  if (item->parent()) refreshWell(item->parent());
}

void VdbProjectPicker::refreshWell(QTreeWidgetItem *well) {
  int able = 0, checked = 0;
  for (int i = 0; i < well->childCount(); ++i) {
    if (!selectable(well->child(i))) continue;
    ++able;
    if (well->child(i)->checkState(0) == Qt::Checked) ++checked;
  }
  const QSignalBlocker blocker(m_tree);
  well->setCheckState(0, checked == 0 ? Qt::Unchecked
                                      : (checked == able ? Qt::Checked : Qt::PartiallyChecked));
}

// 只留下井名对得上的井；勾选不受影响。
void VdbProjectPicker::filter(const QString &text) {
  for (int w = 0; w < m_tree->topLevelItemCount(); ++w) {
    QTreeWidgetItem *well = m_tree->topLevelItem(w);
    well->setHidden(!well->text(0).contains(text, Qt::CaseInsensitive));
  }
}

} // namespace paleo::vdb

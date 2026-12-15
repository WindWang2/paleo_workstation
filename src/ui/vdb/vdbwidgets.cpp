// 层：视图
#include "vdbwidgets.h"

#include "../paleotheme.h"

#include <QAbstractItemView>
#include <QEvent>
#include <QMouseEvent>
#include <QPushButton>
#include <QSignalBlocker>
#include <QStackedWidget>
#include <QStandardItem>
#include <QStandardItemModel>
#include <QStyleOptionComboBox>
#include <QStylePainter>

namespace paleo::vdb {

void vdbMarkPrimaryButton(QPushButton *button) {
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

int vdbAvailableWidth(const QWidget *page, const QWidget *scrollHost) {
  if (scrollHost) return scrollHost->width();
  if (const auto *frame = qobject_cast<const QStackedWidget *>(page->parentWidget()))
    return frame->contentsRect().width();
  return page->width();
}

VdbCheckableComboBox::VdbCheckableComboBox(QWidget *parent)
    : QComboBox(parent), m_model(new QStandardItemModel(this)), m_allLabel(tr("全部")) {
  setModel(m_model);
  if (view() && view()->viewport()) view()->viewport()->installEventFilter(this);
  connect(m_model, &QStandardItemModel::itemChanged, this, &VdbCheckableComboBox::onItemChanged);
  setChoices({}, true);
}

void VdbCheckableComboBox::setAllLabel(const QString &label) {
  m_allLabel = label.isEmpty() ? tr("全部") : label;
  if (m_model->rowCount() > 0) m_model->item(0)->setText(m_allLabel);
  refreshSummary();
}

void VdbCheckableComboBox::setChoices(const QVector<QPair<QString, QString>> &choices, bool defaultSelectAll) {
  m_updating = true;
  m_model->clear();
  auto *allItem = new QStandardItem(m_allLabel);
  allItem->setFlags(Qt::ItemIsEnabled | Qt::ItemIsUserCheckable);
  allItem->setData(QVariant(defaultSelectAll ? Qt::Checked : Qt::Unchecked), Qt::CheckStateRole);
  m_model->appendRow(allItem);
  for (const auto &choice : choices) {
    auto *item = new QStandardItem(choice.second.isEmpty() ? choice.first : choice.second);
    item->setFlags(Qt::ItemIsEnabled | Qt::ItemIsUserCheckable);
    item->setData(choice.first, Qt::UserRole);
    item->setData(QVariant(defaultSelectAll ? Qt::Checked : Qt::Unchecked), Qt::CheckStateRole);
    m_model->appendRow(item);
  }
  m_updating = false;
  refreshSummary();
}

QStringList VdbCheckableComboBox::selectedValues() const {
  QStringList out;
  for (int row = 1; row < m_model->rowCount(); ++row) {
    const auto *item = m_model->item(row);
    if (item && item->checkState() == Qt::Checked) {
      const QString val = item->data(Qt::UserRole).toString();
      if (!val.isEmpty()) out.append(val);
    }
  }
  return out;
}

bool VdbCheckableComboBox::allSelected() const {
  if (m_model->rowCount() <= 1) return true;
  for (int row = 1; row < m_model->rowCount(); ++row)
    if (m_model->item(row)->checkState() != Qt::Checked) return false;
  return true;
}

void VdbCheckableComboBox::setSelectedValues(const QStringList &values) {
  m_updating = true;
  const bool selectAll = values.isEmpty();
  for (int row = 1; row < m_model->rowCount(); ++row) {
    auto *item = m_model->item(row);
    const QString id = item->data(Qt::UserRole).toString();
    const bool checked = selectAll || values.contains(id) || values.contains(item->text());
    item->setCheckState(checked ? Qt::Checked : Qt::Unchecked);
  }
  syncAllItem();
  m_updating = false;
  refreshSummary();
  emit selectionChanged(selectedValues());
}

QString VdbCheckableComboBox::displaySummary() const { return m_summary; }

bool VdbCheckableComboBox::eventFilter(QObject *watched, QEvent *event) {
  if (view() && watched == view()->viewport() && event->type() == QEvent::MouseButtonRelease) {
    const auto *mouse = static_cast<QMouseEvent *>(event);
    const QModelIndex index = view()->indexAt(mouse->pos());
    if (index.isValid()) {
      auto *item = m_model->itemFromIndex(index);
      if (item) item->setCheckState(item->checkState() == Qt::Checked ? Qt::Unchecked : Qt::Checked);
      return true;
    }
  }
  return QComboBox::eventFilter(watched, event);
}

void VdbCheckableComboBox::paintEvent(QPaintEvent *) {
  QStylePainter painter(this);
  QStyleOptionComboBox opt;
  initStyleOption(&opt);
  opt.currentText = m_summary;
  painter.drawComplexControl(QStyle::CC_ComboBox, opt);
  painter.drawControl(QStyle::CE_ComboBoxLabel, opt);
}

void VdbCheckableComboBox::onItemChanged(QStandardItem *item) {
  if (m_updating || !item) return;
  m_updating = true;
  if (item == m_model->item(0)) {
    const Qt::CheckState state = item->checkState();
    for (int row = 1; row < m_model->rowCount(); ++row)
      m_model->item(row)->setCheckState(state);
  } else {
    syncAllItem();
  }
  m_updating = false;
  refreshSummary();
  emit selectionChanged(selectedValues());
}

void VdbCheckableComboBox::syncAllItem() {
  if (m_model->rowCount() <= 0) return;
  if (m_model->rowCount() == 1) {
    m_model->item(0)->setCheckState(Qt::Checked);
    return;
  }
  int checkedCount = 0;
  for (int row = 1; row < m_model->rowCount(); ++row)
    if (m_model->item(row)->checkState() == Qt::Checked) ++checkedCount;
  m_model->item(0)->setCheckState(checkedCount == m_model->rowCount() - 1
                                      ? Qt::Checked
                                      : (checkedCount == 0 ? Qt::Unchecked : Qt::PartiallyChecked));
}

void VdbCheckableComboBox::refreshSummary() {
  const int total = qMax(0, m_model->rowCount() - 1);
  if (total == 0) {
    m_summary = m_allLabel;
  } else {
    QStringList names;
    for (int row = 1; row < m_model->rowCount(); ++row)
      if (m_model->item(row)->checkState() == Qt::Checked) names.append(m_model->item(row)->text());
    if (names.size() == total) m_summary = m_allLabel;
    else if (names.isEmpty()) m_summary = tr("未选择");
    else if (names.size() <= 2) m_summary = names.join(QStringLiteral("、"));
    else m_summary = tr("已选 %1 项").arg(names.size());
  }
  update();
}

} // namespace paleo::vdb

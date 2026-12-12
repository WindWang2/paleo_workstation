// 层：视图
#include "vdbreceiverdialog.h"

#include "../paleotheme.h"

#include <QHBoxLayout>
#include <QLineEdit>
#include <QListWidget>
#include <QPushButton>
#include <QSet>
#include <QSignalBlocker>
#include <QVBoxLayout>

namespace paleo::vdb {
namespace {

// 名单排好序、去重：好找。排序不分大小写。
QStringList tidy(QStringList names) {
  names.removeAll(QString());
  QSet<QString> seen;
  QStringList out;
  for (const QString &name : names)
    if (!seen.contains(name)) {
      seen.insert(name);
      out.append(name);
    }
  out.sort(Qt::CaseInsensitive);
  return out;
}

} // namespace

VdbReceiverDialog::VdbReceiverDialog(QWidget *parent) : QDialog(parent) {
  setObjectName(QStringLiteral("vdbReceiverDialog"));
  setWindowTitle(tr("选择接收人"));
  const auto &tokens = PaleoTheme::tokens();
  auto *layout = new QVBoxLayout(this);
  layout->setContentsMargins(tokens.spacingMd, tokens.spacingMd, tokens.spacingMd, tokens.spacingMd);
  layout->setSpacing(tokens.spacingSm);

  m_search = new QLineEdit(this);
  m_search->setObjectName(QStringLiteral("vdbReceiverSearch"));
  m_search->setPlaceholderText(tr("搜索用户名"));
  m_search->setClearButtonEnabled(true);
  layout->addWidget(m_search);

  m_list = new QListWidget(this);
  m_list->setObjectName(QStringLiteral("vdbReceiverList"));
  layout->addWidget(m_list, 1);

  auto *buttons = new QHBoxLayout;
  buttons->setSpacing(tokens.spacingSm);
  buttons->addStretch(1);
  auto *cancel = new QPushButton(tr("取消"), this);
  auto *accept = new QPushButton(tr("确定"), this);
  accept->setObjectName(QStringLiteral("vdbReceiverAccept"));
  accept->setDefault(true);
  buttons->addWidget(cancel);
  buttons->addWidget(accept);
  layout->addLayout(buttons);

  connect(m_search, &QLineEdit::textChanged, this, &VdbReceiverDialog::filter);
  connect(cancel, &QPushButton::clicked, this, &QDialog::reject);
  connect(accept, &QPushButton::clicked, this, &QDialog::accept);
  resize(360, 420);
}

void VdbReceiverDialog::setReceivers(const QStringList &userNames, const QStringList &chosen) {
  const QSignalBlocker blocker(m_list);
  m_list->clear();
  for (const QString &name : tidy(userNames + chosen)) {
    auto *item = new QListWidgetItem(name, m_list);
    item->setFlags(item->flags() | Qt::ItemIsUserCheckable);
    item->setCheckState(chosen.contains(name) ? Qt::Checked : Qt::Unchecked);
  }
  filter(m_search->text());
}

QStringList VdbReceiverDialog::selected() const {
  QStringList out;
  for (int i = 0; i < m_list->count(); ++i)
    if (m_list->item(i)->checkState() == Qt::Checked) out.append(m_list->item(i)->text());
  return out;
}

// 被滤掉的行只是藏起来：已经勾上的照样算选中（设计 §5.4-1）。
void VdbReceiverDialog::filter(const QString &text) {
  for (int i = 0; i < m_list->count(); ++i)
    m_list->item(i)->setHidden(!m_list->item(i)->text().contains(text, Qt::CaseInsensitive));
}

} // namespace paleo::vdb

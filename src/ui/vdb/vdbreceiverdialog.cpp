// 层：视图
#include "vdbreceiverdialog.h"
#include "../paleotheme.h"
#include "vdbwidgets.h"

#include <QComboBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPushButton>
#include <QSet>
#include <QSignalBlocker>
#include <QSplitter>
#include <QTreeWidget>
#include <QVBoxLayout>

namespace paleo::vdb {
namespace {

constexpr int kRoleKind = Qt::UserRole;
constexpr int kRoleUsername = Qt::UserRole + 1;

QString formatUserLabel(const VdbDeptUser &u) {
  if (!u.nickName.isEmpty() && u.nickName != u.username)
    return QStringLiteral("%1 (%2)").arg(u.nickName, u.username);
  return u.username;
}

void collectUsersFromTree(const QVector<VdbDeptNode> &nodes, QStringList &ordered, QHash<QString, QString> &labels) {
  for (const VdbDeptNode &node : nodes) {
    for (const VdbDeptUser &u : node.users) {
      if (u.username.isEmpty()) continue;
      if (!labels.contains(u.username)) {
        ordered.append(u.username);
        labels.insert(u.username, formatUserLabel(u));
      }
    }
    collectUsersFromTree(node.children, ordered, labels);
  }
}

bool filterTreeRecursive(QTreeWidgetItem *item, const QString &needle) {
  if (needle.isEmpty()) {
    item->setHidden(false);
    for (int i = 0; i < item->childCount(); ++i) filterTreeRecursive(item->child(i), needle);
    return true;
  }
  const bool selfMatch = item->text(0).contains(needle, Qt::CaseInsensitive) ||
                         item->data(0, kRoleUsername).toString().contains(needle, Qt::CaseInsensitive);
  bool childVisible = false;
  for (int i = 0; i < item->childCount(); ++i) {
    if (filterTreeRecursive(item->child(i), selfMatch ? QString() : needle)) childVisible = true;
  }
  const bool visible = selfMatch || childVisible;
  item->setHidden(!visible);
  if (visible && item->childCount() > 0) item->setExpanded(true);
  return visible;
}

void syncDeptStatesRecursive(QTreeWidgetItem *deptItem, bool deptCheckable) {
  if (!deptCheckable) return;
  for (int i = 0; i < deptItem->childCount(); ++i) {
    auto *child = deptItem->child(i);
    if (child->data(0, kRoleKind).toString() == QLatin1String("dept"))
      syncDeptStatesRecursive(child, deptCheckable);
  }
  if (deptItem->childCount() == 0) {
    deptItem->setCheckState(0, Qt::Unchecked);
    return;
  }
  int checked = 0;
  int partial = 0;
  for (int i = 0; i < deptItem->childCount(); ++i) {
    const Qt::CheckState st = deptItem->child(i)->checkState(0);
    if (st == Qt::Checked) ++checked;
    else if (st == Qt::PartiallyChecked) ++partial;
  }
  if (partial > 0 || (checked > 0 && checked < deptItem->childCount()))
    deptItem->setCheckState(0, Qt::PartiallyChecked);
  else if (checked == deptItem->childCount())
    deptItem->setCheckState(0, Qt::Checked);
  else
    deptItem->setCheckState(0, Qt::Unchecked);
}

void setDescendantsChecked(QTreeWidgetItem *item, Qt::CheckState state, QStringList &chosen) {
  for (int i = 0; i < item->childCount(); ++i) {
    auto *child = item->child(i);
    if (child->data(0, kRoleKind).toString() == QLatin1String("user")) {
      child->setCheckState(0, state);
      const QString u = child->data(0, kRoleUsername).toString();
      if (state == Qt::Checked) {
        if (!u.isEmpty() && !chosen.contains(u)) chosen.append(u);
      } else {
        chosen.removeAll(u);
      }
    } else {
      child->setCheckState(0, state);
      setDescendantsChecked(child, state, chosen);
    }
  }
}

void updateTreeUserChecks(QTreeWidgetItem *item, const QSet<QString> &chosenSet) {
  for (int i = 0; i < item->childCount(); ++i) {
    auto *child = item->child(i);
    if (child->data(0, kRoleKind).toString() == QLatin1String("user")) {
      const QString u = child->data(0, kRoleUsername).toString();
      child->setCheckState(0, chosenSet.contains(u) ? Qt::Checked : Qt::Unchecked);
    } else {
      updateTreeUserChecks(child, chosenSet);
    }
  }
}

} // namespace

VdbReceiverDialog::VdbReceiverDialog(QWidget *parent) : QDialog(parent) {
  setWindowTitle(tr("选择接收用户"));
  resize(720, 460);

  auto *root = new QVBoxLayout(this);
  root->setContentsMargins(PaleoTheme::tokens().spacingMd, PaleoTheme::tokens().spacingMd,
                           PaleoTheme::tokens().spacingMd, PaleoTheme::tokens().spacingMd);
  root->setSpacing(PaleoTheme::tokens().spacingSm);

  auto *splitter = new QSplitter(Qt::Horizontal, this);

  auto *leftPane = new QWidget(splitter);
  auto *leftLayout = new QVBoxLayout(leftPane);
  leftLayout->setContentsMargins(0, 0, 0, 0);
  leftLayout->setSpacing(PaleoTheme::tokens().spacingXs);

  auto *topControls = new QHBoxLayout;
  topControls->setContentsMargins(0, 0, 0, 0);
  topControls->setSpacing(PaleoTheme::tokens().spacingXs);
  m_mode = new QComboBox(leftPane);
  m_mode->setObjectName(QStringLiteral("vdbReceiverMode"));
  m_mode->addItem(tr("按人员"), QStringLiteral("person"));
  m_mode->addItem(tr("按部门"), QStringLiteral("dept"));
  m_search = new QLineEdit(leftPane);
  m_search->setObjectName(QStringLiteral("vdbReceiverSearch"));
  m_search->setPlaceholderText(tr("搜索部门或人员"));
  topControls->addWidget(m_mode);
  topControls->addWidget(m_search, 1);
  leftLayout->addLayout(topControls);

  m_tree = new QTreeWidget(leftPane);
  m_tree->setObjectName(QStringLiteral("vdbReceiverTree"));
  m_tree->setHeaderHidden(true);
  leftLayout->addWidget(m_tree, 1);

  auto *rightPane = new QWidget(splitter);
  auto *rightLayout = new QVBoxLayout(rightPane);
  rightLayout->setContentsMargins(0, 0, 0, 0);
  rightLayout->setSpacing(PaleoTheme::tokens().spacingXs);

  auto *selectedBar = new QHBoxLayout;
  selectedBar->setContentsMargins(0, 0, 0, 0);
  selectedBar->setSpacing(PaleoTheme::tokens().spacingXs);
  m_selectedHeader = new QLabel(tr("已选人员 (0)"), rightPane);
  m_clearAll = new QPushButton(tr("清空全部"), rightPane);
  m_clearAll->setObjectName(QStringLiteral("vdbReceiverClearButton"));
  m_clearAll->setFlat(true);
  PaleoTheme::applyThemedStyleSheet(m_clearAll, [] {
    const auto &t = PaleoTheme::tokens();
    return PaleoTheme::metricStyleSheet(
               QStringLiteral("QPushButton { color: %1; background: transparent; border: none; padding: {spacing.xs}px; }"
                              "QPushButton:hover { text-decoration: underline; }"))
        .arg(t.errorText.name().toUpper());
  });
  selectedBar->addWidget(m_selectedHeader);
  selectedBar->addStretch(1);
  selectedBar->addWidget(m_clearAll);
  rightLayout->addLayout(selectedBar);

  m_selectedList = new QListWidget(rightPane);
  m_selectedList->setObjectName(QStringLiteral("vdbReceiverSelectedList"));
  rightLayout->addWidget(m_selectedList, 1);

  splitter->addWidget(leftPane);
  splitter->addWidget(rightPane);
  splitter->setStretchFactor(0, 3);
  splitter->setStretchFactor(1, 2);
  root->addWidget(splitter, 1);

  auto *buttons = new QHBoxLayout;
  buttons->setContentsMargins(0, 0, 0, 0);
  buttons->setSpacing(PaleoTheme::tokens().spacingSm);
  auto *cancel = new QPushButton(tr("取消"), this);
  cancel->setAutoDefault(false);
  cancel->setDefault(false);
  auto *ok = new QPushButton(tr("确定"), this);
  ok->setObjectName(QStringLiteral("vdbReceiverOkButton"));
  vdbMarkPrimaryButton(ok);
  buttons->addStretch(1);
  buttons->addWidget(cancel);
  buttons->addWidget(ok);
  root->addLayout(buttons);

  connect(m_mode, &QComboBox::currentIndexChanged, this, [this] { rebuildTree(); });
  connect(m_search, &QLineEdit::textChanged, this, &VdbReceiverDialog::applyFilter);
  connect(m_tree, &QTreeWidget::itemChanged, this, &VdbReceiverDialog::onTreeItemChanged);
  connect(m_clearAll, &QPushButton::clicked, this, [this] {
    m_chosen.clear();
    rebuildTree();
    refreshSelectedPanel();
  });
  connect(cancel, &QPushButton::clicked, this, &QDialog::reject);
  connect(ok, &QPushButton::clicked, this, &QDialog::accept);
}

void VdbReceiverDialog::setReceivers(const QStringList &userNames, const QStringList &chosen) {
  VdbDeptNode root;
  root.id = QStringLiteral("default");
  root.name = tr("接收人员");
  for (const QString &name : userNames) {
    if (name.trimmed().isEmpty()) continue;
    root.users.append({name, name, name, root.id});
  }
  setDeptTree(root.users.isEmpty() ? QVector<VdbDeptNode>{} : QVector<VdbDeptNode>{root}, chosen);
}

void VdbReceiverDialog::setDeptTree(const QVector<VdbDeptNode> &tree, const QStringList &chosen) {
  m_treeData = tree;
  m_orderedUsernames.clear();
  m_displayByUser.clear();
  collectUsersFromTree(tree, m_orderedUsernames, m_displayByUser);

  m_chosen.clear();
  for (const QString &c : chosen) {
    const QString trimmed = c.trimmed();
    if (!trimmed.isEmpty() && !m_chosen.contains(trimmed)) m_chosen.append(trimmed);
  }
  rebuildTree();
  refreshSelectedPanel();
}

void VdbReceiverDialog::rebuildTree() {
  m_syncing = true;
  m_tree->clear();
  const bool deptCheckable = m_mode->currentData().toString() == QLatin1String("dept");
  const QSet<QString> chosenSet(m_chosen.cbegin(), m_chosen.cend());

  for (const VdbDeptNode &node : m_treeData)
    addNodeToTree(node, nullptr, deptCheckable);

  // 未出现在当前组织树里但已在 chosen 里的用户，单独留在末尾以便取消勾选。
  QStringList missing;
  for (const QString &u : m_chosen)
    if (!m_displayByUser.contains(u)) missing.append(u);
  if (!missing.isEmpty()) {
    auto *extraDept = new QTreeWidgetItem(m_tree, QStringList{tr("已选（当前组织树外）")});
    extraDept->setData(0, kRoleKind, QStringLiteral("dept"));
    extraDept->setFlags(deptCheckable ? (Qt::ItemIsEnabled | Qt::ItemIsUserCheckable) : Qt::ItemIsEnabled);
    for (const QString &u : missing) {
      auto *uItem = new QTreeWidgetItem(extraDept, QStringList{u});
      uItem->setData(0, kRoleKind, QStringLiteral("user"));
      uItem->setData(0, kRoleUsername, u);
      uItem->setFlags(Qt::ItemIsEnabled | Qt::ItemIsUserCheckable | Qt::ItemIsSelectable);
      uItem->setCheckState(0, Qt::Checked);
    }
  }

  for (int i = 0; i < m_tree->topLevelItemCount(); ++i) {
    updateTreeUserChecks(m_tree->topLevelItem(i), chosenSet);
    syncDeptStatesRecursive(m_tree->topLevelItem(i), deptCheckable);
  }
  m_tree->expandAll();
  m_syncing = false;
  applyFilter(m_search->text());
}

void VdbReceiverDialog::addNodeToTree(const VdbDeptNode &node, QTreeWidgetItem *parent, bool deptCheckable) {
  auto *deptItem = parent ? new QTreeWidgetItem(parent, QStringList{node.name})
                          : new QTreeWidgetItem(m_tree, QStringList{node.name});
  deptItem->setData(0, kRoleKind, QStringLiteral("dept"));
  deptItem->setFlags(deptCheckable ? (Qt::ItemIsEnabled | Qt::ItemIsUserCheckable) : Qt::ItemIsEnabled);
  if (deptCheckable) deptItem->setCheckState(0, Qt::Unchecked);

  for (const VdbDeptUser &user : node.users) {
    if (user.username.isEmpty()) continue;
    auto *uItem = new QTreeWidgetItem(deptItem, QStringList{formatUserLabel(user)});
    uItem->setData(0, kRoleKind, QStringLiteral("user"));
    uItem->setData(0, kRoleUsername, user.username);
    uItem->setFlags(Qt::ItemIsEnabled | Qt::ItemIsUserCheckable | Qt::ItemIsSelectable);
    uItem->setCheckState(0, m_chosen.contains(user.username) ? Qt::Checked : Qt::Unchecked);
  }
  for (const VdbDeptNode &child : node.children)
    addNodeToTree(child, deptItem, deptCheckable);
}

void VdbReceiverDialog::applyFilter(const QString &text) {
  const QString needle = text.trimmed();
  for (int i = 0; i < m_tree->topLevelItemCount(); ++i)
    filterTreeRecursive(m_tree->topLevelItem(i), needle);
}

void VdbReceiverDialog::onTreeItemChanged(QTreeWidgetItem *item, int column) {
  if (m_syncing || !item || column != 0) return;
  m_syncing = true;
  const QString kind = item->data(0, kRoleKind).toString();
  const bool deptCheckable = m_mode->currentData().toString() == QLatin1String("dept");
  if (kind == QLatin1String("dept") && deptCheckable) {
    const Qt::CheckState target = item->checkState(0) == Qt::Checked ? Qt::Checked : Qt::Unchecked;
    setDescendantsChecked(item, target, m_chosen);
  } else if (kind == QLatin1String("user")) {
    const QString username = item->data(0, kRoleUsername).toString();
    const bool checked = item->checkState(0) == Qt::Checked;
    if (checked) {
      if (!username.isEmpty() && !m_chosen.contains(username)) m_chosen.append(username);
    } else {
      m_chosen.removeAll(username);
    }
    const QSet<QString> chosenSet(m_chosen.cbegin(), m_chosen.cend());
    for (int i = 0; i < m_tree->topLevelItemCount(); ++i)
      updateTreeUserChecks(m_tree->topLevelItem(i), chosenSet);
  }
  for (int i = 0; i < m_tree->topLevelItemCount(); ++i)
    syncDeptStatesRecursive(m_tree->topLevelItem(i), deptCheckable);
  m_syncing = false;
  refreshSelectedPanel();
}

void VdbReceiverDialog::setUsernameChecked(const QString &username, bool checked) {
  if (checked) {
    if (!m_chosen.contains(username)) m_chosen.append(username);
  } else {
    m_chosen.removeAll(username);
  }
  m_syncing = true;
  const QSet<QString> chosenSet(m_chosen.cbegin(), m_chosen.cend());
  const bool deptCheckable = m_mode->currentData().toString() == QLatin1String("dept");
  for (int i = 0; i < m_tree->topLevelItemCount(); ++i) {
    updateTreeUserChecks(m_tree->topLevelItem(i), chosenSet);
    syncDeptStatesRecursive(m_tree->topLevelItem(i), deptCheckable);
  }
  m_syncing = false;
  refreshSelectedPanel();
}

void VdbReceiverDialog::refreshSelectedPanel() {
  m_selectedHeader->setText(tr("已选人员 (%1)").arg(m_chosen.size()));
  m_clearAll->setEnabled(!m_chosen.isEmpty());
  m_selectedList->clear();
  for (const QString &username : m_chosen) {
    auto *item = new QListWidgetItem(m_selectedList);
    auto *rowWidget = new QWidget(m_selectedList);
    auto *rowLayout = new QHBoxLayout(rowWidget);
    rowLayout->setContentsMargins(PaleoTheme::tokens().spacingXs, 0, PaleoTheme::tokens().spacingXs, 0);
    rowLayout->setSpacing(PaleoTheme::tokens().spacingXs);
    auto *label = new QLabel(m_displayByUser.value(username, username), rowWidget);
    auto *removeBtn = new QPushButton(QStringLiteral("×"), rowWidget);
    removeBtn->setFlat(true);
    rowLayout->addWidget(label, 1);
    rowLayout->addWidget(removeBtn);
    item->setSizeHint(rowWidget->sizeHint());
    m_selectedList->setItemWidget(item, rowWidget);
    connect(removeBtn, &QPushButton::clicked, this, [this, username] {
      setUsernameChecked(username, false);
    });
  }
}

QStringList VdbReceiverDialog::selected() const { return m_chosen; }

QStringList VdbReceiverDialog::selectedDisplayNames() const {
  QStringList out;
  out.reserve(m_chosen.size());
  for (const QString &u : m_chosen) out.append(m_displayByUser.value(u, u));
  return out;
}

} // namespace paleo::vdb

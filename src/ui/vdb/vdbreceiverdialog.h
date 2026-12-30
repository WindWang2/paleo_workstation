// 层：视图
#pragma once

#include "../../domain/vdbtypes.h"

#include "../paleodialog.h"
#include <QHash>
#include <QStringList>
#include <QVector>

class QComboBox;
class QLabel;
class QLineEdit;
class QListWidget;
class QPushButton;
class QTreeWidget;
class QTreeWidgetItem;

namespace paleo::vdb {

// 接收人组织架构选择对话框（视频 2 对齐）：
// 左侧支持「按人员 / 按部门」切换 + 搜索 + 组织架构树勾选；右侧展示「已选人员 (N)」+「清空全部」+ 单人移除。
class VdbReceiverDialog : public PaleoDialog {
  Q_OBJECT
public:
  explicit VdbReceiverDialog(QWidget *parent = nullptr);

  // 兼容旧签名：平铺用户名转成一个“默认组织”节点。
  void setReceivers(const QStringList &userNames, const QStringList &chosen = {});
  void setDeptTree(const QVector<VdbDeptNode> &tree, const QStringList &chosen = {});

  QStringList selected() const;
  QStringList selectedDisplayNames() const;

private:
  void rebuildTree();
  void applyFilter(const QString &text);
  void refreshSelectedPanel();
  void onTreeItemChanged(QTreeWidgetItem *item, int column);
  void setUsernameChecked(const QString &username, bool checked);
  void addNodeToTree(const VdbDeptNode &node, QTreeWidgetItem *parent, bool deptCheckable);

  QComboBox *m_mode = nullptr;
  QLineEdit *m_search = nullptr;
  QTreeWidget *m_tree = nullptr;
  QLabel *m_selectedHeader = nullptr;
  QPushButton *m_clearAll = nullptr;
  QListWidget *m_selectedList = nullptr;

  QVector<VdbDeptNode> m_treeData;
  QStringList m_orderedUsernames;
  QHash<QString, QString> m_displayByUser;
  QStringList m_chosen;
  bool m_syncing = false;
};

} // namespace paleo::vdb

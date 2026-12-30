// 层：视图
#pragma once

#include "../paleodialog.h"
#include <QStringList>
#include <QVector>

#include "../../workflow/vdbexchangeworkflow.h"

class QLabel;
class QLineEdit;
class QPushButton;
class QTreeWidget;
class QTreeWidgetItem;

namespace paleo::vdb {

// 工程选择对话框（设计 §5.4-3）：按井分组列出当前工程可上传的数据。缺必填来源的条目置灰，原因写在
// “说明”列里；整口井全选时跳过置灰的条目。纯视图：名单由接线层从编排取来推进来，勾上的读出去。
class VdbProjectPicker : public PaleoDialog {
  Q_OBJECT
public:
  explicit VdbProjectPicker(QWidget *parent = nullptr);

  // error 非空：名单读不出来，只显示原因，没有可选的。
  void setUploadable(const QVector<VdbExchangeWorkflow::Uploadable> &uploadable, const QString &error = {});
  QVector<VdbExchangeWorkflow::Uploadable> chosen() const; // 勾上的、能上传的条目，按列表次序

signals:
  void picked(const QVector<VdbExchangeWorkflow::Uploadable> &uploadable); // 点“添加”时发，随后对话框 accept

private:
  void syncChecks(QTreeWidgetItem *item);
  void refreshWell(QTreeWidgetItem *well);
  void filter(const QString &text);

  QVector<VdbExchangeWorkflow::Uploadable> m_uploadable;
  QTreeWidget *m_tree = nullptr;
  QLineEdit *m_search = nullptr;
  QLabel *m_note = nullptr;
  QPushButton *m_accept = nullptr;
  bool m_syncing = false; // 程序自己改勾选状态时不再联动
};

} // namespace paleo::vdb

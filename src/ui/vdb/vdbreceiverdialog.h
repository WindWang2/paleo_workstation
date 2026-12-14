// 层：视图
#pragma once

#include <QDialog>
#include <QStringList>

class QLineEdit;
class QListWidget;

namespace paleo::vdb {

// 接收人对话框（设计 §5.4-1）：可搜索的复选列表，显示用户名。纯视图：名单推进来，勾上的读出去。
class VdbReceiverDialog : public QDialog {
  Q_OBJECT
public:
  explicit VdbReceiverDialog(QWidget *parent = nullptr);

  // userNames：平台给的接收人；chosen：上次选中的，回填（平台名单里已经没有的也留在列表里，可以取消勾选）。
  void setReceivers(const QStringList &userNames, const QStringList &chosen = {});
  QStringList selected() const; // 勾上的用户名，按列表里的次序；空 = 不直发给任何人

private:
  void filter(const QString &text);

  QListWidget *m_list = nullptr;
  QLineEdit *m_search = nullptr;
};

} // namespace paleo::vdb

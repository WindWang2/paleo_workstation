// 层：视图
#pragma once

#include <QComboBox>
#include <QPair>
#include <QStringList>
#include <QVector>

class QEvent;
class QPaintEvent;
class QPushButton;
class QStandardItem;
class QStandardItemModel;
class QWidget;

namespace paleo::vdb {

// VDB 面板各页共用的几件小东西。
// 主操作按钮（“下载并导入”“提交”）：强调色底——#1B73D0 在面板里只落在这一个按钮上（DESIGN.md Colors）。
// 样式随主题活体重算。
void vdbMarkPrimaryButton(QPushButton *button);

// 页面能用的宽度——并排还是上下排看它，不看页面自己的宽度。
// 外层有滚动区（停靠栏把面板放进滚动区）看滚动区可视区的宽度：并排时页面有自己的最小宽度，只看页面自身，
// 窄停靠栏里页面永远「够宽」，回不到上下排。没有滚动区看装页面的那一格（页面栈只摆当前页，藏着的页留着
// 上一次的宽度，刚显示出来时它还是旧的）。哪都不在（单页测试）才看自己。scrollHost 是找到的那个可视区。
int vdbAvailableWidth(const QWidget *page, const QWidget *scrollHost);

// 支持“全部”和多项勾选的下拉框：下拉列表点击行直接切换勾选，不立即收起。
class VdbCheckableComboBox : public QComboBox {
  Q_OBJECT
public:
  explicit VdbCheckableComboBox(QWidget *parent = nullptr);

  void setAllLabel(const QString &label);
  void setChoices(const QVector<QPair<QString, QString>> &choices, bool defaultSelectAll = true);
  QStringList selectedValues() const;
  bool allSelected() const;
  void setSelectedValues(const QStringList &values);
  QString displaySummary() const;

signals:
  void selectionChanged(const QStringList &values);

protected:
  bool eventFilter(QObject *watched, QEvent *event) override;
  void paintEvent(QPaintEvent *event) override;

private:
  void onItemChanged(QStandardItem *item);
  void syncAllItem();
  void refreshSummary();

  QStandardItemModel *m_model = nullptr;
  QString m_allLabel;
  QString m_summary;
  bool m_updating = false;
};

} // namespace paleo::vdb

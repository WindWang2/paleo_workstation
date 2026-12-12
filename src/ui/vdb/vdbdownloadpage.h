// 层：视图
#pragma once

#include <QHash>
#include <QVector>
#include <QWidget>

#include "../../workflow/vdbexchangeworkflow.h"

class QComboBox;
class QGridLayout;
class QHBoxLayout;
class QLabel;
class QLineEdit;
class QProgressBar;
class QPushButton;
class QStackedWidget;
class QTableWidget;
class QTreeWidget;
class QTreeWidgetItem;
class QVBoxLayout;

namespace paleo::vdb {

// 资源表每页的条数（也是 VdbResourceQuery::size 的默认值）。
constexpr int kVdbPageSize = 100;

// 下载页（设计 §5.3）：筛选条、左栏数据集树、右栏资源表、底部操作条。
// 目录快照、下载请求、阶段类型来自编排头（视图层可以 include 功能层）；页面本身不持有编排，
// 状态全靠外部推进来（生产里是接线层 vdbpanelwiring）。
class VdbDownloadPage : public QWidget {
  Q_OBJECT
public:
  // 一轮查询的结果。一轮里有多个对象类型时各查各的第 N 页：pageCount 取各查询的最大值，不是把总数
  // 加起来算。平台没给总数时 pageCount 为 0，只要有一个查询的页是满的 mayHaveMore 就是 true。
  struct Page {
    QVector<VdbResource> rows;
    int pageCount = 0;
    bool mayHaveMore = false;
  };

  explicit VdbDownloadPage(QWidget *parent = nullptr);

  void setCatalog(const VdbCatalogSnapshot &snapshot); // 数据集树、四个筛选下拉、上次的选择
  void setResources(const QVector<VdbResource> &resources, qint64 total = -1); // 单条查询；total < 0：平台没给总数
  void setResources(const Page &page);                                      // 一轮查询合并后的一页
  void setResults(const QVector<VdbDownloadResult> &results); // 一轮“下载并导入”的逐行结果
  void setTransfers(const QVector<VdbTransferRecord> &records); // 按当前工程的传输记录重设各行状态
  void resetResults(); // 换工程：丢掉上一个工程留下的状态、原因和资产号
  void setConnected(bool connected);
  void setProjectOpen(bool open, bool hasGeoreference, const QString &projectCrs);
  void setBusy(bool busy);
  void showError(const QString &text); // 查询失败的原因，写在空状态里（不弹窗）

  QVector<VdbResource> selectedResources() const;
  QString targetCrs() const; // 空 = 沿用来源
  int page() const;          // 从 1 起
  int pageCount() const;     // 总数未知时为 0
  // 在已加载的资源行里按资源号查名字（下载结果里只带资源号）；没有这一行则为空。
  QString resourceName(const QString &resourceId) const;

protected:
  void showEvent(QShowEvent *event) override;
  void hideEvent(QHideEvent *event) override; // 藏起来之前回到上下排
  void resizeEvent(QResizeEvent *event) override;
  bool eventFilter(QObject *watched, QEvent *event) override;

signals:
  // 每个勾选的对象类型（bot）一条查询，同一轮发出；空列表 = 没有可查询的数据集，清空资源表。
  void filtersChanged(const QVector<VdbResourceQuery> &queries);
  void downloadRequested(const VdbDownloadRequest &request);
  void locateRequested(const QString &assetId); // 结果行的“定位”

private:
  // 筛选条与数据集树在 vdbdownloadpage_datasets.cpp。
  QWidget *buildResults();
  QWidget *buildFilters();
  QWidget *buildDatasets();
  void requery(); // 发一轮 filtersChanged（筛选变化经 300 毫秒防抖并回到第 1 页；翻页立即发）
  void reflow();  // 按可用宽度决定三栏并排还是上下排（操作条的按钮跟着折行）
  void relayout(bool stacked);
  void syncDatasetChecks(QTreeWidgetItem *item, int column); // 分组与数据集的勾选互相带动
  void updateBadge();
  void updateEmptyState();
  void updatePager();
  void updateRowStatus(int row);
  void setPage(int page);
  void selectAll();
  void invertSelection();
  void fillRow(int row, const VdbResource &resource, bool checked);
  void clearResults();

  QGridLayout *m_grid = nullptr;
  QHBoxLayout *m_actionLine = nullptr;   // 操作条第一行
  QVBoxLayout *m_actionLines = nullptr;  // 操作条（窄的时候两行）
  QWidget *m_filters = nullptr;
  QWidget *m_datasetColumn = nullptr;
  QWidget *m_results = nullptr;
  QWidget *m_buttonRow = nullptr;           // 全选 / 反选 / 下载并导入
  QWidget *m_scrollHost = nullptr;          // 外层停靠栏滚动区的可视区
  bool m_stacked = false;
  QComboBox *m_source = nullptr;
  QComboBox *m_package = nullptr;
  QComboBox *m_workArea = nullptr;
  QComboBox *m_object = nullptr;
  QLineEdit *m_search = nullptr;
  QTreeWidget *m_datasets = nullptr;
  QTableWidget *m_resources = nullptr;
  QComboBox *m_targetCrs = nullptr;
  bool m_targetCrsChosen = false; // 用户在下拉框里选过目标坐标系（程序重设选项不算）
  QLabel *m_badge = nullptr;
  QLabel *m_pageLabel = nullptr;
  QPushButton *m_previous = nullptr;
  QPushButton *m_next = nullptr;
  QPushButton *m_selectAll = nullptr;
  QPushButton *m_invert = nullptr;
  QPushButton *m_download = nullptr;
  QProgressBar *m_progress = nullptr;
  QLabel *m_empty = nullptr;
  QLabel *m_warning = nullptr;
  QStackedWidget *m_content = nullptr;
  QHash<QString, VdbTransferStage> m_stages;
  QHash<QString, QString> m_messages;  // 失败原因等，放状态格的 tooltip
  QHash<QString, QString> m_assetIds;  // 结果带回的资产：有它的行才能“定位”
  QString m_errorText;
  bool m_permissionDenied = false;
  bool m_syncingTree = false; // 程序自己改勾选状态时不再联动
  int m_page = 1;
  int m_pageCount = 0;
  bool m_fullPage = false;
};

} // namespace paleo::vdb

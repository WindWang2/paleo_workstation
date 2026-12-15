// 层：视图
#pragma once

#include <QHash>
#include <QVector>
#include <QWidget>

#include "../../workflow/vdbexchangeworkflow.h"

class QCheckBox;
class QComboBox;
class QGridLayout;
class QHBoxLayout;
class QLabel;
class QLineEdit;
class QProgressBar;
class QPushButton;
class QSplitter;
class QStackedWidget;
class QTableWidget;
class QTimer;
class QTreeWidget;
class QTreeWidgetItem;
class QVBoxLayout;

namespace paleo::vdb {

class VdbCheckableComboBox;

// 下载页每页默认 15 条（与视频 1 数据上传记录/数据列表分页一致）。
constexpr int kVdbPageSize = 15;

// 下载页（设计 §5.3 + 视频 1 三栏对齐）：
// 左栏「数据上传记录」15 条/页 -> 中栏「数据集导航树」 -> 右栏「查询|选择坐标系」+ 9 列「数据列表」。
class VdbDownloadPage : public QWidget {
  Q_OBJECT
public:
  struct Page {
    QVector<VdbResource> rows;
    qint64 total = -1;
    int pageCount = 0;
    bool mayHaveMore = false;
  };

  explicit VdbDownloadPage(QWidget *parent = nullptr);

  void setCatalog(const VdbCatalogSnapshot &snapshot);
  void setPackages(const QVector<VdbPackage> &packages, qint64 total, int currentPage,
                   int pageSize = kVdbPageSize, bool emitSelected = true);
  void setDatasets(const QVector<VdbDataset> &datasets);
  void setObjects(const QVector<VdbChoice> &objects);
  void setCoordinateSystems(const QVector<VdbCrs> &systems);
  void setResources(const QVector<VdbResource> &resources, qint64 total = -1);
  void setResources(const Page &page);
  void setResults(const QVector<VdbDownloadResult> &results);
  void setTransfers(const QVector<VdbTransferRecord> &records);
  void setDownloadProgress(int completed, int total, int succeeded, int failed, const QString &detail);
  void resetResults();
  void setConnected(bool connected);
  void setProjectOpen(bool open, bool hasGeoreference, const QString &projectCrs);
  void setBusy(bool busy);
  void showError(const QString &text);

  QVector<VdbResource> selectedResources() const;
  QString targetCrs() const;
  QString currentPackageId() const;
  int page() const;
  int pageCount() const;
  QString resourceName(const QString &resourceId) const;

protected:
  void showEvent(QShowEvent *event) override;
  void hideEvent(QHideEvent *event) override;
  void resizeEvent(QResizeEvent *event) override;
  bool eventFilter(QObject *watched, QEvent *event) override;

signals:
  void packagesRequested(int page, int size, const QString &software, const QString &creator);
  void packageSelected(const QString &packageId);
  void crsSearchRequested(bool byCode, const QString &keyword);
  void objectsRequested(const QString &bot, const QString &projectId, const QString &keyword);
  void filtersChanged(const QVector<VdbResourceQuery> &queries);
  void previewRequested(const VdbDownloadRequest &request);
  void downloadRequested(const VdbDownloadRequest &request);
  void cancelDownloadRequested();
  void locateRequested(const QString &assetId);

private:
  // 左栏在 vdbdownloadpage_packages.cpp；中栏与右栏查询条在 vdbdownloadpage_datasets.cpp。
  QWidget *buildPackagesPane();
  QWidget *buildDatasetsPane();
  QWidget *buildRightPane();
  QWidget *buildFiltersBar();
  QWidget *buildResultsArea();

  void requestPackagePage(int page);
  void updatePackagePager();
  void onPackageRowChanged();
  void reflowPackagePane(bool stacked);
  void populateDatasetsTree(const QVector<VdbDataset> &datasets, bool defaultChecked);
  void syncSelectAllDatasetsCheck();
  void refreshBotCombo();
  void emitObjectsQuery();
  void populateCrsCombo(const QVector<VdbCrs> &systems);
  void requery(bool immediate = false);
  void emitResourceQueries();
  void reflow();
  void relayout(bool stacked);
  void reflowFilters(bool stacked);
  void reflowResourcePager(bool stacked);
  void reflowActionGrid(bool stacked);
  void updateBadge();
  void updateEmptyState();
  void updatePager();
  void updateRowStatus(int row);
  void setPage(int page);
  void selectAll();
  void clearSelection();
  void fillRow(int row, const VdbResource &resource, bool checked);
  void clearResults();
  void resetDownloadProgress();

  QGridLayout *m_rootGrid = nullptr;
  QSplitter *m_mainSplitter = nullptr;
  QWidget *m_packagesPane = nullptr;
  QWidget *m_datasetsPane = nullptr;
  QWidget *m_rightPane = nullptr;
  QWidget *m_scrollHost = nullptr;
  bool m_stacked = true;

  // 左栏：数据上传记录
  QGridLayout *m_pkgFilterGrid = nullptr;
  QLabel *m_pkgSoftwareLabel = nullptr;
  QLabel *m_pkgCreatorLabel = nullptr;
  QGridLayout *m_pkgPagerGrid = nullptr;
  QComboBox *m_source = nullptr;
  QLineEdit *m_creator = nullptr;
  QPushButton *m_packageSearch = nullptr;
  QTableWidget *m_packageTable = nullptr;
  QLabel *m_packageTotalLabel = nullptr;
  QLabel *m_packagePageLabel = nullptr;
  QPushButton *m_packagePrev = nullptr;
  QPushButton *m_packageNext = nullptr;
  QLineEdit *m_packageJump = nullptr;
  QPushButton *m_packageJumpBtn = nullptr;
  QVector<VdbPackage> m_packages;
  QString m_selectedPackageId;
  int m_packagePage = 1;
  int m_packagePageCount = 1;
  qint64 m_packageTotal = 0;

  // 中栏：数据集导航树
  QCheckBox *m_selectAllDatasets = nullptr;
  QTreeWidget *m_datasets = nullptr;
  QVector<VdbDataset> m_datasetCatalog;
  QVector<VdbDataset> m_allCatalogDatasets;

  // 右栏查询区与坐标系
  QLabel *m_crsLabel = nullptr;
  QCheckBox *m_crsByCode = nullptr;
  QLineEdit *m_crsKeyword = nullptr;
  QComboBox *m_targetCrs = nullptr;
  QLabel *m_botLabel = nullptr;
  QComboBox *m_botCombo = nullptr;
  QLabel *m_objectLabel = nullptr;
  QComboBox *m_projectCombo = nullptr;
  QLabel *m_projectLabel = nullptr;
  VdbCheckableComboBox *m_objectCombo = nullptr;
  QLabel *m_nameLabel = nullptr;
  QLineEdit *m_search = nullptr;
  QPushButton *m_searchButton = nullptr;
  QTimer *m_requeryTimer = nullptr;
  QTimer *m_progressDelay = nullptr;

  // 右栏数据列表与下载区
  QTableWidget *m_resources = nullptr;
  QStackedWidget *m_content = nullptr;
  QLabel *m_empty = nullptr;
  QLabel *m_warning = nullptr;
  QLabel *m_badge = nullptr;
  QGridLayout *m_resPagerGrid = nullptr;
  QLabel *m_resTotalLabel = nullptr;
  QLabel *m_pageLabel = nullptr;
  QPushButton *m_previous = nullptr;
  QPushButton *m_next = nullptr;
  QLineEdit *m_pageJump = nullptr;
  QPushButton *m_pageJumpBtn = nullptr;
  QGridLayout *m_crsLayout = nullptr;
  QLabel *m_crsTitle = nullptr;
  QGridLayout *m_queryGrid = nullptr;
  QGridLayout *m_actionGrid = nullptr;
  QPushButton *m_selectAll = nullptr;
  QPushButton *m_clearSelection = nullptr;
  QPushButton *m_preview = nullptr;
  QPushButton *m_download = nullptr;
  QWidget *m_progressBarWrap = nullptr;
  QLabel *m_progressText = nullptr;
  QProgressBar *m_progress = nullptr;
  QPushButton *m_cancelDownload = nullptr;

  QVector<VdbResource> m_rows;
  QHash<QString, VdbTransferStage> m_stages;
  QHash<QString, QString> m_messages;
  QHash<QString, QString> m_assetIds;
  QVector<VdbCrs> m_crsSystems;
  bool m_hasGeoreference = false;
  QString m_projectCrs;
  bool m_targetCrsChosen = false;
  bool m_connected = false;
  bool m_projectOpen = false;
  bool m_busy = false;
  bool m_downloading = false;
  bool m_populatingCrs = false;
  bool m_permissionDenied = false;
  bool m_loadingCatalog = false;
  QString m_errorText;
  int m_page = 1;
  int m_pageCount = 0;
  qint64 m_resourceTotal = -1;
  bool m_fullPage = false;
};

} // namespace paleo::vdb

// 层：视图
#pragma once

#include <QHash>
#include <QList>
#include <QSet>
#include <QStringList>
#include <QVector>
#include <QWidget>

#include "../../workflow/vdbexchangeworkflow.h"
#include "vdbconfirm.h"

class QCheckBox;
class QComboBox;
class QGridLayout;
class QLabel;
class QLineEdit;
class QProgressBar;
class QPushButton;
class QSplitter;
class QStackedWidget;
class QTableWidget;
class QTreeWidget;
class QTreeWidgetItem;

namespace paleo::vdb {

using VdbUploadEntry = VdbExchangeWorkflow::UploadItemInput;
using VdbUploadable = VdbExchangeWorkflow::Uploadable;

// 上传页（设计 §5.4 + 视频 3 对齐）：
// 页头（接收软件、接收用户选择器、坐标系、批量编辑）+ 左栏「数据集」勾选树 + 右栏 12 列「数据列表」
// + 全选/取消全选/移除上传成功数据/取消/预览/提交。
class VdbUploadPage : public QWidget {
  Q_OBJECT
public:
  explicit VdbUploadPage(QWidget *parent = nullptr);

  void setCatalog(const VdbCatalogSnapshot &snapshot);
  void setUploadDatasets(const QVector<VdbDataset> &datasets);
  void setUploadable(const QVector<VdbUploadable> &uploadable, const QString &error = {});
  void setLocalUploadable(const VdbExchangeWorkflow::UploadPreparation &prep);
  void addItems(const QVector<VdbUploadEntry> &items, const QStringList &notes = {});
  void setItems(const QVector<VdbUploadEntry> &items);
  void setTransfers(const QVector<VdbTransferRecord> &records);
  void setReceivers(const QStringList &userNames);
  void setReceivers(const QStringList &userNames, const QStringList &displayNames);
  void setCoordinateSystems(const QVector<VdbCrs> &systems);
  void setConnected(bool connected);
  void setProjectOpen(bool open, bool hasGeoreference = false, const QString &projectCrs = {});
  void setBusy(bool busy);
  void showError(const QString &text);
  void setConfirm(const VdbConfirm &confirm);
  void finishRun(const QVector<VdbUploadResult> &results);

  void replaceItemsAt(const QVector<int> &rows, const QVector<VdbUploadEntry> &updated);
  QStringList authorizedBotsFor(const QString &typeCode) const;

  QVector<VdbUploadEntry> items() const;
  QVector<int> checkedRows() const;
  QVector<VdbUploadEntry> checkedItems() const;
  QString receiverSoftware() const;
  QStringList receivers() const;
  QString selectedCrs() const;

signals:
  void pickRequested();
  void receiverSoftwareChanged(const QString &softwareId);
  void receiversRequested(const QStringList &current);
  void crsSearchRequested(bool byCode, const QString &keyword);
  void editItemRequested(int row);
  void batchEditRequested(const QVector<int> &rows);
  void itemsChanged(const QVector<VdbUploadEntry> &items);
  void previewRequested(const VdbUploadEntry &item);
  void previewBatchRequested(const QVector<VdbUploadEntry> &items);
  void uploadRequested(const QVector<VdbUploadEntry> &items, const QString &receiverSoftware,
                       const QStringList &receivers);
  void cancelUploadRequested();

protected:
  void showEvent(QShowEvent *event) override;
  void hideEvent(QHideEvent *event) override;
  void resizeEvent(QResizeEvent *event) override;
  void changeEvent(QEvent *event) override;
  bool eventFilter(QObject *watched, QEvent *event) override;

private:
  QWidget *buildHeader();
  QWidget *buildDatasetColumn();
  QWidget *buildList();
  void reflow();
  void relayout(bool stacked);
  void reflowHeader(bool stacked);
  void reflowActions(bool stacked);
  void updateDatasetTree();
  void onDatasetTreeItemChanged(QTreeWidgetItem *item, int column);
  void syncDatasetRows(const QString &typeCode, bool checked);
  void updateReceivers();
  void populateCrsCombo(const QVector<VdbCrs> &systems);
  void updateActions();
  void recolorRequiredHeaders();
  void confirmAndSubmit();
  void rebuildRows();
  void updateRow(int row);
  void selectAllRows(bool checked);
  void removeRowAt(int row);
  void removeSucceededRows();
  QString blockerOf(const VdbUploadEntry &item) const;
  void clearItems();

  static QString recordKey(const QString &wellId, const QString &dataset, const QString &versionId);
  static bool isStratification(const VdbUploadEntry &item);

  VdbConfirm m_confirm;
  QVector<VdbUploadable> m_uploadable;
  QVector<VdbUploadEntry> m_localPool;
  QString m_uploadableError;
  QVector<VdbDataset> m_uploadDatasets;
  QHash<QString, QString> m_datasetNames;
  QHash<QString, QStringList> m_botsByCode;
  QStringList m_authorized;
  VdbError m_directDeliveryError;
  QStringList m_receivers;
  QStringList m_receiverDisplayNames;
  QVector<VdbUploadEntry> m_items;
  QVector<bool> m_checked;
  QStringList m_runStatuses;
  QVector<int> m_runOutcomes; // -1 = 未运行, 0 = 成功, 1 = 失败, 2 = 待核对, 3 = 取消
  QStringList m_notes;
  QHash<QString, VdbTransferRecord> m_records;
  QVector<VdbCrs> m_crsSystems;
  bool m_hasGeoreference = false;
  QString m_projectCrs;
  bool m_connected = false;
  bool m_projectOpen = false;
  bool m_busy = false;
  bool m_loadingCatalog = false;
  bool m_syncingTree = false;
  QString m_runStatusText;

  QWidget *m_scrollHost = nullptr;
  bool m_stacked = true;
  QGridLayout *m_rootGrid = nullptr;
  QGridLayout *m_headerGrid = nullptr;
  QGridLayout *m_actionGrid = nullptr;
  QWidget *m_headerSoftwareLbl = nullptr;
  QWidget *m_headerReceiverLbl = nullptr;
  QWidget *m_headerCrsLbl = nullptr;
  QSplitter *m_splitter = nullptr;
  QWidget *m_datasetColumn = nullptr;
  QWidget *m_list = nullptr;

  QComboBox *m_receiverSoftware = nullptr;
  QPushButton *m_receiversButton = nullptr;
  QCheckBox *m_crsByCode = nullptr;
  QLineEdit *m_crsKeyword = nullptr;
  QComboBox *m_crsCombo = nullptr;
  QPushButton *m_batchEdit = nullptr;
  QPushButton *m_add = nullptr;

  QTreeWidget *m_datasets = nullptr;
  QTableWidget *m_table = nullptr;
  QStackedWidget *m_content = nullptr;
  QLabel *m_empty = nullptr;
  QLabel *m_blocker = nullptr;
  QLabel *m_requestError = nullptr;
  QLabel *m_summary = nullptr;
  QPushButton *m_selectAll = nullptr;
  QPushButton *m_clearAll = nullptr;
  QPushButton *m_removeSucceeded = nullptr;
  QPushButton *m_cancel = nullptr;
  QPushButton *m_preview = nullptr;
  QPushButton *m_submit = nullptr;
  QProgressBar *m_progress = nullptr;
};

} // namespace paleo::vdb

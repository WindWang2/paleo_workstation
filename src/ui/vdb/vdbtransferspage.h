// 层：视图
#pragma once

#include <QSet>
#include <QStringList>
#include <QVector>
#include <QWidget>

#include "../../domain/vdbtypes.h"
#include "vdbconfirm.h"

class QComboBox;
class QLabel;
class QStackedWidget;
class QTableWidget;

namespace paleo::vdb {

// 传输记录页（设计 §5.5）：当前工程的下载、上传记录，新的在前，可按方向筛选。
// 进行中的可取消；上传失败、已取消的可重试；提交之后停住的可以重新查询；“结果待核对”的给两个核对
// 按钮，点了先确认。纯视图：记录由接线层推进来（哪一条在途也由它给），这里只发意图。
class VdbTransferRecordsPage : public QWidget {
  Q_OBJECT
public:
  explicit VdbTransferRecordsPage(QWidget *parent = nullptr);

  // inFlight：此刻有作业带着的记录号——这些行给“取消”，不给重试。
  void setTransfers(const QVector<VdbTransferRecord> &records, const QStringList &inFlight = {});
  void setProjectOpen(bool open);
  void setConfirm(const VdbConfirm &confirm);

signals:
  void cancelRequested(const QString &transferId);
  void retryRequested(const QString &transferId); // 重试；对提交之后停住的记录是重新查询结果
  void reviewRequested(const QString &transferId, bool platformReceived); // 确认之后才发

private:
  enum class Action { None, Cancel, Retry, Requery, Review };

  void reload();
  QVector<VdbTransferRecord> visibleRecords() const;
  void fillRow(int row, const VdbTransferRecord &record, bool inFlight);
  void fillActions(int row, const QString &transferId, Action action);
  void confirmReview(const QString &transferId, bool platformReceived);
  // 这一行给什么操作（设计 §5.5）：在途的只能取消；上传里结果待核对的交给用户核对；提交之后停住、又没有
  // 作业带着的，重试只是重新查询结果。下载的重来一遍在下载页，这里不给。
  static Action actionOf(const VdbTransferRecord &record, bool inFlight);

  VdbConfirm m_confirm;
  QVector<VdbTransferRecord> m_records;
  QSet<QString> m_inFlight;
  QStringList m_ids;          // 表里各行对应的记录号
  QStringList m_signatures;   // 各行上一次画出来时的状态（没变就不重画）
  QComboBox *m_direction = nullptr;
  QStackedWidget *m_content = nullptr;
  QTableWidget *m_table = nullptr;
  QLabel *m_empty = nullptr;
};

} // namespace paleo::vdb

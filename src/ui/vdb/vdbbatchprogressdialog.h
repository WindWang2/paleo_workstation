// 层：视图
#pragma once

#include "../paleodialog.h"
#include <QElapsedTimer>

#include "../../workflow/vdbbatchprogress.h"

class QLabel;
class QProgressBar;
class QPushButton;
class QTableWidget;
class QTimer;

namespace paleo::vdb {

// 批量上传/下载进度对话框（对齐 GeoScope 5.1.0 交互与 DESIGN.md token）。
// 非模态显示；关闭窗口不中断后台传输，取消按钮仅在运行态触发 cancelRequested(jobId)，
// 结束后按钮切换为「确定」用于关闭窗口。
class VdbBatchProgressDialog : public PaleoDialog {
  Q_OBJECT
public:
  explicit VdbBatchProgressDialog(VdbDirection direction, QWidget *parent = nullptr);

  void applySnapshot(const VdbBatchProgressSnapshot &snapshot);
  qint64 jobId() const;
  bool isFinished() const;
  VdbDirection direction() const;

  static QString formatDurationMs(qint64 ms);
  static QString phaseLabel(const VdbBatchItemProgress &item, VdbDirection direction);

signals:
  void cancelRequested(qint64 jobId);

protected:
  void showEvent(QShowEvent *event) override;
  void hideEvent(QHideEvent *event) override;

private:
  void renderSnapshot(const VdbBatchProgressSnapshot &snapshot);
  void setupTableHeaders();
  void updateSummary(const VdbBatchProgressSnapshot &snapshot);
  void updatePhaseStrip(const VdbBatchProgressSnapshot &snapshot);
  void updateTable(const VdbBatchProgressSnapshot &snapshot);
  void updateFooter(const VdbBatchProgressSnapshot &snapshot);

  VdbDirection m_direction = VdbDirection::Download;
  qint64 m_jobId = 0;
  bool m_finished = false;
  bool m_hasSnapshot = false;
  VdbBatchProgressSnapshot m_lastSnapshot;
  QElapsedTimer m_snapshotClock;
  QTimer *m_tickTimer = nullptr;

  QLabel *m_summaryLabel = nullptr;
  QLabel *m_percentLabel = nullptr;
  QLabel *m_elapsedLabel = nullptr;
  QProgressBar *m_progressBar = nullptr;
  QLabel *m_phaseStrip = nullptr;
  QTableWidget *m_table = nullptr;
  QLabel *m_hintLabel = nullptr;
  QPushButton *m_actionButton = nullptr;
};

} // namespace paleo::vdb

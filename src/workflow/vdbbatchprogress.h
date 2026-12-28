// 层：功能
#pragma once

#include <QElapsedTimer>
#include <QHash>
#include <QMetaType>
#include <QMutex>
#include <QString>
#include <QVector>

#include <functional>

#include "../domain/vdbtypes.h"

namespace paleo::vdb {

class VdbGateway;

// 批量上传/下载默认并发线程数（对齐 GeoScope 5.1.0 的 4 路并发传输模型）。
inline constexpr int kDefaultTransferConcurrency = 4;

// 在有界工作线程池中并行执行 itemCount 个传输项；每个工作线程独占一个 VdbGateway
// （满足 QNetworkAccessManager 线程亲和性）。调用返回前等待所有线程结束。
void runVdbParallelWorkers(int itemCount, int maxWorkers, const VdbConnectionSettings &settings,
                           const std::function<bool()> &cancelled,
                           const std::function<void(int index, VdbGateway &gateway)> &work);

// 归一化 CRS 文本：纯数字（如 "4326" / "32650"）补 "EPSG:" 前缀；WKT 或其他写法保持 trim 后原样。
QString normalizeVdbCrs(const QString &crs);
// 是否已是 WKT（WKT1/WKT2）字符串。
bool isVdbWktCrs(const QString &crs);
// 解析 EPSG:<code> 的纯数字编码；不是标准 EPSG:<code> 返回空串。
QString extractVdbEpsgCode(const QString &crs);
// 若给定 CRS 为 EPSG:<code>，尝试通过 §4.19 getCrsListByPage 获取服务端登记的 WKT1；
// 失败、未返回或非 EPSG 写法时回退到 normalized（保证模拟器/离线环境不断链）。
QString resolveVdbWireCrs(VdbGateway &gateway, const QString &crs, QHash<QString, QString> *cache = nullptr);

// 批量上传/下载进度阶段（对齐 GeoScope 5.1.0 批量进度对话框）。
enum class VdbBatchPhase {
  Waiting,
  Submitting,
  Converting,
  Transferring, // 下载文件（下载方向）/ 上传文件（上传方向）
  Importing,    // 导入工程（下载方向）/ 入库提交（上传方向）
  Succeeded,
  Failed,
  Cancelled,
  NeedsReview
};

struct VdbBatchItemProgress {
  QString key;             // resourceId（下载）或 transferId（上传）
  QString name;            // 数据名称
  QString dataset;         // 数据集代码（如 VDB_1）
  VdbBatchPhase phase = VdbBatchPhase::Waiting;
  qint64 bytesDone = 0;
  qint64 bytesTotal = 0;
  qint64 submitMs = -1;    // -1 = 未记录
  qint64 convertMs = -1;
  qint64 transferMs = -1;
  qint64 importMs = -1;
  qint64 totalMs = -1;
  QString detail;          // 错误原因、百分比或补充说明
};

struct VdbBatchProgressSnapshot {
  VdbDirection direction = VdbDirection::Download;
  qint64 jobId = 0;
  bool finished = false;
  bool cancelled = false;
  int total = 0;
  int completed = 0;
  int succeeded = 0;
  int failed = 0;
  int pendingReview = 0;
  int concurrency = 1;
  qint64 elapsedMs = 0;
  QVector<VdbBatchItemProgress> items;
};

// 线程安全的批量作业进度与分阶段耗时追踪器（传输线程与工程线程共用）。
class VdbBatchProgressTracker {
public:
  VdbBatchProgressTracker() = default;

  void init(VdbDirection direction, const QVector<VdbBatchItemProgress> &items);
  void setJobId(qint64 jobId);
  void setConcurrency(int concurrency);
  void setPhase(const QString &key, VdbBatchPhase phase, const QString &detail = {});
  void setTransferBytes(const QString &key, qint64 done, qint64 total);
  void finishRemaining(VdbBatchPhase fallbackPhase, const QString &detail = {});
  VdbBatchProgressSnapshot snapshot(bool finished = false, bool cancelled = false) const;

private:
  void closePhaseTimer(int index, qint64 nowMs);
  static bool isTerminal(VdbBatchPhase phase);

  mutable QMutex m_mutex;
  QElapsedTimer m_clock;
  bool m_started = false;
  VdbDirection m_direction = VdbDirection::Download;
  qint64 m_jobId = 0;
  int m_concurrency = 1;
  QVector<VdbBatchItemProgress> m_items;
  QVector<qint64> m_phaseStartMs;
  QHash<QString, int> m_indexByKey;
};

} // namespace paleo::vdb

Q_DECLARE_METATYPE(paleo::vdb::VdbBatchPhase)
Q_DECLARE_METATYPE(paleo::vdb::VdbBatchItemProgress)
Q_DECLARE_METATYPE(paleo::vdb::VdbBatchProgressSnapshot)

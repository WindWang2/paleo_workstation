// 层：数据
#pragma once

#include <QObject>

#include <functional>
#include <memory>
#include <vector>

#include "domain/vdbtypes.h"

namespace paleo::vdb {

class VdbGateway;
struct VdbEngineRequest;

// 交互通道跑浏览、验证连接这类短查询；传输通道跑下载、上传、轮询这类长作业。
// 各是一条线程加一个网关，互不阻塞（设计 §4.4、§14 U2）。
enum class VdbLane { Interactive, Transfer };

// 传给作业的运行环境。两个回调都可以在通道线程上直接调用，但只在作业返回之前有效。
struct VdbJobContext {
  std::function<bool()> cancelled; // 取消后返回 true；作业在步骤之间查它，查到就返回 Cancelled
  std::function<void(const QString &text, qint64 done, qint64 total)> progress;
};

// 在通道线程上等待，期间反复看取消。等满返回 true，被打断返回 false。毫秒数不是正数时当作 0。
bool vdbWaitFor(const std::function<bool()> &cancelled, int milliseconds);

class VdbEngine : public QObject {
  Q_OBJECT
public:
  // 返回空错误表示成功。job 只在通道线程上调用；done 和两个信号只在引擎所属线程上发出。
  // 作业的返回值原样回报：可取消的作业在步骤之间自己查 context.cancelled()；作业返回之后
  // 才到的取消不改写结果（平台已受理的提交必须如实报成功）。
  // 作业运行期间 context.cancelled 同时装在这条通道的网关上，作业里正在进行的网关调用
  // （下载、等应答）也会被取消打断。
  using Job = std::function<VdbError(VdbGateway &, const VdbJobContext &)>;
  using Done = std::function<void(const VdbError &)>;

  explicit VdbEngine(QObject *parent = nullptr);
  ~VdbEngine() override;

  // 改连接设置：每条通道都先于之后的作业拿到最新一份。连续调用时，还没被通道取走的那份被后来的
  // 盖掉。停机之后调用什么都不做。
  void applySettings(const VdbConnectionSettings &settings);
  // 返回作业号，界面用它把进度对到任务面板里的行。
  qint64 post(VdbLane lane, const Job &job, const Done &done = {});
  void cancel(qint64 jobId);
  void cancelAll();
  // 这条通道上有没有还没结束的作业（换设置的内部请求不算）。
  bool busy(VdbLane lane) const;
  // 取消全部作业并等两条通道的线程退出；没轮到的作业按取消回报。只允许在引擎所属线程调用，
  // 析构时会自动调用。
  void shutdown(int timeoutMs = kShutdownTimeoutMs);
  // 默认值留出一个无响应超时（默认 30 秒）的余量；完全不理会取消的作业会让那条通道退休。
  static constexpr int kShutdownTimeoutMs = 35000;

signals:
  void progress(qint64 jobId, const QString &text, qint64 done, qint64 total);
  void finished(qint64 jobId, const VdbError &error);

private:
  friend class Worker; // 通道线程里的调度器要把进度和完成送回这两个私有入口
  class Worker;
  struct Lane;
  struct OwnerLink;
  struct SettingsHandoff;
  struct RequestQueue;
  void track(Lane &state, const std::shared_ptr<VdbEngineRequest> &request, bool front);
  void reportProgress(qint64 jobId, const QString &text, qint64 done, qint64 total);
  void complete(VdbLane lane, const std::shared_ptr<VdbEngineRequest> &request, const VdbError &error);
  static std::vector<std::unique_ptr<Lane>> &retiredLanes();

  std::unique_ptr<Lane> m_lanes[2];
  qint64 m_nextId = 1;
  bool m_stopped = false;
  std::shared_ptr<OwnerLink> m_link; // 通道线程往所属线程送回调用的活口，见 vdbengine.cpp
};

} // namespace paleo::vdb

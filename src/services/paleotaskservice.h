// 层：数据
#pragma once
#include "domain/paleoexport.h"
#include <QElapsedTimer>
#include <QObject>
#include <QSet>
#include <QString>
#include <QVariantMap>
#include <QVector>
#include <atomic>
#include <deque>
#include <functional>

class QThreadPool;
class PaleoProjectStore;
class PaleoTaskService;

// services/ — PaleoTaskService: 异步任务注册中心 + 池化执行（autoplan pass-2
// 批准的 D1/D2）。SEG-Y 道索引/SHA 校验、LAS 解析、层位装箱、单线解码、文件
// 夹导入等长 IO 跑在服务的专用线程池，不再阻塞 GUI；任务经排队回调把
// 字节进度发回主线程，任务页以 1s 粒度刷进度条、以最近 ≤10s 字节速率线性估
// 剩余时间；取消排队任务立即排送终态，已经执行的 worker 在循环里自查 cancelRequested()。
//
// worker 签名：std::function<QString(PaleoTask*)>，返回错误串（空 = 成功）。
// 结束态由服务统一判：cancelRequested() 为真 → Cancelled（忽略返回值）；
// 返回非空 → Failed；否则 Succeeded。worker 内报进度用 reportBytes/
// reportDetail（内部经 QueuedConnection 回主线程，任意线程可直接调），节流
// 要求 ≤20Hz——每 ~50ms 或每若干 MB 报一次，别逐字节发。
#include "paleotask.h"
#include "itaskdispatcher.h"


class PALEO_RUNTIME_HOST_EXPORT PaleoTaskService : public QObject, public ITaskDispatcher
{
  Q_OBJECT
public:
  explicit PaleoTaskService(PaleoProjectStore *store = nullptr,
                            QObject *parent = nullptr);
  ~PaleoTaskService() override;

  // layerId 非空时在 store busy 注册表挂账（§35 工具门在任务期挡该层）；
  // 同层位并发任务各自登记 task-N 条目，终态各自 releaseLayerBusy 摘除
  // 自己名下的条目（互不顶替也互不放行，见 onTaskFinished）。返回的 task
  // 属本服务，finished() 信号可接。
  // quiet=true：任务仍注册/可取消，但不拉起任务中心——交互内嵌取数专用。
  PaleoTask *start(const QString &title,
                   std::function<QString(PaleoTask *)> work,
                   const QString &layerId = QString(), bool quiet = false) override;

  // D4.6 带优先级启动（预取 Low / 用户点击 High）。同签名 3 参版默认 Normal。
  PaleoTask *start(const QString &title,
                   std::function<QString(PaleoTask *)> work,
                   const QString &layerId, PaleoTask::Priority priority,
                   bool quiet = false) override;
  // Host-wide settings writes only: survives document session changes, uses
  // the same pool/retention/shutdown, and carries no project/layer binding.
  // This grants no publication authority; callers must still validate context.
  PaleoTask *startApplication(const QString &title, std::function<QString(PaleoTask *)> work,
                   PaleoTask::Priority priority = PaleoTask::Priority::High, bool quiet = false);

  // 外部驱动任务：不占线程池，进度/终态由调用方在主线程自行上报（reportBytes
  // /reportDetail/finishExternal）——给 QNetworkAccessManager 这类自带异步
  // 的 IO 用（测井相预测逐层任务）。起始 0/100，任务页显示 0% 而非跑马灯；
  // 其余语义（任务页行、取消、会话取消、保留策略）与 start() 一致。
  PaleoTask *beginExternal(const QString &title,
                           const QString &layerId = QString(),
                           bool quiet = false) override;

  // ITaskDispatcher（PR-1.2）：转发到 task->requestCancel()；空指针无操作。
  void cancelTask(PaleoTask *task) override;
  // ITaskDispatcher（PR-1.2）：runningCount() > 0。
  bool isBusy() const override;

  // 在调用方已经登记的外部任务上派发一次 worker。任务仍须属于本服务当前会话、
  // 处于 Running 且未取消；终态或重复派发返回 false。终态仍由 TaskRunner 统一回报。
  bool dispatchOnTask(PaleoTask *task, std::function<QString(PaleoTask *)> work,
                      PaleoTask::Priority priority = PaleoTask::Priority::Normal);

  QVector<PaleoTask *> tasks() const { return m_tasks; }
  void clearFinished(); // 移除非运行态行（运行中任务永不删）

  // 关停排空（H-2）：中断所有运行中任务、清空排队，再等 worker
  // 全部退出（≤timeoutMs；<0 不限时）。pumpEvents=true 且在主线程时等待期间
  // 泵事件，让 worker 排队回主线程的进度/终态回包与其它排队调用落地（导入
  // 链已不再 BlockingQueued 回主线程——旧 catInvoke 已移除；泵事件保留给仍
  // 可能这样做的调用方，tst_taskservice 覆盖该互锁回归）。返回
  // false = 超时仍有 worker 在跑。宿主（AppContext）应在析构依赖对象之前调用；
  // 析构函数自身也会（不泵事件地）排空。幂等。
  bool shutdown(int timeoutMs = kShutdownWaitMs, bool pumpEvents = true);
  // Owner-thread producers must not submit follow-up jobs during teardown,
  // including from completion notifications delivered after shutdown returns.
  bool shutdownRequested() const { return m_shutdownRequested; }
  static constexpr int kShutdownWaitMs = 10000;

  // D4.5 线程池纪律：本服务任务跑专用池，初始上限夹取 [4,8]（j4 资源纪律精神；
  // 不再与 UI 侧共用 globalInstance 的无上限默认）。任务内并行只经
  // paleo::tasks::parallelFor 借同一池空位，不另开裸线程。返回池配置面（测试/诊断）。
  QThreadPool *workerPool() const { return m_pool; }
  int maxWorkerThreads() const;
  void setMaxWorkerThreads(int n); // 夹取 [1,8]；只影响之后的排队
  int runningCount() const;

  // 任务会话（#153/#124）：工程即将关闭/切换时宿主调 beginNewSession()——
  // 会话号自增，中断 Document 运行中/排队任务（终态必为 Cancelled，
  // 下游 JobRunner/finished 槽据此丢弃旧工程结果）；尚未出队的任务出队时
  // 直接跳过 work。返回新会话号。
  quint64 beginNewSession();
  quint64 session() const { return m_session; }

  // #164 任务注册表保留策略：quiet 任务终态后 quietLingerMs 自动移除；
  // 非 quiet 终态任务最多保留 maxFinished 条（超出删最旧）。运行中任务
  // 永不删。<0 关闭对应策略。删除走 deleteLater——持有方须用 QPointer。
  void setRetention(int maxFinished, int quietLingerMs);
  int maxFinishedRetained() const { return m_maxFinished; }
  int quietLingerMs() const { return m_quietLingerMs; }
  static constexpr int kDefaultMaxFinished = 50;
  static constexpr int kDefaultQuietLingerMs = 5000;

signals:
  void taskAdded(PaleoTask *task);
  void tasksChanged(); // 行集合变化（新增/清理），面板据此重建

protected:
  // 子类只替换调度。终态仍走 queueTaskFinish → applyFinish。
  virtual void dispatch(PaleoTask *task, std::function<QString(PaleoTask *)> work,
                        PaleoTask::Priority priority);

private:
  friend class PaleoTask;
  void onTaskFinished(PaleoTask *task);
  PaleoTask *createTask(const QString &title, const QString &layerId, bool quiet,
                       PaleoTask::Scope scope = PaleoTask::Scope::Document);
  void removeTask(PaleoTask *task);
  void pruneFinished();

  quint64 m_session = 1;
  int m_maxFinished = kDefaultMaxFinished;
  int m_quietLingerMs = kDefaultQuietLingerMs;

  PaleoProjectStore *m_store;
  bool m_shutdownRequested = false;
  qint64 m_nextId = 1;
  QVector<PaleoTask *> m_tasks;
  QSet<PaleoTask *> m_dispatchedTasks; // start / dispatchOnTask 的一次性派发闸
  QThreadPool *m_pool = nullptr; // D4.5 专用工作线程池（初始夹取 4–8，可调 1–8）
};

namespace paleo::tasks {
// 与线程池 worker 同一入口：取消位已置则不调用 work；异常转错误串。
QString runTaskBody(PaleoTask *task, const std::function<QString(PaleoTask *)> &work);
// 与生产回包相同：排队到任务线程的 applyFinish，不在 start() 内同步发 finished。
void queueTaskFinish(PaleoTask *task, const QString &error);
}

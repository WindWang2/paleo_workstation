// 层：数据
#include "paleotaskservice.h"
#include "parallelfor.h"

#include "../metadata/paleoprojectstore.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QElapsedTimer>
#include <QMetaObject>
#include <QPointer>
#include <QThread>
#include <QThreadPool>
#include <QTimer>
#include <memory>

namespace
{
thread_local QThreadPool *g_currentWorkerPool = nullptr;
}

QThreadPool *paleo::tasks::currentWorkerPool()
{
  return g_currentWorkerPool;
}

paleo::tasks::CurrentWorkerPoolScope::CurrentWorkerPoolScope(QThreadPool *pool)
    : m_previous(g_currentWorkerPool)
{
  g_currentWorkerPool = pool;
}

paleo::tasks::CurrentWorkerPoolScope::~CurrentWorkerPoolScope()
{
  g_currentWorkerPool = m_previous;
}

namespace
{
// ETA window: only samples inside the trailing 10 s count toward the rate —
// matches the D2 spec (「10s byte-linear ETA」).
constexpr qint64 kEtaWindowMs = 10 * 1000;

class TaskRunner
{
public:
  TaskRunner(PaleoTask *task, std::function<QString(PaleoTask *)> work)
      : m_task(task), m_work(std::move(work))
  {
  }

  ~TaskRunner()
  {
    // QThreadPool::clear() can discard an unstarted, non-cancellable job at
    // shutdown. It never produced a result and must not publish a success.
    if (!m_claimed.load() && m_task)
      paleo::tasks::queueTaskFinish(m_task.data(),
                                    QObject::tr("任务在执行前已随工作台关闭"));
  }

  static void submit(QThreadPool *pool, PaleoTask *task,
                     std::function<QString(PaleoTask *)> work, PaleoTask::Priority priority)
  {
    auto runner = std::make_shared<TaskRunner>(task, std::move(work));
    const std::weak_ptr<TaskRunner> pending = runner;
    QObject::connect(task, &PaleoTask::cancelAsked, task, [pending] {
      if (const auto runner = pending.lock())
        runner->cancelQueued();
    });
    if (task->cancelRequested()) { // A taskAdded observer can cancel before submission.
      runner->cancelQueued();
      return;
    }
    pool->start([runner, pool] {
      // 任务内并行原语只借本任务所属池；workflow 三段式拿不到 service 指针，
      // 由 worker 入口用线程局部作用域把同一个池传给 paleo::tasks::currentWorkerPool()。
      paleo::tasks::CurrentWorkerPoolScope poolScope(pool);
      runner->run();
    }, static_cast<int>(priority));
  }

private:
  // Cancellation and dequeue compete for exclusive access to the callback.
  // Once cancellation wins, clearing the terminal row is safe even while
  // the pool is still occupied. The queued stub never reads the task again.
  void cancelQueued()
  {
    if (m_claimed.exchange(true))
      return;
    paleo::tasks::queueTaskFinish(m_task.data(), {});
    m_work = {};
  }

  void run()
  {
    if (m_claimed.exchange(true))
      return;
    PaleoTask *t = m_task;
    if (!t)
      return;
    // 排队期间已被取消（工程切换 beginNewSession / 用户取消）：runTaskBody
    // 不跑 work，直接落 Cancelled——旧工程的任务不该在新工程里开始读写。
    // 关停可能拆掉事件循环，排队的 applyFinish 会被丢掉。
    paleo::tasks::queueTaskFinish(t, paleo::tasks::runTaskBody(t, m_work));
  }

  std::atomic_bool m_claimed{false};
  QPointer<PaleoTask> m_task;
  std::function<QString(PaleoTask *)> m_work;
};

void interruptTasks(const QVector<PaleoTask *> &tasks, bool includeApplication)
{
  // cancelAsked synchronously enters workflow callbacks. Capture the original
  // tasks before a callback can remove a peer or register a new-session task.
  QVector<QPointer<PaleoTask>> snapshot;
  snapshot.reserve(tasks.size());
  for (auto *task : tasks)
    if (includeApplication || task->scope() == PaleoTask::Scope::Document)
      snapshot.append(task);
  for (const auto &task : snapshot)
    if (task && task->running())
      task->requestInterruption();
}
} // namespace

namespace paleo::tasks {

QString runTaskBody(PaleoTask *task, const std::function<QString(PaleoTask *)> &work) {
  if (!task || !work || task->cancelRequested())
    return {};
  try {
    return work(task);
  } catch (const std::exception &e) {
    return QString::fromUtf8(e.what());
  } catch (...) {
    return QCoreApplication::translate("PaleoTaskService", "任务内部异常");
  }
}

void queueTaskFinish(PaleoTask *task, const QString &error) {
  if (!task)
    return;
  // applyFinish 是 private/Q_INVOKABLE。字符串调用够得到，不必把 runner 做成友元。
  QMetaObject::invokeMethod(task, "applyFinish", Qt::QueuedConnection, Q_ARG(QString, error));
}

} // namespace paleo::tasks

PaleoTask::PaleoTask(qint64 id, const QString &title, const QString &layerId,
                     QObject *parent)
    : QObject(parent), m_id(id), m_title(title), m_layerId(layerId)
{
  m_clock.start();
}

bool PaleoTask::belongsToSession(const PaleoTaskService *service) const
{
  return !service || m_scope == Scope::Application || m_session == service->session();
}

int PaleoTask::percent() const
{
  if (m_state == State::Succeeded)
    return 100;
  if (m_bytesDone == 0 && m_stagePercent >= 0)
    return qBound(0, m_stagePercent, 100);
  if (m_bytesTotal > 0)
    // 上游回灌 done>total 时钳 100——进度条溢出显示 101% 不是可接受口径。
    return qBound(0, static_cast<int>(m_bytesDone * 100 / m_bytesTotal), 100);
  return -1;
}

QString PaleoTask::etaText() const
{
  if (!running() || m_bytesTotal <= 0 || m_rateBytesPerSec <= 0.0)
    return QStringLiteral("--");
  const qint64 remaining = m_bytesTotal - m_bytesDone;
  if (remaining <= 0)
    return QStringLiteral("--"); // 回灌溢出时剩余为负：不显示「约 1s」
  const double secs = remaining / m_rateBytesPerSec;
  if (secs >= 90.0)
    return tr("约 %1min").arg(QString::number(secs / 60.0, 'f', 1));
  return tr("约 %1s").arg(qMax(1, qRound(secs)));
}

void PaleoTask::requestCancel()
{
  if (!m_cancellable.load())
    return;
  m_explicitCancel.store(true);
  if (!m_cancel.exchange(true))
    emit cancelAsked();
}

void PaleoTask::requestInterruption()
{
  if (m_cancellable.load() && !m_cancel.exchange(true))
    emit cancelAsked();
}

void PaleoTask::discardPublication() {
  if (m_state != State::Succeeded)
    return;
  m_cancel.store(true);
  m_state = State::Cancelled;
  emit changed();
}

void PaleoTask::failPublication(const QString &error) {
  if (m_state != State::Succeeded)
    return;
  m_state = State::Failed;
  m_error = error.isEmpty() ? tr("成果发布失败") : error;
  emit changed();
}

void PaleoTask::finishExternal(const QString &error)
{
  QMetaObject::invokeMethod(
      this,
      [this, error]() {
        if (m_state == State::Running)
          applyFinish(error);
      },
      Qt::QueuedConnection);
}

void PaleoTask::reportBytes(qint64 done, qint64 total)
{
  QMetaObject::invokeMethod(
      this, [this, done, total]() { applyProgress(done, total); },
      Qt::QueuedConnection);
}

void PaleoTask::reportDetail(const QString &detail)
{
  QMetaObject::invokeMethod(
      this, [this, detail]() { applyDetail(detail); }, Qt::QueuedConnection);
}

void PaleoTask::reportStage(const QString &stage, int percent)
{
  const qint64 now = QDateTime::currentMSecsSinceEpoch();
  const qint64 previous = m_lastStageReport.load();
  if (percent < 100 && now - previous < 50)
    return;
  m_lastStageReport.store(now);
  QMetaObject::invokeMethod(
      this, [this, stage, percent]() { applyStage(stage, percent); },
      Qt::QueuedConnection);
}

void PaleoTask::applyProgress(qint64 done, qint64 total)
{
  m_bytesDone = done;
  m_bytesTotal = total;

  const qint64 now = m_clock.elapsed();
  if (!m_etaSamples.empty() && done < m_etaSamples.back().second) {
    m_etaSamples.clear();
    m_rateBytesPerSec = 0.0;
  }
  if (m_etaSamples.empty() || done != m_etaSamples.back().second) {
    m_etaSamples.emplace_back(now, done);
  }
  while (m_etaSamples.size() > 2 &&
         now - m_etaSamples.front().first > kEtaWindowMs)
    m_etaSamples.pop_front();
  if (m_etaSamples.size() >= 2)
  {
    const auto &front = m_etaSamples.front();
    const double secs = (now - front.first) / 1000.0;
    const qint64 delta = done - front.second;
    if (secs > 0.0 && delta > 0)
      m_rateBytesPerSec = delta / secs;
  } else if (done > 0 && now > 1000) {
    m_rateBytesPerSec = done / (now / 1000.0);
  }
  emit changed();
}

void PaleoTask::applyDetail(const QString &detail)
{
  m_detail = detail;
  emit changed();
}

void PaleoTask::applyStage(const QString &stage, int percent)
{
  m_stage = stage;
  m_stagePercent = percent;
  emit changed();
}

void PaleoTask::applyFinish(const QString &error)
{
  if (m_state != State::Running)
    return; // 排队丢弃补偿 / runner 回包双到——终态只落一次
  if (m_cancel.load())
    m_state = State::Cancelled;
  else if (!error.isEmpty())
  {
    m_state = State::Failed;
    m_error = error;
  }
  else
    m_state = State::Succeeded;
  const QPointer<PaleoTask> alive(this);
  emit changed();
  if (!alive)
    return;
  emit finished();
  if (alive && !parent())
    deleteLater();
}

// ---------------------------------------------------------------------------

PaleoTaskService::PaleoTaskService(PaleoProjectStore *store, QObject *parent)
    : QObject(parent), m_store(store)
{
  // D4.5：专用池初始上限夹取 [4,8]——不占 globalInstance 默认（UI 侧仍有自己的
  // 池面），也不被 seismic 任务服务（P5 领地）牵连。
  m_pool = new QThreadPool(); // 无父：析构策略见 ~PaleoTaskService
  // 井道图等数据基座读取各开自己的只读连接，可并行；上限与 setMaxWorkerThreads 一致。
  m_pool->setMaxThreadCount(qBound(4, QThread::idealThreadCount(), 8));
  m_pool->setExpiryTimeout(30 * 1000);
}

PaleoTaskService::~PaleoTaskService()
{
  // 析构前先排空：worker 闭包常捕获服务/仓储裸指针（folderimport 的
  // DataImportService* 等），本服务一走、调用方随即析构依赖对象，仍在跑的
  // worker 就会 use-after-free。不在析构里泵事件（派生/父对象可能已半毁）——
  // AppContext 等宿主应先调 shutdown(…, pumpEvents=true) 显式排空。
  if (!shutdown(kShutdownWaitMs, /*pumpEvents=*/false))
  {
    // 超时兜底（worker 不响应协作取消）：保留旧的孤儿化语义——任务脱父、
    // 池泄漏，queued finish 在拆除期被无害丢弃；绝不在 worker 脚下 delete。
    qWarning("PaleoTaskService: %d worker(s) still running after %d ms — orphaning pool",
             m_pool->activeThreadCount(), kShutdownWaitMs);
    for (PaleoTask *t : m_tasks)
      if (t->running())
        t->setParent(nullptr);
    m_pool = nullptr;
    return;
  }
  // waitForDone does not deliver queued finished signals during destruction.
  // No worker remains here, so its busy lease can be released synchronously.
  if(m_store)for(const auto *task:m_tasks)if(!task->layerId().isEmpty())
    m_store->releaseLayerBusy(task->layerId(),QStringLiteral("task-%1").arg(task->id()));
  delete m_pool;
  m_pool = nullptr;
}

bool PaleoTaskService::shutdown(int timeoutMs, bool pumpEvents)
{
  m_shutdownRequested = true;
  if (!m_pool)
    return true;
  const QPointer<PaleoTaskService> alive(this);
  interruptTasks(m_tasks, true);
  if (!alive)
    return false;
  m_pool->clear(); // 未出队的任务直接丢弃（其闭包随 QRunnable 析构）
  if (!pumpEvents || !QCoreApplication::instance() ||
      QThread::currentThread() != QCoreApplication::instance()->thread())
    return m_pool->waitForDone(timeoutMs);
  // 主线程排空：等待期间泵事件，让 worker 排队回主线程的回包落地；若仍有
  // 调用方 BlockingQueued 回主线程，只阻塞等待会互锁到超时（导入链的旧
  // catInvoke 已移除，此处是通用兜底）。
  QElapsedTimer clock;
  clock.start();
  while (!m_pool->waitForDone(20))
  {
    if (timeoutMs >= 0 && clock.elapsed() > timeoutMs)
      return false;
    QCoreApplication::processEvents(QEventLoop::ExcludeUserInputEvents, 20);
    if (!alive)
      return false;
  }
  return true;
}

PaleoTask *PaleoTaskService::createTask(const QString &title,
                                        const QString &layerId, bool quiet, PaleoTask::Scope scope)
{
  auto *task = new PaleoTask(m_nextId++, title, layerId, this);
  const QPointer<PaleoTaskService> service(this);
  const QPointer<PaleoTask> alive(task);
  task->m_quiet = quiet; // taskAdded 同步发射——必须在 emit 前落位
  task->m_session = m_session;
  task->m_scope = scope;
  m_tasks.append(task);
  // Observers may destroy a task synchronously before it has entered the pool.
  connect(task, &QObject::destroyed, this, [this, task, layerId, id=task->id()] {
    m_tasks.removeAll(task);
    m_dispatchedTasks.remove(task);
    if(m_store && !layerId.isEmpty())m_store->releaseLayerBusy(layerId,QStringLiteral("task-%1").arg(id));
  });
  if (m_store && !layerId.isEmpty())
  {
    // L-02：busy 注册表是按 taskId 的多持有表——同层位多个并发任务（批队列
    // 同层多方法、同文件预取+解码重叠）各自 markLayerBusy(task-N)，终态在
    // onTaskFinished 各自 releaseLayerBusy(task-N)，互不顶替也互不放行。
    m_store->markLayerBusy(layerId, QStringLiteral("task-%1").arg(task->id()),
                           title);
  }
  if (!service || !alive)
    return nullptr;
  connect(task, &PaleoTask::finished, this,
          [this, task]() { onTaskFinished(task); });
  emit taskAdded(task);
  if (!service || !alive)
    return nullptr;
  emit tasksChanged();
  return service ? alive.data() : nullptr;
}

PaleoTask *PaleoTaskService::beginExternal(const QString &title,
                                           const QString &layerId, bool quiet)
{
  const QPointer<PaleoTask> task = createTask(title, layerId, quiet);
  if (!task)
    return nullptr;
  task->applyProgress(0, 100);
  return task.data();
}

PaleoTask *PaleoTaskService::start(const QString &title,
                                   std::function<QString(PaleoTask *)> work,
                                   const QString &layerId, bool quiet)
{
  return start(title, std::move(work), layerId, PaleoTask::Priority::Normal, quiet);
}

PaleoTask *PaleoTaskService::start(const QString &title,
                                   std::function<QString(PaleoTask *)> work,
                                   const QString &layerId, PaleoTask::Priority priority,
                                   bool quiet)
{
  PaleoTask *task = createTask(title, layerId, quiet);
  if (!task)
    return nullptr;
  m_dispatchedTasks.insert(task);
  // QThreadPool 优先级：数值大者先出队（D4.6 预取 Low 不挡用户点击 High）。
  dispatch(task, std::move(work), priority);
  return task;
}

bool PaleoTaskService::dispatchOnTask(PaleoTask *task, std::function<QString(PaleoTask *)> work,
                                      PaleoTask::Priority priority)
{
  if (!task || !work || m_shutdownRequested || !m_tasks.contains(task) ||
      !task->belongsToSession(this) || !task->running() || task->cancelRequested() ||
      m_dispatchedTasks.contains(task))
    return false;
  m_dispatchedTasks.insert(task);
  dispatch(task, std::move(work), priority);
  return true;
}

void PaleoTaskService::dispatch(PaleoTask *task, std::function<QString(PaleoTask *)> work,
                                PaleoTask::Priority priority) {
  TaskRunner::submit(m_pool, task, std::move(work), priority);
}

quint64 PaleoTaskService::beginNewSession()
{
  const quint64 session = ++m_session;
  interruptTasks(m_tasks, false);
  return session;
}

PaleoTask *PaleoTaskService::startApplication(const QString &title,
    std::function<QString(PaleoTask *)> work, PaleoTask::Priority priority, bool quiet) {
  auto *task = createTask(title, {}, quiet, PaleoTask::Scope::Application);
  if (!task) return nullptr;
  m_dispatchedTasks.insert(task);
  dispatch(task, std::move(work), priority);
  return task;
}

void PaleoTaskService::setRetention(int maxFinished, int quietLingerMs)
{
  m_maxFinished = maxFinished;
  m_quietLingerMs = quietLingerMs;
  pruneFinished();
}

int PaleoTaskService::maxWorkerThreads() const
{
  return m_pool->maxThreadCount();
}

void PaleoTaskService::setMaxWorkerThreads(int n)
{
  m_pool->setMaxThreadCount(qBound(1, n, 8));
}

int PaleoTaskService::runningCount() const
{
  int n = 0;
  for (const PaleoTask *t : m_tasks)
    if (t->running())
      ++n;
  return n;
}

void PaleoTaskService::onTaskFinished(PaleoTask *task)
{
  m_dispatchedTasks.remove(task);
  if (m_store && !task->layerId().isEmpty())
  {
    // 每任务恰一次 finished（applyFinish 幂等闸保证）——终态无条件摘掉自己
    // 名下的注册条目；releaseLayerBusy 只动 task-N 自己，不会放行同层位其他
    // 持有者（编辑会话/另一任务）。旧「计数归零才释放」闸是单槽 markLayerFree
    // 时代的遗产：多持有表下它让先终态任务的条目永久驻留（#815 引入的回归，
    // tst_taskservice 同层双任务用例锁定）。
    m_store->releaseLayerBusy(task->layerId(),
                              QStringLiteral("task-%1").arg(task->id()));
  }
  // #164：quiet 任务（切片/解码/预取）每次交互一条，终态后短暂停留供任务页
  // 显示「完成/已取消」，随后自动移除——否则注册表与任务页行数无界增长。
  if (task->quiet() && m_quietLingerMs >= 0)
  {
    const QPointer<PaleoTask> guard(task);
    QTimer::singleShot(m_quietLingerMs, this, [this, guard]() {
      if (guard && !guard->running())
        removeTask(guard.data());
    });
  }
  pruneFinished();
  emit tasksChanged();
}

void PaleoTaskService::removeTask(PaleoTask *task)
{
  const int i = m_tasks.indexOf(task);
  if (i < 0 || task->running())
    return;
  m_tasks.removeAt(i);
  m_dispatchedTasks.remove(task);
  task->deleteLater();
  emit tasksChanged();
}

void PaleoTaskService::pruneFinished()
{
  if (m_maxFinished < 0)
    return;
  int finished = 0;
  for (const PaleoTask *t : m_tasks)
    if (!t->running() && !t->quiet())
      ++finished;
  // m_tasks 按创建序——从头删最旧的终态非 quiet 任务。
  for (int i = 0; i < m_tasks.size() && finished > m_maxFinished;)
  {
    PaleoTask *t = m_tasks[i];
    if (!t->running() && !t->quiet())
    {
      m_tasks.removeAt(i);
      m_dispatchedTasks.remove(t);
      t->deleteLater();
      --finished;
    }
    else
      ++i;
  }
}

void PaleoTaskService::clearFinished()
{
  for (int i = m_tasks.size() - 1; i >= 0; --i)
    if (!m_tasks[i]->running())
    {
      m_dispatchedTasks.remove(m_tasks[i]);
      m_tasks[i]->deleteLater();
      m_tasks.removeAt(i);
    }
  emit tasksChanged();
}

// ITaskDispatcher（PR-1.2）：接口锚点析构，保证 vtable 只在运行时库内生成一份。
ITaskDispatcher::~ITaskDispatcher() = default;

void PaleoTaskService::cancelTask(PaleoTask *task)
{
  if (task)
    task->requestCancel();
}

bool PaleoTaskService::isBusy() const
{
  return runningCount() > 0;
}

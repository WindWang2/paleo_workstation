// 层：数据
#pragma once

#include "workerexceptionsink.h"

#include <QThreadPool>

#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <exception>
#include <functional>
#include <mutex>
#include <type_traits>

namespace paleo::tasks {

// #976：任务内并行只能向同一个 PaleoTaskService 池「借」当前空位，不再裸开
// std::thread。tryStart 失败就在调用线程本地执行——绝不 pool->start 后同步等
// （池被外层任务占满时那会自死锁）。因此并行度是 opportunistic：统一预算优先，
// 忙池自动降级。统一上限承诺以「调用线程本身是该池 worker」为前提（任务内嵌套
// 并行的目标场景）；池外调用时调用线程本身是预算外计算参与者。
//
// 回调契约：正常返回时 fn(part, first, last) 覆盖 [0,count) 的互不重叠连续分区；
// part 是分区号（不是线程号，同一线程可顺序吃多个分区）。所有已启动分区完成后返回；
// 任一分区/借调异常首个重抛。fn 会被并发调用，捕获的可变状态须自行同步。
// parallelFor 不认识 PaleoTask 取消位——需要协作取消的调用方必须在 fn 的细粒度
// 循环内自查停止条件（返回等待也受最长单个 fn 调用约束）。
template <typename Index, typename RangeFn>
void parallelFor(QThreadPool *pool, Index count, int maxWorkers, RangeFn &&fn)
{
  static_assert(std::is_integral_v<Index>, "parallelFor count must be integral");
  static_assert(std::is_invocable_v<RangeFn &, int, Index, Index>,
                "parallelFor fn must be invocable as fn(part, first, last)");
  if (count <= Index{})
    return;

  const Index requested = static_cast<Index>(std::max(1, maxWorkers));
  const int parts = static_cast<int>(std::min<Index>(count, requested));
  const Index partCount = static_cast<Index>(parts);
  const Index base = count / partCount;
  const Index extra = count % partCount;

  struct SpawnSync
  {
    std::mutex mutex;
    std::condition_variable finishedCv;
    int accepted = 0;
    int finished = 0;
  };

  SpawnSync sync;
  std::atomic<int> next{0};
  WorkerExceptionSink errors;

  const auto runParts = [&] {
    for (;;)
    {
      if (errors.failed())
        return;
      const int part = next.fetch_add(1, std::memory_order_relaxed);
      if (part >= parts)
        return;
      const Index p = static_cast<Index>(part);
      const Index first = p * base + std::min(p, extra);
      const Index last = first + base + (p < extra ? Index{1} : Index{0});
      try
      {
        std::invoke(fn, part, first, last);
      }
      catch (...)
      {
        errors.capture(std::current_exception());
      }
    }
  };
  const auto runSpawned = [&] {
    runParts();
    {
      std::lock_guard<std::mutex> lock(sync.mutex);
      ++sync.finished;
      // notify 必须随最后一次 sync 访问一起留在锁内：计数解锁已经满足等待条件，
      // 若锁外再 notify，等待方可先返回并析构 sync（条件变量生命周期 use-after-free）。
      sync.finishedCv.notify_one();
    }
  };

  if (pool)
  {
    for (int lane = 1; lane < parts; ++lane)
    {
      bool started = false;
      try
      {
        started = pool->tryStart(runSpawned);
      }
      catch (...)
      {
        errors.capture(std::current_exception());
        break;
      }
      if (!started)
        break;
      std::lock_guard<std::mutex> lock(sync.mutex);
      ++sync.accepted;
    }
  }

  // 调用线程永远参与：它是本次并行预算的一个外层占用者，也是池满时的兜底。
  runParts();
  {
    std::unique_lock<std::mutex> lock(sync.mutex);
    sync.finishedCv.wait(lock, [&] { return sync.finished >= sync.accepted; });
  }
  errors.rethrowIfAny();
}

namespace detail {
inline QThreadPool *&currentWorkerPoolSlot()
{
  static thread_local QThreadPool *pool = nullptr;
  return pool;
}
} // namespace detail

// PaleoTaskService 在 worker 入口标记当前任务所属池，供 workflow 这类不持有
// service 指针的三段式 compute 复用同一预算。只读查询本身不赋予并行权限：
// 池外线程返回 nullptr，调用方必须接受 parallelFor 的调用线程本地退化。
inline QThreadPool *currentWorkerPool()
{
  return detail::currentWorkerPoolSlot();
}

// RAII 标记/恢复当前 worker 所属池。作用域嵌套时恢复旧值；正常路径由
// PaleoTaskService::TaskRunner 独占使用，业务代码不应手写。
class CurrentWorkerPoolScope
{
public:
  explicit CurrentWorkerPoolScope(QThreadPool *pool)
      : m_previous(detail::currentWorkerPoolSlot())
  {
    detail::currentWorkerPoolSlot() = pool;
  }
  ~CurrentWorkerPoolScope()
  {
    detail::currentWorkerPoolSlot() = m_previous;
  }
  CurrentWorkerPoolScope(const CurrentWorkerPoolScope &) = delete;
  CurrentWorkerPoolScope &operator=(const CurrentWorkerPoolScope &) = delete;

private:
  QThreadPool *m_previous = nullptr;
};

} // namespace paleo::tasks

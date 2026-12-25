// 层：数据
#include "vdbengine.h"

#include <QDeadlineTimer>
#include <QDebug>
#include <QMetaObject>
#include <QMutex>
#include <QMutexLocker>
#include <QPointer>
#include <QQueue>
#include <QString>
#include <QThread>

#include <algorithm>
#include <atomic>
#include <exception>
#include <mutex>
#include <utility>
#include <vector>

#include "vdbgateway.h"

namespace paleo::vdb {
namespace {
constexpr int kLaneCount = 2;
constexpr int kWaitSliceMs = 20;

const VdbError kCancelled{VdbErrorKind::Cancelled, QStringLiteral("VDB job cancelled"), 0};

// 标记“正在进行”；离开作用域（异常也一样）就复位。
struct Running {
  bool &flag;
  explicit Running(bool &flag) : flag(flag) { flag = true; }
  ~Running() { flag = false; }
  Running(const Running &) = delete;
  Running &operator=(const Running &) = delete;
};
} // namespace

bool vdbWaitFor(const std::function<bool()> &cancelled, int milliseconds) {
  // 负数没有意义，而且 -1 在 Qt 里是“永不超时”：一律当作 0，免得空转。
  const QDeadlineTimer deadline(std::max(milliseconds, 0));
  while (!cancelled()) {
    if (deadline.hasExpired()) return true;
    // 剩余毫秒数是向下取整的：补 1 毫秒，免得差一点点不到期却睡 0 毫秒空转。按 64 位比：先窄化再比的话，
    // 超大的毫秒数加 1 会溢出成负数，再变成一次睡不到头的 msleep。
    const auto slice = std::min<qint64>(kWaitSliceMs, deadline.remainingTime() + 1);
    QThread::msleep(static_cast<unsigned long>(slice));
  }
  return false;
}

struct VdbEngineRequest {
  qint64 id = 0; // 0 = 内部控制请求（设置变更），不对外可见
  VdbEngine::Job job;
  VdbEngine::Done done;
  std::shared_ptr<std::atomic_bool> cancel = std::make_shared<std::atomic_bool>(false);
  bool cancellable = true;
  bool finished = false; // 只在引擎所属线程上读写
};

namespace {
VdbError run(const VdbEngineRequest &request, VdbGateway &gateway, const VdbJobContext &context) {
  if (!request.job) return {VdbErrorKind::InvalidInput, QStringLiteral("VDB job is empty"), 0};
  try {
    return request.job(gateway, context);
  } catch (const std::exception &failure) {
    return {VdbErrorKind::RemoteFailure, QString::fromUtf8(failure.what()), 0};
  } catch (...) {
    return {VdbErrorKind::RemoteFailure, QStringLiteral("Unknown VDB job failure"), 0};
  }
}
} // namespace

// 通道线程往引擎所属线程送回调用的活口。引擎析构的第一件事就是在锁里把自己摘掉；通道线程发
// 事件时拿着同一把锁，所以发的时候引擎一定还在。退休通道的线程可能在引擎销毁之后还在跑。
struct VdbEngine::OwnerLink {
  std::mutex mutex;
  QPointer<VdbEngine> owner;
};

// 换设置的交接盒：所属线程写、通道线程读，一把锁隔开。被取走（take）之后盒子作废——之后再改
// 设置要另排一个请求，否则新值写进一个没人再读的对象里就丢了。
struct VdbEngine::SettingsHandoff {
  std::mutex mutex;
  VdbConnectionSettings value;
  bool taken = false;

  // 写进新值；盒子已经被取走就不写，返回 false。
  bool store(const VdbConnectionSettings &settings) {
    const std::lock_guard<std::mutex> lock(mutex);
    if (taken) return false;
    value = settings;
    return true;
  }
  VdbConnectionSettings take() {
    const std::lock_guard<std::mutex> lock(mutex);
    taken = true;
    return value;
  }
};

// 一条通道的请求队列：所属线程投、通道线程取，一把锁隔开。请求进了这个队列就有了着落——要么被执行，
// 要么在线程退出或通道退休时被清点着按取消回报；不靠通道线程的事件循环把“入队”再转一手（事件循环
// 退出之前还派不派发一轮，各平台不一样）。
struct VdbEngine::RequestQueue {
  // front = 放在队首（换设置的内部请求要先于排在后面的作业生效）。
  void push(const std::shared_ptr<VdbEngineRequest> &request, bool front) {
    const QMutexLocker lock(&mutex);
    if (front) pending.prepend(request);
    else pending.enqueue(request);
  }

  // 取下一个；没有了返回空。
  std::shared_ptr<VdbEngineRequest> pop() {
    const QMutexLocker lock(&mutex);
    if (pending.isEmpty()) return {};
    const auto request = pending.head();
    pending.dequeue();
    return request;
  }

  // 把还没开跑的请求全部取走：之后通道线程不会再见到它们。
  QVector<std::shared_ptr<VdbEngineRequest>> takeAll() {
    const QMutexLocker lock(&mutex);
    QVector<std::shared_ptr<VdbEngineRequest>> taken;
    while (!pending.isEmpty()) taken.append(pending.dequeue());
    return taken;
  }

  QMutex mutex;
  QQueue<std::shared_ptr<VdbEngineRequest>> pending; // 由 mutex 保护
};

// 通道线程里的调度器。没有 Q_OBJECT：所有入口都经 QMetaObject::invokeMethod 传进来。
class VdbEngine::Worker : public QObject {
public:
  Worker(VdbLane lane, const std::shared_ptr<OwnerLink> &link, const std::shared_ptr<RequestQueue> &queue)
      : m_link(link), m_lane(lane), m_queue(queue) {}
  ~Worker() override;

  // 叫醒通道线程来取活。重复叫没有副作用：手头有活的时候，多出来的叫醒等它跑完再轮到。
  void wake() { QMetaObject::invokeMethod(this, [this] { pump(); }, Qt::QueuedConnection); }

  VdbGateway gateway;

private:
  // 把 fn 排到引擎所属线程去执行。fn 拿到的引擎指针在真正执行时才判空（那时引擎可能已经销毁）；
  // 引擎正在销毁就什么都不发。只依赖活口：作业把进度回调留到返回之后再调，也摸不到已经销毁的调度器。
  template <class Fn> static void deliver(const std::shared_ptr<OwnerLink> &link, Fn fn) {
    const std::lock_guard<std::mutex> lock(link->mutex);
    if (!link->owner) return;
    QMetaObject::invokeMethod(link->owner.data(),
                              [owner = QPointer<VdbEngine>(link->owner), fn = std::move(fn)]() mutable {
                                if (owner) fn(owner.data());
                              },
                              Qt::QueuedConnection);
  }

  // 一次只取一个请求，然后回到事件循环：排在前面的取消和设置请求先生效。
  void pump() {
    if (m_running) return;
    const auto request = m_queue->pop();
    if (!request) return;
    const Running running(m_running);
    VdbJobContext context;
    context.cancelled = [request] { return request->cancel->load(); };
    context.progress = [link = m_link, id = request->id](const QString &text, qint64 done, qint64 total) {
      deliver(link, [id, text, done, total](VdbEngine *engine) { engine->reportProgress(id, text, done, total); });
    };
    // 作业里的网关调用也要能被取消打断：作业期间把取消检查装到网关上，作业结束就卸掉。
    gateway.setCancelCheck(context.cancelled);
    VdbError error;
    if (request->cancellable && request->cancel->load()) {
      error = kCancelled; // 排队期间被取消：不执行，直接回报
    } else {
      // 作业的返回值原样回报。取消靠作业自己在步骤之间查到并报出；作业返回之后才到的取消
      // 不改写结果——平台已经受理的提交不能被报成取消。
      error = run(*request, gateway, context);
    }
    gateway.setCancelCheck({});
    deliver(m_link, [lane = m_lane, request, error](VdbEngine *engine) {
      engine->complete(lane, request, error);
    });
    QMetaObject::invokeMethod(this, [this] { pump(); }, Qt::QueuedConnection);
  }

  std::shared_ptr<OwnerLink> m_link;
  VdbLane m_lane;
  std::shared_ptr<RequestQueue> m_queue; // 和所属线程共用，见 RequestQueue
  bool m_running = false; // 只在通道线程上读写
};

VdbEngine::Worker::~Worker() {
  // 线程退出时还没轮到的请求：按取消回报，别让调用方干等、busy() 一直为真。
  for (const auto &request : m_queue->takeAll())
    deliver(m_link, [lane = m_lane, request](VdbEngine *engine) { engine->complete(lane, request, kCancelled); });
}

struct VdbEngine::Lane {
  explicit Lane(VdbLane which) : lane(which) {}
  VdbLane lane;
  QThread thread;
  Worker *worker = nullptr; // 活在 thread 里；线程结束时 deleteLater，之后这里是空
  std::shared_ptr<RequestQueue> queue = std::make_shared<RequestQueue>();
  QVector<std::shared_ptr<VdbEngineRequest>> live; // 所属线程这边持有的请求
  std::shared_ptr<SettingsHandoff> pendingSettings; // 所属线程这边持有的“还没被取走的设置盒”
  bool retired = false; // shutdown 没等到它停下：别再碰它的线程，引擎析构时交给 retiredLanes
};

// shutdown 等不到就退休的通道：线程还在跑，不能析构它。这里故意不回收（进程退出时也不析构）——
// 静态对象析构会连带析构 QThread，线程还没停的话 Qt 直接 fatal。
std::vector<std::unique_ptr<VdbEngine::Lane>> &VdbEngine::retiredLanes() {
  static auto *const sink = new std::vector<std::unique_ptr<Lane>>(); // NOLINT(cppcoreguidelines-owning-memory): 故意泄漏，见上
  return *sink;
}

VdbEngine::VdbEngine(QObject *parent) : QObject(parent) {
  m_link = std::make_shared<OwnerLink>();
  m_link->owner = this;
  for (int index = 0; index < kLaneCount; ++index) {
    auto &state = *(m_lanes[index] = std::make_unique<Lane>(static_cast<VdbLane>(index)));
    state.thread.setObjectName(index == 0 ? QStringLiteral("vdb-interactive") : QStringLiteral("vdb-transfer"));
    state.worker = new Worker(state.lane, m_link, state.queue);
    state.worker->moveToThread(&state.thread);
    connect(&state.thread, &QThread::finished, state.worker, &QObject::deleteLater);
    state.thread.start(QThread::LowPriority);
  }
}

VdbEngine::~VdbEngine() {
  shutdown();
  // 析构期间没有事件循环：把 shutdown 未能经队列送达的收尾请求同步回报，
  // 保证未完成请求的 finished/Done 不因 owner 摘除而丢失。
  for (auto &held : m_lanes) {
    if (!held) continue;
    const auto pending = held->live;
    for (const auto &request : pending)
      if (!request->finished) complete(held->lane, request, kCancelled);
  }
  {
    // 先把自己从活口上摘掉：退休通道的线程可能还在跑，之后它发什么都到不了正在销毁的引擎。
    const std::lock_guard<std::mutex> lock(m_link->mutex);
    m_link->owner = nullptr;
  }
  for (auto &held : m_lanes)
    if (held && held->retired) retiredLanes().push_back(std::move(held));
}

void VdbEngine::track(VdbEngine::Lane &state, const std::shared_ptr<VdbEngineRequest> &request, bool front) {
  state.live.append(request);
  state.queue->push(request, front);
  state.worker->wake();
}

void VdbEngine::applySettings(const VdbConnectionSettings &settings) {
  if (m_stopped) return; // 通道的调度器已经随线程销毁，再排请求就是用已释放的内存
  for (auto &held : m_lanes) {
    auto &state = *held;
    // 每条通道手里最多一个还没被取走的设置盒。请求还没执行：后来的改动写进同一个盒子（盖掉
    // 先来的）。请求已经被通道取走——哪怕它的完成回调还没回到这里——就另开一个盒子、再排一个
    // 请求。判定和写入在盒子内部的锁里完成，两边不会交错。
    if (!state.pendingSettings || !state.pendingSettings->store(settings)) {
      const auto box = std::make_shared<SettingsHandoff>();
      box->store(settings);
      state.pendingSettings = box;
      auto request = std::make_shared<VdbEngineRequest>();
      request->cancellable = false;
      request->job = [box](VdbGateway &gateway, const VdbJobContext &) {
        gateway.applySettings(box->take());
        return VdbError{};
      };
      request->done = [this, lane = state.lane, box](const VdbError &) {
        // 只有槽位还是这个盒子才清空；中途被新盒子顶掉的话不动它。
        auto &slot = m_lanes[int(lane)]->pendingSettings;
        if (slot == box) slot.reset();
      };
      track(state, request, true); // 放在队首：排在后面的作业先拿到新设置
    }
  }
}

qint64 VdbEngine::post(VdbLane lane, const Job &job, const Done &done) {
  auto request = std::make_shared<VdbEngineRequest>();
  request->id = m_nextId++;
  request->job = job;
  request->done = done;
  if (m_stopped) {
    // 通道已经停了：不让调用方干等。和其他收尾走同一个入口，finished 信号和完成回调都有。
    const VdbError error{VdbErrorKind::Configuration, QStringLiteral("VDB engine is stopped"), 0};
    const VdbLane target = lane;
    QMetaObject::invokeMethod(this, [this, target, request, error] { complete(target, request, error); },
                              Qt::QueuedConnection);
    return request->id;
  }
  track(*m_lanes[int(lane)], request, false);
  return request->id;
}

void VdbEngine::cancel(qint64 jobId) {
  for (const auto &held : m_lanes)
    for (const auto &request : held->live)
      if (request->id == jobId && !request->finished && request->cancellable) request->cancel->store(true);
}

void VdbEngine::cancelAll() {
  for (const auto &held : m_lanes)
    for (const auto &request : held->live)
      if (!request->finished && request->cancellable) request->cancel->store(true);
}

bool VdbEngine::busy(VdbLane lane) const {
  const auto &live = m_lanes[int(lane)]->live;
  return std::any_of(live.cbegin(), live.cend(),
                     [](const auto &request) { return request->id > 0 && !request->finished; });
}

void VdbEngine::reportProgress(qint64 jobId, const QString &text, qint64 done, qint64 total) {
  // 作业已经结束了才到的进度不往外发：这个作业号在调用方那里已经收尾。
  bool live = false;
  for (const auto &held : m_lanes)
    if (held)
      for (const auto &request : held->live)
        if (request->id == jobId && !request->finished) live = true;
  if (!live) return;
  emit progress(jobId, text, done, total);
}

void VdbEngine::complete(VdbLane lane, const std::shared_ptr<VdbEngineRequest> &request, const VdbError &error) {
  if (request->finished) return; // 同一个请求只回报一次
  request->finished = true;
  m_lanes[int(lane)]->live.removeOne(request);
  // 回调里可能反过来销毁引擎：先发信号，再确认自己还活着才调用回调。
  const QPointer<VdbEngine> alive(this);
  if (request->id > 0) emit finished(request->id, error);
  if (alive && request->done) request->done(error);
}

void VdbEngine::shutdown(int timeoutMs) {
  m_stopped = true;
  cancelAll();
  for (auto &held : m_lanes) {
    auto &state = *held;
    if (state.retired || !state.thread.isRunning()) continue;
    state.thread.quit();
    if (state.thread.wait(timeoutMs)) {
      state.worker = nullptr; // 线程结束时已经 deleteLater，别留悬空指针
      continue;
    }
    qWarning() << "VdbEngine: lane" << state.thread.objectName() << "did not stop within" << timeoutMs << "ms";
    state.retired = true;
    // 它排着的请求等不到执行了：现在就按取消回报，不让它们陪着一个不理会取消的作业干等。正在跑的那个
    // 等它自己结束时照常回报。经队列取，不碰通道线程里的调度器（线程随时可能收尾把它删掉）。
    for (const auto &request : state.queue->takeAll())
      QMetaObject::invokeMethod(this, [this, lane = state.lane, request] { complete(lane, request, kCancelled); },
                                Qt::QueuedConnection);
  }
}

} // namespace paleo::vdb

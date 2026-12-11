// 层：数据
#include "vdbengine.h"

#include <QDebug>
#include <QPointer>
#include <QQueue>
#include <QString>
#include <QThread>

#include <algorithm>
#include <atomic>
#include <exception>
#include <utility>

#include "vdbgateway.h"

namespace paleo::vdb {
namespace {
constexpr int kLaneCount = 2;
constexpr int kWaitSliceMs = 20;

const VdbError kCancelled{VdbErrorKind::Cancelled, QStringLiteral("VDB job cancelled"), 0};
} // namespace

bool vdbWaitFor(const std::function<bool()> &cancelled, int milliseconds) {
  const auto deadline = QDeadlineTimer(milliseconds);
  while (!cancelled()) {
    if (deadline.hasExpired()) return true;
    QThread::msleep(static_cast<unsigned long>(std::min<int>(kWaitSliceMs, deadline.remainingTime() + 1)));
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

// 通道线程里的调度器。没有 Q_OBJECT：所有入口都经 QMetaObject::invokeMethod 传进来。
class VdbEngine::Worker : public QObject {
public:
  Worker(VdbEngine *owner, VdbLane lane) : m_owner(owner), m_lane(lane) {}

  void enqueue(const std::shared_ptr<VdbEngineRequest> &request, bool front) {
    QMetaObject::invokeMethod(this, [this, request, front] {
      if (front) m_queue.prepend(request);
      else m_queue.enqueue(request);
      pump();
    }, Qt::QueuedConnection);
  }

  VdbGateway gateway;

private:
  // 一次只取一个请求，然后回到事件循环：排在前面的取消和设置请求先生效。
  void pump() {
    if (m_running || m_queue.isEmpty()) return;
    m_running = true;
    const auto request = m_queue.dequeue();
    VdbError error;
    if (request->cancellable && request->cancel->load()) {
      error = kCancelled; // 排队期间被取消：不执行，直接回报
    } else {
      VdbJobContext context;
      context.cancelled = [request] { return request->cancel->load(); };
      context.progress = [this, request](const QString &text, qint64 done, qint64 total) {
        const QPointer<VdbEngine> owner = m_owner;
        QMetaObject::invokeMethod(m_owner, [owner, id = request->id, text, done, total] {
          if (owner) owner->reportProgress(id, text, done, total);
        }, Qt::QueuedConnection);
      };
      // 作业的返回值原样回报。取消靠作业自己在步骤之间查到并报出（网关在数据块之间和等待
      // 应答时查）；作业返回之后才到的取消不改写结果——平台已经受理的提交不能被报成取消。
      error = run(*request, gateway, context);
    }
    m_running = false;
    const QPointer<VdbEngine> owner = m_owner;
    QMetaObject::invokeMethod(m_owner, [owner, lane = m_lane, request, error] {
      if (owner) owner->complete(lane, request, error);
    }, Qt::QueuedConnection);
    QMetaObject::invokeMethod(this, [this] { pump(); }, Qt::QueuedConnection);
  }

  QPointer<VdbEngine> m_owner;
  VdbLane m_lane;
  QQueue<std::shared_ptr<VdbEngineRequest>> m_queue;
  bool m_running = false; // 只在通道线程上读写
};

struct VdbEngine::Lane {
  explicit Lane(VdbLane which) : lane(which) {}
  VdbLane lane;
  QThread thread;
  Worker *worker = nullptr; // 活在 thread 里；线程结束时 deleteLater
  QVector<std::shared_ptr<VdbEngineRequest>> live; // 所属线程这边持有的请求
  std::shared_ptr<VdbConnectionSettings> pendingSettings;
};

// shutdown 超时时留下来的通道：线程还在跑，不能析构它，留在进程里直到退出。
std::vector<std::unique_ptr<VdbEngine::Lane>> &VdbEngine::retiredLanes() {
  // QVector 的元素要能拷贝；unique_ptr 不行，所以这里用 std::vector。
  static std::vector<std::unique_ptr<Lane>> sink;
  return sink;
}

VdbEngine::VdbEngine(QObject *parent) : QObject(parent) {
  for (int index = 0; index < kLaneCount; ++index) {
    auto &state = *(m_lanes[index] = std::make_unique<Lane>(static_cast<VdbLane>(index)));
    state.thread.setObjectName(index == 0 ? QStringLiteral("vdb-interactive") : QStringLiteral("vdb-transfer"));
    state.worker = new Worker(this, state.lane);
    state.worker->moveToThread(&state.thread);
    connect(&state.thread, &QThread::finished, state.worker, &QObject::deleteLater);
    state.thread.start(QThread::LowPriority);
  }
}

VdbEngine::~VdbEngine() { shutdown(); }

void VdbEngine::track(VdbEngine::Lane &state, const std::shared_ptr<VdbEngineRequest> &request, bool front) {
  state.live.append(request);
  state.worker->enqueue(request, front);
}

void VdbEngine::applySettings(const VdbConnectionSettings &settings) {
  for (auto &held : m_lanes) {
    auto &state = *held;
    // 每条通道只排一个设置请求；它还没执行时再改设置，就地更新，先后顺序不会颠倒。
    if (!state.pendingSettings) {
      state.pendingSettings = std::make_shared<VdbConnectionSettings>();
      auto request = std::make_shared<VdbEngineRequest>();
      request->cancellable = false;
      const auto inner = state.pendingSettings;
      request->job = [inner](VdbGateway &gateway, const VdbJobContext &) {
        gateway.applySettings(*inner);
        return VdbError{};
      };
      const std::weak_ptr<VdbConnectionSettings> watch = inner;
      request->done = [this, lane = state.lane, watch](const VdbError &) {
        auto &slot = m_lanes[int(lane)]->pendingSettings;
        if (slot == watch.lock()) slot.reset();
      };
      track(state, request, true);
    }
    *state.pendingSettings = settings;
  }
}

qint64 VdbEngine::post(VdbLane lane, const Job &job, const Done &done) {
  auto request = std::make_shared<VdbEngineRequest>();
  request->id = m_nextId++;
  request->job = job;
  request->done = done;
  if (m_stopped) {
    // 通道已经停了：不让调用方干等。
    const VdbError error{VdbErrorKind::Configuration, QStringLiteral("VDB engine is stopped"), 0};
    QMetaObject::invokeMethod(this, [request, error] { if (request->done) request->done(error); },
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
  emit progress(jobId, text, done, total);
}

void VdbEngine::complete(VdbLane lane, const std::shared_ptr<VdbEngineRequest> &request, const VdbError &error) {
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
    if (!held || !held->thread.isRunning()) continue;
    held->thread.quit();
    if (held->thread.wait(timeoutMs)) continue;
    qWarning() << "VdbEngine: lane" << held->thread.objectName() << "did not stop within" << timeoutMs << "ms";
    retiredLanes().push_back(std::move(held));
  }
}

} // namespace paleo::vdb

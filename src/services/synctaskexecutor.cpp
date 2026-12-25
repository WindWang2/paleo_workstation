// 层：数据
#include "synctaskexecutor.h"

#include <QEventLoop>
#include <QThread>
#include <QTimer>

#include <atomic>
#include <memory>
#include <stdexcept>

namespace paleo::tasks {
namespace {

QString readOnlyText() { return QStringLiteral("工程不可写，任务已拒绝"); }
QString busyText() { return QStringLiteral("已有任务在进行，请等待完成或在任务中心取消"); }

TaskVerdict fromTask(const PaleoTask *task, bool ran) {
  TaskVerdict verdict;
  verdict.ran = ran;
  if (!task || task->running()) {
    verdict.stage = QStringLiteral("failure");
    verdict.message = QStringLiteral("任务未在时限内结束");
    return verdict;
  }
  verdict.state = int(task->state());
  verdict.message = task->errorText();
  verdict.accepted = task->state() == PaleoTask::State::Succeeded;
  if (task->state() == PaleoTask::State::Cancelled)
    verdict.stage = QStringLiteral("cancel");
  else if (task->state() == PaleoTask::State::Failed)
    verdict.stage = QStringLiteral("failure");
  else if (task->state() == PaleoTask::State::Succeeded)
    verdict.stage = QStringLiteral("ok");
  else
    verdict.stage = QStringLiteral("failure");
  return verdict;
}

} // namespace

TaskVerdict missingExecutor() {
  TaskVerdict verdict;
  verdict.stage = QStringLiteral("executor");
  verdict.message = QStringLiteral("没有任务服务，已拒绝在当前线程执行");
  return verdict;
}

TaskVerdict verdictFor(PaleoTaskService &executor, Gate gate, const QString &failure,
                       QThread **workerThread) {
  if (workerThread)
    *workerThread = nullptr;
  if (gate == Gate::ReadOnly) {
    TaskVerdict verdict;
    verdict.stage = QStringLiteral("readonly");
    verdict.message = readOnlyText();
    return verdict;
  }
  if (gate == Gate::Busy) {
    TaskVerdict verdict;
    verdict.stage = QStringLiteral("busy");
    verdict.message = busyText();
    return verdict;
  }

  struct GateState {
    std::atomic<bool> ran{false};
    std::atomic<QThread *> worker{nullptr};
    Gate gate = Gate::Failure;
    QString failText;
  };
  auto state = std::make_shared<GateState>();
  state->gate = gate;
  state->failText = failure.isEmpty() ? QStringLiteral("任务失败") : failure;
  QObject cancelHook;
  if (gate == Gate::Cancel) {
    QObject::connect(&executor, &PaleoTaskService::taskAdded, &cancelHook,
                     [](PaleoTask *task) {
                       if (task)
                         task->requestCancel();
                     });
  }
  PaleoTask *task = executor.start(
      QStringLiteral("gated"),
      [state](PaleoTask *) {
        state->worker.store(QThread::currentThread());
        state->ran.store(true);
        if (state->gate == Gate::FailureException)
          throw std::runtime_error("boom");
        if (state->gate == Gate::Failure)
          return state->failText;
        return QString();
      },
      QString(), /*quiet=*/true);
  if (!task) {
    TaskVerdict verdict;
    verdict.stage = QStringLiteral("failure");
    verdict.message = QStringLiteral("任务未能启动");
    return verdict;
  }
  QEventLoop loop;
  QTimer timer;
  timer.setSingleShot(true);
  QObject::connect(task, &PaleoTask::finished, &loop, &QEventLoop::quit);
  QObject::connect(&timer, &QTimer::timeout, &loop, &QEventLoop::quit);
  timer.start(5000);
  loop.exec();
  if (task->running())
    task->requestCancel();
  if (workerThread)
    *workerThread = state->worker.load();
  return fromTask(task, state->ran.load());
}

void SyncTaskExecutor::dispatch(PaleoTask *task, std::function<QString(PaleoTask *)> work,
                                PaleoTask::Priority priority) {
  Q_UNUSED(priority);
  if (!task)
    return;
  if (task->cancelRequested()) {
    queueTaskFinish(task, {});
    return;
  }
  queueTaskFinish(task, runTaskBody(task, work));
}

} // namespace paleo::tasks

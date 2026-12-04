// 层：数据
#pragma once

#include "paleotaskservice.h"

#include <functional>

class QThread;

namespace paleo::tasks {

// 只读、忙、取消、失败的结构化终态。生产执行器与同步测试执行器逐字段一致。
// 缺少执行器不是本结构的一条执行：missingExecutor() 不调用工作、不占界面线程。
struct TaskVerdict {
  QString stage;
  QString message;
  int state = -1; // PaleoTask::State；-1 表示没有任务
  bool ran = false;
  bool accepted = false;
};

enum class Gate { ReadOnly, Busy, Cancel, Failure, FailureException };

TaskVerdict missingExecutor();

// executor 必须是活的生产执行器或 SyncTaskExecutor。只读与忙在 start() 前拒绝；
// 取消与失败进入该执行器自己的 dispatch，终态仍由 applyFinish 判定。
// workerThread 只在工作函数真正进入时写出。
TaskVerdict verdictFor(PaleoTaskService &executor, Gate gate,
                       const QString &failure = {},
                       QThread **workerThread = nullptr);

// 测试可注入的同步执行器。空服务指针不是本类，也不会退回内联工作。
class SyncTaskExecutor : public PaleoTaskService {
public:
  using PaleoTaskService::PaleoTaskService;

protected:
  void dispatch(PaleoTask *task, std::function<QString(PaleoTask *)> work,
                PaleoTask::Priority priority) override;
};

} // namespace paleo::tasks

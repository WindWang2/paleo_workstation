// 层：数据
#pragma once
#include "domain/paleoexport.h"
#include "services/paleotask.h"

#include <QString>
#include <functional>

// services/itaskdispatcher — 任务派发纯接口（PR-1.2）。
// 只提交/取消任务、查询忙闲的调用方依赖本接口，而不依赖 PaleoTaskService
// 的线程池、会话、保留策略与关停细节。方法名沿用 PaleoTaskService 的真实
// 派发入口 start / beginExternal（即方案中的 submitTask）；cancelTask 转发到
// PaleoTask::requestCancel（服务本身没有按 id 取消的入口）；isBusy 等价于
// runningCount() > 0。PaleoTaskService 实现本接口，既有 start 等成员函数
// 签名与行为不变（不改为 virtual，避免改动既有 vtable 布局）。
class PALEO_RUNTIME_HOST_EXPORT ITaskDispatcher
{
public:
  virtual ~ITaskDispatcher();

  // 同 PaleoTaskService::start（quiet=true：注册/可取消，但不拉起任务中心）。
  virtual PaleoTask *start(const QString &title,
                           std::function<QString(PaleoTask *)> work,
                           const QString &layerId = QString(), bool quiet = false) = 0;
  // 同 PaleoTaskService::start 带优先级重载。
  virtual PaleoTask *start(const QString &title,
                           std::function<QString(PaleoTask *)> work,
                           const QString &layerId, PaleoTask::Priority priority,
                           bool quiet = false) = 0;
  // 同 PaleoTaskService::beginExternal：外部驱动任务，不占线程池。
  virtual PaleoTask *beginExternal(const QString &title,
                                   const QString &layerId = QString(),
                                   bool quiet = false) = 0;
  // 请求取消一个由本派发器创建的任务；task 为空时无操作。
  virtual void cancelTask(PaleoTask *task) = 0;
  // 是否仍有运行中/排队任务（runningCount() > 0）。
  virtual bool isBusy() const = 0;
};

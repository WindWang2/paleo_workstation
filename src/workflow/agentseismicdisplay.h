// 层：功能
#pragma once
#include "domain/paleoexport.h"
#include <QJsonObject>
#include <QObject>
#include <QPointer>
#include <QString>
#include <functional>

// 宿主访问接口（Access）见 services/agentseismicdisplayaccess.h（数据层纯 Qt
// 契约——视图层实现时不反向 include 功能层；命名空间同为
// paleo::agent::seismicdisplay，本头内直接使用）。
#include "../services/agentseismicdisplayaccess.h"

// workflow/agentseismicdisplay.h — L2：原生地震剖面导航与显示原子的功能层编排器。
//
// 生产实现落 ui/agentseismicdisplayadapter（视图侧句柄/回执/token + 主剖面
// dock 的 typed 应用层），由组装根注入——功能层不出现 QtWidgets/视图符号
//（层契约）。本层只编排：工具合同校验（ai/chat/seismicdisplaytools 严格档）、
// provider 可用性、单在途 select_slice + 迟到回执按代次丢弃。同步工具
//（list/get/set_*/clear）直接委托 Access 的回执。
//
// 效果边界：list/get 恒 Read；select_slice/set_*/clear_overrides 恒
// Read|Presentation——效果门在 runner 用 live context 复核
//（aichattoolrunner_seismicdisplay），本层不放宽任何全局规则。

namespace paleo::agent::seismicdisplay {

// 结果契约：payload 带 ok 与 contract；失败时 code 为稳定机器码。
QJsonObject seismicDisplayResult(bool ok, const QString &code, const QJsonObject &facts = {});

class PALEO_DOMAIN_WORKFLOW_EXPORT AgentSeismicDisplay : public QObject {
  Q_OBJECT
public:
  explicit AgentSeismicDisplay(QObject *parent = nullptr);
  ~AgentSeismicDisplay() override = default;

  // 宿主安装（owner 守卫寿命；成对供给，无 owner 按未安装处理）。
  void setAccess(Access *access, QObject *owner);

  // readiness 共用的存在性/可用性判定：空串 = 可用。
  QString unavailabilityReason(const QString &name) const;

  using Completion = std::function<void(bool ok, const QJsonObject &payload)>;

  // 执行一个地震剖面导航与显示原子。done 在 GUI 线程回调恰一次（同步工具在
  // 本调用栈内联回调——最终异步投递由 runner 的 finishActive 承担）；
  // select_slice 同刻只允许一个在途——新 run 作废旧请求（旧 done 不再触发），
  // cancel() 同理。
  void run(const QString &name, const QJsonObject &args, const Completion &done);
  // 宿主/会话失效：丢弃在途 select（不回调——调用方自行回报 stale）。
  void cancel();

private:
  void finishSelect(quint64 serial, const QJsonObject &payload);
  // 供给 owner 消失：作废在途登记（不回调，见 setAccess 注释）。
  void ownerGone();

  Access *m_access = nullptr;
  QPointer<QObject> m_accessOwner;
  quint64 m_requestSerial = 0;  // 单调；每个在途 select 持有自己的代次
  quint64 m_activeSerial = 0;   // 0 = 无在途 select
  Completion m_activeDone;
  int m_generation = 0;         // cancel()/析构 ++：作废迟到回调
};
} // namespace paleo::agent::seismicdisplay

// 层：功能
#pragma once
#include "domain/paleoexport.h"
#include <QJsonObject>
#include <QObject>
#include <QPointer>
#include <QString>
#include <functional>

#include "../services/agentwellsectiondisplayaccess.h"

// workflow/agentwellsectiondisplay.h — M2：已加载连井图件显示与结构化检查
// 原子的功能层编排器。
//
// 生产实现落 ui/agentwellsectiondisplayadapter（视图侧句柄/回执/token +
// WellSectionPanel 的 typed 显示层），由组装根注入——功能层不出现 QtWidgets
// 或 ui/ include（层契约）。本层只编排：工具合同校验（ai/chat/
// wellsectiondisplaytools 严格档）、provider 可用性、生命周期与单次回调守卫。
//
// 效果边界：list / get / inspect 恒 Read；set_layout / set_tracks / set_datum /
// set_window / clear_overrides 恒 Read|Presentation——效果门在 runner 用 live
// context 复核（aichattoolrunner_wellsectiondisplay）。

namespace paleo::agent::wellsectiondisplay {

QJsonObject wellSectionDisplayResult(bool ok, const QString &code,
                                     const QJsonObject &facts = {});

class PALEO_DOMAIN_MAPPING_WF_EXPORT AgentWellSectionDisplay : public QObject {
  Q_OBJECT
public:
  explicit AgentWellSectionDisplay(QObject *parent = nullptr);
  ~AgentWellSectionDisplay() override = default;

  // 宿主安装（owner 守卫寿命；成对供给，无 owner 按未安装处理）。
  void setAccess(Access *access, QObject *owner);

  // readiness 共用的存在性/可用性判定：空串 = 可用。
  QString unavailabilityReason(const QString &name) const;

  using Completion = std::function<void(bool ok, const QJsonObject &payload)>;

  // 执行一个连井图件只读检查或显示修改原子。done 在 GUI 线程恰回调一次。
  void run(const QString &name, const QJsonObject &args, const Completion &done);
  // 宿主/会话失效：推进代次并通知适配器清理在途回执登记。
  void cancel();

private:
  void ownerGone();

  Access *m_access = nullptr;
  QPointer<QObject> m_accessOwner;
  int m_generation = 0;
};

} // namespace paleo::agent::wellsectiondisplay

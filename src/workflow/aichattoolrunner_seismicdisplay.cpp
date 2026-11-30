// 层：功能
// workflow/aichattoolrunner_seismicdisplay.cpp — L2：七个地震剖面导航与显示原子的
// runner 分支。宿主效果门（查询 Read / 导航与显示修改 Read|Presentation）在委托前
// 用 live context 复核（文档/世代/只读/写锁/恢复态——模型无法经实参自授）；嵌套
// 参数的严格档与 readiness 共用 ai/chat/seismicdisplaytools 的同一实现。异步取片
// 经编排层回调回 finishActive（#281 纪律：迟到回执按世代/调用号作废，不产生第二
// 终态）。取消/interrupt 只作废本任务回执（编排层 cancel），不取消用户随后发起
// 的导航，不回滚已发生的显示事实。
#include "aichattoolrunner.h"
#include "agentseismicdisplay.h"
#include "ai/chat/seismicdisplaytools.h"
#include "capabilityhost.h"
#include "services/hostcallcontext.h"

void AiChatToolRunner::setSeismicDisplay(paleo::agent::seismicdisplay::AgentSeismicDisplay *display,
                                         QObject *owner) {
  // owner 与 display 成对供给：无 owner 的供给无法守卫寿命，按未安装处理
  //（诚实缺位优于悬垂可用性）。
  if (display && !owner)
    display = nullptr;
  if (m_seismicDisplay == display && m_seismicDisplayOwner == owner)
    return;
  if (m_seismicDisplay)
    m_seismicDisplay->cancel(); // 旧供给的在途取片回执作废（不回调）
  m_seismicDisplay = display;
  m_seismicDisplayOwner = owner;
  ++m_bindingRevision;
  invalidateContext(); // 供给变化即作废在途资格判断与排队调用
}

void AiChatToolRunner::runSeismicDisplayTool(const QString &name, const QJsonObject &args) {
  namespace display = paleo::agent::seismicdisplay;
  const auto fail = [this](const QString &code) {
    finishActive(false, QJsonObject{{QStringLiteral("ok"), false},
                                    {QStringLiteral("code"), code},
                                    {QStringLiteral("contract"),
                                     QLatin1String(display::kContract)}});
  };
  if (!m_seismicDisplay || m_seismicDisplayOwner.isNull())
    return fail(QStringLiteral("seismic_display_provider_unavailable"));
  // 嵌套/关系约束（与 readiness 同一实现）。
  {
    QString field;
    const QString code = display::validateSeismicDisplayArguments(name, args, &field);
    if (!code.isEmpty()) {
      QJsonObject payload{{QStringLiteral("ok"), false},
                          {QStringLiteral("code"), code},
                          {QStringLiteral("contract"), QLatin1String(display::kContract)}};
      if (!field.isEmpty())
        payload.insert(QStringLiteral("field"), field);
      finishActive(false, payload);
      return;
    }
  }
  // 效果随工具静态划分：查询 Read；导航与显示修改 Read|Presentation。宿主门用
  // live context 复核（文档/世代/只读/写锁/恢复态），模型无法经实参自授——
  // 临时显示不是绕开 Presentation 的理由。
  const unsigned effects = display::isSeismicDisplayMutationTool(name)
                               ? unsigned(paleo::host::Read | paleo::host::Presentation)
                               : unsigned(paleo::host::Read);
  if (!m_context.capabilityHost)
    return fail(QStringLiteral("host_unavailable"));
  const QPointer<AiChatToolRunner> guard(this);
  const auto live = m_context.capabilityHost->context();
  if (!guard)
    return;
  auto expected = live;
  expected.documentId = m_context.documentId;
  expected.epoch = m_context.documentEpoch;
  const QString denied = paleo::host::checkContext(live, expected, effects);
  if (!denied.isEmpty())
    return fail(denied);
  const int generation = m_generation;
  const QString callId = m_activeCall.id;
  m_seismicDisplay->run(
      name, args,
      [this, guard, generation, callId](bool ok, const QJsonObject &payload) {
        // 回执恰一次；已取消/作废/串台的迟到回执不回灌。
        if (!guard || generation != m_generation || !m_active || m_activeCall.id != callId)
          return;
        finishActive(ok, payload);
      });
}

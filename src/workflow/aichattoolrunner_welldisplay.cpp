// 层：功能
// workflow/aichattoolrunner_welldisplay.cpp — K2：七个井曲线视图显示原子的
// runner 分支。宿主效果门（查询 Read / 显示修改 Read|Presentation）在委托前
// 用 live context 复核（文档/世代/只读/写锁/恢复态——模型无法经实参自授）；
// 嵌套参数的严格档与 readiness 共用 ai/chat/welldisplaytools 的同一实现。
// 异步打开（真实 LAS 装配）经编排层回调回 finishActive（#281 纪律：迟到回执
// 按世代/调用号作废，不产生第二终态）。取消/interrupt 只作废本任务请求
//（编排层 cancel），不改变已发生的页面打开事实。
#include "aichattoolrunner.h"
#include "agentwelldisplay.h"
#include "ai/chat/welldisplaytools.h"
#include "capabilityhost.h"
#include "services/hostcallcontext.h"

void AiChatToolRunner::setWellDisplay(paleo::agent::welldisplay::AgentWellDisplay *display,
                                      QObject *owner) {
  // owner 与 display 成对供给：无 owner 的供给无法守卫寿命，按未安装处理
  //（诚实缺位优于悬垂可用性）。
  if (display && !owner)
    display = nullptr;
  if (m_wellDisplay == display && m_wellDisplayOwner == owner)
    return;
  if (m_wellDisplay)
    m_wellDisplay->cancel(); // 旧供给的在途打开作废（不回调）
  m_wellDisplay = display;
  m_wellDisplayOwner = owner;
  ++m_bindingRevision;
  invalidateContext(); // 供给变化即作废在途资格判断与排队调用
}

void AiChatToolRunner::runWellDisplayTool(const QString &name, const QJsonObject &args) {
  namespace display = paleo::agent::welldisplay;
  const auto fail = [this](const QString &code) {
    finishActive(false, QJsonObject{{QStringLiteral("ok"), false},
                                    {QStringLiteral("code"), code},
                                    {QStringLiteral("contract"),
                                     QLatin1String(display::kContract)}});
  };
  if (!m_wellDisplay || m_wellDisplayOwner.isNull())
    return fail(QStringLiteral("well_display_provider_unavailable"));
  // 嵌套/关系约束（与 readiness 同一实现）。
  {
    QString field;
    const QString code = display::validateWellDisplayArguments(name, args, &field);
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
  // 效果随工具静态划分：查询/打开 Read；显示修改 Read|Presentation。宿主门用
  // live context 复核（文档/世代/只读/写锁/恢复态），模型无法经实参自授——
  // 临时显示不是绕开 Presentation 的理由。
  const unsigned effects = display::isWellDisplayMutationTool(name)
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
  display::AgentWellDisplay::Environment environment;
  environment.catalog = m_context.catalog;
  m_wellDisplay->run(
      name, args, environment,
      [this, guard, generation, callId](bool ok, const QJsonObject &payload) {
        // 回执恰一次；已取消/作废/串台的迟到回执不回灌（cancel 走编排层请求
        // 代次，不误杀普通 UI 对同一预览页的合法读取）。
        if (!guard || generation != m_generation || !m_active || m_activeCall.id != callId)
          return;
        finishActive(ok, payload);
      });
}

// 层：功能
// workflow/aichattoolrunner_wellsectiondisplay.cpp — M2：八个连井图件显示与
// 结构化检查原子的 runner 分支。宿主效果门（list/get/inspect 恒 Read；
// set_*/clear_overrides 恒 Read|Presentation）在委托前用 live context 复核，
// 参数严格档与 readiness 共用 ai/chat/wellsectiondisplaytools 的同一实现。
#include "aichattoolrunner.h"
#include "agentwellsectiondisplay.h"
#include "ai/chat/wellsectiondisplaytools.h"
#include "capabilityhost.h"
#include "services/hostcallcontext.h"

void AiChatToolRunner::setWellSectionDisplay(
    paleo::agent::wellsectiondisplay::AgentWellSectionDisplay *display, QObject *owner) {
  if (display && !owner)
    display = nullptr;
  if (m_wellSectionDisplay == display && m_wellSectionDisplayOwner == owner)
    return;
  if (m_wellSectionDisplay && !m_wellSectionDisplayOwner.isNull())
    m_wellSectionDisplay->cancel();
  m_wellSectionDisplay = display;
  m_wellSectionDisplayOwner = owner;
  ++m_bindingRevision;
  invalidateContext();
}

void AiChatToolRunner::runWellSectionDisplayTool(const QString &name, const QJsonObject &args) {
  namespace display = paleo::agent::wellsectiondisplay;
  const auto fail = [this](const QString &code) {
    finishActive(false, QJsonObject{{QStringLiteral("ok"), false},
                                    {QStringLiteral("code"), code},
                                    {QStringLiteral("contract"),
                                     QLatin1String(display::kContract)}});
  };
  if (!m_wellSectionDisplay || m_wellSectionDisplayOwner.isNull())
    return fail(QStringLiteral("wellsection_display_provider_unavailable"));
  {
    QString field;
    const QString code = display::validateWellSectionDisplayArguments(name, args, &field);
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
  const unsigned effects = display::isWellSectionDisplayMutationTool(name)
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
  m_wellSectionDisplay->run(
      name, args,
      [this, guard, generation, callId](bool ok, const QJsonObject &payload) {
        if (!guard || generation != m_generation || !m_active || m_activeCall.id != callId)
          return;
        finishActive(ok, payload);
      });
}

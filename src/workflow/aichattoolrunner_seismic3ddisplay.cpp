// 层：功能
// workflow/aichattoolrunner_seismic3ddisplay.cpp — M5：八个三维显示/缓存检查原子的
// 精确 Runner 分支；效果门使用 live Host context，模型不能借临时显示绕过 Presentation。
#include "aichattoolrunner.h"
#include "agentseismic3ddisplay.h"
#include "ai/chat/seismic3ddisplaytools.h"
#include "capabilityhost.h"
#include "services/hostcallcontext.h"

void AiChatToolRunner::setSeismic3DDisplay(
    paleo::agent::seismic3ddisplay::AgentSeismic3DDisplay *display, QObject *owner)
{
    if (display && !owner)
        display = nullptr;
    if (m_seismic3DDisplay == display && m_seismic3DDisplayOwner == owner)
        return;
    if (m_seismic3DDisplay)
        m_seismic3DDisplay->cancel();
    m_seismic3DDisplay = display;
    m_seismic3DDisplayOwner = owner;
    ++m_bindingRevision;
    invalidateContext();
}

void AiChatToolRunner::runSeismic3DDisplayTool(const QString &name, const QJsonObject &args)
{
    namespace display = paleo::agent::seismic3ddisplay;
    const auto fail = [this](const QString &code) {
        finishActive(false, QJsonObject{{QStringLiteral("ok"), false},
                                        {QStringLiteral("code"), code},
                                        {QStringLiteral("contract"),
                                         QLatin1String(display::kContract)}});
    };
    if (!m_seismic3DDisplay || m_seismic3DDisplayOwner.isNull())
        return fail(QStringLiteral("seismic3d_display_provider_unavailable"));
    {
        QString field;
        const QString code = display::validateSeismic3DDisplayArguments(name, args, &field);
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
    const unsigned effects = display::isSeismic3DDisplayMutationTool(name)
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
    m_seismic3DDisplay->run(
        name, args,
        [this, guard, generation, callId](bool ok, const QJsonObject &payload) {
            if (!guard || generation != m_generation || !m_active || m_activeCall.id != callId)
                return;
            finishActive(ok, payload);
        });
}

// 层：功能
#include "agentseismic3ddisplay.h"

#include <QTimer>

#include <algorithm>

#include "ai/chat/seismic3ddisplaytools.h"

namespace paleo::agent::seismic3ddisplay {

QJsonObject seismic3DDisplayResult(bool ok, const QString &code, const QJsonObject &facts) {
    QJsonObject out = facts;
    out.insert(QStringLiteral("ok"), ok);
    out.insert(QStringLiteral("contract"), QLatin1String(kContract));
    if (!code.isEmpty())
        out.insert(QStringLiteral("code"), code);
    return out;
}

AgentSeismic3DDisplay::AgentSeismic3DDisplay(QObject *parent) : QObject(parent) {
    m_deadline = new QTimer(this);
    m_deadline->setSingleShot(true);
    connect(m_deadline, &QTimer::timeout, this, [this] {
        if (m_activeSerial == 0)
            return;
        const quint64 serial = m_activeSerial;
        const quint64 generation = m_activeGeneration;
        finishMutation(serial, generation,
                       seismic3DDisplayResult(false, QStringLiteral("mutation_timeout"),
                                              {{QStringLiteral("accepted"), true},
                                               {QStringLiteral("applied"),
                                                QJsonValue(QJsonValue::Null)},
                                               {QStringLiteral("presented"), false}}));
    });
}

AgentSeismic3DDisplay::~AgentSeismic3DDisplay() {
    if (m_access)
        m_access->cancelPending();
    clearActive();
}

void AgentSeismic3DDisplay::setAccess(Access *access, QObject *owner) {
    if (m_access == access && m_accessOwner == owner)
        return;
    if (m_access)
        m_access->cancelPending();
    clearActive();
    ++m_generation;
    if (!m_accessOwner.isNull())
        disconnect(m_accessOwner, &QObject::destroyed, this, nullptr);
    m_access = access;
    m_accessOwner = owner;
    if (owner) {
        connect(owner, &QObject::destroyed, this, [this] {
            if (m_accessOwner.isNull()) {
                m_access = nullptr;
                clearActive();
                ++m_generation;
            }
        });
    }
}

QString AgentSeismic3DDisplay::unavailabilityReason(const QString &name) const {
    if (!m_access || m_accessOwner.isNull())
        return QStringLiteral("seismic3d_display_provider_unavailable");
    const QString reason = m_access->unavailabilityReason(name);
    return reason.isEmpty() ? QString() : reason;
}

void AgentSeismic3DDisplay::run(const QString &name, const QJsonObject &args,
                                 const Completion &done) {
    if (!done)
        return;
    if (!isSeismic3DDisplayTool(name)) {
        done(false, seismic3DDisplayResult(false, QStringLiteral("tool_not_found")));
        return;
    }
    QString field;
    const QString validation = validateSeismic3DDisplayArguments(name, args, &field);
    if (!validation.isEmpty()) {
        QJsonObject payload = seismic3DDisplayResult(false, validation);
        if (!field.isEmpty())
            payload.insert(QStringLiteral("field"), field);
        done(false, payload);
        return;
    }
    if (!m_access || m_accessOwner.isNull()) {
        done(false, seismic3DDisplayResult(
                        false, QStringLiteral("seismic3d_display_provider_unavailable")));
        return;
    }
    if (isSeismic3DDisplayMutationTool(name)) {
        if (m_activeSerial != 0) {
            done(false, seismic3DDisplayResult(false, QStringLiteral("busy"),
                                               {{QStringLiteral("active_tool"), m_activeTool}}));
            return;
        }
        QJsonObject patch = args;
        patch.remove(QStringLiteral("view_ref"));
        patch.remove(QStringLiteral("content_ref"));
        patch.remove(QStringLiteral("state_token"));
        const QJsonObject sync = dispatchMutation(
            name, args.value(QStringLiteral("view_ref")).toString(),
            args.value(QStringLiteral("content_ref")).toString(),
            args.value(QStringLiteral("state_token")).toString(), patch, done);
        if (!sync.isEmpty()) {
            const bool ok = sync.value(QStringLiteral("ok")).toBool();
            done(ok, sync);
        }
        return;
    }
    QJsonObject payload;
    if (name == QLatin1String(kViewListTool))
        payload = m_access->list(args);
    else if (name == QLatin1String(kViewGetTool))
        payload = m_access->get(args.value(QStringLiteral("view_ref")).toString(), args);
    else
        payload = m_access->inspect(args);
    if (!payload.contains(QStringLiteral("contract")))
        payload.insert(QStringLiteral("contract"), QLatin1String(kContract));
    done(payload.value(QStringLiteral("ok")).toBool(), payload);
}

QJsonObject AgentSeismic3DDisplay::dispatchMutation(
    const QString &name, const QString &viewRef, const QString &contentRef,
    const QString &stateToken, const QJsonObject &patch, const Completion &done) {
    const quint64 serial = ++m_requestSerial;
    const quint64 generation = m_generation;
    m_activeSerial = serial;
    m_activeGeneration = generation;
    m_activeTool = name;
    m_activeDone = done;
    m_deadline->start(m_mutationDeadlineMs);

    auto completion = [this, serial, generation](const QJsonObject &payload) {
        finishMutation(serial, generation, payload);
    };
    QJsonObject sync;
    if (name == QLatin1String(kSetCameraTool))
        sync = m_access->setCamera(viewRef, contentRef, stateToken, patch, completion);
    else if (name == QLatin1String(kSetRenderTool))
        sync = m_access->setRender(viewRef, contentRef, stateToken, patch, completion);
    else if (name == QLatin1String(kSetTransferTool))
        sync = m_access->setTransfer(viewRef, contentRef, stateToken, patch, completion);
    else if (name == QLatin1String(kSetOverlaysTool))
        sync = m_access->setOverlays(viewRef, contentRef, stateToken, patch, completion);
    else if (name == QLatin1String(kClearOverridesTool))
        sync = m_access->clearOverrides(viewRef, contentRef, stateToken, completion);

    if (!sync.isEmpty()) {
        // Synchronous terminal: the access contract forbids calling done too.
        clearActive();
        return sync;
    }
    // If access called completion synchronously, m_activeSerial is already zero.
    return {};
}

void AgentSeismic3DDisplay::finishMutation(quint64 serial, quint64 generation,
                                            const QJsonObject &payload) {
    if (serial == 0 || serial != m_activeSerial || generation != m_activeGeneration ||
        generation != m_generation)
        return;
    Completion done = m_activeDone;
    clearActive();
    QJsonObject out = payload;
    if (!out.contains(QStringLiteral("contract")))
        out.insert(QStringLiteral("contract"), QLatin1String(kContract));
    if (done)
        done(out.value(QStringLiteral("ok")).toBool(), out);
}

void AgentSeismic3DDisplay::clearActive() {
    if (m_deadline)
        m_deadline->stop();
    m_activeSerial = 0;
    m_activeGeneration = 0;
    m_activeDone = {};
    m_activeTool.clear();
}

void AgentSeismic3DDisplay::cancel() {
    if (m_access)
        m_access->cancelPending();
    clearActive();
    ++m_generation;
}

void AgentSeismic3DDisplay::ownerGone() {
    m_access = nullptr;
    m_accessOwner = nullptr;
    clearActive();
    ++m_generation;
}

void AgentSeismic3DDisplay::setMutationDeadlineMs(int ms) {
    if (ms <= 0) {
        m_mutationDeadlineMs = kMutationDeadlineMs;
        return;
    }
    m_mutationDeadlineMs = std::min(ms, kMutationDeadlineMs);
    if (m_activeSerial != 0)
        m_deadline->start(m_mutationDeadlineMs);
}

} // namespace paleo::agent::seismic3ddisplay

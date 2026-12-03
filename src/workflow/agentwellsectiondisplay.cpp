// 层：功能
#include "agentwellsectiondisplay.h"
#include "../ai/chat/wellsectiondisplaytools.h"

// workflow/agentwellsectiondisplay.cpp — M2：连井图件显示与结构化检查编排实现。

namespace paleo::agent::wellsectiondisplay {

QJsonObject wellSectionDisplayResult(bool ok, const QString &code,
                                     const QJsonObject &facts) {
  QJsonObject payload;
  payload.insert(QStringLiteral("ok"), ok);
  payload.insert(QStringLiteral("contract"), QLatin1String(kContract));
  if (!code.isEmpty())
    payload.insert(QStringLiteral("code"), code);
  for (auto it = facts.constBegin(); it != facts.constEnd(); ++it)
    payload.insert(it.key(), it.value());
  return payload;
}

AgentWellSectionDisplay::AgentWellSectionDisplay(QObject *parent) : QObject(parent) {}

void AgentWellSectionDisplay::setAccess(Access *access, QObject *owner) {
  if (access && !owner)
    access = nullptr; // 无 owner 无法守卫寿命：诚实缺位优于悬垂可用性
  if (m_access && (m_access != access || m_accessOwner != owner))
    cancel();
  m_access = access;
  m_accessOwner = owner;
  if (m_accessOwner)
    connect(m_accessOwner, &QObject::destroyed, this, &AgentWellSectionDisplay::ownerGone,
            Qt::UniqueConnection);
}

void AgentWellSectionDisplay::ownerGone() {
  ++m_generation;
  m_access = nullptr;
}

QString AgentWellSectionDisplay::unavailabilityReason(const QString &name) const {
  if (!isWellSectionDisplayTool(name))
    return QStringLiteral("tool_not_found");
  if (!m_access || m_accessOwner.isNull())
    return QStringLiteral("wellsection_display_provider_unavailable");
  return m_access->unavailabilityReason(name);
}

void AgentWellSectionDisplay::cancel() {
  ++m_generation;
  if (m_access && !m_accessOwner.isNull())
    m_access->cancelPending();
}

void AgentWellSectionDisplay::run(const QString &name, const QJsonObject &args,
                                  const Completion &done) {
  if (!isWellSectionDisplayTool(name) || !done) {
    if (done)
      done(false, wellSectionDisplayResult(false, QStringLiteral("tool_not_found")));
    return;
  }
  {
    QString field;
    const QString code = validateWellSectionDisplayArguments(name, args, &field);
    if (!code.isEmpty()) {
      QJsonObject facts;
      if (!field.isEmpty())
        facts.insert(QStringLiteral("field"), field);
      done(false, wellSectionDisplayResult(false, code, facts));
      return;
    }
  }
  if (!m_access || m_accessOwner.isNull()) {
    done(false, wellSectionDisplayResult(false, QStringLiteral("wellsection_display_provider_unavailable")));
    return;
  }
  if (const QString reason = m_access->unavailabilityReason(name); !reason.isEmpty()) {
    done(false, wellSectionDisplayResult(false, reason));
    return;
  }

  const QString viewRef = args.value(QStringLiteral("view_ref")).toString();
  const QString contentRef = args.value(QStringLiteral("content_ref")).toString();
  const QString stateToken = args.value(QStringLiteral("state_token")).toString();

  QJsonObject payload;
  if (name == QLatin1String(kViewListTool))
    payload = m_access->list(args);
  else if (name == QLatin1String(kViewGetTool)) {
    QJsonObject pageArgs;
    for (const char *key : {"section_page", "page_cursor", "page_size"})
      if (args.contains(QLatin1String(key)))
        pageArgs.insert(QLatin1String(key), args.value(QLatin1String(key)));
    payload = m_access->get(viewRef, pageArgs);
  } else if (name == QLatin1String(kViewInspectTool))
    payload = m_access->inspect(viewRef, contentRef, stateToken, args);
  else if (name == QLatin1String(kSetLayoutTool))
    payload = m_access->setLayout(viewRef, contentRef, stateToken, args);
  else if (name == QLatin1String(kSetTracksTool))
    payload = m_access->setTracks(viewRef, contentRef, stateToken, args);
  else if (name == QLatin1String(kSetDatumTool))
    payload = m_access->setDatum(viewRef, contentRef, stateToken, args);
  else if (name == QLatin1String(kSetWindowTool))
    payload = m_access->setWindow(viewRef, contentRef, stateToken, args);
  else
    payload = m_access->clearOverrides(viewRef, contentRef, stateToken, args);

  if (!payload.contains(QStringLiteral("contract")))
    payload.insert(QStringLiteral("contract"), QLatin1String(kContract));
  done(payload.value(QStringLiteral("ok")).toBool(false), payload);
}

} // namespace paleo::agent::wellsectiondisplay

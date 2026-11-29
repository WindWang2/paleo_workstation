// 层：功能
#include "aichattoolrunner.h"
#include "agentmapobservation.h"
#include "capabilityhost.h"
#include "../ai/chat/mapobservationtools.h"
#include "services/hostcallcontext.h"
#include "services/mapobservationcontract.h"

#include <QPointer>

void AiChatToolRunner::setMapObservation(paleo::agent::mapobs::Access *access, QObject *owner) {
  if (access && !owner)
    access = nullptr;
  if (m_mapObservation == access && m_mapObservationOwner == owner)
    return;
  if (m_mapObservation && !m_mapObservationOwner.isNull())
    m_mapObservation->cancelActive();
  m_mapObservation = access;
  m_mapObservationOwner = owner;
  ++m_bindingRevision;
  invalidateContext();
}

void AiChatToolRunner::runMapObservationTool(const QString &name, const QJsonObject &args) {
  using namespace paleo::agent::mapobs;
  const auto failNow = [this](const QString &code, const QString &field = {}) {
    m_activeIsMapObservation = false;
    finishActive(false, observationError(code, QString(), field));
  };

  if (!isMapObservationTool(name)) {
    failNow(QStringLiteral("unknown_tool"));
    return;
  }
  if (!m_mapObservation || m_mapObservationOwner.isNull()) {
    failNow(QStringLiteral("map_observation_provider_unavailable"));
    return;
  }
  QString field;
  if (const QString invalid = validateMapObservationArguments(name, args, &field);
      !invalid.isEmpty()) {
    failNow(invalid, field);
    return;
  }
  if (!m_context.capabilityHost) {
    failNow(QStringLiteral("host_unavailable"));
    return;
  }
  const QPointer<AiChatToolRunner> guard(this);
  const quint64 gen = m_generation;
  const quint64 ctxGen = m_contextGeneration;
  const uint32_t bindRev = m_bindingRevision;
  const QString callId = m_activeCall.id;

  const paleo::host::CallContext live = m_context.capabilityHost->context();
  if (!guard || guard->m_generation != gen || !guard->m_active || guard->m_activeCall.id != callId)
    return;
  paleo::host::CallContext expected = live;
  expected.documentId = m_context.documentId;
  expected.epoch = m_context.documentEpoch;
  if (const QString code = paleo::host::checkContext(live, expected, paleo::host::Read);
      !code.isEmpty()) {
    failNow(code);
    return;
  }
  if (!activeContextIsCurrent()) {
    failNow(QStringLiteral("stale_session"));
    return;
  }

  ObservationHostEnv env;
  env.catalog = m_context.catalog;
  env.documentId = m_context.documentId;
  env.projectDir = m_context.projectDir;
  m_activeIsMapObservation = true;

  runAgentMapObservation(
      m_mapObservation, name, args, env,
      [guard, gen, ctxGen, bindRev, callId](bool ok, const QJsonObject &payload) {
        if (!guard || guard->m_generation != gen || guard->m_contextGeneration != ctxGen ||
            guard->m_bindingRevision != bindRev || !guard->m_active ||
            guard->m_activeCall.id != callId)
          return;
        guard->m_activeIsMapObservation = false;
        if (!guard->activeContextIsCurrent()) {
          guard->finishActive(false, observationError(QStringLiteral("stale_session")));
          return;
        }
        guard->finishActive(ok, payload);
      });
}

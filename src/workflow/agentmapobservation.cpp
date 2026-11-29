// 层：功能
#include "agentmapobservation.h"
#include "../ai/chat/mapobservationtools.h"

#include <memory>
#include <utility>

namespace paleo::agent::mapobs {

QJsonObject observationError(const QString &code,
                             const QString &message,
                             const QString &field) {
  QJsonObject obj{
      {QStringLiteral("ok"), false},
      {QStringLiteral("contract"), QLatin1String(kContract)},
      {QStringLiteral("contract_version"), kContractVersion},
      {QStringLiteral("code"), code},
  };
  if (!message.isEmpty())
    obj.insert(QStringLiteral("message"), message);
  if (!field.isEmpty())
    obj.insert(QStringLiteral("field"), field);
  return obj;
}

QJsonObject normalizeObservationPayload(bool ok, const QJsonObject &raw) {
  QJsonObject out = raw;
  out.insert(QStringLiteral("ok"), ok);
  out.insert(QStringLiteral("contract"), QLatin1String(kContract));
  out.insert(QStringLiteral("contract_version"), kContractVersion);
  if (!ok && out.value(QStringLiteral("code")).toString().trimmed().isEmpty())
    out.insert(QStringLiteral("code"), QStringLiteral("observation_failed"));
  return out;
}

void runAgentMapObservation(Access *access,
                            const QString &toolName,
                            const QJsonObject &arguments,
                            const ObservationHostEnv &env,
                            Access::Completion done) {
  if (!done)
    return;
  if (!isMapObservationTool(toolName)) {
    done(false, observationError(QStringLiteral("unknown_tool")));
    return;
  }
  QString field;
  if (const QString invalid = validateMapObservationArguments(toolName, arguments, &field);
      !invalid.isEmpty()) {
    done(false, observationError(invalid, QString(), field));
    return;
  }
  if (!access) {
    done(false, observationError(QStringLiteral("map_observation_provider_unavailable")));
    return;
  }
  auto fired = std::make_shared<bool>(false);
  access->execute(toolName, arguments, env,
                  [fired, cb = std::move(done)](bool ok, const QJsonObject &raw) {
                    if (*fired)
                      return;
                    *fired = true;
                    cb(ok, normalizeObservationPayload(ok, raw));
                  });
}

} // namespace paleo::agent::mapobs

// 层：功能
#pragma once
#include <QJsonObject>
#include <QString>
#include "services/mapobservationcontract.h"

// workflow/agentmapobservation.h — J2：受管地图观测原子的功能层编排。
//
// 纯功能层（零 Qgs*、零 QtWidgets）：
//   · 构建标准化的 paleo.map-observation.v1 响应信封与机器错误码；
//   · 共用 ai/chat/mapobservationtools 的严格外部档参数校验；
//   · 将已校验的只读请求转发至宿主注入的 paleo::agent::mapobs::Access，
//     保证单请求单次回调、未挂载 provider 时诚实拒绝。

namespace paleo::agent::mapobs {

QJsonObject observationError(const QString &code,
                             const QString &message = {},
                             const QString &field = {});

QJsonObject normalizeObservationPayload(bool ok, const QJsonObject &raw);

void runAgentMapObservation(Access *access,
                            const QString &toolName,
                            const QJsonObject &arguments,
                            const ObservationHostEnv &env,
                            Access::Completion done);

} // namespace paleo::agent::mapobs

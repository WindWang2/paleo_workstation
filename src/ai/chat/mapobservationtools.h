// 层：功能
#pragma once
#include <QJsonObject>
#include <QString>
#include <QVector>

struct AiToolSpec;

// ai/chat/mapobservationtools.h — J2：受管地图观测与空间证据四原子的声明与校验。
//
// 仅含纯 Schema 构建、严格参数形状校验与 builtinAiToolSpecs 注册，不碰 QGIS/IO，
// 不执行空间查询。所有判断与执行编排见 workflow/agentmapobservation 与
// qgis/agentmapobservationadapter。

namespace paleo::agent::mapobs {

// 返回完整 JSON Schema（含嵌套对象 geometry/points/bands 与条件约束）。
QJsonObject mapObservationToolSchema(const QString &name);

// 严格外部参数档校验：空串 = 通过；非空 = 机器错误码（field 给出首个违规字段，可空）。
QString validateMapObservationArguments(const QString &name,
                                        const QJsonObject &arguments,
                                        QString *field = nullptr);

} // namespace paleo::agent::mapobs

// 追加四个地图观测原子到 builtinAiToolSpecs。
void appendAgentMapObservationTools(QVector<AiToolSpec> &specs);

// 层：功能
#pragma once
#include <QJsonObject>
#include <QString>
#include <QVector>

struct AiToolSpec;

// ai/chat/seismic3ddisplaytools.h — M5：八个已加载三维地震场景显示/缓存检查
// 原子的 AiToolSpec-only 工厂与严格外部入口。名称分派只接受精确集合，绝不使用
// startsWith 吞并 L1/L2 或其他 paleo.seismic* 工具。schema、运行时嵌套校验、
// 效果及资源词表共用 services/agentseismic3ddisplaycontract 的单一来源。

namespace paleo::agent::seismic3ddisplay {

bool isSeismic3DDisplayTool(const QString &name);
bool isSeismic3DDisplayMutationTool(const QString &name);

QString validateSeismic3DDisplayArguments(const QString &name, const QJsonObject &args,
                                          QString *field = nullptr);
QJsonObject seismic3DDisplayToolSchema(const AiToolSpec &spec);

} // namespace paleo::agent::seismic3ddisplay

void appendAgentSeismic3DDisplayTools(QVector<AiToolSpec> &specs);

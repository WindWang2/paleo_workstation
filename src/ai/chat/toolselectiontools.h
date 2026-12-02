// 层：功能
#pragma once
#include <QJsonObject>
#include <QString>
#include <QVector>

struct AiToolSpec;

// ai/chat — M3 paleo.select_tools 工具声明与入参边界校验（纯数据，不含规划/激活）。
//
// paleo.select_tools 只允许模型在既定可用目录内调整「下一回合激活工具声明集」
// （replace/add/remove），单次请求最多 32 个精确 paleo.* 工具名。本工具不授予
// 任何执行权限、不触发宿主副作用、不绕过 Host readiness/effects 门禁——实际
// 激活须在完整工具组落盘（G2 检查点）之后、由控制器经 commitTimeVerifySelection
// 与 Pi 回合边界握手续签完成。
//
// 规划、预算核算与 Pi 快照摘要在 workflow/chattoolselection.{h,cpp}；本文件
// 仅保留声明与纯粹静态校验，防止 ai <-> workflow 模块依赖环。

namespace paleo::chat {

inline constexpr char kSelectToolsTool[] = "paleo.select_tools";
inline constexpr int kMaxSelectToolsRequestCount = 32;

// 返回 paleo.select_tools 的 JSON Schema 入参定义（additionalProperties=false）。
QJsonObject toolSelectionParametersSchema();

// 登记进 builtinAiToolSpecs 目录（紧随 paleo.capability_inspect 之后，顺序稳定）。
void appendToolSelectionTool(QVector<AiToolSpec> &specs);

// 严格静态校验 mode/tools/未知字段：空串表示通过，非空为机器错误码；
// field 返回首个违规字段（可空）。
QString validateToolSelectionArguments(const QJsonObject &args, QString *field = nullptr);

} // namespace paleo::chat

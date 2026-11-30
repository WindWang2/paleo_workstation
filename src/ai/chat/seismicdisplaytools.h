// 层：功能
#pragma once
#include <QJsonObject>
#include <QString>
#include <QVector>

struct AiToolSpec;

// ai/chat/seismicdisplaytools.h — L2：原生地震剖面导航与显示原子（七个工具）的
// 工具名单一权威。
//
// 七个工具按精确名称分派（isSeismicDisplayTool）；与 I3 的 paleo.map_layer*、
// I4 的 paleo.open_seismic_line、K2 的 paleo.well_view_*、K1 的
// paleo.trace_relative_inversion 严格隔离——不以任何前缀吞掉他人路由。工具
// 契约、嵌套参数校验、分派与 readiness 共用本表与
// services/agentseismicdisplayaccess.h 的单一来源常量。
//
// 效果边界：list/get 恒 Read（观察）；select_slice/set_*/clear_overrides 恒
// Read|Presentation（导航与临时显示变更，仍受宿主 Presentation 写门约束）。
// view_ref/content_ref/state_token 是宿主签发的临时定位符，不是持久业务身份。

namespace paleo::agent::seismicdisplay {

// 精确名称集合：true 仅对七个 L2 工具名成立。
bool isSeismicDisplayTool(const QString &name);
// 五个导航/显示修改工具（Read|Presentation）；list/get 恒 Read。
bool isSeismicDisplayMutationTool(const QString &name);

// 严格外部档之外的嵌套/关系约束：句柄与 token 形状、patch 取值域、增益曲线
// 节点顺序/重复、互斥分支、窗口关系。runner 入口与 readiness 共用，不复制口径。
// 返回空串 = 通过；非空 = 机器错误码；field 给首个违规字段（可空）。
QString validateSeismicDisplayArguments(const QString &name, const QJsonObject &args,
                                         QString *field = nullptr);

// L2 工具的入参 JSON Schema（含 gain_curve 数组的条目形状）；非 L2 工具返回空对象。
QJsonObject seismicDisplayToolSchema(const AiToolSpec &spec);

} // namespace paleo::agent::seismicdisplay

// 追加七个地震剖面导航与显示原子到内置工具表（builtinAiToolSpecs 收尾处调用一次）。
void appendAgentSeismicDisplayTools(QVector<AiToolSpec> &specs);

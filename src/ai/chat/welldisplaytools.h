// 层：功能
#pragma once
#include <QJsonObject>
#include <QString>
#include <QVector>

struct AiToolSpec;

// ai/chat/welldisplaytools.h — K2：原生单井曲线视图与显示原子（七个工具）的
// 工具名单一权威。
//
// 七个工具按精确名称分派（isWellDisplayTool）；与 I3 的 paleo.map_layer*、
// I4 的 paleo.open_well_view / paleo.navigation_state、J1 的
// paleo.petrophysics_curve* 严格隔离——不以任何前缀吞掉他人路由。工具契约、
// 嵌套参数校验、分派与 readiness 共用本表与 services/agentwelldisplayaccess.h
// 的单一来源常量。
//
// 效果边界：list/get/open 恒 Read（观察与原生视图导航）；set_*/clear_overrides
// 恒 Read|Presentation（临时显示变更，仍受宿主 Presentation 写门约束）。
// view_ref/track_ref/curve_ref 是宿主签发的临时定位符，不是持久业务身份。

namespace paleo::agent::welldisplay {

// 精确名称集合：true 仅对七个 K2 工具名成立。
bool isWellDisplayTool(const QString &name);
// 四个显示修改工具（Read|Presentation）；其余三个恒 Read。
bool isWellDisplayMutationTool(const QString &name);

// 严格外部档之外的嵌套/关系约束：句柄与 token 形状、patch 条目形状与取值域、
// 重复引用、互斥分支、量程关系。runner 入口与 readiness 共用，不复制口径。
// 返回空串 = 通过；非空 = 机器错误码；field 给首个违规字段（可空）。
QString validateWellDisplayArguments(const QString &name, const QJsonObject &args,
                                     QString *field = nullptr);

// K2 工具的入参 JSON Schema（含 tracks 数组的条目形状）；非 K2 工具返回空对象。
QJsonObject wellDisplayToolSchema(const AiToolSpec &spec);

} // namespace paleo::agent::welldisplay

// 追加七个井曲线视图显示原子到内置工具表（builtinAiToolSpecs 收尾处调用一次）。
void appendAgentWellDisplayTools(QVector<AiToolSpec> &specs);

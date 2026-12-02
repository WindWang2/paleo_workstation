// 层：功能
#pragma once
#include <QJsonObject>
#include <QString>
#include <QVector>

struct AiToolSpec;

// ai/chat/wellsectiondisplaytools.h — M2：已加载连井图件显示与结构化检查原子
// （八个工具）的单一权威声明与严格校验入口。
//
// 八个工具按精确名称集合分派（isWellSectionDisplayTool），与 K2（paleo.well_view_*）、
// L2（paleo.seismic_view_*）、I4（paleo.open_well_view / select_wells）及任何
// paleo.section_* 变体严格隔离。
//
// 效果边界：list / get / inspect 恒 Read；set_layout / set_tracks / set_datum /
// set_window / clear_overrides 恒 Read|Presentation。

namespace paleo::agent::wellsectiondisplay {

// 精确名称集合：true 仅对八个 M2 工具名成立。
bool isWellSectionDisplayTool(const QString &name);
// 五个显示修改/清除工具（Read|Presentation）；list/get/inspect 恒 Read。
bool isWellSectionDisplayMutationTool(const QString &name);

// 严格参数与嵌套形状校验（schema、readiness 与 runner 入口共用同一实现）。
// 返回空串 = 通过；非空 = 稳定机器错误码；field 给首个违规字段（可空）。
QString validateWellSectionDisplayArguments(const QString &name, const QJsonObject &args,
                                            QString *field = nullptr);

// M2 工具的入参 JSON Schema；非 M2 工具返回空对象。
QJsonObject wellSectionDisplayToolSchema(const AiToolSpec &spec);

} // namespace paleo::agent::wellsectiondisplay

// 追加八个连井图件显示与检查原子到内置工具表（builtinAiToolSpecs 调一次）。
void appendAgentWellSectionDisplayTools(QVector<AiToolSpec> &specs);

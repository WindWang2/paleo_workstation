// 层：功能
// ai/chat/petrophystools.h — J1 两个工具的描述、schema、严格实参校验与就绪委托。
//
//   · paleo.petrophysics_curve（compute）：well.petrophysics_curve @ 1 的工具别名，
//     经 isAiCapabilityTool 走宿主 per-capability 执行适配器；
//   · paleo.petrophysics_curve_read（Read）：对已计算/已发布成果的有界 typed 读取。
// 工具 schema 的公式/角色/参数键/枚举/值域只从 petrophyscapabilityspec 与
// AlgorithmSpec 投影，这里不复制第二份合同；实参校验委托给同一严格解码器
//（services/petrophysatomcontract），宿主 capture 用同一函数再判一次。
#pragma once

#include <QJsonObject>
#include <QString>
#include <QVector>

struct AiToolSpec;
class DataCatalog;

namespace paleo::petrophys_tools
{

inline constexpr char kCurveTool[] = "paleo.petrophysics_curve";
inline constexpr char kCurveReadTool[] = "paleo.petrophysics_curve_read";

void appendAgentPetrophysTools( QVector<AiToolSpec> &specs );
bool isPetrophysTool( const QString &name );       // 两个工具
bool isPetrophysCurveTool( const QString &name );  // 仅 compute 工具
// compute 工具的嵌套 JSON schema（信封骨架 + inputs/parameters 的 properties）。
QJsonObject petrophysToolSchema( const QString &name );
// 空串 = 通过；两工具共用入口，按名分派。
QString validatePetrophysToolArguments( const QString &name, const QJsonObject &arguments );

// typed 读取实参（严格解码：键集合封闭、整数须 JSON 原生数值）。
struct ReadArguments
{
  QString operationId;
  qlonglong firstRow = 0;
  int rowCount = 0; // 0 = 取合同默认页长
};
QString decodeReadArguments( const QJsonObject &arguments, ReadArguments *out );

// readiness 委托：只有需要新读取曲线的 prepare 才要求当前数值 provider（工程内
// 模型存储在场、catalog 打开、来源解析器已接入）；compute-only 继承、publish、
// 终态重放与成果读取不因 provider 离线被挡（effects/scope 校验在通用段完成）。
// 枚举能力不读样本、不运行公式。
QString petrophysReadinessCode( DataCatalog *catalog, const QString &projectDir, bool sourceResolver,
                                const QString &name, const QJsonObject &args, bool listing );

} // namespace paleo::petrophys_tools

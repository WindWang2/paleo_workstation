// 层：功能
// ai/chat/curveexpressiontools.h — M4 两工具声明、单源 schema 投影、严格实参校验与就绪委托。
#pragma once

#include <QJsonObject>
#include <QString>
#include <QVector>

struct AiToolSpec;
class DataCatalog;

namespace paleo::curve_expr_tools
{

inline constexpr char kComputeTool[] = "paleo.curve_expression";
inline constexpr char kReadTool[] = "paleo.curve_expression_read";

void appendAgentCurveExpressionTools( QVector<AiToolSpec> &specs );
bool isCurveExpressionTool( const QString &name );
bool isCurveExpressionComputeTool( const QString &name );
bool isCurveExpressionReadTool( const QString &name );

QJsonObject curveExpressionToolSchema( const QString &name );

QString validateCurveExpressionToolArguments( const QString &name, const QJsonObject &arguments,
                                              QString *field = nullptr );

// 返回带 bounded 编译偏移/片段的结构化错误回包（供 runner 在预检失败时回灌模型）。
QJsonObject curveExpressionValidationErrorPayload( const QString &name,
                                                   const QJsonObject &arguments );

QString curveExpressionReadinessCode( const DataCatalog *catalog, const QString &projectDir,
                                      bool hasSourceResolver, bool hasTaskService,
                                      bool hasRecovery, const QString &toolName,
                                      const QJsonObject &arguments, bool listing );

} // namespace paleo::curve_expr_tools

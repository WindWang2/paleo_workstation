// 层：功能
// ai/chat/traceinversiontools.h — K1 受管单道相对阻抗反演的三个精确名称工具声明、
// schema 单源投影、严格参数验证与分相就绪判定。
#pragma once

#include "domaintools.h"
#include "services/traceinversioncapabilityspec.h"

#include <QJsonObject>
#include <QString>
#include <QVector>

class DataCatalog;

namespace paleo::trace_inversion_tools
{

inline constexpr char kInputsTool[] = "paleo.trace_inversion_inputs";
inline constexpr char kComputeTool[] = "paleo.trace_relative_inversion";
inline constexpr char kReadTool[] = "paleo.trace_inversion_read";

void appendAgentTraceInversionTools( QVector<AiToolSpec> &specs );
bool isTraceInversionTool( const QString &name );
bool isTraceInversionInputsTool( const QString &name );
bool isTraceInversionComputeTool( const QString &name );
bool isTraceInversionReadTool( const QString &name );
QJsonObject traceInversionToolSchema( const QString &name );
QString validateTraceInversionToolArguments( const QString &name, const QJsonObject &arguments );

QString traceInversionReadinessCode( const DataCatalog *catalog, const QString &projectDir, bool hasSourceResolver,
                                     bool hasVersionSourceResolver, bool hasTaskService, bool hasRecovery,
                                     const QString &toolName, const QJsonObject &arguments, bool listing );

} // namespace paleo::trace_inversion_tools

// 层：功能
// ai/chat/synthetictools.h — L1 受管井曲线合成地震记录三工具的声明、嵌套 schema、严格校验与分阶段就绪判定。
#pragma once

#include "domaintools.h"

#include <QJsonObject>
#include <QString>
#include <QVector>

class DataCatalog;

namespace paleo::synthetic_tools
{

inline constexpr char kInputsTool[] = "paleo.synthetic_inputs";
inline constexpr char kComputeTool[] = "paleo.synthetic_trace";
inline constexpr char kReadTool[] = "paleo.synthetic_trace_read";

void appendAgentSyntheticTools( QVector<AiToolSpec> &specs );

bool isSyntheticTool( const QString &name );
bool isSyntheticInputsTool( const QString &name );
bool isSyntheticComputeTool( const QString &name );
bool isSyntheticReadTool( const QString &name );

QJsonObject syntheticToolSchema( const QString &name );
QString validateSyntheticToolArguments( const QString &name, const QJsonObject &arguments );

QString syntheticReadinessCode( const DataCatalog *catalog, const QString &projectDir,
                                bool hasSourceResolver, bool hasTdProvider,
                                bool hasTaskService, bool hasRecovery,
                                const QString &toolName, const QJsonObject &arguments, bool listing );

} // namespace paleo::synthetic_tools

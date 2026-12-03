// 层：功能
// ai/chat/wellclustertools.h — M1 受管多曲线原生聚类模型两工具的声明、嵌套 schema、严格校验与分阶段就绪判定。
#pragma once

#include "domaintools.h"

#include <QJsonObject>
#include <QString>
#include <QVector>

class DataCatalog;

namespace paleo::well_cluster_tools
{

inline constexpr char kComputeTool[] = "paleo.well_cluster";
inline constexpr char kReadTool[] = "paleo.well_cluster_read";

void appendAgentWellClusterTools( QVector<AiToolSpec> &specs );

bool isWellClusterTool( const QString &name );
bool isWellClusterComputeTool( const QString &name );
bool isWellClusterReadTool( const QString &name );

QJsonObject wellClusterToolSchema( const QString &name );
QString validateWellClusterToolArguments( const QString &name, const QJsonObject &arguments );

// 就绪按阶段：新 prepare 需当前曲线/模型读能力；冻结 compute、已认证 read/replay/publish 不套“当前训练源在线”门。
QString wellClusterReadinessCode( const DataCatalog *catalog, const QString &projectDir, bool hasSourceResolver,
                                  bool hasTaskService, bool hasRecovery, const QString &toolName,
                                  const QJsonObject &arguments, bool listing );

} // namespace paleo::well_cluster_tools

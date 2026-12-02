// 层：功能
// workflow/wellclusteroperation.h — M1 受管多曲线原生聚类模型原子的 CapabilityExecutionAdapter。
#pragma once

#include "capabilityhost.h"
#include "documentsession.h"
#include "services/wellclustercontract.h"
#include "services/wellclusterinputs.h"

#include <QJsonObject>
#include <QString>

#include <functional>

class DataCatalog;

namespace paleo::well_cluster
{

struct WellClusterProviders
{
  std::function<bool()> alive;
  std::function<DataCatalog *()> catalog;
  std::function<document::DocumentSession *()> document;
  std::function<document::SourceRecord( const document::SourceRef & )> sourceResolver;
};

struct WellClusterRecordAccess
{
  bool ok = false;
  QString code;
  capability::OperationLog::Record record;
};

struct WellClusterPriorPublication
{
  bool found = false;
  capability::OperationLog::Record record;
};

// owner 线程解析出的 FIT MODEL 认证身份（document/caller/能力/版本/manifest/hash/受管路径均已核对）。
struct ResolvedFitModel
{
  bool ok = false;
  QString code;
  QString fitOperationId;
  QString recordOperationId;
  QString sha256;
  qint64 byteSize = 0;
  QString publishedModelVersionId;
  ModelArtifactIdentity identity;
};

capability::CapabilityExecutionAdapter wellClusterExecutionAdapter( const WellClusterProviders &providers );

// Read 路径准入：只读核对同文档/同调用方作用域的本能力 v1 记录（不调用 reconcile/写入）。
WellClusterRecordAccess lookupWellClusterRecord( const QString &operationDir, const QString &projectDir,
                                                 const QString &documentId, const QString &callerScope,
                                                 const QString &operationId );

// 防重复发布：同文档/同作用域同一 compute source_operation_id 已被发布时直接返回已有记录。
WellClusterPriorPublication priorWellClusterPublication( const QString &operationDir, const QString &projectDir,
                                                         const QString &documentId, const QString &callerScope,
                                                         const QString &sourceOperationId, const QString &clientRequestId );

// APPLY prepare：按 model_ref 解析本族 FIT 产物的 MODEL 端口认证身份（仅 FIT，不接受 APPLY 冒充）。
ResolvedFitModel resolveFitModelArtifact( const QString &operationDir, const QString &projectDir, const QString &documentId,
                                          const QString &callerScope, const ModelRef &modelRef, DataCatalog *catalog );

// 附加冻结计划事实、模型引用摘要并按 H7 预算裁界。
QJsonObject wellClusterToolResponse( QJsonObject payload, const capability::ExecuteResult &result, const QString &operationDir,
                                     const QString &projectDir, const QString &documentId, const QString &callerScope );

} // namespace paleo::well_cluster

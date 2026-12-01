// 层：功能
// workflow/synthetictraceoperation.h — L1 受管井曲线合成地震记录原子的 CapabilityExecutionAdapter。
#pragma once

#include "capabilityhost.h"
#include "documentsession.h"
#include "services/synthetictracecontract.h"

#include <QJsonObject>
#include <QString>

#include <functional>

class DataCatalog;

namespace paleo::synthetic_atom
{

struct SyntheticTraceProviders
{
  std::function<bool()> alive;
  std::function<DataCatalog *()> catalog;
  std::function<document::DocumentSession *()> document;
  std::function<document::SourceRecord( const document::SourceRef & )> sourceResolver;
};

struct SyntheticTraceRecordAccess
{
  bool ok = false;
  QString code;
  capability::OperationLog::Record record;
};

struct SyntheticTracePriorPublication
{
  bool found = false;
  capability::OperationLog::Record record;
};

capability::CapabilityExecutionAdapter syntheticTraceExecutionAdapter( const SyntheticTraceProviders &providers );

// Read 路径准入：只读核对同文档/同调用方作用域的本能力 v1 记录（不调用 reconcile/写入）。
SyntheticTraceRecordAccess lookupSyntheticTraceRecord( const QString &operationDir, const QString &projectDir,
                                                       const QString &documentId, const QString &callerScope,
                                                       const QString &operationId );

// 防重复发布：同文档/同作用域同一 compute source_operation_id 已被发布时直接返回已有记录。
SyntheticTracePriorPublication priorSyntheticTracePublication( const QString &operationDir, const QString &projectDir,
                                                               const QString &documentId, const QString &callerScope,
                                                               const QString &sourceOperationId,
                                                               const QString &clientRequestId );

// 附加冻结计划事实摘要并按 H7 预算裁界。
QJsonObject syntheticTraceToolResponse( QJsonObject payload, const capability::ExecuteResult &result,
                                        const QString &operationDir, const QString &projectDir,
                                        const QString &documentId, const QString &callerScope );

// 只读三态时深当前性检查（current | changed | unknown），不修改 Catalog 或选择。
QJsonObject assessSyntheticTdCurrentness( const DataCatalog *catalog, const SyntheticTracePlan &plan );

} // namespace paleo::synthetic_atom

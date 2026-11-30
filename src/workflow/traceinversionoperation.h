// 层：功能
// workflow/traceinversionoperation.h — K1 单道相对阻抗反演的 CapabilityExecutionAdapter。
#pragma once

#include "capabilityhost.h"
#include "services/traceinversioncontract.h"
#include "services/traceinversionresult.h"

#include <QJsonObject>
#include <QString>

#include <functional>

class DataCatalog;
namespace paleo::document
{
struct SourceRef;
struct SourceRecord;
} // namespace paleo::document

namespace paleo::trace_inversion_atom
{

struct TraceInversionProviders
{
  std::function<bool()> alive;
  std::function<DataCatalog *()> catalog;
  std::function<document::SourceRecord( const document::SourceRef & )> sourceResolver;
};

paleo::capability::CapabilityExecutionAdapter traceRelativeInversionExecutionAdapter(
    const TraceInversionProviders &providers );

QJsonObject traceInversionToolResponse( QJsonObject payload, const paleo::capability::ExecuteResult &result,
                                        const QString &operationDir, const QString &projectDir,
                                        const QString &documentId, const QString &callerScope );

struct TraceInversionRecordAccess
{
  bool ok = false;
  QString code;
  paleo::capability::OperationLog::Record record;
};

TraceInversionRecordAccess lookupTraceInversionRecord( const QString &operationDir, const QString &projectDir,
                                                      const QString &documentId, const QString &callerScope,
                                                      const QString &operationId );

struct TraceInversionPriorPublication
{
  bool found = false;
  paleo::capability::OperationLog::Record record;
};

TraceInversionPriorPublication priorTraceInversionPublication( const QString &operationDir, const QString &projectDir,
                                                              const QString &documentId, const QString &callerScope,
                                                              const QString &sourceOperationId,
                                                              const QString &clientRequestId );

} // namespace paleo::trace_inversion_atom

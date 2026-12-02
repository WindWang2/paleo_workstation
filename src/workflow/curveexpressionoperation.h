// 层：功能
// workflow/curveexpressionoperation.h — M4 受管测井曲线受限表达式原子的 CapabilityExecutionAdapter。
#pragma once

#include "capabilityhost.h"
#include "services/curveexpressioncontract.h"
#include "services/curveexpressioninputs.h"
#include "services/curveexpressionresult.h"

#include <QJsonObject>
#include <QString>

#include <functional>

class DataCatalog;
namespace paleo::document
{
struct SourceRef;
struct SourceRecord;
} // namespace paleo::document

namespace paleo::curve_expr_atom
{

struct CurveExpressionProviders
{
  std::function<bool()> alive;
  std::function<DataCatalog *()> catalog;
  std::function<document::SourceRecord( const document::SourceRef & )> sourceResolver;
};

paleo::capability::CapabilityExecutionAdapter curveExpressionExecutionAdapter(
    const CurveExpressionProviders &providers );

QJsonObject curveExpressionToolResponse( QJsonObject payload,
                                         const paleo::capability::ExecuteResult &result,
                                         const QString &operationDir, const QString &projectDir,
                                         const QString &documentId, const QString &callerScope );

struct CurveExpressionRecordAccess
{
  bool ok = false;
  QString code;
  paleo::capability::OperationLog::Record record;
};

CurveExpressionRecordAccess lookupCurveExpressionRecord( const QString &operationDir,
                                                         const QString &projectDir,
                                                         const QString &documentId,
                                                         const QString &callerScope,
                                                         const QString &operationId );

struct CurveExpressionPriorPublication
{
  bool found = false;
  paleo::capability::OperationLog::Record record;
};

CurveExpressionPriorPublication priorCurveExpressionPublication( const QString &operationDir,
                                                                 const QString &projectDir,
                                                                 const QString &documentId,
                                                                 const QString &callerScope,
                                                                 const QString &sourceOperationId,
                                                                 const QString &clientRequestId );

} // namespace paleo::curve_expr_atom

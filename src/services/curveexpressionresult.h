// 层：数据
// services/curveexpressionresult.h — M4 的三端口成果生成（OUTPUT/ROWS/QC）与认证 typed 读取分页。
#pragma once

#include "curveexpressioncontract.h"
#include "curveexpressionsnapshot.h"

#include <QByteArray>
#include <QJsonObject>
#include <QString>
#include <QVariantMap>

#include <functional>

namespace paleo::curve_expr_atom
{

enum class NumericStatus : quint32
{
  Finite = 0,
  NaN = 1,
  PosInf = 2,
  NegInf = 3
};

struct ComputeResult
{
  bool ok = false;
  QString code;
  QString lasPath;
  QString rowsPath;
  QString qcPath;
  QString outputSha256;
  QString rowsSha256;
  QString qcSha256;
  qint64 outputBytes = 0;
  qint64 rowsBytes = 0;
  qint64 qcBytes = 0;
  int finiteCount = 0;
  int nanCount = 0;
  int posInfCount = 0;
  int negInfCount = 0;
  QVariantMap summary;
};

struct ManifestPortDigest
{
  qint64 byteSize = 0;
  QString sha256;
};

struct ParsedExpressionQc
{
  QString operationId;
  QString computedByOperationId;
  int sampleCount = 0;
  int usedVariableCount = 0;
  QStringList aliases;
  QString outputSha256;
  QString rowsSha256;
  QJsonObject rawQc;
};

struct ReadCursorState
{
  QString operationId;
  QString scopeHash;
  QString view; // recipe | samples
  QString outputSha256;
  QString rowsSha256;
  QString qcSha256;
  int nextIndex = 0;
  int rowCount = kDefaultReadRows;
};

// 从冻结计划与快照分块求值并写出三端口（expression.las / rows.bin / qc.json）。
// 任何校验失败、全非有限输出或取消均清理未提交 attempt 产物，返回非空机器码。
QString computeCurveExpression( const CurveExpressionPlan &plan,
                                const FrozenExpressionSnapshot &snapshot,
                                const QString &privateDir, const QString &operationId,
                                const BudgetCallbacks &budget,
                                const std::function<bool()> &cancelled, ComputeResult *out );

QVariantMap curveExpressionPortExtra( const CurveExpressionPlan &plan, const ComputeResult &result,
                                      const QString &portId );

QString parseCurveExpressionQc( const QByteArray &qcBytes, const QString &expectedOperationId,
                                const QString &expectedComputedBy, const CurveExpressionPlan &plan,
                                const ManifestPortDigest &outputManifest,
                                const ManifestPortDigest &rowsManifest, ParsedExpressionQc *out );

QString parseCurveExpressionRowsHeader( const QByteArray &headerBytes, int expectedSampleCount,
                                        int expectedUsedVars, qint64 expectedFileBytes );

bool decodeCurveExpressionReadCursor( const QString &cursor, const QString &expectedOperationId,
                                      const QString &expectedScopeHash, const QString &expectedView,
                                      const QString &expectedOutputSha, const QString &expectedRowsSha,
                                      const QString &expectedQcSha, ReadCursorState *out,
                                      QString *code );

QJsonObject buildCurveExpressionSummaryPage( const CurveExpressionPlan &plan,
                                            const ParsedExpressionQc &qc,
                                            const QString &operationId,
                                            const QString &qcSha256,
                                            const QJsonObject &operationJson,
                                            int maxEnvelopeBytes, QString *code );

QJsonObject buildCurveExpressionRecipePage( const CurveExpressionPlan &plan,
                                           const ParsedExpressionQc &qc,
                                           int firstVarIndex, const QString &operationId,
                                           const QString &scopeHash, const QString &qcSha256,
                                           const QJsonObject &operationJson,
                                           int maxEnvelopeBytes, QString *code );

QJsonObject buildCurveExpressionSamplesPage( const CurveExpressionPlan &plan,
                                            const ParsedExpressionQc &qc,
                                            const QByteArray &rowsSliceBytes, int firstRow,
                                            int requestedCount, const QString &operationId,
                                            const QString &scopeHash, const QString &qcSha256,
                                            const QJsonObject &operationJson,
                                            int maxEnvelopeBytes, QString *code );

} // namespace paleo::curve_expr_atom

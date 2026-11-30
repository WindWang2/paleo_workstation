// 层：数据
// services/traceinversionresult.h — K1 数值执行、四端口成果写出/复核与有界 typed 读取页。
#pragma once

#include "traceinversioninputs.h"

#include <QByteArray>
#include <QJsonObject>
#include <QString>
#include <QVariantMap>

#include <functional>

namespace paleo::trace_inversion_atom
{

struct ComputeResult
{
  bool ok = false;
  QString code;
  QVariantMap summary;
  QByteArray qcJson;
  QByteArray waveletJson;
  QString reflectivitySha256;
  QString relativeSha256;
  QString waveletSha256;
  QString qcSha256;
  qint64 reflectivityBytes = 0;
  qint64 relativeBytes = 0;
  qint64 waveletBytes = 0;
  qint64 qcBytes = 0;
};

// 测试可验证 read/publish/replay 不再触发数值核。
qint64 traceInversionKernelCallCount();
void resetTraceInversionKernelCallCount();

QString computeTraceRelativeInversion( const TraceInversionPlan &plan, const FrozenTraceSnapshot &snapshot,
                                       const QString &privateDir, const QString &operationId,
                                       const BudgetCallbacks &budget, const std::function<bool()> &cancelled,
                                       ComputeResult *out );

QVariantMap traceInversionPortExtra( const TraceInversionPlan &plan, const ComputeResult &result,
                                     const QString &portId );

// ---- typed 读取 ----
struct ManifestPortDigest
{
  qint64 byteSize = 0;
  QString sha256;
};

struct ParsedTraceQc
{
  QString operationId;
  QString computedByOperationId;
  Method method = Method::Bandlimited;
  QString relativeSemantics;
  int sampleCount = 0;
  double firstTimeMs = 0.0;
  double sampleIntervalMs = 0.0;
  QString timeUnit;
  QString timeType;
  QString timeReference;
  QString inputAmplitudeUnit;
  double amplitudeScaleUsed = 0.0;
  QString amplitudeScaleBasis;
  int sourceMissingCount = 0;
  int validCount = 0;
  double clampedFraction = 0.0;
  bool converged = true;
  QString stopReason;
  int iterations = 0;
  double lambdaUsed = 0.0;
  double residualEnergyRatio = 0.0;
  QString reflectivitySha256;
  QString relativeSha256;
  QString waveletSha256;
  QJsonObject diagnosticsJson;
  QJsonObject waveletSummaryJson;
  QJsonObject calibrationJson;
  QJsonObject axisJson;
};

struct ReadCursorState
{
  QString operationId;
  QString scopeHash;
  QString reflectivitySha256;
  QString relativeSha256;
  QString qcSha256;
  int nextSample = 0;
  int sampleCount = kDefaultReadSamples;
};

QString parseTraceInversionQc( const QByteArray &qcBytes, const QString &expectedOperationId,
                               const QString &expectedComputedBy, const TraceInversionPlan &plan,
                               const ManifestPortDigest &reflectivityManifest,
                               const ManifestPortDigest &relativeManifest,
                               const ManifestPortDigest &waveletManifest, ParsedTraceQc *out );

QString encodeReadCursor( const ReadCursorState &state );
bool decodeReadCursor( const QString &cursor, const QString &expectedOperationId, const QString &expectedScopeHash,
                       const QString &expectedReflSha, const QString &expectedRelSha, const QString &expectedQcSha,
                       ReadCursorState *out, QString *code );

QJsonObject buildTraceInversionReadPage( const ParsedTraceQc &qc, const QByteArray &reflectivitySliceBytes,
                                         const QByteArray &relativeSliceBytes, int firstSample, int count,
                                         const QString &operationId, const QString &scopeHash,
                                         const QString &qcSha256, QString *code );

} // namespace paleo::trace_inversion_atom

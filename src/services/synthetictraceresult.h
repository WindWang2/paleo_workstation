// 层：数据
// services/synthetictraceresult.h — L1 合成地震记录三端口成果生成、可审计 QC 校验与受预算约束分页解码。
#pragma once

#include "synthetictracecontract.h"
#include "synthetictraceinputs.h"

#include <QByteArray>
#include <QJsonObject>
#include <QString>
#include <QVariantMap>

#include <functional>

namespace paleo::synthetic_atom
{

struct SyntheticComputeResult
{
  bool ok = false;
  QString code;
  QString timePath;
  QString amplitudePath;
  QString qcPath;
  QString timeSha256;
  QString amplitudeSha256;
  QString qcSha256;
  qint64 timeBytes = 0;
  qint64 amplitudeBytes = 0;
  qint64 qcBytes = 0;
  int sampleCount = 0;
  double firstTwtMs = 0.0;
  double lastTwtMs = 0.0;
  float rawMaxAbsBeforeNorm = 0.0f;
  float normDivisor = 0.0f;
  QVariantMap summary;
};

struct ManifestPortDigest
{
  qint64 byteSize = 0;
  QString sha256;
};

struct ParsedSyntheticQc
{
  QString operationId;
  QString computedByOperationId;
  int sampleCount = 0;
  double firstTwtMs = 0.0;
  double lastTwtMs = 0.0;
  double sampleIntervalMs = kOutputSampleIntervalMs;
  QString timeUnit;
  QString timeType;
  QString timeReference;
  double rickerHz = kDefaultRickerHz;
  QString timeSha256;
  QString amplitudeSha256;
  QJsonObject axisJson;
  QJsonObject amplitudeJson;
  QJsonObject parametersJson;
  QJsonObject inputsJson;
  QJsonObject diagnosticsJson;
};

struct ReadCursorState
{
  QString operationId;
  QString scopeHash;
  QString timeSha256;
  QString amplitudeSha256;
  QString qcSha256;
  int nextSample = 0;
  int sampleCount = kDefaultReadSamples;
};

// 从冻结快照运行 W1 共用数值核，校验数值与回读一致性后写 TIME.f64le / AMPLITUDE.f32le / QC.json。
QString computeSyntheticTraceOutputs( const SyntheticTracePlan &plan, const FrozenSyntheticSnapshot &snapshot,
                                      const QString &privateDir, const QString &operationId,
                                      const BudgetCallbacks &budget, const std::function<bool()> &cancelled,
                                      SyntheticComputeResult *out );

QVariantMap syntheticPortExtra( const SyntheticTracePlan &plan, const SyntheticComputeResult &result,
                                const QString &portId );

QString parseSyntheticTraceQc( const QByteArray &qcBytes, const QString &expectedOperationId,
                               const QString &expectedComputedBy, const SyntheticTracePlan &plan,
                               const ManifestPortDigest &timeManifest,
                               const ManifestPortDigest &amplitudeManifest, ParsedSyntheticQc *out );

QString encodeReadCursor( const ReadCursorState &state );
bool decodeReadCursor( const QString &cursor, const QString &expectedOperationId,
                       const QString &expectedScopeHash, const QString &expectedTimeSha,
                       const QString &expectedAmpSha, const QString &expectedQcSha,
                       ReadCursorState *out, QString *code );

// 按认证 TIME/AMPLITUDE 切片与有效载荷 UTF-8 上限动态裁剪每页样点对数量，确保不截断、不跳点。
QJsonObject buildSyntheticTraceReadPage( const ParsedSyntheticQc &qc, const QByteArray &timeSliceBytes,
                                         const QByteArray &amplitudeSliceBytes, int firstSample,
                                         int requestedCount, const QString &operationId,
                                         const QString &scopeHash, const QString &qcSha256,
                                         const QJsonObject &operationJson, const QJsonObject &currentnessJson,
                                         int maxEnvelopeBytes, QString *code );

} // namespace paleo::synthetic_atom

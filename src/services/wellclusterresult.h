// 层：数据
// services/wellclusterresult.h — M1 四端口成果生成、QC 校验、定长行编码与受预算约束分页解码。
#pragma once

#include "wellclustercontract.h"
#include "wellclusterinputs.h"
#include "wellclustermodel.h"

#include <QByteArray>
#include <QJsonArray>
#include <QJsonObject>
#include <QString>
#include <QVariantMap>

#include <functional>

namespace paleo::well_cluster
{

struct ClusterComputeResult
{
  QString modelPath;
  QString labelsPath;
  QString rowsPath;
  QString qcPath;
  QString modelSha256;
  QString labelsSha256;
  QString rowsSha256;
  QString qcSha256;
  qint64 modelBytes = 0;
  qint64 labelsBytes = 0;
  qint64 rowsBytes = 0;
  qint64 qcBytes = 0;
  QVariantMap summary;
};

struct ManifestPortDigest
{
  qint64 byteSize = 0;
  QString sha256;
};

struct ParsedWellClusterQc
{
  QString operationId;
  QString computedByOperationId;
  QString mode;
  QJsonObject wellJson;
  QJsonArray featuresJson;
  QJsonObject rowsJson;
  QJsonObject axisJson;
  QJsonObject modelJson;
  QJsonObject fitSourceJson;
  QJsonObject applySourceJson;
  QJsonObject lasJson;
  QString sampleMatrixSha256;
  QString maskSha256;
  ManifestPortDigest model, labels, rows;
  int validRows = 0;
  int rowsRequested = 0;
};

struct WellClusterReadCursor
{
  QString operationId;
  QString scopeHash;
  QString artifactSha256;
  QString view;
  int nextIndex = 0;
  int count = 0;
};

// 从冻结快照运行真实数值核（FIT 或 APPLY），校验后写 MODEL.json / LABELS.las / ROWS.bin / QC.json。
QString computeWellClusterOutputs( const WellClusterPlan &plan, const FrozenClusterSnapshot &snapshot,
                                   const QString &privateDir, const QString &operationId, const BudgetCallbacks &budget,
                                   const std::function<bool()> &cancelled, ClusterComputeResult *out );

// 由 manifest 的 MODEL 端口摘要构造 model_ref（仅 FIT 产物）。
QJsonObject modelRefFromManifest( const QString &fitOperationId, const ManifestPortDigest &model );

QVariantMap wellClusterPortExtra( const WellClusterPlan &plan, const ClusterComputeResult &result, const QString &portId );

QString parseWellClusterQc( const QByteArray &qcBytes, const QString &expectedOperationId, const QString &expectedComputedBy,
                            const WellClusterPlan &plan, const ManifestPortDigest &model, const ManifestPortDigest &labels,
                            const ManifestPortDigest &rows, ParsedWellClusterQc *out );

// ROWS 定长记录解码（40 B/行 LE）；校验 validity/簇码/NaN 约定。index 为切片内记录序号，
// expectedRow（≥0 时）为该记录须自带的原始行号；缺省 -1 表示等于 index。
QString decodeRowRecord( QByteArrayView bytes, int index, QJsonObject *row, int expectedRow = -1 );

QString encodeWellClusterCursor( const WellClusterReadCursor &state );
bool decodeWellClusterCursor( const QString &cursor, const QString &expectedOperationId, const QString &expectedScopeHash,
                              const QString &expectedArtifactSha, const QString &expectedView, WellClusterReadCursor *out,
                              QString *code );

// 三视图分页（按最终 H7 envelope 真实 UTF-8 字节裁剪，不截 JSON、不丢项）。
QJsonObject buildWellClusterSummaryPage( const ParsedWellClusterQc &qc, const QString &operationId,
                                         const QString &computedBy, const QJsonObject &operationJson,
                                         const QJsonObject &modelRef, int maxEnvelopeBytes, QString *code );
QJsonObject buildWellClusterModelPage( const ClusterModel &model, int firstIndex, int requestedCount, const QString &operationId,
                                       const QString &scopeHash, const QString &modelSha256,
                                       const QJsonObject &operationJson, const QJsonObject &modelRef,
                                       int maxEnvelopeBytes, QString *code );
// samples：rowsBytes 为认证 ROWS 中自 first_index 起的连续切片；totalRows 为成果总行数（manifest byteSize / 40），
// has_more/next_cursor 按它判定；summaryJson 为 compute 记录的 summaryJson。
QJsonObject buildWellClusterSamplesPage( const QJsonObject &summaryJson, QByteArrayView rowsBytes, int totalRows, int firstIndex,
                                         int requestedCount, const QString &operationId, const QString &computedBy,
                                         const QString &scopeHash, const QString &rowsSha256,
                                         const QJsonObject &operationJson, int maxEnvelopeBytes, QString *code );

} // namespace paleo::well_cluster

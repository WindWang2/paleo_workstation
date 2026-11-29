// 层：数据
// services/petrophysatomresult.h — J1 的数值执行与成果读写（纯数据，无宿主对象）。
//
//   · computePetrophysCurve：把冻结快照交给八个已有核之一（不复制公式），写出
//     OUTPUT.las（既有 LasWriter）与 QC.json 到本操作私有目录，再用既有 LasParser
//     反读复核。全程只消费冻结值，不触碰源曲线，也不登记任何目录资产。
//   · buildCurveReadPage：从已认证的 OUTPUT/QC 字节构建有界的 typed 读取页
//     （实际 MD / 数值 / 缺测状态），不接收路径。
#pragma once

#include "petrophysatominputs.h"

#include <QByteArray>
#include <QJsonObject>

#include <functional>

namespace paleo::petrophys_atom
{

struct ComputeResult
{
  bool ok = false;
  QString code;
  QVector<double> values;  // 与快照行对齐；NaN = 缺测
  QVariantMap summary;     // 有界事实（进 operation summary）
  QByteArray qcJson;       // QC.json 全文字节
  QString outputSha256;    // OUTPUT.las 的 SHA-256（十六进制）
  QString qcSha256;        // QC.json 的 SHA-256（十六进制）
  qint64 outputBytes = 0, qcBytes = 0;
};

// 空串 = 通过。privateDir 必须是本操作的私有 attempt 目录。
QString computePetrophysCurve( const PetrophysCurvePlan &plan, const FrozenSnapshot &snapshot,
                               const QString &privateDir, const QString &operationId,
                               const std::function<bool()> &cancelled, ComputeResult *out );

// 发布成员的谱系元数据（来自冻结计划；不含路径）。
QVariantMap petrophysOutputExtra( const PetrophysCurvePlan &plan, const ComputeResult &result );
QVariantMap petrophysQcExtra( const PetrophysCurvePlan &plan, const ComputeResult &result );

// ---- typed 读取 ----
constexpr int kDefaultReadRows = 64;
constexpr int kMaxReadRows = 256;
struct ReadSelection
{
  qlonglong firstRow = 0;
  int rowCount = kDefaultReadRows;
};

// 从已认证的 OUTPUT/QC 端口字节构建一页。先证明这是本原子生成且符合硬上限的
// 成果（QC 的 operation/公式/OUTPUT 摘要 ↔ 实际 LAS 字节、行数、助记符），再对
// 自产 LAS 文本做有界内存解析（不落盘、不收路径）。失败时 code 给出机器码。
// operationId = 被读取的记录（compute 或 publish）；computedByOperationId = 实际执行
// 计算的记录（QC.json 里写的 id；publish 记录取其 sourceOperationId），空 = 同 operationId。
// rows 中缺测以 null + status 表达；NaN 不进 JSON。
QJsonObject buildCurveReadPage( const PetrophysCurvePlan &plan, const QByteArray &lasBytes,
                                const QByteArray &qcBytes, const ReadSelection &selection,
                                const QString &operationId, QString *code,
                                const QString &computedByOperationId = QString() );

} // namespace paleo::petrophys_atom

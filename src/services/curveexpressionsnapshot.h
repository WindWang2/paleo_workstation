// 层：数据
// services/curveexpressionsnapshot.h — M4 内容寻址不可变数值快照读写与校验。
//
// 路径：.paleo/capability-ops/curveexpr-snapshots/<sha256>/snapshot.bin
// 格式：8B magic("PCEXS001") + u32 version(1) + u32 headerLen + compact JSON header
//      + N*f64le mdM + per variable(N*f64le normalizedValues + N*u8 quality + N*u8 valueClass)。
// 所有 NaN 统一为标准 quiet NaN（0x7ff8000000000000），保证同输入内容寻址逐字节一致。
#pragma once

#include "curveexpressioncontract.h"

#include <QString>
#include <QVector>

#include <functional>

namespace paleo::curve_expr_atom
{

enum class SourceValueClass : quint8
{
  Finite = 0,
  SourceNull = 1,
  SourceNaN = 2,
  SourcePosInf = 3,
  SourceNegInf = 4
};

struct FrozenVariableData
{
  QVector<double> normalizedValues; // Finite → 原 double；其余 → canonical quiet NaN
  QVector<quint8> quality;          // SDK 质量位（掩码 7）
  QVector<quint8> valueClass;       // SourceValueClass
};

struct FrozenExpressionSnapshot
{
  QVector<double> mdM; // 规范米制 MD，严格递增
  QVector<FrozenVariableData> variables;
};

QString writeCurveExpressionSnapshot( const QString &projectDir, const CurveExpressionPlan &plan,
                                      const FrozenExpressionSnapshot &snapshot, QString *sha256,
                                      qint64 *bytes, const std::function<bool()> &cancelled = {} );

QString readCurveExpressionSnapshot( const QString &projectDir, const CurveExpressionPlan &plan,
                                     FrozenExpressionSnapshot *snapshot );

QString verifyCurveExpressionSnapshot( const QString &projectDir, const CurveExpressionPlan &plan );

} // namespace paleo::curve_expr_atom

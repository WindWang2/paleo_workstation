// 层：数据
// services/curveexpressioninputs.h — M4 的 SDK 有界读窗、严格同轴检验、逐变量缺测规范与物化编排。
#pragma once

#include "curveexpressioncontract.h"
#include "curveexpressionsnapshot.h"

#include <QString>
#include <QVariantMap>

#include <functional>

namespace paleo::curve_expr_atom
{

struct ReadMetrics
{
  qint64 payloadBytes = 0;
  qint64 legacyBytes = 0;
  qint64 axisBlocks = 0;
  qint64 valueBlocks = 0;
  qint64 windows = 0;
  qint64 metadataRows = 0;
  qint64 metadataTextBytes = 0;
  qint64 sourceRows = 0;

  qint64 chargedBytes() const { return payloadBytes + legacyBytes + metadataTextBytes; }
  QVariantMap toVariantMap() const;
};

// prepare 的唯一物化编排点（宿主 worker 与测试共用）：
// 预留工作内存 → 核对 ModelChangeHead → 去重有界读窗（maxLegacyBytes=0）→
// 严格 m/ft→m 同轴验证 → 逐变量缺测分类与 canonical NaN 规范 → 写入内容寻址快照。
QString materializeCurveExpressionPlan( const QString &modelDirectory, const QString &projectDir,
                                        CurveExpressionPlan *plan,
                                        const BudgetCallbacks &budget = {},
                                        const std::function<bool()> &cancelled = {} );

} // namespace paleo::curve_expr_atom

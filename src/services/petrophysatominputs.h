// 层：数据
// services/petrophysatominputs.h — J1 的 SDK 有界读窗、对齐归一化与冻结数值快照。
//
// 物化只发生在 TaskService worker（prepare 的准备阶段）：从宿主冻结的 modelDirectory
// 只读打开主干 DataService，逐角色按样本下标读取有限窗（maxLegacyBytes = 0，旧存储
// 不物化），前后核对 ModelChangeHead / SourceIndex / 曲线归属 / 井支 / 来源修订与
// 实际返回的单位和深度语义。不调用绑定 Python permit 的 materializeAnalysis，也不
// 经 WellLogSet 自动改选当前主文件。
//
// 读回的窗口按驱动角色对齐并归一化到核单位，写为内容寻址的二进制快照
//（IEEE-754 double，逐位可复现）；compute/恢复只消费快照，不再读取源曲线。
#pragma once

#include "petrophysatomcontract.h"

#include <QVariantMap>
#include <QVector>

#include <functional>

namespace paleo::petrophys_atom
{

// 实际 I/O 计量：SDK 返回的统计逐项累加，预算按 payload + legacy + metadata 文本合计。
struct ReadMetrics
{
  qint64 payloadBytes = 0, legacyBytes = 0, axisBlocks = 0, valueBlocks = 0, windows = 0;
  qint64 metadataRows = 0, metadataTextBytes = 0, sourceRows = 0;
  qint64 chargedBytes() const { return payloadBytes + legacyBytes + metadataTextBytes; }
  QVariantMap toVariantMap() const;
};

// 读回的一个角色窗口（声明单位；缺测统一为 NaN，质量位保留 SDK 语义）。
struct RoleWindow
{
  qlonglong curveId = 0;
  QString curveName, unit, depthType, depthUnit, depthReference;
  QVector<double> depths;  // 声明深度单位，严格递增
  QVector<double> values;  // 声明值单位；缺测 = NaN
  QVector<quint8> quality; // SDK 质量位（掩码 7）：1 来源空值 / 2 阈值异常 / 4 人工修改
};

struct Materialization
{
  bool ok = false;
  QString code;
  QVector<RoleWindow> windows; // 与 plan.roles 同序
  ReadMetrics io;
};

// 按冻结计划逐角色有界读窗。任何核对失败都返回具体机器码，不回落当前主选。
Materialization materializePetrophysWindows( const QString &modelDirectory, const PetrophysCurvePlan &plan,
                                              const std::function<bool()> &cancelled = {} );

// 对齐并归一化后的冻结数值（行对齐；NaN = 缺测）。
struct FrozenCurve
{
  QVector<double> values;  // 规范单位，已对齐到驱动轴
  QVector<quint8> quality; // 精确同轴时为源质量位，重采样后为 0
};
struct FrozenSnapshot
{
  QVector<double> depths;    // 驱动轴（声明深度单位），严格递增
  QVector<FrozenCurve> curves; // 与 plan.roles 同序
};

// 纯值对齐（无 I/O）：精确同轴直接复用；同基准不同网格先做确定的米/英尺换算再
// resampleLinear（不外推、不跨缺失插值、端点行为不变）。驱动轴保持行序与样本数；
// 覆盖/重采样/缺测计数与驱动轴范围写回 plan。空串 = 通过。
QString alignPetrophysWindows( const QVector<RoleWindow> &windows, PetrophysCurvePlan *plan,
                               FrozenSnapshot *snapshot, const std::function<bool()> &cancelled = {} );

// 「本次选中窗口极值」基线：只取冻结 GR 窗口的非空极值，继承该曲线同一单位，
// 在物化时回填冻结计划（compute 只消费、不再推导）。固定基线或非 VSH 公式为空操作。
// 全空或常数 GR（max 不大于 min）→ petrophysics_baseline_degenerate。
QString resolveFrozenBaseline( const FrozenSnapshot &snapshot, PetrophysCurvePlan *plan );

// prepare 的完整物化（唯一编排点，宿主 worker 与测试共用）：有界读窗 → 对齐归一化 →
// 窗口极值基线 → 内容寻址快照 → 物化后校验。进入前 plan 须已通过 validateCurvePlan(plan,false)
// 并带 wellName；成功后 plan 带快照路径/摘要、已解析基线、驱动轴范围与读计量。
QString materializePetrophysPlan( const QString &modelDirectory, const QString &projectDir, PetrophysCurvePlan *plan,
                                  const std::function<bool()> &cancelled = {} );

// 内容寻址快照：.paleo/capability-ops/petrophys-snapshots/<sha256>/curves.bin。
// 写：头 JSON（含计划摘要）+ 小端 IEEE-754 double；目录名 = 文件 SHA-256；整目录
// rename 原子发布。读：可信定位 + 摘要 + 头字段逐项对账，任何不符即不可用。
QString writePetrophysSnapshot( const QString &projectDir, const PetrophysCurvePlan &plan,
                                const FrozenSnapshot &snapshot, QString *sha256, qint64 *bytes,
                                const std::function<bool()> &cancelled = {} );
QString readPetrophysSnapshot( const QString &projectDir, const PetrophysCurvePlan &plan,
                               FrozenSnapshot *snapshot );
QString verifyPetrophysSnapshot( const QString &projectDir, const PetrophysCurvePlan &plan );

} // namespace paleo::petrophys_atom

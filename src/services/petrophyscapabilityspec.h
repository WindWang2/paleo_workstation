// 层：数据
// services/petrophyscapabilityspec.h — J1 原生测井岩石物理曲线原子的身份与合同单一来源。
//
// 一个稳定版本的能力（well.petrophysics_curve @ 1）开放闭合的八个已有公式核
// （algorithms/petrophys.h）。公式 id、每个公式消费的曲线角色、参数键的闭合
// 集合与条件必填只在下面登记一次：AlgorithmSpec.params（默认值/值域的单源）、
// 工具 schema（ai/chat/petrophystools）、请求解码与运行前校验
// （services/petrophysatomcontract）、数值 worker（services/petrophysatomresult）
// 都从这里取，不在工具/worker/合同三处各留一份表。本文件不复制公式实现，
// 也不接受函数名、表达式或任意算法 id。
#pragma once

#include "algorithmspec.h"
#include "capabilityspec.h"

#include <QString>
#include <QStringList>
#include <QVector>

namespace paleo::petrophys_atom
{

// ---- 身份（v1）----
inline constexpr char kCapabilityId[] = "well.petrophysics_curve";
inline constexpr int kContractVersion = 1;
inline constexpr char kToolName[] = "paleo.petrophysics_curve";
inline constexpr char kReadToolName[] = "paleo.petrophysics_curve_read";
inline constexpr char kReadContract[] = "paleo.petrophysics-curve-read.v1";
inline constexpr char kAlgorithmId[] = "native:petrophysics_curve";
inline constexpr int kAlgorithmContractVersion = 1;
inline constexpr char kImplementationVersion[] = "1";
inline constexpr char kPlanSchema[] = "paleo.petrophysics-curve-plan.v1";
inline constexpr char kSnapshotSchema[] = "paleo.petrophysics-snapshot.v1";
inline constexpr char kQcSchema[] = "paleo.petrophysics-curve-qc.v1";

// 输出端口（必需成组）：OUTPUT = LAS 2.0（DEPT + 计算曲线），QC = 有界 JSON 证据。
inline constexpr char kOutputPort[] = "OUTPUT";
inline constexpr char kQcPort[] = "QC";

// ---- 资源预算（v1 固定，不抬高任何共享常量）----
// 每角色采样窗上限与既有数值分析窗口同值；公式最多消费两个角色。
inline constexpr int kMaxSamplesPerRole = 8192;
inline constexpr int kMaxRoles = 2;
// SDK 读取合计预算（payload + metadata 文本 + legacy 物化 + 读取块），与同级
// 既有 8 MiB 数值读取预算同值；legacy 存储不物化（maxLegacyBytes = 0）。
inline constexpr qint64 kReadByteBudget = 8LL * 1024 * 1024;
// LAS + QC 成果总字节硬上限；冻结数值快照、QC 单文件上限。
inline constexpr qint64 kMaxOutputBytes = 8LL * 1024 * 1024;
inline constexpr qint64 kMaxSnapshotBytes = 512LL * 1024;
inline constexpr qint64 kMaxQcBytes = 256LL * 1024;
inline constexpr int kMaxQcAnomalyIntervals = 256;
// LasWriter 的 ~A 文本小数位（派生文本精度，非 IEEE double 逐位无损）。
inline constexpr int kLasValuePrecision = 6;
// 输出助记符沿用旧批处理的 LAS 安全字符/长度约束：[A-Za-z0-9_]{1,16}。
inline constexpr int kMaxMnemonicLength = 16;
inline constexpr int kMaxTextLength = 256;
// 计算曲线的单位固定为体积分数（中子 % 输入在核内除以 100）。
inline constexpr char kOutputUnit[] = "v/v";

// ---- 公式（闭合集合，恰为已有八个核）----
enum class Formula
{
  VshLinear,
  VshLarionovYoung,
  VshLarionovOld,
  VshClavier,
  PhiDensity,
  PhiNeutron,
  PhiSonicWyllie,
  SwArchie
};

// ---- 曲线角色（闭合集合）----
enum class Role
{
  GR,
  RHOB,
  NPHI,
  DT,
  RT,
  PHI
};

struct FormulaContract
{
  Formula formula = Formula::VshLinear;
  const char *id = nullptr;    // 稳定 id（工具参数与冻结计划）
  const char *label = nullptr; // 稳定英文标签（成果元数据，非 UI 文案）
  QVector<Role> roles;          // 恰为该公式消费的角色
};

QVector<FormulaContract> formulaContracts(); // 八项，顺序稳定
bool formulaFromId( const QString &id, Formula *formula );
QString formulaId( Formula formula );
QString formulaLabel( Formula formula );
QString roleId( Role role );
bool roleFromId( const QString &id, Role *role );

// SwArchie 的孔隙度来源决定第二角色：phi_curve → PHI，density_inline → RHOB
// （后者是同一原子内既有的两步核：phiDensity → swArchie，不是新 DAG 节点）。
QVector<Role> rolesForFormula( Formula formula, bool archieInlineDensity );
// 四个 GR 基线公式（共用 GR 角色与基线参数族）。
bool isVshFormula( Formula formula );

inline constexpr char kBaselineFixed[] = "fixed";
inline constexpr char kBaselineWindowExtrema[] = "window_extrema";
inline constexpr char kPorosityPhiCurve[] = "phi_curve";
inline constexpr char kPorosityDensityInline[] = "density_inline";

// ---- 参数键（AlgorithmSpec.params 的 key；解码、schema、校验只引用这里）----
namespace key
{
inline constexpr char kFormula[] = "FORMULA";
inline constexpr char kOutputMnemonic[] = "OUTPUT_MNEMONIC";
inline constexpr char kOutputDescription[] = "OUTPUT_DESCRIPTION";
inline constexpr char kGrBaselineMode[] = "GR_BASELINE_MODE";
inline constexpr char kGrMin[] = "GR_MIN";
inline constexpr char kGrMax[] = "GR_MAX";
inline constexpr char kGrBaselineUnit[] = "GR_BASELINE_UNIT";
inline constexpr char kRhoMa[] = "RHO_MA";
inline constexpr char kRhoFluid[] = "RHO_FLUID";
inline constexpr char kDensityUnit[] = "DENSITY_UNIT";
inline constexpr char kDtMa[] = "DT_MA";
inline constexpr char kDtFluid[] = "DT_FLUID";
inline constexpr char kSonicUnit[] = "SONIC_UNIT";
inline constexpr char kCp[] = "CP";
inline constexpr char kNeutronUnit[] = "NEUTRON_UNIT";
inline constexpr char kArchiePorositySource[] = "ARCHIE_POROSITY_SOURCE";
inline constexpr char kPorosityUnit[] = "POROSITY_UNIT";
inline constexpr char kArchieA[] = "ARCHIE_A";
inline constexpr char kArchieM[] = "ARCHIE_M";
inline constexpr char kArchieN[] = "ARCHIE_N";
inline constexpr char kRw[] = "RW";
inline constexpr char kRwUnit[] = "RW_UNIT";
inline constexpr char kSwClampToOne[] = "SW_CLAMP_TO_ONE";
inline constexpr char kQcBandEnabled[] = "QC_BAND_ENABLED";
inline constexpr char kQcLo[] = "QC_LO";
inline constexpr char kQcHi[] = "QC_HI";
} // namespace key

// 该公式允许出现的参数键（闭合集合；此外一律拒绝，不静默忽略）。
// 该参数在 AlgorithmSpec 里的下界 0 是严格 > 0（核前提见 resolveCanonical）；schema 投影据此
// 写 exclusiveMinimum。只读词表，不另立第二份常数表。
bool paramMinimumExclusive( const QString &name );
QStringList applicableParams( Formula formula, bool archieInlineDensity );
// 该公式在给定模式下无默认值、必须显式给出的参数键（含随 GR 基线模式与
// Archie 孔隙度来源变化的部分）。grBaselineMode 不属于该公式的取值时 ok=false。
QStringList requiredParams( Formula formula, bool archieInlineDensity,
                            const QString &grBaselineMode, bool *ok );
// 可省略的键（有合同默认值或纯描述）：QC 带门默认 [0,1]（与旧批处理同值的
// 显式默认，不是专家阈值）、SW_CLAMP_TO_ONE 默认 true、输出描述可空。
QStringList optionalParams();

// ---- 注册表工厂 ----
// CapabilityRegistry::table() 的单项工厂（Callable；compute 不暗中发布）。
CapabilitySpec petrophysCurveCapabilitySpec();
// AlgorithmSpecRegistry::allSpecs() 追加的本原子算法描述（端口 + 参数默认值/域）。
void appendPetrophysCurveSpec( QVector<AlgorithmSpec> *specs );

} // namespace paleo::petrophys_atom

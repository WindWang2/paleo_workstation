// 层：数据
// services/curveexpressioncapabilityspec.h — M4 受管测井曲线受限表达式计算原子的身份与合同单一来源。
//
// 一个稳定版本的能力（well.curve_expression @ 1 / native:curve_expression @ 1）开放
// 既有纯 C++ 数值核（algorithms/curveexpr.h）：
//   · prepare：校验 WellRef / axis / 0..8 别名绑定 / 受限 curveexpr DSL 语法与工作量，
//     从 SDK 有界读窗（maxLegacyBytes = 0），严格同轴（m/ft→m 逐点一致）并冻结不可变快照；
//   · compute-only：只继承 prepare 的持久 operationId，分块求值（≤1024 行/块，块间取消）
//     产出三端口私有成果（expression.las + rows.bin + qc.json）；
//   · publish：只成组提交已计算的三端口为 agent_result，不重算、不写回 well_log、不自动显示。
#pragma once

#include "algorithmspec.h"
#include "capabilityspec.h"

#include <QtGlobal>
#include <QString>
#include <QVector>

#include <functional>

namespace paleo::curve_expr_atom
{

// ---- 身份与版本（v1 单一权威）----
inline constexpr char kCapabilityId[] = "well.curve_expression";
inline constexpr int kContractVersion = 1;
inline constexpr char kToolName[] = "paleo.curve_expression";
inline constexpr char kReadToolName[] = "paleo.curve_expression_read";
inline constexpr char kAlgorithmId[] = "native:curve_expression";
inline constexpr int kAlgorithmContractVersion = 1;
inline constexpr char kImplementationVersion[] = "1";

inline constexpr char kPlanSchema[] = "paleo.curve-expression-plan.v1";
inline constexpr char kPlanFactsSchema[] = "paleo.curve-expression-facts.v1";
inline constexpr char kSnapshotSchema[] = "paleo.curve-expression-snapshot.v1";
inline constexpr char kQcSchema[] = "paleo.curve-expression-qc.v1";
inline constexpr char kReadContract[] = "paleo.curve-expression-read.v1";
inline constexpr char kReadCursorSchema[] = "paleo.curve-expression-read-cursor.v1";
inline constexpr char kCompilerVersion[] = "curveexpr-strict.v1";
inline constexpr char kInputNormalizationVersion[] = "curve-input-norm.v1";

// ---- 输出端口（三端口必需成组）----
inline constexpr char kOutputPort[] = "OUTPUT";
inline constexpr char kRowsPort[] = "ROWS";
inline constexpr char kQcPort[] = "QC";
inline constexpr char kOutputFileName[] = "expression.las";
inline constexpr char kRowsFileName[] = "rows.bin";
inline constexpr char kQcFileName[] = "qc.json";

// ---- 二进制格式魔数与版本 ----
inline constexpr char kSnapshotMagic[] = "PCEXS001";
inline constexpr quint32 kSnapshotFormatVersion = 1;
inline constexpr char kRowsMagic[] = "PCEXR001";
inline constexpr quint32 kRowsFormatVersion = 1;
inline constexpr qint64 kRowsHeaderBytes = 32;
inline constexpr qint64 kRowsRecordBytes = 32;

// ---- 首版工程支持域限额（所有上限共同成立）----
inline constexpr int kMaxExpressionBytes = 4096;
inline constexpr int kMaxVariables = 8;
inline constexpr int kMaxAliasBytes = 32;
inline constexpr int kMaxAstNodes = 1024;
inline constexpr int kMaxEvalTreeDepth = 128;
inline constexpr int kMaxParserNesting = 128;
inline constexpr int kMaxSamples = 65536;
inline constexpr qint64 kMaxTotalNodeVisits = 32LL * 1024 * 1024;
inline constexpr int kChunkRows = 1024;

inline constexpr qint64 kReadByteBudget = 64LL * 1024 * 1024;
inline constexpr qint64 kMaxSnapshotBytes = 16LL * 1024 * 1024;
inline constexpr qint64 kMaxCombinedOutputBytes = 16LL * 1024 * 1024;
inline constexpr qint64 kMaxQcBytes = 128LL * 1024;
inline constexpr qint64 kMaxWorkingMemoryBytes = 128LL * 1024 * 1024;

inline constexpr int kLasValuePrecision = 6;
inline constexpr int kMaxMnemonicLength = 16;
inline constexpr int kMaxTextLength = 256;
inline constexpr int kMaxUnitAnnotationLength = 64;

inline constexpr int kDefaultReadRows = 64;
inline constexpr int kMaxReadRows = 256;

// ---- 单位诚实状态（不把调用方标签伪装成已验证物理量纲）----
inline constexpr char kUnitStatusUnknown[] = "unknown";
inline constexpr char kUnitStatusCallerDeclaredUnverified[] = "caller_declared_unverified";
inline constexpr char kDimensionalValidationNotPerformed[] = "not_performed";

// ---- 参数键（AlgorithmSpec.params 单源）----
namespace key
{
inline constexpr char kExpression[] = "EXPRESSION";
inline constexpr char kOutputMnemonic[] = "OUTPUT_MNEMONIC";
inline constexpr char kOutputDescription[] = "OUTPUT_DESCRIPTION";
inline constexpr char kOutputUnitAnnotation[] = "OUTPUT_UNIT_ANNOTATION";
} // namespace key

// ---- 预算回调与 RAII 租约（services 层不依赖 workflow::ProcessBudgetLedger）----
struct BudgetCallbacks
{
  std::function<qint64()> limit;
  std::function<bool( qint64 )> tryReserve;
  std::function<void( qint64 )> release;
};

class BudgetGuard
{
public:
  BudgetGuard() = default;
  explicit BudgetGuard( BudgetCallbacks cb ) : m_callbacks( std::move( cb ) ) {}
  BudgetGuard( const BudgetGuard & ) = delete;
  BudgetGuard &operator=( const BudgetGuard & ) = delete;
  ~BudgetGuard() { releaseNow(); }

  bool reserve( qint64 bytes, qint64 hardCeiling );
  void releaseNow();
  qint64 reservedBytes() const { return m_reservedBytes; }

private:
  BudgetCallbacks m_callbacks;
  qint64 m_reservedBytes = 0;
  bool m_active = false;
};

CapabilitySpec curveExpressionCapabilitySpec();
void appendCurveExpressionSpec( QVector<AlgorithmSpec> *specs );

} // namespace paleo::curve_expr_atom

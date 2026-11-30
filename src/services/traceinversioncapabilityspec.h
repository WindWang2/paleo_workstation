// 层：数据
// services/traceinversioncapabilityspec.h — K1 受管单道相对阻抗反演原子的身份与合同单一来源。
//
// 一个稳定版本的能力（seismic.trace_relative_inversion @ 1）开放闭合的两个已有反演核
// （bandlimitedInversion 与 sparseSpikeInversion，固定 lowFreq=nullptr）。方法、参数键、
// 域约束、默认值、预算硬界与相对阻抗语义标识均只在此登记一次；工具 schema、请求解码、
// 计划建立与数值计算均从这里投影，不在多处维护平行词表。
#pragma once

#include "algorithmspec.h"
#include "capabilityspec.h"

#include <QString>
#include <QStringList>
#include <QVector>

namespace paleo::trace_inversion_atom
{

// ---- 身份与契约版本（v1）----
inline constexpr char kCapabilityId[] = "seismic.trace_relative_inversion";
inline constexpr int kContractVersion = 1;
inline constexpr char kAlgorithmId[] = "native:trace_relative_inversion";
inline constexpr int kAlgorithmContractVersion = 1;
inline constexpr char kImplementationVersion[] = "1";

inline constexpr char kInputsToolName[] = "paleo.trace_inversion_inputs";
inline constexpr char kComputeToolName[] = "paleo.trace_relative_inversion";
inline constexpr char kReadToolName[] = "paleo.trace_inversion_read";

inline constexpr char kInputsContract[] = "paleo.trace-inversion-inputs.v1";
inline constexpr char kInputRefContract[] = "paleo.trace-inversion-input-ref.v1";
inline constexpr char kPlanSchema[] = "paleo.trace-relative-inversion-plan.v1";
inline constexpr char kSnapshotSchema[] = "paleo.trace-relative-inversion-snapshot.v1";
inline constexpr char kQcSchema[] = "paleo.trace-relative-inversion-qc.v1";
inline constexpr char kReadContract[] = "paleo.trace-inversion-read.v1";
inline constexpr char kReadCursorSchema[] = "paleo.trace-inversion-read-cursor.v1";

// ---- 四成员必需输出集 ----
inline constexpr char kReflectivityPort[] = "REFLECTIVITY";
inline constexpr char kRelativePort[] = "RELATIVE";
inline constexpr char kWaveletPort[] = "WAVELET";
inline constexpr char kQcPort[] = "QC";

// ---- 两种不可混同的相对阻抗语义 ----
inline constexpr char kSemanticsBandlimitedLogRelative[] = "log_relative_demeaned";
inline constexpr char kSemanticsSparseSeedOneRatio[] = "seed_one_recursive_ratio";
inline constexpr char kDimensionlessUnit[] = "1";

// ---- 资源、工作量与输出硬上限（与能力描述、预检、分配前检查同源）----
inline constexpr int kMinTraceSamples = 16;
inline constexpr int kMaxTraceSamples = 65536;
inline constexpr int kMinWaveletSamples = 3;
inline constexpr int kMaxWaveletSamples = 513;
inline constexpr int kMinSparseIterations = 8;
inline constexpr int kMaxSparseIterations = 2000;
inline constexpr qint64 kMaxSparseWorkOps = 250000000LL;
inline constexpr qint64 kMaxPrepareMemoryBytes = 16LL * 1024 * 1024;
inline constexpr qint64 kMaxComputeMemoryBytes = 32LL * 1024 * 1024;
inline constexpr qint64 kMaxPortF32Bytes = 4LL * kMaxTraceSamples;
inline constexpr qint64 kMaxWaveletJsonBytes = 64LL * 1024;
inline constexpr qint64 kMaxQcJsonBytes = 128LL * 1024;
inline constexpr qint64 kMaxSnapshotBytes = 512LL * 1024;
inline constexpr int kDefaultReadSamples = 64;
inline constexpr int kMaxReadSamples = 256;
inline constexpr int kDefaultInputsPageSize = 16;
inline constexpr int kMaxInputsPageSize = 32;
inline constexpr int kInputsLinkScanCap = 256;
inline constexpr int kMaxTextLength = 256;

// ---- 闭合枚举 ----
enum class Method
{
  Bandlimited,
  SparseSpike
};

enum class LambdaMode
{
  Fixed,
  AutoExisting
};

inline constexpr char kMethodBandlimited[] = "bandlimited";
inline constexpr char kMethodSparseSpike[] = "sparse_spike";
inline constexpr char kWaveletTypeRicker[] = "ricker";
inline constexpr char kLambdaModeFixed[] = "fixed";
inline constexpr char kLambdaModeAutoExisting[] = "auto_existing";
inline constexpr char kDefaultAmplitudeScaleBasis[] = "caller_supplied_scale";

bool methodFromId( const QString &id, Method *method );
QString methodId( Method method );
QString relativeSemanticsId( Method method );

bool lambdaModeFromId( const QString &id, LambdaMode *mode );
QString lambdaModeId( LambdaMode mode );

// ---- 参数键（AlgorithmSpec.params 的 key；外部不暴露无作用的 LOW_CUT_HZ）----
namespace key
{
inline constexpr char kMethod[] = "METHOD";
inline constexpr char kWaveletType[] = "WAVELET_TYPE";
inline constexpr char kWaveletFreqHz[] = "WAVELET_FREQ_HZ";
inline constexpr char kWaveletLengthMs[] = "WAVELET_LENGTH_MS";
inline constexpr char kWaveletPhaseDeg[] = "WAVELET_PHASE_DEG";
inline constexpr char kAmplitudeScale[] = "AMPLITUDE_SCALE";
inline constexpr char kAmplitudeScaleBasis[] = "AMPLITUDE_SCALE_BASIS";
inline constexpr char kMaxClampedFraction[] = "MAX_CLAMPED_FRACTION";
inline constexpr char kLambdaMode[] = "LAMBDA_MODE";
inline constexpr char kLambda[] = "LAMBDA";
inline constexpr char kMaxIterations[] = "MAX_ITERATIONS";
inline constexpr char kRelativeTolerance[] = "RELATIVE_TOLERANCE";
} // namespace key

bool paramMinimumExclusive( const QString &name );
QStringList applicableParams( Method method );
QStringList requiredParams( Method method, const QString &lambdaMode, bool *ok );
QStringList optionalParams( Method method );

// ---- 注册表工厂 ----
CapabilitySpec traceRelativeInversionCapabilitySpec();
void appendTraceRelativeInversionSpec( QVector<AlgorithmSpec> *specs );

} // namespace paleo::trace_inversion_atom

// 层：数据
// services/synthetictracecapabilityspec.h — L1 受管井曲线合成地震记录原子的权威身份与合同单一来源。
//
// 固定能力 well.synthetic_trace @ 1（AlgorithmSpec native:well_synthetic_trace @ 1），
// 开放已有 AC/DEN＋明确逐井时深关系的 2 ms Ricker 合成地震记录核。参数、端口、
// 预算与支持域上限均在此单一登记，供工具 schema、请求解码、计划预检与计算复用。
#pragma once

#include "algorithmspec.h"
#include "capabilityspec.h"

#include <QString>
#include <QVector>

namespace paleo::synthetic_atom
{

// ---- 身份与契约版本（v1）----
inline constexpr char kCapabilityId[] = "well.synthetic_trace";
inline constexpr int kContractVersion = 1;
inline constexpr char kAlgorithmId[] = "native:well_synthetic_trace";
inline constexpr int kAlgorithmContractVersion = 1;
inline constexpr char kImplementationVersion[] = "1";

inline constexpr char kInputsToolName[] = "paleo.synthetic_inputs";
inline constexpr char kComputeToolName[] = "paleo.synthetic_trace";
inline constexpr char kReadToolName[] = "paleo.synthetic_trace_read";

inline constexpr char kInputsContract[] = "paleo.synthetic-inputs.v1";
inline constexpr char kInputsCursorSchema[] = "paleo.synthetic-inputs-cursor.v1";
inline constexpr char kTdRefContract[] = "paleo.synthetic-td-ref.v1";
inline constexpr char kPlanSchema[] = "paleo.synthetic-trace-plan.v1";
inline constexpr char kSnapshotSchema[] = "paleo.synthetic-trace-snapshot.v1";
inline constexpr char kQcSchema[] = "paleo.synthetic-trace-qc.v1";
inline constexpr char kReadContract[] = "paleo.synthetic-trace-read.v1";
inline constexpr char kReadCursorSchema[] = "paleo.synthetic-trace-read-cursor.v1";

// ---- 三成员必需输出集 ----
inline constexpr char kTimePort[] = "TIME";
inline constexpr char kAmplitudePort[] = "AMPLITUDE";
inline constexpr char kQcPort[] = "QC";

inline constexpr char kDimensionlessUnit[] = "dimensionless";
inline constexpr char kCanonicalAcUnit[] = "us/m";
inline constexpr char kCanonicalDenUnit[] = "g/cm3";
inline constexpr char kCanonicalMdUnit[] = "m";
inline constexpr char kCanonicalTimeUnit[] = "ms";
inline constexpr char kCanonicalTimeType[] = "TWT";

// ---- 资源、工作量与输出硬上限（与能力描述、预检、分配前检查同源）----
inline constexpr int kMinCurveSamples = 2;
inline constexpr int kMaxCurveSamples = 65536;
inline constexpr qint64 kMaxCurveReadBytes = 16LL * 1024 * 1024;
inline constexpr int kMaxTdPoints = 100000;
// SDK readTimeDepthAtRevision 允许单条 payload 原文最多 64 MiB；在读取前按
// 原文 + QJsonDocument DOM + vector<TimeDepthPoint>(<=100k 点) 的保守上界向
// ProcessBudgetLedger 预留 96 MiB，提取出纯数值数组后立即归还解析预留。
inline constexpr qint64 kTdParseConservativeReserveBytes = 96LL * 1024 * 1024;
inline constexpr int kMaxOutputSamples = 32768;
inline constexpr qint64 kMaxWorkOps = 200000000LL;
inline constexpr qint64 kMaxTimePortBytes = qint64( kMaxOutputSamples ) * 8;
inline constexpr qint64 kMaxAmplitudePortBytes = qint64( kMaxOutputSamples ) * 4;
inline constexpr qint64 kMaxQcJsonBytes = 64LL * 1024;
inline constexpr qint64 kMaxSnapshotBytes = 16LL * 1024 * 1024;
inline constexpr qint64 kMaxComputeMemoryBytes = 32LL * 1024 * 1024;
inline constexpr int kDefaultInputsPageSize = 16;
inline constexpr int kMaxInputsPageSize = 32;
inline constexpr int kInputsSlotScanCap = 64;
inline constexpr int kInputsBindingScanCap = 256;
inline constexpr int kDefaultReadSamples = 128;
inline constexpr int kMaxReadSamples = 512;
inline constexpr int kMaxTextLength = 256;

// ---- 参数默认值与严格采样支持域（2 ms → 500 Hz 采样率，Nyquist 250 Hz）----
inline constexpr double kDefaultRickerHz = 25.0;
inline constexpr double kMinExclusiveRickerHz = 0.0;
inline constexpr double kMaxExclusiveRickerHz = 250.0;
inline constexpr double kOutputSampleIntervalMs = 2.0;

namespace key
{
inline constexpr char kRickerHz[] = "ricker_hz";
} // namespace key

// ---- 注册表工厂 ----
CapabilitySpec syntheticTraceCapabilitySpec();
void appendSyntheticTraceSpec( QVector<AlgorithmSpec> *specs );

} // namespace paleo::synthetic_atom

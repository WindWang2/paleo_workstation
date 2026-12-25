// 层：数据
// services/wellclustercapabilityspec.h — M1 受管多曲线原生聚类模型拟合与应用原子的权威身份与合同单一来源。
//
// 固定能力 well.cluster_model @ 1（AlgorithmSpec native:well_cluster_model @ 1），
// 把既有 cluster::kmeans / 对角协方差 cluster::gmm / cluster::predict 数值核接入
// 生产 Agent：同井 2–8 条有序曲线的显式连续行窗形成精确样本矩阵，FIT 拟合并
// 保存实际模型与训练变换，APPLY 把同一模型及训练变换用于另一口井。参数、端口、
// 预算与支持域上限均在此单一登记，供工具 schema、请求解码、计划预检与计算复用。
// 簇码是模型中心的原始 0-based 顺序，无地质标签含义。
#pragma once

#include "algorithmspec.h"
#include "capabilityspec.h"

#include <QString>
#include <QVector>

namespace paleo::well_cluster
{

// ---- 身份与契约版本（v1）----
inline constexpr char kCapabilityId[] = "well.cluster_model";
inline constexpr int kContractVersion = 1;
inline constexpr char kAlgorithmId[] = "native:well_cluster_model";
inline constexpr int kAlgorithmContractVersion = 1;
inline constexpr char kImplementationVersion[] = "1";

inline constexpr char kComputeToolName[] = "paleo.well_cluster";
inline constexpr char kReadToolName[] = "paleo.well_cluster_read";

inline constexpr char kModelRefSchema[] = "paleo.well-cluster-model-ref.v1";
inline constexpr char kModelSchema[] = "paleo.well-cluster-model.v1";
inline constexpr char kPlanSchema[] = "paleo.well-cluster-plan.v1";
inline constexpr char kSnapshotSchema[] = "paleo.well-cluster-snapshot.v1";
inline constexpr char kQcSchema[] = "paleo.well-cluster-qc.v1";
inline constexpr char kReadContract[] = "paleo.well-cluster-read.v1";
inline constexpr char kReadCursorSchema[] = "paleo.well-cluster-read-cursor.v1";

// ---- 四端口必需输出集 ----
inline constexpr char kModelPort[] = "MODEL";
inline constexpr char kLabelsPort[] = "LABELS";
inline constexpr char kRowsPort[] = "ROWS";
inline constexpr char kQcPort[] = "QC";

// ---- 模式、方法与规范化词 ----
inline constexpr char kModeFit[] = "fit";
inline constexpr char kModeApply[] = "apply";
inline constexpr char kMethodKMeans[] = "kmeans";
inline constexpr char kMethodDiagGmm[] = "diag_gmm";
inline constexpr char kCanonicalMdUnit[] = "m";
// 训练变换唯一口径：FaciesClassificationService::standardizeMatrix 的全样本 Welford
// 总体 mean/sd（常量列 sd=1）。版本串写入 MODEL，APPLY 只复用不重估。
inline constexpr char kTransformKind[] = "welford_population_standardize_v1";
inline constexpr char kConfidenceKMeans[] = "relative_squared_distance_margin";
inline constexpr char kConfidenceGmm[] = "maximum_posterior";

namespace key
{
inline constexpr char kMethod[] = "method";
inline constexpr char kK[] = "k";
inline constexpr char kSeed[] = "seed";
inline constexpr char kMaxIterations[] = "max_iterations";
} // namespace key

// ---- 资源、工作量与输出硬上限（与能力描述、预检、分配前检查同源）----
// 以下均为工程支持域上限，不是地学阈值。
inline constexpr int kMinFeatures = 2;
inline constexpr int kMaxFeatures = 8;
inline constexpr int kMinWindowRows = 2;
inline constexpr int kMaxWindowRows = 65536;
inline constexpr int kMinK = 1;
inline constexpr int kMaxK = 32;
inline constexpr int kMinIterations = 1;
inline constexpr int kMaxIterations = 200;
// 原核缺省值冻结（cluster::Options）：seed=42、maxIterations=100、tolerance=1e-6、
// varianceFloor=1e-6。tolerance 是 KMeans 中心位移/EM 对数似然相对变化的停止阈值，
// varianceFloor 是 GMM 对角方差下限；两者只影响数值迭代，不是地质判据。
inline constexpr int kDefaultK = 2;
inline constexpr char kDefaultSeed[] = "42";
inline constexpr int kDefaultIterations = 100;
inline constexpr double kKernelTolerance = 1e-6;
inline constexpr double kVarianceFloor = 1e-6;
inline constexpr qint64 kMaxSdKReadBytes = 64LL * 1024 * 1024; // 两阶段全部 SDK 读取累计
inline constexpr int kRowRecordBytes = 40;                     // rows.bin 每行固定字节（无 native padding）
inline constexpr qint64 kMaxRowsPortBytes = qint64( kMaxWindowRows ) * kRowRecordBytes;
inline constexpr qint64 kMaxModelBytes = 64LL * 1024;
inline constexpr qint64 kMaxQcJsonBytes = 128LL * 1024;
// LasWriter 固定 6 位小数：每行 5 列 × ≤25 字符 + 分隔 + 换行 ≤ 130 B，加头部 4 KiB。
inline constexpr qint64 kMaxLasTextBytes = qint64( kMaxWindowRows ) * 130 + 4096;
// 冻结快照：N×(MD 8 + 有效位掩码 1 + 每特征 (值 8 + 质量 1)) + 头 8 KiB + APPLY 内嵌认证模型 64 KiB。
inline constexpr qint64 kMaxSnapshotBytes = qint64( kMaxWindowRows ) * ( 9 + kMaxFeatures * 9 ) + 8192 + kMaxModelBytes;
inline constexpr qint64 kMaxWorkOps = 4000000000LL;      // n×k×d×迭代口径的预检上限
inline constexpr qint64 kMaxEmBufferBytes = 64LL * 1024 * 1024; // GMM 责任度缓冲上限（永不传 0=无界）
inline constexpr qint64 kMaxComputeMemoryBytes = 160LL * 1024 * 1024;
inline constexpr int kReadPageBytes = 24 * 1024;          // Recovery 单页上限，不抬高
inline constexpr int kMaxModelReadPages = 4;              // 4×24 KiB ≥ 64 KiB MODEL
inline constexpr int kMaxQcReadPages = 8;                 // 8×24 KiB ≥ 128 KiB QC
inline constexpr int kDefaultReadRows = 256;
inline constexpr int kMaxReadRows = 512;
inline constexpr int kDefaultReadCenters = 16;
inline constexpr int kMaxReadCenters = 32;
inline constexpr int kMaxTextLength = 256;
inline constexpr double kAxisPointToleranceUlps = 4.0; // 各特征 MD 换算到 m 后逐点相同（仅容许 ≤4 ULP 换算舍入）
inline constexpr double kWeightSumTolerance = 1e-9;    // GMM 权重和为 1 的适配器校验容差（核只校验正权重）
inline constexpr double kLasRowQuantum = 1e-6;          // LAS 6 位小数的量化步长

// ---- 注册表工厂 ----
CapabilitySpec wellClusterCapabilitySpec();
void appendWellClusterSpec( QVector<AlgorithmSpec> *specs );

} // namespace paleo::well_cluster

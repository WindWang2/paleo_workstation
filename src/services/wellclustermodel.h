// 层：数据
// services/wellclustermodel.h — M1 聚类模型字节合同、训练变换、真实 KMeans/对角 GMM 调用与受控 APPLY。
#pragma once

#include "wellclustercontract.h"
#include "wellclusterinputs.h"

#include <QByteArray>
#include <QString>

#include <cstddef>
#include <cstdint>
#include <vector>

namespace paleo::well_cluster
{

// ---- 模型（model.json 的内存形态；全部数值有限）----
struct ClusterModel
{
  QString method; // kmeans | diag_gmm
  int k = 0;      // 实际（effective）簇数 = centers 行数
  int dimensions = 0;
  std::vector<double> centers;    // k × d 行主序，训练标准化空间
  std::vector<double> variances;  // GMM：k × d 对角方差；KMeans：空
  std::vector<double> weights;    // k；KMeans 为经验占比（可为 0），GMM 为正且和为 1
  std::vector<double> mean;       // 训练总体均值（d）
  std::vector<double> sd;         // 训练总体标准差（d，常量列 = 1）
  std::vector<bool> constantColumns;
  qint64 populationN = 0;
  struct Feature
  {
    int slot = 0;
    QString curveName;
    QString unit;
  };
  std::vector<Feature> features; // 有序，d 项
  bool processed = true;
  QString trainingOperationId;
  QString trainingWellEntityId;
  QString trainingModelWellId;
  int rowsRequested = 0;
  int rowsValid = 0;
  QString sampleMatrixSha256;
  QString maskSha256;
  QString kRequested;
  QString seed;
  int maxIterations = 0;
  int iterations = 0;
  std::vector<double> objectiveHistory;
  double bic = 0.0;
  bool hasBic = false;
  bool chunkedEm = false;
  bool likelihoodDecreased = false;
  bool isGmm() const { return method == QLatin1String( kMethodDiagGmm ); }
};

// 逐样点结果（按 compact 行序；原始行回填由调用方按 sourceRow 完成）
struct ClusterPredictions
{
  std::vector<int> labels;              // 0-based 簇码
  std::vector<double> confidence;       // KMeans 相对平方距离 margin / GMM 最大 posterior
  std::vector<double> squaredDistance;  // 训练标准化空间的 squared Euclidean
  ClusterModel model;                   // 实际模型
  int iterations = 0;
  std::vector<double> objectiveHistory;
  double bic = 0.0;
  bool hasBic = false;
  bool chunkedEm = false;
  bool likelihoodDecreased = false;
};

// 行主序 n×d 有限矩阵（与 cluster::Matrix 同布局；本头不直接 include algorithms/ 重头）。
struct RowMajorMatrix
{
  std::size_t dimensions = 0;
  std::vector<double> values;
  std::size_t rows() const { return dimensions ? values.size() / dimensions : 0; }
};

// compact 行矩阵：仅有效行，保持原始行序；sourceRow[i] 为第 i 个 compact 行的原始请求行号。
struct CompactMatrix
{
  RowMajorMatrix matrix;
  std::vector<quint64> sourceRow;
};

CompactMatrix compactValidRows( const FrozenClusterSnapshot &snapshot );

// ---- 模型字节合同 ----
// 编码为规范 model.json（紧凑、键序固定）；任何非有限值拒绝。不含自身 hash。
QByteArray encodeClusterModel( const ClusterModel &model, QString *code );
// 严格解码：精确键集、全部数值有限、形状/维度一致、版本精确；GMM 另校权重和为 1。
bool decodeClusterModel( QByteArrayView bytes, ClusterModel *model, QString *code );
// 模型不变量复核（编码前与解码后共用）。
QString validateClusterModel( const ClusterModel &model );

// 特征合同兼容校验：APPLY 请求的 slot/曲线名/单位/processed 必须与训练合同一致。
QString checkFeatureContract( const ClusterModel &model, const WellClusterPlan &plan );

// ---- FIT：Welford 总体标准化 → cluster::kmeans / cluster::gmm → 不变量复核 ----
// operationId 为执行拟合的 compute-only 持久 operation（写入模型训练来源）。
QString fitClusterModel( const WellClusterPlan &plan, const CompactMatrix &compact, const QString &operationId,
                         const BudgetCallbacks &budget, const std::function<bool()> &cancelled,
                         ClusterPredictions *out );

// ---- APPLY：认证模型固定仿射变换 → cluster::predict（不重估、不重排、不 fit）----
QString applyClusterModel( const ClusterModel &model, const WellClusterPlan &plan, const CompactMatrix &compact,
                           const BudgetCallbacks &budget, const std::function<bool()> &cancelled,
                           ClusterPredictions *out );

} // namespace paleo::well_cluster

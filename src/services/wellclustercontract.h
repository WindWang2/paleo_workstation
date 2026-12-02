// 层：数据
// services/wellclustercontract.h — M1 受管多曲线原生聚类模型拟合与应用的纯值数据合同。
#pragma once

#include "domain/documentrelation.h"
#include "domain/wellref.h"
#include "wellclustercapabilityspec.h"

#include <QJsonObject>
#include <QString>
#include <QVariantMap>
#include <QVector>

#include <functional>

namespace paleo::well_cluster
{

// ---- 预算抽象（services 层不引入 workflow::ProcessBudgetLedger，由 workflow 注入）----
struct BudgetCallbacks
{
  std::function<qint64()> limit;
  std::function<bool( qint64 )> tryReserve;
  std::function<void( qint64 )> release;
};

struct BudgetGuard
{
  BudgetCallbacks callbacks;
  qint64 reservedBytes = 0;
  bool active = false;

  BudgetGuard() = default;
  explicit BudgetGuard( BudgetCallbacks cb ) : callbacks( std::move( cb ) ) {}
  BudgetGuard( const BudgetGuard & ) = delete;
  BudgetGuard &operator=( const BudgetGuard & ) = delete;
  ~BudgetGuard() { releaseNow(); }

  bool reserve( qint64 bytes, qint64 hardCeiling );
  void releaseNow();
};

// ---- 曲线输入引用（消费 query_project:well_curves 公开的 input_ref）----
struct CurveInputRef
{
  document::SourceRef source;
  QString sourceVersionId;
  qlonglong wellId = 0;
  qlonglong logSetId = 0;
  qlonglong curveId = 0;
  QString unit;
  QString depthType;
  QString depthUnit;
  QString depthReference;
  qlonglong totalSamples = 0;
  QString wellboreKey; // 选填；非空时须在全部特征来源均证明同井支

  bool operator==( const CurveInputRef & ) const = default;
};

struct CurveWindowSelection
{
  CurveInputRef ref;
  int firstSample = 0;
  int sampleCount = 0;

  bool operator==( const CurveWindowSelection & ) const = default;
};

bool parseCurveInputRef( const QJsonObject &json, CurveInputRef *out, QString *code );
QJsonObject curveInputRefJson( const CurveInputRef &ref );

// ---- 有序特征：slot 即样本矩阵列序，MD 只作行坐标不进矩阵 ----
struct FeatureSelection
{
  int slot = 0;
  QString curveName;
  CurveWindowSelection window;

  bool operator==( const FeatureSelection & ) const = default;
};

// ---- 模型引用：仅指向本族 FIT 产物的 MODEL 端口，对象形状不代表授权 ----
struct ModelRef
{
  int contractVersion = kContractVersion;
  QString implementationVersion;
  QString operationId; // 持久 FIT operation（compute-only 或其 publish 记录）
  QString portId;
  QString sha256;
  qint64 byteSize = 0;

  bool operator==( const ModelRef & ) const = default;
};

bool parseModelRef( const QJsonObject &json, ModelRef *out, QString *code );
QJsonObject modelRefJson( const ModelRef &ref );

// ---- FIT 受限参数（APPLY 不接受）----
struct FitParameters
{
  QString method = QString::fromLatin1( kMethodKMeans );
  int kRequested = kDefaultK;
  quint64 seed = 42;
  int maxIterations = kDefaultIterations;
  QVariantMap effective;

  bool isGmm() const { return method == QLatin1String( kMethodDiagGmm ); }
  bool operator==( const FitParameters & ) const = default;
};

// ---- 两工具严格请求解码 ----
struct WellClusterRequest
{
  QString phase; // prepare | compute-only | publish
  bool hasPrepareInputs = false;
  QString mode; // fit | apply
  document::WellRef well;
  QVector<FeatureSelection> features;
  bool processed = true;
  FitParameters fit;
  ModelRef modelRef;
  QString sourceOperationId;
  QVariantMap parameters; // 原始 parameters（仅用于宿主摘要），fit 已解码进 fit
};

enum class ReadView { Summary, Model, Samples };

struct WellClusterReadRequest
{
  QString operationId;
  ReadView view = ReadView::Summary;
  int firstIndex = 0;
  int count = 0; // 0 = 该视图缺省页长
  QString cursor;
  bool hasFirstIndex = false;
  bool hasCount = false;
};

QString decodeWellClusterRequest( const QJsonObject &arguments, WellClusterRequest *request );
QString decodeWellClusterReadRequest( const QJsonObject &arguments, WellClusterReadRequest *request );
QString readViewName( ReadView view );

// ---- 冻结计划（prepare 物化后持久化的唯一事实）----
struct FeaturePlan
{
  int slot = 0;
  QString curveName;
  QString unit; // 声明单位，原样记录，不换算
  CurveWindowSelection window;
  QString depthScaleSourceUnit; // 窗口实际声明深度单位（MD 仅作行坐标规范换算到 m）
  double depthScaleToM = 1.0;
  qint64 missingCount = 0;   // quality bit0
  qint64 nonFiniteCount = 0; // NaN/Inf
  qint64 nullCount = 0;      // 约定 null 哨兵值
  qint64 outOfRangeCount = 0;
  qint64 editedCount = 0;

  bool operator==( const FeaturePlan & ) const = default;
};

// APPLY 的认证模型来源（operation evidence；不冒充 Catalog version）
struct SourceModelPlan
{
  QString fitOperationId;      // 原 FIT compute-only operation
  QString recordOperationId;   // 实际持有 MODEL 端口的记录（FIT compute-only 或其 publish）
  QString sha256;
  qint64 byteSize = 0;
  QString publishedModelVersionId; // FIT 已发布且经验证时的 MODEL 目录版本；未发布为空
};

struct WellClusterPlan
{
  int contractVersion = kContractVersion;
  QString implementationVersion = QString::fromLatin1( kImplementationVersion );
  QString mode;
  document::WellRef well;
  bool processed = true;
  QVector<FeaturePlan> features;
  FitParameters fit;        // mode == fit
  ModelRef modelRef;        // mode == apply
  SourceModelPlan sourceModel; // mode == apply
  QString wellboreScope;    // "well" | "wellbore"
  QString wellboreKey;
  QString mdReference;

  bool materialized = false;
  int rows = 0;
  int validRows = 0;
  double firstMdM = 0.0;
  double lastMdM = 0.0;
  double minStepM = 0.0;
  double maxStepM = 0.0;
  QString sampleMatrixSha256;
  QString maskSha256;
  QString snapshotPath;
  QString snapshotSha256;
  qint64 snapshotBytes = 0;
  QVariantMap readMetrics;
  QVariantMap estimate;

  QJsonObject toJson() const;
  static bool fromJson( const QJsonObject &json, WellClusterPlan *plan, QString *code );
  QStringList parentVersionIds() const;
};

QString validateWellClusterPlan( const WellClusterPlan &plan, bool materialized );
QString wellClusterPlanDigest( const WellClusterPlan &plan );
QString finalizeWellClusterPlan( const WellClusterRequest &request, WellClusterPlan *plan );
QJsonObject wellClusterPlanFacts( const WellClusterPlan &plan );
QString wellClusterSnapshotRelativePath( const QString &sha256 );

// 规范意图（幂等键来源）：改变井、模式、特征/slot/窗、processed、模型引用或 FIT 参数必改变摘要。
QJsonObject normalizedWellClusterIntent( const QJsonObject &baseIntent, const QVariantMap &inputs,
                                         const QVariantMap &parameters, const QString &bindingMode );

// ---- 资源估算 ----
struct ResourceEstimate
{
  bool ok = false;
  QString code;
  qint64 workOps = 0;
  qint64 prepareReserveBytes = 0;
  qint64 computeMemoryBytes = 0;
  qint64 maxOutputBytes = 0;
  qint64 emBufferBytes = 0;
  QVariantMap toVariantMap() const;
};

ResourceEstimate estimatePrepareResources( int rows, int features, bool withModel );
// predictOnly=true 为 APPLY（单遍 cluster::predict）；否则按 FIT 的 KMeans/GMM 迭代口径。
ResourceEstimate estimateComputeResources( int rows, int validRows, int features, int k, int maxIterations,
                                           bool gmm, bool predictOnly );

bool isBoundedText( const QString &text, int maximum = kMaxTextLength );
bool isDecimalId( const QString &text, qlonglong *value, bool allowZero = false );
bool isOpaqueId( const QString &text );

} // namespace paleo::well_cluster

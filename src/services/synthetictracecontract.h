// 层：数据
// services/synthetictracecontract.h — L1 受管井曲线合成地震记录的纯值数据合同。
#pragma once

#include "domain/documentrelation.h"
#include "domain/wellref.h"
#include "synthetictracecapabilityspec.h"

#include <QJsonObject>
#include <QString>
#include <QVariantMap>

#include <functional>

namespace paleo::synthetic_atom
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

// ---- 严格单位解析（仅闭合白名单；缺单位或未知别名一律拒绝）----
struct UnitScale
{
  bool ok = false;
  QString rawUnit;
  QString canonicalUnit;
  double scale = 1.0;
};

UnitScale resolveAcUnit( const QString &unit );
UnitScale resolveDenUnit( const QString &unit );
UnitScale resolveMdUnit( const QString &unit );
UnitScale resolveTdTimeUnits( const QString &timeUnit, const QString &timeType, const QString &timeSign );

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
  QString wellboreKey; // 选填；非空时须在两曲线与 TD 来源均证明同井支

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

// ---- 时深用途引用（paleo.synthetic_inputs 返回 / paleo.synthetic_trace 消费）----
struct TdSelectionRef
{
  int contractVersion = kContractVersion;
  QString bindingId;
  document::RelationUseSpec use;
  document::ModelObjectRef objectRef;

  bool operator==( const TdSelectionRef & ) const = default;
};

bool parseTdSelectionRef( const QJsonObject &json, TdSelectionRef *out, QString *code );
QJsonObject tdSelectionRefJson( const TdSelectionRef &ref );

// ---- 三工具严格请求解码 ----
struct SyntheticInputsRequest
{
  document::WellRef well;
  int pageSize = kDefaultInputsPageSize;
  QString cursor;
};

struct SyntheticTraceRequest
{
  QString phase; // prepare | compute-only | publish
  bool hasPrepareInputs = false;
  document::WellRef well;
  CurveWindowSelection ac;
  CurveWindowSelection den;
  TdSelectionRef tdRef;
  bool processed = true;
  QString sourceOperationId;
  double rickerHz = kDefaultRickerHz;
  QVariantMap parameters;
};

struct SyntheticReadRequest
{
  QString operationId;
  int firstSample = 0;
  int sampleCount = kDefaultReadSamples;
  QString cursor;
  bool hasFirstSample = false;
  bool hasSampleCount = false;
};

QString decodeSyntheticInputsRequest( const QJsonObject &arguments, SyntheticInputsRequest *request );
QString decodeSyntheticTraceRequest( const QJsonObject &arguments, SyntheticTraceRequest *request );
QString decodeSyntheticReadRequest( const QJsonObject &arguments, SyntheticReadRequest *request );

// ---- 资源估算 ----
struct ResourceEstimate
{
  bool ok = false;
  QString code;
  int curveSamples = 0;
  int tdPoints = 0;
  int retainedInterfaces = 0;
  int outputSamples = 0;
  qint64 workOps = 0;
  qint64 prepareCurveReserveBytes = 0;
  qint64 tdParseReserveBytes = 0;
  qint64 computeMemoryBytes = 0;
  qint64 maxOutputBytes = 0;
  QVariantMap toVariantMap() const;
};

ResourceEstimate estimatePrepareResources( int curveSamples );
ResourceEstimate estimateComputeResources( int curveSamples, int tdPoints, int retainedInterfaces,
                                           int outputSamples );

// ---- 冻结计划（prepare 物化后持久化的唯一事实）----
struct SyntheticTracePlan
{
  int contractVersion = kContractVersion;
  QString implementationVersion = QString::fromLatin1( kImplementationVersion );
  document::WellRef well;
  CurveWindowSelection ac;
  CurveWindowSelection den;
  TdSelectionRef tdRef;
  QString tdAssetId;
  QString tdVersionId;
  QString targetVolumeVersionId;
  bool processed = true;
  QString wellboreScope; // "well" | "wellbore"
  QString wellboreKey;
  QString mdReference;

  // 单位与缩放（prepare 时冻结）
  QString acOriginalUnit;
  double acScaleToUsPerM = 1.0;
  QString denOriginalUnit;
  double denScaleToGPerCc = 1.0;
  QString acDepthOriginalUnit;
  double acDepthScaleToM = 1.0;
  QString denDepthOriginalUnit;
  double denDepthScaleToM = 1.0;
  QString tdDepthOriginalUnit;
  double tdDepthScaleToM = 1.0;
  QString tdTimeOriginalUnit;
  QString tdTimeType;
  QString tdTimeReference;
  QString tdTimeSign;
  double tdTimeScaleToMs = 1.0;

  // 有效参数
  double rickerHz = kDefaultRickerHz;
  QVariantMap effectiveParameters;

  // 物化后由真实冻结快照回填
  bool materialized = false;
  int curveSamples = 0;
  int tdPoints = 0;
  int retainedInterfaces = 0;
  int expectedOutputSamples = 0;
  double minRetainedTwtMs = 0.0;
  double maxRetainedTwtMs = 0.0;
  double expectedTStartMs = 0.0;
  double expectedTEndMs = 0.0;
  qint64 acEditedCount = 0;
  qint64 acOutOfRangeCount = 0;
  qint64 denEditedCount = 0;
  qint64 denOutOfRangeCount = 0;
  double minMdStepM = 0.0;
  double maxMdStepM = 0.0;
  double medianMdStepM = 0.0;
  bool irregularSpacing = false;
  double acQuantMaxAbsUsPerM = 0.0;
  double denQuantMaxAbsGPerCc = 0.0;
  QString snapshotPath;
  QString snapshotSha256;
  qint64 snapshotBytes = 0;
  QVariantMap readMetrics;
  QVariantMap estimate;

  QJsonObject toJson() const;
  static bool fromJson( const QJsonObject &json, SyntheticTracePlan *plan, QString *code );
  QVariantMap tdDependencyVariant() const;
};

QString validateSyntheticPlan( const SyntheticTracePlan &plan, bool materialized );
QString syntheticPlanDigest( const SyntheticTracePlan &plan );
QString finalizeSyntheticPlan( const SyntheticTraceRequest &request, SyntheticTracePlan *plan );
QJsonObject syntheticPlanFacts( const SyntheticTracePlan &plan );
QString syntheticSnapshotRelativePath( const QString &sha256 );

// 规范意图（幂等键来源）：改变井、曲线窗、TD 选择/修订、processed 或 ricker_hz 必改变摘要。
QJsonObject normalizedSyntheticIntent( const QJsonObject &baseIntent, const QVariantMap &inputs,
                                       const QVariantMap &parameters, const QString &bindingMode );

bool isBoundedText( const QString &text, int maximum = kMaxTextLength );
bool isDecimalId( const QString &text, qlonglong *value, bool allowZero = false );
bool isOpaqueId( const QString &text );

} // namespace paleo::synthetic_atom

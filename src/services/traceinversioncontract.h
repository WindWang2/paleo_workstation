// 层：数据
// services/traceinversioncontract.h — K1 受管单道相对阻抗反演的纯值数据合同。
#pragma once

#include "domain/documentrelation.h"
#include "traceinversioncapabilityspec.h"

#include <QJsonObject>
#include <QString>
#include <QVariantMap>

#include <functional>

namespace paleo::trace_inversion_atom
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

// ---- 地震输入引用（paleo.trace_inversion_inputs 返回 / paleo.trace_relative_inversion 消费）----
struct SeismicSamplingDecl
{
  int sampleCount = 0;
  double firstTime = 0.0;
  double sampleInterval = 0.0;
  QString timeUnit;       // "ms" | "s"
  QString timeType;       // "TWT"
  QString timeReference;  // declared datum or "unknown"
  double timeScaleToMs = 1.0;
  double firstTimeMs = 0.0;
  double sampleIntervalMs = 0.0;
};

struct SeismicInputRef
{
  int contractVersion = kContractVersion;
  QString assetId;
  QString versionId;
  QString surveyEntityId;
  QString surveyName;
  QString modelGeneration;
  document::ModelObjectRef volume;
  SeismicSamplingDecl sampling;
  qlonglong traceCount = 0;
  QString amplitudeUnit;
};

bool parseSeismicInputRef( const QJsonObject &json, SeismicInputRef *ref, QString *code );
QJsonObject seismicInputRefJson( const SeismicInputRef &ref );

// ---- 三工具请求解码 ----
struct InputsRequest
{
  QString assetId;
  QString versionId;
  int pageSize = kDefaultInputsPageSize;
  QString cursor;
};

struct InversionRequest
{
  QString phase; // prepare | compute-only | publish
  bool hasInputRef = false;
  SeismicInputRef inputRef;
  qlonglong traceIndex = -1;
  QString sourceOperationId;
  Method method = Method::Bandlimited;
  QVariantMap parameters;
};

struct ReadRequest
{
  QString operationId;
  int firstSample = 0;
  int sampleCount = kDefaultReadSamples;
  QString cursor;
  bool hasFirstSample = false;
  bool hasSampleCount = false;
};

QString decodeInputsRequest( const QJsonObject &arguments, InputsRequest *request );
QString decodeInversionRequest( const QJsonObject &arguments, InversionRequest *request );
QString decodeReadRequest( const QJsonObject &arguments, ReadRequest *request );

// ---- 资源估算 ----
struct ResourceEstimate
{
  bool ok = false;
  QString code;
  int sampleCount = 0;
  int waveletSamples = 0;
  int fftLength = 0;
  int maxIterations = 0;
  qint64 prepareBytes = 0;
  qint64 computeBytes = 0;
  qint64 workOps = 0;
  qint64 maxOutputBytes = 0;
  QVariantMap toVariantMap() const;
};

ResourceEstimate estimateTraceInversionResources( Method method, int sampleCount, double sampleIntervalMs,
                                                  double waveletFreqHz, double waveletLengthMs,
                                                  int maxIterations );

// ---- 冻结计划（prepare 物化后持久化的唯一事实）----
struct TraceInversionPlan
{
  int contractVersion = kContractVersion;
  QString implementationVersion = QString::fromLatin1( kImplementationVersion );
  Method method = Method::Bandlimited;
  SeismicInputRef inputRef;
  qlonglong traceIndex = -1;
  QVariantMap effectiveParameters;
  QString waveletType = QString::fromLatin1( kWaveletTypeRicker );
  double waveletFreqHz = 0.0;
  double waveletLengthMs = 0.0;
  double waveletPhaseDeg = 0.0;
  double amplitudeScale = 0.0;
  QString amplitudeScaleBasis = QString::fromLatin1( kDefaultAmplitudeScaleBasis );
  double maxClampedFraction = 0.05;
  LambdaMode lambdaMode = LambdaMode::AutoExisting;
  double lambda = 0.0;
  int maxIterations = 200;
  double relativeTolerance = 1e-4;

  // 物化后由真实冻结快照回填
  bool materialized = false;
  int waveletSampleCount = 0;
  double waveletT0Ms = 0.0;
  double waveletActualLengthMs = 0.0;
  double waveletDominantFreqHz = 0.0;
  QString waveletSha256;
  QString traceSha256;
  qint64 missingCount = 0;
  QString snapshotPath;
  QString snapshotSha256;
  qint64 snapshotBytes = 0;
  QVariantMap readMetrics;
  QVariantMap estimate;

  QJsonObject toJson() const;
  static bool fromJson( const QJsonObject &json, TraceInversionPlan *plan, QString *code );
};

QString validateInversionPlan( const TraceInversionPlan &plan, bool materialized );
QString traceInversionPlanDigest( const TraceInversionPlan &plan );
QString finalizeInversionPlan( const InversionRequest &request, TraceInversionPlan *plan );
QString finalizeInversionPlan( const QJsonObject &arguments, TraceInversionPlan *plan );
QJsonObject traceInversionPlanFacts( const TraceInversionPlan &plan );
QString traceInversionSnapshotRelativePath( const QString &sha256 );

// 规范意图（幂等键来源）：改变 method、输入、子波、标定或正则化参数必改变摘要。
QJsonObject normalizedInversionIntent( const QJsonObject &baseIntent, const QVariantMap &inputs,
                                       const QVariantMap &parameters, const QString &bindingMode );

bool isBoundedText( const QString &text, int maximum = kMaxTextLength );
bool isDecimalId( const QString &text, qlonglong *value, bool allowZero = false );
bool isOpaqueId( const QString &text );

} // namespace paleo::trace_inversion_atom

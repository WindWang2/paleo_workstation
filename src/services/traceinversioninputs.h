// 层：数据
// services/traceinversioninputs.h — K1 地震来源发现、全道有界读取、子波生成与冻结快照。
#pragma once

#include "domain/documentsource.h"
#include "traceinversioncontract.h"

#include <QVector>

#include <functional>
#include <vector>

namespace paleo::trace_inversion_atom
{

// ---- 发现阶段（只在 worker 只读打开 DataService，绝不读振幅或写模型）----
struct DiscoveryCandidateInput
{
  QString linkEntityId;
  QString linkEntityType;
  QString linkRole;
  QString surveyName;
  QString surveyGeneration;
  bool linkUnresolved = false;
  bool linkPrimary = false;
  int linkOrdinal = 0;
  qlonglong areaModelVolumeId = 0;
};

struct DiscoveryWorkerRequest
{
  QString modelDirectory;
  QString documentId;
  QString assetId;
  QString versionId;
  QString versionGeneration;
  document::SourceRecord source;
  QVector<DiscoveryCandidateInput> candidates;
};

struct DiscoveryCandidateOutput
{
  QString surveyEntityId;
  QString surveyName;
  qlonglong volumeId = 0;
  QString linkRole;
  bool linkPrimary = false;
  bool supported = false;
  QString reason;
  SeismicInputRef inputRef;
  QString amplitudeUnit;
};

struct DiscoveryWorkerResult
{
  bool ok = false;
  QString code;
  QString modelGeneration;
  QVector<DiscoveryCandidateOutput> candidates;
};

DiscoveryWorkerResult verifySeismicInversionInputs( const DiscoveryWorkerRequest &request,
                                                    const std::function<bool()> &cancelled = {} );

// ---- 冻结快照（prepare 物化；compute/恢复仅消费快照，不再读源道）----
struct FrozenTraceSnapshot
{
  QByteArray traceFloat32Le;
  std::vector<float> traceSamples; // 与 plan.inputRef.sampling.sampleCount 等长，无 ±Inf，NaN 保持
  QByteArray waveletJsonBytes;
  QByteArray waveletSamplesFloat32Le;
  std::vector<float> waveletSamples;
  double waveletT0Ms = 0.0;
  double waveletDtMs = 0.0;
};

QString materializeTraceInversionPlan( const QString &modelDirectory, const QString &projectDir,
                                       const document::SourceRecord &source, TraceInversionPlan *plan,
                                       const BudgetCallbacks &budget = {},
                                       const std::function<bool()> &cancelled = {} );

QString readTraceInversionSnapshot( const QString &projectDir, const TraceInversionPlan &plan,
                                    FrozenTraceSnapshot *snapshot );

QString verifyTraceInversionSnapshot( const QString &projectDir, const TraceInversionPlan &plan );

} // namespace paleo::trace_inversion_atom

// 层：数据
// services/synthetictraceinputs.h — L1 时深候选核验、受控 SDK 读数、资源预检与冻结快照管理。
#pragma once

#include "domain/documentrelation.h"
#include "services/documentrelationresolver.h"
#include "synthetictracecontract.h"

#include <QByteArray>
#include <QVector>

#include <functional>
#include <vector>

namespace paleo::synthetic_atom
{

struct TdDiscoveryInput
{
  QString bindingId;
  document::RelationUseSpec use;
  document::ModelObjectRef objectRef;
  document::SourceRecord source;
  QString selectionCode;
};

struct TdDiscoveryOutput
{
  QString bindingId;
  document::RelationUseSpec use;
  document::ModelObjectRef objectRef;
  QString sourceVersionId;
  QString selectionCode;
  QString objectName;
  QString wellboreKey;
  bool executable = false;
  QString reason;
};

struct TdDiscoveryWorkerRequest
{
  QString modelDirectory;
  document::WellRef well;
  QVector<TdDiscoveryInput> candidates;
};

struct TdDiscoveryWorkerResult
{
  bool ok = false;
  QString code;
  QString modelGeneration;
  QVector<TdDiscoveryOutput> candidates;
};

struct FrozenSyntheticSnapshot
{
  std::vector<double> mdM;
  std::vector<float> acUsPerM;
  std::vector<float> denGPerCc;
  std::vector<quint8> acQuality;
  std::vector<quint8> denQuality;
  std::vector<double> tdMdM;
  std::vector<double> tdTwtMs;
};

// Worker 线程纯只读校验候选 TD 绑定当前性与来源有效性（不读点阵，不写模型）。
TdDiscoveryWorkerResult verifyTdDiscoveryCandidates( const TdDiscoveryWorkerRequest &request,
                                                     const std::function<bool()> &cancelled );

// Prepare 阶段在 worker 线程物化不可变数值快照（只收值快照，不触碰 Catalog/Session/Widget）。
QString materializeSyntheticTracePlan( const QString &modelDirectory, const QString &projectDir,
                                       const document::SourceRecord &acSource,
                                       const document::SourceRecord &denSource,
                                       const document::SourceRecord &tdSource,
                                       const document::SourceRecord &targetVolumeSource,
                                       const document::RelationResolveRequest &tdRequest,
                                       SyntheticTracePlan *plan, const BudgetCallbacks &budget,
                                       const std::function<bool()> &cancelled );

// 只读校验并解码冻结快照；compute-only 仅从此处读取数值输入。
QString verifySyntheticSnapshot( const QString &projectDir, const SyntheticTracePlan &plan );
QString readSyntheticSnapshot( const QString &projectDir, const SyntheticTracePlan &plan,
                               FrozenSyntheticSnapshot *out );

} // namespace paleo::synthetic_atom

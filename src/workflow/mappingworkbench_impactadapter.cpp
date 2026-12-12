// 层：功能
// 影响分析/受控重算/版本对比 façade：MappingWorkbench 公共 API 原样保留，
// 状态机、作业世代与计算全部委托 MappingImpactAnalyzer（#978 批 3）。
#include "mappingworkbench.h"

#include "../services/paleotaskservice.h"

#include "mappingevidenceindexsync.h"
#include "mappingimpactanalyzer.h"

QVariantMap MappingWorkbench::analyzeImpact(const QVariantMap &change,
                                            QString *error) {
  return m_impactAnalyzer->analyzeImpact(change, error);
}

bool MappingWorkbench::startImpactAnalysis(const QString &layerId,
                                           const QString &horizon,
                                           QString *error) {
  return m_impactAnalyzer->startImpactAnalysis(layerId, horizon, error,
                                               m_taskSvc.data());
}

bool MappingWorkbench::impactAnalysisBusy() const {
  return m_impactAnalyzer->impactAnalysisBusy();
}

void MappingWorkbench::cancelImpactAnalysis() {
  m_impactAnalyzer->cancelImpactAnalysis();
}

QVariantMap MappingWorkbench::recomputePlan(const QVariantMap &impactResult,
                                            QString *error) {
  return m_impactAnalyzer->recomputePlan(impactResult, error);
}

QVariantMap MappingWorkbench::executeRecompute(const QVariantMap &plan,
                                               QString *error) {
  return m_impactAnalyzer->executeRecompute(plan, error, m_taskSvc != nullptr);
}

QVariantMap MappingWorkbench::compareVersions(const QString &oldVersionId,
                                              const QString &newVersionId,
                                              QString *error) {
  return m_impactAnalyzer->compareVersions(oldVersionId, newVersionId, error);
}

bool MappingWorkbench::startVersionCompare(const QString &layerId,
                                           QString *error) {
  return m_impactAnalyzer->startVersionCompare(layerId, error, m_taskSvc.data());
}

bool MappingWorkbench::versionCompareBusy() const {
  return m_impactAnalyzer->versionCompareBusy();
}

void MappingWorkbench::cancelVersionCompare() {
  m_impactAnalyzer->cancelVersionCompare();
}

QVariantMap MappingWorkbench::analyzeLayerVersionImpact(
    const QString &layerId, const QString &horizon, QString *error) {
  return m_impactAnalyzer->analyzeLayerVersionImpact(layerId, horizon, error);
}

QVariantMap MappingWorkbench::compareWithRecomputeSource(const QString &layerId,
                                                         QString *error) {
  return m_impactAnalyzer->compareWithRecomputeSource(layerId, error);
}

// G08/X9 证据反向检索与索引后台同步（#978 批 1 提取至
// MappingEvidenceIndexSync）：公共 API 原样保留，编排/状态全部委托组件。
// 批 3 拆分影响分析 TU 后，这两个薄 façade 与其他 workbench 转发同址维护。
QVariantList MappingWorkbench::evidenceReverseQuery(const QString &name,
                                                    const QString &argument,
                                                    QString *error,
                                                    QVariantMap *meta) {
  return m_evidenceIndexSync->reverseQuery(name, argument, error, meta, m_taskSvc);
}

bool MappingWorkbench::startEvidenceIndexSync(QString *error) {
  return m_evidenceIndexSync->startSync(error, m_taskSvc);
}

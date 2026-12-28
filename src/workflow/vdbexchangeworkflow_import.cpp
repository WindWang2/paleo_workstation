// 层：功能
#include "vdbexchangeworkflow.h"

#include "../catalog/datacatalog.h"
#include "../services/paleotaskservice.h"
#include "../services/projectdata.h"
#include "../services/vdbtransferstore.h"
#include "../workflow/folderimport.h"

#include <QDir>
#include <QHash>
#include <QMap>
#include <QSet>
#include <QVariantMap>

#include <algorithm>

namespace paleo::vdb {

void VdbExchangeWorkflow::importStaged(qint64 jobId) {
  auto it = m_jobs.find(jobId);
  if (it == m_jobs.end()) return;
  if (m_closing) { finishJob(jobId); return; }
  auto job = it.value();
  if (job->generation != m_projectGeneration) { finishJob(jobId); return; }
  if (!m_store || !m_store->isOpen() || !hasProject()) { finishJob(jobId); return; }
  const auto completion = job->completionError;
  if (completion.has() && completion.kind != VdbErrorKind::Cancelled) {
    QSet<QString> handled;
    for (const auto &row : job->results) handled.insert(row.resourceId);
    for (const auto &resource : job->request.resources) {
      if (handled.contains(resource.resourceId)) continue;
      VdbDownloadResult row;
      row.resourceId = resource.resourceId;
      row.transferId = job->transferIds.value(resource.resourceId);
      row.outcome = VdbDownloadOutcome::Failed;
      row.message = completion.message;
      row.errorType = vdbErrorTypeName(completion.kind);
      job->results.append(row);
      settleTransfer(row.transferId, VdbTransferStage::Failed, vdbErrorTypeName(completion.kind), completion.message);
    }
    job->staged.clear();
    finishJob(jobId, completion.message);
    return;
  }
  // 认井与导入器同一条规矩：名字归一化之后比（去掉空格、连字符、下划线，不分大小写，
  // DataCatalog::normalizeWellName）——分层、井斜、时深在导入器里就是这么认的。测井更严（写法不同
  // 要用户显式选井），交给导入器去报；这里只拦“哪都找不到这口井”。
  QSet<QString> wells;
  for (const auto &well : m_project->wells()) wells.insert(DataCatalog::normalizeWellName(well.name));
  QSet<QString> heads; for (const auto &file : job->staged)
    if (file.importType == "well_head") heads.insert(DataCatalog::normalizeWellName(file.wellName));
  QVector<VdbStagedFile> ready;
  for (const auto &file : job->staged) {
    const QString well = DataCatalog::normalizeWellName(file.wellName);
    if (file.importType != "well_head" && !file.wellName.isEmpty() &&
        !wells.contains(well) && !heads.contains(well)) {
      VdbDownloadResult row;
      row.resourceId = file.resource.resourceId; row.transferId = file.transferId;
      row.outcome = VdbDownloadOutcome::Failed;
      row.message = tr("工程里没有井 %1，先下载它的井头信息").arg(file.wellName);
      job->results.append(row);
      job->batch.setPhase(file.resource.resourceId, VdbBatchPhase::Failed, row.message);
      settleTransfer(file.transferId, VdbTransferStage::Failed, "WellMissing", row.message);
    } else ready.append(file);
  }
  job->staged = ready;
  if (job->staged.isEmpty()) { finishJob(jobId); return; }
  std::stable_sort(job->staged.begin(), job->staged.end(), [](const auto &a, const auto &b) {
    return a.importType == "well_head" && b.importType != "well_head";
  });
  QStringList paths; QMap<QString, QString> overrides; QMap<QString, QVariantMap> tableMappings;
  for (const auto &file : job->staged) {
    paths.append(file.path); overrides.insert(file.path, file.importType);
    // 井头表的坐标系随表交给导入器：工程有坐标系时，导入器要求井口表声明来源（#664）。
    if (file.importType == "well_head" && !file.crs.isEmpty()) tableMappings.insert(file.path, {{"crs", file.crs}});
    job->batch.setPhase(file.resource.resourceId, VdbBatchPhase::Importing, {});
    settleTransfer(file.transferId, VdbTransferStage::Importing, {}, {});
  }
  if (!m_destroying) emit downloadBatchProgress(job->batch.snapshot());
  const auto alive = QPointer<VdbExchangeWorkflow>(this);
  const auto project = QPointer<ProjectDataFacade>(m_project);
  const auto catalog = QPointer<DataCatalog>(m_catalog);
  const auto store = QPointer<VdbTransferStore>(m_store);
  const quint64 generation = job->generation;
  const auto guard = [alive, project, catalog, store, generation] {
    if (!alive || !project || !catalog || !store) return false;
    return alive->m_projectGeneration == generation && alive->m_project == project.data() &&
           alive->m_catalog == catalog.data() && alive->m_store == store.data() && store->isOpen();
  };
  auto done = [this, alive, jobId, job](const QVector<FolderRowResult> &rows, const QString &error, bool cancelled) {
    if (!alive || !m_jobs.contains(jobId)) return;
    if (job->generation != m_projectGeneration || !m_catalog || !m_store || !m_store->isOpen()) {
      finishJob(jobId);
      return;
    }
    QHash<QString, FolderRowResult> byPath; for (const auto &row : rows) byPath.insert(row.path, row);
    for (const auto &file : job->staged) {
      VdbDownloadResult result;
      result.resourceId = file.resource.resourceId; result.transferId = file.transferId;
      const auto found = byPath.constFind(file.path);
      if (found == byPath.cend()) {
        result.outcome = cancelled ? VdbDownloadOutcome::Cancelled : VdbDownloadOutcome::Failed;
        result.message = error.isEmpty() ? tr("导入未返回该文件的结果") : error;
        result.errorType = "Import";
        settleTransfer(file.transferId, result.outcome == VdbDownloadOutcome::Cancelled
                         ? VdbTransferStage::Cancelled : VdbTransferStage::Failed, "Import", result.message);
        job->batch.setPhase(file.resource.resourceId,
                            result.outcome == VdbDownloadOutcome::Cancelled ? VdbBatchPhase::Cancelled : VdbBatchPhase::Failed,
                            result.message);
        job->results.append(result); continue;
      }
      const auto &row = found.value();
      if (row.outcome != FolderRowResult::Outcome::Imported) {
        result.outcome = VdbDownloadOutcome::Failed; result.message = row.message; result.errorType = "Import";
        settleTransfer(file.transferId, VdbTransferStage::Failed, "Import", row.message);
        job->batch.setPhase(file.resource.resourceId, VdbBatchPhase::Failed, row.message);
        job->results.append(result); continue;
      }
      const auto version = m_catalog->currentVersion(row.assetId); QString publicationError;
      const auto transfer = m_store->find(file.transferId);
      const QVariantMap source{{"typeCode", file.resource.typeCode}, {"resourceId", file.resource.resourceId},
          {"sha256", file.receipt.sha256}, {"uploadLogId", transfer ? transfer->uploadLogId : QString()},
          {"wellboreName", file.wellboreName}};
      if (version.id.isEmpty() || !m_catalog->updateVersionExtra(version.id, {{"vdb", source}}, &publicationError)) {
        result.outcome = VdbDownloadOutcome::Failed;
        result.message = publicationError.isEmpty() ? tr("找不到导入版本") : publicationError;
        result.errorType = "Publication";
        settleTransfer(file.transferId, VdbTransferStage::Failed, "Publication", result.message);
        job->batch.setPhase(file.resource.resourceId, VdbBatchPhase::Failed, result.message);
        if (job->task) job->task->failPublication(result.message);
        job->results.append(result); continue;
      }
      result.outcome = row.message.contains(QStringLiteral("字节已在库"))
                           ? VdbDownloadOutcome::AlreadyInProject : VdbDownloadOutcome::Imported;
      result.assetId = row.assetId; result.versionId = version.id; result.message = row.message;
      for (const auto &well : m_project->wells())
        if (DataCatalog::normalizeWellName(well.name) == DataCatalog::normalizeWellName(file.wellName))
          result.wellId = well.id;
      settleTransfer(file.transferId, result.outcome == VdbDownloadOutcome::AlreadyInProject
                   ? VdbTransferStage::AlreadyInProject : VdbTransferStage::Imported, {}, {});
      job->batch.setPhase(file.resource.resourceId, VdbBatchPhase::Succeeded,
                          result.outcome == VdbDownloadOutcome::AlreadyInProject ? tr("工程中已存在") : QString());
      m_store->update(file.transferId, [this, result, file](VdbTransferRecord &record) {
        record.assetId = result.assetId; record.versionId = result.versionId; record.wellId = result.wellId;
        record.stagingPath = QDir(m_catalog->projectDir()).relativeFilePath(file.path);
      });
      job->results.append(result);
    }
    finishJob(jobId);
  };
  if (job->task && job->task->cancelRequested()) {
    if (!m_importer || !m_importer->importService()) {
      done({}, tr("导入编排未就绪"), false);
      return;
    }
    FolderImportWorkflow synchronous(m_importer->importService(), nullptr);
    synchronous.importFiles(paths, overrides, paths, done, {}, {}, {}, {}, {}, tableMappings, guard, false);
  } else importFiles(job->task, paths, overrides, tableMappings, guard, done);
}

} // namespace paleo::vdb

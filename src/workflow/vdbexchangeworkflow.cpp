// 层：功能
#include "vdbexchangeworkflow.h"

#include "../catalog/datacatalog.h"
#include "../metadata/managedpath.h"
#include "../metadata/paleoprojectfile.h"
#include "../services/paleotaskservice.h"
#include "../services/projectdata.h"
#include "../services/vdbgateway.h"
#include "../services/vdbtransferstore.h"
#include "../workflow/folderimport.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDebug>
#include <QDir>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QMetaObject>
#include <QSettings>
#include <QVariantMap>

#include <algorithm>
#include <limits>

namespace paleo::vdb {
QString vdbErrorTypeName(VdbErrorKind kind) {
  switch (kind) {
  case VdbErrorKind::Network: return "Network";
  case VdbErrorKind::Limit: return "Limit";
  case VdbErrorKind::Configuration: return "Configuration";
  case VdbErrorKind::LocalFile: return "LocalFile";
  case VdbErrorKind::Authentication: return "Authentication";
  case VdbErrorKind::Permission: return "Permission";
  case VdbErrorKind::Contract: return "Contract";
  case VdbErrorKind::RemoteFailure: return "RemoteFailure";
  case VdbErrorKind::InvalidInput: return "InvalidInput";
  case VdbErrorKind::SubmissionUnknown: return "SubmissionUnknown";
  case VdbErrorKind::Cancelled: return "Cancelled";
  case VdbErrorKind::None: return {};
  }
  return {};
}

namespace {
bool sameRequest(const VdbDownloadRequest &a, const VdbDownloadRequest &b) {
  if (a.packageId != b.packageId || a.crs != b.crs || a.resources.size() != b.resources.size())
    return false;
  for (qsizetype i = 0; i < a.resources.size(); ++i) {
    const auto &x = a.resources[i], &y = b.resources[i];
    if (x.resourceId != y.resourceId || x.typeId != y.typeId || x.typeCode != y.typeCode ||
        x.bot != y.bot || x.resourceName != y.resourceName)
      return false;
  }
  return true;
}

VdbDownloadResult failedResult(const VdbDownloadRequest &request, const QString &message) {
  VdbDownloadResult result;
  result.resourceId = request.resources.isEmpty() ? QString() : request.resources.front().resourceId;
  result.outcome = VdbDownloadOutcome::Failed;
  result.message = message;
  return result;
}

bool intermediateStage(VdbTransferStage stage) {
  return stage == VdbTransferStage::Queued || stage == VdbTransferStage::Converting ||
         stage == VdbTransferStage::Downloading || stage == VdbTransferStage::Importing;
}

QVector<VdbDownloadResult> failedResults(const VdbDownloadRequest &request, const QString &message) {
  if (request.resources.isEmpty()) return {failedResult(request, message)};
  QVector<VdbDownloadResult> results;
  for (const auto &resource : request.resources) {
    VdbDownloadResult result;
    result.resourceId = resource.resourceId;
    result.outcome = VdbDownloadOutcome::Failed;
    result.message = message;
    results.append(result);
  }
  return results;
}
} // namespace

VdbExchangeWorkflow::DownloadJob::DownloadJob() = default;
VdbExchangeWorkflow::DownloadJob::~DownloadJob() = default;

VdbExchangeWorkflow::VdbExchangeWorkflow(VdbEngine *engine, FolderImportWorkflow *importer,
                                       PaleoTaskService *tasks, VdbTransferStore *store,
                                       QObject *parent)
    : QObject(parent), m_engine(engine), m_importer(importer), m_tasks(tasks), m_store(store) {
  m_settings = loadVdbConnectionSettings();
  if (m_engine)
    connect(m_engine, &VdbEngine::progress, this, [this](qint64 id, const QString &text, qint64 done, qint64 total) {
      auto it = m_jobs.find(id);
      if (it != m_jobs.end() && it.value()->task) {
        it.value()->task->reportBytes(done, total);
        if (!text.isEmpty()) it.value()->task->reportDetail(text);
        return;
      }
      uploadProgress(id, text, done, total); // 上传作业按它当前阶段的引擎作业号对上
    });
  if (m_store)
    connect(m_store, &VdbTransferStore::changed, this, [this] { emit transfersChanged(); });
}

VdbExchangeWorkflow::~VdbExchangeWorkflow() {
  m_destroying = true;
  ++m_projectGeneration;
  stopJobs(true);
  m_jobs.clear();
  m_uploadJobs.clear();
}

VdbConnectionSettings VdbExchangeWorkflow::settings() const { return m_settings; }

qint64 VdbExchangeWorkflow::postJob(VdbLane lane, const VdbEngine::Job &job,
                                    const VdbEngine::Done &done) {
  return m_engine ? m_engine->post(lane, job, done) : 0;
}

qint64 VdbExchangeWorkflow::postTrackedJob(VdbLane lane, const VdbEngine::Job &job,
                                           const VdbEngine::Done &done) {
  struct State { qint64 id = 0; bool completed = false; };
  auto state = std::make_shared<State>();
  const auto alive = QPointer<VdbExchangeWorkflow>(this);
  const auto tracked = [this, alive, state, done](const VdbError &error) {
    if (!alive) return;
    state->completed = true;
    if (state->id > 0) m_pendingJobs.remove(state->id);
    if (done) done(error);
  };
  ++m_posting;
  state->id = postJob(lane, job, tracked);
  if (!alive) return state->id;
  --m_posting;
  if (state->id > 0 && !state->completed) m_pendingJobs.insert(state->id);
  return state->id;
}

void VdbExchangeWorkflow::rememberLastSelection(const VdbLastSelection &last) {
  if (!m_destroying) saveLastSelection(last);
}

void VdbExchangeWorkflow::saveLastSelection(const VdbLastSelection &last) { saveVdbLastSelection(last); }

VdbError VdbExchangeWorkflow::requestDownload(VdbGateway &gateway, const QString &bot,
    const QString &typeId, const QStringList &resourceIds, QVector<VdbDownloadLog> *out) {
  return gateway.requestDownload(bot, typeId, resourceIds, out);
}
VdbError VdbExchangeWorkflow::requestDownloadWithCrs(VdbGateway &gateway, const QString &bot,
    const QString &typeId, const QVector<VdbResource> &resources, const QString &crs,
    QVector<VdbDownloadLog> *out) {
  if (crs.isEmpty()) {
    QStringList ids;
    ids.reserve(resources.size());
    for (const auto &r : resources) ids.append(r.resourceId);
    return requestDownload(gateway, bot, typeId, ids, out);
  }
  return gateway.requestDownload(bot, typeId, resources, crs, out);
}
QString VdbExchangeWorkflow::resolveWireCrs(VdbGateway &gateway, const QString &crs,
                                            QHash<QString, QString> *cache) {
  return resolveVdbWireCrs(gateway, crs, cache);
}
VdbError VdbExchangeWorkflow::statuses(VdbGateway &gateway, const QStringList &logIds,
                                      QVector<VdbExchangeStatus> *out) {
  return gateway.statuses(logIds, out);
}
VdbError VdbExchangeWorkflow::download(VdbGateway &gateway, const QString &fileId,
                                      const QString &destination, VdbDownloadReceipt *receipt) {
  return gateway.download(fileId, destination, receipt);
}
paleo::VoidResult VdbExchangeWorkflow::decodeRecords(const QString &typeCode, const QString &path,
    QVector<VdbWireRecord> *records) {
  return VdbGateway::decode(typeCode, path, records);
}

// 这条传输记录属于哪个在途作业：先看上传，再看下载。两边的作业都只在发出之后才把记录号登记进
// 不再改动的清单，所以在工程线程上随时可以问。
qint64 VdbExchangeWorkflow::jobOfTransfer(const QString &transferId) const {
  if (transferId.isEmpty()) return 0;
  if (const qint64 upload = uploadJobOfTransfer(transferId)) return upload;
  for (auto it = m_jobs.cbegin(); it != m_jobs.cend(); ++it)
    if (it.key() > 0 && it.value() && it.value()->transferIds.values().contains(transferId)) return it.key();
  return 0;
}

qint64 VdbExchangeWorkflow::downloadAndImport(const VdbDownloadRequest &request) {
  if (!hasProject()) {
    QMetaObject::invokeMethod(this, [this, request] {
      emit downloadFinished(0, failedResults(request, tr("没有打开的工程")));
    }, Qt::QueuedConnection);
    return 0;
  }
  VdbDownloadRequest effective = request;
  effective.crs = normalizeVdbCrs(request.crs);
  if (effective.crs.isEmpty() && m_hasGeoreference && !m_projectCrs.trimmed().isEmpty())
    effective.crs = normalizeVdbCrs(m_projectCrs);
  for (auto it = m_jobs.cbegin(); it != m_jobs.cend(); ++it)
    if (it.value()->generation == m_projectGeneration && sameRequest(it.value()->request, effective)) return it.key();
  if (!m_engine || !m_tasks || !m_importer || !m_store || !m_store->isOpen()) {
    QMetaObject::invokeMethod(this, [this, effective] {
      emit downloadFinished(0, failedResults(effective, tr("VDB 传输记录存储未打开")));
    }, Qt::QueuedConnection);
    return 0;
  }
  auto job = std::make_shared<DownloadJob>();
  job->request = effective;
  job->generation = m_projectGeneration;
  job->task = m_tasks->beginExternal(tr("VDB 下载并导入"));
  if (!job->task) { failSetup(job, tr("无法创建 VDB 任务")); return 0; }
  job->staging = paleo::managedpath::temporaryDirectory(m_catalog->projectDir(), "vdb-in");
  if (!job->staging) {
    failSetup(job, tr("无法创建 VDB 暂存目录"));
    return 0;
  }
  QVector<VdbBatchItemProgress> batchItems;
  batchItems.reserve(effective.resources.size());
  for (const auto &resource : effective.resources) {
    VdbTransferRecord transfer;
    transfer.direction = VdbDirection::Download;
    transfer.typeCode = resource.typeCode; transfer.typeId = resource.typeId;
    transfer.resourceId = resource.resourceId; transfer.resourceName = resource.resourceName;
    transfer.objectType = resource.bot.contains(QStringLiteral("wellbore"), Qt::CaseInsensitive) ||
                                  resource.bot.contains(QStringLiteral("井筒"))
                              ? VdbObjectType::Wellbore : VdbObjectType::Well;
    transfer.objectName = resource.resourceName;
    transfer.crs = effective.crs.isEmpty() ? resource.crs : effective.crs;
    const QString id = m_store->add(transfer);
    if (id.isEmpty()) {
      failSetup(job, tr("无法登记 VDB 传输记录"));
      return 0;
    }
    job->transferIds.insert(resource.resourceId, id);
    VdbBatchItemProgress item;
    item.key = resource.resourceId;
    item.name = resource.resourceName.isEmpty() ? resource.resourceId : resource.resourceName;
    item.dataset = resource.typeCode;
    batchItems.append(item);
  }
  job->settings = m_settings;
  job->concurrency = qMax(1, transferConcurrency());
  job->batch.init(VdbDirection::Download, batchItems);
  job->batch.setConcurrency(job->concurrency);
  const auto alive = QPointer<VdbExchangeWorkflow>(this);
  const auto jobId = std::make_shared<qint64>(0);
  connect(job->task, &PaleoTask::cancelAsked, this, [this, alive, jobId] {
    if (alive) cancel(*jobId);
  });
  constexpr qint64 kPending = std::numeric_limits<qint64>::min();
  m_jobs.insert(kPending, job);
  const auto settings = m_settings;
  const qint64 id = postTrackedJob(VdbLane::Transfer,
      [alive, settings, job](VdbGateway &gateway, const VdbJobContext &context) {
        if (!alive) return VdbError{VdbErrorKind::Cancelled, QStringLiteral("VDB workflow is closed")};
        gateway.applySettings(settings);
        return alive->runDownload(job, gateway, context);
      },
      [this, alive, jobId, job](const VdbError &error) {
        if (!alive) return;
        job->completionError = error;
        QMetaObject::invokeMethod(this, [self = alive.data(), jobId] {
          if (self) self->importStaged(*jobId);
        }, Qt::QueuedConnection);
      });
  *jobId = id;
  m_jobs.remove(kPending);
  if (id <= 0) {
    failSetup(job, tr("VDB 引擎未接受作业"));
    return 0;
  }
  m_jobs.insert(id, job);
  job->batch.setJobId(id);
  if (!m_destroying) emit downloadBatchProgress(job->batch.snapshot());
  if (m_closing || (job->task && job->task->cancelRequested())) {
    if (m_engine) m_engine->cancel(id);
  }
  return id;
}

void VdbExchangeWorkflow::cancel(qint64 jobId) {
  auto it = m_jobs.find(jobId);
  if (it != m_jobs.end()) {
    if (it.value()->task) it.value()->task->requestCancel();
    if (m_engine && jobId > 0) m_engine->cancel(jobId);
    return;
  }
  cancelUploadJob(jobId);
}

void VdbExchangeWorkflow::setProject(ProjectDataFacade *project, DataCatalog *catalog,
                                     bool hasGeoreference, const QString &projectCrs, quint64 projectSession,
                                     const PaleoGeoreference *georeference) {
  const bool changed = m_project != project || m_catalog != catalog || !project || !catalog ||
                       projectSession == 0 || projectSession != m_projectSession;
  if (changed) {
    ++m_projectGeneration;
    QVector<qint64> ids;
    QVector<QPointer<PaleoTask>> oldTasks;
    for (auto it = m_jobs.cbegin(); it != m_jobs.cend(); ++it) {
      ids.append(it.key());
      if (it.value()->task) oldTasks.append(it.value()->task);
    }
    for (qint64 id : uploadEngineJobs()) ids.append(id);
    oldTasks += uploadTasks();
    for (const auto &task : oldTasks)
      if (task) task->requestCancel();
    if (m_engine)
      for (qint64 id : ids)
        if (id > 0) m_engine->cancel(id);
  }
  m_projectSession = projectSession;
  m_project = project; m_catalog = catalog;
  m_hasGeoreference = hasGeoreference; m_projectCrs = projectCrs;
  // 地理配准留一份副本：调用方手里那份随时会变，上传读井位经纬度时要用发起时的那一份。
  m_georeference.reset();
  if (georeference) m_georeference = std::make_shared<const PaleoGeoreference>(*georeference);
  if (project && catalog) m_closing = false;
  emit projectChanged();
}
void VdbExchangeWorkflow::stopJobs(bool destroying) {
  if (destroying) m_destroying = true;
  m_closing = true;
  QVector<qint64> ids = m_pendingJobs.values();
  QVector<QPointer<PaleoTask>> tasks;
  for (auto it = m_jobs.cbegin(); it != m_jobs.cend(); ++it) {
    ids.append(it.key());
    if (it.value()->task) tasks.append(it.value()->task);
  }
  for (qint64 id : uploadEngineJobs()) ids.append(id);
  tasks += uploadTasks();
  for (const auto &task : tasks)
    if (task) task->requestCancel();
  if (m_engine)
    for (qint64 id : ids)
      if (id > 0) m_engine->cancel(id);
  const auto pending = [this] {
    return !m_jobs.isEmpty() || !m_uploadJobs.isEmpty() || !m_pendingJobs.isEmpty();
  };
  if (m_posting > 0) {
    // 同步测试替身可能在 postJob 内重入关闭；此时不能等待自己返回。
    QCoreApplication::processEvents(QEventLoop::ExcludeUserInputEvents, 0);
  } else if (pending()) {
    QElapsedTimer clock; clock.start();
    while (pending() && clock.elapsed() < VdbEngine::kShutdownTimeoutMs)
      QCoreApplication::processEvents(QEventLoop::ExcludeUserInputEvents, 20);
  }
  if (pending())
    qWarning("VdbExchangeWorkflow: %d job(s), %d upload job(s), %d pending job(s) remained during stop",
             static_cast<int>(m_jobs.size()), static_cast<int>(m_uploadJobs.size()),
             static_cast<int>(m_pendingJobs.size()));
}

void VdbExchangeWorkflow::projectAboutToClose() {
  ++m_projectGeneration;
  stopJobs(false);
  if (m_store) {
    for (const auto &record : m_store->records()) {
      if (intermediateStage(record.stage)) settleTransfer(record.id, VdbTransferStage::Cancelled, {}, {});
      // 在途的上传按阶段归位（设计 §7）：提交之前被打断的记为已取消（文件号留在记录里，重试不重传）；
      // 提交之后不知道平台收没收到、手里又没有日志号的，只能等用户核对。
      if (record.direction == VdbDirection::Upload) {
        if (record.stage == VdbTransferStage::PendingUpload || record.stage == VdbTransferStage::Uploading ||
            record.stage == VdbTransferStage::UploadedAwaitingSubmit)
          settleTransfer(record.id, VdbTransferStage::Cancelled, {}, {});
        else if (record.stage == VdbTransferStage::Submitting && record.conversionLogId.isEmpty() &&
                 record.submitLogIds.isEmpty())
          settleTransfer(record.id, VdbTransferStage::NeedsReview, QStringLiteral("SubmissionUnknown"),
                         tr("提交结果未知，请在平台侧核对"));
      }
    }
    m_store->flush();
    m_store->close();
  }
  m_project = nullptr; m_catalog = nullptr; m_hasGeoreference = false; m_projectCrs.clear();
  m_georeference.reset();
  m_projectSession = 0;
  emit projectChanged();
}

bool VdbExchangeWorkflow::hasProject() const {
  return m_project && m_catalog && m_catalog->isOpen();
}
bool VdbExchangeWorkflow::projectHasGeoreference() const { return m_hasGeoreference; }
QString VdbExchangeWorkflow::projectCrs() const { return m_projectCrs; }
QString VdbExchangeWorkflow::projectName() const {
  return m_catalog ? QFileInfo(m_catalog->projectDir()).fileName() : QString();
}
VdbTransferStore *VdbExchangeWorkflow::store() const { return m_store; }

void VdbExchangeWorkflow::settleTransfer(const QString &transferId, VdbTransferStage stage,
                                         const QString &errorType, const QString &errorText) {
  if (!m_store || !m_store->isOpen() || transferId.isEmpty()) return;
  m_store->update(transferId, [stage, errorType, errorText](VdbTransferRecord &record) {
    record.stage = stage; record.errorType = errorType; record.errorText = errorText;
  });
}

void VdbExchangeWorkflow::failSetup(const std::shared_ptr<DownloadJob> &job, const QString &message) {
  auto results = failedResults(job->request, message);
  for (auto &result : results) {
    result.transferId = job->transferIds.value(result.resourceId);
    if (!result.transferId.isEmpty()) settleTransfer(result.transferId, VdbTransferStage::Failed, "Setup", message);
  }
  if (job->task && job->task->running()) job->task->finishExternal(message);
  if (!m_destroying) emit downloadFinished(0, results);
}

void VdbExchangeWorkflow::finishJob(qint64 jobId, const QString &taskError) {
  auto it = m_jobs.find(jobId);
  if (it == m_jobs.end()) return;
  auto job = it.value();
  QVector<VdbDownloadResult> ordered;
  ordered.reserve(job->request.resources.size());
  for (const auto &resource : job->request.resources) {
    auto found = std::find_if(job->results.cbegin(), job->results.cend(),
        [&](const VdbDownloadResult &row) { return row.resourceId == resource.resourceId; });
    VdbDownloadResult row;
    if (found != job->results.cend()) row = *found;
    else {
      row.resourceId = resource.resourceId;
      row.transferId = job->transferIds.value(resource.resourceId);
      const bool cancelled = job->generation != m_projectGeneration ||
                             (job->task && job->task->cancelRequested()) ||
                             job->completionError.kind == VdbErrorKind::Cancelled;
      row.outcome = cancelled ? VdbDownloadOutcome::Cancelled : VdbDownloadOutcome::Failed;
      row.message = row.outcome == VdbDownloadOutcome::Cancelled ? tr("已取消") : tr("未完成");
      row.errorType = cancelled ? QString()
          : (job->completionError.has() ? vdbErrorTypeName(job->completionError.kind) : QStringLiteral("Completion"));
    }
    if (m_store) {
      const auto *record = m_store->find(row.transferId);
      if (record && intermediateStage(record->stage)) {
        switch (row.outcome) {
        case VdbDownloadOutcome::Imported:
          settleTransfer(row.transferId, VdbTransferStage::Imported, {}, {}); break;
        case VdbDownloadOutcome::AlreadyInProject:
          settleTransfer(row.transferId, VdbTransferStage::AlreadyInProject, {}, {}); break;
        case VdbDownloadOutcome::Cancelled:
          settleTransfer(row.transferId, VdbTransferStage::Cancelled, {}, {}); break;
        case VdbDownloadOutcome::Failed: {
          QString errorType = row.errorType;
          if (errorType.isEmpty()) errorType = record->errorType;
          if (errorType.isEmpty()) errorType = QStringLiteral("Completion");
          settleTransfer(row.transferId, VdbTransferStage::Failed, errorType, row.message);
          break;
        }
        }
      }
    }
    ordered.append(row);
  }
  m_jobs.erase(it);
  const bool anyCancelled = std::any_of(ordered.cbegin(), ordered.cend(), [](const VdbDownloadResult &r) {
    return r.outcome == VdbDownloadOutcome::Cancelled;
  });
  job->batch.finishRemaining(anyCancelled ? VdbBatchPhase::Cancelled : VdbBatchPhase::Failed,
                             taskError.isEmpty() ? QString() : taskError);
  if (job->task && job->task->running()) job->task->finishExternal(taskError);
  if (!m_destroying) {
    emit downloadBatchProgress(job->batch.snapshot(true, anyCancelled));
    emit downloadFinished(jobId, ordered);
  }
}

void VdbExchangeWorkflow::importFiles(PaleoTask *task, const QStringList &paths,
                                      const QMap<QString, QString> &overrides,
                                      const QMap<QString, QVariantMap> &tableMappings,
                                      const std::function<bool()> &projectStillCurrent,
                                      const FolderRowResultSink &done) {
  if (m_importer)
    m_importer->importFiles(paths, overrides, paths, done, {}, {}, {}, {}, {}, tableMappings,
                            projectStillCurrent, false, task);
  else if (done) done({}, tr("导入编排未就绪"), false);
}

} // namespace paleo::vdb

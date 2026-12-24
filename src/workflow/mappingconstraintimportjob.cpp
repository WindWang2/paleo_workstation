// 层：功能
#include "mappingconstraintimportjob.h"

#include "../services/jobrunner.h"

#include <QDir>
#include <QFile>
#include <QScopeGuard>
#include <QUuid>

namespace {

void fail(QString *error, const QString &text) {
  if (error)
    *error = text;
}

QString uid() { return QUuid::createUuid().toString(QUuid::WithoutBraces); }

} // namespace

struct MappingConstraintImportJob::ImportJob {
  enum class CopyMode {
    RawWriter, // 任务中心 legacy：QgsVectorFileWriter 直写 staging
    Snapshot,  // 同步 legacy：MappingArtifactWriter::vectorSnapshot
  };

  QString horizon;
  QString sourcePath;
  QString role;
  QString projectDir;
  QString stagedPath;
  CatalogQuery catalog;
  quint64 generation = 0;
  CopyMode copyMode = CopyMode::RawWriter;
  bool inputProbed = false;
  bool inputParsed = false;
  bool attestFingerprint = false;
  QVector<paleo::ImportedConstraintRecord> records;
  QVariantMap crsMeta;
  DerivedFileFingerprint fingerprint;
  paleo::ConstraintImportFailure failure = paleo::ConstraintImportFailure::None;
  QString error;
};

MappingConstraintImportJob::MappingConstraintImportJob(QObject *parent)
    : QObject(parent) {}

MappingConstraintImportJob::~MappingConstraintImportJob() {
  if (m_runner)
    m_runner->requestCancel();
}

void MappingConstraintImportJob::setHooks(const Hooks &hooks) {
  m_hooks = hooks;
}

void MappingConstraintImportJob::bind(CatalogQuery catalog,
                                      const QString &projectDir) {
  if (m_runner)
    m_runner->requestCancel();
  // 组件代次比 catalog 指针更可靠：目录销毁会让两个 QPointer 同时回空，finished
  // 已排队但 rebind 先到的窄窗里也不能把旧结果写进新工程。
  ++m_generation;
  m_catalog = catalog;
  m_projectDir = projectDir;
}

bool MappingConstraintImportJob::prepareImport(
    const QString &horizon, const QString &path, const QString &role,
    ImportJob &job, QString *error) {
  if (m_catalog.isNull() || m_projectDir.isEmpty()) {
    fail(error, tr("请先打开可写工程"));
    return false;
  }
  if (!m_hooks.ready || !m_hooks.publish) {
    fail(error, tr("约束工作流未绑定"));
    return false;
  }
  if (!m_hooks.ready(horizon, error))
    return false;
  job.horizon = horizon;
  job.sourcePath = path;
  job.role = role;
  job.projectDir = m_projectDir;
  job.catalog = m_catalog;
  job.generation = m_generation;
  QDir().mkpath(m_projectDir + QStringLiteral("/artifacts/staging"));
  job.stagedPath = m_projectDir + QStringLiteral("/artifacts/staging/") + uid() +
                   QStringLiteral(".gpkg");
  return true;
}

bool MappingConstraintImportJob::probeImportInput(ImportJob &job,
                                                  bool invalidIsError) {
  const auto probe = paleo::probeConstraintImportFile(job.sourcePath);
  if (!probe.valid) {
    // 同步 legacy 先让解析器给出完整格式提示；任务中心 legacy 在第一道 probe
    // 就用短文案失败。两条入口的既有文案差异不改变。
    if (invalidIsError) {
      job.error = tr("请选择有效的线矢量文件");
      return false;
    }
    job.inputProbed = true;
    return true;
  }
  if (!probe.acceptsLocalGrid) {
    job.error = tr("约束线必须采用本工程的局部米制坐标；请先完成配准");
    return false;
  }
  job.crsMeta = probe.crsMeta;
  job.inputProbed = true;
  return true;
}

bool MappingConstraintImportJob::copyImportInput(ImportJob &job) {
  if (job.copyMode == ImportJob::CopyMode::Snapshot) {
    QString copyError;
    const bool ok = paleo::snapshotConstraintImportFile(
        job.sourcePath, job.stagedPath, &copyError);
    if (!ok)
      job.error = copyError;
    return ok;
  }
  QString workError;
  if (paleo::copyConstraintImportFeatures(job.sourcePath, job.stagedPath, &workError))
    return true;
  job.error = workError.isEmpty() ? tr("约束文件保存失败") : workError;
  return false;
}

bool MappingConstraintImportJob::computeImport(
    ImportJob &job, const std::function<bool()> &cancel,
    const std::function<void(double, const QString &)> &progress) {
  const auto cancelled = [&cancel] { return cancel && cancel(); };
  const auto report = [&progress](double percent, const QString &stage) {
    if (progress)
      progress(percent, stage);
  };
  report(5, QStringLiteral("parse"));
  if (cancelled()) {
    job.error = tr("导入已取消");
    return false;
  }
  if (!job.inputProbed && !probeImportInput(job, true))
    return false;
  if (!copyImportInput(job))
    return false;
  report(50, QStringLiteral("parse"));
  if (!job.inputParsed) {
    job.records = paleo::readConstraintImportFeatures(
        job.stagedPath + QStringLiteral("|layername=features"), job.role,
        nullptr, &job.error, cancel, &job.failure);
    if (job.records.isEmpty()) {
      if (job.error.isEmpty())
        job.error = tr("约束文件没有可导入的线");
      return false;
    }
    job.inputParsed = true;
  }
  if (job.attestFingerprint) {
    report(90, QStringLiteral("hash"));
    job.fingerprint =
        DerivedFileFingerprint::read(job.stagedPath, cancel, &job.error);
    if (job.fingerprint.sha256.isEmpty())
      return false;
  }
  if (cancelled()) {
    job.error = tr("导入已取消");
    return false;
  }
  return true;
}

void MappingConstraintImportJob::cleanupImport(ImportJob &job) {
  if (job.stagedPath.isEmpty() || job.projectDir.isEmpty())
    return;
  const QString stagingRoot =
      QDir::cleanPath(job.projectDir + QStringLiteral("/artifacts/staging")) +
      QStringLiteral("/");
  if (!QDir::cleanPath(job.stagedPath).startsWith(stagingRoot))
    return;
  for (const QString &candidate :
       {job.stagedPath, job.stagedPath + QStringLiteral("-wal"),
        job.stagedPath + QStringLiteral("-shm"),
        job.stagedPath + QStringLiteral("-journal"),
        job.stagedPath + QStringLiteral(".aux.xml")})
    QFile::remove(candidate);
}

bool MappingConstraintImportJob::commitImport(ImportJob &job, QString *error,
                                              bool reportFailure) {
  auto cleanup = qScopeGuard([&job] { cleanupImport(job); });
  if (!job.error.isEmpty()) {
    // 旧 finished 槽先按任务终态报错，再做工程/宿主过期判断：worker 已经
    // 失败的实情不因随后 rebind 被吞掉。失败不是 commit 段二次失败。
    if (reportFailure)
      emit importFailed(job.error);
    return true;
  }
  const bool hostContextStale =
      m_hooks.commitContextValid && !m_hooks.commitContextValid();
  const bool stale = hostContextStale || m_catalog.isNull() || job.catalog.isNull() ||
                     m_catalog.data() != job.catalog.data() ||
                     m_projectDir != job.projectDir ||
                     m_generation != job.generation;
  if (stale) {
    // 既有 raw-task 路径只对切工程/约束工作流解体后的成功 worker 静默
    // discardPublication，不发 errorOccurred。JobRunner 只覆盖任务会话过期；组件
    // generation 与宿主 commit-context hook 补 catalog 重绑但任务会话未换、以及
    // ConstraintWorkflow 先解体的窄窗，口径保持静默丢弃。
    if (reportFailure && m_runner && m_runner->currentTask())
      m_runner->currentTask()->discardPublication();
    return true;
  }
  if (!m_hooks.publish) {
    const QString message = tr("约束工作流未绑定");
    fail(error, message);
    if (reportFailure) {
      // 先落任务发布失败态再发宿主错误信号，保持旧 finished 槽的观察顺序。
      if (m_runner && m_runner->currentTask())
        m_runner->currentTask()->failPublication(message);
      emit importFailed(message);
    }
    return false;
  }
  PublishInput input;
  input.horizon = job.horizon;
  input.managedPath = job.stagedPath;
  input.sourcePath = job.sourcePath;
  input.records = job.records;
  input.fingerprint = job.fingerprint;
  input.hasFingerprint = job.attestFingerprint;
  input.importMeta = job.crsMeta;
  QString publishError;
  if (!m_hooks.publish(input, &publishError)) {
    if (publishError.isEmpty())
      publishError = tr("约束导入发布失败");
    fail(error, publishError);
    if (reportFailure) {
      // 旧实现先 task->failPublication 再 emit errorOccurred；保持该顺序，
      // 让 errorOccurred 观察者读到与此前一致的任务终态/错误串。
      if (m_runner && m_runner->currentTask())
        m_runner->currentTask()->failPublication(publishError);
      emit importFailed(publishError);
    }
    return false;
  }
  if (!publishError.isEmpty()) {
    // 已保存但呈现未完成（如约束已入库、图层声明失败）：warning 不是静默
    // 成功——回写调用方 error 并经既有警告通道上报，不丢弃。
    fail(error, publishError);
    if (reportFailure)
      emit importFailed(publishError);
  }
  // 成功 publish 后 staging 所有权已移交宿主（生产 record() 会按 fingerprint
  // rename 或复制后丢弃输入）；组件只负责失败/取消/过期路径的清理。
  cleanup.dismiss();
  return true;
}

bool MappingConstraintImportJob::importConstraints(
    const QString &horizon, const QString &path, const QString &role,
    QString *error, paleo::ConstraintImportFailure *failure) {
  if (failure)
    *failure = paleo::ConstraintImportFailure::None;
  ImportJob job;
  if (!prepareImport(horizon, path, role, job, error))
    return false;
  return importPreparedConstraints(job, error, failure);
}

bool MappingConstraintImportJob::importPreparedConstraints(
    ImportJob &job, QString *error, paleo::ConstraintImportFailure *failure) {
  // 同步 legacy 顺序：先在原文件做 CRS/角色/记录解析，再把整个来源快照进
  // staging。异步 legacy 为避开 shapefile sidecar/长字段差异，是复制后解析
  // staging；本组件保留该差异，不在重构批次里静默统一。
  job.copyMode = ImportJob::CopyMode::Snapshot;
  job.attestFingerprint = false;
  auto cleanupOnFailure = qScopeGuard([&job] { cleanupImport(job); });
  if (!probeImportInput(job, false)) {
    fail(error, job.error);
    return false;
  }
  job.records = paleo::readConstraintImportFeatures(
      job.sourcePath, job.role, nullptr, &job.error, {}, &job.failure);
  if (job.records.isEmpty()) {
    if (job.error.isEmpty())
      job.error = tr("约束文件没有可导入的线");
    if (failure)
      *failure = job.failure;
    fail(error, job.error);
    return false;
  }
  job.inputParsed = true;
  if (!computeImport(job, {}, {})) {
    if (failure)
      *failure = job.failure;
    fail(error, job.error);
    return false;
  }
  QString commitError;
  if (!commitImport(job, &commitError, false)) {
    fail(error, commitError);
    return false;
  }
  if (!commitError.isEmpty())
    fail(error, commitError); // 已保存、呈现未完成的警告如实回写
  cleanupOnFailure.dismiss();
  return true;
}

bool MappingConstraintImportJob::start(const QString &horizon,
                                       const QString &path,
                                       const QString &role, QString *error,
                                       PaleoTaskService *tasks) {
  // 错误优先级保持旧 façade：先工程/层位准入，再单槽互斥；无任务服务时
  // 仍只在不忙后退化同步导入。
  ImportJob prepared;
  if (!prepareImport(horizon, path, role, prepared, error))
    return false;
  if (busy()) {
    fail(error, tr("已有约束导入任务"));
    return false;
  }
  if (!tasks)
    return importPreparedConstraints(prepared, error, nullptr);

  prepared.copyMode = ImportJob::CopyMode::RawWriter;
  prepared.attestFingerprint = true;
  auto job = std::make_shared<ImportJob>(prepared);
  if (!m_runner)
    m_runner = std::make_unique<paleo::jobs::JobRunner<ImportJob>>(this);
  m_runner->setTaskService(tasks);

  paleo::jobs::JobRunner<ImportJob>::Callbacks callbacks;
  callbacks.compute = &computeImport;
  callbacks.commit = [this](ImportJob &work, QString *commitError) {
    return commitImport(work, commitError, true);
  };
  callbacks.cleanup = &cleanupImport;
  PaleoTask *task = m_runner->start(
      tr("%1 · 导入%2")
          .arg(horizon,
               role == QLatin1String("barrier") ? tr("间隔线") : tr("方向线")),
      job, callbacks);
  if (!task) {
    cleanupImport(*job);
    fail(error, tr("无法启动约束导入任务"));
    return false;
  }
  return true;
}

bool MappingConstraintImportJob::busy() const {
  return m_runner && m_runner->busy();
}

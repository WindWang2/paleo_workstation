// 层：功能
// 约束导入 façade/发布适配器：公共 API 委托 MappingConstraintImportJob；
// catalog、constraint store、图层声明的发布编排仍属 MappingWorkbench。
#include "mappingworkbench.h"
#include "workflows.h"
#include "../catalog/datacatalog.h"

#include "derivedassets.h"
#include "mappingconstraintimportjob.h"

#include "../metadata/constraintstore.h"
#include "../services/paleotaskservice.h"
#include "../qgis/qgisdeferreddelete.h"
#include "../qgis/qgislayerservice.h"

#include <QFile>
#include <QScopeGuard>
#include <memory>

void MappingWorkbench::wireConstraintImportJob() {
  // #978 批 2：约束导入的作业状态机归组件；这里只把工程/层位准入、宿主
  // 生命周期复核与既有发布编排作为窄 hook 注入，异步失败维持 errorOccurred。
  m_constraintImportJob = std::make_unique<MappingConstraintImportJob>(this);
  m_constraintImportJob->setHooks({
      [this](const QString &h, QString *error) {
        if (!ready(h, error))
          return false;
        if (!m_constraints) {
          if (error)
            *error = tr("约束工作流未绑定");
          return false;
        }
        return true;
      },
      [this](const MappingConstraintImportJob::PublishInput &input,
             QString *error) {
        return publishConstraintImport(
            input.horizon, input.managedPath, input.sourcePath, input.records,
            error, input.hasFingerprint ? &input.fingerprint : nullptr,
            input.importMeta);
      },
      [this] { return m_constraints != nullptr; }});
  connect(m_constraintImportJob.get(), &MappingConstraintImportJob::importFailed,
          this, &MappingWorkbench::errorOccurred);
}

bool MappingWorkbench::importConstraints(const QString &h, const QString &path,
                                         const QString &role, QString *error,
                                         paleo::ConstraintImportFailure *failure) {
  // #978 批 2：解析/复制/发布的作业状态机收进组件；本 façade 保留公共 API。
  // 工程/层位与约束工作流准入按原顺序集中在构造期注入的 ReadyHook。
  return m_constraintImportJob->importConstraints(h, path, role, error, failure);
}

bool MappingWorkbench::publishConstraintImport(
    const QString &h, const QString &input, const QString &path,
    const QVector<paleo::ImportedConstraintRecord> &records, QString *error,
    const DerivedFileFingerprint *fingerprint, const QVariantMap &importMeta) {
  // L-01：快照路径走 typed 通道（ARCH-02/06 家族动态属性暗道的替代）；
  // 旧值未设时为空串，rollback 还原同口径（空串即移除）。
  const auto previousSnapshot = m_constraints->constraintSnapshotPath(h);
  DataCatalog::BatchSave transaction(m_catalog);
  QVariantMap importExtra{{"source_file", path}, {"method", "constraint-import"}};
  for (auto it = importMeta.cbegin(); it != importMeta.cend(); ++it)
    importExtra.insert(it.key(), it.value());
  const auto inputId = record(input, h, "constraint_source", tr("%1 导入约束").arg(h), "vector", {},
                              importExtra, error,
                              "|layername=features", {}, fingerprint);
  if (inputId.isEmpty()) { transaction.abort(); return false; }
  const auto source = versionForLayer(inputId);
  m_constraints->beginBatchUpdate(); m_layers->beginBatchUpdate();
  bool batchCommitted = false;
  const auto finishBatch = qScopeGuard([&] {
    m_constraints->endBatchUpdate(batchCommitted);
    m_layers->endBatchUpdate(batchCommitted);
  });
  // P5 W4：一次批量预验证 + 一次存储事务 + 一次内存/视图同步（不再逐条
  // addConstraint 造成 N 次全量扫描与 N 个事务）。
  QStringList created;
  bool ok = m_constraints->importConstraintBatch(h, records, error, &created);
  // 「已保存、呈现未完成」警告（importConstraintBatch 的 true + *error 契约）：
  // 立即快照并清空 error，避免被后续 snapshot/flush 覆盖或残留，收口时如实回写。
  const QString importWarning = (ok && error) ? *error : QString();
  if (ok && error)
    error->clear();
  const auto rollback = [&] {
    QStringList leftovers;
    if (auto *store = m_constraints->constraintStore())
    {
      for (const auto &cid : created)
        if (!store->remove(cid))
          leftovers << cid;
    }
    else
    {
      // 内存兜底模式：importConstraintBatch 经 addConstraint 写进内存列表，
      // 回滚必须同步移除，否则「失败回滚」后约束仍留在内存。
      for (const auto &cid : created)
        if (!m_constraints->removeConstraint(cid, nullptr))
          leftovers << cid;
    }
    transaction.abort();
    m_constraints->setConstraintSnapshotPath(h, previousSnapshot);
    m_layers->removeDeclaration(inputId);
    // #499：先落地层析构释放 OGR 句柄，再删受管文件（Windows 删除竞态）。
    paleo::qgis::releaseDeferredLayerHandles();
    const auto sourcePath = DataCatalog::resolvedVersionPath(m_dir, source);
    QFile::setPermissions(sourcePath, QFileDevice::ReadOwner | QFileDevice::WriteOwner);
    QFile::remove(sourcePath);
    m_constraints->loadConstraints(h);
    if (!leftovers.isEmpty() && error)
      *error = tr("约束导入回滚未删除全部已写入约束（残留 %1 条：%2），请检查约束库")
                   .arg(leftovers.size()).arg(leftovers.join(QStringLiteral(", ")));
  };
  if (!ok) { rollback(); return false; }
  const auto snapshot = snapshotConstraints(h, {source.id}, error);
  if (snapshot.isEmpty()) { rollback(); return false; }
  const auto snapshotVersion = versionForLayer(snapshot);
  if (!transaction.flush(error)) {
    m_layers->removeDeclaration(snapshot);
    // #499：同 rollback——句柄释放先行，文件删除随后。
    paleo::qgis::releaseDeferredLayerHandles();
    const auto snapshotPath = DataCatalog::resolvedVersionPath(m_dir, snapshotVersion);
    QFile::setPermissions(snapshotPath, QFileDevice::ReadOwner | QFileDevice::WriteOwner);
    QFile::remove(snapshotPath);
    rollback(); return false;
  }
  const bool saved = true;
  batchCommitted = true;
  if (!importWarning.isEmpty() && error)
    *error = importWarning;
  emit changed();
  return saved;
}

bool MappingWorkbench::startConstraintImport(const QString &h, const QString &path,
                                             const QString &role, QString *error) {
  // #1019 的分槽语义随任务槽一起收进组件；这里不再持 PaleoTask 句柄或拼接
  // worker lambda。tasks 为空时组件内部按既有语义退化为同步导入。
  return m_constraintImportJob->start(h, path, role, error, m_taskSvc);
}

// 层：功能
#include "mappingevidenceindexsync.h"
#include "../catalog/datacatalog.h"
#include "../services/jobrunner.h"
#include <QFileInfo>
#include <QSet>

namespace {
// 与 MappingWorkbench 各 TU 同口径的失败登记助手（如实写 error 并返回 false）。
bool fail(QString *error, const QString &message) {
  if (error)
    *error = message;
  return false;
}
} // namespace

MappingEvidenceIndexSync::MappingEvidenceIndexSync(QObject *parent)
    : QObject(parent) {}

MappingEvidenceIndexSync::~MappingEvidenceIndexSync() {
  if (m_indexSyncRunner)
    m_indexSyncRunner->requestCancel();
}

void MappingEvidenceIndexSync::bind(CatalogQuery catalog, const QString &dir) {
  m_evidenceIndex.reset();
  if (m_indexSyncRunner)
    m_indexSyncRunner->requestCancel();
  m_evidenceIndexSyncedRevision = -1;
  m_evidenceIndexAttemptedRevision = -1;
  m_evidenceIndexSyncError.clear();
  m_evidenceIndexStats.clear();
  m_catalog = catalog;
  m_dir = dir;
}

// X9：索引同步作业三段式。worker 线程用本地 Index——QSQLITE 连接建/用/销
// 全在 worker 内（DataCatalog 不跨线程，版本快照由发起线程取好）。无任务
// 服务时同步路径与 JobRunner 回调共用同一实现。
bool MappingEvidenceIndexSync::computeIndexSync(
    IndexSyncJob &job, const std::function<bool()> &cancel,
    const std::function<void(double, const QString &)> &) {
  paleo::evidenceindex::Index index;
  if (!index.open(job.dir, &job.error))
    return false;
  job.changed = index.synchronize(job.versions, job.dir, cancel, &job.error);
  if (job.changed >= 0)
    job.stats = index.stats();
  index.close(); // 连接归还必须在 worker 线程内完成
  return job.changed >= 0;
}

bool MappingEvidenceIndexSync::commitIndexSync(IndexSyncJob &job,
                                               QString *error) {
  // QPointer 句柄在目录销毁后同时回空；只比指针相等会把「两个都空」误判成
  // 同一工程并在 fresh/stale 对账时空解引用。销毁与切换同口径：结果作废。
  if (m_catalog.isNull() || job.catalog.isNull() ||
      m_catalog.data() != job.catalog.data() || m_dir != job.dir) {
    fail(error, tr("工程已切换，索引同步结果已丢弃"));
    return false;
  }
  if (!job.error.isEmpty()) {
    // 同步失败如实落错误态；attempted==revision 时查询走 error 分支不再
    // 自动重启，目录修订变化后恢复自动重试。
    m_evidenceIndexAttemptedRevision = job.revision;
    m_evidenceIndexSyncError = job.error;
    emit synced({{QStringLiteral("index_state"), QStringLiteral("error")},
                 {QStringLiteral("index_error"), job.error},
                 {QStringLiteral("stats"), job.stats}});
    return true; // 同步失败是登记事实，不算 commit 段失败
  }
  m_evidenceIndexSyncedRevision = job.revision;
  m_evidenceIndexAttemptedRevision = -1;
  m_evidenceIndexSyncError.clear();
  m_evidenceIndexStats = job.stats;
  emit synced(
      {{QStringLiteral("index_state"),
        m_catalog->catalogRevision() == job.revision
            ? QStringLiteral("fresh")
            : QStringLiteral("stale")},
       {QStringLiteral("stats"), job.stats},
       {QStringLiteral("catalog_revision"), job.revision}});
  return true;
}

bool MappingEvidenceIndexSync::startSync(QString *error,
                                             PaleoTaskService *tasks) {
  if (m_catalog.isNull() || m_dir.isEmpty()) {
    fail(error, tr("请先打开工程"));
    return false;
  }
  IndexSyncJob snapshot;
  snapshot.dir = m_dir;
  snapshot.versions = m_catalog->versions();
  snapshot.revision = m_catalog->catalogRevision();
  snapshot.catalog = m_catalog;
  if (!tasks) {
    // 无任务服务（测试壳/shell）：同一代码路径在当前线程同步执行。
    if (!computeIndexSync(snapshot, {}, {}))
      return fail(error, snapshot.error), false;
    QString commitError;
    if (!commitIndexSync(snapshot, &commitError))
      return fail(error, commitError), false;
    return true;
  }
  if (!m_indexSyncRunner)
    m_indexSyncRunner =
        std::make_unique<paleo::jobs::JobRunner<IndexSyncJob>>(this);
  m_indexSyncRunner->setTaskService(tasks);
  if (m_indexSyncRunner->busy()) {
    fail(error, tr("证据索引同步正在进行"));
    return false;
  }
  auto job = std::make_shared<IndexSyncJob>(snapshot);
  paleo::jobs::JobRunner<IndexSyncJob>::Callbacks cb;
  cb.compute = &computeIndexSync;
  cb.commit = [this](IndexSyncJob &j, QString *err) {
    return commitIndexSync(j, err);
  };
  cb.onDropped = [this](IndexSyncJob &j, paleo::jobs::DropReason reason) {
    // 取消/过期丢弃：索引保持已入库状态可用，下轮查询按 stale 重启；
    // 只有调度层失败（prepare）登记错误态——同步本身没跑起来。
    if (reason == paleo::jobs::DropReason::PrepareFailed) {
      m_evidenceIndexAttemptedRevision = j.revision;
      m_evidenceIndexSyncError = paleo::jobs::dropReasonText(reason);
    }
  };
  return m_indexSyncRunner->start(tr("证据索引同步"), job, cb) != nullptr;
}

QVariantList MappingEvidenceIndexSync::reverseQuery(const QString &name,
                                                    const QString &argument,
                                                    QString *error,
                                                    QVariantMap *meta,
                                                    PaleoTaskService *tasks) {
  QVariantList rows;
  QVariantMap metaOut;
  const auto emitMeta = [&metaOut, meta]() {
    if (meta) *meta = metaOut;
  };
  if (m_catalog.isNull() || m_dir.isEmpty()) {
    fail(error, tr("请先打开工程再检索证据"));
    emitMeta();
    return rows;
  }
  if (!m_evidenceIndex)
    m_evidenceIndex = std::make_unique<paleo::evidenceindex::Index>();
  QString openError;
  if (!m_evidenceIndex->isOpen() && !m_evidenceIndex->open(m_dir, &openError)) {
    fail(error, tr("证据反向索引不可用：%1").arg(openError));
    emitMeta();
    return rows;
  }
  // 新鲜度状态机（X9）：fresh=已同步修订对账一致；syncing=后台同步在跑；
  // stale=落后（发起后台同步，本次仍打现有索引）；error=上次同步失败。
  // 有任务服务时查询永不在调用线程同步；无任务服务时 startSync 走同步内联
  // 路径，调用返回即 fresh。tasks 为调用点快照，整条查询内不作二次读取。
  const int revision = m_catalog->catalogRevision();
  const bool syncRunning = m_indexSyncRunner && m_indexSyncRunner->busy();
  QString indexState, indexError;
  if (syncRunning) {
    indexState = QStringLiteral("syncing");
  } else if (m_evidenceIndexSyncedRevision == revision) {
    indexState = QStringLiteral("fresh");
  } else if (m_evidenceIndexAttemptedRevision == revision &&
             !m_evidenceIndexSyncError.isEmpty()) {
    indexState = QStringLiteral("error");
    indexError = m_evidenceIndexSyncError;
  } else {
    QString syncError;
    if (startSync(&syncError, tasks)) {
      indexState = (m_indexSyncRunner && m_indexSyncRunner->busy())
                       ? QStringLiteral("stale")   // 后台在跑，本次打旧索引
                       : QStringLiteral("fresh");  // 同步内联已完成
    } else if (!syncError.isEmpty()) {
      indexState = QStringLiteral("error");
      indexError = syncError;
    } else {
      indexState = QStringLiteral("stale");
    }
  }
  metaOut.insert(QStringLiteral("index_state"), indexState);
  if (!indexError.isEmpty())
    metaOut.insert(QStringLiteral("index_error"), indexError);

  QVector<paleo::evidenceindex::Entry> entries;
  QStringList catalogReasons; // 目录核验补查行逐条对应的 hit_reason
  if (name == QLatin1String("pending_review")) {
    entries = m_evidenceIndex->pendingReview(argument, 200);
    metaOut.insert(QStringLiteral("total"),
                   m_evidenceIndex->countFor(QStringLiteral("pendingReview"),
                                             argument));
  } else if (name == QLatin1String("contradicted")) {
    entries = m_evidenceIndex->contradicted(argument, 200);
    metaOut.insert(QStringLiteral("total"),
                   m_evidenceIndex->countFor(QStringLiteral("contradicted"),
                                             argument));
  } else if (name == QLatin1String("references_source")) {
    entries = m_evidenceIndex->featuresReferencingSource(argument, 200);
    metaOut.insert(QStringLiteral("total"),
                   m_evidenceIndex->countFor(
                       QStringLiteral("featuresReferencingSource"), argument));
  } else if (name == QLatin1String("stale_sources")) {
    entries = m_evidenceIndex->staleSources(argument, 200);
    metaOut.insert(QStringLiteral("total"),
                   m_evidenceIndex->countFor(QStringLiteral("staleSources"),
                                             argument));
    // 目录核验：被引用的来源版本已从目录删除（或文件已失）时，SQL 谓词
    // 看不到——逐来源版本按目录事实补查，命中行如实标注 hit_reason。
    const QStringList sources =
        m_evidenceIndex->distinctSourceVersions(argument);
    QSet<QString> seen;
    for (const auto &e : entries)
      seen.insert(e.versionId + QLatin1Char('|') + e.featureUid +
                  QLatin1Char('|') + e.evidenceId);
    for (const auto &src : sources) {
      const CatalogVersion sv = m_catalog->versionById(src);
      QString reason;
      if (sv.id.isEmpty()) {
        reason = tr("来源版本已不在目录（检索时核验）");
      } else {
        const QString file = (DataCatalog::resolvedVersionPath(m_dir, sv) +
            sv.extra.value(QStringLiteral("source_suffix")).toString())
                .section(QLatin1Char('|'), 0, 0);
        if (file.isEmpty() || !QFileInfo::exists(file))
          reason = tr("来源版本文件已缺失（检索时核验）");
      }
      if (reason.isEmpty())
        continue;
      const auto extra = m_evidenceIndex->featuresReferencingSource(src, 500);
      for (const auto &e : extra) {
        if (e.unlinked)
          continue; // 断链历史行不进「过期来源」结论
        const QString key = e.versionId + QLatin1Char('|') + e.featureUid +
                            QLatin1Char('|') + e.evidenceId;
        if (seen.contains(key))
          continue;
        seen.insert(key);
        entries.append(e);
        catalogReasons.append(reason);
      }
    }
  } else if (name == QLatin1String("search")) {
    entries = m_evidenceIndex->search(argument, 200);
  } else {
    fail(error, tr("未知的检索类型：%1").arg(name));
    emitMeta();
    return rows;
  }
  const int sqlCount = entries.size() - catalogReasons.size();
  int index = 0;
  for (const auto &entry : entries) {
    QString hitReason;
    if (index >= sqlCount) {
      hitReason = catalogReasons.at(index - sqlCount);
    } else if (name == QLatin1String("pending_review")) {
      hitReason = entry.identityReview && entry.reviewState.isEmpty()
                      ? tr("待复核：图斑复核标记")
                      : tr("待复核：解释状态 %1").arg(entry.reviewState);
    } else if (name == QLatin1String("contradicted")) {
      hitReason = tr("反驳关联（%1）").arg(entry.role);
    } else if (name == QLatin1String("references_source")) {
      hitReason = tr("引用来源版本 %1").arg(entry.sourceVersion);
    } else if (name == QLatin1String("stale_sources")) {
      hitReason = entry.sourceVersion.isEmpty()
                      ? tr("来源未钉定版本")
                      : tr("来源或来源图元缺失（索引标记）");
    } else {
      hitReason = tr("文本命中");
    }
    ++index;
    rows << QVariantMap{{"layer_id", entry.layerId},
                       {"feature_uid", entry.featureUid},
                       {"version_id", entry.versionId},
                       {"asset_id", entry.assetId},
                       {"horizon", entry.horizon},
                       {"evidence_id", entry.evidenceId},
                       {"evidence_type", entry.evidenceType},
                       {"role", entry.role},
                       {"text", entry.text},
                       {"review_state", entry.reviewState},
                       {"source_layer", entry.layerId},
                       {"source_version", entry.sourceVersion},
                       {"source_feature_uid", entry.sourceFeatureUid},
                       {"unlinked", entry.unlinked},
                       {"relation_state", entry.unlinked
                                              ? QStringLiteral("history")
                                              : QStringLiteral("active")},
                       {"is_current_version",
                        m_catalog->currentVersion(entry.assetId).id ==
                            entry.versionId},
                       {"hit_reason", hitReason},
                       {"name", entry.text.isEmpty()
                                    ? tr("图斑 %1…").arg(entry.featureUid.left(12))
                                    : entry.text},
                       {"origin", QStringLiteral("reverse_index")}};
  }
  metaOut.insert(QStringLiteral("shown"), rows.size());
  emitMeta();
  return rows;
}

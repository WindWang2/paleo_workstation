// 层：功能
#pragma once
#include "domain/paleoexport.h"
#include "../catalog/catalogquery.h"
#include "../catalog/datacatalog_types.h"
#include "../services/evidenceindex.h"
#include <QObject>
#include <QVariantList>
#include <QVariantMap>
#include <functional>
#include <memory>

class PaleoTaskService;

namespace paleo::jobs {
template <class JobT> class JobRunner;
}

// X9/G08 证据反向索引同步子系统（#978 自 MappingWorkbench 提取）。
// 拥有：索引 sidecar 只读连接、后台同步 JobRunner、修订对账/错误/stats 状态。
// 工作台经 bind() 注入工程上下文、在调用点透传任务服务（不作环境状态
// 留存——调用方快照语义更直白），startSync()/reverseQuery() 编排不变量，
// 终态经 synced 信号外发（工作台原样转 emit evidenceIndexSynced）。
//
// 线程纪律：组件本体与成员全部属 GUI 线程；同步写连接由 IndexSyncJob 在
// worker 线程内建/用/销独立 QSQLITE 连接完成（WAL 共存，不跨线程复用）。
class PALEO_DOMAIN_MAPPING_WF_EXPORT MappingEvidenceIndexSync : public QObject {
  Q_OBJECT
public:
  explicit MappingEvidenceIndexSync(QObject *parent = nullptr);
  // unique_ptr 持有 JobRunner 成员；析构在 cpp 见到完整 JobRunner 后生成，
  // 让本组件能被窄测试/调用方按普通 QObject 生命周期安全销毁。
  ~MappingEvidenceIndexSync() override;

  // 绑定工程上下文并重置全部索引状态——切工程必须重置，否则反查打到旧
  // 工程的索引（MappingWorkbench::bindCatalog 内调用）。组件只读目录，
  // 边界处即收窄为 CatalogQuery，写能力不进入同步/反查状态机。
  void bind(CatalogQuery catalog, const QString &dir);

  // X9：后台证据索引同步。tasks 在场 → JobRunner 异步（worker 线程内建用
  // 销独立 QSQLITE 连接，不跨线程复用）；tasks 为空 → 同一代码路径在当前
  // 线程同步执行（测试壳/shell）。同步完成的版本修订记在
  // m_evidenceIndexSyncedRevision，与 catalogRevision() 对账得出索引新鲜度。
  bool startSync(QString *error, PaleoTaskService *tasks);

  // G08/G12 证据反向检索：name ∈ {"pending_review","contradicted",
  // "references_source","stale_sources","search"}；argument = 层位 / 来源版本
  // id / 检索词。索引同步在有任务服务时走后台（startSync），查询永远直接打
  // 现有索引文件并按 meta 如实上报新鲜度：
  // meta = {index_state:"fresh"|"syncing"|"stale"|"error", index_error,
  //         total, shown}。行新增 unlinked / relation_state（active|history）/
  // is_current_version / hit_reason。原始证据仍以 GPKG 属性为唯一事实源。
  QVariantList reverseQuery(const QString &name, const QString &argument,
                            QString *error, QVariantMap *meta,
                            PaleoTaskService *tasks);

signals:
  // 证据索引后台同步终态（state 含 index_state/index_error/stats）。
  void synced(const QVariantMap &state);

private:
  // 证据索引后台同步作业快照（纯数据；compute 在 worker 线程用本地 Index）。
  struct IndexSyncJob {
    QString dir;
    QVector<CatalogVersion> versions;
    int revision = 0;              // 快照时的 catalogRevision
    CatalogQuery catalog;          // commit 时校验工程未切换
    QString error;
    int changed = -1;
    QVariantMap stats;
  };
  // 三段式各段：compute 在 worker 线程建用销本地 Index；commit 在 GUI 线程
  // 校验工程未切换后登记修订并 emit synced。静态 + 成员，供无任务服务时的
  // 同步内联路径与 JobRunner 回调共用同一实现。
  static bool computeIndexSync(
      IndexSyncJob &job, const std::function<bool()> &cancel,
      const std::function<void(double, const QString &)> &progress);
  bool commitIndexSync(IndexSyncJob &job, QString *error);

  CatalogQuery m_catalog;
  QString m_dir;
  // G08 反向检索索引（可重建 sidecar；bind 重置）。GUI 侧只读连接；写由
  // IndexSyncJob 在 worker 线程的独立连接完成（WAL 共存）。
  std::unique_ptr<paleo::evidenceindex::Index> m_evidenceIndex;
  std::unique_ptr<paleo::jobs::JobRunner<IndexSyncJob>> m_indexSyncRunner;
  // 已同步覆盖的目录修订 / 最近一次失败（或取消）的修订与错误。
  int m_evidenceIndexSyncedRevision = -1;
  int m_evidenceIndexAttemptedRevision = -1;
  QString m_evidenceIndexSyncError;
  QVariantMap m_evidenceIndexStats;
};

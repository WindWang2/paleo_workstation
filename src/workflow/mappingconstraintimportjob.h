// 层：功能
#pragma once
#include "domain/paleoexport.h"

#include "../catalog/catalogquery.h"
#include "constraintimport.h"
#include "derivedassets.h"

#include <QObject>
#include <QString>
#include <QVariantMap>
#include <QVector>
#include <functional>
#include <memory>

class PaleoTaskService;

namespace paleo::jobs {
template <class JobT> class JobRunner;
}

// MappingConstraintImportJob — MappingWorkbench 的约束导入作业子系统（#978）。
//
// 组件拥有：单导入任务槽、导入输入/中间产物快照、后台 JobRunner、工程世代
// 与取消/过期状态。它负责约束文件 CRS 门、staging 复制、记录解析和指纹计算；
// catalog/constraint store/图层声明的发布编排仍由宿主经 PublishHook 显式注入；
// commit 另经窄 hook 复核宿主约束工作流生命周期，避免本批把
// MappingWorkbench::record()/snapshotConstraints() 两个通用服务一并
// 搬进组件。同步与异步入口共享同一 compute/commit 状态机，但保留两条历史路径
// 已存在的复制器与指纹差异（实现注释逐条标明）——统一它们是行为变更，不属于
// 本次组件化平移。
//
// 线程纪律：组件本体、bind/start/import/commit 全在 GUI/owner 线程；compute
// 只消费 ImportJob 值快照，在 worker 线程打开/写/解析矢量文件，不触碰 catalog、
// 图层服务或宿主对象。
class PALEO_DOMAIN_MAPPING_WF_EXPORT MappingConstraintImportJob : public QObject {
  Q_OBJECT
public:
  // commit 段交给宿主的发布输入。managedPath 是 staging 中的受管 GPKG 候选；
  // sourcePath 是用户原始文件（只进 provenance，不在 commit 重读）。同步 legacy
  // 路径不携带 fingerprint（hasFingerprint=false），异步任务中心路径携带。
  struct PublishInput {
    QString horizon;
    QString managedPath;
    QString sourcePath;
    QVector<paleo::ImportedConstraintRecord> records;
    DerivedFileFingerprint fingerprint;
    bool hasFingerprint = false;
    QVariantMap importMeta;
  };
  using ReadyHook = std::function<bool(const QString &, QString *)>;
  // 返回 true 即接管 managedPath（生产 record() rename/复制后丢弃 staging）；
  // 返回 false 或结果因取消/过期未发布时，组件负责清理 staging 候选。
  using PublishHook = std::function<bool(const PublishInput &, QString *)>;
  // commit 前复核宿主发布上下文（例如 ConstraintWorkflow 是否仍绑定）。
  // 空 hook 视为有效；返回 false 按工程切换/宿主解体同口径静默丢弃。
  using CommitContextHook = std::function<bool()>;
  struct Hooks {
    ReadyHook ready;
    PublishHook publish;
    CommitContextHook commitContextValid;
  };

  explicit MappingConstraintImportJob(QObject *parent = nullptr);
  // JobRunner 成员以 incomplete job 类型声明；析构在 cpp 看到完整类型后生成，
  // 并显式请求取消在飞 worker，保证组件销毁不回投旧终态。
  ~MappingConstraintImportJob() override;

  void setHooks(const Hooks &hooks);
  // 绑定工程上下文并作废旧作业结果。每次重绑递增组件 generation；目录销毁或
  // 工程切换后的 queued/finished 结果不能借「两个空指针相等」误入新工程。
  void bind(CatalogQuery catalog, const QString &projectDir);

  // 同步导入（无任务服务壳/命令路径）。返回 false 时 error 给因；failure 保留
  // role=auto 的机器可判定原因码。成功后 PublishHook 已在调用线程完成。
  bool importConstraints(const QString &horizon, const QString &path,
                         const QString &role, QString *error,
                         paleo::ConstraintImportFailure *failure = nullptr);
  // 后台导入。tasks 为空时按现有 façade 语义退化为同步导入；否则 JobRunner
  // 单槽运行，忙时拒绝。worker 只复制/解析/校验文件，commit 回 owner 线程发布。
  bool start(const QString &horizon, const QString &path, const QString &role,
             QString *error, PaleoTaskService *tasks);
  bool busy() const;

signals:
  // 异步 worker 失败或 commit 发布失败（取消/过期不发——与既有任务口径一致）。
  void importFailed(const QString &message);

private:
  struct ImportJob;
  static bool computeImport(
      ImportJob &job, const std::function<bool()> &cancel,
      const std::function<void(double, const QString &)> &progress);
  static bool probeImportInput(ImportJob &job, bool invalidIsError);
  static bool copyImportInput(ImportJob &job);
  bool prepareImport(const QString &horizon, const QString &path,
                     const QString &role, ImportJob &job, QString *error);
  bool importPreparedConstraints(ImportJob &job, QString *error,
                                 paleo::ConstraintImportFailure *failure);
  bool commitImport(ImportJob &job, QString *error, bool reportFailure);
  static void cleanupImport(ImportJob &job);

  Hooks m_hooks;
  CatalogQuery m_catalog;
  QString m_projectDir;
  quint64 m_generation = 0;
  std::unique_ptr<paleo::jobs::JobRunner<ImportJob>> m_runner;
};

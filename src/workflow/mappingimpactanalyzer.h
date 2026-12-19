// 层：功能
#pragma once
#include "domain/paleoexport.h"

#include "../catalog/catalogquery.h"
#include "../catalog/datacatalog_types.h"
#include "../qgis/composeattribution.h"

#include <QObject>
#include <QString>
#include <QStringList>
#include <QVariantMap>
#include <QVector>
#include <functional>
#include <memory>

class PaleoTaskService;

namespace paleo::jobs {
template <class JobT> class JobRunner;
}

// MappingImpactAnalyzer — MappingWorkbench 的影响分析/受控重算/版本对比
// 子系统（#978 批 3）。
//
// 组件拥有 ImpactJob/CompareJob 快照、两个 JobRunner 单槽、后台取消、工程
// generation、目录 revision 与版本快照复核、报告落盘。worker 只消费作业值
// 快照并经注入 opener 独立打开图层，不触碰 live catalog 或宿主对象。
//
// 图层句柄在组件边界上以 QObject shared_ptr 传递：这让组件头文件不新增
// Qgs 符号散布；QGIS 类型恢复只发生在既有 qgis-spread 债面 TU
//（当前保留 mappingworkbench_impact.cpp 文件名，见该文件头注释）。生产宿主
// 的 owner opener 接 MappingWorkbench::attributionLayer LRU，worker opener
// 接静态 openVersionLayer 口径。
class PALEO_DOMAIN_MAPPING_WF_EXPORT MappingImpactAnalyzer : public QObject {
  Q_OBJECT
public:
  using VersionForLayerHook =
      std::function<CatalogVersion(const QString &layerId)>;
  using ComposedAncestorHook = std::function<QString(const QString &layerId)>;
  using VersionLayerOpener =
      std::function<std::shared_ptr<QObject>(const CatalogVersion &)>;
  using VersionLayerFactory =
      std::function<std::shared_ptr<QObject>(const QString &projectDir,
                                             const CatalogVersion &)>;
  using StartComposeHook =
      std::function<bool(const QString &horizon, const QStringList &layerIds,
                         const QVariantMap &params, QString *error)>;
  struct Hooks {
    VersionForLayerHook versionForLayer;
    ComposedAncestorHook composedAncestorVersion;
    // GUI/owner 线程同步路径 opener（生产：workbench 的有界 LRU）。
    VersionLayerOpener ownerLayer;
    // worker 线程独立打开工厂（不捕获宿主；按版本快照 + 工程目录打开）。
    VersionLayerFactory openVersionLayer;
    // 受控重算执行段仍复用宿主综合编图入口；组件只编排，不拥有 compose。
    StartComposeHook startCompose;
  };

  explicit MappingImpactAnalyzer(QObject *parent = nullptr);
  ~MappingImpactAnalyzer() override;

  void setHooks(const Hooks &hooks);
  // 绑定工程上下文并作废在飞作业。每次重绑递增组件 generation；目录销毁、
  // 工程切换或「finished 已排队但 rebind 先到」的结果不能写回新工程。
  void bind(CatalogQuery catalog, const QString &projectDir);

  QVariantMap analyzeImpact(const QVariantMap &change, QString *error);
  bool startImpactAnalysis(const QString &layerId, const QString &horizon,
                           QString *error, PaleoTaskService *tasks);
  bool impactAnalysisBusy() const;
  void cancelImpactAnalysis();

  QVariantMap recomputePlan(const QVariantMap &impactResult, QString *error);
  // taskMode 由 façade 显式传入：是否有任务服务决定逐条异步重算语义；
  // 组件不缓存任务服务，避免 hook 测试与生产路径发生隐式分叉。
  QVariantMap executeRecompute(const QVariantMap &plan, QString *error,
                               bool taskMode);

  QVariantMap compareVersions(const QString &oldVersionId,
                              const QString &newVersionId, QString *error);
  bool startVersionCompare(const QString &layerId, QString *error,
                           PaleoTaskService *tasks);
  bool versionCompareBusy() const;
  void cancelVersionCompare();
  QVariantMap analyzeLayerVersionImpact(const QString &layerId,
                                        const QString &horizon, QString *error);
  QVariantMap compareWithRecomputeSource(const QString &layerId, QString *error);

  // 图层打开面：sync 路径 = 宿主注入的 owner LRU；worker 路径 = 独立打开
  //（compute 内局部缓存）。compute 只经 opener 拿层，不碰成员或 live catalog。
  // Job 类型与 compute 入口公开仅用于窄依赖测试直驱；UI/生产仍走上面的
  // analyze/start 公共面。
  struct ImpactJob {
    QString dir;
    QVariantMap change;
    QString kind, before, after, layerId;
    CatalogVersion beforeSnapshot, afterSnapshot; // commit 期输入版本核对
    int revision = 0;              // 快照时的 catalogRevision
    CatalogQuery catalog;          // commit 时校验工程未切换/重绑
    quint64 generation = 0;        // 组件工程代次
    struct Input {
      QString layerId, versionId; // 冻结版本 id（报告口径）
      QString effectiveId;        // 替换后的版本 id（before→after）
      CatalogVersion effective;    // 替换后版本快照（含 extra/path）
      int priority = 0;
    };
    struct Product {
      QString versionId;
      QVariantMap extra;           // kind/title/horizon/parentVersionIds…
      bool candidate = false;      // composed_facies 且直接消费 before（或
                                   // constraint_edited 的全部 composed）
      // prepare 期已可判定的潜在影响原因（间接下游/上游需重算）；compute
      // 按产品序并入 potential_products。
      QString potentialReason;
      bool ordered = false;        // ordered_inputs 冻结记录存在
      QVariantList facies;
      QList<double> thresholds;
      paleo::attribution::FrozenGrid grid;
      QList<Input> baseInputs, subInputs;
      QVariantList frozenUnresolved; // 目录级未决（版本删除等；prepare 判定）
      QVector<CatalogVersion> children; // 相面/人工编辑后代（图斑归属用）
    };
    QList<Product> products;
    bool truncated = false;
    QVariantMap result;            // compute 产出的报告体（无 report_path）
    QString error;
  };
  bool prepareImpactJob(const QVariantMap &change, const QString &layerId,
                        ImpactJob &job, QString *error);
  static bool computeImpactWith(
      ImpactJob &job, const std::function<bool()> &cancel,
      const std::function<void(double, const QString &)> &progress,
      const VersionLayerOpener &opener);
  bool commitImpact(ImpactJob &job, QString *error);

  // 版本对比作业快照（纯数据；worker 打开两侧栅格与相面子层）。
  struct CompareJob {
    QString dir, layerId;
    QString oldVersionId, newVersionId;
    CatalogVersion oldVersion, newVersion; // 含 layer_type/source_suffix
    QVector<CatalogVersion> oldPolygons, newPolygons; // facies_polygons 子层
    int revision = 0;
    CatalogQuery catalog;
    quint64 generation = 0;
    QVariantMap result;
    QString error;
  };
  bool prepareVersionCompare(const QString &oldVersionId,
                             const QString &newVersionId,
                             const QString &layerId, CompareJob &job,
                             QString *error);
  static bool computeVersionCompareWith(
      CompareJob &job, const std::function<bool()> &cancel,
      const std::function<void(double, const QString &)> &progress,
      const VersionLayerOpener &opener);
  bool commitVersionCompare(CompareJob &job, QString *error);

signals:
  // 后台影响分析终态（GUI/owner 线程）：report 非空 = 成功；空 report 时
  // error 给因（含取消与过期丢弃）。MappingWorkbench façade 原样转发。
  void impactAnalysisReady(const QVariantMap &report, const QString &error);
  // 后台版本对比终态（GUI/owner 线程）：口径同 impactAnalysisReady。
  void versionCompareReady(const QVariantMap &report, const QString &error);

private:
  void writeImpactReport(ImpactJob &job) const;
  void writeCompareReport(QVariantMap *out) const;
  // owner hook 缺失时退化为 worker factory 的当次打开（不建 LRU）。
  VersionLayerOpener ownerOpener(const QString &projectDir) const;

  Hooks m_hooks;
  CatalogQuery m_catalog;
  QString m_projectDir;
  quint64 m_generation = 0;
  std::unique_ptr<paleo::jobs::JobRunner<ImpactJob>> m_impactRunner;
  std::unique_ptr<paleo::jobs::JobRunner<CompareJob>> m_compareRunner;
};

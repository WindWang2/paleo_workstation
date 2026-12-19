// 层：功能
#pragma once
#include "domain/paleoexport.h"

#include "../catalog/catalogquery.h"
#include "../domain/result.h"
#include "../metadata/layermanifest.h"
#include "derivedassets.h"

#include <QObject>
#include <QString>
#include <QStringList>
#include <QVariant>
#include <QVariantList>
#include <QVariantMap>
#include <functional>
#include <memory>

class PaleoTaskService;
class QgisProcessingService;

namespace paleo::jobs {
template <class JobT> class JobRunner;
}

// MappingPolygonizeService — MappingWorkbench 的相栅格转面作业子系统
//（#978 批 6）。
//
// 组件拥有 PolygonizeJob 输入/产物快照、JobRunner 单槽、工程 generation、
// staging 文件清理与取消/过期终态。prepare 在 owner 线程冻结声明、输入版本、
// 相分类、值域与输出路径；compute 只消费作业值快照，宿主地图图层类型恢复与
// 地图代数仍留在既有 qgs-audit/qgis-spread 债面 TU mappingworkbench_polygonize.cpp；
// commit 回 owner 线程复核工程上下文后经注入的 record hook 登记成果。
//
// 本头与编排实现不直接出现宿主地图 API 符号；catalog/图层声明/图层快照/
// 成果登记等宿主能力经 Hooks 显式注入，因此可由不启动 QGIS 的窄依赖测试驱动。
class PALEO_DOMAIN_MAPPING_WF_EXPORT MappingPolygonizeService : public QObject {
  Q_OBJECT
public:
  // 输入栅格在 prepare 期的类型擦除快照。sourceUri 是 worker 重新打开图层
  // 所需的数据源 URI；crsWkt 用于数据源无 CRS 时在 worker 侧补齐。
  struct RasterSnapshot {
    QString sourceUri;
    QString crsWkt;
  };

  // 转面作业快照（纯数据，跨线程安全；compute 不读成员）。catalog/generation
  // 仅供 owner 线程 commit 复核工程上下文，worker compute 不使用。
  struct PolygonizeJob {
    ~PolygonizeJob();
    QString sourceLayerId, horizon, title, rasterUri, outputPath, parent, dir;
    QString crsWkt; // 声明层 CRS（数据源无 CRS 时 worker 侧补齐）
    bool rawClusters = false;
    QString rawClusterSha256;
    QVariantList facies;
    QString valueRanges; // 分级值域 JSON（连续单因素来源才有；写相面 value_min/max）
    QVariant mock, provenance; // 算法 PROVENANCE 回执（commit 时入版本 extra）
    DerivedFileFingerprint fingerprint;
    CatalogQuery catalog;
    quint64 generation = 0;
    QString productId; // commit 产出
    QString error;
  };

  // Hooks 是本组件的新跨层错误边界，统一返回 paleo::Result：宿主 legacy
  // QString* 能力只在 adapter 内翻译，不再把该主方言扩散进新组件头。
  using ReadyHook = std::function<paleo::VoidResult(const QString &)>;
  using DeclarationHook = std::function<LayerDeclaration(const QString &)>;
  using RasterSnapshotHook =
      std::function<paleo::Result<RasterSnapshot>(const QString &)>;
  using FaciesHook = std::function<QVariantList(const QString &)>;
  using EnsureInputVersionHook = std::function<paleo::Result<QString>(const QString &)>;
  // record hook 是工作台通用发布入口的类型擦除适配：转面产物在本组件内
  // 恒为 vector；kind/title/parents/extra/suffix/fingerprint 由组件决定，
  // catalog transaction、图层声明与 productReady 细节仍属宿主。
  using RecordHook = std::function<paleo::Result<QString>(
      const QString &path, const QString &horizon, const QString &kind,
      const QString &title, const QStringList &parents, const QVariantMap &extra,
      const QString &suffix, const DerivedFileFingerprint &fingerprint)>;
  // worker compute 适配口。生产接既有 qgs 债面静态实现；窄依赖测试注入
  // 受控假实现以覆盖 busy/cancel/rebind，组件 worker 只复制该 hook 值。
  using ComputeHook = std::function<bool(
      PolygonizeJob &, const std::function<bool()> &,
      const std::function<void(double)> &)>;

  struct Hooks {
    ReadyHook ready;
    DeclarationHook declaration;
    RasterSnapshotHook rasterSnapshot;
    FaciesHook facies;
    EnsureInputVersionHook ensureInputVersion;
    RecordHook record;
    ComputeHook compute;
  };

  explicit MappingPolygonizeService(QObject *parent = nullptr);
  ~MappingPolygonizeService() override;

  void setHooks(const Hooks &hooks);
  // 绑定工程上下文并作废在飞作业。每次重绑递增 generation；目录销毁、
  // 工程切换或「finished 已排队但 rebind 先到」的结果不能写回新工程。
  void bind(CatalogQuery catalog, const QString &projectDir);

  // 同步转面（无任务服务的壳/测试；自动编图在未注入任务服务时也走这里）。
  paleo::Result<QString> polygonize(const QString &layerId);
  // 后台转面。tasks 为空时保持既有 façade 语义：拒绝在界面线程降级启动；
  // 忙时拒绝。commit 终态经 polygonizeFinished 如实发出。
  paleo::VoidResult startPolygonize(const QString &layerId,
                                    PaleoTaskService *tasks);
  bool busy() const;
  void cancelPolygonize();

  // 三段式公开给窄依赖/集成测试直驱；UI/生产仍走 polygonize/startPolygonize。
  paleo::VoidResult preparePolygonize(const QString &layerId, PolygonizeJob *job);
  static bool computePolygonize(PolygonizeJob &job,
                                const std::function<bool()> &cancelled,
                                const std::function<void(double)> &progress,
                                QgisProcessingService *processing);
  paleo::VoidResult commitPolygonize(PolygonizeJob &job);

signals:
  // 后台转面终态（成功时 productId 非空；取消/过期 cancelled=true）。
  void polygonizeFinished(const QString &sourceLayerId,
                          const QString &productId, const QString &error,
                          bool cancelled);

private:
  Hooks m_hooks;
  CatalogQuery m_catalog;
  QString m_projectDir;
  quint64 m_generation = 0;
  std::unique_ptr<paleo::jobs::JobRunner<PolygonizeJob>> m_polygonizeRunner;
};

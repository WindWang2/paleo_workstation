// 层：功能
#pragma once
#include "domain/paleoexport.h"

#include "../catalog/catalogquery.h"
#include "../metadata/layermanifest.h"
#include "../qgis/mappingartifactwriter.h"
#include "derivedassets.h"

#include <QObject>
#include <QString>
#include <QStringList>
#include <QVariantList>
#include <QVariantMap>
#include <functional>
#include <memory>

class PaleoTaskService;

namespace paleo::jobs {
template <class JobT> class JobRunner;
}

// MappingComposeService — MappingWorkbench 的综合编图作业子系统（#978 批 4）。
//
// 组件拥有 ComposeJob 输入/产物快照、JobRunner 单槽、工程 generation 与
// 取消/过期状态。prepare 在 owner 线程冻结声明、输入版本、相分类、阈值与
// staging 输出路径；compute 只消费作业值快照并按快照重新打开图层，不触碰
// live catalog、图层服务或宿主对象；commit 回 owner 线程复核工程上下文后
// 经注入的 record hook 登记成果。
//
// 宿主栅格/矢量图层类型恢复只发生在既有 qgs-audit/qgis-spread
// 债面 TU mappingworkbench_compose.cpp。本组件头与编排 TU 不直接出现宿主地图 API
// 符号；catalog/图层声明/转面等宿主能力经 Hooks 显式注入。
class PALEO_DOMAIN_MAPPING_WF_EXPORT MappingComposeService : public QObject {
  Q_OBJECT
public:
  // 输入图层在 prepare 期的快照。frozen declaration 由 declaration hook 提供；
  // provider/CRS 由宿主实例化读取，组件因此不需要知道宿主地图图层类型。
  struct InputSnapshot {
    QString provider;
    QString crsWkt;
  };

  // 编图作业快照（纯数据，跨线程安全；compute 不读成员）。catalog/generation
  // 仅供 owner 线程 commit 复核工程上下文，worker compute 不使用。
  struct ComposeJob {
    ~ComposeJob();
    QString horizon, dir, outputPath, error, productId;
    QStringList ids, parents;
    QVariantList sources, facies;
    QList<double> thresholds;
    QVariantMap params;
    DerivedFileFingerprint fingerprint;
    MappingArtifactWriter::ComposeReceipt receipt; // 每输入胜出像元回执
    CatalogQuery catalog;
    quint64 generation = 0;
  };

  using ReadyHook = std::function<bool(const QString &, QString *)>;
  using FaciesHook = std::function<QVariantList(const QString &)>;
  using SaveFaciesHook =
      std::function<bool(const QString &, const QVariantList &, QString *)>;
  using SchemaVersionHook = std::function<QString(const QString &)>;
  using DeclarationHook = std::function<LayerDeclaration(const QString &)>;
  using InputSnapshotHook =
      std::function<bool(const QString &, InputSnapshot *, QString *)>;
  using EnsureInputVersionHook = std::function<QString(const QString &, QString *)>;
  // record hook 是工作台的通用发布入口适配：组件只交付 composed_facies 的
  // 路径/层位/标题/谱系/extra/指纹，不拥有 catalog transaction、图层声明或
  // productReady 发布细节。
  using RecordHook = std::function<QString(
      const QString &path, const QString &horizon, const QString &title,
      const QStringList &parents, const QVariantMap &extra,
      const DerivedFileFingerprint &fingerprint, QString *error)>;
  using PolygonizeHook = std::function<QString(const QString &, QString *)>;
  using StartPolygonizeHook = std::function<bool(const QString &, QString *)>;
  // worker compute 适配口。生产接无捕获的地图代数债面静态实现；窄依赖测试可
  // 注入受控假实现以覆盖 busy/cancel/rebind，组件 worker 只复制该 hook 值。
  using ComputeHook = std::function<bool(
      ComposeJob &, const std::function<bool()> &,
      const std::function<void(double)> &)>;

  struct Hooks {
    ReadyHook ready;
    FaciesHook facies;
    SaveFaciesHook saveFacies;
    SchemaVersionHook schemaVersion;
    DeclarationHook declaration;
    InputSnapshotHook inputSnapshot;
    EnsureInputVersionHook ensureInputVersion;
    RecordHook record;
    ComputeHook compute;
    // 同步路径：编图成功后同线程转面，返回值语义保持为相面 layerId。
    PolygonizeHook polygonize;
    // 异步 commit：只启动后台转面；未启动是局部错误，不把已登记编图改判失败。
    StartPolygonizeHook startPolygonize;
  };

  explicit MappingComposeService(QObject *parent = nullptr);
  ~MappingComposeService() override;

  void setHooks(const Hooks &hooks);
  // 绑定工程上下文并作废在飞作业。每次重绑递增 generation；目录销毁、工程
  // 切换或「finished 已排队但 rebind 先到」的结果不能写回新工程。
  void bind(CatalogQuery catalog, const QString &projectDir);

  // 同步综合编图（无任务服务壳/命令路径）。返回值仍是相面 layerId；编图
  // 成功而自动转面失败时按 legacy 语义返回空并在 error 中点明编图已生成。
  QString compose(const QString &horizon, const QStringList &layerIds,
                  const QVariantMap &params, QString *error);
  // 后台综合编图。tasks 为空时按既有 façade 语义退化为同步 compose；否则
  // JobRunner 单槽运行，忙时拒绝。tasks 由调用点显式传入，组件不缓存任务服务。
  bool startCompose(const QString &horizon, const QStringList &layerIds,
                    const QVariantMap &params, QString *error,
                    PaleoTaskService *tasks);
  bool busy() const;
  void cancelCompose();

  // 三段式公开给窄依赖/集成测试直驱；UI/生产仍走 compose/startCompose。
  bool prepareCompose(const QString &horizon, const QStringList &ids,
                      const QVariantMap &params, ComposeJob &job,
                      QString *error);
  static bool computeCompose(ComposeJob &job,
                             const std::function<bool()> &cancel,
                             const std::function<void(double)> &progress);
  bool commitCompose(ComposeJob &job, QString *error);

signals:
  // 异步 worker/commit 失败与转面未启动的局部失败。取消/过期不发——与既有
  // 任务口径一致；同步路径仍经返回值/error 输出。
  void errorOccurred(const QString &message);

private:
  Hooks m_hooks;
  CatalogQuery m_catalog;
  QString m_projectDir;
  quint64 m_generation = 0;
  std::unique_ptr<paleo::jobs::JobRunner<ComposeJob>> m_composeRunner;
};

// 层：功能
#pragma once
#include "constraintimport.h"
#include "../domain/facieshierarchy.h"
#include "../domain/stratigraphicunit.h"
#include "../ai/remotepredictionservice.h"
#include "../catalog/datacatalog.h"
#include "../io/lasdoc.h"
#include "../metadata/layermanifest.h"
#include "../qgis/composeattribution.h"
#include "../qgis/mappingartifactwriter.h"
#include "../services/evidenceindex.h"
#include "closureeditstack.h"
#include "derivedassets.h"
#include "wellpredictionservice.h" // QPointer<WellPredictionService> 需完整类型
#include <QObject>
#include <QPointer>
#include <QSet>
#include <QHash>
#include <QVariantMap>
#include <atomic>
#include <functional>
#include <memory>
class QgisLayerService;
class QgisProcessingService;
class QgisProjectService;
class QgsFeature;
class QgsMapLayer;
class QgsVectorLayer;
class TestImpactRecompute;
class ConstraintWorkflow;
class PaleoTask;
class PaleoTaskService;
class MappingExplanationService;
struct LlmConfig;
struct SeismicClusterResult;
struct MappingExplanationRequest;
struct MappingExplanationResult;
namespace paleo::jobs {
template <class JobT> class JobRunner;
}

// X16 统一冻结输入解析结果：三处旧实现（composeAttribution / At / impact）
// 已合一，口径见 resolveFrozenCompose。unresolved 为 {layer_id,version_id,
// reason} 列表；inputs 带保活句柄，持有一整次重放/对比期间缓存不驱逐。
struct FrozenCompose {
  QString composedVersionId, horizon;
  QVariantList facies;
  QList<double> thresholds;
  paleo::attribution::FrozenGrid grid;
  QList<paleo::attribution::ResolvedInput> inputs;
  QVariantList unresolved;
};

// 预测会话状态：请求、参数和取消令牌同生命周期。MappingWorkbench 只做 façade，
// 具体预测路径通过该组件读写会话，避免继续把状态散落在 god class 字段中。
struct MappingPredictionSession
{
  RemotePredictionRequest request;
  QVariantMap parameters;
  std::shared_ptr<std::atomic_bool> mockCancelled;
  std::shared_ptr<std::atomic_bool> prepareCancelled;

  bool busy() const { return !request.id.isEmpty(); }
  bool current(const QString &id) const { return !id.isEmpty() && request.id == id; }
  void cancel()
  {
    if (mockCancelled)
      mockCancelled->store(true);
    if (prepareCancelled)
      prepareCancelled->store(true);
  }
  void reset()
  {
    request = {};
    parameters.clear();
    mockCancelled.reset();
    prepareCancelled.reset();
  }
};

// One project-bound catalog writer; all QGIS/catalog mutations run on its GUI
// thread.
struct ClusterWellPreview;
class MappingWorkbench : public QObject {
  Q_OBJECT
public:
  MappingWorkbench(QgisLayerService *layers, QgisProcessingService *processing,
                   QgisProjectService *project, ConstraintWorkflow *constraints,
                   QObject *parent = nullptr);
  ~MappingWorkbench() override;
  void bindCatalog(DataCatalog *catalog, const QString &projectDir);
  void setAnalysisUnit(const paleo::strat::UnitSelection &unit);
  void setRetiredAnalysisHorizons(const QSet<QString> &horizons);
  paleo::strat::UnitSelection analysisUnit() const { return m_analysisUnit; }
  // 只读目录访问（影响分析/反查等 UI 编排用）。
  DataCatalog *catalog() const { return m_catalog; }
  void setPredictionService(RemotePredictionService *service);
  void setWellPredictionService(WellPredictionService *service);
  WellPredictionService *wellPredictionService() const { return m_wellRemote.data(); }
  QString wellPredictionStatusHint() const;
  // 预测专项 P0：所选井的批量准备检查（干跑，异步，不阻塞 GUI）。与
  // predict(h, "wells", ids) 用同一份请求组装（wellRequestEntry）与同一条
  // WellPredictionService 规则链；结果经 wellReadinessReady 回传。
  bool checkWellReadiness(const QString &horizon, const QStringList &ids,
                          QString *error = nullptr);
  RemotePredictionService *predictionService() const { return m_remote.data(); }
  // 智能预测进任务中心：每次预测一行（进度/取消/终态），装配根注入；
  // 未注入时预测照常运行，只是不出任务行。
  void setTaskService(PaleoTaskService *tasks);
  // 远端预测状态文案（装配根注入；既无服务又无文案时给「未配置」兜底——
  // UI 必须能显示「远端预测未配置，走本地引擎」，不许静默跑替身）。
  void setPredictionStatusHint(const QString &hint);
  QString predictionStatusHint() const {
    return m_predictionHint.isEmpty() && !m_remote
               ? tr("远端预测未配置，走本地引擎")
               : m_predictionHint;
  }
  QVariantList facies(const QString &horizon) const;
  bool saveFacies(const QString &horizon, const QVariantList &items,
                  QString *error);
  QVariantList inputs(const QString &kind) const;
  QVariantList products(const QString &horizon) const;
  QVariantList baseMapCandidates(const QString &horizon, const QString &referenceBoundary = {}) const;
  QVariantList mapBoundaries() const;
  QVariantMap prepareMapBoundary(const QString &id, QString *error) const;
  bool seedMapBoundary(const QString &draft, const QVariantMap &boundary, int code, QString *error);
  CatalogVersion versionForLayer(const QString &id) const;
  LayerDeclaration declaration(const QString &id) const;
  QString layerForVersion(const QString &versionId, QString *error = nullptr);
  QString openWellAttributes(QString *error = nullptr);
  // 地层优势相矢量表（welllog.formations）：与数据管理的逐组预测同一张表。
  QString openWellFormations(QString *error = nullptr);
  // 测井基础图层保证在场（井位 + 岩性相属性 + 地层相属性 + 井点单因素，
  // 产物文件存在才物化——「如果有的话」）。编图链三页进入与测井预测
  // 落盘后调用：工程打开时文件尚不存在的首预测，从此无需重开工程。
  void ensureWellBaseLayers();
  bool predict(const QString &horizon, const QString &kind,
               const QStringList &ids, QString *error,
               const QString &horizonFile = {}, int clusterCount = 4);
  void cancelPrediction();
  bool busy() const { return m_predictionSession.busy(); }
  // 同步转面（无任务服务的壳/测试；自动编图在未注入任务服务时也走这里）。
  QString polygonize(const QString &layerId, QString *error);
  QVariantList clusterPatchChoices(const QString &layerId, QString *error, qint64 firstFid = 0, int limit = 129) const;
  qint64 clusterSelection(const QString &layerId, int cluster, QList<qint64> &highlight, QString *error) const;
  using ClusterScopeReady = std::function<void(qint64, QList<qint64>, const QString &)>;
  void previewClusterScope(const QString &layerId, int cluster, QObject *receiver, ClusterScopeReady completed);
  QString assignClusterFacies(const QString &layerId, qint64 patchId, bool wholeCluster,
                              int faciesCode, QString *error, qint64 featureId = -1);
  QString saveClusterAssignments(const QString &layerId, const QVariantList &assignments,
                                 const QVariantList &expectedSchema, QString *error);
  // 相栅格转面后台任务（任务中心可见、可取消）：prepare 在主线程做与同步
  // 路径相同的校验并冻结输入（栅格 URI、父版本、相分类、工程目录），worker
  // 上独立建层跑 paleo:paleo_facies_polygonize 并同步相属性，commit 回主线程
  // 登记版本 + 声明图层（catalog 写线程纪律，见审查 UIS-12）。工程切换或
  // 重绑目录后完成的旧结果按过期丢弃。成功发 productReady（与同步路径同一
  // 收尾）；返回 false = 未启动（error 给因，含「已有转面任务」）。
  bool startPolygonize(const QString &layerId, QString *error);
  QVariantList clusterWellSources(const QString &patchLayerId, QString *error);
  bool previewClusterWells(const QString &patchLayerId, const QStringList &versions, QString *error);
  bool applyClusterWellPreview(const QString &patchLayerId, QString *error);
  void cancelClusterWellPreview();
  bool polygonizeBusy() const;
  void cancelPolygonize();
  QString copyForEditing(const QString &layerId, const QStringList &references,
                         QString *error, bool requireEvidence = false);
  // P5 W5（#990）：复制后的「源要素 → 副本要素」稳定身份映射。有稳定 UID 的
  // 来源按身份解析；无 UID 的历史来源在复制过程内按 provider 迭代顺序建立
  // 一对一位置映射（仅本次复制结果内有效，不落盘、不当长期身份）。来源
  // 不被写入；重复 UID 记入 ambiguousSourceUids（调用方必须拒绝，不能取首条）。
  struct CopyFeatureIdentity
  {
    QString sourceLayerId;
    QHash<QString, qint64> copyFidBySourceUid;   // 稳定 UID 来源：源 UID → 副本 fid
    QHash<qint64, qint64> copyFidBySourceFid;    // 无 UID 历史来源：源 fid → 副本 fid
    QStringList ambiguousSourceUids;             // 重复 UID（副本侧 ensure 已fork，不可按 UID 解析）
  };
  QString copyForEditing(const QString &layerId, const QStringList &references,
                         QString *error, bool requireEvidence,
                         CopyFeatureIdentity *identity);
  // 从零编制：空白微相分区，首次闭合绘制确定覆盖范围。
  QString createBlankMap(const QString &horizon, QString *error, const QVariantMap &boundary = {});
  bool setEditEvidence(const QString &horizon, const QVariantMap &context, QString *error);
  QVariantMap editEvidence(const QString &horizon) const;
  QVariantMap editEvidenceForLayer(const QString &id) const;
  QVariantMap explanationForTarget(const QString &id, const QString &featureUid) const;
  bool adoptExplanation(const QString &id, const QString &featureUid, const QString &requestId);
  bool hasPendingExplanationAdoption(const QString &id) const;
  bool needsEditEvidence(const QString &layerId) const;
  void clearEditEvidence(const QString &layerId = {});
  void setManualEvidenceRequired(bool required);
  bool manualEvidenceRequired() const { return m_manualEvidenceRequired; }
  // 编图后台自动解释（独立工作线程；配置可用 AI 时优先调用 AI，否则自动生成本地事实摘要）。
  void setLlmConfig(const LlmConfig &config);
  bool aiExplanationAvailable() const;
  void setAutoExplainEnabled(bool enabled);
  bool autoExplainEnabled() const;
  bool explanationBusy() const;
  QString explanationStatus() const;
  QVariantMap lastAutoExplanation(const QString &horizon) const;
  QVariantMap generatedExplanationForFeature(const QString &layerId,
                                             const QString &featureUid) const;
  bool requestBackgroundExplanation(const QString &horizon, const QString &layerId,
                                    const QList<qint64> &featureIds,
                                    const QStringList &referenceVersionIds,
                                    bool applyToEditBasis,
                                    QString *error = nullptr);
  void cancelBackgroundExplanation();
  bool hasUnpublishedEdits(const QString &id) const;
  // Actual buffer or unregistered feature changes; an empty edit session is not a change.
  bool hasUnpublishedChanges(const QString &id) const;
  bool checkEditingTopology(const QString &id, QString *error);
  enum class EditSaveStage { Idle, Registration, WellSync };
  EditSaveStage pendingEditSave(const QString &draftId) const;
  bool saveEditingVersion(const QString &draftId, QString *error);
  // 编辑副本创建过程及保存版本后的上图保持视图；主动显示图件仍缩放定位。
  void suppressNextProductZoom() { m_suppressNextProductZoom = true; }
  void clearSuppressedProductZoom() { m_suppressNextProductZoom = false; }
  bool consumeSuppressedProductZoom() { const bool v = m_suppressNextProductZoom || m_preserveEditingView; m_suppressNextProductZoom = false; return v; }
  // 永久删除生成的图件/编辑副本（product.*/draft.* 才受理）：下架该资产
  // 全部图层声明、删 catalog 资产与受管文件、清草稿工作目录。
  // 未登记的残留图件仅移除声明和工程图层，保留所有数据文件。
  // 级联删除需由 UI 展示 removalProducts 的完整清单并取得确认。
  QVariantList removalProducts(const QString &layerId, QString *error) const;
  bool removeProduct(const QString &layerId, QString *error,
                     bool includeDerived = false);
  // role: "direction" | "barrier" | "auto"（auto 无法判定时返回错误，
  // 调用侧应询问用户后重试）。failure 带机器可判定的原因码
  // （ConstraintImportFailure::RoleUndetermined 等），调用侧按码分支，
  // 不匹配 tr() 译文。
  bool importConstraints(const QString &horizon, const QString &path,
                         const QString &role, QString *error,
                         paleo::ConstraintImportFailure *failure = nullptr);
  bool startConstraintImport(const QString &horizon, const QString &path, const QString &role,
                             QString *error);
  bool importConstraints(const QString &horizon, const QString &path,
                         QString *error) {
    return importConstraints(horizon, path, QStringLiteral("auto"), error);
  }
  // 测区范围/成图边界：面矢量导入为共享置顶层（00_Data，无层位绑定），
  // 返回 true 即已上图；structural_idw 的 boundaryLayerId 从其声明取。
  bool importBoundaryLayer(const QString &path, QString *error);
  bool generateFactor(const QString &horizon, const QString &factorId,
                      const QVariantMap &params, QString *error);
  bool generateContours(const QString &horizon, const QString &layerId,
                        double interval, QString *error);
  bool startCompose(const QString &horizon, const QStringList &layerIds,
                    const QVariantMap &params, QString *error);
  bool startFaciesConsistency(const QString &id, QString *error,
                              const QString &counterpartId = {});
  // #751：最近一次 startFaciesConsistency 是否转后台（queued）。同步路径当场
  // 发 consistencyReady 出报告，后台路径稍后经任务中心产出——消息文案据此分流。
  bool consistencyQueued() const { return m_consistencyQueued; }
  QString compose(const QString &horizon, const QStringList &layerIds,
                  const QVariantMap &params, QString *error);
  QString snapshotConstraints(const QString &horizon,
                              const QStringList &parents, QString *error);
  QVariantList wellPredictions(const QString &layerId) const;
  bool isWellPrediction(const QString &layerId) const;
  LasDoc predictionLog(const QString &versionId) const;
  bool assignFacies(const QString &draftId, const QList<qint64> &featureIds,
                    int code, QString *error);
  bool reviseWellInterval(const QString &id, const QString &wellId,
                          int index, int code, QString *error);
  // Frozen taxonomy alone does not make a constraint/factor product a facies map.
  bool supportsFaciesDisplay(const QString &id) const;
  QString displayMode(const QString &id) const;
  QString resolvedLevel(const QString &id) const;
  QVariantList displayLegend(const QString &id) const;
  bool setDisplayMode(const QString &id, const QString &mode, QString *error);
  // Per-polygon override; "auto" follows the layer's current display level.
  QString featureDisplayMode(const QString &id, qint64 featureId) const;
  bool isFaciesPolygon(const QString &id) const;
  bool setFeatureDisplayMode(const QString &id, const QList<qint64> &ids,
                             const QString &mode, QString *error);
  // Class-level pins (node key -> level); a pin keeps that facies subtree at a
  // fixed level whatever the layer mode/scale. Per-polygon locks still win.
  QVariantMap pinnedLevels(const QString &id) const;
  // mode "auto" (or empty) removes the pin for that node.
  // #741：成功的修改记入 propertyEditStack()（可撤销）；被拒时发 displayChanged
  // 让视图按真实数据回滚控件。
  bool setPinnedLevel(const QString &id, const QString &nodeKey, const QString &mode,
                      QString *error);
  // #741/#742：工作台图层属性与会话外约束绘制的撤销栈（编辑会话内的要素修改
  // 仍走图层原生撤销栈）。重开工程（bindCatalog）时清空。
  paleo::workflow::ClosureEditStack *propertyEditStack() { return &m_propertyEdits; }
  void updateDisplayScale(double scale);
  FaciesHierarchy::ScaleThresholds displayThresholds() const;
  bool setDisplayThresholds(double facies, double micro, QString *error);
  bool selectHierarchyMembers(const QString &id, const QString &level, QString *error);
  bool assignHierarchy(const QString &id, const QList<qint64> &ids,
                       int code, const QString &level, QString *error);
  QList<qint64> selectedFeatures(const QString &id) const;
  QVariantList evidence(const QString &id, const QList<qint64> &ids) const;
  bool addEvidence(const QString &id, const QList<qint64> &ids,
                   const QVariantMap &entry, QString *error);
  bool removeEvidence(const QString &id, const QList<qint64> &ids,
                      const QString &evidenceId, QString *error);
  // View snapshot: immutable values only; old/malformed data is explicit.
  QVariantMap featureEvidence(const QString &id, const QList<qint64> &ids) const;
  QVariantMap spatialEditHistory(const QString &versionId, const QString &featureUid, int pageSize,
                                 const QString &cursor) const;
  // Editing summary: no spatial-source scans or frozen raster replay.
  QVariantMap featureEvidenceSummary(const QString &id, const QList<qint64> &ids) const;
  // 图斑级计算归因：用成果保存时冻结的输入版本重放确定性融合决策。
  // 返回值对象（status ok/unresolved/manual + inputs[] 决策分布）；不做任何
  // 地质支持关系推断。layerId 为相面成果或其编辑副本；f 为选中图斑。
  QVariantMap composeAttribution(const QString &layerId, const QgsFeature &feature) const;
  // 局部位置级（Level 3）：在图斑内指定点重放单点决策；point 为图层 CRS 坐标。
  QVariantMap composeAttributionAt(const QString &layerId, const QgsFeature &feature,
                                   const QPointF &point) const;
  // G05 证据变化空间影响分析。change = {kind:"input_version"|"constraint_edited"|"other",
  //   before_version_id, after_version_id, horizon, constraint_ids?, detail?}。
  // 三级分明：direct_products（计算血缘事实）/ potential_products（派生链可达、
  //   无法局部证明）/ determined（像元级重放 diff + 受影响图斑）。分析基于
  //   before/after 版本快照（不建立在当前活动图层上），报告 JSON 落
  //   artifacts/reports/，返回 map 带 report_path。
  QVariantMap analyzeImpact(const QVariantMap &change, QString *error);
  // 影响分析后台入口（analyzeLayerVersionImpact 的异步形态）：版本对解析与
  // 目录快照在 prepare（GUI 线程）完成；重放/图斑归属在 worker 线程用独立
  // 打开的图层执行；commit 回 GUI 线程核对工程世代（catalog/dir）、目录
  // 修订与输入版本后才写报告并 emit impactAnalysisReady。取消、切工程、
  // 目录重绑或修订前进 → 过期结果不发布（ready 以空报告 + error 收尾）。
  // 需要任务服务；忙时拒绝启动。返回 false = 未启动（error 给因）。
  bool startImpactAnalysis(const QString &layerId, const QString &horizon,
                           QString *error);
  bool impactAnalysisBusy() const;
  void cancelImpactAnalysis();
  // G09 受控重算闭环。
  // recomputePlan：从影响分析结果生成重算计划（value object，不执行）。
  //   每条 entry：{target_version, horizon, mode:"local_rerun"|"whole_rerun",
  //   inputs:[{layer_id,frozen_version,current_version}], parameters(真实执行参数),
  //   protection:{confirmed_features, needs_review_features}}。
  //   确定性像元 diff 覆盖的成果给 local_rerun；无法局部化的给 whole_rerun，
  //   不伪装成局部重算。
  QVariantMap recomputePlan(const QVariantMap &impactResult, QString *error);
  // executeRecompute：按计划调用现有综合编图工作流（同参数、当前输入版本）
  //   → 生成新成果版本，绝不覆盖历史版本；已发布版本不动。返回每条 entry
  //   的执行结果（新版本 id 或失败原因）。确认过的人工解释保留在旧版本里
  //   （immutable），需要迁移时由人工复核决定。
  QVariantMap executeRecompute(const QVariantMap &plan, QString *error);
  // compareVersions：新旧成果版本对比（G09 验收）——栅格像元级 diff（变化
  //   像元数/相编码转移矩阵）+ 相面统计；几何匹配按像元中心归属做 best-effort
  //   并如实标注方法。返回 {method, cells_changed, total_cells, code_matrix,
  //   polygon_counts:{before,after}, note}。坐标系不同的版本拒绝像元级对比。
  QVariantMap compareVersions(const QString &oldVersionId, const QString &newVersionId,
                              QString *error);
  // 成果版本对比后台入口（compareWithRecomputeSource 的异步形态）：血统解析
  // 在 prepare，像元 diff 与相面计数在 worker（独立打开栅格/矢量层），commit
  // 核对工程世代/目录修订后写报告并 emit versionCompareReady。取消/过期不
  // 发布。需要任务服务；忙时拒绝启动。
  bool startVersionCompare(const QString &layerId, QString *error);
  bool versionCompareBusy() const;
  void cancelVersionCompare();
  // X13：从视图迁入的版本影响入口——所选图件为变化后版本，同资产的上一版
  // 为变化前；单一版本如实报错。
  QVariantMap analyzeLayerVersionImpact(const QString &layerId,
                                        const QString &horizon, QString *error);
  // X13：受控重算产物与它所替代的旧版本做像元级对比（recompute_provenance.
  // recompute_of）。非重算产物如实报错。报告 JSON 落 artifacts/reports/，
  // 返回 map 带 report_path。
  QVariantMap compareWithRecomputeSource(const QString &layerId, QString *error);
  // G08/G12 证据反向检索：name ∈ {"pending_review","contradicted",
  // "references_source","stale_sources","search"}；argument = 层位 / 来源版本
  // id / 检索词。索引同步在有任务服务时走后台（startEvidenceIndexSync），
  // 查询永远直接打现有索引文件并按 meta 如实上报新鲜度：
  // meta = {index_state:"fresh"|"syncing"|"stale"|"error", index_error,
  //         total, shown}。行新增 unlinked / relation_state（active|history）/
  // is_current_version / hit_reason。原始证据仍以 GPKG 属性为唯一事实源。
  QVariantList evidenceReverseQuery(const QString &name, const QString &argument,
                                    QString *error, QVariantMap *meta = nullptr);
  // X9：后台证据索引同步。任务服务在场 → JobRunner 异步（worker 线程内建用
  // 销独立 QSQLITE 连接，不跨线程复用）；无任务服务 → 同一代码路径在当前
  // 线程同步执行（测试壳/shell）。同步完成的版本修订记在
  // m_evidenceIndexSyncedRevision，与 catalogRevision() 对账得出索引新鲜度。
  bool startEvidenceIndexSync(QString *error);
  QString localOperator() const;
  bool changeEvidence(const QString &id, const QList<qint64> &ids,
                      const QString &action, const QVariantMap &parameters,
                      QString *error);
  void styleLayer(const QString &id);
  // facies-ux 4：地震相 × 测井相预测一致性。layerId 为任一侧（测井相点或
  // 地震相栅格/相面），另一侧自动取同层位最新结果（工作副本优先）；
  // counterpartId 非空时显式指定。逐井在井位取地震相，比对测井相编码，
  // 出逐井表 + 混淆矩阵 + 一致率/κ，报告 JSON 原子写入
  // artifacts/reports/（返回 map 带 report_path / well_layer / seismic_layer）。
  QVariantMap faciesConsistency(const QString &layerId, QString *error,
                                const QString &counterpartId = {});
  // 可参与一致性比对的同层位候选（{id,name,family:"well"|"seismic"}）。
  QVariantList consistencyCandidates(const QString &horizon) const;
  int labelMode(const QString &id) const;
  bool setLabelMode(const QString &id, int mode, QString *error);
  // 状态所有者入口：视图只提交意图，由工作流完成不变量后发 faciesEdited。
  void notifyFaciesEdited(const QString &layerId);
signals:
  void consistencyReady(const QVariantMap &report);
  void catalogBound();
  void changed();
  void faciesEdited(const QString &layerId);
  void displayChanged(const QString &layerId);
  void faciesChanged(const QString &horizon);
  void editEvidenceChanged();
  void explanationStatusChanged();
  void autoExplanationReady(const QString &horizon, const QVariantMap &explanation);
  void predictionBusyChanged(bool busy);
  void predictionProgress(int percent);
  void predictionDetailChanged(const QString &detail);
  void predictionStatusChanged();
  void wellReadinessReady(const QString &horizon, const QVariantList &wells,
                          const QString &error);
  void productReady(const QString &horizon, const QString &layerId);
  // 后台转面终态（成功时 productId 非空；取消/过期 cancelled=true）。
  void polygonizeFinished(const QString &sourceLayerId,
                          const QString &productId, const QString &error,
                          bool cancelled);
  // 证据索引后台同步终态（state 含 index_state/index_error/stats）。
  void evidenceIndexSynced(const QVariantMap &state);
  // 后台影响分析终态（GUI 线程）：report 非空 = 成功（含 report_path）；
  // 空 report 时 error 给因（含取消与过期丢弃）。
  void impactAnalysisReady(const QVariantMap &report, const QString &error);
  // 后台版本对比终态（GUI 线程）：口径同 impactAnalysisReady。
  void clusterWellPreviewReady(const QString &patchLayerId, const QVariantMap &preview);
  void versionCompareReady(const QVariantMap &report, const QString &error);
  void errorOccurred(const QString &message);

private:
  QVariantMap resolveEvidenceSource(const QVariantMap &record, const QVariantMap &spatialTarget,
                                    bool loadSavedSource, QSet<QString> *spatialSources,
                                    QHash<QString, QVariantMap> *spatialResults = nullptr) const;
  // 归因：从成果版本链定位 composed_facies 计算版本（广度优先、深度受限），
  // 找不到返回空 id（纯人工图斑走 manual 语义）。
  QString composedAncestorVersion(const QString &layerId) const;
  // 冻结输入版本 → 独立打开的采样图层（有界 LRU；随目录上下文重置）。
  // 返回 shared_ptr 保活：LRU 驱逐只丢缓存引用，调用方持有的句柄仍有效
  //（X1：旧裸指针 + QHash 任意驱逐会在一次操作中途悬垂）。
  std::shared_ptr<QgsMapLayer> attributionLayer(const QString &versionId) const;
  // 统一冻结输入解析（X16）：substitute 提供 versionId→新版本替换（影响
  // 分析注入变化后的版本）。填充 grid/inputs/unresolved；返回是否全部可解。
  bool resolveFrozenCompose(const QString &composedVersionId,
                            const QHash<QString, QString> &substitute,
                            FrozenCompose *out) const;
  void connectPredictionService(RemotePredictionService *service);
  void publishFactorAlias(const QString &horizon, const QString &id);
  void synchronizeCatalogLayers();
  bool publishConstraintImport(const QString &horizon, const QString &inputPath,
                               const QString &sourcePath,
                               const QVector<paleo::ImportedConstraintRecord> &records,
                               QString *error, const DerivedFileFingerprint *fingerprint = nullptr,
                               const QVariantMap &importMeta = {});
  void ensureVersionIndex() const;
  bool ready(const QString &horizon, QString *error, const paleo::strat::UnitSelection *sourceUnit = nullptr) const;
  bool readyClusterSurface(const CatalogVersion &surface, paleo::strat::UnitSelection &unit, QString *error) const;
  QVariantList wellSourcesForSurface(const CatalogVersion &surface, paleo::strat::UnitSelection &unit, QString *error);
  bool saveFaciesForUnit(const QString &horizon, const QVariantList &items,
                         const paleo::strat::UnitSelection &unit, QString *error);
  bool prepareRecordUnit(const QString &horizon, const QStringList &parents,
                         QVariantMap &extra, QString *error);
  QString schemaVersion(const QString &horizon) const;
  QString record(const QString &path, const QString &horizon,
                 const QString &kind, const QString &title, const QString &type,
                 const QStringList &parents, QVariantMap extra, QString *error,
                 const QString &suffix = QString(),
                 const QString &assetKey = QString(),
                 const DerivedFileFingerprint *fingerprint = nullptr);
  QString ensureInputVersion(const QString &layerId, QString *error);
  bool appendEditEvidence(const QString &id, qint64 fid, QString *error);
  bool recordInterpretationEdit(const QString &id, qint64 fid,
                                int beforeCode, int afterCode, QString *error);
  bool recordSpatialInterpretationEdit(const QString &id, qint64 fid,
                                      const QString &kind, QString *error);
  void scheduleAutoExplanation(const QString &layerId, const QString &featureUid,
                               const QString &kind, int beforeCode = 0);
  void flushPendingExplanations();
  bool captureExplanationSnapshot(const QString &horizon, const QString &layerId,
                                  const QString &featureUid, const QString &kind,
                                  int beforeCode, const QStringList &referenceVersionIds,
                                  bool applyToEditBasis,
                                  MappingExplanationRequest *out, QString *error,
                                  const QHash<QString, QVariantMap> *formationByWell = nullptr) const;
  bool explanationTargetMatches(const MappingExplanationResult &result) const;
  void onBackgroundExplanationReady(const MappingExplanationResult &result);
  QString draftExplanationsPath(const QString &layerId) const;
  QHash<QString, QVariantMap> loadDraftExplanations(const QString &layerId) const;
  bool saveDraftExplanations(const QString &layerId, QString *error = nullptr) const;
  void materializePendingExplanations(QgsVectorLayer *layer, const QString &layerId);
  void confirmMaterializedExplanations(const QString &layerId);
  void abortPendingMaterializedExplanations(const QString &layerId);

  void refreshLastExplanation(const QString &layerId);
public:
  struct ComposeJob {
    ~ComposeJob();
    QString horizon, dir, outputPath, error, productId;
    QStringList ids, parents;
    QVariantList sources, facies;
    QList<double> thresholds;
    QVariantMap params;
    DerivedFileFingerprint fingerprint;
    MappingArtifactWriter::ComposeReceipt receipt; // 每输入胜出像元回执
    QPointer<DataCatalog> catalog;
  };
  bool prepareCompose(const QString &horizon, const QStringList &ids,
                      const QVariantMap &params, ComposeJob &job,
                      QString *error);
  static bool computeCompose(ComposeJob &job,
                             const std::function<bool()> &cancel,
                             const std::function<void(double)> &progress);
  bool commitCompose(ComposeJob &job, QString *error);
  // 转面作业快照（纯数据，跨线程安全；compute 不读成员）。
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
    QPointer<DataCatalog> catalog;
    QString productId; // commit 产出
    QString error;
  };
  // 三段式各段（public 便于测试直驱；UI 走 startPolygonize）。
  bool preparePolygonize(const QString &layerId, PolygonizeJob *job,
                         QString *error);
  static bool computePolygonize(PolygonizeJob &job,
                                const std::function<bool()> &cancelled,
                                const std::function<void(double)> &progress,
                                QgisProcessingService *processing);
  bool commitPolygonize(PolygonizeJob &job, QString *error);

private:
  friend class TestImpactRecompute; // 读次断言直接驱动 computeImpactWith
  // 证据索引后台同步作业快照（纯数据；compute 在 worker 线程用本地 Index）。
  struct IndexSyncJob {
    QString dir;
    QVector<CatalogVersion> versions;
    int revision = 0;              // 快照时的 catalogRevision
    QPointer<DataCatalog> catalog; // commit 时校验工程未切换
    QString error;
    int changed = -1;
    QVariantMap stats;
  };
  // 三段式各段：compute 在 worker 线程建用销本地 Index；commit 在 GUI 线程
  // 校验工程未切换后登记修订并 emit evidenceIndexSynced。静态 + 成员，供
  // 无任务服务时的同步内联路径与 JobRunner 回调共用同一实现。
  static bool computeIndexSync(
      IndexSyncJob &job, const std::function<bool()> &cancel,
      const std::function<void(double, const QString &)> &progress);
  bool commitIndexSync(IndexSyncJob &job, QString *error);
  // 影响分析作业快照（纯数据；worker 不碰 catalog——读取会被目录线程断言
  // 拒绝，且属主写 + 他线程读是真实 UB）。Product 为下游闭包内单成果的
  // 全部快照元数据；图斑归属子层随产品快照。
  struct ImpactJob {
    QString dir;
    QVariantMap change;
    QString kind, before, after, layerId;
    CatalogVersion beforeSnapshot, afterSnapshot; // commit 期输入版本核对
    int revision = 0;              // 快照时的 catalogRevision
    QPointer<DataCatalog> catalog; // commit 时校验工程未切换/重绑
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
  // 图层打开面：sync 路径 = attributionLayer 的 GUI 线程 LRU；worker 路径 =
  // 独立打开（compute 内本地缓存）。compute 只经 opener 拿层，不碰成员。
  using VersionLayerOpener =
      std::function<std::shared_ptr<QgsMapLayer>(const CatalogVersion &)>;
  // prepare（GUI 线程）：校验 + 版本对/血缘/输入快照。layerId 为请求身份
  //（后台入口透传；同步直调为空）。
  bool prepareImpactJob(const QVariantMap &change, const QString &layerId,
                        ImpactJob &job, QString *error);
  // compute（worker 或调用线程）：重放 + diff + 图斑归属；opener 决定层来源。
  static bool computeImpactWith(
      ImpactJob &job, const std::function<bool()> &cancel,
      const std::function<void(double, const QString &)> &progress,
      const VersionLayerOpener &opener);
  // 报告落盘（artifacts/reports/impact-*.json，原子写）+ report_path 回填。
  void writeImpactReport(ImpactJob &job) const;
  // commit（GUI 线程）：核对工程世代/目录修订/输入版本 → 写报告 → 发信号。
  bool commitImpact(ImpactJob &job, QString *error);
  // 版本对比作业快照（纯数据；worker 打开两侧栅格与相面子层）。
  struct CompareJob {
    QString dir, layerId;
    QString oldVersionId, newVersionId;
    CatalogVersion oldVersion, newVersion; // 含 layer_type/source_suffix
    QVector<CatalogVersion> oldPolygons, newPolygons; // facies_polygons 子层
    int revision = 0;
    QPointer<DataCatalog> catalog;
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
  // 独立打开版本图层（路径解析 + symlink 安全校验 + CRS 兜底；不碰成员，
  // worker 线程可用）。attributionLayer 与 worker opener 的同口径实现。
  static std::shared_ptr<QgsMapLayer> openVersionLayer(const QString &dir,
                                                       const CatalogVersion &v);
  QVariantMap consistencyImpl(const QString &layerId, QString *error,
                              const QString &counterpartId, bool background);
  void finishPrediction(const RemotePredictionResult &response);
  void publishRawClusters(const SeismicClusterResult &clusters, const DerivedFileFingerprint &raster);
  bool startUnitSeismicPrediction(const RemotePredictionRequest &request,const QString &source);
  // 任务中心行：开一行 / 收尾（error 空 = 完成）/ 取消（取消态收尾）。
  void beginPredictionTask(const QString &title);
  void endPredictionTask(const QString &error = {});
  void cancelPredictionTask();
  // 测井相点的井段 → 每井每个地层单位（组/段）的优势相行；地层单位取自该井
  // tops（顶 = 本层位顶，底 = 下一层位顶，最末取预测底）。predicted=false 为
  // 人工修订：只更新维护的优势相，不动「预测优势相」。
  bool reserveEditSave(const QString &id, QString *newToken) const;
  void discardEditSaveReservation(const QString &id, const QString &token) const;
  bool isWorkingLayerEditing(const QString &id) const;
  QString committedWorkingRevision(const QString &id) const;
  bool registerEditingVersion(const QString &id, const QString &token, QString *error);
  bool syncSavedWellAttributes(const CatalogVersion &version, QString *error);
  QSet<QString> m_savingDrafts;
  QVariantList wellFormationUpdates(const QVariantList &points,
                                    const QVariantList &schema, bool predicted,
                                    const QString &method = {},
                                    const QString &jobId = {}) const;
  // #741：写入固定层级原始属性串（空 QVariant = 无属性），刷新样式并通知视图。
  bool applyPinnedRaw(const QString &id, const QVariant &raw);
  paleo::workflow::ClosureEditStack m_propertyEdits;
  QgisLayerService *m_layers;
  QgisProcessingService *m_processing;
  QgisProjectService *m_project;
  // 约束工作流可空：构造时允许不注入；空指针时约束/单因素/导入入口均拒绝。
  ConstraintWorkflow *m_constraints;
  QPointer<DataCatalog> m_catalog;
  QPointer<RemotePredictionService> m_remote;
  QPointer<WellPredictionService> m_wellRemote;
  std::shared_ptr<ClusterWellPreview> m_clusterPreview;
  QString m_readinessId, m_readinessHorizon;
  QStringList m_readinessMissing; // 勾选但不在可用输入中的井
  // 测井请求的单井条目（predict 与 checkWellReadiness 共用，口径单一）。
  QVariantMap wellRequestEntry(const QVariantMap &row, const QString &horizon) const;
  QString m_dir;
  paleo::strat::UnitSelection m_analysisUnit;
  QSet<QString> m_retiredAnalysisHorizons;
  double m_displayScale = 0;
  bool m_suppressNextProductZoom = false;
  QHash<QString, QVariantMap> m_draftEvidence;
  QVariantMap m_editEvidence; // 会话依据：冻结版本；切层位或工程即清空。
  bool m_manualEvidenceRequired = false;
  bool m_catalogSyncQueued = false;
  bool m_consistencyQueued = false; // #751：见 consistencyQueued()
  MappingPredictionSession m_predictionSession;
  QPointer<PaleoTaskService> m_taskSvc;
  QPointer<PaleoTask> m_task;
  QPointer<PaleoTask> m_constraintImportTask; // #1019：与单因素槽互不占用
  std::unique_ptr<paleo::jobs::JobRunner<PolygonizeJob>> m_polygonizeRunner;
  std::unique_ptr<paleo::jobs::JobRunner<ComposeJob>> m_composeRunner;
  std::unique_ptr<paleo::jobs::JobRunner<ImpactJob>> m_impactRunner;
  std::unique_ptr<paleo::jobs::JobRunner<CompareJob>> m_compareRunner;
  QString m_predictionHint;
  mutable QString m_logVersion;
  mutable LasDoc m_logCache;
  mutable bool m_versionIndexValid = false, m_productsValid = false;
  mutable quint64 m_versionIndexSeq = 0;
  mutable int m_versionIndexRevision = 0;
  mutable QHash<QString, CatalogVersion> m_aliasVersions, m_pathVersions;
  // Owner-thread QGIS adapters; bounded and reset with the catalog context.
  mutable QHash<QString, QPointer<QObject>> m_evidenceSpatialAdapters;
  // 冻结输入版本的采样图层（图斑归因用；有界 LRU，bindCatalog 重置）。
  // 缓存只占一份引用；重放期间的有效期由 ResolvedInput::hold 保证。
  mutable QHash<QString, std::shared_ptr<QgsMapLayer>> m_attributionLayers;
  mutable QStringList m_attributionLru;
  // G08 反向检索索引（可重建 sidecar；bindCatalog 重置）。GUI 侧只读
  // 连接；写由 IndexSyncJob 在 worker 线程的独立连接完成（WAL 共存）。
  std::unique_ptr<paleo::evidenceindex::Index> m_evidenceIndex;
  std::unique_ptr<paleo::jobs::JobRunner<IndexSyncJob>> m_indexSyncRunner;
  // 已同步覆盖的目录修订 / 最近一次失败（或取消）的修订与错误。
  int m_evidenceIndexSyncedRevision = -1;
  int m_evidenceIndexAttemptedRevision = -1;
  QString m_evidenceIndexSyncError;
  QVariantMap m_evidenceIndexStats;
  mutable QVariantList m_productsCache;
  bool m_preserveEditingView = false; // 覆盖一次编辑副本创建中的全部同步上图通知。
  MappingExplanationService *m_explanationSvc = nullptr;
  struct PendingExplainItem {
    QString layerId;
    QString featureUid;
    QString kind;
    int beforeCode = 0;
  };
  QList<PendingExplainItem> m_pendingExplanations;
  bool m_explainFlushQueued = false;
  mutable QHash<QString, QHash<QString, QVariantMap>> m_generatedExplanations;
  mutable QSet<QString> m_loadedDraftExplanations;
  // #1090：beforeCommit 只写入编辑缓冲，确认提交成功后再把 sidecar 标为已物化。
  QHash<QString, QStringList> m_pendingMaterializedUids;
  QHash<QString, QVariantMap> m_lastAutoExplanations;
};

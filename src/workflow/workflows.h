// 层：功能
#pragma once
// #558 扇出根二：ConstraintWorkflow 的三段式 job 族（LocalDirectionJob/
// GeostatJob/AnalysisContourJob/InterpretiveContourJob/ConstraintJob）外提
// 到 workflow/constraintjobs.h——InterpretiveContourJob 持 singlefactor::
// ConstraintLine 向量，是本头直连 algorithms 的唯一消费点（曾致 28-TU
// singlefactor/types.h 出闸边）。类内只留前置声明 + 指针/引用签名；
// 构造/检查 job 的 TU include constraintjobs.h。
#include "../domain/types.h"
#include "../metadata/layermanifest.h"
#include "../metadata/paleoprojectstore.h"
#include "../services/singlefactordef.h"
#include "constraintimport.h" // P5 W4：importConstraintBatch 的 ImportedConstraintRecord
#include "derivedassets.h" // PredictionJob 持 DerivedStaging（#277 三段式）
#include <QObject>
#include <QHash>
#include <QPointer>
#include <QString>
#include <QStringList>
#include <QVariantMap>
#include <QVector>
#include <functional>
#include <memory>

class QgisProcessingService;
class QgisLayerService;
class QgsVectorLayer;
class QgisEditingService;
class SelectionContext;
class PaleoOnnxService;
class ConstraintStore;
class ProjectDataFacade;
class DataCatalog;
class PaleoTask;
class PaleoTaskService;
struct ValidationIssue;
namespace paleo::jobs {
template <class JobT>
class JobRunner;
} // namespace paleo::jobs

struct WorkflowExecutionContext
{
  QPointer<QgisProcessingService> proc;
  QPointer<QgisLayerService> layers;
  QPointer<PaleoProjectStore> store;
  QPointer<DataCatalog> catalog;
  QString projectDir;
#if PALEO_HAVE_ORT
  QPointer<PaleoOnnxService> onnx;
#endif
};

class ConstraintWorkflow;
namespace paleo::workflow { class ClosureEditStack; struct FactorWorkPayload; }
class PredictionWorkflow;
class CompositionWorkflow;
class ValidationWorkflow;
using SingleFactorWorkflow = ConstraintWorkflow;
using TrendWorkflow = ConstraintWorkflow;
using SeismicWorkflow = PredictionWorkflow;

// workflow/ — thin orchestrators binding UI actions to services/algorithms.
// They never touch Qgs* directly beyond type names; heavy work runs via
// QgisProcessingService (temp-then-merge) and layer declaration via
// QgisLayerService.

// T26（wave3/derived-publish）：派生产物登记通道。三个写出产物的 workflow
// （预测/约束IDW/融合+相多边形）共享这一个绑定语义：catalog 必须是工程唯一
// 写实例，产物落 artifacts/derived/{asset}/{version}/ 并登记 DERIVED 版本。
// 未绑定 catalog 时这些写出路径拒绝执行（不再退回 QDir::temp()）。
void PaleoWorkflowBindDerivedCatalog(QObject *workflow, DataCatalog *catalog,
                                     const QString &projectDir);
DataCatalog *PaleoWorkflowDerivedCatalog(const QObject *workflow);
QString PaleoWorkflowDerivedProjectDir(const QObject *workflow);

// #481 P2-1：暂存/临时目录的删除语义收进 workflow 层——视图侧不得自带
// 无守卫 removeRecursively。守卫按「目录名本身」判定，不再对整条路径做
// 子串匹配（用户目录名撞 paleo-sf- 即整树误删）或空路径兜底（旧行为会
// 把当前目录递归删掉）。
// 单因素临时树：只删目录名以 paleo-sf- 开头的目录（fileInsideTree 为树内
// 任一文件/目录路径）。
void PaleoWorkflowDiscardFactorTempTree(const QString &fileInsideTree);
// 预测取消清理：只删目录名 == 该次 staging versionId 的版本目录。
// stagingVersionId 为空或目录名不匹配一律不动。
void PaleoWorkflowDiscardPredictionStagingDir(const QString &stagingVersionId,
                                              const QString &fileInsideDir);

// ①智能预测 — run a prediction algorithm for a horizon, declare result layer.
class PredictionWorkflow : public QObject
{
  Q_OBJECT
  public:
    explicit PredictionWorkflow(QgisProcessingService *proc, QgisLayerService *layers, QObject *parent = nullptr);

    // Binds the ONNX inference service. Each model under its root is exposed
    // as an "onnx:<model>" algorithm id routed through PaleoOnnxService
    // instead of the Processing registry (no-op hook when built without ORT).
    void setOnnxService(PaleoOnnxService *onnx);
    // Runnable algorithm ids: "paleo:*" from the Processing registry plus
    // "onnx:<model>" per PaleoOnnxService::availableModels().
    QStringList availableAlgorithms() const;

    // T26：预测产物的登记通道（见 PaleoWorkflowBindDerivedCatalog）。
    void setCatalog(DataCatalog *catalog, const QString &projectDir);

    bool runPrediction(const QString &horizon, const QString &algorithmId, const QVariantMap &params, QString *error = nullptr);

    // #277 三段式（仿约束页 prepare/compute/publish）：任务池装配下
    // prepare 必须在 catalog 所属线程（stage → addAsset 有线程闸），compute
    // 在 worker（Processing / ONNX 推理 + 栅格落盘，不碰 catalog/GUI 对象），
    // publish 回 GUI 线程（commitExternal → addVersion、图层声明、
    // predictionDone）。runPrediction = 三段同线程顺序执行，行为不变；
    // 失败时 prepare/publish 如实发 predictionFailed（compute 在 worker
    // 线程不发信号，错误经 job.error 交给调用侧上屏）。
    struct PredictionJob
    {
        quint64 projectGeneration = 0;
        bool prepared = false;
        bool ok = false;
        QString error;
        QString horizon;
        QString algorithmId;
        QVariantMap params;   // compute 用（Processing 路径已含 OUTPUT）
        // INPUT 冻结快照（prepare 在 GUI 线程提取）：compute 在 worker 用它自建
        // 独立层——主线程拥有的活 QgsMapLayer 不跨线程传（FC-001，
        // qgisprocessingservice.cpp 的成文契约；runFactorAlgorithm 同款范式）。
        QString inputUri;
          QVariantMap extraInputLayers;
        QString inputProvider;
        QString inputCrsWkt;
        bool inputIsRaster = true;
        // prepare 阶段登记（GUI 线程）：compute 只往 staging.absolutePath 写文件。
        DerivedStaging staging;
        QString sourceUri;    // commit 的 sourceUri
        QStringList parentVersionIds; // DERIVED 父版本（prepare 解析好，compute 不碰 catalog）
        QVariantMap commitExtra;      // commit 的 extra（onnx rows/cols 等）
        // publish 声明段（compute 填好路径，publish 声明 + 发信号）。
        QString outputPath;   // compute 实际写出的栅格（commitExternal 会拷进受管路径）
        QString layerId;
        QString layerGroup;
        QString layerTitle;
        QString modelSha256;
        QString executionEngine;
        // P4-W3/W4：prepare 冻结的模型身份（注册表钉 SHA；空 = 无 manifest
        // 开发降级——compute 仍把实测 SHA 写进 provenance，不伪造父对象）。
        // compute 用它做 runPinnedTensor + 实测 SHA 复验：注册表或活动模型
        // 切换不能让任务悄悄换模型。
        QString expectedModelSha256;
        // P4-W5：prepare 时该 layerId 现存声明的 source（展示目标快照）。
        // publish 据此识别「本任务运行期间展示目标已被另一有效运行更新」
        // ——那时拒绝覆盖声明，保留本次成果供查看。
        QString declaredSourceAtPrepare;
        // P4-W6：publish 实际提交成功的 catalog 版本 id（空 = 未提交）。
        // 调用方清理未提交暂存前必须先核对它（已提交事实不得被取消/切换
        // 清理误删）。
        QString committedVersionId;
        std::function<bool()> isCancelled;
#if PALEO_HAVE_ORT
        // ONNX 输入与网格几何（prepare 在 GUI 线程解析，compute 只做推理+写盘）。
        QVector<float> onnxInput;
        QVector<int64_t> onnxShape;
        QString onnxInputName;
        double onnxGt[6] = { 0.0, 12793.0 / 640.0, 0.0, 16406.0, 0.0, -16406.0 / 410.0 };
        QString onnxProjection;
        QString onnxSourcePath;
        bool onnxFromDecl = false;
#endif
    };
    bool preparePredictionJob(const QString &horizon, const QString &algorithmId,
                              const QVariantMap &params, PredictionJob *job, QString *error = nullptr);
    bool computePredictionJob(PredictionJob *job);
    // P4-W5/W6：非 const——publish 把可证明的提交事实（committedVersionId）
    // 写回 job，供重复回调幂等跳过与调用方清理守卫。
    bool publishPredictionJob(PredictionJob &job, QString *error = nullptr);

    DataCatalog *catalog() const;
    QString projectDir() const { return m_projectDir; }
    QgisProcessingService *processingService() const;
    QgisLayerService *layerService() const;
#if PALEO_HAVE_ORT
    PaleoOnnxService *onnxService() const;
#endif

  signals:
    void predictionDone(const QString &horizon, const QString &resultLayerId);
    void predictionFailed(const QString &horizon, const QString &error);

  private:
    QPointer<QgisProcessingService> m_proc;
    QPointer<QgisLayerService> m_layers;
#if PALEO_HAVE_ORT
    QPointer<PaleoOnnxService> m_onnx;
#endif
    QPointer<DataCatalog> m_catalog;
    QString m_projectDir;

    quint64 m_projectGeneration = 0;
    // m2/mapping-pages(A)：结果层 id 的稳定段（algorithmId 净化）——同一
    // horizon+algorithmId 重跑复用同一 layerId，manifest upsert 不新增重复行。
    static QString stableResultSuffix(const QString &algorithmId);
    // m2(A) 3b 置信度调查（2026-09-27）：PaleoOnnxService 只取模型首个输出
    // tensor（无第二输出/方差通道），paleo:* 五算法均为确定性单输出栅格——
    // 当前没有任何算法产出真实置信度，恒 false；此时不声明伴生层
    // confidence.<horizon>，不用常量假栅格冒充。真实置信度通道接入后在此
    // 按算法能力判定，runPrediction 会据此声明（group "02_Prediction"）。
    static bool confidenceCompanionAvailable(const QString &algorithmId);
};

// ②约束与单因素 — ingest drawn constraint geometries + run ConstraintIDW.
class ConstraintWorkflow : public QObject
{
  Q_OBJECT
  public:
    explicit ConstraintWorkflow(QgisProcessingService *proc, QgisLayerService *layers, QObject *parent = nullptr);
    ~ConstraintWorkflow() override;
    void setConstraintStore(ConstraintStore *store);
    void setStore(PaleoProjectStore *store);
    ConstraintStore *constraintStore() const;

    // T26：IDW 单因素栅格的登记通道（见 PaleoWorkflowBindDerivedCatalog）。
    void setCatalog(DataCatalog *catalog, const QString &projectDir);

    // ARCH-06：厚度评估行表/文案的 typed 镜像（原 paleo.thickness.* 动态
    // 属性暗道的替代）。MappingWorkflow 产出时写入；ConstraintPage 渲染
    // 时读出——面板只持有本 workflow，不持有 MappingWorkflow。
    void setThicknessSamples(const QVariantList &rows, const QString &message);
    QVariantList thicknessSampleRows() const { return m_thicknessRows; }
    QString thicknessSampleMessage() const { return m_thicknessMessage; }
    // DataService 井口与地震并集矩形；独立版本，不以参与井点包络代替工区。
    QString ensureProjectBoundary(QString *error = nullptr);

    // L-01：约束快照路径的 typed 镜像，替代 paleo.constraint.snapshot.*
    // 动态属性暗道（ARCH-02/06 家族）。MappingWorkbench 产出/还原快照时
    // 写入；各 factor 计算读出冻结约束源。空路径即无快照（等价旧属性
    // 缺省；setter 收到空路径即移除，镜像 setProperty(key, QVariant())）。
    void setConstraintSnapshotPath(const QString &horizon, const QString &path);
    QString constraintSnapshotPath(const QString &horizon) const
    { return m_constraintSnapshots.value(horizon); }
    void clearConstraintSnapshots();

    bool addConstraint(const QString &horizon, const QString &wkt, const QString &type, int faciesCode,
                       QString *error = nullptr, QString *constraintIdOut = nullptr,
                       const QVariantMap &lineParams = {});
    // P5 W4：批量导入。一批预验证（几何提交门/层位 subset/参数 JSON/活会话
    // 互斥）+ 一次编号扫描 + 一次存储事务（appendBatch 批内唯一 + 存量查重）
    // + 一次内存与几何视图同步——不逐条全量扫描。任何预验证或事务失败整批
    // 拒绝（不写任何行）；已提交后的呈现失败按「已保存、呈现未完成」如实
    // 返回（true + *error 警告），不回滚持久批。createdOut 回传本批新建 id。
    bool importConstraintBatch(const QString &horizon,
                               const QVector<paleo::ImportedConstraintRecord> &records,
                               QString *error = nullptr, QStringList *createdOut = nullptr);
    // 批量约束写入期间延迟约束通知；成功/失败都由所有者统一 flush，不屏蔽其他监听者。
    void beginBatchUpdate();
    void endBatchUpdate(bool flush = true);

    // PR457-closure 二轮（P0-2 可达性）：约束库 CRS 存储契约的 workflow 门面——
    // 视图层不直接依赖 io。state：0=无约束层/无库 1=legacy CRS-less（坐标按
    // 工程上下文假定）2=已登记 SRS；migrate 见 ConstraintStore::migrateLegacyCrs
    //（字节级备份 + 事务 + 提交后校验 + 失败还原，绝不自动调用）。
    int constraintLayerCrsState() const;
    bool migrateConstraintLayerCrs(QString *error = nullptr, QString *backupPath = nullptr);

    // PR457-closure 九：该层位最近一次已提取井点样本的计算域（井点包围盒
    // ±10%，与 paleo_constraint_idw 的网格 pad 同口径）。尚未提取时返回
    // 空 QRectF——调用方（约束页计划）据此保持「域未知」，不臆造域。
    QRectF lastFactorComputeDomain(const QString &horizon) const;

    // #742：绘制结果三态。SavedLayerFailed = 约束已落盘（可撤销），仅矢量图层
    // 加载失败——调用方按「已保存 + 警告」处理，不得当作未写入。
    enum class DrawResult { Failed, Saved, SavedLayerFailed };
    DrawResult drawConstraintResult(const QString &horizon, const QString &wkt, const QString &type,
                                    int faciesCode, QString *message = nullptr,
                                    QString *constraintIdOut = nullptr,
                                    const QVariantMap &lineParams = {});
    // #742：会话外绘制记入该撤销栈（undo = 删除该约束，redo = 原参数重画）；
    // 会话内绘制仍走图层原生撤销栈。栈由 MappingWorkbench 持有，可空。
    void setPropertyEditStack(paleo::workflow::ClosureEditStack *stack) { m_propertyEdits = stack; }
    // 完成绘制即写入工程矢量层；已有手动编辑会话时加入其原生撤销栈，会话外
    // 记入 setPropertyEditStack 的撤销栈。返回 true = 约束已落盘（图层加载
    // 失败时 *error 为警告文案，见 drawConstraintResult）。
    bool drawConstraint(const QString &horizon, const QString &wkt, const QString &type, int faciesCode,
                        QString *error = nullptr, QString *constraintIdOut = nullptr,
                        const QVariantMap &lineParams = {});
    using DrawSessionStarter = std::function<bool(const QString &horizon, QString *error)>;
    void setDrawSessionStarter(DrawSessionStarter starter) { m_drawSessionStarter = std::move(starter); }
    void setEditingService(QgisEditingService *editing);
    // 成图时自动保存当前层位的矢量修改；失败保留编辑缓冲，禁止使用旧约束。
    bool saveConstraintEdits(const QString &horizon, QString *error = nullptr);
    // P4：所有已声明约束层位的混合几何伴随视图按 store 重同步（会话保存/取消后自动调用）。
    void syncAllConstraintGeometryViews();
    // #742：约束几何类型按层位缓存（键 = GPKG 路径 + ConstraintStore::revision），
    // 任何 store 写入即失效。返回累计 WKT 全量解析次数（每次缓存未命中 +1），
    // 供回归测试证明重复 constraintSource/syncAll 不再重载重解析整层位。
    int constraintGeometryParseCount() const;
    void invalidateConstraintGeometryCache();
    // 把逐线语义和半径写进 params_json。重开后 loadConstraints 读回同一份。
    bool updateConstraintLine(const QString &id, const QVariantMap &lineParams, QString *error = nullptr);
    bool updateConstraintLines(const QStringList &ids, const QVariantMap &patch, QString *error = nullptr);
    // 语义切换（五种 Semantic 词表）：改写 type 列 + params_json.semantic，
    // 其余逐线参数原样保留。走 updateConstraintLine 同一持久化通道。
    bool switchConstraintSemantic(const QString &constraintId, const QString &semantic,
                                  QString *error = nullptr);
    // 删除约束行（store 落盘删除，不静默清几何）；页面与图层经
    // constraintRemoved 刷新。已实例化的 constraints.<horizon> 图层由壳侧重载。
    bool removeConstraint(const QString &constraintId, QString *error = nullptr);
    QVector<QVariantMap> loadConstraints(const QString &horizon = QString());
    // P3：params 携带完整分析上下文（unitSelection 等；UI 由 AnalysisBinding 转发）。
    // 引擎入口统一冻结稳定单元——工程已有方案时缺单元/伪造单元在数值前拒绝。
    bool runConstraintIDW(const QString &horizon, const QString &pointsLayerId, const QString &field,
                          double cellSize, QString *error = nullptr,
                          const QVariantMap &params = {});

    // ---- m2(B) 单因素图页（§10 词表驱动）----
    // 注册表项生成链：解析井点图层（原 runIdwRequested 壳里的 wells 查找逻辑
    // 挪到 workflow 侧，params 可携 pointsLayerId 覆盖）→ def.processingAlgId
    // 插值（约束线随行，同 runConstraintIDW）→ 色带样式落盘 styles/ →
    // declare "factor.<horizon>.<factorId>" 进 04_SingleFactor（同 id 幂等
    // upsert）。params：field/cellSize（缺省取注册表 defaultParams）+
    // pointsLayerId（可选）。
    // 真实井点字段 + 分层/解释岩性派生字段。提取产物为不可变 DERIVED 点层。
    bool maintainWellFactors(const QString &horizon, QString *error = nullptr);
    QVariantList wellFactorFields(const QString &horizon, QString *error = nullptr);
    bool extractWellFactors(const QString &horizon, const QString &factorId,
                            const QVariantMap &params, QString *error = nullptr,
                            QString *pointsLayerId = nullptr);
    bool startWellFactorExtraction(const QString &horizon, const QString &factorId,
                                   const QVariantMap &params, QString *error = nullptr);
    QString preparedWellFactorVersion(const QString &horizon, const QString &factorId,
                                      const QVariantMap &params) const;
    // 当前口径命中已保存的井点提取（新鲜或过期）时置好行/消息并返回 true，
    // 页面据此刷新逐井表；无命中返回 false，维持「尚未提取」态。
    // #811-2：恢复路径的可见失败（图层声明失败等）经 error 如实上报——旧实现
    // 把它吞成「没有已保存数据」，用户无从知道真正原因。
    bool restoreWellFactors(const QString &horizon, const QString &factorId,
                            const QVariantMap &params, QString *error = nullptr);
    // P3 任务G：成果版本来源/质控摘要 {summary, details}（只读血缘 extra）。
    static QVariantMap factorResultLineage(const QVariantMap &extra);
    QVariantList savedFactorResults(const QString &horizon, const QString &factorId,
                                   const QVariantMap &unitSelection = {}) const;
    QVariantList wellFactorRows() const { return m_wellFactorRows; }
    QString wellFactorMessage() const { return m_wellFactorMessage; }
    void setTaskService(PaleoTaskService *tasks) { m_factorTasks = tasks; }
    bool factorBusy() const;
    void cancelFactorTask();
    // #976：生产单因素作业的 compute 不拿 PaleoTask*——worker 只消费协作取消
    // 与阶段进度两个回调（形状与 JobRunner CancelFn/ProgressFn 相同）。任务对象的
    // 进度落账、会话闸与终态判定由编排框架统一负责，调用点不得自行转发。
    using FactorWorkCancelFn = std::function<bool()>;
    using FactorWorkProgressFn = std::function<void(double, const QString &)>;
    using FactorWorkComputeFn =
        std::function<QString(const FactorWorkCancelFn &, const FactorWorkProgressFn &)>;
    bool runFactorWork(const QString &title,
                       FactorWorkComputeFn compute,
                       std::function<bool(QString *)> publish,
                       std::function<void()> cleanup, QString *error,
                       const QString &algorithmId = QString());
    bool runFactorAlgorithm(
        const QString &horizon, const QString &engine,
        const QVariantMap &params,
        std::function<bool(const QVariantMap &, QString *)> publish,
        QString *error);
    bool generateFactor(const QString &horizon, const QString &factorId,
                        const QVariantMap &inputParams, QString *error = nullptr);

  private:
    paleo::workflow::ClosureEditStack *m_propertyEdits = nullptr; // #742，不持有
    // P5 W1/W2：约束修改上下文。用户入口按既有规则建立/复用原生编辑会话；
    // #742 闭包栈的 undo/redo 重放（ClosureReplay）绝不 ensureConstraintSession、
    // 不把补偿压进原生栈——同层位存在活会话或归属存储已切换时如实拒绝
    //（ClosureEditStack 失败条目原地保留），同一操作只有一份撤销历史。
    enum class ModifyOrigin { User, ClosureReplay };
    bool removeConstraintInternal(const QString &constraintId, QString *error, ModifyOrigin origin);
    bool addConstraintInternal(const QString &horizon, const QString &wkt, const QString &type,
                               int faciesCode, QString *error, QString *constraintIdOut,
                               const QVariantMap &lineParams, ModifyOrigin origin);
    bool closureGuard(const QString &storeKey, QString *error) const;
    bool closureUndoDraw(const QString &constraintId, const QString &storeKey);
    bool closureRedoDraw(QString *current, const QString &horizon, const QString &wkt,
                         const QString &type, int faciesCode, const QVariantMap &lineParams,
                         const QString &storeKey);
    // P5 W4：编号索引（store+revision 键控）。自写后记录 seen revision，自身
    // 写入不再触发重扫；revision 与记录不符（他人写入/会话持久化）才重扫一次。
    struct SequenceIndex { QString storeKey; quint64 revision = 0; int maxSeq = 0; bool seeded = false; };
    SequenceIndex m_seqIndex;
    int nextConstraintSeq(ConstraintStore *store);
    void noteSelfWrite(ConstraintStore *store);
    // P5 W4：新增行的几何类型直接并入同库缓存条目（revision 记为已知），
    // 单条绘制不再全量重读重解析；换库/首条不动缓存（lookup 按需定型）。
    void seedConstraintGeometry(ConstraintStore *store, const QString &horizon, const QString &wkt);
    bool addConstraintThroughSession(QgsVectorLayer *layer, ConstraintStore *store, const QString &horizon,
                                     const QString &id, const QString &wkt, const QString &storedType,
                                     int faciesCode, const QString &paramsJson, bool extended, QString *error);
    bool extractWellFactorsImpl(const QString &horizon, const QString &factorId,
                                const QVariantMap &requestedParams, QString *error, bool synchronous);
    bool prepareFactorInputs(const QString &horizon, const QString &factorId,
                             QVariantMap &params, QString *error);
    QPointer<QgsVectorLayer> m_wellFactorAttributeLayer;
    void watchWellFactorAttributes();
    QVariantMap m_preparedWellFactors;
    QVariantList m_wellFactorRows;
    QString m_wellFactorMessage;
    QVariantList m_thicknessRows;
    QString m_thicknessMessage;
    QHash<QString, QString> m_constraintSnapshots; // L-01：约束快照路径 typed 镜像
    int m_batchDepth = 0;
    QStringList m_pendingConstraintUpdates;
    QStringList m_pendingConstraintAdded;
    void notifyConstraintLineUpdated(const QString &constraintId);
    void notifyConstraintAdded(const QString &constraintId);
    // 主线6：strathick 的等厚引擎分派（paleo:paleo_isopach，INPUT_TOP/
    // INPUT_BASE 双构造面栅格）。params：topLayerId/baseLayerId（声明图层
    // id，必填）+ negativeToNodata（默认 true，倒置层序折 nodata）。
    bool generateIsopachFactor(const QString &horizon, const QString &factorId,
                               const SingleFactorDefinition &def, const QVariantMap &params,
                               QString *error = nullptr);

    // C5（wave/deepen-perf）：welldist 的距离变换引擎分派
    //（paleo:paleo_distance_transform，SingleFactorContracts 冻结契约）。无
    // FIELD（距离不需属性值）；约束图层随行（仅 break_line 参与绕障，算法侧
    // 按 type 分拣）；引擎未注册 → 显式拒绝（不静默降级 IDW）。
    bool generateDistanceFactor(const QString &horizon, const QString &factorId,
                                const SingleFactorDefinition &def, const QVariantMap &params,
                                QString *error = nullptr);

    // method=local_direction_idw。缺省 method 仍走旧 IDW，不进这里。
    bool generateLocalDirectionFactor(const QString &horizon, const QString &factorId,
                                      const SingleFactorDefinition &def, const QVariantMap &params,
                                      QString *error);

    // method=kriging / sgs（方向18 地质统计学方法包）。样本不足阈值时计算段
    // 自动降级 IDW 并在产物 extra 记 method_actual="idw"（诚实标注条款）。
    bool generateGeostatFactor(const QString &horizon, const QString &factorId,
                               const QString &method, const SingleFactorDefinition &def,
                               const QVariantMap &params, QString *error = nullptr);

    // method=surfer_idw：Surfer 式全局 IDW，断层绕行测地距离（faultpath 内核）。
    bool generateSurferIdwFactor(const QString &horizon, const QString &factorId,
                                 const SingleFactorDefinition &def, const QVariantMap &params,
                                 QString *error);

    // WS-C：method=structural_idw（上游 Drawing structural_idw 移植，
    // paleo:paleo_structural_idw）。boundaryLayerId 必填，cellSize 不需要；
    // 发布同 local_direction_idw 旁路约定，另复制 .structural.json 并把参与
    // 井点落成 samples.<层位>.<因素> 点图层。
    bool generateStructuralFactor(const QString &horizon, const QString &factorId,
                                  const SingleFactorDefinition &def, const QVariantMap &params,
                                  QString *error);

    // 三个单因素引擎共用的收尾：样式 best-effort 落盘 + factor 栅格声明 +
    // C4 资产关联补盖 + factorGenerated（声明失败不发成功信号）。
    bool declareFactorResult(QgisLayerService *layers, const QString &horizon,
                             const QString &factorId,
                             const SingleFactorDefinition &def, const QString &outPath,
                             const QString &projectDir, const QString &assetId,
                             QString *error);

  public:

    // 等值线（§12：GIS LineString 图层）。gdal:contour 在 C++ 嵌入运行时未注册
    // （Python provider），按 §32/§33 降级决议走 GDAL C API（FactorContourService，
    // gdal:contour 同一底层）→ 真 QgsVectorLayer 进 "04_SingleFactor/Contours"
    // 子组，layerId "contours.<horizon>.<factorId>"，幂等。
    bool generateContours(const QString &horizon, const QString &factorLayerId,
                          double interval, QString *error = nullptr,
                          const QString &contourMethod = QString());
    // 显式级别的分析场等值线。layerId 仍是 contours.<层位>.<因素>。
    bool generateContoursAtLevels(const QString &horizon, const QString &factorLayerId,
                                  const QVector<double> &levels, QString *error = nullptr);

    // 读已提交的分析栅格，另写制图工作场并声明 cartographic.<层位>.<因素>。
    // 不覆盖 factor.<层位>.<因素>，也不改分析场字节。
    // refuseUnresolved 为真且穿线数大于 0 时不提交、不声明。
    bool generateCartographicWork(const QString &horizon, const QString &factorLayerId,
                                  const QVector<double> &levels, QString *error = nullptr,
                                  bool refuseUnresolved = false, int *unresolvedOut = nullptr);

    // 从制图工作场提线。图层 cartographic.<层位>.<因素>.contours，名称「解释性等值线」。
    // 严格模式有未解决穿线时不发布工作场，也不发布线。
    bool generateInterpretiveContours(const QString &horizon, const QString &factorLayerId,
                                      const QVector<double> &levels, QString *error = nullptr,
                                      bool strict = true);

    // 本地方向：准备在界面线程，计算可在任务线程，发布回到 catalog 所属线程。
    // engineId 区分共享三段式的单因素引擎（paleo_local_direction_idw /
    // paleo_surfer_idw）。
    // ---- #558：三段式 job 族的完整定义见 constraintjobs.h（类外定义）----
    struct LocalDirectionJob;
    struct GeostatJob;
    struct AnalysisContourJob;
    struct InterpretiveContourJob;
    enum class ConstraintJobKind : int; // 不透明声明——定义在 constraintjobs.h
    struct ConstraintJob;

    bool prepareLocalDirectionJob(const QString &horizon, const QString &factorId,
                                  const QVariantMap &inputParams, LocalDirectionJob *job, QString *error = nullptr,
                                  const QString &engineId = QStringLiteral( "paleo:paleo_local_direction_idw" ));
    bool computeLocalDirectionJob(LocalDirectionJob *job, const std::function<bool()> &cancelled = {},
                                  const std::function<void(double)> &progress = {});
    static bool computeLocalDirectionJobWithService(
        QgisProcessingService *proc, LocalDirectionJob *job,
        const std::function<bool()> &cancelled,
        const std::function<void(double)> &progress);
    bool publishLocalDirectionJob(LocalDirectionJob &job, QString *error = nullptr);

    // 方向18 克里金/SGS：准备在界面线程（只解析 URI 与参数），计算可在任务
    // 线程（纯数值核 + GDAL 写临时目录），发布回到 catalog 所属线程。
    // method = "kriging" | "sgs"。params 词表：
    //   field/cellSize（同其他方法）
    //   variogramModel: spherical|exponential|gaussian（缺省 spherical）
    //   nugget/sill/range: 数值，range>0 且 sill>0 视为显式模型；否则自动拟合
    //   azimuth: 走向方位（度，从北顺时针）；<0 = 自动（全向拟合，各向同性）
    //   maxPoints: 克里金/SGS 邻域上限（缺省 16）
    //   realizations/seed: SGS 实现数（缺省 4）与种子（缺省 42）
    bool prepareGeostatJob(const QString &horizon, const QString &factorId, const QString &method,
                           const QVariantMap &inputParams, GeostatJob *job, QString *error = nullptr);
    bool computeGeostatJob(GeostatJob *job, const std::function<bool()> &cancelled = {},
                           const std::function<void(double)> &progress = {});
    static bool
    computeGeostatJobWithService(QgisProcessingService *proc, GeostatJob *job,
                                 const std::function<bool()> &cancelled,
                                 const std::function<void(double)> &progress);
    bool publishGeostatJob(GeostatJob &job, QString *error = nullptr);

    // 分析场等值线：准备在调用线程，GDAL 可在任务线程，发布回到 catalog 所属线程。
    // fixedLevels 为真时用 levels（空级别直接拒绝）；否则要求正间距。
    // structural（algorithm_id=paleo:paleo_structural_idw）走上游 field_contours
    // 提取：interval<=0 = 自动级别（对话框自适应规则），不降级到 GDAL 等值线。
    bool prepareAnalysisContourJob(const QString &horizon, const QString &factorLayerId,
                                   double interval, const QVector<double> &levels, bool fixedLevels,
                                   AnalysisContourJob *job, QString *error = nullptr,
                                   const QString &contourMethod = QString());
    static bool
    computeAnalysisContourJob(AnalysisContourJob *job,
                              const std::function<bool()> &cancelled = {});
    bool publishAnalysisContourJob(const AnalysisContourJob &job, QString *error = nullptr);

    // 解释性等值线：工作场与提线可在任务线程写临时文件，登记仍回调用线程。
    // 约束线在准备阶段解析。计算线程只读 constraintLines，不再打开图层。
    // strict 默认与 generateInterpretiveContours 相同，不改拒绝穿线的缺省。
    bool prepareInterpretiveContourJob(const QString &horizon, const QString &factorLayerId,
                                       const QVector<double> &levels, bool strict,
                                       InterpretiveContourJob *job, QString *error = nullptr);
    static bool
    computeInterpretiveContourJob(InterpretiveContourJob *job,
                                  const std::function<bool()> &cancelled = {});
    bool publishInterpretiveContourJob(const InterpretiveContourJob &job, QString *error = nullptr);

    // ---- 方向20：三组作业的统一异步面 ---------------------------------
    // 上面 9 个 prepare/compute/publish 是同一协议的三次重造（各自实现忙则
    // 互斥、取消接线、进度回包、临时产物清理、失败诚实）。它们一行未改——
    // 下面的统一面是**新增的等价入口**，把这三组接到 JobRunner 上。
    //
    // 三种 job 的字段并不相同（各自有各自的中间产物路径），故用 variant 容纳：
    // variant 索引即 Kind，compute 段据此分派，commit 段同理（variant 词表
    // #558 起收进 ConstraintJob::Variant——完整定义见 constraintjobs.h）。

    // 各自 job 的三段入口（owner 线程 / worker / owner 线程）。非静态：它们要
    // 访问 catalog、layers、projectStore。
    bool prepareConstraintJob(ConstraintJob &job, const QVariantMap &params,
                              QString *error = nullptr);
    bool computeConstraintJob(ConstraintJob &job, const std::function<bool()> &cancelled,
                              const std::function<void(double)> &progress = {});
    bool publishConstraintJob(ConstraintJob &job, QString *error = nullptr);
    // 未成功发布时的临时产物路径（框架 cleanup 钩子用）。
    static QStringList constraintJobTempPaths(const ConstraintJob &job);

    // owner 线程（catalog 所属线程）调用。runner 与本对象同线程。
    // 返回 nullptr 表示「忙则拒绝」或任务服务缺席——调用方据此走各自老路径。
    PaleoTask *startConstraintJob(paleo::jobs::JobRunner<ConstraintJob> &runner,
                                  ConstraintJob job, QObject *progressSink = nullptr);

    DataCatalog *catalog() const;
    QString projectDir() const { return m_projectDir; }
    QgisProcessingService *processingService() const;
    QgisLayerService *layerService() const;
    PaleoProjectStore *projectStore() const;

  signals:
    void constraintAdded(const QString &constraintId);
    void factorDone(const QString &horizon, const QString &resultLayerId);

    // ---- m2(B)：单因素页消费的新信号（factorDone 原语义不动）----
    void wellAttributesChanged();
    void wellAttributeTableRequested(const QString &layerId);
    void wellFactorsExtracted(const QString &horizon, const QString &factorId);
    void factorJobFailed(const QString &error);
    void factorJobCancelled();
    void factorJobStateChanged(bool running);
    void factorJobProgress(int percent, const QString &stage);
    void factorGenerated(const QString &horizon, const QString &factorId, const QString &layerId);
    void contoursGenerated(const QString &horizon, const QString &factorLayerId,
                           const QString &contourLayerId);
    void cartographicWorkGenerated(const QString &horizon, const QString &factorLayerId,
                                   const QString &layerId);
    void interpretiveContoursGenerated(const QString &horizon, const QString &factorLayerId,
                                       const QString &layerId);
    void constraintLineUpdated(const QString &constraintId);
    void constraintRemoved(const QString &constraintId);
    // P3/W6：受管成果已提交但权威证据（DS 绑定）未确认——携带精确版本与
    // 原因；完成判定不得把该状态当作全部成功。
    void factorEvidencePending(const QString &versionId, const QString &reason);

  public:
    // P3/W7：定向恢复/重试——按已持久化的 evidence_pending 工作清单补投影与
    // 绑定核验（幂等，按 catalog.<versionId> 绑定 id 去重），返回仍待确认数。
    int retryPendingFactorEvidence(QString *error = nullptr);

  private:
    void finalizeFactorEvidence(const QString &versionId, const QVariantMap &params);
    PaleoTaskService *m_factorTasks = nullptr;
    using FactorWorkRunner =
        paleo::jobs::JobRunner<paleo::workflow::FactorWorkPayload>;
    std::shared_ptr<FactorWorkRunner> m_factorRunner;
    QPointer<QgisProcessingService> m_proc;
    QPointer<QgisLayerService> m_layers;
    QPointer<PaleoProjectStore> m_projectStore;
    mutable std::unique_ptr<ConstraintStore> m_ownedConstraintStore;
    ConstraintStore *m_externalConstraintStore = nullptr;
    QPointer<DataCatalog> m_catalog;
    QString m_projectDir;
    QVector<QVariantMap> m_inMemoryConstraints;
    int m_inMemorySeq = 0;
    struct GeometryTypeCache;
    std::unique_ptr<GeometryTypeCache> m_geometryTypes;
    void invalidateConstraintGeometryCacheForLayer(const QString &qgisLayerId);
    bool canStartConstraintSession() const;
    bool ensureConstraintSession(const QString &horizon, QString *error);
    DrawSessionStarter m_drawSessionStarter;
    QPointer<QgisEditingService> m_editingService;
    // 发布代次。本地方向在准备入口加一；等值线与解释性等值线在校验通过后加一；
    // setStore 也加一。因子图层改指向新文件时，在 declare 之前加一。
    // 提交前对不上就丢掉这次临时文件，不声明图层。
    quint64 m_publishGeneration = 0;
};

// ③综合编图 — fuse declared single-factor rasters into composite facies layer.
class CompositionWorkflow : public QObject
{
  Q_OBJECT
  public:
    explicit CompositionWorkflow(QgisProcessingService *proc, QgisLayerService *layers, QObject *parent = nullptr);

    // T26：融合栅格与相多边形的登记通道（见 PaleoWorkflowBindDerivedCatalog）。
    void setCatalog(DataCatalog *catalog, const QString &projectDir);

    bool fuseFactors(const QString &horizon, const QStringList &factorLayerIds, QString *error = nullptr);

    // §36 — classified/fused raster → editable facies polygons.
    // Declares vector layer "facies.<horizon>" in group 05_PaleoMap.
    // params: MIN_AREA, SIMPLIFY, SNAP_TOLERANCE, ANGLE_TOLERANCE, CONSTRAINT_LAYER (layer id).
    // The raster declaration's horizon wins when it is set.
    bool deriveFaciesPolygons(const QString &horizon, const QString &rasterLayerId,
                              const QVariantMap &params = QVariantMap(), QString *error = nullptr);

    // facies-ux 1：同一转换的后台任务形态（任务中心可见、可取消、单飞）。
    // 未注入任务服务时同步跑（测试壳）。终态：成功 faciesPolygonsReady，
    // 失败/取消/过期 faciesPolygonsFailed。工程切换后完成的旧结果被丢弃。
    void setTaskService(PaleoTaskService *tasks);
    bool startDeriveFaciesPolygons(const QString &horizon, const QString &rasterLayerId,
                                   const QVariantMap &params = QVariantMap(),
                                   QString *error = nullptr);
    bool faciesPolygonsBusy() const;
    void cancelFaciesPolygons();

    // 三段式各段（纯数据快照；compute 不读成员、worker 安全）。
    struct FaciesPolygonJob
    {
      QString horizon, rasterLayerId, rasterUri, constraintUri, constraintProvider;
      QString projectDir, outputPath, layerId, error;
      QString rasterCrsWkt; // 声明层 CRS（数据源无 CRS 时 worker 侧补齐）
      QStringList parentPaths;
      QVariantMap algParams;
      bool constrained = false;
      DerivedAssetRegistrar registrar;
      DerivedStaging staging;
      // catalog 入库哨兵：publishArtifacts 成功即置位——cleanup 只删未入库
      // 的 staging（已入库文件删除即悬垂版本）。
      bool catalogPublished = false;
      QPointer<DataCatalog> catalog;
    };
    bool prepareFaciesPolygons(const QString &horizon, const QString &rasterLayerId,
                               const QVariantMap &params, FaciesPolygonJob *job,
                               QString *error = nullptr);
    static bool computeFaciesPolygons(FaciesPolygonJob &job, QgisProcessingService *proc,
                                      const std::function<bool()> &cancelled,
                                      const std::function<void(double)> &progress);
    bool commitFaciesPolygons(FaciesPolygonJob &job, QString *error = nullptr);

    // ---- m2(C)：相属性回写（编辑态页「相属性」区的落库侧）----
    // 页面拿不到选中要素 id——这里按图层当前选中集解析（无选中 → 拒绝）。
    // attrs 携 facies_code(int)/facies_type/comment/boundary_kind(词表)/
    // transition_width(double，图层地图单位——仅相变可携带)；写入走图层
    // edit buffer（beginEditCommand/changeAttributeValue/endEditCommand，
    // QGIS 4.2 命令组在 QgsMapLayer 上）；facies_type/comment/boundary_kind/
    // transition_width 字段缺则先补建。boundary_kind/transition_width 先过
    // 方向 39 相界类型编辑语义门禁（boundaryeditrules——整合接触切两侧/
    // 带域类型/开放端），任一要素被拒则整单失败回原因。变更留在编辑会话里
    //（随编辑条「保存」提交 / 取消回滚）——不在这里绕过单写者纪律直接 commit。
    bool saveFaciesAttributes(const QString &layerId, const QVariantMap &attrs,
                              QString *error = nullptr);

    // 方向 39：对相多边形层跑编图一致性 QA（复用方向 27 faciesqa 引擎——
    // 只接不重写）。从要素装配 units：regionId=fid、facies_code、环几何、
    // boundary_kind、transition_width；返回逐条核查项（QVariantMap：
    // name/reason/regionIds/metric/x/y），空列表 = 无项或层不可检（*error
    // 只在有真错误时置值）。检测器语义见 faciesqa.h（尖灭开放端豁免与
    // 端点落位、相变渐变范围、整合接触切两侧）。
    QVariantList runFaciesBoundaryQa(const QString &layerId, QString *error = nullptr);

    // m2(C)：把派生只读的相界 gpkg 备成可编辑工作副本并重指声明。
    // deriveFaciesPolygons 的产物按 T26 纪律 chmod 只读（catalog DERIVED
    // 版本不可变），而相界编辑需要可写面：源文件只读时复制到
    // <projectDir>/artifacts/layers/facies/<layerId>.gpkg（可写），manifest
    // 同 id 重指——只读原件留在 artifacts/derived 作 catalog provenance，
    // sha 不动。源本就可写或非文件源 → 原样返回 layerId；失败 → 空串 +
    // *error。重跑 derive 后再进编辑会用新派生文件重新铺工作副本。
    QString prepareFaciesForEditing(const QString &layerId, QString *error = nullptr);

    DataCatalog *catalog() const;
    QString projectDir() const { return m_projectDir; }
    QgisProcessingService *processingService() const;
    QgisLayerService *layerService() const;

  signals:
    void compositionDone(const QString &horizon, const QString &resultLayerId);
    void faciesPolygonsReady(const QString &horizon, const QString &layerId);
    void faciesPolygonsFailed(const QString &horizon, const QString &error);

  private:
    QPointer<QgisProcessingService> m_proc;
    QPointer<QgisLayerService> m_layers;
    QPointer<DataCatalog> m_catalog;
    QString m_projectDir;
    QPointer<PaleoTaskService> m_taskSvc;
    std::shared_ptr<paleo::jobs::JobRunner<FaciesPolygonJob>> m_polygonRunner;
};

// ④验证 — run cross-horizon validation rules; instantiate layers on demand.
class ValidationWorkflow : public QObject
{
  Q_OBJECT
  public:
    explicit ValidationWorkflow(QgisLayerService *layers, PaleoProjectStore *store, QObject *parent = nullptr);
    // Checks: duplicate horizon names, declared-layer source missing on disk,
    // busy-layer conflicts. Returns issue list (may be empty = clean).
    QList<ValidationIssue> validate();
    void setTaskService(PaleoTaskService *tasks) { m_tasks = tasks; }
    bool startValidation();
    QList<ValidationIssue> lastIssues() const { return m_lastIssues; }

    // wave/mapping-pipeline — 绑定读侧门面后，validate() 增加 D61 井上时间残差
    // 检查（TD 插值 vs 层位 DERIVED 栅格；见 mappingworkflow.h）。残差只评 D61。
    void setProjectData(ProjectDataFacade *projectData);
    // 残差起评阈值（ms）。默认 10.0（autoplan §5C：|r|<=10 通过，>10 成问题）。
    void setResidualThresholdMs(double thresholdMs);
    // 最近一次 validate() 的 D61 逐井残差行（验证页残差表数据源）。
    // 元素为 QVariantMap：well_id/well_name/status/residual_ms/reason/
    // threshold_ms/x/y/inline/time_ms/raster_ms。未跑过或无门面 → 空表。
    QVariantList lastResidualRows() const;

    QgisLayerService *layerService() const;
    PaleoProjectStore *projectStore() const;
    ProjectDataFacade *projectData() const;
    double residualThresholdMs() const { return m_residualThresholdMs; }

  signals:
    void validationDone(int issueCount);
    void validationFinished(bool completed);

  private:
    PaleoTaskService *m_tasks = nullptr;
    QPointer<PaleoTask> m_validationTask;
    QVector<LayerDeclaration> m_snapshotDeclarations;
    QList<ValidationIssue> m_snapshotIssues, m_lastIssues;
    std::function<bool()> m_cancelled;
    QPointer<QgisLayerService> m_layers;
    QPointer<PaleoProjectStore> m_store;
    QPointer<ProjectDataFacade> m_projectData;
    double m_residualThresholdMs = 10.0;
    QVariantList m_residualRows;
};

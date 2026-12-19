// 层：功能
#pragma once
#include "domain/paleoexport.h"
#include "../ai/chat/chatmessage.h"
#include "../ai/horizonsuggest.h"
#include "../ai/wellfaciesservice.h"
#include "../services/paleotaskservice.h"
#include "../services/wellfaciesinputplan.h"
#include "aiassistworkflow.h"
#include "chatresultstore.h"
#include <QJsonObject>
#include <QObject>
#include <QPointer>
#include <QString>
#include <QVector>
#include <functional>
#include <memory>
namespace paleo::query {class ProjectQueryCapability;}
namespace paleo::python {class RuntimeProvider;class TrustedReadinessProvider;class SandboxProvider;class PythonEnvironmentRegistry;}
namespace paleo::agent::mapdisplay {class Access;}
namespace paleo::agent::mapobs {class Access;}
namespace paleo::agent::navigation {class AgentNavigation;}
namespace paleo::agent::welldisplay {class AgentWellDisplay;}
namespace paleo::agent::seismicdisplay {class AgentSeismicDisplay;}
namespace paleo::agent::seismic3ddisplay {class AgentSeismic3DDisplay;}
namespace paleo::agent::wellsectiondisplay {class AgentWellSectionDisplay;}
namespace paleo::document {struct SourceRef;struct SourceRecord;struct TimeDepthCandidatePage;}

// workflow/ — 聊天领域工具执行器（方向61）。
//
// 把模型点名的 tool_calls（ChatToolCall）映射到既有执行面并异步执行：
//   · paleo.tile_classification_v2     → TileOperationService 三阶段操作
//   · paleo.tile_classification        → 显式注入的内部 legacy adapter
//   · paleo.horizon_tracking_suggestion→ AiAssistWorkflow::startSuggestion
//   · paleo.well_facies_prediction     → WellFaciesAgentRun（typed v2 引用）
//   · paleo.query_project              → runQuery（catalog 只读查询，方向77）
//   · paleo.asset_lineage              → runLineage（血缘只读服务，方向77）
//   · paleo.operation_*               → CapabilityRecovery 持久查询/恢复
//   · paleo.read_result               → 会话级不可变报告读取
//
// 分层站位：本类只编排（任务/HTTP + 世代号守卫），不画像素、不弹对话框。
// 数据上下文（层位名 / 网格取数 / 道窗取数 / 井曲线 / 工程目录）由装配根或
// 测试注入——未绑定时**如实报错**（错误结果回灌模型，不冒充成功）。
//
// 只读红线（方向77）：runQuery/runLineage 对 catalog 只触 const 查询面，
// 零 mutator、零 DerivedAsset 登记通道——工具执行前后 catalog 快照不变
// （测试断言口径）。同步查询也经 finishActive 统一异步回报（#281 纪律）。
//
// 执行语义（钉死）：
//   · 串行：一次只跑一个工具（FIFO）。lastProductStats 是 workflow 的单例
//     摘要面，并发跑两个 tile 分类会串台——串行是正确性约束，不是优化。
//   · cancel() 作废当前聊天订阅并请求任务取消。持久协调器仍记录已知提交/
//     远端完成事实；已提交成果保留，未发送的后续段停止，不能承诺零变化。
//   · 每帧必有终态：run() 的每个调用都会以 toolFinished 收尾（错误也是
//     结果——协议要求每个 tool_call_id 有应答），除非被 cancel 作废。
class DataCatalog;
struct AiToolSpec;
class PaleoOnnxService;
namespace paleo::capability { class CapabilityHost; }
namespace paleo {class TileOperationService;}

class PALEO_DOMAIN_MAPPING_WF_EXPORT AiChatToolRunner : public QObject {
  Q_OBJECT
public:
  struct TrackingInput {
    TraceWindowFetcher fetch;
    QJsonObject identity;
    std::function<QString()> ownerValidation;
  };
  using TrackingInputProvider = std::function<bool(const std::function<bool()> &cancelled,
      TrackingInput *out, QString *error)>;
  struct FrozenFaciesInput {
    paleo::wellfacies::InputJob job;
    std::function<QString()> ownerValidation;
  };
  using FrozenFaciesProvider = std::function<bool(const paleo::wellfacies::Request &,
      const WellFaciesModel &, FrozenFaciesInput &, QString &)>;

  struct Context {
    QString horizon;      // tile 产品归属层位（装配根按活动目标层位注入）
    AiAssistWorkflow::GridFetch gridFetch;   // tile 读域取数（含 halo）
    TraceWindowFetcher traceFetch;           // 层位建议道窗取数
    TrackingInputProvider trackingInput;     // Captured once per operation by the trusted owner.
    FrozenFaciesProvider frozenFaciesInput;
    std::function<std::optional<paleo::document::InterpretationContext>()> faciesContext;
    // 方向77：只读工程上下文（query/lineage 工具）——装配根在工程打开时
    // 注入；为空时两工具按调用如实报「须打开工程」。指针稳定性由装配根
    // 保证（importSvc 持有、open 原地重绑，不换实例）。
    DataCatalog *catalog = nullptr;
    QString documentId; // trusted host DocumentSession binding, required by typed queries
    // Pure data lookup owned by the same document/epoch; never accepts tool paths.
    std::function<paleo::document::SourceRecord(const paleo::document::SourceRef &)> sourceResolver;
    std::function<paleo::document::SourceRecord(const QString &versionId)> versionSourceResolver;
    // L1：owner 线程只读有界 TimeDepth 候选页（无写操作、不读取曲线或点阵）。
    std::function<paleo::document::TimeDepthCandidatePage(const QString &, qlonglong, const QString &, int, int, int)>
        syntheticTdCandidates;
    QPointer<paleo::capability::CapabilityHost> capabilityHost;
    bool requireCapabilityHost = false;
    QPointer<PaleoOnnxService> onnx;
    QPointer<paleo::TileOperationService> tileOperations;
    std::function<QString(const QString &, const QJsonObject &, bool)> runtimeReadiness;
    std::shared_ptr<paleo::python::RuntimeProvider> pythonRuntime;
    std::shared_ptr<paleo::python::TrustedReadinessProvider> pythonTrusted;
    std::shared_ptr<paleo::python::SandboxProvider> pythonSandbox;
    quint64 documentEpoch = 0;
    QString projectDir;   // 工程根（出参 project_dir 引用基准）
  };

  explicit AiChatToolRunner(QObject *parent = nullptr);
  ~AiChatToolRunner() override;

  void setWorkflow(AiAssistWorkflow *workflow);
  // 测井相服务为本类私有实例；配置显式注入（app: WellFaciesConfig::load()，
  // 测试：loopback 假端点）——不隐藏读盘。
  void setFaciesConfig(const WellFaciesConfig &config);
  bool externalTransferConfigured() const;
  bool pythonExecutionAllowed() const;
  std::shared_ptr<paleo::python::RuntimeProvider> pythonRuntime() const;
  std::shared_ptr<paleo::python::TrustedReadinessProvider> pythonTrusted() const;
  std::shared_ptr<paleo::python::SandboxProvider> pythonSandbox() const;
  std::shared_ptr<paleo::python::PythonEnvironmentRegistry> pythonEnvironments() const { return m_pythonEnvironments; }
  // Host assembly installs one stable directory; later changes use its mutators.
  void setPythonEnvironments(std::shared_ptr<paleo::python::PythonEnvironmentRegistry> registry);
  void setContext(const Context &context);
  void setTaskService(PaleoTaskService *service);
  // I3：宿主注入的地图显示访问（生产实现 qgis/agentmapdisplayadapter，
  // 组装根安装）。owner 守卫寿命；接入/撤除算绑定变化（作废在途资格）。
  void setMapDisplay(paleo::agent::mapdisplay::Access *access, QObject *owner);
  // J2：宿主注入的受管地图只读观测访问（生产实现 qgis/agentmapobservationadapter，
  // 组装根安装）。owner 守卫寿命；接入/撤除算绑定变化（作废在途资格）。
  void setMapObservation(paleo::agent::mapobs::Access *access, QObject *owner);
  // I4：宿主注入的语义导航编排（生产实现 workflow/agentnavigation，组装根
  // 安装）。owner 守卫寿命；接入/撤除算绑定变化（作废在途资格）。
  void setNavigation(paleo::agent::navigation::AgentNavigation *navigation, QObject *owner);
  // K2：宿主注入的井曲线视图显示编排（生产实现 workflow/agentwelldisplay，组装
  // 根安装）。owner 守卫寿命；接入/撤除算绑定变化（作废在途资格）。
  void setWellDisplay(paleo::agent::welldisplay::AgentWellDisplay *display, QObject *owner);
  // L2：宿主注入的地震剖面显示编排（生产实现 workflow/agentseismicdisplay，组装
  // 根安装）。owner 守卫寿命；接入/撤除算绑定变化（作废在途资格）。
  void setSeismicDisplay(paleo::agent::seismicdisplay::AgentSeismicDisplay *display, QObject *owner);
  // M3：宿主注入的工具声明选择协调器（通常为 AiChatController）。
  // listing=true 时只检 handler 与 owner 存活；executionGate（可选）仅在
  // listing=false / 实际执行时复核活动回合与上下文绑定。
  using SelectionHandler = std::function<bool(const ChatToolCall &call, const QJsonObject &args,
                                              QJsonObject *payload, QString *error)>;
  void setToolSelectionHandler(SelectionHandler handler, QObject *owner,
                               std::function<QString()> executionGate = {});
  // M5：宿主注入的已加载主三维场景显示编排（组装根安装）；owner 守卫寿命。
  void setSeismic3DDisplay(paleo::agent::seismic3ddisplay::AgentSeismic3DDisplay *display, QObject *owner);
  // M2：宿主注入的主连井图件显示与检查编排（生产实现 workflow/agentwellsectiondisplay，
  // 组装根安装）。owner 守卫寿命；接入/撤除算绑定变化（作废在途资格）。
  void setWellSectionDisplay(paleo::agent::wellsectiondisplay::AgentWellSectionDisplay *display, QObject *owner);
  void setResultSession(const QString &session);
  QJsonObject modelResult(const ChatToolCall &call, const QString &rawJson,
                         bool ok, int maxBytes);
  // H7：丢弃尚未最终化的读页交付记录（迟到/重复完成帧不再兑现旧页）。
  void discardDeliveredReadResult(const QString &callId);
  PaleoTaskService *taskService() const { return m_taskService; }
  QJsonObject hostContextIdentity() const; // Host-only, path-free generation binding.

  bool busy() const { return m_active || !m_queue.isEmpty(); }
  struct ToolReadiness { bool ready=false; QString code; unsigned effects=0; };
  ToolReadiness readiness(const QString &name,const QJsonObject &args={},bool listing=false) const;
  QVector<AiToolSpec> availableTools() const;
  QString wellFaciesReadiness(const QJsonObject &args={},bool forListing=false) const;

  // 方向77：工程摘要段（井数/层位数/资产计数一行式，≤300 字符）——
  // 装配根绑定/重绑时算好交给 AiChatController::setProjectBrief 作 system
  // prompt 常驻轻注入。无工程时返回「未打开」的如实一句话。
  static QString projectBrief(const DataCatalog *catalog,
                              const QString &projectDir);

  // 入队执行（异步）。同帧重复 id 由调用方（controller）保证不出现。
  void run(const ChatToolCall &call);
  // H7：带宿主本次调用的最终回包字节配额（<=0 = 未知，沿用请求预算）。
  // 配额随 QueuedCall 与 contextGeneration/taskSession 同寿命，读取端不得
  // 读取 args/历史来推导它。旧 run(call) 等价 quota=0。
  void run(const ChatToolCall &call, int quotaBytes);
  // 作废在途与排队（见类注释「取消 = 作废」）。
  void cancel();
  void interrupt(); // Host/session invalidation preserves resumable operation intent.

signals:
  void toolStarted(const ChatToolCall &call);
  // ok=true：resultJson 为结果摘要（JSON object）；ok=false：resultJson 为
  // {"error": ...}（诚实错误，回灌模型由其决定如何向用户解释）。
  // 一律异步 emit（#281）：绝不从 run() 的调用栈同步回报——同步失败分支
  // （实参非法/未路由/上下文未绑定）与异步执行同一语义，都经事件循环派发。
  void toolFinished(const ChatToolCall &call, bool ok,
                    const QString &resultJson);

private:
  void stopCurrentRound(bool explicitRequest);
  void startNext();
  void finishActive(bool ok, const QJsonObject &payload);
  void runCapability(const QString &title, const QJsonObject &args);
  void runPersistentOperation(const QJsonObject &args);
  // H5：计划提案纯预检（decode + validatePlan，返回有界 paleo.plan-preview.v1
  // 契约；不 prepare/start/accept，不读模型路径）。
  void runPlanPreview(const QJsonObject &args);
  // I5：能力目录只读检查（list/describe/check；纯注册表投影+纯验证器，
  // 零业务副作用，宿主上下文仅在绑定时做策略快照）。
  void runCapabilityInspection(const QJsonObject &args);
  // M3：下一回合工具声明切换（replace/add/remove；仅规划与检查点暂存）。
  void runToolSelection(const ChatToolCall &call, const QJsonObject &args);
  // H4：只读发现（paleo.operation_list）——不走 operation_id 必填分支；
  // 快照/游标状态在 Recovery 侧发现服务内，runner 只持任务句柄。
  void runOperationList(const QString &callerScope, const QJsonObject &args);
  // I3：地图显示原子（paleo.map_layer* 精确五名）——宿主效果门复核 +
  // 受管显示访问委托（实现：aichattoolrunner_display.cpp）。
  void runMapDisplayTool(const QString &name, const QJsonObject &args);
  // J2：受管地图观测原子（精确四名）——宿主效果门（Read）复核 +
  // 受管观测访问委托（实现：aichattoolrunner_observation.cpp）。
  void runMapObservationTool(const QString &name, const QJsonObject &args);
  // I4：语义导航原子（六个精确名）——宿主效果门（Read）复核 + 编排委托
  //（实现：aichattoolrunner_navigation.cpp）。
  void runNavigationTool(const QString &name, const QJsonObject &args);
  // K2：井曲线视图显示原子（精确七名）——宿主效果门（查询 Read / 显示修改
  // Read|Presentation）复核 + 编排委托（实现：aichattoolrunner_welldisplay.cpp）。
  void runWellDisplayTool(const QString &name, const QJsonObject &args);
  // L2：地震剖面导航与显示原子（精确七名）——宿主效果门（查询 Read / 显示修改
  // Read|Presentation）复核 + 编排委托（实现：aichattoolrunner_seismicdisplay.cpp）。
  void runSeismicDisplayTool(const QString &name, const QJsonObject &args);
  // M5：已加载主三维场景显示与缓存检查（精确八名）——宿主效果门与 typed adapter 委托。
  void runSeismic3DDisplayTool(const QString &name, const QJsonObject &args);
  // M2：已加载连井图件显示与结构化检查原子（精确八名）——宿主效果门（查询 Read /
  // 显示修改 Read|Presentation）复核 + 编排委托（实现：aichattoolrunner_wellsectiondisplay.cpp）。
  void runWellSectionDisplayTool(const QString &name, const QJsonObject &args);
  // J1：原生测井岩石物理曲线原子（compute，精确名）——宿主 prepare→start 的能力链
  // 与回包冻结事实；typed 读取（Read，精确名）——记录准入 + 认证分页 + 有界行页
  //（实现：aichattoolrunner_petrophys.cpp）。
  void runPetrophysCurveTool(const QJsonObject &args);
  void runPetrophysCurveRead(const QJsonObject &args);
  // K1：受管单道相对阻抗反演原子（inputs 发现 / compute 三阶段 / typed 读取）。
  void runTraceInversionInputs(const QJsonObject &args);
  void runTraceRelativeInversion(const QJsonObject &args);
  void runTraceInversionRead(const QJsonObject &args);
  // L1：受管井曲线合成地震记录原子（inputs 发现 / compute 三阶段 / typed 读取）。
  void runSyntheticInputs(const QJsonObject &args);
  void runSyntheticTrace(const QJsonObject &args);
  void runSyntheticTraceRead(const QJsonObject &args);
  // M4：受管测井曲线受限表达式计算原子（compute 三阶段 / typed 只读分页）。
  void runCurveExpressionTool(const QJsonObject &args);
  void runCurveExpressionRead(const QJsonObject &args);
  // M1：受管多曲线原生聚类模型原子（compute 三阶段 / typed 读取）。
  void runWellCluster(const QJsonObject &args);
  void runWellClusterRead(const QJsonObject &args);
  void runTileV2(const QJsonObject &args);
  void runTile(const ChatToolCall &call, const QJsonObject &args);
  void runHorizon(const ChatToolCall &call, const QJsonObject &args);
  void runFacies(const QJsonObject &args);
  void runFaciesModels(const QJsonObject &args);
  void runFaciesInputs(const QJsonObject &args);
  void runLocalModels(const QJsonObject &args);
  void runPythonEnvironment();
  // 方向77：同步只读查询（内存表直读，无任务池）；仍经 finishActive 异步
  // 回报（#281 统一语义）。
  void runQuery(const ChatToolCall &call, const QJsonObject &args);
  void runLineage(const ChatToolCall &call, const QJsonObject &args);
  QJsonObject errorPayload(const QString &message) const;
  void invalidateContext();
  void rebindQueryScope();
  quint64 taskSession() const;
  bool activeContextIsCurrent() const;
  void refreshResultScope();
  ToolReadiness readinessForSpec(const AiToolSpec &spec, const QJsonObject &args, bool listing) const;

  struct QueuedCall {
    ChatToolCall call;
    quint64 contextGeneration;
    quint64 taskSession;
    quint64 faciesEpoch;
    int quotaBytes = 0; // H7：派发时冻结的最终回包字节配额（0 = 未知）
  };

  ToolReadiness readinessForSpecInContext(const AiToolSpec &spec, const QJsonObject &args,
                                          bool listing, const Context &context,
                                          quint64 bindingRevision) const;

  AiAssistWorkflow *m_workflow = nullptr;
  Context m_context;
  std::shared_ptr<paleo::python::PythonEnvironmentRegistry> m_pythonEnvironments;
  QPointer<PaleoTaskService> m_taskService;
  WellFaciesService *m_facies = nullptr; // 私有（本类拥有）
  std::unique_ptr<paleo::query::ProjectQueryCapability> m_query;
  QString m_querySessionId;
  WellFaciesConfig m_faciesConfig;       // 注入快照（预检端点/密钥齐不齐）
  QVector<QueuedCall> m_queue;
  ChatToolCall m_activeCall;
  QPointer<PaleoTask> m_activeTask;
  bool m_active = false;
  bool m_activeIsFacies = false;
  quint64 m_faciesEpoch=0,m_activeFaciesEpoch=0;
  int m_generation = 0; // cancel()/析构 ++：作废迟到回调
  int m_explicitCancelGeneration = -1;
  quint64 m_contextGeneration = 0;
  quint64 m_bindingRevision = 0; // Detects reentrant replacement of same-shaped callbacks.
  quint64 m_activeContextGeneration = 0;
  quint64 m_activeTaskSession = 0;
  paleo::chat::ChatResultStore m_results;
  QString m_resultSession;
  quint64 m_resultEpoch = 0;
  quint64 m_resultTaskSession = 0;
  // H7：当前调用的冻结配额；read_result 成功页的配额单槽记录，供
  // modelResult 复核一次（单调用存活、完成即清，不累积成第二套缓存）。
  int m_activeQuotaBytes = 0;
  QString m_deliveredReadCallId;
  int m_deliveredReadQuota = 0;
  // I3：显示访问（非拥有；owner QPointer 守卫，供给变化随 bindingRevision
  // 作废资格）。
  paleo::agent::mapdisplay::Access *m_mapDisplay = nullptr;
  QPointer<QObject> m_mapDisplayOwner;
  // J2：地图观测访问（非拥有；owner QPointer 守卫，供给变化随 bindingRevision
  // 作废资格）。
  paleo::agent::mapobs::Access *m_mapObservation = nullptr;
  QPointer<QObject> m_mapObservationOwner;
  bool m_activeIsMapObservation = false;
  // I4：语义导航编排（非拥有；owner QPointer 守卫，供给变化随 bindingRevision
  // 作废资格）。
  paleo::agent::navigation::AgentNavigation *m_navigation = nullptr;
  QPointer<QObject> m_navigationOwner;
  // K2：井曲线视图显示编排（非拥有；owner QPointer 守卫，供给变化随
  // bindingRevision 作废资格）。
  paleo::agent::welldisplay::AgentWellDisplay *m_wellDisplay = nullptr;
  QPointer<QObject> m_wellDisplayOwner;
  // L2：地震剖面显示编排（非拥有；owner QPointer 守卫，供给变化随
  // bindingRevision 作废资格）。
  paleo::agent::seismicdisplay::AgentSeismicDisplay *m_seismicDisplay = nullptr;
  QPointer<QObject> m_seismicDisplayOwner;
  // M3：工具声明选择协调器（非拥有；owner QPointer 守卫，不绕过宿主回合绑定）。
  SelectionHandler m_selectionHandler;
  QPointer<QObject> m_selectionOwner;
  std::function<QString()> m_selectionExecutionGate;
  paleo::agent::seismic3ddisplay::AgentSeismic3DDisplay *m_seismic3DDisplay = nullptr;
  QPointer<QObject> m_seismic3DDisplayOwner;
  // M2：连井图件显示与检查编排（非拥有；owner QPointer 守卫，供给变化随
  // bindingRevision 作废资格）。
  paleo::agent::wellsectiondisplay::AgentWellSectionDisplay *m_wellSectionDisplay = nullptr;
  QPointer<QObject> m_wellSectionDisplayOwner;
};

// 装配/测试侧的简称（Context 语义上独立于 runner 实例存在）。
using AiChatToolContext = AiChatToolRunner::Context;

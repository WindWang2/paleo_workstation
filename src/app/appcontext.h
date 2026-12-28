// 层：组装根
#pragma once
#include "domain/paleoexport.h"
#include <QObject>
#include <QString>
#include <functional>
#include <memory>
#include <qgsrectangle.h>

// app/ — AppContext wires the service graph together (composition root).
// Construct once in main(); owns all services; PaleoMainWindow receives them.
#include "metadata/faultsetstore.h"
#include "metadata/wellsitingstore.h"
#include "metadata/wellsectionstore.h"
class ProjectDirLock;
class ProjectLayerRefreshWorkflow;
class PreviewDocService;
namespace seismic { class SeismicTaskService; }
struct AppProjectOpenData;
class DataCatalog;
class QgisRuntime;
class QgisCanvasController;
class QgisProjectService;
class QgisLayerService;
class QgisLayerProfileService;
class QgisLayerOrganizer;
class SpatialCompanionLayerRegistry;
class QgisProcessingService;
class QgisEditingService;
class QgisSnappingService;
class QgisTopologyGuard;
class QgisStyleService;
class ToolAvailabilityService;
class ErrorHub;
class AiChatController;
class PaleoOnnxService;
class RemotePredictionRouter;
class AiAssistWorkflow;
class SelectionContext;
class DepthConversionWorkflow;
class PropertyModelWorkflow;
class SeismicMapLink;
class WellMapLink;
class PaleoProjectStore;
class LayerManifest;
class DataImportService;
class QgisLayoutService;
class PredictionWorkflow;
class ConstraintWorkflow;
class RealizationWorkflow;
class StratigraphyWorkflow;
class FolderImportWorkflow;
class ProjectOpenWorkflow;
class ProjectSetupWorkflow;
class WellSectionWorkflow;
class DataGraphWorkflow;
class DerivationWorkflow;
class FaciesMappingWorkflow;
class CompositionWorkflow;
class ValidationWorkflow;
class PythonEnvService;
class MamclTool;
namespace paleo::fault {
class FaultInterpretationController;
}
class ProjectDataFacade;
class StorageGovernanceController;
class MappingWorkflow;
class MappingWorkbench;
class EvidenceInteraction;
class MapVersionStore;
class MapVersionController;
class PaleoTaskService;
namespace paleo::document {class DocumentSession;}
namespace paleo::capability {class CapabilityHost;}
namespace paleo::petrophys {class PetroPhysTaskService;}

class PALEO_SHELL_EXPORT AppContext : public QObject
{
  Q_OBJECT
  public:
    explicit AppContext(const QString &qgisPrefix, QObject *parent = nullptr,
                        const std::function<void()> &applicationCreated = {});
    ~AppContext() override;
    bool ready() const { return m_ready; }

    QgisProjectService *projectSvc() const { return m_projectSvc; }
    QgisLayerService *layerSvc() const { return m_layerSvc; }
    // #973 layerprofile 批：页面图层档案服务归组装根持有；主窗只注入并接视图端模型/信号。
    QgisLayerProfileService *layerProfileSvc() const { return m_layerProfileSvc; }
    SpatialCompanionLayerRegistry *companionRegistry() const { return m_companionRegistry; }
    QgisCanvasController *canvasCtl() const { return m_canvasCtl; }
    QgisProcessingService *processingSvc() const { return m_procSvc; }
    QgisEditingService *editingSvc() const { return m_editSvc; }
    QgisSnappingService *snappingSvc() const { return m_snappingSvc; }
    QgisTopologyGuard *topologyGuard() const { return m_topologyGuard; }
    QgisStyleService *styleSvc() const { return m_styleSvc; }
    ToolAvailabilityService *toolSvc() const { return m_toolSvc; }
    // 方向64：统一错误通道（构造即 installGlobal，析构自动摘除）。
    ErrorHub *errorHub() const { return m_errorHub; }
    // ONNX 推理服务（PALEO_HAVE_ORT 构建下恒实例化并绑到 predictionWf；
    // 运行库/模型缺失由服务自身如实报告，!ORT 构建恒为 nullptr）。
    PaleoOnnxService *onnxSvc() const { return m_onnxSvc; }
    // 方向51：远端预测路由（装配根注入 MappingWorkbench 的那个实例）。
    // 恒非空——端点未配置时它不带传输，收到请求如实失败；UI 显示
    // predictionStatusHint()（「远端预测未配置，走本地引擎」）。
    RemotePredictionRouter *remotePredictRouter() const {
      return m_remotePredict;
    }
    QString remotePredictStatusHint() const { return m_remotePredictHint; }
    // 方向51：AI 地质对话助手编排（会话/流式/工具分发）；未配置密钥时呈禁用态。
    AiChatController *aiChat() const { return m_aiChat; }
    // 方向68：Python 脚本面编排（脚本运行/协议/历史/REPL 会话转发）。
    class ScriptRunnerService *scriptRunner() const { return m_scriptRunner; }
  class PythonReplSession *pythonRepl() const { return m_pythonRepl; }
    // AI 辅助编排（tile 分类产品 + 追踪建议裁决）；无 ORT 构建下为 null。
    AiAssistWorkflow *aiAssistWorkflow() const { return m_aiAssistWf; }
    SelectionContext *selection() const { return m_selection; }
    SeismicMapLink *seismicLink() const { return m_seismicLink; }
    // 井—地图联动（§31，预览壳重排接入）：画布拾取 ⇄ SelectionContext；
    // wells 图层在项目打开后由 catalog 井点生成。
    WellMapLink *wellLink() const { return m_wellLink; }
    PaleoProjectStore *store() const { return m_store; }
    LayerManifest *manifest() const { return m_manifest; }
    DataImportService *importSvc() const { return m_import; }
    QgisLayoutService *layoutSvc() const { return m_layoutSvc; }
    PredictionWorkflow *predictionWf() const { return m_predictionWf; }
    ConstraintWorkflow *constraintWf() const { return m_constraintWf; }
    CompositionWorkflow *compositionWf() const { return m_compositionWf; }
    ValidationWorkflow *validationWf() const { return m_validationWf; }
    // 方向34：井网辅助（覆盖诊断/候选/方案/planned 计划井）。
    class WellSitingWorkflow *wellsitingWf() const { return m_wellsitingWf; }
    // #973 批2：层位网格化/面运算共享编排归组装根——主窗经注入取用，
    // 不再在视图层 objectName+findChild 寻址自建。workflow 无逐次运行态
    //（catalog/工程目录/屏障源逐命令重设），全窗共用一只即 #481 P3-9 的
    // 复用语义；catalog 绑定在使用点现设，随工程切换自适应。
    class SurfaceGriddingWorkflow *griddingWf() const { return m_griddingWf; }
    // #973 批3：临时配准编排归组装根——主窗经注入取用，不再在视图层懒构造
    // 隐式自建。构造函数零副作用（只存 importSvc/layerSvc 指针），配准计数
    // 单向锁存语义与实例生命周期无关（旧路径同是建一次永存），提前到组装根
    // 构造行为守恒。
    class RegistrationWorkflow *registrationWf() const { return m_registrationWf; }
    // #973 批4：realization 集合统计/差值编排归组装根——旧路径在首次接线
    // 面板时构造一次并永存，不是逐次运行对象；构造不读盘不触 catalog，
    // catalog/projectDir 仍随工程打开重绑，提前持有行为守恒。
    RealizationWorkflow *realizationWf() const { return m_realizationWf; }
    // #973 stratigraphy 批：地层对比编排归组装根——主窗构造时显式注入，
    // 不再在视图 dock 组装段自建。旧路径同样是窗口期单例，提前持有行为守恒。
    StratigraphyWorkflow *stratigraphyWf() const { return m_stratigraphyWf; }
    // #973 project-open 批：工程打开/文件夹导入编排归组装根——主窗经注入取用，
    // 不再在首次使用点隐式自建。两对象构造均不读盘，工程上下文仍随信号重绑。
    FolderImportWorkflow *folderImportWf() const { return m_folderImportWf; }
    ProjectOpenWorkflow *projectOpenWf() const { return m_projectOpenWf; }
    // #973 projectsetup 批：新建/补充工程资料是逐次操作对象；组装根工厂统一装配依赖与导入服务。
    ProjectSetupWorkflow *createProjectSetupWorkflow(QObject *parent) const;
    // #973 wellsection 批：主连井剖面逐面板对象同走组装根工厂；共享任务/地震服务在工厂装配。
    WellSectionWorkflow *createWellSectionWorkflow(DataCatalog *catalog, QObject *parent) const;
    // #973 datagraph 批：资料图谱编排归组装根——生产壳只有一个 DataGraphPage，
    // catalog/taskSvc 仍按当前预览门面在使用点注入，提前持有行为守恒。
    DataGraphWorkflow *dataGraphWf() const { return m_dataGraphWf; }
    // #973 derivation 批：实体血缘查询编排同归组装根；catalog/taskSvc 仍逐次请求注入。
    DerivationWorkflow *derivationWf() const { return m_derivationWf; }
    // #973 MAMCL 批：外部 Python 环境底座与 MAMCL 编排归组装根——主窗经注入取用，
    // 不再在预测页接线内隐式自建。旧路径同样是一次创建并随窗口永存，提前持有行为守恒。
    PythonEnvService *pythonEnvSvc() const { return m_pythonEnvSvc; }
    MamclTool *mamclTool() const { return m_mamclTool; }

    // wave/mapping-pipeline 阶段C+E：读侧门面 / D61 编图链 / 版本状态机。
    ProjectDataFacade *projectData() const { return m_projectData; }
    MappingWorkbench *mappingWorkbench() const { return m_mappingWorkbench; }
    EvidenceInteraction *evidenceInteraction() const { return m_evidenceInteraction; }
    MappingWorkflow *mappingWf() const { return m_mappingWf; }
    DepthConversionWorkflow *depthConversionWf() const { return m_depthWf; }
    PropertyModelWorkflow *propertyModelWf() const { return m_propModelWf; }
    // goal/facies-automapping：沉积相自动编图辅助链（优势相→相界→合成→QA→草稿）。
    FaciesMappingWorkflow *faciesMappingWf() const { return m_faciesMappingWf; }
    MapVersionStore *versionStore() const { return m_versionStore; }
    MapVersionController *versionCtl() const { return m_versionCtl; }

    // goal/fault-interpretation：断层解释编排器（FaultSet 模型 + 撤销栈 +
    // SelectionContext 联动 + 切割镜像层）。存储随工程打开重绑（值成员，
    // 控制器持有稳定地址）。
    paleo::fault::FaultInterpretationController *faultCtl() const { return m_faultCtl; }
    // #973 第二批：连井剖面两库归组装根（值成员，projectOpened 重绑，地址稳定——
    // 主窗/剖面 workflow/栅状图持有的非拥有指针在换工程时不悬空）。
    metadata::WellSectionStore *wellSectionStore() { return &m_wellSectionStore; }
    FaultSetStore *wellSectionFaultStore() { return &m_wellSectionFaultStore; }

    // pass-2 D1/D2：异步任务注册中心（QThreadPool 执行 + 字节进度 + 10s 窗口
    // ETA + 协作取消），任务页轮询它渲染进度条；长 IO 经它上 worker。
    PaleoTaskService *taskSvc() const { return m_taskSvc; }
    // A-W1（#974）：组装根拥有的共享预览门面与地震任务服务——主窗、数据
    // 预览、剖面 dock、3D 浏览共用同一任务面与数据缓存（不再各自建私有
    // 业务池/256MiB 缓存）。未就绪（QGIS 初始化失败早退）时为 nullptr，
    // 消费侧按「服务未注入」如实降级。
    PreviewDocService *previewDoc() const { return m_previewDoc; }
    seismic::SeismicTaskService *seismicTaskSvc() const { return m_seismicTaskSvc; }
    // #973：测井计算批任务服务同归组装根（主窗只编排，不再自建）。
    paleo::petrophys::PetroPhysTaskService *petroPhysSvc() const { return m_petroPhysSvc; }
    StorageGovernanceController *storageGovernance() const { return m_storageGovernance; }
    // A-W6：退出排空已开始——本任务族生产者（交会清单刷新、预览请求）
    // 停止接受新请求。drainTasks() 置位，进程生命周期内不逆转。
    bool previewsQuiesced() const { return m_previewQuiesced; }
    paleo::document::DocumentSession *documentSession() const { return m_documentSession; }
    paleo::capability::CapabilityHost *capabilityHost() const { return m_capabilityHost; }
    ProjectDirLock *projectLock() const { return m_projectLock.get(); }

    // 单写实例降级面（T4）：projectOpened 时 tryLock 失败 → 本实例只读。
    // catalog/manifest/版本库/工程存储的写路径已全部如实拒绝（各自
    // setReadOnly/setLockedReadOnly 接线在本组装根）；UI 态反映经信号
    // projectReadOnlyChanged（壳侧可绑标题「（只读）」/禁用保存动作）。
    bool isProjectReadOnly() const;
    // 关闭当前工程（经 QgisProjectService::closeProject：aboutToClose → 清
    // 工程 → projectClosed → 释放锁/句柄）。
    void closeProject();
    void refreshAnalysisResults();

    // #152 锁冲突决策钩子（测试/嵌入方用）：返回 true = 只读打开，false =
    // 取消打开（当前工程保持不变）。未设置时 GUI 弹框询问、无头自动只读。
    void setLockConflictResolver(std::function<bool(const QString &lockError)> resolver)
    {
      m_lockConflictResolver = std::move(resolver);
    }

    // #163：排空任务池（取消在途任务并等待 worker 退出，等待期间泵事件）。
    // main() 在 QApplication::exec() 返回后、主窗口析构前调用——worker 闭包
    // 可能引用主窗口持有的对象。幂等；析构函数也会兜底调用。
    bool drainTasks(int timeoutMs = 10000);

  signals:
    void projectReadOnlyChanged(bool readOnly);
    void analysisResultsReady();

  private:
    // §4 井位图层：catalog 井点 → artifacts/layers/wells.geojson → manifest
    // 声明「wells」→ 实例化 → 绑给 m_wellLink。工程打开与 catalog 每次
    // 变更时调用；没有可定位井时不声明空图层。
    // D6：zoomOnGrowth 为真（catalog 变更路径）且井点范围实际变大时
    // zoom-to-content——无关联导入只重写同一份 geojson，范围不变不抢视野；
    // 工程打开路径传 false，让位于 .qgz 里恢复的视野。
    void refreshWellsLayer(bool zoomOnGrowth, bool dataPrepared = false);
    void refreshSurveyLayer();
    void restoreProjectLayers(const QString &directory, quint64 session, bool wellsPrepared,
                              bool trajectoriesPrepared, int phase = 0);
    // goal/well-trajectory：井底位移轨迹线层（surface→TD 投影）。无任何
    // 已决测斜时不写文件不声明层（诚实空，同 wells 的约定）。
    void refreshWellTrajectoriesLayer(bool dataPrepared = false);
    // #973 layerprofile 批：工程级页面档案服务在图层服务就位后由组装根创建（实现在 appcontext_layers.cpp）。
    void createLayerProfileService();
    // #152 打开闸门：在读新工程前为 projectDir 取锁（或复用/降级只读/取消）。
    bool acquireProjectLock(const QString &projectDir, bool creating, QString *error,
                            bool *cancelled);
    void releaseProjectSession();
    // #973 第二批：剖面两库随工程开关注入/释放（实现在 appcontext_layers.cpp）。
    void rebindWellSectionStores(const QString &metaPath, bool writable);
    void resetWellSectionStores();
    // #483：projectOpened 的绑定体（原 ~260 行内联 lambda 抽出，纯机械搬移）。
    // 顺序敏感：锁接管 → 只读降级 → store/meta 重绑 → journal 恢复 → manifest
    // rehydrate → 派生 workflow/catalog 重绑 → 图层树规整。
    void bindProjectOpened(const QString &qgzPath);

    bool m_ready = false;
    bool m_bindingProject = false;
    ProjectLayerRefreshWorkflow *m_projectLayerRefresh = nullptr;
    std::shared_ptr<AppProjectOpenData> m_preparedOpenData;
    QgisProjectService *m_projectSvc = nullptr;
    QgisLayerService *m_layerSvc = nullptr;
    QgisLayerProfileService *m_layerProfileSvc = nullptr;
    SpatialCompanionLayerRegistry *m_companionRegistry = nullptr;
    QgisCanvasController *m_canvasCtl = nullptr;
    QgisProcessingService *m_procSvc = nullptr;
    QgisEditingService *m_editSvc = nullptr;
    QgisSnappingService *m_snappingSvc = nullptr;
    QgisTopologyGuard *m_topologyGuard = nullptr;
    QgisStyleService *m_styleSvc = nullptr;
    ToolAvailabilityService *m_toolSvc = nullptr;
    ErrorHub *m_errorHub = nullptr;
    PaleoOnnxService *m_onnxSvc = nullptr;
    // 方向51：远端推理装配产物（router 的生命周期挂在 this 上）。
    RemotePredictionRouter *m_remotePredict = nullptr;
    QString m_remotePredictHint;
    AiChatController *m_aiChat = nullptr;
    // 方向68：Python 脚本面三件（运行服务/REPL 会话/控制台编排）。
    class ScriptRunnerService *m_scriptRunner = nullptr;
    class PythonReplSession *m_pythonRepl = nullptr;
      AiAssistWorkflow *m_aiAssistWf = nullptr;
    SelectionContext *m_selection = nullptr;
    SeismicMapLink *m_seismicLink = nullptr;
    WellMapLink *m_wellLink = nullptr;
    QString m_projectDir; // wells.geojson 输出根（projectOpened 时设置）
    QString m_metaPath;   // 当前会话的 project.sqlite（切换/关闭时关连接，#80）
    QgsRectangle m_lastWellsExtent; // D6 zoom：上次井点范围（空 = 尚无井点）
    PaleoProjectStore *m_store = nullptr;
    LayerManifest *m_manifest = nullptr;
    QgisLayerOrganizer *m_layerOrganizer = nullptr; // 图层树布局器（置顶共享+层位组）
    DataImportService *m_import = nullptr;
    QgisLayoutService *m_layoutSvc = nullptr;
    PredictionWorkflow *m_predictionWf = nullptr;
    ConstraintWorkflow *m_constraintWf = nullptr;
    FaciesMappingWorkflow *m_faciesMappingWf = nullptr;
    CompositionWorkflow *m_compositionWf = nullptr;
    ValidationWorkflow *m_validationWf = nullptr;
    class WellSitingWorkflow *m_wellsitingWf = nullptr;
    class SurfaceGriddingWorkflow *m_griddingWf = nullptr; // #973 批2：网格化/面运算共享编排
    class RegistrationWorkflow *m_registrationWf = nullptr; // #973 批3：临时配准编排
    RealizationWorkflow *m_realizationWf = nullptr; // #973 批4：realization 集合编排
    StratigraphyWorkflow *m_stratigraphyWf = nullptr; // #973 stratigraphy 批：地层对比编排
    FolderImportWorkflow *m_folderImportWf = nullptr; // #973 project-open 批：文件夹导入编排
    ProjectOpenWorkflow *m_projectOpenWf = nullptr; // #973 project-open 批：工程打开编排
    DataGraphWorkflow *m_dataGraphWf = nullptr; // #973 datagraph 批：资料图谱编排
    DerivationWorkflow *m_derivationWf = nullptr; // #973 derivation 批：血缘查询编排
    PythonEnvService *m_pythonEnvSvc = nullptr; // #973 MAMCL 批：外部 Python 环境底座
    MamclTool *m_mamclTool = nullptr; // #973 MAMCL 批：外部程序编排
    WellSitingStore m_wellsitingStore{QString(), nullptr}; // projectOpened 值重绑（FaultSetStore 同式）
    ProjectDataFacade *m_projectData = nullptr;
    MappingWorkbench *m_mappingWorkbench = nullptr;
    EvidenceInteraction *m_evidenceInteraction = nullptr;
    MappingWorkflow *m_mappingWf = nullptr;
    DepthConversionWorkflow *m_depthWf = nullptr;
    PropertyModelWorkflow *m_propModelWf = nullptr;
    MapVersionStore *m_versionStore = nullptr;
    MapVersionController *m_versionCtl = nullptr;
    FaultSetStore m_faultStore{QString(), nullptr}; // projectOpened 值重绑
    metadata::WellSectionStore m_wellSectionStore; // #973 值成员，rebind 重绑
    FaultSetStore m_wellSectionFaultStore{QString(), nullptr}; // #973 剖面第二实例，值重绑
    paleo::fault::FaultInterpretationController *m_faultCtl = nullptr;
    PaleoTaskService *m_taskSvc = nullptr;
    seismic::SeismicTaskService *m_seismicTaskSvc = nullptr; // A-W1 共享（Qt 父对象持有）
    PreviewDocService *m_previewDoc = nullptr;               // A-W1 共享（同上）
    paleo::petrophys::PetroPhysTaskService *m_petroPhysSvc = nullptr; // #973 测井计算批任务（Qt 父对象持有）
    StorageGovernanceController *m_storageGovernance = nullptr;
    bool m_previewQuiesced = false;                          // A-W6 排空门
    paleo::document::DocumentSession *m_documentSession = nullptr;
    paleo::capability::CapabilityHost *m_capabilityHost = nullptr;
    std::unique_ptr<ProjectDirLock> m_projectLock;
    std::unique_ptr<ProjectDirLock> m_pendingLock; // 闸门已取、projectOpened 接管
    bool m_pendingLockReuse = false;               // 闸门判定同目录复用现锁
    std::function<bool(const QString &)> m_lockConflictResolver;
    bool m_lastReadOnlyNotified = false; // 上次广播的只读态（去重）
};

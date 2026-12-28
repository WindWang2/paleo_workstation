// 层：视图
#pragma once
#include "domain/paleoexport.h"
#include <QMainWindow>
#include <QString>
#include <QStringList>
#include <QHash> // #473 拆分段：shown（已上图图件缓存）经 shared_ptr 参数传递
#include <QMap>
#include <QVector>
#include <functional>
#include <QPointer>

#include <memory> // #558：run 状态 unique_ptr 成员（完整类型在 paleomainwindow_runners.h）

#include "../domain/importrows.h"   // FolderPreviewRow / FolderRowResult（T22 静态面，W2 下沉 domain）
#include "../domain/result.h"       // paleo::VoidResult（新增错误边界不再扩张 QString* 出参）
#include "notifications/paleonotify.h"
#include "paleodockwidget.h" // #282 maybeSaveProject 询问三选一（SaveChoice）
#include "workspacedockdocuments.h" // wireWellSectionDocumentHost 的 Host 嵌套类型（#1650/#1660）
#include "../qgis/commandlocatorentry.h"   // Ctrl+K 命令过滤器数据行（无 QGIS 依赖）
#include "../services/seismictaskservice.h" // m_seismicTaskSvc 的完整类型（非拥有指针）

namespace paleo::host {
class ShellHookRegistry;
}
namespace paleo::docking {
class DockHost;
class ShellWidgetRegistry;
}
namespace paleo::chrome {
class WorkbenchShell;
}
class PaleoUndoGroupRouter;
class PaleoDockManager;
class AiAssistDock;
class QAction;
class QBoxLayout;
class QComboBox;
class QDialog;
class QMenu;
class QLabel;
class QListWidget;
class QProgressBar;
class QPushButton;
class QTableWidget;
class QTimer;
class QToolButton;

class QgisCanvasController;
class QgisProjectService;
class QgisLayerService;
class QgisLabelZOrder;
class QgisLayerProfileService;
class ToolAvailabilityService;
class ErrorHub;
class NotificationCenter;
class ErrorHistoryPanel;
class SelectionContext;
class SubIntervalSelectorBar;
class QgsMapLayer;
class QgsVectorLayer;
class LayerTreePanel;
class LayerPropertiesDialog;
class QgsLayoutItemMap;
class QgsLayout;
class PaleoLayoutDesignerShell;
class PaleoUndoGroupRouter; // #748
class QgsRubberBand;
#include <QDockWidget>

namespace seismic {
class SeismicSectionDockWidget;
class Seismic3DViewPanel;
class SeismicTaskService;
}

namespace paleo::petrophys {
// #558/#973：m_petroPhysSvc 头面只留声明——服务由组装根持有（AppContext，
// 经 setSharedServices 注入）；完整类型（含 algorithms/petrophys 链）在
// 实现 TU（paleomainwindow_attach.cpp）。
class PetroPhysTaskService;
}

namespace paleo::fault {
class FaultInterpretationController;
class FaultManagerPanel;
}

namespace paleo::workspace {
class ViewRegistry;
class ViewLinkageHub;
}
class SpatialCompanionLayerRegistry;

namespace WellComposite {
class WellCompositePanel;
class WellCompositeDerivedSink;
}

class StratigraphyWorkflow;
class StratigraphyPage;
class WorkspaceDockDocuments;
class WorkspaceContextBar;
class WorkspaceStatusBarController;
class OpenViewsPanel;
class ViewInteractionBanner;
class ViewOutlineHost;
class WorkspaceInspectorPanel;
class QTabBar;
class QStackedWidget;
class QSplitter;
class DataPreviewTabs;
class PredictionWorkflow;
class RealizationWorkflow;
class ConstraintWorkflow;
class CompositionWorkflow;
class ValidationWorkflow;
class MappingWorkflow;
class MappingWorkbench;
class MapVersionController;
class MapVersionStore;
class ProjectDataFacade;
class DataCatalog;
class DataImportService;
class PreviewDocService;
class DepthConversionWorkflow;
class PropertyModelWorkflow;
class PropertyModelPanel;
// #558 扇出根一：属性建模/相图在途作业状态（JobRunner + 交接体）的完整
// 类型只活在实现侧伴生头 paleomainwindow_runners.h——本头持前置声明 +
// unique_ptr，不再经 workflow 头把 algorithms 重头链扇出给全体 ui TU。
struct PropModelRunState;
struct FaciesMappingRunState;
class FaciesMappingWorkflow;
class FaciesMappingPanel;
class PaleoMapBookPanel;
class PaleoMapBookController;
class FolderImportWorkflow;
class ProjectOpenWorkflow;
class ProjectSetupWorkflow;
class DataGraphWorkflow;
class DerivationWorkflow;
class MamclTool;
class RegistrationWorkflow;
class SurfaceGriddingWorkflow;
class SeismicMapLink;
class SeismicSectionTool; // R4 信号化（方向 49）：剖面捕获工具壳持有
class QgisProcessingService;
class QgisLayoutService;
class QgisEditingService;
class QgisSnappingService;
class QgisTopologyGuard;
class EditingSnappingStrip;
class PaleoProjectStore;
class PaleoTaskService;
namespace paleo::document {class DocumentSession;}
class PaleoDecorationManager;
class PaleoEditingToolbar;
class DataPage;
class PredictPage;
class ConstraintPage;
class ComposePage;
class ValidatePage;
class WellSectionPanel;
class MappingWorkbenchPage; // #473：attachWorkbench 子域接线段的参数面
namespace paleo::workbench { class MappingReferencePanelRegistry; }
class WellPredictionPanel;  // #473：井预测修订域句柄（WorkbenchWells）
class EvidenceInteraction;  // #473：证据域接线段参数（原 attachWorkbench 内联声明）
namespace metadata {
class WellSectionStore;
}
class FaultSetStore;
class WellSectionWorkflow;
class SectionWorkbench;
class QCloseEvent;
class QShowEvent;
class QContextMenuEvent;
class QPoint;
class CommandActionBinder;
namespace paleo::command {
class CommandDispatcher;
}

// ui/ — PaleoMainWindow: 工作台五流程主窗口外壳（WorkbenchShell）。
// 顶部 = 40px 标题栏（工程菜单、搜索、撤销/重做/保存、任务、Agent、布局、主题）+
// 32px 情境工具行（界限/层段、地图/编辑/对比工具、输出菜单）；左侧 = 48px 五流程
// 活动栏 + 侧栏（工区数据/视图内容）；右侧 = 检查器（属性/任务/证据）；底 = 日志/
// 任务/发布/属性表。UI never touches Qgs* beyond canvas/layer-tree widgets (§25).
class PALEO_SHELL_EXPORT PaleoMainWindow : public QMainWindow
{
  Q_OBJECT
  public:
    PaleoMainWindow(QgisCanvasController *canvasCtl,
                    QgisProjectService *projectSvc,
                    QgisLayerService *layerSvc,
                    ToolAvailabilityService *tools,
                    SelectionContext *selection,
                    StratigraphyWorkflow *stratigraphy = nullptr,
                    QWidget *parent = nullptr);
    ~PaleoMainWindow() override;
    void addDockWidget(Qt::DockWidgetArea area, QDockWidget *dock);

    // Page ids: "data" | "correlation" | "predict" | "constraint" | "compose" | "validate" (+ "startup")
    void showPage(const QString &pageId);
    QString currentPage() const { return m_currentPage; }
    void showAttributeTable(const QString &layerId);
    LayerPropertiesDialog *layerPropertiesDialog() const { return m_layerProps; }
    void openDataGraph(const QString &assetId = {}, const QString &versionId = {},
                       const QString &entityId = {}, bool lineage = false);
    void openTaskCenter();
    void showStartup();            // first-run: recent projects + new/open
    void onProjectOpened();        // called after project opens: swap startup->workspace
    void refreshMappingHorizons();
    // #153/#154/#156/#158：工程即将关闭/切换（QgisProjectService::
    // projectAboutToClose）——清掉所有工程作用域的视图状态：预览标签与
    // PreviewDoc 会话缓存、测井对比井集、3D/剖面地震体、属性建模在途作业。
    // 在途任务已由 AppContext 开新任务会话统一取消。
    void resetProjectScopedState();
    // #282（UIS-09）：关窗/切换工程前的 QgsProject 脏状态三选一——版面、
    // 图层样式、图层树顺序、地图主题只活在 .qgz 里，静默切换即丢。返回
    // false = 用户取消（调用方不得继续关闭/切换）。offscreen 且未注入询问
    // seam 时直接放行（保持无头自动化旧行为）。
    // #1388：连井剖面「放弃」只在整条检查链通过后落清脏标——链中后续任一
    // 步取消（地层对比在跑/工程保存取消）时脏标必须还在，再关仍询问。
    bool maybeSaveProject()
    {
        bool wsDiscard = false;
        QStringList layerDiscard;
        if (!maybeSaveProjectChain(&wsDiscard, &layerDiscard)) return false;
        if (wsDiscard) applyWellSectionEditDiscards();
        applyLayerEditDiscards(layerDiscard); // #1389：图层编辑放弃此刻才回滚
        return true;
    }
    bool maybeSaveProjectChain(bool *wellSectionDiscard,
                               QStringList *layerDiscard);
    void applyWellSectionEditDiscards();
    void applyLayerEditDiscards(const QStringList &layerIds);
    // C1/#282：编辑中的矢量图层缓冲三选一（maybeSaveProject 的第一步）。
    bool resolveDirtyLayerEdits(QStringList *discardRollback = nullptr);
    // 询问 seam：生产不调即模态；壳级测试替身模态框（offscreen 无法真的弹）。
    using ProjectSaveAsk =
        std::function<PaleoNotify::SaveChoice(const QString &title,
                                              const QString &text)>;
    void setProjectSaveAskForTesting(const ProjectSaveAsk &ask)
    {
        m_projectSaveAsk = ask;
    }
    void setWellSectionSaveAskForTesting(const ProjectSaveAsk &ask)
    {
        m_wellSectionSaveAsk = ask;
    }
    void setWellSectionEditsDirtyForTesting(bool dirty)
    {
        m_wellSectionEditsDirty = dirty;
    }
    // #156：测井计算井集 = catalog 全部 well_log（打开工程与导入后都走这里）。
    // 面板已退役为无头井集列表（不再保留常驻隐藏的 WellCorrelationPanel）。
    void refreshCorrelationWells();
    QStringList petroPhysWellIds() const { return m_petroPhysWellIds; }
    void setPetroPhysWellIdsForTesting(const QStringList &ids) { m_petroPhysWellIds = ids; }
    void setProjectReadOnly(bool readOnly);
    bool isProjectReadOnly() const { return m_isProjectReadOnly; }
    // PW-008: the single project-save path (read-only guard, write mutex,
    // gpkg-first ordering, canvas extent). Returns true on success; on
    // failure *error receives the reason. Null store falls back to
    // m_projectStore.
    bool saveProjectThroughStore(PaleoProjectStore *store = nullptr, QString *error = nullptr);
    // 打开工程文件（.paleo / .qgz）或工区目录（已有工程则打开，全新工区则建工程并唤起导入）。
    bool openPath(const QString &path);

    // UI 重设计 U1：统一命令注册表的宿主侧（paleomainwindow_commands.cpp）。Ribbon /
    // 文件菜单 / 起始页 / Ctrl+K / 右键菜单 / 页快捷键都经这一个分派器（首次调用时建）。
    paleo::command::CommandDispatcher *commandDispatcher();
    CommandActionBinder *commandBinder();
    // 组装根注入的文件夹导入工作流（非拥有）。
    FolderImportWorkflow *folderImportWorkflow();
    paleo::host::ShellHookRegistry *shellHooks();
    paleo::docking::ShellWidgetRegistry *widgetRegistry() const { return m_widgetRegistry; }
    paleo::docking::DockHost *dockHost() const { return m_dockHost; }
    WorkspaceDockDocuments *workspaceDocuments() const { return m_workspaceDocuments; }
    paleo::chrome::WorkbenchShell *workbenchShell() const { return m_workbenchShell; }
    bool isWorkbenchShellActive() const { return m_workbenchShell != nullptr; }
    void refreshWorkbenchShellCommands();
    paleo::workspace::ViewRegistry *viewRegistry();
    paleo::workspace::ViewLinkageHub *linkageHub();
    void setCompanionLayerRegistry(SpatialCompanionLayerRegistry *registry);
  void setEditingServices(QgisSnappingService *snappingSvc, QgisTopologyGuard *topologyGuard);
    void syncWorkspaceContextBar();
    void openAssetWithView(const QString &assetId, const QString &viewTypeId);
    bool openPaleogeographicMapForEditing(const QString &assetId = {});
    void openReferenceOverlayDialog();
    void openSplitMap2DView(const QString &title = {});
    void openAssetSplitRight(const QString &assetId);
    void openReferenceSplitPicker();
    void openCompositePreset(const QString &presetId);
    void tearOffCurrentTab();
    void openWorkspaceInspector();
    // #748：主窗口撤销组（QUndoGroup 焦点路由，paleomainwindow_undogroup.cpp）。
    PaleoUndoGroupRouter *undoRouter();

    // §42 shell persistence — geometry/dock layout/last page in QSettings;
    // canvas extent is per-project and lives inside the .qgz (paleo props).
    void saveWindowState();
    void restoreWindowState();
    void saveCanvasExtent();       // write current canvas extent into the project
    void restoreCanvasExtent();    // apply stored extent after project opens
    int restoreViewSession(quint64 openedSession); // 返回恢复出的文档数（W4 D7：为 0 才开看板）

    // Swap right-dock placeholder panels for the real page panels (§42.2),
    // bound to the workflow orchestrators. Call after AppContext assembly.
    void attachWorkbench(MappingWorkbench *workbench, class EvidenceInteraction *evidence = nullptr);
    // #999：工作台装配是否已完成。只读成员开关，不读动态属性。
    bool isWorkbenchAttached() const { return m_workbenchAttached; }
    // C-W5（#997）：当前**可见**工作台页的类型化解析——画布固定层级/右键菜单
    // 的反馈出口按触发时刻的页签解析，不捕获 pages[0]。当前不是工作台页
    //（数据/布局等）或未装配时返回 nullptr。
    MappingWorkbenchPage *currentWorkbenchPage() const;
    // goal/time-depth-velocity：层树「转换为深度域…」意图 → DepthConversionWorkflow。
    // 独立于 attachWorkflows，避免动其签名（同 attachMapping 先例）。
    void attachDepthConversion(DepthConversionWorkflow *depth);
    // goal/property-modeling：属性建模面板。幂等（dock 已建则只更新指针）。
    void attachPropertyModel(PropertyModelWorkflow *wf,
                             paleo::fault::FaultInterpretationController *faults = nullptr);
    // goal/facies-automapping：证据合成 + QA 报告面板。幂等（dock 已建则只
    // 更新指针）。面板只发意图，链路在 FaciesMappingWorkflow。
    void attachFaciesMapping(FaciesMappingWorkflow *wf);
    // 为独立的 AI Agent 停靠面板连接 AppContext 的会话控制器与工程上下文。
    void attachAiAssistant(class AiChatController *controller);
    // I4：语义导航适配器工厂——把主窗持有的预览标签宿主/选择总线/井地图
    // 链接装进 AgentNavigationAdapter（窄接线，parent=主窗；幂等）。空入参
    // 小环境返回 nullptr（组装根按未安装处理）。不开放任意 QWidget 查询。
    class AgentNavigationAdapter *attachAgentNavigation(class SelectionContext *selection,
                                                        class WellMapLink *wellLink);
    // K2：井曲线视图显示适配器工厂——把主窗持有的预览标签宿主装进
    // AgentWellDisplayAdapter（窄接线，parent=主窗；幂等）。预览面未建的小环境
    // 返回 nullptr（组装根按未安装处理）。不开放任意 QWidget 查询。
    class AgentWellDisplayAdapter *attachAgentWellDisplay();
    // L2：地震剖面显示适配器工厂——把主窗持有的地震主剖面 dock 登记进
    // AgentSeismicDisplayAdapter（窄接线，parent=主窗；幂等）。主剖面 dock 未建
    // 的小环境返回 nullptr（组装根按未安装处理）。不开放任意 QWidget 查询。
    class AgentSeismicDisplayAdapter *attachAgentSeismicDisplay();
    // M5：主三维场景显示适配器工厂——只登记主窗持有的 m_seismic3dPanel，
    // 幂等；不扫描全应用、不创建/显示视图。
    class AgentSeismic3DDisplayAdapter *attachAgentSeismic3DDisplay();
    // M2：连井图件显示适配器工厂——把主窗持有的主 WellSectionPanel（不登记
    // WellSectionFenceWidget 子面板）装进 AgentWellSectionDisplayAdapter（窄接线，
    // parent=主窗；幂等）。主面板未建的小环境返回 nullptr。
    class AgentWellSectionDisplayAdapter *attachAgentWellSectionDisplay();
    bool loadWellSectionIntoPanel(WellSectionPanel *panel, const QString &sectionId);
    // 方向68：Python 脚本面——底栏加「Python 脚本」+「Python REPL（实验性）」
    // 页签，挂 AppContext 持有的 PythonConsoleController。返回脚本面板指针，
    // 供组装根把 importRequested 接到 DataImportService（视图不碰 io）。幂等。
    class PythonConsolePanel *attachPythonConsole(
        class PythonConsoleController *controller);
    // goal/fault-interpretation：断层解释接线——剖面 dock 挂编排器 + 右栏
    // 断层管理面板 dock。幂等（m_faultPanelDock 已建则只重挂控制器）。
    void attachFaults(paleo::fault::FaultInterpretationController *controller);
    // 方向34：井网辅助——验证页收成「验证/布井辅助」双页签 + 地图布点
    // 工具 + 导出对话框。独立于 attachWorkflows（同 attachDepthConversion
    // 先例）；幂等（页签已建则只重挂指针）。
    void attachWellSiting(class WellSitingWorkflow *wf);
    // 方向64：错误呈现接线——NotificationCenter（通知卡/severe 模态/状态栏 info）
    // 挂本窗口 + 「错误历史」dock（布局与面板菜单唤出）。幂等（已接则忽略）。
    void attachErrorHub(ErrorHub *hub);
    void showErrorHistory();
    void attachDocumentSession(paleo::document::DocumentSession *session);
    // #973 layerprofile 批：组装根持有的页面图层档案服务（非拥有）。setter 只接
    // 视图端树模型与 profileApplied refresh；图层服务依赖已在组装根装配。
    void setLayerProfileService(QgisLayerProfileService *service);
    // A-W1（#974）/ #973：注入组装根（AppContext）共享的预览门面与任务服务。
    // 只暂存，attachWorkflows 装配时取用（之后的调用不改已接线实例）；幂等。
    // 预览/地震/测井计算任务服务未注入则不接线（#973：窗口不自建业务对象，
    // 相关入口如实降级/明确失败）。剖面两库
    // 给空 = 剖面编辑落库/断层投影不可用；两参无默认值，装配点须显式给值。
    void setSharedServices(PreviewDocService *previewDoc,
                           seismic::SeismicTaskService *seismicSvc,
                           paleo::petrophys::PetroPhysTaskService *petroPhysSvc,
                           metadata::WellSectionStore *wellSectionStore,
                           FaultSetStore *wellSectionFaultStore);
    // #973：组装根共享存储治理控制器；attachWorkflows 装配时取用（须先注入）。
    // 未注入时数据页不再自建，存储治理扫描与物理删除入口在使用点明确失败。
    void setStorageGovernanceController(class StorageGovernanceController *controller);
    // #973 批2：组装根共享网格化/面运算编排（非拥有，须长于窗口）。setter 内
    // 完成 rasterReady/griddingFailed 壳接线；重复注入先摘旧接线再重接。
    // 未注入时网格化/面运算入口在使用点明确失败，不再隐式自建。
    void setGriddingWorkflow(SurfaceGriddingWorkflow *workflow);
    // #973 批3：组装根共享临时配准编排（非拥有，须长于窗口）。setter 内完成
    // registrationFailed/provisionalRegistered/provisionalLayerCountChanged
    // 壳接线；重复注入先摘旧接线再重接。未注入时配准入口在使用点明确失败，
    // 不再隐式自建。
    void setRegistrationWorkflow(RegistrationWorkflow *workflow);
    // #973 批4：组装根共享 realization 集合统计/差值编排（非拥有，须长于窗口）。
    // setter 内完成 busy/error/产物上图壳接线；重复注入先摘旧接线再重接。
    // 未注入时派生/差值入口在使用点明确失败，不再隐式自建。
    void setRealizationWorkflow(RealizationWorkflow *workflow);
    // #973 MAMCL 批：组装根共享 MAMCL 外部程序编排（非拥有，须长于窗口）。
    // 未注入时启动入口明确失败，不再在预测页接线内隐式自建环境/编排。
    void setMamclTool(MamclTool *tool);
    // #973 project-open 批：组装根共享工程打开/文件夹导入编排（非拥有，
    // 须长于窗口）。setter 内完成壳通知/导入意图接线；重复注入幂等。
    // 未注入时对应入口明确失败，不再在首次使用点隐式自建。
    void setFolderImportWorkflow(FolderImportWorkflow *workflow);
    void setProjectOpenWorkflow(ProjectOpenWorkflow *workflow);
    // #973 datagraph 批：组装根共享资料图谱编排（非拥有，须长于窗口）；
    // attachWorkflows 创建数据页时下发，已创建则立即转发。
    void setDataGraphWorkflow(DataGraphWorkflow *workflow);
    // #973 derivation 批：实体血缘查询编排同源注入，attachWorkflows 创建数据页时下发。
    void setDerivationWorkflow(DerivationWorkflow *workflow);
    void setGraphWorkflows(DataGraphWorkflow *graphWorkflow, DerivationWorkflow *derivationWorkflow);
    // #973 projectsetup 批：逐次工程设置编排由组装根工厂创建；空工厂时入口明确失败。
    void setProjectSetupWorkflowFactory(const std::function<ProjectSetupWorkflow *(QObject *)> &factory) { m_projectSetupWorkflowFactory = factory; }
    // #973 wellsection 批：主连井剖面逐面板对象由组装根工厂创建；空工厂时入口明确失败。
    void setWellSectionWorkflowFactory(const std::function<WellSectionWorkflow *(DataCatalog *, QObject *)> &factory) { m_wellSectionWorkflowFactory = factory; }
    // #973：数据预览内单井面板的业务接线由组装根经窄回调注入；面板不再
    // 依赖进程级静态 provider/factory。回调对每个新建面板调用一次。
    void setWellCompositePanelConfigurator(
        const std::function<void(WellComposite::WellCompositePanel *)> &configurator);
    // #973：组装根只通知壳刷新层段分析结果；selector 是壳内视图对象，
    // 不再由 main.cpp 经 findChild 直查/直调。
    void refreshSubIntervalProjectResults();
    // #973：壳持有的井综合派生接线实例（非进程级单例）；组装根仅在装配期
    // 注入 io 序列化/解析面，预览面板创建时经窄 configurator 显式接线。
    WellComposite::WellCompositeDerivedSink *wellCompositeDerivedSink() const { return m_wellCompositeDerivedSink; }

signals:
    void projectReadOnlyChanged(bool readOnly);

private:
    void teardownSectionCaptureTool(); // R4：在 sections TU 实现，避免主 cpp 引工具头

    // A-W1 的装配分步（attachWorkflows/attachSections 已超函数体预算，只减不增）：
    // 预览门面共享优先/窗口兜底，任务服务只取注入；dock 服务注入先于 link 早退，守卫在助手内。
    void resolvePreviewServices();
    seismic::SeismicSectionDockWidget *attachSectionDockService(SeismicMapLink *link);

public:
    void attachWorkflows(PredictionWorkflow *pred, ConstraintWorkflow *constraint,
                         CompositionWorkflow *compose, ValidationWorkflow *validate,
                         DataImportService *importSvc = nullptr,
                         SeismicMapLink *seismicLink = nullptr,
                         QgisProcessingService *procSvc = nullptr,
                         PaleoProjectStore *store = nullptr,
                         QgisEditingService *editSvc = nullptr,
                         QgisLayoutService *layoutSvc = nullptr,
                         PaleoTaskService *taskSvc = nullptr);

    // wave/mapping-pipeline 阶段C+E：编图链 / 层位图导出 / 版本状态机接到
    // ③编图页。独立于 attachWorkflows，避免动其签名。Call after attachWorkflows.
    // catalog 用于导出产物登记（OUTPUT 资产，发布门的前提）。
    void attachMapping(MappingWorkflow *mapping, MapVersionController *versions,
                       MapVersionStore *versionStore, ProjectDataFacade *projectData,
                       DataCatalog *catalog = nullptr);

    // ---- W4 拆分段（实现在 paleomainwindow_attach.cpp）----
    // attachWorkflows 入口只做幂等守卫 + 页创建 + 顺序编排；每页接线一段：
    void attachPaleomapLibrary(DataPage *page);
    void wireDataImportRequests(DataPage *dataPage, DataImportService *importSvc, DataPreviewTabs *preview);
    void attachProjectDashboard(DataPage *dataPage, DataPreviewTabs *preview);
    void attachDataProjectOpen(DataPage *dataPage);
    void setImportToolsEnabled(bool enabled); // 数据页导入按钮门控（tooltip 存还纪律）
    void attachDataPage(DataPage *dataPage,
                        DataImportService *importSvc, PaleoTaskService *taskSvc);
    void attachPredictPage(PredictPage *predictPage, PredictionWorkflow *pred);
    void attachConstraintMapSelection(ConstraintPage *constraintPage);
    void attachConstraintPage(ConstraintPage *constraintPage, ConstraintWorkflow *constraint);
    void buildSourceSinkActions();
    void attachComposePage(ComposePage *composePage, CompositionWorkflow *compose,
                           QgisLayoutService *layoutSvc);
    void attachValidatePage(ValidatePage *validatePage, ValidationWorkflow *validate,
                            DataImportService *importSvc);
    // m2(C) 接缝：版面地图项钉页面档案主题。m1 档案服务在场走
    // QgisLayerProfileService::setLayoutMapTheme（含记录修剪），缺席时直写
    // QGIS 原生 follow-visibility 预设（与 m1 兜底分支同语义）。
    void pinLayoutTheme(QgsLayoutItemMap *mapItem, const QString &pageId);
    // 把清单图层实例化并勾选到图层树。zoomTo 为真时再缩放到该层。
    // 单因素等值线、综合编图成果和验证定位都走这条，不另建显示路径。
    bool revealDeclaredLayer(const QString &layerId, bool zoomTo);
    // 绘制或保存约束后：勾选 constraints.<层位>，套约束线样式并刷新画布。
    // 主图层不是线时，再勾上已声明的线伴随视图。
    void showDrawnConstraintLines(const QString &horizon);
    void attachConstraintDrawController(ConstraintPage *constraintPage, ConstraintWorkflow *constraint);
    // 方向 47：realization 面同画布上图 + 不确定性图签。成员/统计面各按
    // 同集合互斥显隐（成员换成员、统计换统计），差值面独立可叠。
    // badgeTitle 空 = 关图签。
    void showRealizationLayer(const QString &layerId, const QString &badgeTitle,
                              const QString &badgeSub);
    // 成员/统计 intent 的统一入口（面板与数据页树共用，图签文案同源）。
    void showRealizationMember(const QString &setId, int index);
    void showRealizationStat(const QString &setId, const QString &token);
    // 壳面（locator/保存/底栏面板/处理算法/编辑条/图件设计）；返回编辑条
    // 逻辑宿主供 buildRibbonPanels 镜像。
    PaleoEditingToolbar *attachShellSurfaces(PaleoProjectStore *store,
                                             QgisProcessingService *procSvc,
                                             QgisEditingService *editSvc,
                                             QgisLayoutService *layoutSvc,
                                             PaleoTaskService *taskSvc);
    void bindUndoGroup(PaleoEditingToolbar *edit);
    void updateUndoProjectGate(bool readOnly);
    void resetUndoFocus();
    PaleoLayoutDesignerShell *newLayoutShell(QgsLayout *layout); // 新建并登记撤销作用域
    void attachMapBookSurface();
    // 底栏「发布」页：库路径/当前清单/只读态（§6）三面均从工程存储注入。
    void attachReleasePanel(PaleoProjectStore *store);
    // attachMapping 三段：发布门（m_refreshPublishGate 本体）→ 导出接线 →
    // 版本状态机。
    void attachMappingPublishGate(ComposePage *composePage, MapVersionController *versions,
                                  MapVersionStore *versionStore, ProjectDataFacade *projectData,
                                  DataCatalog *catalog);
    void attachMappingExport(ComposePage *composePage, MappingWorkflow *mapping,
                             MapVersionStore *versionStore, ProjectDataFacade *projectData,
                             DataCatalog *catalog);
    void attachMappingVersions(ComposePage *composePage, MapVersionController *versions);

    // ---- T22 文件夹确认表（静态面，tst_panels 直接驱动；runFolderImport 只
    // 负责选目录 + exec）----
    // 「导入工区文件夹」确认表的类型词表/行结果写回已下沉 ui/dialogs/
    // folderconfirm.{h,cpp}（PaleoFolderConfirm 命名空间，W2）。

    seismic::SeismicSectionDockWidget *seismicSectionDock() const { return m_seismicSectionDock; }
    QDockWidget *seismic3dDock() const { return m_seismic3dDock; }
    seismic::Seismic3DViewPanel *seismic3dPanel() const { return m_seismic3dPanel; }
    QAction *errorHistoryAction() const;

  protected:
    void closeEvent(QCloseEvent *event) override;
    // 面板管理右键（§42 壳规约）：只在停靠区标题栏/边距触发——命中件
    // 落在某个 QDockWidget 的「非内容」区域（标题栏）时弹 createPopupMenu；
    // dock 内容子树与画布各有自己的右键语义，不抢。
    void contextMenuEvent(QContextMenuEvent *event) override;

  private:
    PaleoDockManager *m_dockManager = nullptr;
    paleo::docking::ShellWidgetRegistry *m_widgetRegistry = nullptr;
    paleo::docking::DockHost *m_dockHost = nullptr;
    paleo::chrome::WorkbenchShell *m_workbenchShell = nullptr;
    void installWorkbenchShellChrome();
    void syncWorkbenchShellState();
    void buildShell();
    // 命令与菜单骨架：五流程页签命令、地层对比命令、「文件」/「在线底图」/「帮助」菜单。
    // 页面板命令动作在 attachWorkflows 末尾由 buildRibbonPanels 补充绑定。
    void buildRibbon();
    void buildGlobalCommandMenus();
    // 方向 83 拆 TU：buildShell 按原文行序分解为下列构建段（初始化序/
    // 连接序逐行保持；实现分布 paleomainwindow_docks/_status/_errorhub/
    // _ribbon/_shortcuts.cpp）。
    void buildVisualizationWorkspace();
    void setupWorkspaceDockHost(QWidget *hostParent, QBoxLayout *visualLayout);
    void buildCenterArea();       // 中央面：启动页/画布面/数据面/地层对比页
    void buildLayerTreeDock();    // 左 dock 图层平台 + 空态同步
    void buildPageDocks();        // 右栏占位/底栏/地震剖面/连井/3D/Web dock 族
    void buildStatusBar();        // 状态栏族（层位/坐标/比例尺/CRS/打开进度）
    void buildCoordinateTools(class QLabel *coordLabel); // QGIS 坐标定位/复制/转换
    void wireErrorHubStatus();    // 状态栏错误胶囊 + ErrorHub 计数同步
    void registerPageShortcuts(); // Ctrl+1..5 / Ctrl+Tab（方向 63 注册表）
    void buildWorkspaceInspectorDock();
    void syncInspectorSelection();
    PaleoDockWidget *prepareMappingReferenceDock();
    bool showMappingReference(const QString &layerId, QString *error);
    void buildRibbonPanels(DataPage *data, PredictPage *predict, ConstraintPage *constraint,
                           ComposePage *compose, ValidatePage *validate,
                           PaleoEditingToolbar *editTb);
    // 绑定编辑工具条共享命令及参数镜像控件。
    void addEditingCommands(PaleoEditingToolbar *editTb);
    // 单因素图命令动作与溢出「更多」菜单。
    void buildConstraintCommands(ConstraintPage *constraint,
                                 PaleoEditingToolbar *editTb, const QList<QAction *> &shared);
    // 单因素图页的显示设置与编辑参数保留溢出菜单快捷入口。
    void addEditingSettingsMenu(QMenu *menu, PaleoEditingToolbar *editTb);
    void addDataImportCommands(DataPage *data);
    // 工程闸门动作的显式登记表（壳创建并持有；applyProjectGate
    // 不再按 objectName 回查对象树）。返回同一指针，便于镜像表达式内联登记。
    QAction *registerProjectGateAction(QAction *action);
    void bindSeismicViewCommands();
    void bindEditingCommands(PaleoEditingToolbar *editTb);
    void attachFaciesDisplayControls(MappingWorkbench *workbench);
    // 面板显隐菜单（QMainWindow::createPopupMenu 列出全部 dock 的
    // toggleViewAction）。右键 dock 标题栏与右上「面板」钮共用此入口。
    // 菜单尾附「视图」节：浅色/深色主题切换（写 QSettings 仅发生在用户
    // 显式切换时；缺省浅色）。
    void showPanelMenu(const QPoint &globalPos);
    // 暗色翻案（决策日志 2026-09-28）：切主题 = 换 palette（ApplicationPaletteChange
    // 风暴自动重算所有活体样式）+ 重套 WorkbenchShell/DockHost 主题。dark 参数
    // 为目标态；写盘走 PaleoTheme::writeThemeToSettings（唯一写者）。
    void setDarkThemeEnabled(bool dark);
    void reapplyThemeChrome();
    // 界面密度（goal/ui-experience-polish）：切 comfort/compact = QSS 条目
    // padding 档 + 表缺省行高（PaleoTheme::applyDensity / applyDensityToViewTree）。
    // 写盘走 PaleoTheme::writeDensityToSettings（唯一写者 = 用户切换动作）。
    void setCompactDensityEnabled(bool compact);
    // 窗口标题 = 「<工程名> — Paleo Workbench [*]」（QGIS 惯例；[*] 配
    // setWindowModified，工程 isDirtyChanged/projectSaved 驱动）。无工程时
    // 只有产品名。工程打开/保存后由接线刷新。
    void updateWindowTitle();
    void wireWorkspaceTaskStatus(PaleoTaskService *taskSvc);
    void syncTaskStatus();
    // m2(D) 页面图层档案：四个编图页切到/层位 chip 切换后重应用当前页档案
    // （QgisLayerProfileService::applyPageProfile）。数据页无档案，no-op。
    void applyCurrentPageProfile();
    // 「导入工区文件夹」：分类确认表（可改类型）→ 两阶段导入 → 计数汇总，
    // 确认后只打开井口标签（§3/autoplan-design）。
    void runFolderImport(DataImportService *svc);
    void runNewProject(const QString &sourceRoot = {}, bool supplement = false);
    void attachProjectSetupAction(QMenu *menu);
    void buildFileMenu();
    // 已知目录的入口变体（「从工区文件夹新建」复用同一确认框流程）。
    void runFolderImportAt(DataImportService *svc, const QString &dir, const QString &kind = {});
    // 「多选文件导入」：与文件夹导入同一确认表/两阶段导入语义，数据源是
    // 显式文件清单（识别不了的类型按分类器落 document/unknown → 辅助资料）。
    void runFilesImportAt(DataImportService *svc, const QStringList &paths, const QString &kind = {});
    void pickOriginalPackage(quint64 session);
    using FileImportReport = std::function<void(const QVector<FolderRowResult> &, const QString &, bool)>;
    void confirmFileImport(const QStringList &paths, const QVector<FolderPreviewRow> &preview,
                           const QString &kind, quint64 session, const FileImportReport &report = {});
    void wireAgentFileImport(AiAssistDock *dock);
    QString agentImportUnavailableReason() const;
    // W2/W3 工作流注入钩子（壳侧唯一持有点；nullptr 直至组装根注入）。
    ProjectOpenWorkflow *projectOpenWorkflow();
    // PROJECT_FILE_DESIGN：文件夹导入完成后把来源+统计回填 project.paleo
    // 的 sourceArea。只在「工程目录==导入目录」（从文件夹新建的工程）时写。
    void stampSourceArea(const QString &dir, const QVariantMap &stats);
    // D11 临时配准：手工仿射 → DERIVED 版本登记 → 「临时配准 · 名」
    // 矢量图层实例化 + 画布水印；失败走状态栏文案，不弹框。
    // #973 批3：编排在组装根（setRegistrationWorkflow 注入），未注入明确失败。
    void applyProvisionalRegistration(const QString &assetId,
                                      const QVariantMap &params);
    // T29 闪烁定位：图层范围上盖一条主色半透明橡皮带，100ms 一闪 ×4
    // （共 400ms，spec ~300–500ms）后自毁。只动橡皮带不动图层可见性——
    // 不与「在地图上显示」的双向同步打架。测试经 "horizonFlashActive"
    // 属性断言起止。
    void flashHorizonLayer(QgsMapLayer *layer);
    // includeLargeVolumes 为 false 时跳过超过 2GB 的体。打开工程走这条，避免索引整卷大 SEG-Y。
    void syncSeismicVolumeToDocks(bool includeLargeVolumes = false);
    void attachSections(SeismicMapLink *link);
    void showTimeDepthAlignment(const QStringList &ids);
    void showInterpretationSelection(const QStringList &ids);
    // 时深口径确认后重建井上地震层位道：井上的 '地震层位'/'地震小层' 道与标志层是导入期
    // 按当时口径物化的，口径变了不会自己变。经任务服务跑；无任务服务时同步。note 是
    // 紧随其前已显示、需并入完成提示的说明（如成果依赖恢复提示）。
    void startSeismicStratigraphyRefresh(const QString &note = QString());
    // 连井剖面（well correlation section）：attachWorkflows 内
    // attachSections 之后、m_seismicTaskSvc 就位后调用。store 供剖面编辑
    // 产物落 project.sqlite（井序/连线改接版本化）。
    void attachWellSection(PaleoTaskService *taskSvc,
                           PaleoProjectStore *store = nullptr);
    void clearWellSectionStores();
    // #213：把剖面页的显式解释岩性资产选择表推给测井预测服务（预测输入的
    // 岩性与界面展示同源）。
    void pushLithoSelectionsToPrediction();
    bool bindWellSectionStores(PaleoProjectStore *store, QString *boundPath);
    // UIS-D01：连井剖面即时保存失败要可见，并纳入 maybeSaveProject。
    bool saveWellSectionEdits(QString *error = nullptr);
    // #1650：按 panel + sectionId 落库核心（独立标签与默认 dock 共用）。
    paleo::VoidResult writeWellSectionEdits(WellSectionPanel *panel, const QString &sectionId);
    bool resolveWellSectionEdits(bool *discardChosen = nullptr);
    // #1650：独立剖面标签关闭否决——脏（保存失败未清）时询问重试/放弃/取消。
    bool resolveWellSectionTabClose(const QString &docId);
    // #1660：well_section:<id> 会话恢复——校验节后交由 openWellSectionTab 重开。
    bool canRestoreWellSectionTab(const QString &sectionId) const;
    bool openWellSectionTabDocument(const QString &docId);
    // #1650/#1660：把 well_section:<id> 的恢复/打开/关闭否决包进中央文档宿主。
    void wireWellSectionDocumentHost(WorkspaceDockDocuments::Host &host);
    void wireWellSectionDataTreeAndCommands(QTimer *debounce);
    void refreshWellSectionDataTreeAndFootprints();
    void openWellSectionTab(const QString &sectionId);
    void focusOpenWellSectionTab(const QString &sectionId);
    void syncWellSectionViewVisualStates(const QString &activeSectionId = {});
    void ensureWellSectionVisibleOnMaps(const QString &sectionId);
    SeismicMapLink *m_sectionLink = nullptr;
    SectionWorkbench *m_sectionWorkbench = nullptr; // attachSections 持有（this 父子）
    QPointer<paleo::document::DocumentSession> m_documentSession;
    // 任意剖面捕获工具（R4 信号化，方向 49）：壳持有 SeismicSectionTool——
    // linkage 只发 sectionCaptureRequested 意图。析构在画布存活时先
    // unsetMapTool 再 delete；画布先死则由 destroyed 接线置空（坑序同
    // tst_sectionlifecycle 既有规避：活动工具不可直接 delete）。
    SeismicSectionTool *m_sectionCaptureTool = nullptr;
    // #777：画布 destroyed 接线句柄。该 lambda 写派生类成员
    // m_sectionCaptureTool，必须在本类析构函数体（vptr 仍为派生类）内显式
    // 断开；否则拖到 ~QObject 删画布子对象时才触发会写已降级对象，UBSan 报
    // vptr。析构即断开后，画布先死的正常路径（工程关闭）仍由 lambda 置空。
    QMetaObject::Connection m_sectionCaptureConn;
    PaleoDockWidget *m_wellSectionDock = nullptr;
    WellSectionPanel *m_wellSectionPanel = nullptr;
    WellSectionWorkflow *m_wellSectionWf = nullptr;
    bool m_lithoSyncConnected = false; // #213：岩性选择→预测服务推送已接线
    // #1003/#973 第二批：非拥有——组装根（AppContext 值成员）持有并随工程重绑；
    // 本窗只在 bindWellSectionStores 接上，clearWellSectionStores 置空，不自建。
    metadata::WellSectionStore *m_wellSectionStore = nullptr;
    bool m_wellSectionEditsDirty = false;
    FaultSetStore *m_wellSectionFaultStore = nullptr;
    metadata::WellSectionStore *m_sharedWellSectionStore = nullptr;   // setSharedServices 暂存
    FaultSetStore *m_sharedWellSectionFaultStore = nullptr;           // 同上
    class WellSectionFenceWidget *m_wellSectionFence = nullptr;
    class WellSectionMapBand *m_wellSectionBand = nullptr;
    QHash<QString, bool> m_wellSectionMapVisible;
    QSet<QString> m_publishedWellSectionObjIds;
    bool m_wellSectionDataListWired = false;
    QStringList m_petroPhysWellIds; // 测井计算无头井集（替代已退役隐藏 WellCorrelationPanel）

    QgisCanvasController *m_canvasCtl;
    class WellSitingWorkflow *m_wellSitingWf = nullptr; // 方向34（attachWellSiting 建一次）
    class WellSitingPanel *m_wellSitingPanel = nullptr;
    // #411：在途布点工具——连续点「在地图上放置计划井」时旧工具被 setMapTool
    // 替换而无人删（canvas 不持有 map tool）。
    QPointer<class PaleoCoordinateMapTool> m_sitingPickTool;
    QgisProjectService *m_projectSvc;
    QgisLayerService *m_layerSvc;
    ToolAvailabilityService *m_tools;
    void attachPredictPageTools(PredictPage *predictPage, PredictionWorkflow *pred);
    void publishSeismicMaskAggregate(PredictPage *predictPage, PredictionWorkflow *pred,
                                      const QVariantMap &params);

    SelectionContext *m_selection;

    // 阶段E 发布门重算钩子：attachMapping 安装，attachWorkflows 的
    // validationDone 连接在验证跑完后调它（残差覆盖是门的一条腿）。
    std::function<void()> m_refreshPublishGate;

    StratigraphyWorkflow *m_stratigraphy = nullptr;
    StratigraphyPage *m_stratigraphyPage = nullptr;
    WorkspaceDockDocuments *m_workspaceDocuments = nullptr;
    QTabBar *m_visualizationTabs = nullptr;
    QStackedWidget *m_centerStack = nullptr;   // page0=startup, page1=workspace
    QStackedWidget *m_workspaceStack = nullptr; // page0=画布面，page1=数据面，page2=地层对比
    QPointer<QPushButton> m_newProjectButton;
    QPointer<QPushButton> m_openProjectButton;
    QPointer<QPushButton> m_importFromFolderButton;
    QPointer<QListWidget> m_recentProjectsList;
    QPointer<QLabel> m_mapEmptyState;
    QPointer<QLabel> m_projectSeismicLoadStatus;
    QPointer<QProgressBar> m_projectSeismicLoadProgress;
    PaleoDockWidget *m_dataListDock = nullptr;
    QWidget *m_dataListHost = nullptr;
    DataPreviewTabs *m_previewTabs = nullptr;
    // attachWorkflows/attachWorkbench 建成即登记的工作流页句柄；壳跨页编排只走
    // 类型化 API，不再按页面类/objectName 在对象树里找回同一页。
    QPointer<DataPage> m_dataPage;
    QPointer<PredictPage> m_predictPage;
    QPointer<ConstraintPage> m_constraintPage;
    QPointer<ComposePage> m_composePage;
    QPointer<ValidatePage> m_validatePage;
    QPointer<MappingWorkbenchPage> m_mappingPredictPage;
    bool m_previewMaximized = false;
    PaleoDockWidget *m_leftDock = nullptr;
    OpenViewsPanel *m_openViewsPanel = nullptr;
    ViewOutlineHost *m_viewOutlineHost = nullptr;
    PaleoDockWidget *m_rightDock = nullptr;
    PaleoDockWidget *m_inspectorDock = nullptr;
    WorkspaceInspectorPanel *m_inspectorPanel = nullptr;
    PaleoDockWidget *m_bottomDock = nullptr;
    // ---- wave/layer-platform：左 dock 图层平台（面板 + 档案工具条 + 服务） ----
    LayerTreePanel *m_layerPanel = nullptr;
    QgisLayerProfileService *m_profileSvc = nullptr; // #973：非拥有——组装根注入
    QMetaObject::Connection m_profileAppliedConn;
    bool m_profileMissingWarned = false;
    QPointer<MappingWorkbench> m_workbench; // 编图链三页的测井基础图层保证在场
    class StorageGovernanceController *m_storageGovernance = nullptr;
    paleo::workbench::MappingReferencePanelRegistry *m_referencePanelRegistry = nullptr;
    QgisLabelZOrder *m_labelZOrder = nullptr; // 标注随图层 z 序（labelsWithLayer 打标器）
    LayerPropertiesDialog *m_layerProps = nullptr;
    bool m_profileReplayQueued = false; // 层位切换后的页面档案重放去抖旗标
    seismic::SeismicSectionDockWidget *m_seismicSectionDock = nullptr;
    PaleoUndoGroupRouter *m_undoRouter = nullptr; // #748，QObject 子对象
    QDockWidget *m_seismic3dDock = nullptr;
    seismic::Seismic3DViewPanel *m_seismic3dPanel = nullptr;
    QToolButton *m_statusErrorBtn = nullptr;
    // goal/fault-interpretation：断层管理面板 dock（attachFaults 建一次）
    QDockWidget *m_faultPanelDock = nullptr;
    paleo::fault::FaultManagerPanel *m_faultPanel = nullptr;
    // A-W1/#973：非拥有——属 AppContext（setSharedServices 注入）；窗口不自建，
    // 未注入即空。
    seismic::SeismicTaskService *m_seismicTaskSvc = nullptr;
    PreviewDocService *m_sharedPreviewDoc = nullptr;   // A-W1 组装根共享实例
    seismic::SeismicTaskService *m_sharedSeismicSvc = nullptr;
    paleo::petrophys::PetroPhysTaskService *m_sharedPetroPhysSvc = nullptr; // #973 待装配实例
    QPointer<class PaleoTask> m_seismicOpenTask;
    QString m_seismicOpenPath;
    quint64 m_seismicOpenGeneration = 0;
    // #481 P3-3：本会话已自动装载过的地震体路径——多体工程逐体推进
    //（每次同步装一个），同体不重复触发（防 A/B 轮换互踢）。
    QSet<QString> m_seismicAutoLoadedPaths;
    // goal/petrophysics-logs：测井计算批任务（面板只发意图，编排在此）。
    // #558/#973：非拥有——服务属组装根（AppContext 持有，setSharedServices
    // 暂存、装配时取用）；头面只留前置声明，algorithms/petrophys 链不再经本头扇出。
    paleo::petrophys::PetroPhysTaskService *m_petroPhysSvc = nullptr;
    QPointer<class PaleoTask> m_petroPhysTask;
    bool m_folderImportActive = false; // 文件夹导入期间抑制逐文件开预览标签
    PaleoTaskService *m_taskSvc = nullptr; // attachWorkflows 注入；空 → 导入走同步旧路径
    QPointer<PaleoTask> m_seismicRefreshTask; // 时深重建串行；新请求合并到最新一次
    QString m_seismicRefreshProjectDir;
    QString m_seismicRefreshNote;
    bool m_seismicRefreshQueued = false;
    // #275：attach 期工程未开，projectDir/gpkg 必须调用时经此现取（与
    // rebindRealization 同口径）；按值捕获会得到永久空串/旧工程路径。
    PaleoProjectStore *m_projectStore = nullptr; // attachWorkflows 注入
    QgisEditingService *m_editSvc = nullptr; // attachShellSurfaces 注入；closeEvent 保存/放弃走它
    // #282：脏工程「保存/放弃/取消」询问 seam（nullptr = 模态；测试替身）。
    ProjectSaveAsk m_projectSaveAsk;
    ProjectSaveAsk m_wellSectionSaveAsk; // #1388 连井剖面询问 seam（nullptr = 模态）
    DataImportService *m_importSvc = nullptr; // attachWorkflows 注入；启动页「从工区文件夹新建」用
    // 壳唯一数据门面（W1）：dataPage 属性与 previewTabs 共用同一实例。
    PreviewDocService *m_previewDoc = nullptr;
    DepthConversionWorkflow *m_depthWf = nullptr;
    PropertyModelWorkflow *m_propModelWf = nullptr;
    paleo::fault::FaultInterpretationController *m_propModelFaults = nullptr;
    QDockWidget *m_propModelDock = nullptr;
    PropertyModelPanel *m_propModelPanel = nullptr;
    // #148：地图册批量导出（「智能编图 › 图件输出 › 地图册」），工程关闭时
    // resetProjectScopedState 里 resetProject。
    QDockWidget *m_mapBookDock = nullptr;
    // 方向64：错误呈现层 + 错误历史 dock（attachErrorHub 建）。
    NotificationCenter *m_notifications = nullptr;
    QDockWidget *m_errorHistoryPanelDock = nullptr;
    PaleoMapBookPanel *m_mapBookPanel = nullptr;
    PaleoMapBookController *m_mapBookCtl = nullptr;
    bool m_propModelRunning = false;
    bool m_propModelCancel = false;
    // #85：计算段在任务池 worker 上跑；交接体由 worker 写、finished 回包（GUI）
    // 读。task 是 PaleoTaskService 持有的对象，QPointer 防服务先析构。
    // V2（goal/prop-model-v2）：SGS 多实现 → list（每实现一项；呈现取首实现）。
    QPointer<PaleoTask> m_propModelTask;
    // 方向20：属性建模改由统一 JobRunner 编排（忙则拒绝/取消传播/commit 强制
    // owner 线程都由框架承担）。job 用 shared_ptr 与 commit 段共享同一份交接体
    // —— 共享所有权正是「commit 段回填的登记结果，UI 段能读到」的前提。
    // #558：runner/job/computed 打包进 PropModelRunState（窗口的 QObject 子
    // 对象，懒建；完整类型只在伴生头 paleomainwindow_runners.h 展开）。
    PropModelRunState *m_propModelRun = nullptr;
    // goal/facies-automapping：证据合成 + QA 报告面板（幂等 dock，同
    // attachPropertyModel 形态）。runner 承担忙则拒绝/取消传播/commit 亲和
    //（#558 同上）。
    FaciesMappingWorkflow *m_faciesMappingWf = nullptr;
    QDockWidget *m_faciesMappingDock = nullptr;
    FaciesMappingPanel *m_faciesMappingPanel = nullptr;
    FaciesMappingRunState *m_faciesMappingRun = nullptr;
    // #558 run 状态桥访问点（实现 paleomainwindow_attach_models.cpp）：
    // 懒建（首次使用时挂到本窗口）；cancelPropModelRun 未建时 no-op
    //（= 无在途作业，resetProjectScopedState 早于 attach 也安全）。
    PropModelRunState *propModelRun();
    FaciesMappingRunState *faciesMappingRun();
    void cancelFaciesMappingForProjectSwitch();
    void cancelPropModelRun();
    QPointer<PaleoTask> m_faciesMappingTask;
    bool m_faciesMappingRunning = false;
    void finishFaciesMappingRun(int runGeneration = -1, bool committed = true);
    // 单因素本地方向：准备和发布在界面线程，插值在任务池。
    QPointer<PaleoTask> m_factorTask;
    void finishPropertyModelRun(double overlayAlpha);
    // goal/attr-volume — 属性体 3D 预览就绪 → 喂视口（服务线程已取数烘焙：
    // 三槽属性切片 + 堆叠层体渲染；ok=false 时状态栏报因）。
    void showAttributeVolumeIn3D(
        const seismic::SeismicTaskService::AttributeVolumePreview &preview,
        bool ok, const QString &message);
    FolderImportWorkflow *m_folderImportWf = nullptr;   // W2 文件夹/单文件导入编排
    ProjectOpenWorkflow *m_projectOpenWf = nullptr;     // W2 打开/新建工程编排
    // #973 projectsetup 批：逐次操作编排工厂（组装根注入，非拥有）。
    std::function<ProjectSetupWorkflow *(QObject *)> m_projectSetupWorkflowFactory;
    // #973 wellsection 批：主连井剖面逐面板编排工厂（组装根注入，非拥有）。
    std::function<WellSectionWorkflow *(DataCatalog *, QObject *)> m_wellSectionWorkflowFactory;
    DataGraphWorkflow *m_dataGraphWf = nullptr;         // #973 datagraph 批：资料图谱编排
    DerivationWorkflow *m_derivationWf = nullptr;       // #973 derivation 批：血缘查询编排
    // #973 批3：临时配准编排——非拥有，属组装根（setRegistrationWorkflow
    // 注入，须长于窗口）；空 = 未注入，配准入口明确失败，不再隐式自建。
    RegistrationWorkflow *m_registrationWf = nullptr;
    // #973 批4：realization 集合编排——非拥有，属组装根（setRealizationWorkflow
    // 注入，须长于窗口）；空 = 未注入，派生/差值入口明确失败，不再隐式自建。
    RealizationWorkflow *m_realizationWf = nullptr;
    // #973 MAMCL 批：MAMCL 外部程序编排——非拥有，属组装根（setMamclTool 注入）。
    MamclTool *m_mamclTool = nullptr;
    // #973 批2：网格化/面运算共享编排——非拥有，属组装根（setGriddingWorkflow
    // 注入，须长于窗口）；空 = 未注入，网格化/面运算入口明确失败。
    SurfaceGriddingWorkflow *m_griddingWf = nullptr;
    // attachWorkflows 幂等守卫：该函数每次执行都清栈重建右栏页面、给底栏/
    // 状态栏加面板并往服务对象上叠信号连接，二次执行会重复建 dock/按钮并
    // 遗留悬空引用（后续用例段错误）。测试套件会二次触达同一窗口——
    // 入口早退，见 attachWorkflows 注释。
    bool m_workflowsAttached = false;
    // #999：attachWorkbench 成功后才置位。与 m_workflowsAttached 职责不同，不合并。
    bool m_workbenchAttached = false;
    PaleoDecorationManager *m_decorMgr = nullptr; // D11 临时配准水印等画布装饰
    int m_provisionalLayers = 0;   // 已上图的临时配准图层数（>0 → 水印）
    QString m_currentPage;
    bool m_isProjectReadOnly = false;
    // 工程闸门的 ribbon 动作注册表与跨 ribbon 复用的设计器动作句柄。
    QVector<QPointer<QAction>> m_projectGateActions;
    QPointer<QAction> m_designerAction;
    SubIntervalSelectorBar *m_subIntervalSelectorBar = nullptr;
    WellComposite::WellCompositeDerivedSink *m_wellCompositeDerivedSink = nullptr;
    QPointer<QgsRubberBand> m_horizonFlashBand;
    QPointer<QTimer> m_horizonFlashTimer;

    // ---- #473 拆分段（attachWorkbench 子域接线段）----
    // 入口只留幂等守卫 + 页签构建 + 顺序编排；编排体按子域拆段，私有成员
    // 访问经本类成员函数（同 W4 attachMapping 拆分先例）。图例/上图/参考窗
    //（显示编排域，含参考画布 Qt::white 纸面色 token 例外）留在
    // paleomainwindow_workbench.cpp 的工厂；证据/图谱联动、井预测修订域在 paleomainwindow_workbench_{evidence,wells}.cpp；
    // 命令分发链已迁出为 workbench/mappingworkbenchcommandcontroller（#749）。
    using WorkbenchLegendFn = std::function<void(const QString &)>;
    using WorkbenchShowFn = std::function<bool(const QString &, QString *)>;
    void attachClusterInspector(MappingWorkbench *, const WorkbenchShowFn &);
    bool resolveClusterDrafts();
    bool resolveFaciesDrafts();
    bool resolveCompositeEdits();
    bool resolveInterpretationEdits();
    void wireExtraDocumentHosts(WorkspaceDockDocuments::Host &host);
    bool resolveCompositePaneClose(const QString &paneId, QWidget *content);
    bool resolveCompositeTabClose(const QString &docId);
    bool canRestoreSeismicSectionTab(const QString &sectionId) const;
    bool openSeismicSectionTabDocument(const QString &docId);
    void resetProjectScopedTaskUi();
    int m_faciesMappingGeneration = 0;
    int m_petroPhysGeneration = 0;
    using WorkbenchOpenWellsFn = std::function<void(const QString &)>;
    using WorkbenchBeginEditFn = std::function<bool(const QString &)>;
    // 证据面板/图谱联动接线（_evidence.cpp）。
    void showProjectSaveFeedback();
    bool commitPendingLayer(const QString &nativeId, QString *error);
    bool needsDraftSaveRetry(const QString &id) const;
    void bindWorkbenchSelection(MappingWorkbench *workbench);
    void activateMappingCanvas(MappingWorkbenchPage *page);
    void attachMappingEntries(MappingWorkbench *workbench, MappingWorkbenchPage *page);
    void attachWorkbenchEvidence(EvidenceInteraction *evidence,
                                 const QList<MappingWorkbenchPage *> &pages);
    // 井预测修订域（_wells.cpp）：面板 dock、修订副本自动保存、画布右键
    // 改相菜单；返回句柄沿用原 lambda 局部名，入口侧捕获列表零改动。
    struct WorkbenchWells
    {
        WellPredictionPanel *panel = nullptr;
        QDockWidget *dock = nullptr;
        WorkbenchOpenWellsFn openWells;
        WorkbenchBeginEditFn beginEdit;
    };
    void attachWorkbenchCommands(MappingWorkbench *workbench,
                                 const QList<MappingWorkbenchPage *> &pages,
                                 PaleoEditingToolbar *edit, ConstraintPage *constraint,
                                 const WorkbenchWells &wells, const WorkbenchLegendFn &legend,
                                 const WorkbenchShowFn &show, const WorkbenchShowFn &compare,
                                 const std::shared_ptr<QHash<QString, QString>> &shown);
    WorkbenchWells attachWorkbenchWells(MappingWorkbench *workbench,
                                        PaleoEditingToolbar *edit,
                                        const QList<MappingWorkbenchPage *> &pages,
                                        const WorkbenchLegendFn &legend,
                                        const WorkbenchShowFn &show,
                                        const WorkbenchShowFn &compare);
    // 显示编排域工厂（workbench.cpp 本 TU）：图例 / 上图互斥定位 / 参考窗。
    WorkbenchLegendFn makeWorkbenchLegend(MappingWorkbench *workbench);
    WorkbenchShowFn makeWorkbenchShow(MappingWorkbench *workbench,
                                      const WorkbenchLegendFn &legend,
                                      const std::shared_ptr<QHash<QString, QString>> &shown);
    WorkbenchShowFn makeWorkbenchCompare(MappingWorkbench *workbench);

    // ---- U1 命令宿主（paleomainwindow_commands.cpp）----
    // handler 收触发参数（可勾选动作带 "checked"）；disabledReason 空串 = 可用。
    void bindCommand(const QString &commandId, std::function<void(const QVariantMap &)> handler,
                     std::function<QString()> disabledReason = {});
    QAction *bindActionCommand(QAction *action, const QString &commandId,
                               std::function<void(const QVariantMap &)> handler);
    void bindPreviewMaximizeCommand(QAction *action, QToolButton *button, DataPreviewTabs *preview);
    QAction *routeCommand(QAction *action, const QString &commandId, const QVariantMap &params = {});
    bool triggerCommand(const QString &commandId, const QVariantMap &params = {});
    void bindProjectCommands();      // 文件菜单 / 起始页 / 右键菜单 / 页快捷键的处理器
    void promptOpenProject();        // 起始页「打开工程」与文件菜单同一实现
    void promptNewProjectFromFolder();
    void applyOnlineBasemapPreset(const QString &presetId);
    QVector<CommandLocatorEntry> commandLocatorEntries(); // Ctrl+K 命令过滤器数据面
    void triggerCommandFromLocator(const QString &commandId);
    void wireCompanionRegistry();
    paleo::command::CommandDispatcher *m_commands = nullptr;
    CommandActionBinder *m_commandBinder = nullptr;
    std::unique_ptr<paleo::host::ShellHookRegistry> m_shellHooks;
    QPointer<paleo::workspace::ViewRegistry> m_viewRegistry;
    QPointer<paleo::workspace::ViewLinkageHub> m_linkageHub;
    QPointer<SpatialCompanionLayerRegistry> m_companionRegistry;
  QPointer<QgisSnappingService> m_snappingSvc;
  QPointer<QgisTopologyGuard> m_topologyGuard;
  QPointer<EditingSnappingStrip> m_snappingStrip;
    QPointer<WorkspaceContextBar> m_workspaceContextBar;
    QPointer<WorkspaceStatusBarController> m_statusController;
};

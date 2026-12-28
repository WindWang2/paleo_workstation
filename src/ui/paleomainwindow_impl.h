// 层：视图
#pragma once

// Private Pimpl definition for PaleoMainWindow (included only by paleomainwindow*.cpp).
#include "paleomainwindow.h"
#include "paleodockwidget.h"
#include "../services/seismictaskservice.h"
#include <QDockWidget>
#include <QHash>
#include <QMap>
#include <QPointer>
#include <QVector>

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
namespace seismic {
class SeismicSectionDockWidget;
class Seismic3DViewPanel;
class SeismicTaskService;
}
namespace paleo::petrophys {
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

struct PaleoMainWindow::Impl {
  Impl();
  ~Impl();

  PaleoDockManager *m_dockManager = nullptr;
  paleo::docking::ShellWidgetRegistry *m_widgetRegistry = nullptr;
  paleo::docking::DockHost *m_dockHost = nullptr;
  paleo::chrome::WorkbenchShell *m_workbenchShell = nullptr;
  SeismicMapLink *m_sectionLink = nullptr;
  SectionWorkbench *m_sectionWorkbench = nullptr; // attachSections 持有（this 父子）
  QPointer<paleo::document::DocumentSession> m_documentSession;
  SeismicSectionTool *m_sectionCaptureTool = nullptr;
  QMetaObject::Connection m_sectionCaptureConn;
  PaleoDockWidget *m_wellSectionDock = nullptr;
  WellSectionPanel *m_wellSectionPanel = nullptr;
  WellSectionWorkflow *m_wellSectionWf = nullptr;
  bool m_lithoSyncConnected = false; // #213：岩性选择→预测服务推送已接线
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
  QPointer<class PaleoCoordinateMapTool> m_sitingPickTool;
  QgisProjectService *m_projectSvc;
  QgisLayerService *m_layerSvc;
  ToolAvailabilityService *m_tools;
  SelectionContext *m_selection;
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
  seismic::Seismic3DViewPanel *m_seismic3dPanel = nullptr;
  QToolButton *m_statusErrorBtn = nullptr;
  QDockWidget *m_faultPanelDock = nullptr;
  paleo::fault::FaultManagerPanel *m_faultPanel = nullptr;
  seismic::SeismicTaskService *m_seismicTaskSvc = nullptr;
  PreviewDocService *m_sharedPreviewDoc = nullptr;   // A-W1 组装根共享实例
  seismic::SeismicTaskService *m_sharedSeismicSvc = nullptr;
  paleo::petrophys::PetroPhysTaskService *m_sharedPetroPhysSvc = nullptr; // #973 待装配实例
  QPointer<class PaleoTask> m_seismicOpenTask;
  QString m_seismicOpenPath;
  quint64 m_seismicOpenGeneration = 0;
  QSet<QString> m_seismicAutoLoadedPaths;
  paleo::petrophys::PetroPhysTaskService *m_petroPhysSvc = nullptr;
  QPointer<class PaleoTask> m_petroPhysTask;
  bool m_folderImportActive = false; // 文件夹导入期间抑制逐文件开预览标签
  PaleoTaskService *m_taskSvc = nullptr; // attachWorkflows 注入；空 → 导入走同步旧路径
  QPointer<PaleoTask> m_seismicRefreshTask; // 时深重建串行；新请求合并到最新一次
  QString m_seismicRefreshProjectDir;
  QString m_seismicRefreshNote;
  bool m_seismicRefreshQueued = false;
  PaleoProjectStore *m_projectStore = nullptr; // attachWorkflows 注入
  QgisEditingService *m_editSvc = nullptr; // attachShellSurfaces 注入；closeEvent 保存/放弃走它
  ProjectSaveAsk m_projectSaveAsk;
  ProjectSaveAsk m_wellSectionSaveAsk; // #1388 连井剖面询问 seam（nullptr = 模态）
  DataImportService *m_importSvc = nullptr; // attachWorkflows 注入；启动页「从工区文件夹新建」用
  PreviewDocService *m_previewDoc = nullptr;
  DepthConversionWorkflow *m_depthWf = nullptr;
  PropertyModelWorkflow *m_propModelWf = nullptr;
  paleo::fault::FaultInterpretationController *m_propModelFaults = nullptr;
  PropertyModelPanel *m_propModelPanel = nullptr;
  NotificationCenter *m_notifications = nullptr;
  QDockWidget *m_errorHistoryPanelDock = nullptr;
  PaleoMapBookPanel *m_mapBookPanel = nullptr;
  PaleoMapBookController *m_mapBookCtl = nullptr;
  bool m_propModelRunning = false;
  bool m_propModelCancel = false;
  QPointer<PaleoTask> m_propModelTask;
  PropModelRunState *m_propModelRun = nullptr;
  FaciesMappingWorkflow *m_faciesMappingWf = nullptr;
  FaciesMappingPanel *m_faciesMappingPanel = nullptr;
  FaciesMappingRunState *m_faciesMappingRun = nullptr;
  QPointer<PaleoTask> m_faciesMappingTask;
  bool m_faciesMappingRunning = false;
  QPointer<PaleoTask> m_factorTask;
  FolderImportWorkflow *m_folderImportWf = nullptr;   // W2 文件夹/单文件导入编排
  ProjectOpenWorkflow *m_projectOpenWf = nullptr;     // W2 打开/新建工程编排
  std::function<ProjectSetupWorkflow *(QObject *)> m_projectSetupWorkflowFactory;
  std::function<WellSectionWorkflow *(DataCatalog *, QObject *)> m_wellSectionWorkflowFactory;
  DataGraphWorkflow *m_dataGraphWf = nullptr;         // #973 datagraph 批：资料图谱编排
  DerivationWorkflow *m_derivationWf = nullptr;       // #973 derivation 批：血缘查询编排
  RegistrationWorkflow *m_registrationWf = nullptr;
  RealizationWorkflow *m_realizationWf = nullptr;
  MamclTool *m_mamclTool = nullptr;
  SurfaceGriddingWorkflow *m_griddingWf = nullptr;
  bool m_workflowsAttached = false;
  bool m_workbenchAttached = false;
  PaleoDecorationManager *m_decorMgr = nullptr; // D11 临时配准水印等画布装饰
  int m_provisionalLayers = 0;   // 已上图的临时配准图层数（>0 → 水印）
  QString m_currentPage;
  bool m_isProjectReadOnly = false;
  QVector<QPointer<QAction>> m_projectGateActions;
  QPointer<QAction> m_designerAction;
  SubIntervalSelectorBar *m_subIntervalSelectorBar = nullptr;
  WellComposite::WellCompositeDerivedSink *m_wellCompositeDerivedSink = nullptr;
  QPointer<QgsRubberBand> m_horizonFlashBand;
  QPointer<QTimer> m_horizonFlashTimer;
  int m_faciesMappingGeneration = 0;
  int m_petroPhysGeneration = 0;
  paleo::command::CommandDispatcher *m_commands = nullptr;
  CommandActionBinder *m_commandBinder = nullptr;
  std::unique_ptr<paleo::host::ShellHookRegistry> m_shellHooks;
  QPointer<paleo::workspace::ViewRegistry> m_viewRegistry;
  QPointer<paleo::workspace::ViewLinkageHub> m_linkageHub;
  QPointer<SpatialCompanionLayerRegistry> m_companionRegistry;
  QPointer<QgisSnappingService> m_snappingSvc;
  QPointer<QgisTopologyGuard> m_topologyGuard;
  QPointer<EditingSnappingStrip> m_snappingStrip;
  QPointer<WorkspaceStatusBarController> m_statusController;
};

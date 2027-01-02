// 层：视图
#pragma once

#include "domain/paleoexport.h"
#include "domain/workspace/viewlinkageevent.h"
#include "notifications/paleonotify.h"
#include "../domain/importrows.h"
#include "../domain/result.h"
#include "../qgis/commandlocatorentry.h"
#include "../services/seismictaskservice.h"
#include "workspacedockdocuments.h"
#include <QHash>
#include <QMainWindow>
#include <QString>
#include <QStringList>
#include <QVector>
#include <functional>
#include <memory>

class QDockWidget;
class PaleoDockWidget;
namespace paleo::document { class DocumentSession; }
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
class AiAssistDock;
class QAction;
class QBoxLayout;
class QMenu;
class QLabel;
class QTimer;
class QToolButton;
class QgisCanvasController;
class QgisProjectService;
class QgisLayerService;
class QgisLayerProfileService;
class ToolAvailabilityService;
class ErrorHub;
class SelectionContext;
class QgsMapLayer;
class QgsLayoutItemMap;
class QgsLayout;
class PaleoLayoutDesignerShell;
class PaleoUndoGroupRouter; // #748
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
}
namespace paleo::workspace {
class ActiveViewTracker;
class ViewRegistry;
class ViewLinkageHub;
struct ViewOpenRequest;
}
class SpatialCompanionLayerRegistry;
namespace WellComposite {
class WellCompositePanel;
class WellCompositeDerivedSink;
}
class StratigraphyWorkflow;
class WorkspaceDockDocuments;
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
struct PropModelRunState;
struct FaciesMappingRunState;
class FaciesMappingWorkflow;
class FolderImportWorkflow;
class ProjectOpenWorkflow;
class ProjectSetupWorkflow;
class DataGraphWorkflow;
class DerivationWorkflow;
class MamclTool;
class RegistrationWorkflow;
class SurfaceGriddingWorkflow;
class SeismicMapLink;
class QgisProcessingService;
class QgisLayoutService;
class QgisEditingService;
class QgisSnappingService;
class QgisTopologyGuard;
class PaleoProjectStore;
class PaleoTaskService;
class PaleoEditingToolbar;
class DataPage;
class PredictPage;
class ConstraintPage;
class ComposePage;
class ValidatePage;
class WellSectionPanel;
class MappingWorkbenchPage; // #473：attachWorkbench 子域接线段的参数面
class WellPredictionPanel;  // #473：井预测修订域句柄（WorkbenchWells）
class EvidenceInteraction;  // #473：证据域接线段参数（原 attachWorkbench 内联声明）
namespace metadata {
class WellSectionStore;
}
class FaultSetStore;
class WellSectionWorkflow;
class LayerPropertiesDialog;
class QCloseEvent;
class QContextMenuEvent;
class QPoint;
class CommandActionBinder;
namespace paleo::command {
class CommandDispatcher;
}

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
    void showPage(const QString &pageId);
    QString currentPage() const;
    void showAttributeTable(const QString &layerId);
    LayerPropertiesDialog *layerPropertiesDialog() const;
    void openDataGraph(const QString &assetId = {}, const QString &versionId = {},
                       const QString &entityId = {}, bool lineage = false);
    void openTaskCenter();
    void showStartup();
    void onProjectOpened();
    void refreshMappingHorizons();
    void resetProjectScopedState();
    bool maybeSaveProject()
    {
        bool wsDiscard = false;
        QStringList layerDiscard;
        if (!maybeSaveProjectChain(&wsDiscard, &layerDiscard)) return false;
        if (wsDiscard) applyWellSectionEditDiscards();
        applyLayerEditDiscards(layerDiscard);
        return true;
    }
    bool maybeSaveProjectChain(bool *wellSectionDiscard,
                               QStringList *layerDiscard);
    void applyWellSectionEditDiscards();
    void applyLayerEditDiscards(const QStringList &layerIds);
    bool resolveDirtyLayerEdits(QStringList *discardRollback = nullptr);
    using ProjectSaveAsk =
        std::function<PaleoNotify::SaveChoice(const QString &title,
                                              const QString &text)>;
    void setProjectSaveAskForTesting(const ProjectSaveAsk &ask);
    void setWellSectionSaveAskForTesting(const ProjectSaveAsk &ask);
    void setWellSectionEditsDirtyForTesting(bool dirty);
    void refreshCorrelationWells();
    QStringList petroPhysWellIds() const;
    void setPetroPhysWellIdsForTesting(const QStringList &ids);
    void setProjectReadOnly(bool readOnly);
    bool isProjectReadOnly() const;
    bool saveProjectThroughStore(PaleoProjectStore *store = nullptr, QString *error = nullptr);
    bool openPath(const QString &path);
    paleo::command::CommandDispatcher *commandDispatcher();
    CommandActionBinder *commandBinder();
    FolderImportWorkflow *folderImportWorkflow();
    paleo::host::ShellHookRegistry *shellHooks();
    paleo::docking::ShellWidgetRegistry *widgetRegistry() const;
    paleo::docking::DockHost *dockHost() const;
    WorkspaceDockDocuments *workspaceDocuments() const;
    paleo::chrome::WorkbenchShell *workbenchShell() const;
    bool isWorkbenchShellActive() const;
    void refreshWorkbenchShellCommands();
    paleo::workspace::ViewRegistry *viewRegistry();
    paleo::workspace::ViewLinkageHub *linkageHub();
    paleo::workspace::ActiveViewTracker *activeViewTracker();
    void setCompanionLayerRegistry(SpatialCompanionLayerRegistry *registry);
  void setEditingServices(QgisSnappingService *snappingSvc, QgisTopologyGuard *topologyGuard);
    void syncWorkspaceContextBar();
    void switchWorkbenchModuleContext(const QString &page);
    QString openWorkspaceView(const paleo::workspace::ViewOpenRequest &request,
                              const QString &explicitDocId = {},
                              const QString &titleOverride = {},
                              paleo::docking::DockSide splitSide = paleo::docking::DockSide::Center,
                              const QString &splitAnchorId = {});
    void openAssetWithView(const QString &assetId, const QString &viewTypeId);
    bool openPaleogeographicMapForEditing(const QString &assetId = {});
    void openReferenceOverlayDialog();
    void openSplitMap2DView(const QString &title = {});
    void openAssetSplitRight(const QString &assetId);
    void openReferenceSplitPicker();
    void openCompositePreset(const QString &presetId);
    void applyWorkspaceLayoutPreset(const QString &presetId);
    void resetWorkspaceLayout();
    void tearOffCurrentTab();
    void openWorkspaceInspector();
    PaleoUndoGroupRouter *undoRouter();
    void setBeforeDestroyCallback(std::function<void()> cb);
    void saveWindowState();
    void restoreWindowState();
    void saveCanvasExtent();
    void restoreCanvasExtent();
    void saveProjectDockLayout();
    int restoreViewSession(quint64 openedSession);
    void attachWorkbench(MappingWorkbench *workbench, class EvidenceInteraction *evidence = nullptr);
    bool isWorkbenchAttached() const;
    MappingWorkbenchPage *currentWorkbenchPage() const;
    void attachDepthConversion(DepthConversionWorkflow *depth);
    void attachPropertyModel(PropertyModelWorkflow *wf,
                             paleo::fault::FaultInterpretationController *faults = nullptr);
    void attachFaciesMapping(FaciesMappingWorkflow *wf);
    void attachAiAssistant(class AiChatController *controller);
    class AgentNavigationAdapter *attachAgentNavigation(class SelectionContext *selection,
                                                        class WellMapLink *wellLink);
    class AgentWellDisplayAdapter *attachAgentWellDisplay();
    class AgentSeismicDisplayAdapter *attachAgentSeismicDisplay();
    class AgentSeismic3DDisplayAdapter *attachAgentSeismic3DDisplay();
    class AgentWellSectionDisplayAdapter *attachAgentWellSectionDisplay();
    bool loadWellSectionIntoPanel(WellSectionPanel *panel, const QString &sectionId);
    void attachFaults(paleo::fault::FaultInterpretationController *controller);
    void attachWellSiting(class WellSitingWorkflow *wf);
    void attachErrorHub(ErrorHub *hub);
    void showErrorHistory();
    void attachDocumentSession(paleo::document::DocumentSession *session);
    void setLayerProfileService(QgisLayerProfileService *service);
    void setSharedServices(PreviewDocService *previewDoc,
                           seismic::SeismicTaskService *seismicSvc,
                           paleo::petrophys::PetroPhysTaskService *petroPhysSvc,
                           metadata::WellSectionStore *wellSectionStore,
                           FaultSetStore *wellSectionFaultStore);
    void setStorageGovernanceController(class StorageGovernanceController *controller);
    void setGriddingWorkflow(SurfaceGriddingWorkflow *workflow);
    void setRegistrationWorkflow(RegistrationWorkflow *workflow);
    void setRealizationWorkflow(RealizationWorkflow *workflow);
    void setMamclTool(MamclTool *tool);
    void setFolderImportWorkflow(FolderImportWorkflow *workflow);
    void setProjectOpenWorkflow(ProjectOpenWorkflow *workflow);
    void setDataGraphWorkflow(DataGraphWorkflow *workflow);
    void setDerivationWorkflow(DerivationWorkflow *workflow);
    void setGraphWorkflows(DataGraphWorkflow *graphWorkflow, DerivationWorkflow *derivationWorkflow);
    void setProjectSetupWorkflowFactory(const std::function<ProjectSetupWorkflow *(QObject *)> &factory);
    void setWellSectionWorkflowFactory(const std::function<WellSectionWorkflow *(DataCatalog *, QObject *)> &factory);
    void setWellCompositePanelConfigurator(
        const std::function<void(WellComposite::WellCompositePanel *)> &configurator);
    void refreshSubIntervalProjectResults();
    WellComposite::WellCompositeDerivedSink *wellCompositeDerivedSink() const;
signals:
    void projectReadOnlyChanged(bool readOnly);
private:
    void teardownSectionCaptureTool();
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
    void attachMapping(MappingWorkflow *mapping, MapVersionController *versions,
                       MapVersionStore *versionStore, ProjectDataFacade *projectData,
                       DataCatalog *catalog = nullptr);
    void attachPaleomapLibrary(DataPage *page);
    void wireDataImportRequests(DataPage *dataPage, DataImportService *importSvc, DataPreviewTabs *preview);
    void attachProjectDashboard(DataPage *dataPage, DataPreviewTabs *preview);
    void attachDataProjectOpen(DataPage *dataPage);
    void attachDataListLinkage(DataPage *dataPage);
    void registerLinkageView(paleo::workspace::ViewLinkageHub *hub, const QString &activeInstanceId,
                             paleo::workspace::LinkageChannel defaultChannel);
    void setImportToolsEnabled(bool enabled);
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
    void pinLayoutTheme(QgsLayoutItemMap *mapItem, const QString &pageId);
    bool revealDeclaredLayer(const QString &layerId, bool zoomTo);
    void showDrawnConstraintLines(const QString &horizon);
    void attachConstraintDrawController(ConstraintPage *constraintPage, ConstraintWorkflow *constraint);
    void showRealizationLayer(const QString &layerId, const QString &badgeTitle,
                              const QString &badgeSub);
    void showRealizationMember(const QString &setId, int index);
    void showRealizationStat(const QString &setId, const QString &token);
    // 壳面（locator/保存/底栏面板/处理算法/编辑条/图件设计）；返回编辑条
    // 逻辑宿主供 setupContextToolbar 镜像。
    PaleoEditingToolbar *attachShellSurfaces(PaleoProjectStore *store,
                                             QgisProcessingService *procSvc,
                                             QgisEditingService *editSvc,
                                             QgisLayoutService *layoutSvc,
                                             PaleoTaskService *taskSvc);
    void bindUndoGroup(PaleoEditingToolbar *edit);
    void updateUndoProjectGate(bool readOnly);
    void resetUndoFocus();
    PaleoLayoutDesignerShell *newLayoutShell(QgsLayout *layout);
    PaleoLayoutDesignerShell *openLayoutDesigner(QgsLayout *layout);
    void presentLayoutShell(PaleoLayoutDesignerShell *shell);
    void attachMapBookSurface();
    void attachReleasePanel(PaleoProjectStore *store);
    void attachMappingPublishGate(ComposePage *composePage, MapVersionController *versions,
                                  MapVersionStore *versionStore, ProjectDataFacade *projectData,
                                  DataCatalog *catalog);
    void attachMappingExport(ComposePage *composePage, MappingWorkflow *mapping,
                             MapVersionStore *versionStore, ProjectDataFacade *projectData,
                             DataCatalog *catalog);
    void attachMappingVersions(ComposePage *composePage, MapVersionController *versions);
    seismic::SeismicSectionDockWidget *seismicSectionDock() const;
    seismic::Seismic3DViewPanel *seismic3dPanel() const;
    QAction *errorHistoryAction() const;
  protected:
    void closeEvent(QCloseEvent *event) override;
    void contextMenuEvent(QContextMenuEvent *event) override;
  private:
    void installWorkbenchShellChrome();
    void syncWorkbenchShellState();
    void buildShell();
    // 命令与菜单骨架：五流程页签命令、地层对比命令、「文件」/「在线底图」/「帮助」菜单。
    // 页面板命令动作在 attachWorkflows 末尾由 setupContextToolbar 补充绑定。
    void setupWorkbenchMenus();
    void buildGlobalCommandMenus();
    void buildVisualizationWorkspace();
    void setupWorkspaceDockHost(QWidget *hostParent, QBoxLayout *visualLayout);
    void buildCenterArea();
    void buildLayerTreeDock();
    void buildPageDocks();
    void buildStatusBar();
    void buildCoordinateTools(class QLabel *coordLabel);
    void wireErrorHubStatus();
    void registerPageShortcuts();
    void buildWorkspaceInspectorDock();
    void syncInspectorSelection();
    PaleoDockWidget *prepareMappingReferenceDock();
    bool showMappingReference(const QString &layerId, QString *error);
    void setupContextToolbar(DataPage *data, PredictPage *predict, ConstraintPage *constraint,
                           ComposePage *compose, ValidatePage *validate,
                           PaleoEditingToolbar *editTb);
    void addEditingCommands(PaleoEditingToolbar *editTb);
    void buildConstraintCommands(ConstraintPage *constraint,
                                 PaleoEditingToolbar *editTb, const QList<QAction *> &shared);
    void addEditingSettingsMenu(QMenu *menu, PaleoEditingToolbar *editTb);
    void addDataImportCommands(DataPage *data);
    QAction *registerProjectGateAction(QAction *action);
    void bindSeismicViewCommands();
    void bindEditingCommands(PaleoEditingToolbar *editTb);
    void attachFaciesDisplayControls(MappingWorkbench *workbench);
    void showPanelMenu(const QPoint &globalPos);
    void setDarkThemeEnabled(bool dark);
    void reapplyThemeChrome();
    void setCompactDensityEnabled(bool compact);
    void updateWindowTitle();
    void wireWorkspaceTaskStatus(PaleoTaskService *taskSvc);
    void syncTaskStatus();
    void applyCurrentPageProfile();
    void runFolderImport(DataImportService *svc);
    void runNewProject(const QString &sourceRoot = {}, bool supplement = false);
    void attachProjectSetupAction(QMenu *menu);
    void buildFileMenu();
    void runFolderImportAt(DataImportService *svc, const QString &dir, const QString &kind = {});
    void runFilesImportAt(DataImportService *svc, const QStringList &paths, const QString &kind = {});
    void pickOriginalPackage(quint64 session);
    using FileImportReport = std::function<void(const QVector<FolderRowResult> &, const QString &, bool)>;
    void confirmFileImport(const QStringList &paths, const QVector<FolderPreviewRow> &preview,
                           const QString &kind, quint64 session, const FileImportReport &report = {});
    void wireAgentFileImport(AiAssistDock *dock);
    QString agentImportUnavailableReason() const;
    ProjectOpenWorkflow *projectOpenWorkflow();
    void stampSourceArea(const QString &dir, const QVariantMap &stats);
    void applyProvisionalRegistration(const QString &assetId,
                                      const QVariantMap &params);
    void flashHorizonLayer(QgsMapLayer *layer);
    void syncSeismicVolumeToDocks(bool includeLargeVolumes = false);
    void attachSections(SeismicMapLink *link);
    void showTimeDepthAlignment(const QStringList &ids);
    void showInterpretationSelection(const QStringList &ids);
    void startSeismicStratigraphyRefresh(const QString &note = QString());
    void attachWellSection(PaleoTaskService *taskSvc,
                           PaleoProjectStore *store = nullptr);
    void clearWellSectionStores();
    void pushLithoSelectionsToPrediction();
    bool bindWellSectionStores(PaleoProjectStore *store, QString *boundPath);
    bool saveWellSectionEdits(QString *error = nullptr);
    paleo::VoidResult writeWellSectionEdits(WellSectionPanel *panel, const QString &sectionId);
    bool resolveWellSectionEdits(bool *discardChosen = nullptr);
    bool resolveWellSectionTabClose(const QString &docId);
    bool canRestoreWellSectionTab(const QString &sectionId) const;
    bool openWellSectionTabDocument(const QString &docId);
    void wireWellSectionDocumentHost(WorkspaceDockDocuments::Host &host);
    void wireWellSectionDataTreeAndCommands(QTimer *debounce);
    void refreshWellSectionDataTreeAndFootprints();
    void openWellSectionTab(const QString &sectionId);
    void focusOpenWellSectionTab(const QString &sectionId);
    void syncWellSectionViewVisualStates(const QString &activeSectionId = {});
    void ensureWellSectionVisibleOnMaps(const QString &sectionId);
    void attachPredictPageTools(PredictPage *predictPage, PredictionWorkflow *pred);
    void publishSeismicMaskAggregate(PredictPage *predictPage, PredictionWorkflow *pred,
                                      const QVariantMap &params);
    PropModelRunState *propModelRun();
    FaciesMappingRunState *faciesMappingRun();
    void cancelFaciesMappingForProjectSwitch();
    void cancelPropModelRun();
    void finishFaciesMappingRun(int runGeneration = -1, bool committed = true);
    void finishPropertyModelRun(double overlayAlpha);
    void showAttributeVolumeIn3D(
        const seismic::SeismicTaskService::AttributeVolumePreview &preview,
        bool ok, const QString &message);
    using WorkbenchLegendFn = std::function<void(const QString &)>;
    using WorkbenchShowFn = std::function<bool(const QString &, QString *)>;
    void attachClusterInspector(MappingWorkbench *, const WorkbenchShowFn &);
    bool resolveClusterDrafts();
    bool resolveFaciesDrafts();
    bool resolveCompositeEdits();
    bool resolveInterpretationEdits();
    void wireExtraDocumentHosts(WorkspaceDockDocuments::Host &host);
    void ensureWorkspaceViewFactoriesRegistered();
    bool resolveCompositePaneClose(const QString &paneId, QWidget *content);
    bool resolveCompositeTabClose(const QString &docId);
    bool canRestoreSeismicSectionTab(const QString &sectionId) const;
    bool openSeismicSectionTabDocument(const QString &docId);
    void resetProjectScopedTaskUi();
    using WorkbenchOpenWellsFn = std::function<void(const QString &)>;
    using WorkbenchBeginEditFn = std::function<bool(const QString &)>;
    void showProjectSaveFeedback();
    bool commitPendingLayer(const QString &nativeId, QString *error);
    bool needsDraftSaveRetry(const QString &id) const;
    void bindWorkbenchSelection(MappingWorkbench *workbench);
    void activateMappingCanvas(MappingWorkbenchPage *page);
    void attachMappingEntries(MappingWorkbench *workbench, MappingWorkbenchPage *page);
    void attachWorkbenchEvidence(EvidenceInteraction *evidence,
                                 const QList<MappingWorkbenchPage *> &pages);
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
    WorkbenchLegendFn makeWorkbenchLegend(MappingWorkbench *workbench);
    WorkbenchShowFn makeWorkbenchShow(MappingWorkbench *workbench,
                                      const WorkbenchLegendFn &legend,
                                      const std::shared_ptr<QHash<QString, QString>> &shown);
    WorkbenchShowFn makeWorkbenchCompare(MappingWorkbench *workbench);
    void bindCommand(const QString &commandId, std::function<void(const QVariantMap &)> handler,
                     std::function<QString()> disabledReason = {});
    QAction *bindActionCommand(QAction *action, const QString &commandId,
                               std::function<void(const QVariantMap &)> handler);
    void bindPreviewMaximizeCommand(QAction *action, QToolButton *button, DataPreviewTabs *preview);
    QAction *routeCommand(QAction *action, const QString &commandId, const QVariantMap &params = {});
    bool triggerCommand(const QString &commandId, const QVariantMap &params = {});
    void bindProjectCommands();
    void promptOpenProject();
    void promptNewProjectFromFolder();
    void applyOnlineBasemapPreset(const QString &presetId);
    QVector<CommandLocatorEntry> commandLocatorEntries();
    void triggerCommandFromLocator(const QString &commandId);
    void wireCompanionRegistry();
    struct Impl;
    std::unique_ptr<Impl> m_impl;
};

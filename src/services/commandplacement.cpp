// 层：数据
// services/commandplacement.cpp — 见 commandplacement.h。
#include "commandplacement.h"

#include "commandspec.h"

#include <QMutex>
#include <QMutexLocker>
#include <QSet>

#include <algorithm>

namespace paleo::command {
namespace {

using RM = RibbonButtonMode;

struct Row {
  const char *commandId;
  const char *moduleId;
  int shellSurfaces;
  const char *shellGroup;
  int order;
  const char *ribbonCategoryId = "";
  const char *ribbonPanel = "";
  const char *actionName = "";
  const char *iconName = "";
  RM ribbonMode = RM::None;
  const char *mirrorButton = "";
  bool editModeOnly = false;
  bool projectGate = false;
  bool primaryRun = false;
  bool initiallyVisible = true;
  const char *ownerPluginId = "";
  const char *uiText = "";
  const char *uiTooltip = "";
};

constexpr const char *kStrataCat = "correlation";
constexpr const char *kDataImportPanel = "ribbonPanel.data.import";
constexpr const char *kDataListPanel = "ribbonPanel.data.list";
constexpr const char *kDataPreviewPanel = "ribbonPanel.data.preview";
constexpr const char *kDataSeismicPanel = "ribbonPanel.data.seismic";
constexpr const char *kCorrFlowPanel = "ribbonPanel.correlation.flow";
constexpr const char *kCorrEditPanel = "ribbonPanel.correlation.edit";
constexpr const char *kCorrViewPanel = "ribbonPanel.correlation.view";
constexpr const char *kPredictComparePanel = "ribbonPanel.predict.compare";
constexpr const char *kNavPanel = "ribbonNavPanel";
constexpr const char *kConstraintLinesPanel = "ribbonPanel.constraint.constraints";
constexpr const char *kConstraintMorePanel = "ribbonPanel.constraint.more";
constexpr const char *kComposeChainPanel = "ribbonPanel.compose.chain";
constexpr const char *kComposeSourceSinkPanel = "ribbonPanel.compose.sourcesink";
constexpr const char *kComposeOutputPanel = "ribbonPanel.compose.output";
constexpr const char *kEditPanel = "ribbonEditPanel";
constexpr const char *kEditSessionPanel = "ribbonEditSessionPanel";

// 全量映射：11 条工程/文件菜单 + 5 条活动栏 + 104 条原 SurfaceRibbon + 4 条其他 UI 命令。
// 注意：uiText/uiTooltip 仅在界面短标签与 CommandSpec::title 不同时填写，且源串已在
// translations/*.ts 中存在（避免新增未翻译字面量）。
const Row kRows[] = {
    // ---- 工程 / 文件菜单（ShellProjectMenu）----
    {"project.new", "project", ShellProjectMenu, "project.lifecycle", 10, "file", "fileMenu",
     "fileNewProjectAction", "mActionFileNew.svg", RM::MenuOnly, "", false, false, false, true, "",
     "新建工程(&N)…"},
    {"project.open", "project", ShellProjectMenu, "project.lifecycle", 20, "file", "fileMenu",
     "fileOpenProjectAction", "mActionFileOpen.svg", RM::MenuOnly, "", false, false, false, true, "",
     "打开工程(&O)…"},
    {"project.newFromFolder", "project", ShellProjectMenu, "project.lifecycle", 30, "file", "fileMenu",
     "fileNewFromFolderAction", "mIconFolderOpen.svg", RM::MenuOnly, "", false, false, false, true, "",
     "从工区文件夹新建(&I)…"},
    {"project.save", "project", ShellProjectMenu | ShellTitleBar, "project.lifecycle", 40,
     "file", "fileMenu", "projectSaveAction", "mActionFileSave.svg", RM::MenuOnly, "", false, true},
    {"project.sources", "project", ShellProjectMenu, "project.config", 50,
     "file", "fileMenu", "projectSetupAction", "", RM::MenuOnly, "", false, true},
    {"project.copyToDataVolume", "project", ShellProjectMenu, "project.config", 60,
     "file", "fileMenu", "projectCopyToDataVolumeAction", "", RM::MenuOnly, "", false, true},
    {"project.mapSettings", "project", ShellProjectMenu, "project.config", 70, "file", "fileMenu",
     "projectMapSettingsAction", "mActionMapSettings.svg", RM::MenuOnly, "", false, false, false, true, "",
     "工程坐标与底图…"},
    {"project.coordinateTools", "project", ShellProjectMenu, "project.config", 80, "file", "fileMenu",
     "fileCoordinateToolsAction", "mActionMapSettings.svg", RM::MenuOnly, "", false, false, false, true, "",
     "QGIS 坐标工具…"},
    {"project.basemap.online", "project", ShellProjectMenu, "project.config", 90,
     "file", "onlineBasemapPresetsMenu", "onlineBasemapPreset", "", RM::MenuOnly},
    {"project.home", "project", ShellProjectMenu, "project.app", 100, "file", "fileMenu",
     "fileStartPageAction", "mIconFolderHome.svg", RM::MenuOnly, "", false, false, false, true, "",
     "起始页(&H)"},
    {"app.quit", "project", ShellProjectMenu, "project.app", 110, "file", "fileMenu",
     "fileQuitAction", "mActionFileExit.svg", RM::MenuOnly, "", false, false, false, true, "",
     "退出(&X)"},

    // ---- 活动栏五流程切换（Ctrl+1..5）----
    {"view.stage.data", "data", ShellActivityBar, "module.nav", 10},
    {"view.stage.correlation", "correlation", ShellActivityBar, "module.nav", 20},
    {"view.stage.predict", "predict", ShellActivityBar, "module.nav", 30},
    {"view.stage.seismic", "seismic", ShellActivityBar, "module.nav", 40},
    {"view.stage.compose", "compose", ShellActivityBar, "module.nav", 50},

    // ---- 打开任务视图（view.open.*，8 条原 SurfaceRibbon + 1 条 VDB 传输记录）----
    {"view.open.data", "data", ShellSidebarTask | ShellContextToolbar, "data.views", 10,
     "data", "ribbonPanel.data.views", "ribbonOpenTask.data.data", "mActionOpenTable.svg", RM::Large,
     "", false, false, false, true, "", "打开数据视图",
     "打开当前工程的数据列表与资料预览。"},
    {"view.open.vdbDownload", "data", ShellSidebarAction, "data.import.vdb", 90,
     "data", kDataImportPanel, "ribbonOpenTask.data.vdbDownload", "mActionArrowDown.svg", RM::Large,
     "", false, false, false, false, "paleo.vdb", "VDB 下载",
     "打开 VDB 数据下载对话框，从 VDB 下载井筒数据到当前工程。"},
    {"view.open.vdbUpload", "data", ShellSidebarAction, "data.import.vdb", 100,
     "data", kDataImportPanel, "ribbonOpenTask.data.vdbUpload", "mActionArrowUp.svg", RM::Large,
     "", false, false, false, false, "paleo.vdb", "VDB 上传",
     "打开 VDB 数据上传对话框，把当前工程的井筒数据上传到 VDB。"},
    {"view.open.vdbTransfers", "data", ShellSidebarAction, "data.import.vdb", 110,
     "", "", "", "mActionHistory.svg", RM::None, "", false, false, false, true, "paleo.vdb"},
    {"view.open.correlation", "correlation", ShellSidebarTask, "corr.views", 10,
     kStrataCat, "ribbonPanel.correlation.views", "ribbonOpenTask.correlation.correlation",
     "mActionElevationProfile.svg", RM::Large, "", false, false, false, true, "", "打开地层对比",
     "打开中央标签上的「地层对比」面：旋回划分与原生连井曲线、分层结果。与「连井剖面」文档不是同一视图。"},
    {"view.open.wellPrediction", "predict", ShellSidebarTask | ShellContextToolbar, "predict.tasks", 10,
     "predict", "ribbonPanel.predict.tasks", "ribbonOpenTask.predict.predictwell_log_facies",
     "mIconPointLayer.svg", RM::Large, "", false, false, false, true, "", "井预测",
     "按当前地层预测井的相分类并保存井预测结果。"},
    {"view.open.singleFactor", "predict", ShellSidebarTask | ShellContextToolbar, "predict.tasks", 20,
     "predict", "ribbonPanel.predict.tasks", "ribbonOpenTask.predict.constraint",
     "mActionNewMap.svg", RM::Large, "", false, false, false, true, "", "编制单因素图",
     "按当前地层选择单因素方法，编制对应图件。"},
    {"view.open.seismicFacies", "seismic", ShellSidebarTask | ShellContextToolbar, "seismic.tasks", 10,
     "seismic", "ribbonPanel.seismic.tasks", "ribbonOpenTask.seismic.predictseismic_facies",
     "mIconRasterLayer.svg", RM::Large, "", false, false, false, true, "", "地震相预测",
     "预测地震相并生成面状结果。"},
    {"view.open.validate", "compose", ShellOutputMenu, "output.validate", 60,
     "validate", "", "ribbonToValidateAction", "mActionSharingExport.svg", RM::Small,
     "", false, false, false, true, "", "送交验证",
     "切到验证页，用井点残差检查当前成果"},

    // ---- 地层对比流程与工具（13 条原 SurfaceRibbon）----
    {"stratigraphy.cluster", "correlation", ShellSidebarTask | ShellContextToolbar, "strat.flow", 10,
     kStrataCat, kCorrFlowPanel, "ribbonStratigraphy.stratigraphy.cluster", "mActionSplitFeatures.svg",
     RM::Large, "", false, false, false, true, "", "①井群聚类",
     "第一步：按相似性把井分组（人工旋回+GR+PACE）——同组的井才可以连井对比。"},
    {"stratigraphy.framework", "correlation", ShellSidebarTask | ShellContextToolbar, "strat.flow", 20,
     kStrataCat, kCorrFlowPanel, "ribbonStratigraphy.stratigraphy.framework", "mActionAddRasterLayer.svg",
     RM::Large, "", false, false, false, true, "", "②大层框架",
     "第二步：计算区域界面（T70/T72/T73/T80），建立大层框架。"},
    {"stratigraphy.sequence", "correlation", ShellSidebarTask | ShellContextToolbar, "strat.flow", 30,
     kStrataCat, kCorrFlowPanel, "ribbonStratigraphy.stratigraphy.sequence", "mActionSplitParts.svg",
     RM::Large, "", false, false, false, true, "", "③框架内层序",
     "第三步：按统一模板在框架内划分旋回层序。"},
    {"stratigraphy.crosswell", "correlation", ShellSidebarTask | ShellContextToolbar, "strat.flow", 40,
     kStrataCat, kCorrFlowPanel, "ribbonStratigraphy.stratigraphy.crosswell", "mActionJoinLines.svg",
     RM::Large, "", false, false, false, true, "", "④多井连井",
     "第四步：自动生成井间连接（L3/L4 多层级），结果持久化并画到剖面上。"},
    {"stratigraphy.linkEdit", "correlation", ShellContextToolbar, "strat.edit", 10,
     kStrataCat, kCorrEditPanel, "ribbonStratigraphy.linkEdit", "mActionEditNodesTool.svg",
     RM::Large, "", false, false, false, true, "", "连井编辑",
     "人工改接模态：剖面内拖画人工连接、拖动弯折、右键删除/重置。"},
    {"stratigraphy.undoEdit", "correlation", ShellContextToolbar, "strat.edit", 20,
     kStrataCat, kCorrEditPanel, "ribbonStratigraphy.stratigraphy.undoEdit", "mActionUndo.svg",
     RM::Large, "", false, false, false, true, "", "撤销",
     "撤销上一步编辑（含连井连接创建/弯折/删除）。"},
    {"stratigraphy.redoEdit", "correlation", ShellContextToolbar, "strat.edit", 30,
     kStrataCat, kCorrEditPanel, "ribbonStratigraphy.stratigraphy.redoEdit", "mActionRedo.svg",
     RM::Large, "", false, false, false, true, "", "重做",
     "重做已撤销的编辑。"},
    {"stratigraphy.saveVersion", "correlation", ShellContextToolbar | ShellOutputMenu, "strat.edit", 40,
     kStrataCat, kCorrEditPanel, "ribbonStratigraphy.stratigraphy.saveVersion", "mActionFileSave.svg",
     RM::Large, "", false, false, false, true, "", "保存分层版本",
     "把当前分层与连井连接整体保存为版本。"},
    {"stratigraphy.loadWells", "correlation", ShellContextToolbar, "strat.view", 10,
     kStrataCat, kCorrViewPanel, "ribbonStratigraphy.stratigraphy.loadWells", "mActionAddLayer.svg",
     RM::Large, "", false, false, false, true, "", "加载井道图",
     "把勾选井的道图加载到对比剖面。"},
    {"stratigraphy.fitAll", "correlation", ShellContextToolbar, "strat.view", 20,
     kStrataCat, kCorrViewPanel, "ribbonStratigraphy.stratigraphy.fitAll", "mActionZoomFullExtent.svg",
     RM::Large, "", false, false, false, true, "", "全图",
     "缩放到完整剖面。"},
    {"stratigraphy.resultsTable", "correlation", ShellContextToolbar | ShellPanelToggle, "strat.view", 30,
     kStrataCat, kCorrViewPanel, "ribbonStratigraphy.stratigraphy.resultsTable", "mActionOpenTable.svg",
     RM::Large, "", false, false, false, true, "", "界线列表",
     "显示/隐藏界线结果表。"},
    {"stratigraphy.advanced", "correlation", ShellContextToolbar | ShellPanelToggle, "strat.view", 40,
     kStrataCat, kCorrViewPanel, "ribbonStratigraphy.stratigraphy.advanced", "mActionSettings.svg",
     RM::Large, "", false, false, false, true, "", "更多设置与历史",
     "输入资料选择、井序、模板、版本历史等高级面板。"},
    {"stratigraphy.results", "correlation", ShellContextToolbar, "strat.view", 50,
     kStrataCat, kCorrViewPanel, "ribbonStratigraphy.stratigraphy.results", "mActionInspectRaster.svg",
     RM::Large, "", false, false, false, true, "", "计算结果…",
     "查看计算任务结果。"},

    // ---- 窗格 / 视图 / 壳切换（9 条原 SurfaceRibbon + 3 条布局菜单）----
    {"view.params", "shell", ShellPanelToggle | ShellTitleBar, "shell.panels", 10,
     "", "", "", "mActionOptions.svg", RM::Small, "", false, false, false, true, "",
     "参数面板", "显示/隐藏右侧参数面板"},
    {"view.attributeTable", "data", ShellPanelToggle | ShellContextToolbar, "data.panels", 20,
     "seismic", kPredictComparePanel, "ribbonAttributeTableAction", "mActionOpenTable.svg", RM::Large,
     "", false, false, false, true, "", "属性表", "在底部面板打开图层属性表"},
    {"view.releases", "compose", ShellOutputMenu | ShellPanelToggle, "output.release", 70,
     "validate", "ribbonPanel.validate.release", "ribbonReleaseAction", "mActionHistory.svg", RM::Large,
     "", false, false, false, true, "", "发布记录", "在底部面板查看已发布的版本"},
    {"view.wellSection", "correlation", ShellSidebarTask | ShellContextToolbar, "corr.views", 20,
     "predict", "ribbonPanel.predict.correlation", "ribbonWellSectionAction",
     "mLayoutItemElevationProfile.svg", RM::Large, "", false, false, false, true, "", "连井剖面",
     "打开「连井剖面」文档：多井对比、分层连线与井间地震。与顶部工作流的「地层对比」面不是同一视图。"},
    {"view.sectionWorkbench", "seismic", ShellSidebarTask, "seismic.views", 10,
     "data", "ribbonPanel.sections", "sectionWorkbenchAction", "mIconRasterLayer.svg", RM::Large},
    {"view.seismic3d", "seismic", ShellSidebarTask | ShellContextToolbar, "seismic.views", 20,
     "data", kDataSeismicPanel, "ribbonActionSeismic3D", "3d.svg", RM::Large,
     "", false, false, false, true, "", "三维视口", "打开三维地震体立体视口"},
    {"view.seismic2d", "seismic", ShellSidebarTask | ShellContextToolbar, "seismic.views", 30,
     "data", kDataSeismicPanel, "ribbonActionSeismic2D", "mIconRasterLayer.svg", RM::Large,
     "", false, false, false, true, "", "地震剖面", "打开二维地震与井震标定剖面"},
    {"view.seismicSectionObjects", "seismic", ShellPanelToggle | ShellSidebarTask | ShellContextToolbar, "seismic.panels", 40,
     "seismic", kPredictComparePanel, "ribbonPredictSeismicSectionObjects", "mActionAddPolyline.svg",
     RM::Large, "", false, false, false, true, "paleo.seismic", "剖面对象",
     "管理地震剖面数据对象、地层属性、平面测线与点位标注联动"},
    {"view.errorHistory", "shell", ShellTitleBar | ShellPanelToggle, "shell.panels", 20,
     "", "", "errorHistoryAction", "mActionHistory.svg", RM::MenuOnly},
    {"view.theme.dark", "shell", ShellTitleBar, "shell.appearance", 30,
     "", "", "themeToggleAction", "", RM::MenuOnly},
    {"view.density.compact", "shell", ShellTitleBar, "shell.appearance", 40,
     "", "", "densityToggleAction", "", RM::MenuOnly},
    {"view.more.constraint", "predict", ShellContextToolbar, "constraint.more", 90,
     "constraint", kConstraintMorePanel, "ribbonConstraintMoreAction", "mActionOptions.svg", RM::Large,
     "", false, false, false, true, "", "更多",
     "连井剖面、井震剖面、地图导航、相图显示、捕捉与撤销"},
    {"view.open.faciesMapping", "compose", ShellPanelToggle | ShellSidebarTask, "task.compose", 70,
     "", "", "", "mActionNewMap.svg"},
    {"view.open.propertyModel", "seismic", ShellPanelToggle | ShellSidebarTask, "seismic.tasks", 20,
     "", "", "", "3d.svg"},

    // ---- 地图导航与绘制（6 条原 SurfaceRibbon）----
    {"map.pan", "compose", ShellContextToolbar, "map.nav", 10,
     "compose", kNavPanel, "ribbonPanAction", "mActionPan.svg", RM::Large,
     "", false, false, false, true, "", "平移", "拖动平移地图"},
    {"map.identify", "compose", ShellContextToolbar, "map.nav", 20,
     "compose", kNavPanel, "ribbonIdentifyAction", "mActionIdentify.svg", RM::Small,
     "", false, false, false, true, "", "识别", "指针落到要素上时显示悬浮信息，多个命中可切换"},
    {"map.zoomIn", "compose", ShellContextToolbar, "map.nav", 30,
     "compose", kNavPanel, "ribbonZoomInAction", "mActionZoomIn.svg", RM::Small,
     "", false, false, false, true, "", "放大", "点击或框选放大"},
    {"map.zoomOut", "compose", ShellContextToolbar, "map.nav", 40,
     "compose", kNavPanel, "ribbonZoomOutAction", "mActionZoomOut.svg", RM::Small,
     "", false, false, false, true, "", "缩小", "点击或框选缩小"},
    {"map.zoomFull", "compose", ShellContextToolbar, "map.nav", 50,
     "compose", kNavPanel, "ribbonZoomFullAction", "mActionZoomFullExtent.svg", RM::Small,
     "", false, false, false, true, "", "全图", "缩放到全部图层"},
    {"map.drawSeismicSection", "seismic", ShellContextToolbar, "seismic.draw", 50,
     "seismic", kPredictComparePanel, "ribbonPredictDrawSeismicSection", "mActionAddPolyline.svg",
     RM::Large, "", false, false, false, true, "paleo.seismic", "绘制剖面",
     "在平面图上一步绘制折线或吸附连井线并创建地震剖面数据对象"},

    // ---- 数据导入 / 列表 / 预览（13 条原 SurfaceRibbon）----
    {"data.import.paleomap", "data", ShellSidebarAction, "data.import", 10,
     "data", kDataImportPanel, "ribbonImportPaleomap", "mIconPolygonLayer.svg", RM::Large,
     "importPaleomap", false, true, false, true, "", "导入现有古地理图"},
    {"data.import.offlineBasemap", "data", ShellSidebarAction | ShellProjectMenu, "data.import", 20,
     "data", kDataImportPanel, "ribbonImportOfflineBasemap", "mIconRasterLayer.svg", RM::OverflowMenu,
     "importOfflineBasemap", false, true, false, true, "", "导入离线底图"},
    {"data.import.paleomapFolder", "data", ShellSidebarAction, "data.import", 30,
     "data", kDataImportPanel, "ribbonImportPaleomapFolder", "mIconFolderOpen.svg", RM::OverflowMenu,
     "importPaleomapFolder", false, true, false, true, "", "导入图件文件夹"},
    {"data.import.files", "data", ShellSidebarAction, "data.import", 40,
     "data", kDataImportPanel, "ribbonImportFiles", "mActionFileOpen.svg", RM::OverflowMenu,
     "importFiles", false, true, false, true, "", "导入文件"},
    {"data.import.folder", "data", ShellSidebarAction, "data.import", 50,
     "data", kDataImportPanel, "ribbonImportFolder", "mIconFolderOpen.svg", RM::Large,
     "importFolder", false, true, false, true, "", "导入工区文件夹"},
    {"data.import.wells", "data", ShellSidebarAction, "data.import", 60,
     "data", kDataImportPanel, "ribbonImportWells", "mIconPointLayer.svg", RM::OverflowMenu,
     "importWells", false, true, false, true, "", "导入井数据"},
    {"data.import.wellLogs", "data", ShellSidebarAction, "data.import", 70,
     "data", kDataImportPanel, "ribbonImportWellLogs", "mIconLineLayer.svg", RM::OverflowMenu,
     "importWellLogs", false, true, false, true, "", "导入测井数据"},
    {"data.import.seismic", "data", ShellSidebarAction, "data.import", 80,
     "data", kDataImportPanel, "ribbonImportSeismic", "mIconRasterLayer.svg", RM::OverflowMenu,
     "importSeismic", false, true, false, true, "", "导入地震数据"},
    {"data.import.boundary", "data", ShellSidebarAction, "data.import", 85,
     "data", kDataImportPanel, "ribbonImportBoundary", "mIconPolygonLayer.svg", RM::OverflowMenu,
     "importBoundary", false, true, false, true, "", "导入边界数据"},
    {"data.list.unresolved", "data", ShellSidebarAction, "data.list", 10,
     "data", kDataListPanel, "ribbonUnresolvedFilter", "mActionFilter2.svg", RM::Large,
     "", false, false, false, true, "", "只看未决", "只显示还有未决关联的数据"},
    {"data.list.refresh", "data", ShellSidebarAction, "data.list", 20,
     "data", kDataListPanel, "ribbonRefreshList", "mActionRefresh.svg", RM::Large,
     "", false, false, false, true, "", "刷新列表", "按数据目录重建列表"},
    {"data.graph.open", "data", ShellSidebarAction | ShellSidebarTask | ShellContextToolbar, "data.list", 30,
     "data", kDataListPanel, "ribbonDataGraph", "mActionAllEdits.svg", RM::Large,
     "", false, false, false, true, "", "资料图谱", "查看文件资料关联、版本与成果来源"},
    {"data.preview.maximize", "data", ShellContextToolbar, "data.preview", 10,
     "data", kDataPreviewPanel, "ribbonPreviewMaximize", "", RM::Large,
     "", false, false, false, true, "", "最大化预览",
     "暂时收起数据列表和属性面板，让预览占满工作区（不同于文档条上的「专注」）"},

    // ---- 预测 / 单因素四步（10 条原 SurfaceRibbon）----
    {"predict.run", "predict", ShellSidebarTask, "task.predict", 10,
     "predict", "ribbonPanel.predict.run", "ribbonRunPrediction", "mActionStart.svg", RM::Large,
     "runButton", false, true, true, true, "", "运行预测"},
    {"singlefactor.acquire", "predict", ShellSidebarTask | ShellContextToolbar, "task.singlefactor", 10,
     "constraint", "ribbonPanel.constraint.input", "ribbonExtractWellFactors", "mIconPointLayer.svg",
     RM::Large, "extractWellFactorsButton", false, false, false, true, "", "获取单因素"},
    {"singlefactor.oneclick", "predict", ShellSidebarTask | ShellContextToolbar, "task.singlefactor", 20,
     "constraint", "ribbonPanel.constraint.idw", "ribbonFactorOneClick", "processingModel.svg",
     RM::Large, "factorOneClickButton", false, true, true, true, "", "生成等值图"},
    {"constraint.idw", "predict", ShellSidebarTask | ShellContextToolbar, "task.singlefactor", 30,
     "constraint", kConstraintMorePanel, "ribbonRunIdw", "mActionStart.svg", RM::OverflowMenu,
     "generateFactorButton", false, true, false, true, "", "生成单因素图"},
    {"constraint.draw", "predict", ShellSidebarTask | ShellContextToolbar, "task.constraint", 10,
     "constraint", kConstraintLinesPanel, "ribbonDrawConstraint", "mActionCaptureLine.svg", RM::Small,
     "drawButton", false, false, false, true, "", "绘制约束"},
    {"constraint.breakLine", "predict", ShellSidebarTask | ShellContextToolbar, "task.constraint", 20,
     "constraint", kConstraintLinesPanel, "ribbonDrawBreakLine", "mActionCaptureLine.svg", RM::Large,
     "breakLineButton", false, false, false, true, "", "间隔线"},
    {"constraint.direction", "predict", ShellSidebarTask | ShellContextToolbar, "task.constraint", 30,
     "constraint", kConstraintLinesPanel, "ribbonDrawDirection", "mActionCaptureLine.svg", RM::Large,
     "directionButton", false, false, false, true, "", "方向线"},
    {"constraint.importBarrier", "predict", ShellSidebarTask | ShellContextToolbar, "task.constraint", 40,
     "constraint", kConstraintLinesPanel, "ribbonImportBarrier", "mActionAddLayer.svg", RM::Small,
     "barrierImportButton", false, false, false, true, "", "导入间隔线"},
    {"constraint.importDirection", "predict", ShellSidebarTask | ShellContextToolbar, "task.constraint", 50,
     "constraint", kConstraintLinesPanel, "ribbonImportDirection", "mActionAddLayer.svg", RM::Small,
     "directionImportButton", false, false, false, true, "", "导入方向线"},
    {"singlefactor.contours", "predict", ShellSidebarTask | ShellContextToolbar, "task.singlefactor", 40,
     "constraint", "ribbonPanel.constraint.result", "ribbonFactorContour", "mActionAddLayer.svg",
     RM::Large, "contourButton", false, false, false, true, "", "提取等值线"},

    // ---- 编图 / 源汇 / 输出 / 验证（22 条原 SurfaceRibbon）----
    {"compose.newMap", "compose", ShellSidebarTask | ShellContextToolbar, "task.compose", 10,
     "compose", kComposeChainPanel, "ribbonNewFaciesMap", "mActionNewVectorLayer.svg", RM::Large},
    {"compose.editPaleomap", "compose", ShellSidebarTask | ShellContextToolbar, "task.compose", 15,
     "compose", kComposeChainPanel, "ribbonEditPaleomap", "mActionToggleEditing.svg", RM::Large,
     "", false, true},
    {"compose.thicknessChain", "compose", ShellSidebarTask | ShellContextToolbar, "task.compose", 20,
     "compose", kComposeChainPanel, "ribbonThicknessChain", "processingAlgorithm.svg", RM::Large,
     "thicknessChainButton", false, true, true, true, "", "生成等厚图"},
    {"compose.fuse", "compose", ShellSidebarTask | ShellContextToolbar, "task.compose", 30,
     "compose", kComposeChainPanel, "ribbonFuse", "processingModel.svg", RM::Small,
     "fuseButton", false, false, false, true, "", "合成编图"},
    {"compose.polygonize", "compose", ShellSidebarTask | ShellContextToolbar, "task.compose", 40,
     "compose", kComposeChainPanel, "ribbonPolygonize", "mActionCapturePolygon.svg", RM::Small,
     "polygonizeButton", false, false, false, true, "", "转为相多边形"},
    {"compose.editBasis", "compose", ShellSidebarTask | ShellPanelToggle | ShellContextToolbar, "task.compose", 50,
     "compose", kComposeChainPanel, "ribbonEditBasis", "mActionFormAnnotation.svg", RM::Small,
     "", false, false, false, true, "", "解释依据…"},
    {"compose.overlayLayer", "compose", ShellSidebarTask | ShellContextToolbar, "task.reference", 10,
     "compose", kComposeChainPanel, "ribbonOverlayLayer", "mActionAddLayer.svg", RM::Small,
     "", false, true},
    {"compose.references", "compose", ShellPanelToggle | ShellContextToolbar, "task.compose", 60,
     "compose", kComposeChainPanel, "ribbonReferenceEvidence", "mActionShowAllLayers.svg", RM::Small,
     "referencePanel", false, false, false, true, "", "参考证据"},
    {"compose.splitMap2D", "compose", ShellSidebarTask | ShellContextToolbar, "task.reference", 20,
     "compose", kComposeChainPanel, "ribbonSplitMap2D", "mActionNewMap.svg", RM::Small,
     "", false, true},
    {"compose.splitReferenceView", "compose", ShellSidebarTask | ShellContextToolbar, "task.reference", 30,
     "compose", kComposeChainPanel, "ribbonSplitRefView", "mActionShowAllLayers.svg", RM::Small,
     "", false, true},
    {"compose.sourcesink.new", "compose", ShellSidebarTask | ShellContextToolbar, "task.sourcesink", 10,
     "compose", kComposeSourceSinkPanel, "ribbonSourceSinkNew", "mActionNewMap.svg", RM::Large,
     "", false, true, false, true, "", "新建源汇系统"},
    {"compose.sourcesink.drawSource", "compose", ShellContextToolbar, "map.edit.sourcesink", 20,
     "compose", kComposeSourceSinkPanel, "ribbonSourceSinkDrawSource", "mActionCapturePoint.svg",
     RM::Small, "", false, true, false, true, "", "绘制源"},
    {"compose.sourcesink.drawSink", "compose", ShellContextToolbar, "map.edit.sourcesink", 30,
     "compose", kComposeSourceSinkPanel, "ribbonSourceSinkDrawSink", "mActionCapturePolygon.svg",
     RM::Small, "", false, true, false, true, "", "绘制汇"},
    {"compose.sourcesink.importSinkFromFacies", "compose", ShellContextToolbar, "map.edit.sourcesink", 35,
     "compose", kComposeSourceSinkPanel, "ribbonSourceSinkImportFacies", "mActionAddPart.svg",
     RM::Small, "", false, true, false, true, "", "从古地理图取汇"},
    {"compose.sourcesink.importFromSeismic", "compose", ShellSidebarTask | ShellContextToolbar, "task.sourcesink", 40,
     "compose", kComposeSourceSinkPanel, "ribbonSourceSinkImportSeismic", "mActionAddLayer.svg",
     RM::Small, "", false, true, false, true, "", "引入地震源点"},
    {"compose.sourcesink.open", "compose", ShellSidebarTask | ShellContextToolbar, "task.sourcesink", 50,
     "compose", kComposeSourceSinkPanel, "ribbonSourceSinkOpen", "mActionToggleEditing.svg",
     RM::Small, "", false, true, false, true, "", "打开 / 编辑"},
    {"compose.sourcesink.editAzimuth", "compose", ShellContextToolbar, "map.edit.sourcesink", 60,
     "compose", kComposeSourceSinkPanel, "ribbonSourceSinkEditAzimuth", "mActionPropertiesWidget.svg",
     RM::Small, "", false, true, false, true, "", "编辑源方位"},
    {"compose.sourcesink.saveVersion", "compose", ShellOutputMenu, "output.sourcesink", 70,
     "compose", kComposeSourceSinkPanel, "ribbonSourceSinkSaveVersion", "mActionFileSave.svg",
     RM::Small, "", false, true, false, true, "", "保存源汇版本"},
    {"compose.sourcesink.publish", "compose", ShellOutputMenu, "output.sourcesink", 80,
     "compose", kComposeSourceSinkPanel, "ribbonSourceSinkPublish", "mActionSaveMapAsImage.svg",
     RM::Small, "", false, true, false, true, "", "发布成果"},
    {"compose.sourcesink.exportVector", "compose", ShellOutputMenu, "output.sourcesink", 90,
     "compose", kComposeSourceSinkPanel, "ribbonSourceSinkExportVector", "mActionFileSaveAs.svg",
     RM::Small, "", false, true, false, true, "", "导出矢量"},
    {"compose.export.pdf", "compose", ShellOutputMenu, "output.map", 10,
     "compose", kComposeOutputPanel, "ribbonExportPdf", "mActionSaveAsPDF.svg", RM::Large,
     "exportPdfButton", false, true, false, true, "", "导出地质图"},
    {"compose.designer", "compose", ShellOutputMenu, "output.map", 20,
     "compose", kComposeOutputPanel, "", "mActionNewLayout.svg", RM::Small},
    {"compose.mapbook", "compose", ShellOutputMenu, "output.map", 30,
     "compose", kComposeOutputPanel, "ribbonMapBookAction", "mActionNewMap.svg", RM::Small},
    {"compose.saveVersion", "compose", ShellOutputMenu, "output.map", 40,
     "compose", kComposeOutputPanel, "ribbonSaveVersion", "mActionFileSaveAs.svg", RM::Small,
     "saveVersionButton", false, true, false, true, "", "保存版本"},
    {"compose.library.store", "compose", ShellOutputMenu, "output.map", 45,
     "compose", kComposeOutputPanel, "ribbonLibraryStore", "mActionFileSave.svg", RM::Small,
     "", false, true, false, true, "", "存入图库"},
    {"compose.publish", "compose", ShellOutputMenu, "output.map", 50,
     "compose", kComposeOutputPanel, "ribbonPublish", "mActionSharing.svg", RM::Small,
     "publishButton", false, false, false, true, "", "发布"},
    {"validate.run", "compose", ShellOutputMenu | ShellSidebarTask, "output.validate", 10,
     "validate", "ribbonPanel.validate.run", "ribbonRunValidation", "mActionStart.svg", RM::Large,
     "runButton", false, true, true, true, "", "运行验证"},
    {"validate.openSection", "compose", ShellOutputMenu, "output.validate", 20,
     "validate", "ribbonPanel.validate.locate", "ribbonOpenSection", "mIconRasterLayer.svg", RM::Large,
     "openSeismicSectionButton", false, false, false, true, "", "看这条剖面"},

    // ---- 矢量编辑（23 条原 SurfaceRibbon；修改类工具 editModeOnly = true）----
    {"edit.select", "compose", ShellContextToolbar, "map.edit", 10,
     "compose", "ribbonEditContextPanel", "", "mActionSelectRectangle.svg", RM::Small, "", false},
    {"edit.addFeature", "compose", ShellContextToolbar, "map.edit", 20,
     "compose", kEditPanel, "", "mActionAdd.svg", RM::Large, "", true},
    {"edit.addPoint", "compose", ShellContextToolbar, "map.edit", 25,
     "compose", kEditPanel, "", "mActionCapturePoint.svg", RM::Small, "", true},
    {"edit.addLine", "compose", ShellContextToolbar, "map.edit", 26,
     "compose", kEditPanel, "", "mActionCaptureLine.svg", RM::Small, "", true},
    {"edit.addPolygon", "compose", ShellContextToolbar, "map.edit", 27,
     "compose", kEditPanel, "", "mActionCapturePolygon.svg", RM::Small, "", true},
    {"edit.reshape", "compose", ShellContextToolbar, "map.edit", 30,
     "compose", kEditPanel, "", "mActionReshape.svg", RM::Small, "", true},
    {"edit.move", "compose", ShellContextToolbar, "map.edit", 40,
     "compose", kEditPanel, "", "mActionMoveFeature.svg", RM::Small, "", true},
    {"edit.splitFeature", "compose", ShellContextToolbar, "map.edit", 50,
     "compose", kEditPanel, "", "mActionSplitFeatures.svg", RM::Small, "", true},
    {"edit.addRing", "compose", ShellContextToolbar, "map.edit", 60,
     "compose", kEditPanel, "", "mActionAddRing.svg", RM::Small, "", true},
    {"edit.deleteFeatures", "compose", ShellContextToolbar, "map.edit", 70,
     "compose", kEditPanel, "", "mActionDeleteSelected.svg", RM::Small, "", true},
    {"edit.deleteSelection", "compose", ShellContextToolbar, "map.edit", 75,
     "compose", kEditPanel, "", "mActionDeleteSelected.svg", RM::Small, "", true},
    {"edit.vertex", "compose", ShellContextToolbar, "map.edit", 80,
     "compose", kEditPanel, "", "mActionVertexToolActiveLayer.svg", RM::Small, "", true},
    {"edit.faciesOperations", "compose", ShellContextToolbar, "map.edit.facies", 10,
     "compose", "ribbonFaciesPartitionPanel", "", "mActionAddPolygon.svg", RM::Large, "", true},
    {"edit.facies.split", "compose", ShellContextToolbar, "map.edit.facies", 20,
     "compose", "ribbonFaciesPartitionPanel", "", "mActionSplitFeatures.svg", RM::Small, "", true},
    {"edit.facies.paint", "compose", ShellContextToolbar, "map.edit.facies", 30,
     "compose", "ribbonFaciesPartitionPanel", "", "mActionAddPolygon.svg", RM::Small, "", true},
    {"edit.facies.merge", "compose", ShellContextToolbar, "map.edit.facies", 40,
     "compose", "ribbonFaciesPartitionPanel", "", "mActionMergeFeatures.svg", RM::Small, "", true},
    {"edit.topological", "compose", ShellContextToolbar, "map.edit.session", 10,
     "compose", kEditSessionPanel, "", "mIconTopologicalEditing.svg", RM::Small, "", true},
    {"edit.crossLayerTopo", "compose", ShellContextToolbar, "map.edit.session", 20,
     "compose", kEditSessionPanel, "", "mIconTopologicalEditing.svg", RM::Small, "", true},
    {"edit.mode", "compose", ShellContextToolbar, "map.edit.session", 30,
     "compose", kEditSessionPanel, "", "mActionToggleEditing.svg", RM::Small, "", false, false, false, true, "", "编辑"},
    {"edit.save", "compose", ShellContextToolbar, "map.edit.session", 40,
     "compose", kEditSessionPanel, "", "mActionSaveEdits.svg", RM::Small, "", true},
    {"edit.cancel", "compose", ShellContextToolbar, "map.edit.session", 50,
     "compose", kEditSessionPanel, "", "mActionCancelEdits.svg", RM::Small, "", true},
    {"edit.undo", "compose", ShellTitleBar | ShellContextToolbar, "map.edit.history", 10,
     "compose", "ribbonEditingSettingsPanel", "", "mActionUndo.svg", RM::Small, "", false},
    {"edit.redo", "compose", ShellTitleBar | ShellContextToolbar, "map.edit.history", 20,
     "compose", "ribbonEditingSettingsPanel", "", "mActionRedo.svg", RM::Small, "", false},
    {"edit.capture.straight", "compose", ShellContextToolbar, "map.edit", 28,
     "compose", kEditPanel, "", "mActionDigitizeWithSegment.svg", RM::Small, "", true},
    {"edit.capture.circular", "compose", ShellContextToolbar, "map.edit", 29,
     "compose", kEditPanel, "", "mActionDigitizeWithCurve.svg", RM::Small, "", true},
    {"edit.capture.streaming", "compose", ShellContextToolbar, "map.edit", 30,
     "compose", kEditPanel, "", "mActionStreamingDigitize.svg", RM::Small, "", true},
    {"edit.capture.bezier", "compose", ShellContextToolbar, "map.edit", 31,
     "compose", kEditPanel, "", "mActionDigitizeWithBezier.svg", RM::Small, "", true},
    {"edit.capture.nurbs", "compose", ShellContextToolbar, "map.edit", 32,
     "compose", kEditPanel, "", "mActionDigitizeWithNURBS.svg", RM::Small, "", true},
    {"edit.capture.shape", "compose", ShellContextToolbar, "map.edit", 33,
     "compose", kEditPanel, "", "mActionDigitizeShape.svg", RM::Small, "", true},
    {"edit.addOpenForm", "compose", ShellContextToolbar, "map.edit", 34,
     "compose", kEditPanel, "", "mIconFormSelect.svg", RM::Small, "", true},
    {"edit.vertexAllLayers", "compose", ShellContextToolbar, "map.edit", 81,
     "compose", kEditPanel, "", "mActionVertexTool.svg", RM::Small, "", true},
    {"edit.vertexEditor", "compose", ShellContextToolbar, "map.edit", 82,
     "compose", kEditPanel, "", "mIconVertexCoordinates.svg", RM::Small, "", true},
    {"edit.copyMove", "compose", ShellContextToolbar, "map.edit", 41,
     "compose", kEditPanel, "", "mActionMoveFeatureCopy.svg", RM::Small, "", true},
    {"edit.splitParts", "compose", ShellContextToolbar, "map.edit", 51,
     "compose", kEditPanel, "", "mActionSplitParts.svg", RM::Small, "", true},
    {"edit.mergeFeatures", "compose", ShellContextToolbar, "map.edit", 55,
     "compose", kEditPanel, "", "mActionMergeFeatures.svg", RM::Small, "", true},
    {"edit.mergeAttributes", "compose", ShellContextToolbar, "map.edit", 56,
     "compose", kEditPanel, "", "mActionMergeFeatureAttributes.svg", RM::Small, "", true},
    {"edit.rotate", "compose", ShellContextToolbar, "map.edit", 35,
     "compose", kEditPanel, "", "mActionRotateFeature.svg", RM::Small, "", true},
    {"edit.scale", "compose", ShellContextToolbar, "map.edit", 36,
     "compose", kEditPanel, "", "mActionScaleFeature.svg", RM::Small, "", true},
    {"edit.simplify", "compose", ShellContextToolbar, "map.edit", 37,
     "compose", kEditPanel, "", "mActionSimplify.svg", RM::Small, "", true},
    {"edit.offsetCurve", "compose", ShellContextToolbar, "map.edit", 38,
     "compose", kEditPanel, "", "mActionOffsetCurve.svg", RM::Small, "", true},
    {"edit.reverseLine", "compose", ShellContextToolbar, "map.edit", 39,
     "compose", kEditPanel, "", "mActionReverseLine.svg", RM::Small, "", true},
    {"edit.trimExtend", "compose", ShellContextToolbar, "map.edit", 42,
     "compose", kEditPanel, "", "mActionTrimExtendFeature.svg", RM::Small, "", true},
    {"edit.fillRing", "compose", ShellContextToolbar, "map.edit", 61,
     "compose", kEditPanel, "", "mActionFillRing.svg", RM::Small, "", true},
    {"edit.deleteRing", "compose", ShellContextToolbar, "map.edit", 62,
     "compose", kEditPanel, "", "mActionDeleteRing.svg", RM::Small, "", true},
    {"edit.addPart", "compose", ShellContextToolbar, "map.edit", 63,
     "compose", kEditPanel, "", "mActionAddPart.svg", RM::Small, "", true},
    {"edit.deletePart", "compose", ShellContextToolbar, "map.edit", 64,
     "compose", kEditPanel, "", "mActionDeletePart.svg", RM::Small, "", true},
    {"edit.cut", "compose", ShellContextToolbar, "map.edit", 90,
     "compose", kEditPanel, "", "mActionEditCut.svg", RM::Small, "", true},
    {"edit.copy", "compose", ShellContextToolbar, "map.edit", 91,
     "compose", kEditPanel, "", "mActionEditCopy.svg", RM::Small, "", true},
    {"edit.paste", "compose", ShellContextToolbar, "map.edit", 92,
     "compose", kEditPanel, "", "mActionEditPaste.svg", RM::Small, "", true},
    {"edit.cad", "compose", ShellContextToolbar, "map.edit", 95,
     "compose", kEditPanel, "", "cadtools/cad.svg", RM::Small, "", true},
};

const QVector<CommandPlacement> &builtInTable() {
  static const QVector<CommandPlacement> table = [] {
    QVector<CommandPlacement> out;
    out.reserve(int(sizeof(kRows) / sizeof(kRows[0])));
    for (const Row &r : kRows) {
      CommandPlacement p;
      p.commandId = QString::fromLatin1(r.commandId);
      p.moduleId = QString::fromLatin1(r.moduleId);
      p.shellSurfaces = r.shellSurfaces;
      p.shellGroup = QString::fromLatin1(r.shellGroup);
      p.order = r.order;
      p.editModeOnly = r.editModeOnly;
      p.projectGate = r.projectGate;
      p.primaryRun = r.primaryRun;
      p.initiallyVisible = r.initiallyVisible;
      p.ownerPluginId = QString::fromLatin1(r.ownerPluginId);
      p.ribbonCategoryId = QString::fromLatin1(r.ribbonCategoryId);
      p.ribbonPanelObjectName = QString::fromLatin1(r.ribbonPanel);
      p.actionObjectName = QString::fromLatin1(r.actionName);
      p.iconName = QString::fromLatin1(r.iconName);
      p.ribbonMode = r.ribbonMode;
      p.mirrorButtonName = QString::fromLatin1(r.mirrorButton);
      p.uiText = r.uiText;
      p.uiTooltip = r.uiTooltip;
      out.append(std::move(p));
    }
    return out;
  }();
  return table;
}

struct DynamicPlacementEntry {
  CommandPlacement placement;
  QByteArray uiTextUtf8;
  QByteArray uiTooltipUtf8;
  QByteArray uiContextUtf8;
};

struct DynamicPlacementStore {
  QMutex mutex;
  QVector<DynamicPlacementEntry> entries;
};

DynamicPlacementStore &dynamicStore() {
  static DynamicPlacementStore store;
  return store;
}

QVector<CommandPlacement> dynamicSnapshot() {
  auto &s = dynamicStore();
  QMutexLocker lock(&s.mutex);
  QVector<CommandPlacement> out;
  out.reserve(s.entries.size());
  for (const auto &e : s.entries)
    out.append(e.placement);
  return out;
}

QVector<CommandPlacement> sortByOrder(QVector<CommandPlacement> list) {
  std::stable_sort(list.begin(), list.end(), [](const CommandPlacement &a, const CommandPlacement &b) {
    return a.order < b.order;
  });
  return list;
}

} // namespace

QStringList CommandPlacementRegistry::knownModules() {
  return {QStringLiteral("project"), QStringLiteral("data"), QStringLiteral("correlation"),
          QStringLiteral("predict"), QStringLiteral("seismic"), QStringLiteral("compose"),
          QStringLiteral("shell")};
}

QVector<CommandPlacement> CommandPlacementRegistry::all() {
  QVector<CommandPlacement> out = builtInTable();
  const auto dyn = dynamicSnapshot();
  for (const auto &d : dyn) {
    bool replaced = false;
    for (auto &b : out) {
      if (b.commandId == d.commandId) {
        b = d;
        replaced = true;
        break;
      }
    }
    if (!replaced)
      out.append(d);
  }
  return out;
}

CommandPlacement CommandPlacementRegistry::placement(const QString &commandId) {
  if (commandId.isEmpty())
    return {};
  {
    auto &s = dynamicStore();
    QMutexLocker lock(&s.mutex);
    for (const auto &e : s.entries) {
      if (e.placement.commandId == commandId)
        return e.placement;
    }
  }
  for (const auto &p : builtInTable()) {
    if (p.commandId == commandId)
      return p;
  }
  return {};
}

bool CommandPlacementRegistry::contains(const QString &commandId) {
  return placement(commandId).isValid();
}

QVector<CommandPlacement> CommandPlacementRegistry::forShellSurface(ShellSurface surface) {
  QVector<CommandPlacement> out;
  for (const auto &p : all()) {
    if (p.hasShellSurface(surface))
      out.append(p);
  }
  return sortByOrder(std::move(out));
}

QVector<CommandPlacement> CommandPlacementRegistry::forModule(const QString &moduleId) {
  QVector<CommandPlacement> out;
  for (const auto &p : all()) {
    if (p.moduleId == moduleId)
      out.append(p);
  }
  return sortByOrder(std::move(out));
}

QVector<CommandPlacement> CommandPlacementRegistry::forRibbonCategory(const QString &categoryId) {
  QVector<CommandPlacement> out;
  for (const auto &p : all()) {
    if (!categoryId.isEmpty() && p.ribbonCategoryId == categoryId)
      out.append(p);
  }
  return sortByOrder(std::move(out));
}

QVector<CommandPlacement> CommandPlacementRegistry::forRibbonPanel(const QString &panelObjectName) {
  QVector<CommandPlacement> out;
  for (const auto &p : all()) {
    if (!panelObjectName.isEmpty() && p.ribbonPanelObjectName == panelObjectName)
      out.append(p);
  }
  return sortByOrder(std::move(out));
}

paleo::VoidResult CommandPlacementRegistry::registerPluginPlacement(const QString &pluginId,
                                                                    const CommandPlacement &raw) {
  if (pluginId.isEmpty()) {
    return paleo::VoidResult::error(QStringLiteral("placement.invalid"),
                                    QStringLiteral("pluginId cannot be empty"));
  }
  if (!raw.isValid()) {
    return paleo::VoidResult::error(QStringLiteral("placement.invalid"),
                                    QStringLiteral("commandId cannot be empty"));
  }
  if (!knownModules().contains(raw.moduleId)) {
    return paleo::VoidResult::error(QStringLiteral("placement.invalid"),
                                    QStringLiteral("Unknown moduleId '%1'").arg(raw.moduleId));
  }
  if (!raw.hasVisibleShellSurface()) {
    return paleo::VoidResult::error(
        QStringLiteral("placement.no_visible_surface"),
        QStringLiteral("Command '%1' must declare at least one visible ShellSurface").arg(raw.commandId));
  }
  // Core-owned placements cannot be hijacked; plugin-owned built-in slots may be supplied by their owner.
  for (const auto &b : builtInTable()) {
    if (b.commandId == raw.commandId && b.ownerPluginId != pluginId) {
      return paleo::VoidResult::error(
          QStringLiteral("placement.duplicate"),
          QStringLiteral("Command placement '%1' is already owned by '%2'")
              .arg(raw.commandId, b.ownerPluginId.isEmpty() ? QStringLiteral("core") : b.ownerPluginId));
    }
  }
  auto &s = dynamicStore();
  QMutexLocker lock(&s.mutex);
  for (const auto &e : s.entries) {
    if (e.placement.commandId == raw.commandId) {
      return paleo::VoidResult::error(
          QStringLiteral("placement.duplicate"),
          QStringLiteral("Command placement '%1' is already registered by '%2'")
              .arg(raw.commandId, e.placement.ownerPluginId));
    }
  }
  DynamicPlacementEntry entry;
  entry.placement = raw;
  entry.placement.ownerPluginId = pluginId;
  entry.uiTextUtf8 = QByteArray(raw.uiText ? raw.uiText : "");
  entry.uiTooltipUtf8 = QByteArray(raw.uiTooltip ? raw.uiTooltip : "");
  entry.uiContextUtf8 = QByteArray(raw.uiContext && *raw.uiContext ? raw.uiContext : "PaleoMainWindow");
  entry.placement.uiText = entry.uiTextUtf8.constData();
  entry.placement.uiTooltip = entry.uiTooltipUtf8.constData();
  entry.placement.uiContext = entry.uiContextUtf8.constData();
  s.entries.append(std::move(entry));
  return paleo::VoidResult::ok({});
}

void CommandPlacementRegistry::unregisterPluginPlacements(const QString &pluginId) {
  if (pluginId.isEmpty())
    return;
  auto &s = dynamicStore();
  QMutexLocker lock(&s.mutex);
  s.entries.erase(std::remove_if(s.entries.begin(), s.entries.end(),
                                 [&pluginId](const DynamicPlacementEntry &e) {
                                   return e.placement.ownerPluginId == pluginId;
                                 }),
                  s.entries.end());
}

void CommandPlacementRegistry::clearDynamicPlacements() {
  auto &s = dynamicStore();
  QMutexLocker lock(&s.mutex);
  s.entries.clear();
}

QStringList CommandPlacementRegistry::validate() {
  QStringList errors;
  const QStringList moduleList = knownModules();
  const QSet<QString> modules(moduleList.cbegin(), moduleList.cend());
  QSet<QString> seen;
  const auto items = all();
  for (const auto &p : items) {
    if (p.commandId.isEmpty()) {
      errors << QStringLiteral("empty commandId in CommandPlacementRegistry");
      continue;
    }
    if (seen.contains(p.commandId)) {
      errors << QStringLiteral("duplicate commandId '%1' in CommandPlacementRegistry").arg(p.commandId);
    }
    seen.insert(p.commandId);
    if (!CommandRegistry::contains(p.commandId)) {
      errors << QStringLiteral("placement '%1' does not exist in CommandRegistry").arg(p.commandId);
    }
    if (!modules.contains(p.moduleId)) {
      errors << QStringLiteral("placement '%1' has unknown moduleId '%2'").arg(p.commandId, p.moduleId);
    }
    if (!p.hasVisibleShellSurface()) {
      errors << QStringLiteral("placement '%1' has no visible ShellSurface").arg(p.commandId);
    }
  }
  // WORKBENCH_SHELL_PLAN.md §4 门禁：所有原 SurfaceRibbon 命令必须至少有一个可见外壳入口。
  for (const auto &spec : CommandRegistry::forSurface(SurfaceRibbon)) {
    const CommandPlacement p = placement(spec.commandId);
    if (!p.isValid()) {
      errors << QStringLiteral("SurfaceRibbon command '%1' missing from CommandPlacementRegistry")
                    .arg(spec.commandId);
    } else if (!p.hasVisibleShellSurface()) {
      errors << QStringLiteral("SurfaceRibbon command '%1' has no visible shell entry (Ctrl+K does not count)")
                    .arg(spec.commandId);
    }
  }
  return errors;
}

} // namespace paleo::command

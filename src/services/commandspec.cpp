// 层：数据
// services/commandspec.cpp — 见 commandspec.h。条目即 U0 命令盘点：主窗 ribbon 面板、
// 文件菜单/快速访问、Ctrl+1..N 页快捷键、布局右键菜单的全部命令，外加只开放给
// Agent/批处理的 Callable 能力。tst_commandshell 在真实主窗上校验「每个 ribbon/菜单
// 动作都带登记过的 commandId」，新增入口必须先在此登记。
#include "commandspec.h"

#include "capabilityspec.h"

#include <QCoreApplication>
#include <QMutex>
#include <QMutexLocker>
#include <QSet>
#include <QTranslator>

namespace paleo::command {

QStringList commandTitleAliases(const CommandSpec &spec) {
  // 读取内嵌目录，不改变应用显示语言。未装翻译时仍可用源标题和命令 ID。
  static const struct EnglishTitles : QTranslator {
    EnglishTitles() { (void)load(QStringLiteral(":/i18n/paleo_en.qm")); }
  } english;
  return {QString::fromUtf8(spec.title), english.translate("PaleoCommands", spec.title)};
}

namespace {

constexpr int kUi = SurfaceRibbon | SurfaceLocator;
constexpr int kMenu = SurfaceMenu | SurfaceLocator;

struct Row {
  const char *id;
  CommandKind kind;
  const char *stage;
  const char *title;
  const char *tooltip;
  int surfaces;
  const char *effect = "ui";
  const char *capability = "";
  const char *group = "";
  const char *shortcut = "";
  const char *context = ""; // 逗号分隔
};

// 标题/说明是 PaleoCommands 上下文的源串：逐条直写 QT_TRANSLATE_NOOP（lupdate 不展开宏，
// 包一层自定义宏会让 lupdate / check_ts_stale 都看不见这些串）。
const Row kRows[] = {
    // ---- 工程（文件菜单 / 快速访问 / 起始页；U4 Backstage 前的过渡位置）----
    {"project.new", CommandKind::Command, "project", QT_TRANSLATE_NOOP("PaleoCommands", "新建工程"), QT_TRANSLATE_NOOP("PaleoCommands", "新建空白工程并设置资料来源"), kMenu},
    {"project.open", CommandKind::Command, "project", QT_TRANSLATE_NOOP("PaleoCommands", "打开工程"), QT_TRANSLATE_NOOP("PaleoCommands", "打开 .paleo / QGIS 工程"), kMenu},
    {"project.newFromFolder", CommandKind::Command, "project", QT_TRANSLATE_NOOP("PaleoCommands", "从工区文件夹新建"),
     QT_TRANSLATE_NOOP("PaleoCommands", "选择工区目录：已有工程直接打开，否则在目录内建工程并导入"), kMenu},
    {"project.save", CommandKind::Command, "project", QT_TRANSLATE_NOOP("PaleoCommands", "保存工程"), QT_TRANSLATE_NOOP("PaleoCommands", "保存当前工程"), kMenu | SurfaceShortcut,
     "stage", "", "", "main.project.save", "project"},
    {"project.sources", CommandKind::Command, "project", QT_TRANSLATE_NOOP("PaleoCommands", "工程资料设置"), QT_TRANSLATE_NOOP("PaleoCommands", "补充或调整当前工程的资料来源"), kMenu,
     "stage", "", "", "", "project"},
    {"project.copyToDataVolume", CommandKind::Command, "project", QT_TRANSLATE_NOOP("PaleoCommands", "复制工程到数据盘并打开"),
     QT_TRANSLATE_NOOP("PaleoCommands", "将只读工程复制到数据盘，校验后打开副本"), kMenu, "stage", "", "", "", "project"},
    {"project.mapSettings", CommandKind::Command, "project", QT_TRANSLATE_NOOP("PaleoCommands", "工程坐标与底图"), QT_TRANSLATE_NOOP("PaleoCommands", "设置工程坐标参考与底图"), kMenu,
     "stage", "", "", "", "project"},
    {"project.coordinateTools", CommandKind::View, "project", QT_TRANSLATE_NOOP("PaleoCommands", "坐标定位与转换"),
     QT_TRANSLATE_NOOP("PaleoCommands", "QGIS 坐标定位、格式转换与基准操作"), kMenu},
    {"project.basemap.online", CommandKind::Command, "project", QT_TRANSLATE_NOOP("PaleoCommands", "加入网络底图预设"),
     QT_TRANSLATE_NOOP("PaleoCommands", "把选定的在线底图加入图层树（参数 presetId）"), SurfaceMenu, "stage", "", "", "", "project"},
    {"project.home", CommandKind::View, "project", QT_TRANSLATE_NOOP("PaleoCommands", "起始页"), QT_TRANSLATE_NOOP("PaleoCommands", "回到起始页"), kMenu},
    {"app.quit", CommandKind::Command, "project", QT_TRANSLATE_NOOP("PaleoCommands", "退出"), QT_TRANSLATE_NOOP("PaleoCommands", "退出应用"), kMenu},

    // ---- 页签切换（Ctrl+1..N）----
    {"view.stage.data", CommandKind::View, "view", QT_TRANSLATE_NOOP("PaleoCommands", "切到「数据管理」页签"), "", SurfaceShortcut | SurfaceLocator,
     "ui", "", "", "main.page.data"},
    {"view.stage.correlation", CommandKind::View, "view", QT_TRANSLATE_NOOP("PaleoCommands", "切到「地层对比」页签"), "",
     SurfaceShortcut | SurfaceLocator, "ui", "", "", "main.page.correlation"},
    {"view.stage.predict", CommandKind::View, "view", QT_TRANSLATE_NOOP("PaleoCommands", "切到「单井相分析」页签"), "",
     SurfaceShortcut | SurfaceLocator, "ui", "", "", "main.page.predict"},
    {"view.stage.seismic", CommandKind::View, "view", QT_TRANSLATE_NOOP("PaleoCommands", "切到「地震相分析」页签"), "",
     SurfaceShortcut | SurfaceLocator, "ui", "", "", "main.page.seismic"},
    {"view.stage.compose", CommandKind::View, "view", QT_TRANSLATE_NOOP("PaleoCommands", "切到「古地理编图」页签"), "",
     SurfaceShortcut | SurfaceLocator, "ui", "", "", "main.page.compose"},

    // ---- 打开任务视图（各页签「视图 / 分析任务」组）----
    {"view.open.data", CommandKind::View, "data", QT_TRANSLATE_NOOP("PaleoCommands", "打开数据视图"), QT_TRANSLATE_NOOP("PaleoCommands", "打开当前工程的数据列表与资料预览。"), kUi,
     "ui", "", "数据管理/视图"},
    {"view.open.vdbDownload", CommandKind::View, "data", QT_TRANSLATE_NOOP("PaleoCommands", "打开 VDB 数据下载"),
     QT_TRANSLATE_NOOP("PaleoCommands", "打开 VDB 数据下载对话框，从 VDB 平台检索并下载井筒数据到当前工程。"), kUi,
     "ui", "", "数据管理/数据导入"},
    {"view.open.vdbUpload", CommandKind::View, "data", QT_TRANSLATE_NOOP("PaleoCommands", "打开 VDB 数据上传"),
     QT_TRANSLATE_NOOP("PaleoCommands", "打开 VDB 数据上传对话框，把当前工程的井筒数据回传或发送给 VDB。"), kUi,
     "ui", "", "数据管理/数据导入"},
    {"view.open.vdbTransfers", CommandKind::View, "data", QT_TRANSLATE_NOOP("PaleoCommands", "打开 VDB 传输记录"),
     QT_TRANSLATE_NOOP("PaleoCommands", "打开 VDB 传输记录对话框，查看下载与上传历史并处理重试或核对。"),
     SurfaceLocator, "ui", "", "数据管理/数据导入"},
    {"view.open.correlation", CommandKind::View, "strat", QT_TRANSLATE_NOOP("PaleoCommands", "打开地层对比"),
     QT_TRANSLATE_NOOP("PaleoCommands", "打开中央标签上的「地层对比」面：旋回划分与原生连井曲线、分层结果。与「连井剖面」文档不是同一视图。"), kUi, "ui", "", "地层对比/视图"},
    {"view.open.wellPrediction", CommandKind::View, "well", QT_TRANSLATE_NOOP("PaleoCommands", "井预测"),
     QT_TRANSLATE_NOOP("PaleoCommands", "按当前地层预测井的相分类并保存井预测结果。"), kUi, "ui", "", "单井相分析/分析任务"},
    {"view.open.singleFactor", CommandKind::View, "well", QT_TRANSLATE_NOOP("PaleoCommands", "编制单因素图"),
     QT_TRANSLATE_NOOP("PaleoCommands", "按当前地层选择单因素方法，编制对应图件。"), kUi, "ui", "", "单井相分析/分析任务"},
    {"view.open.seismicFacies", CommandKind::View, "seismic", QT_TRANSLATE_NOOP("PaleoCommands", "地震相预测"), QT_TRANSLATE_NOOP("PaleoCommands", "预测地震相并生成面状结果。"),
     kUi, "ui", "", "地震相分析/分析任务"},
    {"view.open.validate", CommandKind::View, "release", QT_TRANSLATE_NOOP("PaleoCommands", "送交验证"), QT_TRANSLATE_NOOP("PaleoCommands", "切到验证页，用井点残差检查当前成果"),
     kUi, "ui", "", "结果"},

    // ---- 地层对比流程（ribbon「地层对比」选项卡，Web workspace 步骤映射）----
    {"stratigraphy.cluster", CommandKind::Command, "strat", QT_TRANSLATE_NOOP("PaleoCommands", "井群聚类"),
     QT_TRANSLATE_NOOP("PaleoCommands", "第一步：按相似性把井分组，同组的井才可以连井对比"), kUi, "ui", "", "地层对比/对比流程"},
    {"stratigraphy.framework", CommandKind::Command, "strat", QT_TRANSLATE_NOOP("PaleoCommands", "大层框架"),
     QT_TRANSLATE_NOOP("PaleoCommands", "第二步：计算区域界面，建立大层框架"), kUi, "ui", "", "地层对比/对比流程"},
    {"stratigraphy.sequence", CommandKind::Command, "strat", QT_TRANSLATE_NOOP("PaleoCommands", "框架内层序"),
     QT_TRANSLATE_NOOP("PaleoCommands", "第三步：按统一模板在框架内划分旋回层序"), kUi, "ui", "", "地层对比/对比流程"},
    {"stratigraphy.crosswell", CommandKind::Command, "strat", QT_TRANSLATE_NOOP("PaleoCommands", "多井连井"),
     QT_TRANSLATE_NOOP("PaleoCommands", "第四步：自动生成井间连接，结果持久化"), kUi, "ui", "", "地层对比/对比流程"},
    {"stratigraphy.linkEdit", CommandKind::Command, "strat", QT_TRANSLATE_NOOP("PaleoCommands", "连井编辑"),
     QT_TRANSLATE_NOOP("PaleoCommands", "人工改接模态：剖面内拖画人工连接、弯折、删除"), kUi, "ui", "", "地层对比/改接与编辑"},
    {"stratigraphy.undoEdit", CommandKind::Command, "strat", QT_TRANSLATE_NOOP("PaleoCommands", "撤销"),
     QT_TRANSLATE_NOOP("PaleoCommands", "撤销上一步编辑"), kUi, "ui", "", "地层对比/改接与编辑"},
    {"stratigraphy.redoEdit", CommandKind::Command, "strat", QT_TRANSLATE_NOOP("PaleoCommands", "重做"),
     QT_TRANSLATE_NOOP("PaleoCommands", "重做已撤销的编辑"), kUi, "ui", "", "地层对比/改接与编辑"},
    {"stratigraphy.saveVersion", CommandKind::Command, "strat", QT_TRANSLATE_NOOP("PaleoCommands", "保存分层版本"),
     QT_TRANSLATE_NOOP("PaleoCommands", "把当前分层与连井连接整体保存为版本"), kUi, "ui", "", "地层对比/改接与编辑"},
    {"stratigraphy.loadWells", CommandKind::Command, "strat", QT_TRANSLATE_NOOP("PaleoCommands", "加载井道图"),
     QT_TRANSLATE_NOOP("PaleoCommands", "把勾选井的道图加载到对比剖面"), kUi, "ui", "", "地层对比/视图与工具"},
    {"stratigraphy.fitAll", CommandKind::Command, "strat", QT_TRANSLATE_NOOP("PaleoCommands", "全图"),
     QT_TRANSLATE_NOOP("PaleoCommands", "缩放到完整剖面"), kUi, "ui", "", "地层对比/视图与工具"},
    {"stratigraphy.resultsTable", CommandKind::Command, "strat", QT_TRANSLATE_NOOP("PaleoCommands", "界线列表"),
     QT_TRANSLATE_NOOP("PaleoCommands", "显示或隐藏界线结果表"), kUi, "ui", "", "地层对比/视图与工具"},
    {"stratigraphy.advanced", CommandKind::Command, "strat", QT_TRANSLATE_NOOP("PaleoCommands", "更多设置与历史"),
     QT_TRANSLATE_NOOP("PaleoCommands", "输入资料、井序、模板、版本历史等高级面板"), kUi, "ui", "", "地层对比/视图与工具"},
    {"stratigraphy.results", CommandKind::Command, "strat", QT_TRANSLATE_NOOP("PaleoCommands", "计算结果"),
     QT_TRANSLATE_NOOP("PaleoCommands", "查看计算任务结果"), kUi, "ui", "", "地层对比/视图与工具"},

    // ---- 窗格 / 视图 ----
    {"view.params", CommandKind::View, "view", QT_TRANSLATE_NOOP("PaleoCommands", "参数面板"), QT_TRANSLATE_NOOP("PaleoCommands", "显示/隐藏右侧参数面板"), kUi},
    {"view.attributeTable", CommandKind::View, "view", QT_TRANSLATE_NOOP("PaleoCommands", "属性表"), QT_TRANSLATE_NOOP("PaleoCommands", "在底部面板打开图层属性表"), kUi},
    {"view.releases", CommandKind::View, "release", QT_TRANSLATE_NOOP("PaleoCommands", "发布记录"), QT_TRANSLATE_NOOP("PaleoCommands", "在底部面板查看已发布的版本"), kUi},
    {"view.wellSection", CommandKind::View, "strat", QT_TRANSLATE_NOOP("PaleoCommands", "连井剖面"), QT_TRANSLATE_NOOP("PaleoCommands", "打开「连井剖面」文档：多井对比、分层连线与井间地震。"
                                                                                                                                    "与顶部工作流的「地层对比」面不是同一视图。"),
     kUi},
    {"view.sectionWorkbench", CommandKind::View, "seismic", QT_TRANSLATE_NOOP("PaleoCommands", "井震剖面"), QT_TRANSLATE_NOOP("PaleoCommands", "打开井震剖面工作台"), kUi},
    {"view.seismic3d", CommandKind::View, "seismic", QT_TRANSLATE_NOOP("PaleoCommands", "三维视口"), QT_TRANSLATE_NOOP("PaleoCommands", "打开三维地震体立体视口"), kUi},
    {"view.seismic2d", CommandKind::View, "seismic", QT_TRANSLATE_NOOP("PaleoCommands", "地震剖面"), QT_TRANSLATE_NOOP("PaleoCommands", "打开二维地震与井震标定剖面"), kUi},
    {"view.seismicSectionObjects", CommandKind::View, "seismic", QT_TRANSLATE_NOOP("PaleoCommands", "地震剖面对象"),
     QT_TRANSLATE_NOOP("PaleoCommands", "管理地震剖面数据对象（剖面信息、地层属性、平面测线与点位标注）并与平面图位置联动"),
     kUi},
    {"view.errorHistory", CommandKind::View, "view", QT_TRANSLATE_NOOP("PaleoCommands", "错误历史"), QT_TRANSLATE_NOOP("PaleoCommands", "打开错误历史面板"),
     SurfaceContextMenu | SurfaceLocator},
    {"view.theme.dark", CommandKind::View, "view", QT_TRANSLATE_NOOP("PaleoCommands", "深色模式"), QT_TRANSLATE_NOOP("PaleoCommands", "切换浅色/深色主题"),
     SurfaceContextMenu | SurfaceLocator},
    {"view.density.compact", CommandKind::View, "view", QT_TRANSLATE_NOOP("PaleoCommands", "紧凑密度"), QT_TRANSLATE_NOOP("PaleoCommands", "切换舒适/紧凑界面密度"),
     SurfaceContextMenu | SurfaceLocator},
    {"view.more.constraint", CommandKind::View, "well", QT_TRANSLATE_NOOP("PaleoCommands", "单因素图更多工具"),
     QT_TRANSLATE_NOOP("PaleoCommands", "连井剖面、井震剖面、地图导航、相图显示、捕捉与撤销"), kUi},

    // ---- 地图导航（QGIS 原生工具）----
    {"map.pan", CommandKind::View, "map", QT_TRANSLATE_NOOP("PaleoCommands", "平移"), QT_TRANSLATE_NOOP("PaleoCommands", "拖动平移地图"), kUi},
    {"map.zoomIn", CommandKind::View, "map", QT_TRANSLATE_NOOP("PaleoCommands", "放大"), QT_TRANSLATE_NOOP("PaleoCommands", "点击或框选放大"), kUi},
    {"map.zoomOut", CommandKind::View, "map", QT_TRANSLATE_NOOP("PaleoCommands", "缩小"), QT_TRANSLATE_NOOP("PaleoCommands", "点击或框选缩小"), kUi},
    {"map.zoomFull", CommandKind::View, "map", QT_TRANSLATE_NOOP("PaleoCommands", "全图"), QT_TRANSLATE_NOOP("PaleoCommands", "缩放到全部图层"), kUi},
    {"map.identify", CommandKind::View, "map", QT_TRANSLATE_NOOP("PaleoCommands", "识别"), QT_TRANSLATE_NOOP("PaleoCommands", "指针落到要素上时显示悬浮信息，多个命中可切换"), kUi},
    {"map.drawSeismicSection", CommandKind::Command, "map", QT_TRANSLATE_NOOP("PaleoCommands", "绘制剖面"),
     QT_TRANSLATE_NOOP("PaleoCommands", "在平面图上一步绘制折线或吸附连井线并创建地震剖面数据对象"), kUi},

    // ---- ① 资料 ----
    {"data.import.paleomap", CommandKind::Command, "data", QT_TRANSLATE_NOOP("PaleoCommands", "导入现有古地理图"),
     QT_TRANSLATE_NOOP("PaleoCommands", "按层位管理古地理图，Shapefile 配套文件作为一项"), kUi, "stage", "", "数据管理/数据导入", "", "project"},
    {"data.import.offlineBasemap", CommandKind::Command, "data", QT_TRANSLATE_NOOP("PaleoCommands", "导入离线底图"),
     QT_TRANSLATE_NOOP("PaleoCommands", "将 MBTiles、GeoTIFF 等底图及配套文件复制进工程，供地图离线显示"), kUi | SurfaceMenu, "stage", "",
     "数据管理/数据导入", "", "project"},
    {"data.import.paleomapFolder", CommandKind::Command, "data", QT_TRANSLATE_NOOP("PaleoCommands", "导入图件文件夹"), QT_TRANSLATE_NOOP("PaleoCommands", "递归导入并识别图件层位"),
     kUi, "stage", "", "数据管理/数据导入", "", "project"},
    {"data.import.files", CommandKind::Command, "data", QT_TRANSLATE_NOOP("PaleoCommands", "导入文件"), QT_TRANSLATE_NOOP("PaleoCommands", "选择一个或多个资料文件导入"), kUi, "stage",
     "", "数据管理/数据导入", "", "project"},
    {"data.import.folder", CommandKind::Command, "data", QT_TRANSLATE_NOOP("PaleoCommands", "导入工区文件夹"),
     QT_TRANSLATE_NOOP("PaleoCommands", "确认每个文件的类型后整目录入库"), kUi, "stage", "", "数据管理/数据导入", "", "project"},
    {"data.import.wells", CommandKind::Command, "data", QT_TRANSLATE_NOOP("PaleoCommands", "导入井数据"), QT_TRANSLATE_NOOP("PaleoCommands", "选择一个或多个井位/分层文件入库"), kUi,
     "stage", "", "数据管理/数据导入", "", "project"},
    {"data.import.wellLogs", CommandKind::Command, "data", QT_TRANSLATE_NOOP("PaleoCommands", "导入测井数据"),
     QT_TRANSLATE_NOOP("PaleoCommands", "选择 LAS、DLIS、LIS、XML 或 CSV/TXT/TSV 测井数据"), kUi, "stage", "", "数据管理/数据导入", "", "project"},
    {"data.import.seismic", CommandKind::Command, "data", QT_TRANSLATE_NOOP("PaleoCommands", "导入地震数据"), QT_TRANSLATE_NOOP("PaleoCommands", "选择 SEG-Y 等地震数据文件入库"), kUi,
     "stage", "", "数据管理/数据导入", "", "project"},
    {"data.import.boundary", CommandKind::Command, "data", QT_TRANSLATE_NOOP("PaleoCommands", "导入边界数据"), QT_TRANSLATE_NOOP("PaleoCommands", "选择边界矢量文件入库"), kUi, "stage",
     "", "数据管理/数据导入", "", "project"},
    {"data.list.unresolved", CommandKind::View, "data", QT_TRANSLATE_NOOP("PaleoCommands", "只看未决"), QT_TRANSLATE_NOOP("PaleoCommands", "只显示还有未决关联的数据"), kUi, "ui", "",
     "数据管理/数据列表"},
    {"data.list.refresh", CommandKind::Query, "data", QT_TRANSLATE_NOOP("PaleoCommands", "刷新列表"), QT_TRANSLATE_NOOP("PaleoCommands", "按数据目录重建列表"), kUi, "none", "",
     "数据管理/数据列表"},
    {"data.graph.open", CommandKind::View, "data", QT_TRANSLATE_NOOP("PaleoCommands", "资料图谱"), QT_TRANSLATE_NOOP("PaleoCommands", "查看文件资料关联、版本与成果来源"), kUi, "ui",
     "", "数据管理/数据列表"},
    {"data.preview.maximize", CommandKind::View, "data", QT_TRANSLATE_NOOP("PaleoCommands", "最大化预览"), QT_TRANSLATE_NOOP("PaleoCommands", "暂时收起数据列表和属性面板，让预览占满工作区（不同于文档条上的「专注」）"),
     kUi, "ui", "", "数据管理/数据预览"},

    // ---- ③ 井分析 / 单因素四步 ----
    {"predict.run", CommandKind::Workflow, "well", QT_TRANSLATE_NOOP("PaleoCommands", "运行预测"), QT_TRANSLATE_NOOP("PaleoCommands", "按当前参数运行井相或地震相预测"), kUi, "stage",
     "", "单井相分析/预测运行", "", "project"},
    {"singlefactor.acquire", CommandKind::Workflow, "well", QT_TRANSLATE_NOOP("PaleoCommands", "获取单因素"), QT_TRANSLATE_NOOP("PaleoCommands", "从井数据获取当前层段的单因素值"), kUi,
     "stage", "", "单井相分析/1. 获取单因素", "", "project"},
    {"singlefactor.oneclick", CommandKind::Workflow, "well", QT_TRANSLATE_NOOP("PaleoCommands", "生成等值图"), QT_TRANSLATE_NOOP("PaleoCommands", "获取单因素并生成等值图"), kUi, "stage",
     "", "单井相分析/3. 生成等值图", "", "project"},
    {"constraint.idw", CommandKind::Compute, "well", QT_TRANSLATE_NOOP("PaleoCommands", "生成单因素图"), QT_TRANSLATE_NOOP("PaleoCommands", "约束 IDW 插值生成单因素图"),
     kUi | SurfaceAgent, "stage", "constraint.idw", "单井相分析/3. 生成等值图", "", "project"},
    {"constraint.draw", CommandKind::Command, "well", QT_TRANSLATE_NOOP("PaleoCommands", "绘制约束"), QT_TRANSLATE_NOOP("PaleoCommands", "按参数面板当前形状绘制约束线"), kUi, "stage", "",
     "单井相分析/2. 约束线", "", "project"},
    {"constraint.breakLine", CommandKind::Command, "well", QT_TRANSLATE_NOOP("PaleoCommands", "间隔线"), QT_TRANSLATE_NOOP("PaleoCommands", "绘制间隔线"), kUi, "stage", "",
     "单井相分析/2. 约束线", "", "project"},
    {"constraint.direction", CommandKind::Command, "well", QT_TRANSLATE_NOOP("PaleoCommands", "方向线"), QT_TRANSLATE_NOOP("PaleoCommands", "绘制方向线"), kUi, "stage", "",
     "单井相分析/2. 约束线", "", "project"},
    {"constraint.importBarrier", CommandKind::Command, "well", QT_TRANSLATE_NOOP("PaleoCommands", "导入间隔线"), QT_TRANSLATE_NOOP("PaleoCommands", "从矢量文件导入间隔线"), kUi, "stage",
     "", "单井相分析/2. 约束线", "", "project"},
    {"constraint.importDirection", CommandKind::Command, "well", QT_TRANSLATE_NOOP("PaleoCommands", "导入方向线"), QT_TRANSLATE_NOOP("PaleoCommands", "从矢量文件导入方向线"), kUi,
     "stage", "", "单井相分析/2. 约束线", "", "project"},
    {"singlefactor.contours", CommandKind::Compute, "well", QT_TRANSLATE_NOOP("PaleoCommands", "提取等值线"), QT_TRANSLATE_NOOP("PaleoCommands", "从已发布的单因素栅格提取等值线"),
     kUi | SurfaceAgent, "stage", "singlefactor.contours", "单井相分析/4. 等值线", "", "project"},

    // ---- ⑤ 编图 / ⑥ 检查发布 ----
    {"compose.newMap", CommandKind::Workflow, "compose", QT_TRANSLATE_NOOP("PaleoCommands", "新建空白相图"), QT_TRANSLATE_NOOP("PaleoCommands", "在当前层位新建空白相图并开始绘制"), kUi,
     "stage", "", "古地理编图/编图链", "", "project"},
    {"compose.sourcesink.new", CommandKind::Workflow, "compose", QT_TRANSLATE_NOOP("PaleoCommands", "新建源汇系统"), QT_TRANSLATE_NOOP("PaleoCommands", "在选中地层格架单元下新建源汇系统文档"), kUi,
     "stage", "", "古地理编图/源汇", "", "project"},
    {"compose.sourcesink.drawSource", CommandKind::Command, "compose", QT_TRANSLATE_NOOP("PaleoCommands", "绘制源"),
     QT_TRANSLATE_NOOP("PaleoCommands", "在平面画布落点并设置方位角属性 azimuthDeg"), kUi,
     "stage", "", "古地理编图/源汇", "", "project"},
    {"compose.sourcesink.drawSink", CommandKind::Command, "compose", QT_TRANSLATE_NOOP("PaleoCommands", "绘制汇"), QT_TRANSLATE_NOOP("PaleoCommands", "在平面画布绘制汇多边形"), kUi,
     "stage", "", "古地理编图/源汇", "", "project"},
    {"compose.sourcesink.importSinkFromFacies", CommandKind::Command, "compose",
     QT_TRANSLATE_NOOP("PaleoCommands", "从古地理图取汇"),
     QT_TRANSLATE_NOOP("PaleoCommands", "从当前相面图层的选中要素生成汇，保留内环和部件并记录来源"),
     SurfaceLocator, "stage", "", "古地理编图/源汇", "", "project"},
    {"compose.sourcesink.importFromSeismic", CommandKind::Command, "compose",
     QT_TRANSLATE_NOOP("PaleoCommands", "引入地震源点"),
     QT_TRANSLATE_NOOP("PaleoCommands", "从工程地震剖面标注点批量引入源点并保留溯源"), kUi,
     "stage", "", "古地理编图/源汇", "", "project"},
    {"compose.sourcesink.open", CommandKind::View, "compose", QT_TRANSLATE_NOOP("PaleoCommands", "打开 / 编辑"), QT_TRANSLATE_NOOP("PaleoCommands", "打开或编辑已有源汇系统"), kUi,
     "stage", "", "古地理编图/源汇", "", "project"},
    {"compose.sourcesink.editAzimuth", CommandKind::Command, "compose", QT_TRANSLATE_NOOP("PaleoCommands", "编辑源方位"),
     QT_TRANSLATE_NOOP("PaleoCommands", "修改已有源点的方位角属性 azimuthDeg"), kUi,
     "stage", "", "古地理编图/源汇", "", "project"},
    {"compose.sourcesink.saveVersion", CommandKind::Workflow, "compose", QT_TRANSLATE_NOOP("PaleoCommands", "保存版本"),
     QT_TRANSLATE_NOOP("PaleoCommands", "将当前源汇系统工作副本提交为目录受管版本"), kUi,
     "stage", "", "古地理编图/源汇", "", "project"},
    {"compose.sourcesink.publish", CommandKind::Workflow, "compose", QT_TRANSLATE_NOOP("PaleoCommands", "发布成果"),
     QT_TRANSLATE_NOOP("PaleoCommands", "发布源汇系统 OUTPUT 成果并登记到工区图件输出"), kUi,
     "stage", "", "古地理编图/源汇", "", "project"},
    {"compose.sourcesink.exportVector", CommandKind::Command, "compose", QT_TRANSLATE_NOOP("PaleoCommands", "导出矢量"),
     QT_TRANSLATE_NOOP("PaleoCommands", "导出源汇系统为 GPKG/SHP/GeoJSON 并保留点几何与 azimuthDeg"), kUi,
     "stage", "", "古地理编图/源汇", "", "project"},
    {"compose.thicknessChain", CommandKind::Workflow, "compose", QT_TRANSLATE_NOOP("PaleoCommands", "生成等厚图"), QT_TRANSLATE_NOOP("PaleoCommands", "按当前层位运行编图厚度链"), kUi,
     "stage", "", "古地理编图/编图链", "", "project"},
    {"compose.fuse", CommandKind::Workflow, "compose", QT_TRANSLATE_NOOP("PaleoCommands", "合成编图"), QT_TRANSLATE_NOOP("PaleoCommands", "融合依据生成相图"), kUi, "stage", "",
     "古地理编图/编图链", "", "project"},
    {"compose.polygonize", CommandKind::Workflow, "compose", QT_TRANSLATE_NOOP("PaleoCommands", "转为相多边形"), QT_TRANSLATE_NOOP("PaleoCommands", "把相栅格转为相多边形"), kUi,
     "stage", "", "古地理编图/编图链", "", "project"},
    {"compose.export.pdf", CommandKind::Command, "compose", QT_TRANSLATE_NOOP("PaleoCommands", "导出地质图"), QT_TRANSLATE_NOOP("PaleoCommands", "把当前层位图导出为 PDF。"),
     kUi | SurfaceMenu, "export", "", "古地理编图/图件输出", "", "project"},
    {"compose.designer", CommandKind::View, "compose", QT_TRANSLATE_NOOP("PaleoCommands", "图件设计器"), QT_TRANSLATE_NOOP("PaleoCommands", "打开图件设计器"), kUi, "ui", "",
     "古地理编图/图件输出"},
    {"compose.mapbook", CommandKind::View, "compose", QT_TRANSLATE_NOOP("PaleoCommands", "地图册"), QT_TRANSLATE_NOOP("PaleoCommands", "打开地图册批量导出"), kUi, "ui", "",
     "古地理编图/图件输出"},
    {"compose.saveVersion", CommandKind::Command, "compose", QT_TRANSLATE_NOOP("PaleoCommands", "保存版本"), QT_TRANSLATE_NOOP("PaleoCommands", "把当前图件登记为新版本"), kUi, "stage",
     "", "古地理编图/图件输出", "", "project"},
    {"compose.library.store", CommandKind::Workflow, "compose",
     QT_TRANSLATE_NOOP("PaleoCommands", "存入图库"),
     QT_TRANSLATE_NOOP("PaleoCommands", "把已登记的编图版本存回古地理图库，并同步登记到数据底座"),
     SurfaceLocator, "stage", "", "古地理编图/图件输出", "", "project"},
    {"compose.publish", CommandKind::Command, "release", QT_TRANSLATE_NOOP("PaleoCommands", "发布"), QT_TRANSLATE_NOOP("PaleoCommands", "发布当前图件版本"), kUi, "publish", "",
     "古地理编图/图件输出", "", "project"},
    {"compose.editBasis", CommandKind::View, "compose", QT_TRANSLATE_NOOP("PaleoCommands", "编辑依据"), QT_TRANSLATE_NOOP("PaleoCommands", "打开编图依据编辑"), kUi, "ui", "",
     "古地理编图/编辑依据"},
    {"compose.editPaleomap", CommandKind::Command, "compose", QT_TRANSLATE_NOOP("PaleoCommands", "编辑古地理图"),
     QT_TRANSLATE_NOOP("PaleoCommands", "加载或定位古地理图矢量层并进入面要素编辑模式"), SurfaceLocator, "ui", "", "古地理编图"},
    {"compose.overlayLayer", CommandKind::Command, "compose", QT_TRANSLATE_NOOP("PaleoCommands", "叠加参考图层…"),
     QT_TRANSLATE_NOOP("PaleoCommands", "将平面图、单因素图、已有古地理图或外部文件作为参考图层叠加到当前地图"), SurfaceLocator, "ui", "", "参考对照"},
    {"compose.references", CommandKind::View, "compose", QT_TRANSLATE_NOOP("PaleoCommands", "参考资料"), QT_TRANSLATE_NOOP("PaleoCommands", "打开编图参考资料面板"), kUi, "ui", "",
     "古地理编图/编辑依据"},
    {"compose.splitMap2D", CommandKind::View, "compose", QT_TRANSLATE_NOOP("PaleoCommands", "新建同屏 2D 对比图"),
     QT_TRANSLATE_NOOP("PaleoCommands", "在右侧分屏新建联动视口的独立 2D 地图，可切换独立图层组合对照编辑"), SurfaceLocator, "ui", "", "参考对照"},
    {"compose.splitReferenceView", CommandKind::View, "compose", QT_TRANSLATE_NOOP("PaleoCommands", "同屏打开其他视图…"),
     QT_TRANSLATE_NOOP("PaleoCommands", "选择井道图、地震剖面、单因素图或参考图片在右侧同屏对照显示"), SurfaceLocator, "ui", "", "参考对照"},
    {"validate.run", CommandKind::Workflow, "release", QT_TRANSLATE_NOOP("PaleoCommands", "运行验证"), QT_TRANSLATE_NOOP("PaleoCommands", "用井点残差检查当前成果"), kUi, "stage", "",
     "验证", "", "project"},
    {"validate.openSection", CommandKind::View, "release", QT_TRANSLATE_NOOP("PaleoCommands", "看这条剖面"), QT_TRANSLATE_NOOP("PaleoCommands", "打开验证问题所在的地震剖面"), kUi, "ui",
     "", "联动定位"},

    // ---- 矢量编辑（PaleoEditingToolbar 共享动作；QAction 本身即实现）----
    {"edit.select", CommandKind::Command, "edit", QT_TRANSLATE_NOOP("PaleoCommands", "选择要素"), "", kUi, "ui", "", "矢量编辑"},
    {"edit.addFeature", CommandKind::Command, "edit", QT_TRANSLATE_NOOP("PaleoCommands", "添加要素"), "", kUi, "stage", "", "矢量编辑"},
    {"edit.addPoint", CommandKind::Command, "edit", QT_TRANSLATE_NOOP("PaleoCommands", "添加点"), "", kUi, "stage", "", "矢量编辑"},
    {"edit.addLine", CommandKind::Command, "edit", QT_TRANSLATE_NOOP("PaleoCommands", "添加线"), "", kUi, "stage", "", "矢量编辑"},
    {"edit.addPolygon", CommandKind::Command, "edit", QT_TRANSLATE_NOOP("PaleoCommands", "添加面"), "", kUi, "stage", "", "矢量编辑"},
    {"edit.reshape", CommandKind::Command, "edit", QT_TRANSLATE_NOOP("PaleoCommands", "整形"), "", kUi, "stage", "", "矢量编辑"},
    {"edit.move", CommandKind::Command, "edit", QT_TRANSLATE_NOOP("PaleoCommands", "移动要素"), "", kUi, "stage", "", "矢量编辑"},
    {"edit.splitFeature", CommandKind::Command, "edit", QT_TRANSLATE_NOOP("PaleoCommands", "分割要素"), "", kUi, "stage", "", "矢量编辑"},
    {"edit.addRing", CommandKind::Command, "edit", QT_TRANSLATE_NOOP("PaleoCommands", "添加环"), "", kUi, "stage", "", "矢量编辑"},
    {"edit.deleteFeatures", CommandKind::Command, "edit", QT_TRANSLATE_NOOP("PaleoCommands", "删除要素"), "", kUi, "stage", "", "矢量编辑"},
    {"edit.deleteSelection", CommandKind::Command, "edit", QT_TRANSLATE_NOOP("PaleoCommands", "删除所选要素"),
     QT_TRANSLATE_NOOP("PaleoCommands", "删除当前矢量图层中已选中的要素"), kUi, "stage", "", "矢量编辑"},
    {"edit.vertex", CommandKind::Command, "edit", QT_TRANSLATE_NOOP("PaleoCommands", "节点编辑"), "", kUi, "stage", "", "矢量编辑"},
    {"edit.faciesOperations", CommandKind::Command, "edit", QT_TRANSLATE_NOOP("PaleoCommands", "相面分区操作"), "", kUi, "stage", "", "相面分区"},
    {"edit.facies.split", CommandKind::Command, "edit", QT_TRANSLATE_NOOP("PaleoCommands", "分割所选相面"), "", kUi, "stage", "", "相面分区"},
    {"edit.facies.paint", CommandKind::Command, "edit", QT_TRANSLATE_NOOP("PaleoCommands", "新建 / 覆盖相面"), "", kUi, "stage", "", "相面分区"},
    {"edit.facies.merge", CommandKind::Command, "edit", QT_TRANSLATE_NOOP("PaleoCommands", "合并所选相面"), "", kUi, "stage", "", "相面分区"},
    {"edit.topological", CommandKind::Command, "edit", QT_TRANSLATE_NOOP("PaleoCommands", "拓扑编辑"), "", kUi, "ui", "", "编辑会话"},
    {"edit.crossLayerTopo", CommandKind::Command, "edit", QT_TRANSLATE_NOOP("PaleoCommands", "跨图层拓扑"), "", kUi, "ui", "", "编辑会话"},
    {"edit.mode", CommandKind::Command, "edit", QT_TRANSLATE_NOOP("PaleoCommands", "编辑模式"), "", kUi, "ui", "", "编辑会话"},
    {"edit.save", CommandKind::Command, "edit", QT_TRANSLATE_NOOP("PaleoCommands", "保存编辑"), "", kUi, "stage", "", "编辑会话"},
    {"edit.cancel", CommandKind::Command, "edit", QT_TRANSLATE_NOOP("PaleoCommands", "取消编辑"), "", kUi, "stage", "", "编辑会话"},
    {"edit.undo", CommandKind::Command, "edit", QT_TRANSLATE_NOOP("PaleoCommands", "撤销"), "", kUi | SurfaceMenu, "stage", "", "吸附与撤销"},
    {"edit.redo", CommandKind::Command, "edit", QT_TRANSLATE_NOOP("PaleoCommands", "重做"), "", kUi | SurfaceMenu, "stage", "", "吸附与撤销"},
    // ---- 原生编辑工具扩展（SurfaceLocator，不增 SurfaceRibbon 104 计数）----
    {"edit.capture.straight", CommandKind::Command, "edit", QT_TRANSLATE_NOOP("PaleoCommands", "直线绘制"), "", SurfaceLocator, "ui", "", "矢量编辑"},
    {"edit.capture.circular", CommandKind::Command, "edit", QT_TRANSLATE_NOOP("PaleoCommands", "圆弧绘制"), "", SurfaceLocator, "ui", "", "矢量编辑"},
    {"edit.capture.streaming", CommandKind::Command, "edit", QT_TRANSLATE_NOOP("PaleoCommands", "流式绘制"), "", SurfaceLocator, "ui", "", "矢量编辑"},
    {"edit.capture.bezier", CommandKind::Command, "edit", QT_TRANSLATE_NOOP("PaleoCommands", "贝塞尔曲线绘制"), "", SurfaceLocator, "ui", "", "矢量编辑"},
    {"edit.capture.nurbs", CommandKind::Command, "edit", QT_TRANSLATE_NOOP("PaleoCommands", "NURBS 曲线绘制"), "", SurfaceLocator, "ui", "", "矢量编辑"},
    {"edit.capture.shape", CommandKind::Command, "edit", QT_TRANSLATE_NOOP("PaleoCommands", "形状绘制"), "", SurfaceLocator, "ui", "", "矢量编辑"},
    {"edit.addOpenForm", CommandKind::Command, "edit", QT_TRANSLATE_NOOP("PaleoCommands", "绘制后填写属性"), "", SurfaceLocator, "ui", "", "矢量编辑"},
    {"edit.vertexAllLayers", CommandKind::Command, "edit", QT_TRANSLATE_NOOP("PaleoCommands", "节点（所有图层）"), "", SurfaceLocator, "stage", "", "矢量编辑"},
    {"edit.vertexEditor", CommandKind::View, "edit", QT_TRANSLATE_NOOP("PaleoCommands", "节点表"), "", SurfaceLocator, "ui", "", "矢量编辑"},
    {"edit.copyMove", CommandKind::Command, "edit", QT_TRANSLATE_NOOP("PaleoCommands", "复制并移动要素"), "", SurfaceLocator, "stage", "", "矢量编辑"},
    {"edit.splitParts", CommandKind::Command, "edit", QT_TRANSLATE_NOOP("PaleoCommands", "分割部件"), "", SurfaceLocator, "stage", "", "矢量编辑"},
    {"edit.mergeFeatures", CommandKind::Command, "edit", QT_TRANSLATE_NOOP("PaleoCommands", "合并所选要素"), "", SurfaceLocator, "stage", "", "矢量编辑"},
    {"edit.mergeAttributes", CommandKind::Command, "edit", QT_TRANSLATE_NOOP("PaleoCommands", "合并所选要素属性"), "", SurfaceLocator, "stage", "", "矢量编辑"},
    {"edit.rotate", CommandKind::Command, "edit", QT_TRANSLATE_NOOP("PaleoCommands", "旋转要素"), "", SurfaceLocator, "stage", "", "矢量编辑"},
    {"edit.scale", CommandKind::Command, "edit", QT_TRANSLATE_NOOP("PaleoCommands", "缩放要素"), "", SurfaceLocator, "stage", "", "矢量编辑"},
    {"edit.simplify", CommandKind::Command, "edit", QT_TRANSLATE_NOOP("PaleoCommands", "简化要素"), "", SurfaceLocator, "stage", "", "矢量编辑"},
    {"edit.offsetCurve", CommandKind::Command, "edit", QT_TRANSLATE_NOOP("PaleoCommands", "偏移曲线"), "", SurfaceLocator, "stage", "", "矢量编辑"},
    {"edit.reverseLine", CommandKind::Command, "edit", QT_TRANSLATE_NOOP("PaleoCommands", "反转线方向"), "", SurfaceLocator, "stage", "", "矢量编辑"},
    {"edit.trimExtend", CommandKind::Command, "edit", QT_TRANSLATE_NOOP("PaleoCommands", "修剪/延伸要素"), "", SurfaceLocator, "stage", "", "矢量编辑"},
    {"edit.fillRing", CommandKind::Command, "edit", QT_TRANSLATE_NOOP("PaleoCommands", "填充环"), "", SurfaceLocator, "stage", "", "矢量编辑"},
    {"edit.deleteRing", CommandKind::Command, "edit", QT_TRANSLATE_NOOP("PaleoCommands", "删除环"), "", SurfaceLocator, "stage", "", "矢量编辑"},
    {"edit.addPart", CommandKind::Command, "edit", QT_TRANSLATE_NOOP("PaleoCommands", "添加部件"), "", SurfaceLocator, "stage", "", "矢量编辑"},
    {"edit.deletePart", CommandKind::Command, "edit", QT_TRANSLATE_NOOP("PaleoCommands", "删除部件"), "", SurfaceLocator, "stage", "", "矢量编辑"},
    {"edit.cut", CommandKind::Command, "edit", QT_TRANSLATE_NOOP("PaleoCommands", "剪切要素"), "", SurfaceLocator, "stage", "", "矢量编辑"},
    {"edit.copy", CommandKind::Command, "edit", QT_TRANSLATE_NOOP("PaleoCommands", "复制要素"), "", SurfaceLocator, "ui", "", "矢量编辑"},
    {"edit.paste", CommandKind::Command, "edit", QT_TRANSLATE_NOOP("PaleoCommands", "粘贴要素"), "", SurfaceLocator, "stage", "", "矢量编辑"},
    {"edit.cad", CommandKind::View, "edit", QT_TRANSLATE_NOOP("PaleoCommands", "高级数字化 (CAD)"), "", SurfaceLocator | SurfaceShortcut, "ui", "", "矢量编辑", "map.edit.cad"},

    // ---- 只给 Agent / 批处理的 Callable 能力（无 ribbon 入口；U3 起由检查器生成表单）----
    {"depth.convert_batch", CommandKind::Compute, "well", QT_TRANSLATE_NOOP("PaleoCommands", "时深批量转换"), QT_TRANSLATE_NOOP("PaleoCommands", "按速度模型批量转换井样点深度"),
     SurfaceAgent, "stage", "depth.convert_batch"},
    {"seismic.attributes.compute", CommandKind::Compute, "seismic", QT_TRANSLATE_NOOP("PaleoCommands", "地震属性计算"),
     QT_TRANSLATE_NOOP("PaleoCommands", "RMS、包络与相干属性计算"), SurfaceAgent, "stage", "seismic.attributes.compute"},
    // I1 地统计原子：无约束地统计，复用工具表同一中文源串，不新增 ribbon 入口。
    {"geostat.kriging", CommandKind::Compute, "well", QT_TRANSLATE_NOOP("PaleoCommands", "地统计普通克里金"),
     QT_TRANSLATE_NOOP("PaleoCommands", "对受管井点样本做普通克里金插值（OUTPUT 估值 + VARIANCE 克里金方差栅格），成果为 catalog 受管版本，不自动显示。无约束地统计范围：不消费工程约束、屏障或协变量。prepare 物化样本快照并回包冻结计划（样本数/单位/网格/资源估算）；"
                                        "compute-only 按冻结计划计算；publish 仅发布已计算结果。"),
     SurfaceAgent, "stage", "geostat.kriging"},
    {"geostat.sgs", CommandKind::Compute, "well", QT_TRANSLATE_NOOP("PaleoCommands", "序贯高斯模拟"),
     QT_TRANSLATE_NOOP("PaleoCommands", "对受管井点样本做固定种子的序贯高斯模拟（OUTPUT 均值 + STD 模拟离散度栅格；STD 是实现间的离散程度，不是克里金方差、置信度或通过阈值），成果为 catalog 受管版本，不自动显示。首版冻结 persistRealizations=false："
                                        "不生成 MEMBER_n 个体实现文件。无约束地统计范围同克里金工具。"),
     SurfaceAgent, "stage", "geostat.sgs"},
    // J1 测井岩石物理原子：复用工具表同一中文名称；成果是受管计算曲线（LAS+QC），
    // 不写回 well_log 模型。Agent-only，不新增 ribbon 入口。
    {"well.petrophysics_curve", CommandKind::Compute, "well", QT_TRANSLATE_NOOP("PaleoCommands", "测井岩石物理曲线"),
     QT_TRANSLATE_NOOP("PaleoCommands", "对一口明确的井、一个已声明 MD 的有限采样窗，用闭合的八种命名公式之一（泥质含量×4、孔隙度×3、Archie 含水饱和度）计算一条派生曲线：prepare 物化有限数值快照并回包冻结事实，compute-only 按冻结计划计算（私有成果，不发布），"
                                        "publish 成组提交 LAS+QC 为 catalog 受管 agent_result 版本，不重复计算。成果不写入 Data_service 测井模型，不自动设主选、编辑地层或改变显示。"),
     SurfaceAgent, "stage", "well.petrophysics_curve"},
    // K1 单道相对阻抗反演原子：Agent-only，不新增 ribbon 入口。
    {"seismic.trace_relative_inversion", CommandKind::Compute, "seismic", QT_TRANSLATE_NOOP("PaleoCommands", "单道相对阻抗反演"),
     QT_TRANSLATE_NOOP("PaleoCommands", "对已投影地震体的单条完整 TWT 道执行相对阻抗反演（bandlimited=去均值对数相对阻抗，sparse_spike=种子 1 递推相对阻抗；固定 lowFreq=nullptr，不输出绝对声阻抗），要求显式 Ricker 子波与正 amplitude_scale。"
                                        "prepare 物化全道与子波快照，compute-only 生成四端口私有成果（REFLECTIVITY.f32/RELATIVE.f32/WAVELET.json/QC.json），publish 成组提交而不重算。"),
     SurfaceAgent, "stage", "seismic.trace_relative_inversion"},
    // L1 井曲线合成地震记录原子：Agent-only，不新增 ribbon 入口。
    {"well.synthetic_trace", CommandKind::Compute, "well", QT_TRANSLATE_NOOP("PaleoCommands", "井曲线合成地震记录"),
     QT_TRANSLATE_NOOP("PaleoCommands", "基于已声明 MD/单位/起算面的 AC、DEN 同轴连续窗口及已确认逐井 TimeDepth 选择，计算固定 2 ms 步长零相位 Ricker 归一化合成地震记录（0 < ricker_hz < 250，缺省 25 Hz）。prepare 物化不可变数值快照，"
                                        "compute-only 仅继承 prepare 生成三端口私有成果（TIME.f64le/AMPLITUDE.f32le/QC.json），publish 成组提交而不重算。"),
     SurfaceAgent, "stage", "well.synthetic_trace"},
    // M4 受管测井曲线受限表达式原子：Agent-only，不新增 ribbon 入口。
    {"well.curve_expression", CommandKind::Compute, "well", QT_TRANSLATE_NOOP("PaleoCommands", "测井曲线受限表达式计算"),
     QT_TRANSLATE_NOOP("PaleoCommands", "在明确 WellRef、已声明 MD 参考轴及 0–8 个严格同轴别名曲线上执行既有纯 C++ 受限 curveexpr DSL 逐点求值，不插值、不自动换算值单位，输出单位默认 unknown。prepare 冻结不可变快照，"
                                        "compute-only 生成三端口私有成果（expression.las/rows.bin/qc.json），publish 提交 agent_result 而不重算。"),
     SurfaceAgent, "stage", "well.curve_expression"},
    // M1 多曲线聚类模型拟合与应用原子：Agent-only，不新增 ribbon 入口。
    {"well.cluster_model", CommandKind::Compute, "well", QT_TRANSLATE_NOOP("PaleoCommands", "多曲线聚类模型拟合与应用"),
     QT_TRANSLATE_NOOP("PaleoCommands", "对同一口井 2–8 条有序曲线的显式连续行窗做原生聚类：fit 用 KMeans 或对角 GMM 拟合并保存实际模型与训练变换（全样本 Welford 总体 mean/sd，常量列 sd=1）；apply 用认证 model_ref 把同一模型及训练变换应用到另一口井，"
                                        "只做 predict 不重拟合、不重估均值。簇码是模型中心的原始 0-based 顺序，无地质含义；confidence 在 KMeans 为相对平方距离 margin（k=1 恒 1）、在 GMM 为最大 posterior，均非地质置信度。"
                                        "prepare 物化不可变数值快照，compute-only 生成四端口私有成果（MODEL.json/LABELS.las/ROWS.bin/QC.json），publish 成组提交而不重算。"),
     SurfaceAgent, "stage", "well.cluster_model"},
    // I2 地层单元 ONNX 原子：能力是 Callable，但此前缺这一行——登记表自检
    // （agentSurfaceIsExactlyCallableCapabilities）在基线上即差这一项；按 I1 同款补齐。
    {"unit.onnx_predict", CommandKind::Compute, "strat", QT_TRANSLATE_NOOP("PaleoCommands", "地层单元 ONNX 预测"),
     QT_TRANSLATE_NOOP("PaleoCommands", "对明确的地层分析单元从受管地震体提取 64×64 层段窗口 RMS，交给工程 models/ 注册表内钉 SHA 的本地 ONNX 分类模型推理。prepare 冻结模型/来源/单元并物化输入；"
                                        "compute-only 只接受 prepare 的 source_operation_id；publish 只提交已计算的 source_operation_id，不重复推理。类别输出是模型通道索引，不带地质标签映射；不自动选择或显示图层。"),
     SurfaceAgent, "stage", "unit.onnx_predict"},
    {"python.generated_outputs", CommandKind::Compute, "data", QT_TRANSLATE_NOOP("PaleoCommands", "Python 表格与图像成果计算"), "",
     SurfaceAgent, "stage", "python.generated_outputs", "", "", "project"},
    {"python.numeric_table_outputs", CommandKind::Compute, "data", QT_TRANSLATE_NOOP("PaleoCommands", "Python 数值表成果计算"), "",
     SurfaceAgent, "stage", "python.numeric_table_outputs", "", "", "project"},
    {"python.seismic_trace_compute", CommandKind::Compute, "seismic", QT_TRANSLATE_NOOP("PaleoCommands", "Python 地震道计算"), "",
     SurfaceAgent, "stage", "python.seismic_trace_compute", "", "", "project"},
    {"python.numeric_table_compute", CommandKind::Compute, "data", QT_TRANSLATE_NOOP("PaleoCommands", "Python 数值表计算"), "",
     SurfaceAgent, "stage", "python.numeric_table_compute", "", "", "project"},
    {"python.well_curve_quality", CommandKind::Compute, "well", QT_TRANSLATE_NOOP("PaleoCommands", "测井曲线质量分析"), "",
     SurfaceAgent, "stage", "python.well_curve_quality", "", "", "project"},
    {"python.attribute_correlation", CommandKind::Compute, "well", QT_TRANSLATE_NOOP("PaleoCommands", "井曲线属性相关性分析"), "",
     SurfaceAgent, "stage", "python.attribute_correlation", "", "", "project"},
    {"python.generated_compute", CommandKind::Compute, "well", QT_TRANSLATE_NOOP("PaleoCommands", "Python 井曲线计算"), "",
     SurfaceAgent, "stage", "python.generated_compute", "", "", "project"},
    // ---- 剖面视图 / 对象 / 源汇内部编排命令（避免 CommandDispatcher::bind 静默拒绑）----
    {"view.openSeismicSectionTab", CommandKind::View, "seismic", QT_TRANSLATE_NOOP("PaleoCommands", "打开地震剖面页签"),
     QT_TRANSLATE_NOOP("PaleoCommands", "在独立页签中打开指定地震剖面对象视图"), SurfaceContextMenu, "ui"},
    {"view.openSeismicSectionSplit", CommandKind::View, "seismic", QT_TRANSLATE_NOOP("PaleoCommands", "分屏打开地震剖面"),
     QT_TRANSLATE_NOOP("PaleoCommands", "在平面与剖面分屏视图中打开指定地震剖面对象"), SurfaceContextMenu, "ui"},
    {"view.focusOpenSeismicSectionTab", CommandKind::View, "seismic", QT_TRANSLATE_NOOP("PaleoCommands", "定位已打开地震剖面"),
     QT_TRANSLATE_NOOP("PaleoCommands", "切换到已打开的地震剖面页签"), SurfaceContextMenu, "ui"},
    {"view.openWellSectionTab", CommandKind::View, "strat", QT_TRANSLATE_NOOP("PaleoCommands", "打开连井剖面页签"),
     QT_TRANSLATE_NOOP("PaleoCommands", "在独立页签中打开指定连井剖面视图"), SurfaceContextMenu, "ui"},
    {"view.focusOpenWellSectionTab", CommandKind::View, "strat", QT_TRANSLATE_NOOP("PaleoCommands", "定位已打开连井剖面"),
     QT_TRANSLATE_NOOP("PaleoCommands", "切换到已打开的连井剖面页签"), SurfaceContextMenu, "ui"},
    {"view.projectSectionTo3D", CommandKind::View, "seismic", QT_TRANSLATE_NOOP("PaleoCommands", "投影剖面到三维"),
     QT_TRANSLATE_NOOP("PaleoCommands", "将指定地震剖面对象投影到三维地震视口"), SurfaceContextMenu, "ui"},
    {"seismicSection.setActive", CommandKind::View, "seismic", QT_TRANSLATE_NOOP("PaleoCommands", "设为当前剖面"),
     QT_TRANSLATE_NOOP("PaleoCommands", "切换当前激活的地震剖面对象"), SurfaceContextMenu, "ui"},
    {"seismic.exportGeoJsonCsv", CommandKind::Command, "seismic", QT_TRANSLATE_NOOP("PaleoCommands", "导出剖面 GeoJSON/CSV"),
     QT_TRANSLATE_NOOP("PaleoCommands", "导出地震剖面测线与标注点为 GeoJSON 或 CSV"), SurfaceContextMenu, "export"},
    {"seismic.exportPresentation", CommandKind::Command, "seismic", QT_TRANSLATE_NOOP("PaleoCommands", "导出剖面展示图"),
     QT_TRANSLATE_NOOP("PaleoCommands", "导出带标注的地震剖面展示图"), SurfaceContextMenu, "export"},
    {"seismic.linkMarkerAsEvidence", CommandKind::Command, "seismic", QT_TRANSLATE_NOOP("PaleoCommands", "标注点关联为证据"),
     QT_TRANSLATE_NOOP("PaleoCommands", "将剖面标注点登记为地质解释证据"), SurfaceContextMenu, "stage"},
    {"seismic.publishGisLayer", CommandKind::Command, "seismic", QT_TRANSLATE_NOOP("PaleoCommands", "发布剖面 GIS 图层"),
     QT_TRANSLATE_NOOP("PaleoCommands", "将地震剖面对象及标注发布为 GIS 图层"), SurfaceContextMenu, "publish"},
    {"compose.sourcesink.addFromSeismicMarker", CommandKind::Command, "compose",
     QT_TRANSLATE_NOOP("PaleoCommands", "从剖面标注添加源汇"),
     QT_TRANSLATE_NOOP("PaleoCommands", "以剖面标注点创建或关联源汇要素"), SurfaceContextMenu, "stage"},
    {"compose.sourcesink.jumpToOrigin", CommandKind::View, "compose", QT_TRANSLATE_NOOP("PaleoCommands", "跳转到源汇来源"),
     QT_TRANSLATE_NOOP("PaleoCommands", "从源汇要素跳回其来源剖面与标注位置"), SurfaceContextMenu, "ui"},
    {"compose.sourcesink.realignOrigin", CommandKind::Command, "compose", QT_TRANSLATE_NOOP("PaleoCommands", "对齐源汇来源位置"),
     QT_TRANSLATE_NOOP("PaleoCommands", "按来源剖面标注点重新对齐源汇位置"), SurfaceContextMenu, "stage"},
    // ---- 面板文档入口 / 内部编排命令（PR-0.4 退场 dock 后补真实入口）----
    {"view.open.faciesMapping", CommandKind::View, "compose", QT_TRANSLATE_NOOP("PaleoCommands", "相图合成"),
     QT_TRANSLATE_NOOP("PaleoCommands", "打开相图合成面板，按层位生成草稿相图并查看 QA 报告"), SurfaceLocator, "ui"},
    {"view.open.propertyModel", CommandKind::View, "seismic", QT_TRANSLATE_NOOP("PaleoCommands", "属性建模"),
     QT_TRANSLATE_NOOP("PaleoCommands", "打开属性建模面板，按层位与曲线建立三维属性体"), SurfaceLocator, "ui"},
    {"shell.onClassificationChanged", CommandKind::View, "strat", QT_TRANSLATE_NOOP("PaleoCommands", "刷新层位选择"),
     QT_TRANSLATE_NOOP("PaleoCommands", "应用地层分类后刷新层位选择器与层段列表"), SurfaceContextMenu, "ui"},
    {"ai.openConfiguration", CommandKind::Command, "view", QT_TRANSLATE_NOOP("PaleoCommands", "AI 助手配置"),
     QT_TRANSLATE_NOOP("PaleoCommands", "打开 AI 助手模型与接口配置对话框"), SurfaceContextMenu, "ui"},
};

QStringList splitList(const char *s) {
  const QString text = QString::fromLatin1(s);
  return text.isEmpty() ? QStringList() : text.split(QLatin1Char(','), Qt::SkipEmptyParts);
}

const QVector<CommandSpec> &table() {
  static const QVector<CommandSpec> specs = [] {
    QVector<CommandSpec> out;
    out.reserve(int(sizeof(kRows) / sizeof(kRows[0])));
    for (const Row &r : kRows) {
      CommandSpec s;
      s.commandId = QString::fromLatin1(r.id);
      s.kind = r.kind;
      s.stageId = QString::fromLatin1(r.stage);
      s.title = r.title;
      s.tooltip = r.tooltip;
      s.surfaces = r.surfaces;
      s.effect = QString::fromLatin1(r.effect);
      s.capabilityId = QString::fromLatin1(r.capability);
      s.ribbonGroup = QString::fromUtf8(r.group);
      s.shortcutId = QString::fromLatin1(r.shortcut);
      s.requiredContext = splitList(r.context);
      out << s;
    }
    return out;
  }();
  return specs;
}

struct DynamicEntry {
  CommandSpec spec;
  QByteArray titleUtf8;
  QByteArray tooltipUtf8;
};

struct DynamicStore {
  QMutex mutex;
  QVector<DynamicEntry> entries;
};

DynamicStore &dynamicStore() {
  static DynamicStore store;
  return store;
}

QVector<CommandSpec> dynamicSpecsSnapshot() {
  auto &store = dynamicStore();
  QMutexLocker lock(&store.mutex);
  QVector<CommandSpec> out;
  out.reserve(store.entries.size());
  for (const auto &entry : store.entries)
    out << entry.spec;
  return out;
}

QStringList validateSpecsList(const QVector<CommandSpec> &specs, QSet<QString> *seenIds = nullptr,
                              QSet<QString> *seenShortcuts = nullptr) {
  QStringList errors;
  QSet<QString> localIds, localShortcuts;
  QSet<QString> &ids = seenIds ? *seenIds : localIds;
  QSet<QString> &shortcuts = seenShortcuts ? *seenShortcuts : localShortcuts;
  const QStringList stages = CommandRegistry::knownStages();
  const QStringList effects = {QStringLiteral("none"), QStringLiteral("stage"), QStringLiteral("publish"),
                               QStringLiteral("export"), QStringLiteral("ui")};
  for (const CommandSpec &s : specs) {
    const QString id = s.commandId;
    if (id.isEmpty() || id.contains(QLatin1Char(' ')))
      errors << QStringLiteral("invalid command id '%1'").arg(id);
    if (ids.contains(id))
      errors << QStringLiteral("%1: duplicate command id").arg(id);
    ids.insert(id);
    if (!s.title || !*s.title)
      errors << QStringLiteral("%1: empty title").arg(id);
    if (!stages.contains(s.stageId))
      errors << QStringLiteral("%1: unknown stage '%2'").arg(id, s.stageId);
    if (!effects.contains(s.effect))
      errors << QStringLiteral("%1: unknown effect '%2'").arg(id, s.effect);
    if (s.surfaces == SurfaceNone)
      errors << QStringLiteral("%1: no entry surface").arg(id);
    if (!s.shortcutId.isEmpty()) {
      if (shortcuts.contains(s.shortcutId))
        errors << QStringLiteral("%1: shortcut '%2' bound twice").arg(id, s.shortcutId);
      shortcuts.insert(s.shortcutId);
      if (!s.hasSurface(SurfaceShortcut))
        errors << QStringLiteral("%1: shortcutId without Shortcut surface").arg(id);
    }
    if (s.kind == CommandKind::View && !s.capabilityId.isEmpty())
      errors << QStringLiteral("%1: view command must not reference a capability").arg(id);
    if (s.kind == CommandKind::Compute && s.capabilityId.isEmpty())
      errors << QStringLiteral("%1: compute command without capabilityId").arg(id);
    CapabilitySpec cap;
    if (!s.capabilityId.isEmpty()) {
      cap = CapabilityRegistry::spec(s.capabilityId, s.contractVersion);
      if (cap.capabilityId.isEmpty())
        errors << QStringLiteral("%1: capability '%2' v%3 not in CapabilityRegistry")
                      .arg(id, s.capabilityId)
                      .arg(s.contractVersion);
      else if (s.kind == CommandKind::Compute && s.commandId != s.capabilityId)
        errors << QStringLiteral("%1: compute command id must equal its capability id").arg(id);
    }
    if (s.hasSurface(SurfaceAgent)) {
      if (s.capabilityId.isEmpty())
        errors << QStringLiteral("%1: agent surface needs a capability").arg(id);
      else if (cap.exposure != CapabilityExposure::Callable)
        errors << QStringLiteral("%1: agent surface needs a Callable capability (is %2)")
                      .arg(id, capabilityExposureName(cap.exposure));
    }
  }
  return errors;
}

} // namespace

QString commandKindName(CommandKind kind) {
  switch (kind) {
  case CommandKind::Query:
    return QStringLiteral("query");
  case CommandKind::Command:
    return QStringLiteral("command");
  case CommandKind::Compute:
    return QStringLiteral("compute");
  case CommandKind::Workflow:
    return QStringLiteral("workflow");
  case CommandKind::View:
    return QStringLiteral("view");
  }
  return QStringLiteral("command");
}

QVector<CommandSpec> CommandRegistry::all() {
  QVector<CommandSpec> out = table();
  out += dynamicSpecsSnapshot();
  return out;
}

CommandSpec CommandRegistry::spec(const QString &commandId, int contractVersion) {
  for (const CommandSpec &s : table())
    if (s.commandId == commandId && s.contractVersion == contractVersion)
      return s;
  for (const CommandSpec &s : dynamicSpecsSnapshot())
    if (s.commandId == commandId && s.contractVersion == contractVersion)
      return s;
  return {};
}

bool CommandRegistry::contains(const QString &commandId) {
  for (const CommandSpec &s : table())
    if (s.commandId == commandId)
      return true;
  for (const CommandSpec &s : dynamicSpecsSnapshot())
    if (s.commandId == commandId)
      return true;
  return false;
}

QVector<CommandSpec> CommandRegistry::forStage(const QString &stageId) {
  QVector<CommandSpec> out;
  for (const CommandSpec &s : all())
    if (s.stageId == stageId)
      out << s;
  return out;
}

QVector<CommandSpec> CommandRegistry::forDocKind(const QString &docKind) {
  QVector<CommandSpec> out;
  for (const CommandSpec &s : all())
    if (s.docKinds.contains(docKind))
      out << s;
  return out;
}

QVector<CommandSpec> CommandRegistry::forSurface(CommandSurface surface) {
  QVector<CommandSpec> out;
  for (const CommandSpec &s : all())
    if (s.hasSurface(surface))
      out << s;
  return out;
}

QStringList CommandRegistry::agentCommandIds() {
  QStringList out;
  for (const CommandSpec &s : all())
    if (s.hasSurface(SurfaceAgent))
      out << s.commandId;
  return out;
}

QStringList CommandRegistry::knownStages() {
  return {QStringLiteral("project"), QStringLiteral("data"),    QStringLiteral("strat"),
          QStringLiteral("well"),    QStringLiteral("seismic"), QStringLiteral("compose"),
          QStringLiteral("release"), QStringLiteral("view"),    QStringLiteral("map"),
          QStringLiteral("edit")};
}

QStringList CommandRegistry::validate() {
  QSet<QString> ids, shortcuts;
  QStringList errors = validateSpecsList(table(), &ids, &shortcuts);
  errors += validateSpecsList(dynamicSpecsSnapshot(), &ids, &shortcuts);
  return errors;
}

paleo::VoidResult CommandRegistry::registerDynamicSpec(const CommandSpec &spec) {
  if (spec.commandId.isEmpty() || spec.commandId.contains(QLatin1Char(' '))) {
    return paleo::VoidResult::error(QStringLiteral("command.invalid"),
                                    QStringLiteral("Command id is empty or contains whitespace"));
  }
  if (!spec.title || !*spec.title) {
    return paleo::VoidResult::error(QStringLiteral("command.invalid"),
                                    QStringLiteral("Command '%1' title is empty").arg(spec.commandId));
  }
  if (!knownStages().contains(spec.stageId)) {
    return paleo::VoidResult::error(QStringLiteral("command.invalid"),
                                    QStringLiteral("Command '%1' has unknown stage '%2'").arg(spec.commandId, spec.stageId));
  }
  for (const CommandSpec &builtin : table()) {
    if (builtin.commandId == spec.commandId) {
      return paleo::VoidResult::error(QStringLiteral("command.duplicate"),
                                      QStringLiteral("Command '%1' collides with built-in command").arg(spec.commandId));
    }
  }
  auto &store = dynamicStore();
  QMutexLocker lock(&store.mutex);
  for (const DynamicEntry &existing : store.entries) {
    if (existing.spec.commandId == spec.commandId) {
      return paleo::VoidResult::error(QStringLiteral("command.duplicate"),
                                      QStringLiteral("Dynamic command '%1' is already registered").arg(spec.commandId));
    }
  }
  DynamicEntry entry;
  entry.spec = spec;
  entry.titleUtf8 = QByteArray(spec.title);
  entry.tooltipUtf8 = spec.tooltip ? QByteArray(spec.tooltip) : QByteArray();
  entry.spec.title = entry.titleUtf8.constData();
  entry.spec.tooltip = entry.tooltipUtf8.constData();
  store.entries.append(std::move(entry));
  // Fix up self-referential const char* pointers after move into QVector storage.
  DynamicEntry &stored = store.entries.last();
  stored.spec.title = stored.titleUtf8.constData();
  stored.spec.tooltip = stored.tooltipUtf8.constData();
  return paleo::VoidResult::ok({});
}

bool CommandRegistry::unregisterDynamicSpec(const QString &commandId) {
  auto &store = dynamicStore();
  QMutexLocker lock(&store.mutex);
  for (int i = 0; i < store.entries.size(); ++i) {
    if (store.entries[i].spec.commandId == commandId) {
      store.entries.removeAt(i);
      return true;
    }
  }
  return false;
}

void CommandRegistry::clearDynamicSpecs() {
  auto &store = dynamicStore();
  QMutexLocker lock(&store.mutex);
  store.entries.clear();
}

} // namespace paleo::command

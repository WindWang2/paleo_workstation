// 层：数据
// services/commandplacement.h — 统一命令位置表（WORKBENCH_SHELL_PLAN.md §4，P1 契约）。
//
// 纯数据：定义每条 UI 命令在新工作台外壳中的可见入口（ShellSurface）以及
// P1–P5 过渡期 SARibbon / 文件菜单的布局元数据。Ctrl+K（SurfaceLocator）、
// 纯快捷键（SurfaceShortcut）与 Agent 入口不计入可见外壳入口。
// 无 QtWidgets / QtGui / ui/ 依赖，可脱离主窗单测。
#pragma once

#include "../domain/paleoexport.h"
#include "../domain/result.h"

#include <QString>
#include <QStringList>
#include <QVector>

namespace paleo::command {

// 新工作台外壳的可见入口位掩码（不含 Ctrl+K 定位器、纯快捷键与 Agent）。
enum ShellSurface : int {
  ShellSurfaceNone = 0,
  ShellProjectMenu = 1 << 0,    // 标题栏工程名菜单（工程新建/打开/保存/设置/底图/退出）
  ShellTitleBar = 1 << 1,       // 标题栏快捷区（撤销/重做/保存/布局/主题/错误历史）
  ShellActivityBar = 1 << 2,    // 左侧 48px 五流程活动栏（数据/地层/单井/地震/编图）
  ShellSidebarAction = 1 << 3,  // 侧栏标题行或列表头动作（导入 ▾、VDB、列表过滤/刷新/图谱）
  ShellSidebarTask = 1 << 4,    // 侧栏视图/任务区 + 检查器任务页运行入口
  ShellContextToolbar = 1 << 5, // 32px 情境工具行（地图浏览、编辑工具、对比工具、绘制）
  ShellOutputMenu = 1 << 6,     // 地图/成果视图「输出 ▾」与版本标记（导出/设计/版本/验证/发布）
  ShellPanelToggle = 1 << 7,    // 面板/浮窗显隐切换（参数、属性表、剖面对象等）
};

inline constexpr int kVisibleShellSurfaceMask =
    ShellProjectMenu | ShellTitleBar | ShellActivityBar | ShellSidebarAction |
    ShellSidebarTask | ShellContextToolbar | ShellOutputMenu | ShellPanelToggle;

// P1–P5 过渡期 SARibbon / 文件菜单呈现方式（P6 随 SARibbon 一并移除）。
enum class RibbonButtonMode {
  None = 0,
  Large,
  Small,
  OverflowMenu, // 收入下拉溢出菜单（如「专项导入」、「更多」）
  MenuOnly,     // 仅文件菜单 / 面板菜单，不在分类面板建按钮
};

struct CommandPlacement {
  QString commandId;
  QString moduleId; // project | data | correlation | predict | seismic | compose | shell
  int shellSurfaces = ShellSurfaceNone;
  QString shellGroup;
  int order = 0;
  bool editModeOnly = false;     // §4：矢量编辑工具仅在编辑状态出现
  bool projectGate = false;      // 过渡期 Ribbon 动作挂工程可用门
  bool primaryRun = false;       // 主运行按钮（Ribbon markRun / 检查器底部固定按钮）
  bool initiallyVisible = true;  // VDB 下载/上传默认隐藏，随设置显隐
  QString ownerPluginId;         // 非空表示由插件声明并实例化，空表示主壳内置

  // P1–P5 过渡期 Ribbon / 文件菜单元数据（P6 随 SARibbon 一并移除）。
  QString ribbonCategoryId;      // data | correlation | predict | seismic | compose | constraint | validate | file
  QString ribbonPanelObjectName; // 如 ribbonPanel.data.import / ribbonPanel.compose.sourcesink
  QString actionObjectName;      // 如 ribbonImportPaleomap / ribbonOpenTask.data.vdbDownload
  QString iconName;              // QGIS 主题 SVG 名或命令图标名
  RibbonButtonMode ribbonMode = RibbonButtonMode::None;
  QString mirrorButtonName;      // 镜像的页面源按钮 objectName
  const char *uiText = "";       // 可选界面文案源串（空则回落 CommandSpec::title）
  const char *uiTooltip = "";    // 可选界面提示源串（空则回落 CommandSpec::tooltip）
  const char *uiContext = "PaleoMainWindow";

  bool isValid() const { return !commandId.isEmpty(); }
  bool hasShellSurface(ShellSurface s) const { return (shellSurfaces & s) != 0; }
  bool hasVisibleShellSurface() const { return (shellSurfaces & kVisibleShellSurfaceMask) != 0; }
};

class PALEO_RUNTIME_HOST_EXPORT CommandPlacementRegistry {
public:
  static QVector<CommandPlacement> all();
  static CommandPlacement placement(const QString &commandId);
  static bool contains(const QString &commandId);
  static QVector<CommandPlacement> forShellSurface(ShellSurface surface);
  static QVector<CommandPlacement> forModule(const QString &moduleId);
  static QVector<CommandPlacement> forRibbonCategory(const QString &categoryId);
  static QVector<CommandPlacement> forRibbonPanel(const QString &panelObjectName);
  static QStringList knownModules();

  static paleo::VoidResult registerPluginPlacement(const QString &pluginId,
                                                   const CommandPlacement &placement);
  static void unregisterPluginPlacements(const QString &pluginId);
  static void clearDynamicPlacements();

  // 自检：所有位置条目 commandId 非空唯一、存在于 CommandRegistry、moduleId 合法、
  // 含至少一个可见 ShellSurface；且 CommandRegistry 中全部 SurfaceRibbon 命令（104 条）
  // 都必须在可见外壳上有入口（不含 Ctrl+K / 快捷键 / Agent）。空列表 = 健康。
  static QStringList validate();
};

} // namespace paleo::command

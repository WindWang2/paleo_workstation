// 层：数据
// services/host/pluginshelldeclaration.h — 插件契约第 3 版声明结构（WORKBENCH_SHELL_PLAN.md §5）。
//
// 纯 Qt6::Core 接口：插件声明模块入口、面板、视图类型与命令位置，外壳按声明生成界面。
// IPaleoShellDeclarationHost 作为 IPaleoShellHost 的纯数据层基类，保证 PaleoPluginHost
// 无需 include src/ui/ 即可在 attachWindow / detachWindow 期间应用与回收声明。
#pragma once

#include "../../domain/result.h"
#include "../commandplacement.h"
#include "../workspace/viewdescriptor.h"

#include <QString>
#include <QVector>

namespace paleo::host {

enum class PanelSlot {
  Left = 0,
  Right = 1,
  Bottom = 2,
};

struct PluginModuleDeclaration {
  QString moduleId;        // "data" | "correlation" | "predict" | "seismic" | "compose"
  const char *title = "";  // 视图层翻译
  QString iconName;        // qlementine-icons 或主题图标名
  QString stageCommandId;  // 例如 "view.stage.data"
  int order = 0;
};

struct PluginPanelDeclaration {
  QString panelId;         // 稳定 ID，例如 "seismicSectionObjectsDock"
  const char *title = "";  // 视图层翻译
  const char *translateContext = "PaleoMainWindow";
  PanelSlot slot = PanelSlot::Right;
  QString tabifyWithPanelId; // 例如 "pagePanelDock"
  bool initiallyVisible = false;
};

// ABI v3：插件声明其右侧检查器提供者。providerId 与运行期通过
// IPaleoShellHost::registerInspectorProvider 注册的实例 ID 一致；外壳在
// removePluginDeclaration 时按此 ID 兜底回收，避免插件遗漏注销造成悬空指针。
struct PluginInspectorDeclaration {
  QString providerId;      // 稳定 ID，例如 "seismic.inspector"
  QString moduleId;        // 所属模块（"data" | "correlation" | ...），空表示全局
  QString viewTypeId;      // 关联视图类型，空表示模块内全部视图
  const char *title = "";  // 视图层翻译
  int order = 0;
};

// ABI v3：插件声明其上下文工具栏提供者，语义同上。
struct PluginContextToolbarDeclaration {
  QString providerId;      // 稳定 ID，例如 "mapping.contextTools"
  QString moduleId;        // 所属模块，空表示全局
  QString viewTypeId;      // 关联视图类型，空表示模块内全部视图
  const char *title = "";  // 视图层翻译
  int order = 0;
};

struct PluginShellDeclaration {
  QVector<PluginModuleDeclaration> modules;
  QVector<PluginPanelDeclaration> panels;
  QVector<paleo::workspace::ViewTypeDescriptor> viewTypes;
  QVector<paleo::command::CommandPlacement> commandPlacements;
  QVector<PluginInspectorDeclaration> inspectors;
  QVector<PluginContextToolbarDeclaration> contextToolbars;

  bool isEmpty() const {
    return modules.isEmpty() && panels.isEmpty() &&
           viewTypes.isEmpty() && commandPlacements.isEmpty() &&
           inspectors.isEmpty() && contextToolbars.isEmpty();
  }
};

class IPaleoShellDeclarationHost {
public:
  virtual ~IPaleoShellDeclarationHost() = default;
  virtual paleo::VoidResult applyPluginDeclaration(const QString &pluginId,
                                                   const PluginShellDeclaration &decl) = 0;
  virtual void removePluginDeclaration(const QString &pluginId) = 0;
};

} // namespace paleo::host

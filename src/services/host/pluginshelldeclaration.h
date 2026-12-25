// 层：数据
// services/host/pluginshelldeclaration.h — 插件契约第 2 版声明结构（WORKBENCH_SHELL_PLAN.md §5）。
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

struct PluginShellDeclaration {
  QVector<PluginModuleDeclaration> modules;
  QVector<PluginPanelDeclaration> panels;
  QVector<paleo::workspace::ViewTypeDescriptor> viewTypes;
  QVector<paleo::command::CommandPlacement> commandPlacements;

  bool isEmpty() const {
    return modules.isEmpty() && panels.isEmpty() &&
           viewTypes.isEmpty() && commandPlacements.isEmpty();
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

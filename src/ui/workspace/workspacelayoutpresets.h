// 层：视图
#pragma once

#include "domain/paleoexport.h"
#include "domain/workspace/viewlayoutnode.h"
#include "ui/docking/dockhost.h"

#include <QList>
#include <QString>
#include <QStringList>

#include <functional>

class CompositeViewTab;
class QWidget;
class WorkspaceDockDocuments;

namespace paleo::workspace {

namespace WorkspaceLayoutPresetIds {
inline constexpr const char *kSingleMap = "layout.single_map";
inline constexpr const char *kMapDataSplit = "layout.map_data_split";
inline constexpr const char *kGeologyInterpret = "layout.geology_interpret";
inline constexpr const char *kDataAnalysis = "layout.data_analysis";
inline constexpr const char *kResetDefault = "layout.reset_default";
} // namespace WorkspaceLayoutPresetIds

struct WorkspaceLayoutPreset {
  QString id;
  QString name;
  QString description;
};

struct NativeDockLeaf {
  QString viewId;
  QString title;
  QWidget *content = nullptr;
  bool closable = true;
};

// 内聚管理 4 套典型地质场景布局预设、重置默认布局以及 CompositeViewTab 向原生 DockHost 分屏的迁移桥接。
class PALEO_DOMAIN_UI_WELLS_EXPORT WorkspaceLayoutPresets {
public:
  struct ShellControls {
    std::function<void(bool)> setSidebarVisible;
    std::function<void(bool)> setInspectorVisible;
    std::function<void(bool)> setBottomVisible;
    std::function<void()> ensureComposeSurface;
    std::function<void()> ensureDataSurface;
  };

  static QList<WorkspaceLayoutPreset> builtinPresets();
  static QString normalizePresetId(const QString &presetId);
  static bool isLayoutPresetId(const QString &presetId);

  static bool applyPreset(WorkspaceDockDocuments *docs,
                          const QString &presetId,
                          const ShellControls &shell = {});
  static bool resetDefaultLayout(WorkspaceDockDocuments *docs,
                                 const ShellControls &shell = {});

  // 将 ViewLayoutNode 二叉分屏树直接物化到原生 DockHost 分屏组中，返回成功挂载的视图 ID 列表。
  static QStringList materializeLayoutTreeToDockHost(
      paleo::docking::DockHost *host,
      const ViewLayoutNode &root,
      const std::function<NativeDockLeaf(const ViewLayoutNode &leaf)> &leafFactory,
      const QString &anchorViewId = {},
      paleo::docking::DockSide anchorSide = paleo::docking::DockSide::Center);

  // 一键将已打开的 CompositeViewTab 拆分为原生 DockHost 一等公民分屏视图组，并可选关闭原复合标签壳。
  static QStringList migrateCompositeTabToNativeDock(CompositeViewTab *tab,
                                                     WorkspaceDockDocuments *docs,
                                                     const QString &compositeDocId = {});

  // 按 ViewLayoutNode 二叉分屏树对已打开的一组原生 DockHost 文档施加分屏与比例，并聚焦首叶。
  static bool applyLayoutTreeForDocs(WorkspaceDockDocuments *docs,
                                     const ViewLayoutNode &root,
                                     const QHash<QString, QString> &leafToDoc);
};

} // namespace paleo::workspace

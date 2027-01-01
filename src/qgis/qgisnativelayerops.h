// 层：QGIS 封装
#pragma once

#include "domain/paleoexport.h"
#include "domain/result.h"

#include <QList>
#include <QString>

#include <functional>

class QAction;
class QMenu;
class QModelIndex;
class QWidget;

class QgsLayerPropertiesDialog;
class QgsLayerTreeView;
class QgsMapCanvas;
class QgsMapLayer;
class QgsMessageBar;
class QgsProject;
class QgsVectorLayer;
class QgisEditingService;

// 共享的 QGIS 原生图层操作封装（属性对话框、样式剪贴板/QML、过滤、CRS、
// 切换编辑、另存矢量、复制图层及统一右键动作注入）。
// 供主图 LayerTreePanel、多实例 Map2DViewHost、资料预览 PreviewTocPanel 复用，
// 确保所有平面图与图层列表与桌面 QGIS 保持一致。
class PALEO_DATA_GIS_GUI_EXPORT QgisNativeLayerOps
{
  public:
    // 打开原生图层属性对话框（矢量/栅格/有效 Mesh/点云/矢量瓦片/倾斜摄影）。
    // offscreen 环境下仅构造不 exec，并交 deleteLater() 回收，返回 false。
    // messageBar 为 nullptr 时内部构造父对象为 native 的 QgsMessageBar（不泄漏）。
    static bool openNativePropertiesDialog(
        QgsMapLayer *layer,
        QgsMapCanvas *canvas,
        QWidget *parent = nullptr,
        QgsMessageBar *messageBar = nullptr,
        const std::function<void(QgsLayerPropertiesDialog *)> &customize = {});

    // 构造非模态实时图层样式侧栏（避免视图层直接 include 含 <QWidget> 的 qgis 头文件）。
    static QWidget *createLiveLayerStylingWidget(
        QWidget *parent,
        QWidget *canvasWidget,
        QWidget *treeViewWidget,
        QWidget *messageBar = nullptr,
        const QString &objectName = QStringLiteral("qgisLiveStylingWidget"),
        bool showCloseButton = true,
        const std::function<void(const QString &)> &onFullProperties = {},
        const std::function<void()> &onClose = {});

    // 在 QgsMapCanvas 顶部挂载原生 QgsMessageBar 覆盖条（无 canvas 返回 nullptr）。
    static QWidget *attachCanvasMessageBar(
        QWidget *canvasWidget,
        const QString &objectName = QStringLiteral("qgisMapMessageBar"));

    // 判定层类型是否支持原生属性对话框（矢量、栅格，或带画布的有效 Mesh/点云/瓦片）。
    static bool supportsNativeProperties(const QgsMapLayer *layer, const QgsMapCanvas *canvas);

    // 仅当索引对应真实图层节点（而非组或子图例项）时返回其 QgsMapLayer*。
    static QgsMapLayer *layerForTreeIndex(QgsLayerTreeView *view, const QModelIndex &index);

    // 样式剪贴板与 .qml 导入导出。
    static paleo::VoidResult copyLayerStyle(QgsMapLayer *layer);
    static bool hasCopiedLayerStyle();
    static paleo::VoidResult pasteLayerStyle(QgsMapLayer *layer, QgsMapCanvas *canvas);
    static paleo::VoidResult exportLayerStyleToPath(QgsMapLayer *layer, const QString &path);
    static paleo::VoidResult importLayerStyleFromPath(QgsMapLayer *layer, const QString &path);
    static paleo::VoidResult exportLayerStyleQml(QgsMapLayer *layer, QWidget *parent);
    static paleo::VoidResult importLayerStyleQml(QgsMapLayer *layer, QgsMapCanvas *canvas,
                                                 QWidget *parent);

    // 图层操作。
    static QgsMapLayer *duplicateLayer(QgsProject *project, QgsLayerTreeView *view,
                                       QgsMapLayer *layer);
    static bool openFilterDialog(QgsVectorLayer *layer, QgsMapCanvas *canvas,
                                 QWidget *parent, QString *feedback = nullptr);
    static bool openSetCrsDialog(QgsMapLayer *layer, QgsMapCanvas *canvas,
                                 QWidget *parent);
    static bool toggleVectorEditing(QgsVectorLayer *layer, QgsMapCanvas *canvas,
                                    QWidget *parent, QString *feedback = nullptr,
                                    QgisEditingService *editingSvc = nullptr);
    static bool exportVectorLayerAs(QgsVectorLayer *layer, QWidget *parent,
                                    QString *feedback = nullptr);

    // 向右键菜单追加 QGIS 原生高频动作（组：缩放至组/互斥组；图层：切换编辑/
    // 过滤/另存为/设置 CRS/样式子菜单）。返回加入 menu 的顶层 QAction 列表，
    // 便于持久菜单在 aboutToShow 时移除重建。
    static QList<QAction *> populateNativeLayerActions(
        QMenu *menu,
        QgsLayerTreeView *view,
        QgsMapCanvas *canvas,
        QgsProject *project,
        QWidget *hostParent,
        bool allowProjectMutations,
        bool includeStyleQml = true,
        const std::function<void(const QString &)> &feedbackCb = {},
        const std::function<void()> &openLiveStylingCb = {},
        QgisEditingService *editingSvc = nullptr);
};

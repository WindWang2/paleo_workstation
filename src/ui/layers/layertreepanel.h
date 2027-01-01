// 层：视图
#pragma once
#include "domain/paleoexport.h"

#include <QList>
#include <QPointer>
#include <QSet>
#include <QString>
#include <QWidget>

class QModelIndex;

class QgsLayerTreeGroup;
class QgsLayerTreeLayer;
class QgsLayerTreeModel;
class QgsLayerTreeNode;
class QgsLayerTreeView;
class QgsMapCanvas;
class QgsMapLayer;
class QgsProject;
class QgisLayerService;
class QEvent;
class QLabel;
class QLineEdit;
class QToolButton;
class QAction;
class QMenu;
class LayerTreeItemBar;

// 图层管理面板 —— 替换壳里裸 QgsLayerTreeView 的挂接（paleomainwindow 只
// new 这个面板）。objectName 兼容（tst_ui 依赖）：view="layerTreeView"、
// 空态 label="layerTreeEmptyState"（文本沿用现文案，QLabel 族）。
//
// 面板只渲染 + 发意图信号；显示/隐藏/排序/重命名/删除直接落在
// QgsLayerTreeModel/View（唯一图层状态源），面板不自建可见性台账。
//
// 结构：顶部工具条（添加组/删除选中/上移/下移/展开全部/折叠全部/筛选输入框）+
// QgsLayerTreeView（保留 AllowNodeReorder/Rename/ChangeVisibility 三 flag）
// + 右键菜单（上移/下移/置顶 + QgsLayerTreeViewDefaultActions + Paleo 自加项）+
// 空态 label（随工程图层集显隐）。
// 列表越靠上绘制越靠上：上移减小序号，置顶落到所在组的第 0 位（根上即全图最上）。
class PALEO_SHELL_EXPORT LayerTreePanel : public QWidget
{
  Q_OBJECT

  public:
    LayerTreePanel(QgsProject *project, QgsMapCanvas *canvas,
                   QgisLayerService *layerService, QWidget *parent = nullptr);

    QgsLayerTreeView *treeView() const;
    QWidget *treeViewWidget() const;
    QgsLayerTreeModel *layerTreeModel() const;

    // 工具条筛选框：按 layer title/name/id 大小写不敏感包含匹配；组内任一
    // 后代命中即保留该组；空串恢复全显。实现走 view->setRowHidden（不引
    // 代理——QgsLayerTreeView 强类型要求 QgsLayerTreeModel）。
    void setFilterText(const QString &text);
    QString filterText() const;

    // indicator 刷新：
    //  - 未实例化层位图层灰显 + tooltip「该图层属于层位 X（未激活）」；
    //  - 缺源图层（provider 读不到 → layer->isValid()==false）警示 indicator。
    void refreshIndicators();

  signals:
    void addLayerRequested();
    void newSourceSinkLayerRequested(const QString &kind);
    void liveStylingRequested();
    void pinCompanionLayerRequested(const QString &layerId);
    void snapParticipationChanged(const QString &layerId, bool enabled);
    void layerActionFeedback(const QString &message);
    // 「属性…」→ 壳接 LayerPropertiesDialog::openLayerProperties
    void propertiesRequested(const QString &layerId);
    // 「属性表」→ 壳接底部属性表面板，打开该矢量图层的要素表。
    void attributeTableRequested(const QString &layerId);
    void graphRequested(const QString &layerId);
    // goal/gridding-surface-ops：栅格面运算（等厚/体积）入口——意图信号回壳。
    void surfaceOpsRequested(const QString &layerId);
    // 主线5「删除选中」消歧：编辑中的图层被从树里删时拒绝并带原因
    //（壳接状态栏/消息条展示；收尾会话走编辑工具条/属性表面板）。
    void layerRemovalRefused(const QString &reason);
    // 「在新页打开所属编图页」→ 壳接 showPage（组→页映射在面板内定义）
    void mappingPageRequested(const QString &pageId);
    // 「转换为深度域…」（时间域层位栅格右键）→ 壳接 DepthConversionWorkflow；
    // 面板只发意图（layerId 形如 "horizon.D61"），建模/换算/登记在功能层。
    void depthConversionRequested(const QString &layerId);
    // 「复制图层」直接落 QgsProject（克隆层 + 同组插入），不发信号。
    // 「导出/加载样式 .qml」经 QFileDialog + QgsMapLayer::export/importNamedStyle。

  private:
    // ---- 构建与刷新 ----
    QWidget *buildToolbar();
    QWidget *buildFilterRow();
    void buildContextMenu();
    void refreshNativeMenuActions();
    void updateEmptyState();
    void updatePaleoActionStates();
    void expandNewLayerNodes(const QList<QgsMapLayer *> &layers);
    // ---- 筛选（组内任一后代命中→组保留；空串全显） ----
    bool filterGroup(QgsLayerTreeGroup *group);      // 返回该组是否可见
    bool layerMatchesFilter(QgsLayerTreeLayer *node) const;
    void applyFilter();
    // ---- 右键 Paleo 项 ----
    QString currentLayerGroup() const;               // 树上组名，其次 decl.group
    void duplicateCurrentLayer();
    void exportCurrentStyle();
    void importCurrentStyle();
    // 样式 .qml 落盘/读取核心（对话框只负责取路径）：QSaveFile 原子写 +
    // write() 返回值校验，导出失败不覆盖用户选定文件；读取/导入失败如实回
    // false + 原因串（B.17——旧实现把 QGIS 错误串与写结果全部丢弃）。
    // error 为 nullptr 时忽略原因。测试经 LayerTreePanelStyleTestAccess 直达。
    bool exportStyleTo(QgsMapLayer *layer, const QString &path, QString *error = nullptr);
    bool importStyleFrom(QgsMapLayer *layer, const QString &path, QString *error = nullptr);
    // 在父组内重排当前节点。toIndex 是移动前的子序号；0 为所在组最上层。
    void moveCurrentNode(int toIndex);
    int currentNodeIndex(int *siblingCount = nullptr) const;
    // ---- 自定义绘制序同步（opt-05）----
    // 拖拽 InternalMove 不走 moveCurrentNode（mime 克隆 insertChildNodes +
    // 源 removeChildren）：rowsInserted 收集插入子树的图层，事务落地后
    //（源节点已移除）排队按终态树序逐层回填 customLayerOrder。
    void queueCustomOrderSync(const QModelIndex &parent, int first, int last);
    void flushCustomOrderSync();
    // ---- indicator ----
    void scheduleIndicatorRefresh(); // 排队合并刷新（setActiveHorizon 时序）

    // ---- 空态 label 由 PaleoEmptyStateLabel 自持（含宿主 resize 居中） ----

    // #1688：ADS 停靠/重挂可能让面板比工程与服务长寿；QPointer 让宿主
    // 死亡可见，各入口判空即退（裸指针则悬空）。
    QPointer<QgsProject> m_project;
    QPointer<QgsMapCanvas> m_canvas;
    QPointer<QgisLayerService> m_layerService;
    QgsLayerTreeView *m_view = nullptr;
    QLineEdit *m_filterEdit = nullptr;
    QToolButton *m_moreTools = nullptr;
    LayerTreeItemBar *m_itemBar = nullptr;
    QLabel *m_emptyState = nullptr; // PaleoEmptyStateLabel（共享空态组件）
    QMenu *m_menu = nullptr;
    QAction *m_addLayerAction = nullptr;
    QAction *m_addGroupAction = nullptr;       // 复用 defaultActions()
    QAction *m_removeAction = nullptr;         // 编辑守卫包装版（工具条+菜单共用）
    QAction *m_moveUpAction = nullptr;         // objectName: layerTreeMoveUpAction
    QAction *m_moveDownAction = nullptr;       // objectName: layerTreeMoveDownAction
    QAction *m_moveTopAction = nullptr;        // objectName: layerTreeMoveToTopAction
    QAction *m_graphAction = nullptr;
    QAction *m_propertiesAction = nullptr;     // objectName: layerTreePropertiesAction
    QAction *m_attributeTableAction = nullptr; // objectName: layerTreeAttributeTableAction
    QAction *m_duplicateAction = nullptr;      // objectName: layerTreeDuplicateAction
    QAction *m_surfaceOpsAction = nullptr;     // objectName: layerTreeSurfaceOpsAction（栅格面运算）
    QAction *m_exportStyleAction = nullptr;    // objectName: layerTreeExportStyleAction
    QAction *m_importStyleAction = nullptr;    // objectName: layerTreeImportStyleAction
    QAction *m_openPageAction = nullptr;       // objectName: layerTreeOpenMappingPageAction
    QAction *m_depthConvertAction = nullptr;   // objectName: layerTreeDepthConvertAction
    QList<QAction *> m_nativeMenuActions;
    QString m_filterText;
    bool m_refreshQueued = false;
    QSet<QgsMapLayer *> m_pendingOrderLayers; // 待回填自定义序的移动图层集
    bool m_orderSyncQueued = false;

    // 测试直达样式 IO 核心（offscreen 下对话框路径被 noFileDialogs 纪律
    // 短路，失败分支只能经私有方法验证——同 derivedsink/depthtools 的
    // TestAccess 先例）。
    friend class LayerTreePanelStyleTestAccess;
};

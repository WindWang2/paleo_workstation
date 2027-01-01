// 层：视图
#pragma once
#include "domain/paleoexport.h"

#include <QPointer>
#include <QPushButton>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QWidget>
#include <functional>
#include <memory>

#include "../../workflow/dataopscommandservice.h"
#include "services/wellreadiness.h"
#include "dataops/dataopsfilter.h"
#include "dataops/dataopsfuzzy.h"
#include "dataops/dataopsmodel.h"
#include "dataops/dataopsquery.h"
#include "dataops/dataopsselection.h"
#include "datanavtree.h"

#include "../../services/cataloghealth.h"
#include "../../services/datagraph.h"
#include "domain/seismic/seismicsectionobject.h"
#include "domain/workspace/dataitemref.h"

class PreviewDocService;
struct CatalogAsset;
struct CatalogVersion;
class QComboBox;
class QHBoxLayout;
class QVBoxLayout;
class QStackedWidget;
class QTableWidget;
class QTableWidgetItem;
class QMenu;
class QTreeWidgetItem;
class CatalogHealthDialog;
class StorageGovernanceController;
class StorageGovernanceDialog;
class AssetEntityChoiceModel;
struct CatalogAsset;
struct EntityAssetLink;

namespace paleo::workspace
{
class ViewRegistry;
} // namespace paleo::workspace

namespace paleo::dataops
{
class ImportQueuePanel;
class AssetIconView;
class AssetVirtualView;
class AssetGroupTree;
class FilterBar;
class FilterChipBar;
class PendingQuickBar;
class TagCloudWidget;
class FilterEmptyState;
class SelectionBadge;
class HighlightDelegate;
class OperationsHistory;
struct VersionRow;
} // namespace paleo::dataops

// ui/pages/datalist — 数据管理页的「导入 + 列表」侧（W5：自 DataPage 分家；
// P3 数据操作重构：多选/过滤/拖拽/批量/撤销/视图形态全部在本面板落地）。
//
// 含两段（objectName 不变）：dataImportSection（导入按钮）/ dataListSection
//（搜索 + 类型筛选 + 未决过滤条 + 树/表 viewStack）。数据访问只走
// PreviewDocService 门面（壳经 DataPage 动态属性下发 setDocService）。
// 信号签名与旧 DataPage 一致（薄壳转发到壳）。
class PALEO_DOMAIN_UI_WORKSPACE_EXPORT DataListPanel : public QWidget
{
  Q_OBJECT

  public:
  // 方向34：计划井可见性过滤器（壳注入——siting 文档 retired 面与数据页
  // 树保持一致；空 = 不过滤）。返回 false 的实体不出「计划井」组。
  void setPlannedVisibilityFilter( std::function<bool( const QString &id )> visible )
  {
    m_plannedVisible = std::move( visible );
  }

    // #973：存储治理控制器由组装根/测试夹具注入（非拥有，使用期由注入方
    // 保证）。空指针是合法小环境态，但必须显式传入；存储治理扫描与物理删除
    // 入口明确失败，面板不再本地自建。
    explicit DataListPanel(QWidget *parent,
                           StorageGovernanceController *storageController);

    // 门面下发（DataPage 的 "paleo.page.importsvc" 动态属性 → 本面板）。
    void setDocService(PreviewDocService *doc);
    void setViewRegistry(paleo::workspace::ViewRegistry *registry);
    struct OpenViewTarget
    {
      QString docId;
      QString viewInstanceId;
      QString viewTypeId;
      QString title;
      QString channelLabel;
      bool active = false;
    };
    void setOpenViewsProvider(std::function<QVector<OpenViewTarget>()> provider);
    // #989 信号所有权：壳层路由请求经所有者 notify 入口转发，外部不伪发信号。
    void notifySeismicSectionLocateRequested(const QString &sectionId)
    { emit seismicSectionLocateRequested(sectionId); }
    void notifySeismicSectionToggleMapVisibleRequested(const QString &sectionId, bool visible)
    { emit seismicSectionToggleMapVisibleRequested(sectionId, visible); }
    void notifyModelWellChartRequested(qlonglong modelWellId, const QString &wellName)
    { emit modelWellChartRequested(modelWellId, wellName); }
    void notifySeismicLineActivated(const QString &assetId, const QString &mode)
    { emit seismicLineActivated(assetId, mode); }
    QMenu *buildContextMenuForTreeItem(QTreeWidgetItem *item, QWidget *parent = nullptr);
    struct WellSectionNavEntry
    {
      QString sectionId;
      QString displayName;
      QStringList wellIds;
      QStringList wellNames;
      bool hasPlanarCoords = false;
      bool visibleOnMap = true;
    };
    void setSeismicSections(const QVector<paleo::seismicobj::SeismicSectionObject> &sections);
    void setWellSections(const QVector<WellSectionNavEntry> &sections);
    // 导入入口门控（只读/工具不可用）：由页面统一写按钮态和原因 tooltip。
    void setImportToolsEnabled(bool enabled, const QString &reason = {});
    // 壳在数据页改为「列表 + 预览」布局后收起整段导入工具；内部仍由本面板
    // 定位自己的 dataImportSection。
    void setImportSectionVisible(bool visible);

    // 工程态探针（壳接线）：拖入导入与五个导入入口同一道门——面板够不到
    // QgisProjectService，由壳供一个只读判断；未接线时按「有工程」放行，
    // 目录自身的 valid()/isOpen() 检查仍在。
    void setProjectOpenProvider(std::function<bool()> open)
    {
      m_projectOpen = std::move(open);
    }

    // VDB 结合处：宿主（VDB 插件接线）注入后，右键才出现「添加到 VDB 上传清单」。
    // 回调只收井/资产 id；真正 listUploadable/addItems 仍在 VDB 宿主侧。
    void setVdbUploadHandler(
        std::function<void(const QStringList &wellIds, const QStringList &assetIds)> handler);
    void requestVdbUploadForSelection();

    // ---- D1/D5 共享面（DataPage 转发给 EntityPanel，实体侧操作共用栈/存储） ----
    paleo::dataops::DataOpsUndoStack *opStack() const { return m_opStack; }
    // P1（data-commands）：命令服务（批量操作的守卫/准备/执行/回执编排）。
    paleo::dataops::DataOpsCommandService *commandService() { return &m_cmdSvc; }
    // B2（wave/deepen-perf）：导入队列面板——壳接生产 runner
    //（FolderImportQueueAdapter）用；队列未建时为 nullptr。
    paleo::dataops::ImportQueuePanel *importQueuePanel() const { return m_importQueue; }
    const paleo::dataops::DataOpsContext &opsContext() const { return m_ctx; }
    paleo::dataops::OperationsHistory *operationsHistory() const { return m_history.get(); }
    // D6.2 命令注册表（DataPage 装配命令面板时读取）。
    const paleo::dataops::CommandRegistry &commandRegistry() const { return m_reg; }
    paleo::datagraph::Presentation graphPresentation() const;

    // ---- D1 选中面 ----
    QSet<QString> currentAssetSelection() const;      // 统一身份选区，限当前过滤集
    bool isRestoringAssetSelection() const { return m_restoringSelection; }
    QStringList currentEntitySelection() const;       // 树中井节点
    paleo::dataops::SelectionMix currentSelectionMix() const;

    // ---- D2 过滤面 ----
    paleo::dataops::FilterGroup filterGroup() const { return m_query.group; }
    void applyFilterGroup(const paleo::dataops::FilterGroup &g); // 替换条件组并应用
    // P2：filterStateString 升级为 v2 全量分享串（条件+标签+列约束）。
    QString filterStateString() const { return paleo::dataops::query::serializeQuery(m_query); }
    // 诊断入口：坏串不替换当前查询，返回诊断供状态条呈现。
    paleo::dataops::query::QueryStateParse tryApplyQueryStateString(const QString &s);
    void setFilterFromStateString(const QString &s); // 兼容面：仅有效串才替换
    QString activeTagFilter() const { return m_query.activeTag; }

    // ---- P2 统一查询面（单一事实源：条件组 + 活动标签 + 列约束）----
    paleo::dataops::query::DataQuery currentQuery() const { return m_query; }
    void applyQuery(const paleo::dataops::query::DataQuery &q);   // 整组替换（含列/标签）
    // 列约束（漏斗提交面）：values 空表 = 显式空集合（零命中）。
    void setColumnConstraint(paleo::dataops::query::ColumnKey k, const QStringList &values);
    void clearColumnConstraint(paleo::dataops::query::ColumnKey k);
    // 漏斗候选（逻辑全集：应用其他条件、排除本列约束；含零命中已选值）。
    QStringList columnCandidatesFor(paleo::dataops::query::ColumnKey k) const;
    // 生产列头漏斗入口（表列 0/1/2 → 名称/类型/关联）。
    void openColumnFunnel(int tableColumn);

    // ---- 树排序（D2.5）----
    void setTreeSort(paleo::dataops::TreeSortKind kind);

    // ---- 方向 92：树增量通道诊断面 ----
    enum class TreeRefreshMode
    {
      Unchanged,    // 蓝图与现状零差异（不 clear、不碰展开/滚动）
      Incremental,  // 节点级增/删/改就地落地
      FullRebuild   // 变更面超阈值 → 全量兜底（#270 快照还原语义）
    };
    TreeRefreshMode lastTreeRefreshMode() const { return m_lastTreeRefreshMode; }
    // 增量兜底阈值：节点级变更数（增+删+改）超过 max(下限, 既有节点数/除数)
    // → 全量重建（结构性重排/大批量导入走这里）。口径定案见 ledger 方向 92。
    static constexpr int kNavReconcileFloor = 16;
    static constexpr int kNavReconcileDivisor = 4;

    // ---- D1.9 ----
    // 命令面（测试/编程式操作入口；右键菜单与拖放共用）。
    void pushCommand(paleo::dataops::DataOpCommand *cmd);
    // 批量面：N 条命令一次入栈、一次刷新——单条 pushCommand 每次全量重建，
    // 批量挂接/打标签 N 项即 N 次整表重建（workflow/dataopscommandservice.h 的设计注释本就
    // 要求刷新由订阅方统一做）。命令所有权同 push：入栈即归栈；栈不在场
    // 时由本函数负责删除。
    void pushCommands(const QVector<paleo::dataops::DataOpCommand *> &cmds);

  public slots:
    void selectAllVisibleAssets();
    void invertAssetSelection();
    void selectByCurrentFilter(); // 按过滤器选中（全选可见项的同义词，保留语义口）

    void refreshAssetTable();   // 从 catalog 资产重建资产表/树
    void applyListFilter();     // 名称/类型/关联含搜索词且类型匹配的行才显示
    // T31「查看未决」：资产表过滤到仍有未决链接的行；off 清除过滤。
    void setUnresolvedFilter(bool on);
    // D6 地图→表联动：实体 id 集合 → 选中这些实体已决关联对应的资产行
    // （滚动到首个命中行；行选中照发 assetActivated）。无命中不改当前选中。
    void selectAssetsForEntities(const QStringList &entityIds);
    // 表 + 树定位到指定资产（不发激活信号——setCurrentCell 走 QSignalBlocker）。
    void selectAssetInViews(const QString &assetId);

    // ---- D5 撤销/重做（含状态反馈信号）----
    void undoOp();
    void redoOp();
    // C-W3（#995）：接入宿主写许可——只读工程下按钮置灰带原因，undoOp/redoOp
    // 入口复核（按钮、data.list.undo/redo 快捷键与程序直调同一条门）。
    // 兼容加法：未设置（默认 false）时保持既有行为，独立测试壳不受影响。
    void setUndoReadOnly(bool readOnly);

    // ---- D1 批量操作（右键菜单/命令面板共用入口）----
    void batchAttachToEntity();          // D1.4 目标实体对话框
    void batchChangeType();              // D1.5（确认 + 失败明细）
    void batchRemoveSoft();              // D1.6 软删 → 可回收清单
    void batchExportData();
    void normalizeSelectedPaleomaps();
    void buildSearchActions(QWidget *searchRow, QHBoxLayout *layout, QWidget *advanced);
    void batchExportManifest();          // D1.7 CSV/JSON
    void batchOpenPreview();             // D1.8 前几项进标签
    void batchAddTag();                  // D2.4 选中打标签
    // P1-W6：树拖放「拖到标签」意图（datalist_batch.cpp）。
    void handleAssetsDroppedOnTag(const QStringList &assetIds, const QString &tag);
    void showRecycleBin();               // D1.6 可回收清单对话框
    // ---- 方向 30：工区数据管线与健康管理 ----
    void showImportLedger();             // 导入台账查看器（批次 + 行级结局）
    void showStorageGovernance();
    void showHealthCheck();              // 资产体检对话框（快速面 + SHA 复验）
    void showVersionTable();             // 单资产版本面对话框（对比 + 回滚）
    void resolvePendingLinks();          // 未决链接批量归位（恰好一候选才挂）
    // ---- 单资产操作 ----
    void detachSingleAssetLink();        // 解挂（首个选中资产的已决链接）
    void setPrimaryForSelection();       // 设为主版本
    void editAssociationForSelection();
    void editRoleForSelection();         // D4.7（不可撤销确认）
    void editDepthAnchorForSelection();  // 方向 79：图片附件锚深后补编辑
    // ---- 方向 79：井附件管理 ----
    void showWellAttachments(const QString &wellId); // 树「岩心照片」双击入口
    void removeAssetsSoft(const QStringList &assetIds); // 软删执行面（树/面板共用）
    void renameSelectedAsset(); // datalist_indexops.cpp：重命名单选数据对象
    void removeFromCatalogKeepFiles(); // datalist_indexops.cpp：索引级删除（文件一律不动）
    // ---- D3.2 外部文件拖入 → 导入队列 ----
    void handleExternalFiles(const QStringList &paths);
    // ---- D7 视图形态 ----
    void setViewMode(int mode);          // 0 树 1 表 2 图标 3 虚拟 4 分组
    void openColumnConfig();             // D7.2
    void openGroupConfig();              // D7.6 分组维度

    // #989：外部菜单回调请求本面板发出 openAssetWithViewRequested 时走此方法，
    // 由所有者自身 emit，外部不直接 emit panel-> 信号。
    void notifyOpenAssetWithViewRequested(const QString &assetId, const QString &viewTypeId);
    void notifyOverlayAssetOnMapRequested(const QString &assetId);
    void notifyOverlayItemOnViewRequested(const paleo::workspace::DataItemRef &item,
                                          const QString &assetType,
                                          const QString &targetDocId,
                                          const QString &targetViewTypeId);
    void notifyEditPaleomapOnMapRequested(const QString &assetId);
    void notifyOpenAssetSplitRightRequested(const QString &assetId);

  signals:
    void assetAssociationChanged(const QString &assetId);
    void graphRequested(const QString &assetId);
    void normalizePaleomapsRequested(const QStringList &assetIds);
    void graphDataChanged();
    void importRequested(const QString &kind);   // "wells" | "seismic" | "boundary" | ...
    void versionActivated(const QString &versionId); // 体检 stale 版本定位
    void assetActivated(const QString &assetId); // 列表选中 → 预览标签打开
    void sourceSinkActivated(const QString &assetId); // 双击源汇系统 → 打开平面矢量编辑
    void editPaleomapOnMapRequested(const QString &assetId);
    void openAssetSplitRightRequested(const QString &assetId);
    void overlayAssetOnMapRequested(const QString &assetId);
    void overlayItemOnViewRequested(const paleo::workspace::DataItemRef &item,
                                    const QString &assetType,
                                    const QString &targetDocId,
                                    const QString &targetViewTypeId);
    void openAssetWithViewRequested(const QString &assetId, const QString &viewTypeId);
    // goal/gridding-surface-ops：层位散点 → 网格化参数表（壳接线异步任务）。
    void gridHorizonRequested(const QString &assetId);
    // 方向 32：井分层资产的编辑入口（壳接 WellTopsEditorDialog）。
    void topsEditRequested(const QString &assetId);
    // 树节点关联井选中 → 预览打开并定位到该井
    void assetWellActivated(const QString &assetId, const QString &wellId);
    // 数据基座中的井：双击直接打开该井的井道图，不打开源文件。
    void modelWellChartRequested(qlonglong modelWellId, const QString &wellName);
    void modelWellOpenModeRequested(qlonglong modelWellId, const QString &wellName,
                                    const QString &entityId, const QString &mode);
    void seismicLineActivated(const QString &assetId, const QString &mode);
    void seismicLineOpenModeRequested(const QString &assetId, const QString &sliceAxis,
                                      const QString &mode);
    void seismicSectionSelected(const QString &sectionId);
    void seismicSectionActivated(const QString &sectionId);
    void seismicSectionOpenModeRequested(const QString &sectionId, const QString &mode);
    void seismicSectionLocateRequested(const QString &sectionId);
    void seismicSectionToggleMapVisibleRequested(const QString &sectionId, bool visible);
    void seismicSectionRenameRequested(const QString &sectionId, const QString &newName);
    void seismicSectionDuplicateRequested(const QString &sectionId);
    void seismicSectionDeleteRequested(const QString &sectionId);
    void seismicSectionDrawNewRequested();
    void wellSectionSelected(const QString &sectionId);
    void wellSectionActivated(const QString &sectionId);
    void wellSectionOpenModeRequested(const QString &sectionId, const QString &mode);
    void wellSectionLocateRequested(const QString &sectionId);
    void wellSectionToggleMapVisibleRequested(const QString &sectionId, bool visible);
    void seismicSectionMarkerSelected(const QString &sectionId, const QString &markerId);
    void seismicSectionMarkerActivated(const QString &sectionId, const QString &markerId);
    void seismicSectionMarkerLocateRequested(const QString &sectionId, const QString &markerId);
    void seismicSectionMarkerRenameRequested(const QString &sectionId, const QString &markerId, const QString &newName);
    void seismicSectionMarkerEditRequested(const QString &sectionId, const QString &markerId);
    void seismicSectionMarkerToggleVisibleRequested(const QString &sectionId, const QString &markerId, bool visible);
    void seismicSectionMarkerReinferStratRequested(const QString &sectionId, const QString &markerId);
    void seismicSectionMarkerLinkEvidenceRequested(const QString &sectionId, const QString &markerId);
    void seismicSectionMarkerDeleteRequested(const QString &sectionId, const QString &markerId);
    void wellSelected(const QString &wellId); // 树中选中井 → 地图高亮
    void projectDashboardActivated();
    void surveyAreaActivated();               // 双击测区 → 测区全景地图
    // 内部建/撤挂接变更 catalog 后请实体视图重取（薄壳接 EntityPanel::refresh）。
    void entityRefreshRequested();
    // 列表/树内选中资产或实体——薄壳转回 DataPage::selectAsset /
    // selectAssetsForEntities（实体视图定位口径由壳统一）。
    void assetFocusRequested(const QString &assetId);
    void entitiesFocusRequested(const QStringList &entityIds);
    // ---- P3 新增信号 ----
    void selectionCountChanged(int assetCount, int entityCount); // D1.2
    void statusMessage(const QString &msg);         // D5.4/D8 反馈（壳接状态栏）
    void externalImportRequested(const QStringList &paths); // D3.2（壳接导入流）
    // D4.6 实体操作经意图信号（实体编辑对话框在 EntityPanel 侧有完整版；
    // 树内入口给轻量路径）。
    void entityRenameRequested(const QString &entityId);
    void entityDeleteRequested(const QString &entityId);
    void shortcutsDialogRequested(); // D6.3（DataPage 接快捷键表对话框）
    // 方向 47：集合树成员/统计面激活 → 壳侧物化 realset.* 图层上图。
    void realizationMemberRequested(const QString &setId, int index);
    void realizationStatRequested(const QString &setId, const QString &token);

  protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

  private:
    bool activateModelWell(QTreeWidgetItem *item);
    // 方向34：计划井可见性过滤器（setPlannedVisibilityFilter 注入，可空）。
    std::function<bool(const QString &id)> m_plannedVisible;
    void buildImportButtons(QVBoxLayout *importLay, QWidget *importSection);
    void buildImportMaintenanceButtons(QVBoxLayout *importLay, QWidget *importSection);
    void buildDataOpsUi();          // P3 增量 UI（过滤条/队列/视图页）
    void refreshAssetTree();
    // ---- 方向 92：树蓝图 + 增量通道（定义与实现见 datalist_tree.cpp）----
    struct NavNodeSpec;             // 树蓝图节点（纯数据，无 widget）
    void describeWellAssetNode(NavNodeSpec &node, const CatalogAsset &asset,
                               const EntityAssetLink &link) const;
    QVector<NavNodeSpec> buildNavTreeSpec() const;
    // 在蓝图上叠加 version.extra["vdb"] 徽标/tooltip（datalist_vdb.cpp）。
    QVector<NavNodeSpec> navTreeSpecsWithVdb() const;
    QStringList wellIdsForVdbUploadIntent() const;
    void applyAssetNameVdbDecoration(QTableWidgetItem *nameItem, const CatalogAsset &asset,
                                     const CatalogVersion &version) const;
    QVector<NavNodeSpec> buildPaleomapNavSpec() const;
    NavNodeSpec buildSourceSinkNavSpec() const;
    NavNodeSpec buildOverviewNavSpec() const;
    // E.4/E.5：层位分组分支（buildNavTreeSpec 拆出——巨型文件与函数体规模
    // 双闸；定义在 datalist_navspec_internal.h，保持 tr() 上下文不变）。
    void appendHorizonNavBranch(NavNodeSpec &seismicRoot,
                                const QList<CatalogAsset> &horAssets) const;
    // 井就绪档位（曲线+已确认时深）与井实体收集/排序——同样拆至
    // datalist_navspec_internal.h（file_budget 只缩不涨）。
    void applyWellReadinessBadge(NavNodeSpec &item,
                                 const paleo::WellReadiness &ready) const;
    QVector<CatalogEntity> visibleWellsSortedForNav(
        DataCatalog *cat,
        const paleo::dataops::EntityOverrideStore *ovStore) const;
    // 工区模型里已有井或地震时，测井/地震两支改读数据基座，不再用目录分类。
    bool appendAreaModelWellSeismic(QVector<NavNodeSpec> &tops) const;
    // 辅助资料分支（参考相图/参考资料；实现在 datalist_auxnav.cpp）。
    NavNodeSpec buildAuxiliaryNavSpec(const QList<CatalogAsset> &auxAssets) const;
    void renderNavChildren(QTreeWidgetItem *parent, const QVector<NavNodeSpec> &specs);
    void rebuildNavTree(const QVector<NavNodeSpec> &specs);
    bool reconcileNavTree(const QVector<NavNodeSpec> &specs);
    void reconcileNavChildren(QTreeWidgetItem *parent, const QVector<NavNodeSpec> &specs,
                              bool apply, int *changed);
    static void applyNavSpec(QTreeWidgetItem *item, const NavNodeSpec &spec, bool newItem);
    static int navCountSpecNodes(const NavNodeSpec &spec);
    static bool navSpecDiffers(const QTreeWidgetItem *item, const NavNodeSpec &spec);
    TreeRefreshMode m_lastTreeRefreshMode = TreeRefreshMode::Unchanged;
    void renderAssetPage();
    StorageGovernanceController *m_storageController = nullptr;
    QPointer<StorageGovernanceDialog> m_storageDialog;
    QHash<QString, AssetEntityChoiceModel *> m_entityChoiceModels;
    QVector<paleo::dataops::AssetRowInfo> m_pageRows, m_filteredRows;
    QSet<QString> m_pageSelection, m_visibleAssetIds;
    bool m_restoringSelection = false;
    void wireAssetSelection();
    void syncAssetSelection(QAbstractItemView *view);
    void restoreAssetSelection();
    int m_assetPage = 0;
    int m_assetSortColumn = -1;
    bool m_tableDirty = true;
    bool m_assetSortAscending = true;
    void rebuildRowSnapshot();      // m_rows 装配（stores + catalog）
    void refreshSelectionBadge();
    void refreshTagCloud();
    void updatePendingCounts();
    void applyFilterToTree(const QSet<QString> &visibleIds, bool filtering);
    void registerCommands();        // D6.2 命令登记
    QTreeWidgetItem *treeItemForAsset(const QString &assetId) const;
    void refreshUndoButtons();      // D5.2 撤销/重做按钮文案与可用态
    // P1-W6：回执 → 状态栏文案（成功/无变化/失败/可撤销范围同一事实源）。
    QString receiptStatusText(const paleo::dataops::BatchReceipt &r) const;

    // ---- 方向 30：体检/版本面辅助 ----
    QVector<paleo::dataops::VersionRow> versionRowsForAsset(const QString &assetId) const;
    CatalogHealthDialog *m_healthDlg = nullptr;
    paleo::health::HealthReport m_healthBase;
    int m_healthRecycleCount = 0;
    qint64 m_healthRecycleBytes = 0;
    void refreshHealthReportInDialog();
  public:
    void applyEntityDrop(const QStringList &assetIds, const QString &entityId); // D3.1/D3.4（拖放核心，批量挂接共用）
    void setupDataTreeLayoutControls(QWidget *advancedPanel);
    void organizeAdvancedOptionsDrawer(QWidget *advanced);
    void focusModuleCategory(const QString &moduleId);
  private:
    void appendSeismicSectionsNavBranch(NavNodeSpec &seismicRoot) const;
    void appendWellSectionsNavBranch(NavNodeSpec &wellRoot) const;
    QString effectiveAssetType(const CatalogAsset &asset) const;
    void appendWellLinkedAssetsNav(NavNodeSpec &wellItem, DataCatalog *cat,
                                   const QString &wellEntityId) const;
    void appendWellUnlinkedCatalogBranches(NavNodeSpec &wellRoot, DataCatalog *cat) const;
    int appendSeismicSupplementBranches(NavNodeSpec &seismicRoot, DataCatalog *cat) const;
    void appendUncategorizedNavBranch(QVector<NavNodeSpec> &tops, DataCatalog *cat) const;
    void wireSeismicSectionTree();
    void updateDataTreeColumns(int viewportWidth);
    void applyDataTreeIndentation(int px, bool persist = true);
    void applyDataTreeDetailMode(int mode, bool persist = true);
    void resetDataTreeColumns();
    bool tryShowSeismicSectionContextMenu(const QPoint &pos);
    void appendOverlayToOpenViewsSubmenu(QMenu *menu,
                                         const paleo::workspace::DataItemRef &item,
                                         const QString &effectiveType);
    void appendSingleWellEntityContextActions(QMenu *menu, const QString &entityId);
    QMenu *buildSeismicMarkerMenu(const QString &sectionId, const QString &markerId, QWidget *parent);
    QMenu *buildSeismicSectionMenu(const QString &sectionId, QWidget *parent);
    QMenu *buildWellSectionMenu(const QString &sectionId, QWidget *parent);
    QMenu *buildSeismicLineMenu(const QString &assetId, const QString &sliceAxis, QWidget *parent);
    QMenu *buildModelWellMenu(QTreeWidgetItem *item, QWidget *parent);
    void showAssetContextMenu(QObject *source, const QPoint &pos);              // D1.3
    void loadStoresForCatalog();   // catalog 会话变化 → stores 重载 + 栈清空
    // 旧搜索/类型控件 ↔ 查询状态镜像（P2：控件只是编辑器/镜像——用户编辑
    // 走 setPositiveValue 只动正向条件；刷新时按状态回写控件，信号阻断防环）。
    void mirrorQueryIntoLegacyControls();
    void wireLegacyFilterControls(QLineEdit *search, QComboBox *typeFilter);

    PreviewDocService *m_doc = nullptr;
    QPointer<paleo::workspace::ViewRegistry> m_viewRegistry;
    std::function<QVector<OpenViewTarget>()> m_openViewsProvider;
    QVector<paleo::seismicobj::SeismicSectionObject> m_seismicSections;
    QVector<WellSectionNavEntry> m_wellSections;
    bool m_seismicTreeWired = false;
    int m_treeIndentPx = 10;
    int m_treeDetailMode = 0; // 0=双列, 1=仅勾选, 2=仅名称单列
    double m_treeCol0Ratio = 0.68;
    bool m_treeUserResized = false;
    bool m_treeSizingGuard = false;
    paleo::dataops::DataNavTree *m_tree = nullptr;
    QStackedWidget *m_viewStack = nullptr;
    // 树视图不可见期间挂脏的树重建标记（见 refreshAssetTree：非树视图下的
    // 每次刷新都重建整树蓝图是大目录实测瓶颈；切回树视图时强制补建，
    // 树可见期间从不陈旧）。
    bool m_treeStale = false;
    // D5 视图命令栈（挂接/标签/改型/软删…；壳订阅 stackChanged 刷按钮态）。
    paleo::dataops::DataOpsUndoStack *m_opStack = nullptr;
    // C-W3：宿主只读门（setUndoReadOnly 注入；默认可写，兼容独立测试壳）。
    bool m_undoReadOnly = false;
    // P1（data-commands）：命令服务 + 会话代数（loadStoresForCatalog 绑定）。
    paleo::dataops::DataOpsCommandService m_cmdSvc;
    paleo::dataops::DataOpsSession m_opsSession;

    // ---- P3 dataops 状态 ----
    paleo::dataops::DataOpsContext m_ctx;              // catalog + stores 指针包
    std::function<bool()> m_projectOpen;               // 壳注入的工程态探针（可空）
    std::function<void(const QStringList &, const QStringList &)> m_vdbUpload; // VDB 上传意图
    paleo::dataops::TagStore m_tags;                   // D2.4
    paleo::dataops::AssetOverrideStore m_typeOv;       // D1.5
    paleo::dataops::EntityOverrideStore m_entityOv;    // D4.1/D4.2
    paleo::dataops::RecycleBin m_recycle;              // D1.6
    class WellAttachmentPanel *m_attachments = nullptr; // 方向 79（按需建）
    paleo::dataops::query::DataQuery m_query;          // P2 单一事实源（D2 条件+标签+列约束）
    void commitQuery();                                // 状态变更 → 镜像+过滤+chip/词表刷新
    bool m_treeWasFiltering = false;                   // 「清空搜索即收拢」只在过滤态退出那一跳执行
    QVector<paleo::dataops::AssetRowInfo> m_rows;      // 行快照（过滤输入）
    paleo::dataops::SelectionKeeper m_selKeep;         // D1.10
    paleo::dataops::TreeSortKind m_treeSort = paleo::dataops::TreeSortKind::Name; // D2.5
    std::shared_ptr<paleo::dataops::OperationsHistory> m_history; // D4.10
    paleo::dataops::CommandRegistry m_reg;             // D6.2
    // D1.4 批量挂接候选（EntityPickerDialog 结果暂存，供测试断言）。
    QString m_lastBatchTarget;
    // D7.6 分组维度。
    int m_groupMode = 0;
    // D2.7 高亮委托 / D1 程序化选中守卫 / catalog 会话记忆（D5.6）。
    paleo::dataops::HighlightDelegate *m_delegate = nullptr;
    bool m_progSelect = false;
    QString m_lastCatalogPath;
    // P3 部件指针（buildDataOpsUi 创建；objectName 见各部件）。
    QPushButton *m_undoBtn = nullptr;                       // dataUndoButton
    QPushButton *m_redoBtn = nullptr;                       // dataRedoButton
    // #482：资产表缓存——eventFilter 的 Resize 热路径原先每次 findChild 全
    // 子树遍历 ×2；表随页构造建一次，QPointer 兜底异常销毁（空则跳过该分支）。
    QPointer<QTableWidget> m_assetTable;
    paleo::dataops::FilterBar *m_filterBar = nullptr;
    paleo::dataops::FilterChipBar *m_chipBar = nullptr;
    paleo::dataops::PendingQuickBar *m_quickBar = nullptr;
    paleo::dataops::TagCloudWidget *m_tagCloud = nullptr;
    paleo::dataops::FilterEmptyState *m_emptyState = nullptr;
    paleo::dataops::AssetIconView *m_iconView = nullptr;
    paleo::dataops::AssetVirtualView *m_virtualView = nullptr;
    paleo::dataops::AssetGroupTree *m_groupTree = nullptr;
    paleo::dataops::ImportQueuePanel *m_importQueue = nullptr;
    QList<QPair<QString, QString>> m_shortcuts;             // (键串, objectName)
    void refreshChipBar();                                  // chip/词表/预设刷新
};

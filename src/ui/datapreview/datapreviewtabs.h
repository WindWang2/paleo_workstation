// 层：视图
#pragma once
#include "domain/paleoexport.h"
#include <QHash>
#include <QIcon>
#include <QPointer>
#include <QSet>
#include <QString>
#include <QVector>
#include <QWidget>
#include <functional>
#include <memory>

#include "../../catalog/catalogquery.h"  // #977：预览读路径只持查询能力
#include "../../services/previewdoc.h"   // 数据页预览的唯一数据门面（W1）
#include "workspacedashboardsnapshot.h"

class PaleoTaskService;
class DataCatalog;
class QHBoxLayout;
class QLabel;
class QgsRectangle;
class QTabWidget;
class QVBoxLayout;
class WorkspaceDockDocuments;
struct CatalogAsset;
struct CatalogVersion;
struct EntityAssetLink;
class QgsProject;
class QgsMapCanvas;
class PreviewMapPage;
namespace paleo::document {class DocumentSession;}
namespace WellComposite {class WellCompositePanel;}
struct WellCurveRef;
namespace seismic
{
class SeismicTaskService;
}

// ui/datapreview — 数据页页内预览标签栏（docs/PROJECT_AREA_PLAN.md §4）。
// 普通 QTabWidget（可关闭标签），样式走 DESIGN.md dock 面板，不用工作流
// 标签的蓝色下划线。预览只出现在数据管理页，不泄漏到其他页。
//
// 状态文案（§4）：
//   空态   「还没有打开的预览 — 在列表中选择一条数据」
//   读取中 「正在读取」+文件名（同步读取前置状态，不做线程）
//   失败   「读取失败」+原因+文件名+「重试」；外链缺失 「找不到源文件」+路径
// 标题：「文件名 · 井名」/「文件名 · 测线」；无过滤时只有文件名。
// 多井资产（井口表、DC.dat、TD）每标签自带「井」下拉框，只列已决链接的井；
// 未选井时正文是「先选择一口井」。重选已开资产聚焦已有标签，不改它已选的井。
class PALEO_DOMAIN_UI_WORKSPACE_EXPORT DataPreviewTabs : public QWidget
{
  Q_OBJECT
  public:
    explicit DataPreviewTabs(QWidget *parent = nullptr);
    ~DataPreviewTabs() override;

    // T27 中文化：coordinate_status 枚举显示串（ok/untransformed/invalid/
    // missing → 中文，§4 文案）。未知/空按「没有坐标」。
    static QString coordinateStatusText(const QString &status);

    // T29 双向同步：图层可见性 → 「在地图上显示」按钮态。shell 在图层
    // visibilityChanged / 显示成功时调用；on=true 按钮写「已在地图上」。
    void setHorizonOnMap(const QString &layerId, bool on);

    // 服务绑定（mainwindow/组装根接线处调用；为空时 openAsset 显示空态）。
    // setDocService 挂壳共享的门面实例（壳持有一个 PreviewDocService，页属性
    // 与本组件共用同一份读者缓存/SHA 已验集）；视图不再自建业务门面。
    void setDocService(PreviewDocService *doc);
    // #973：预览内单井面板的业务接线由组装根配置；视图只持有窄回调，
    // 不再经 WellCompositePanel 进程级静态 provider/factory 隐式取服务。
    void setWellCompositePanelConfigurator(
        const std::function<void(WellComposite::WellCompositePanel *)> &configurator);
    void setProject(QgsProject *project);
    void setDetailsHost(QWidget *host);

    // 打开测区全景地图画布（可以用 QGIS 画布）
    void openSurveyArea();
    // 文件菜单优先作用于正在查看的地图预览；返回是否已由当前预览处理。
    bool applyBasemapToCurrentMap(const QString &spec);
    void openProjectDashboard();
    void setDashboardHostContext(paleo::dashboard::WorkspaceDashboardHostContext host);
    void notifyDashboardDataChanged();

    // 任务服务（wave2 D1）：接上后地震标签的「索引+SHA 复验+测线解码」和
    // 测井数据行解析经执行器完成（生产任务池异步执行，任务页有进度条/ETA/取消）；
    // #1170 起这些请求不接线即失败，不再在 GUI 线程同步兜底——需要数据终态的小夹具
    // 测试必须注入同步测试执行器。异步模式下索引按 assetId 缓存——换测线只
    // 重解码该线，不再整文件重建（T23）。
    void setTaskService(PaleoTaskService *svc);

    // 从资产列表选中一条资产：已有标签则聚焦，否则新开一个可关闭标签。
    void openAsset(const QString &assetId);
    void openVersion(const QString &versionId);
    // 中央资料图谱复用同一标签宿主；工作区页不登记成文件资产。
    void openWorkspace(QWidget *widget, const QString &title);
    // 打开指定资产并选定特定井（如 DC.dat 多井分层表或井口表预选该井）
    void refreshAssetAssociations(const QString &assetId);
    void openAssetForWell(const QString &assetId, const QString &wellId);
    // 数据列表双击数据基座中的井：异步读取该井井道图，不解析源文件。
    void openModelWell(qlonglong modelWellId, const QString &wellName);

    // 验证页「在数据页看这条剖面」（预览壳重排 §4）：打开/聚焦地震资产
    // 标签并把测线控件（lineMode/lineSpin）拨到 kind+line——控件自己的
    // decode 链路负责换测线，不在此处解析。kind: "inline"|"crossline"。
    // timeMs 当前只透传记录——剖面已有的 D61 标定线就是同一时间轴标注，
    // 不在剖面上另画第二条线。非地震资产/无测线控件时静默返回。
    void openSeismicLine(const QString &assetId, const QString &kind,
                        int line, double timeMs);

    // ---- I4 typed 导航接缝（Agent 导航专用薄接缝；普通 UI 流程不走）----
    // 井资料：固定版本 + 指定井，严格校验/事实回读；地震测线：固定版本 +
    // 严格 axis/线号（拒绝越界，不吃 SpinBox 钳位），真实解码完成经回调
    // 回报（shown/partial/failed/superseded/cancelled）。SHA 闸门按入参
    // policy 执行（Agent 只读导航传 ReportOnly——不写 Catalog；普通 UI
    // 缺省策略不变）。done 恰好在 GUI 线程回调一次。
    struct WellViewFacts {
      QString state;   // shown|select_well|no_resolved_wells|well_not_in_file|
                       // source_missing|sha_mismatch|error|version_unknown
      bool pageOpen = false, pageFocused = false, showsWell = false;
      QString assetId, versionId, wellId, detail;
    };
    void openWellViewVersionAsync(const QString &versionId, const QString &wellId,
                                  PreviewDocService::ShaGatePolicy policy,
                                  std::function<void(const WellViewFacts &)> done);
    void openSeismicLineVersion(const QString &versionId, const QString &axis,
                                int lineNumber, PreviewDocService::ShaGatePolicy policy,
                                std::function<void(const QJsonObject &)> done);
    // 已打开预览目标的有限快照（navigation_state 工具用；≤8 项，不猜身份）。
    QJsonObject navigationPreviewSnapshot() const;

    // ---- K2 typed 曲线视图接缝（datapreviewtabs_welldisplay.cpp；Agent 显示原子专用）----
    // 受管 LAS 井曲线视图的登记/代次与窄打开。登记发生在真实装配点（文件路径的
    // 面板创建、current RAW 模型支路）；关闭/重建/切版本即移除，重开同资产得新代次。
    struct WellDisplayPage {
      QWidget *page = nullptr;
      QPointer<QObject> panel;                 // WellCompositePanel（取用时 qobject_cast）
      QString assetId, requestedVersionId, pageVersionId, wellId, wellName, sourceKind;
      quint64 generation = 0;
      bool focused = false;
      QHash<QString, QVariantMap> sources;     // 曲线名 → 装配处可证明的来源事实
    };
    struct WellDisplayOpenFacts {
      QWidget *page = nullptr;
      bool pageOpen = false, pageFocused = false;
      QString assetId, versionId, requestedVersionId, wellId, wellName, sourceKind;
      QString status;   // opened|failed|needs_user|unsupported|cancelled（就绪与否由调用方按真实装配判定）
      QString code;     // status=cancelled 时的机器码：view_closed
      QString detail;
      QStringList warnings;
    };
    QVector<WellDisplayPage> wellDisplayPages() const;
    // 窄打开：固定版本 + 唯一已决井；done 在 GUI 线程回调恰一次（同步可判的
    // 拒绝也在内）。SHA 门与 sidecar 策略按本次只读打开执行（不写 Catalog、
    // 不备份/覆盖源旁文件）；同目标已有页则聚焦复用，不重建。
    void openCurveViewAsync(const QString &assetId, const QString &versionId, const QString &wellId,
                            std::function<void(const WellDisplayOpenFacts &)> done);
    // 作废该资产在途的 typed 打开（异步 SHA 复验的回调不再动作、不再回执）。
    void cancelWellDisplayOpen(const QString &assetId);

    int tabCount() const;
    QString versionIdAt(int index) const; // 页实际显示的版本，供标签切换恢复上下文
    QString assetIdAt(int index) const;   // "" 越界
    // promptEdits：用户关标签时询问未保存 TOP。工程收尾传 false（已在
    // maybeSaveProject 问过一次，关标签不再问）。
    bool closeAssetTab(const QString &assetId, bool promptEdits = true);
    // #154：关闭全部标签（含测区全景）并释放各资产的服务侧缓存——工程切换
    // 前由壳调用；assetId 跨工程复用，旧标签不能留到新工程里。
    // 不再询问 TOP：maybeSaveProject 已经问过。
    void closeAllTabs();
    bool isMissingSourceState(const QString &assetId) const; // 外链缺失态（测试/诊断）

    // wave4：外链「重新定位文件…」按钮的动作面（对话框只产出 pickedPath，
    // 这里是可测的执行半边）。成功 → 该标签重建、真预览加载；失败 → 错误
    // 如实写到死胡同面上（保留「找不到源文件」前缀与按钮，可换文件再试）。
    bool relocateMissingSourceWith(const QString &assetId, const QString &versionId,
                                   const QString &pickedPath);
    using RelocationReply = std::function<void(const QString &,const QString &)>;
    using RelocationHandler = std::function<void(const QString &,const QString &,RelocationReply)>;
    void setSourceRelocationHandler(RelocationHandler handler) {m_sourceRelocation=std::move(handler);}
    void setDocumentSession(paleo::document::DocumentSession *session);

    // ---- W4：预览页进中央标签（datapreviewtabs_documents.cpp）----
    // 接上文档类后，每个预览页是中央标签条上的一个文档，登记名 preview:<页键>：
    // 资料页的页键就是 assetId；看板/测区全景用固定键；资料图谱用 "graph"。
    // 不接文档类（独立测试环境）时保持自带标签条，行为不变。
    static QString documentIdPrefix();
    static QString documentIdForAsset(const QString &key);
    static QString assetKeyForDocument(const QString &id);
    void setWorkspaceDocuments(WorkspaceDockDocuments *documents);
    bool canRestoreDocumentById(const QString &id) const; // 无副作用恢复校验
    bool openDocumentById(const QString &id); // 宿主 opener：按标识重开，开不了返回 false
    bool mayCloseDocument(const QString &id); // 关标签前询问未保存 TOP；false = 保留标签
    QString currentAssetKey() const;          // 当前预览页的页键，没有则空
    bool activateLastPreview();               // 最大化等动作先聚焦一个已开预览
    QString currentVersionId() const;
    QString previewTitle(const QString &key) const;

  signals:
    void graphRequested(const QString &assetId, const QString &versionId);
    void activePreviewCaptionChanged(const QString &title, const QString &detail);
    void activePreviewContextChanged(const QVariantMap &context);
    void versionContextChanged(const QString &assetId, const QString &versionId);
    // well_head 标签被选中/聚焦时，地图高亮该井（§4）。
    void wellSelected(const QString &wellEntityId);
    // horizon 标签「在地图上显示」按钮（§4）。
    void showHorizonOnMapRequested(const QString &layerId);
    // D7：角落「最大化预览/还原预览」切换——分栏尺寸归 shell（PaleoMainWindow
    // 持有 splitter），这里只报意图。
    void previewMaximizeToggled(bool maximized);
    // D11 临时配准：GeoJSON 标签「临时配准（手工仿射）…」确认后发射。
    // params 携带 tx/ty/sx/sy/rotDeg；DERIVED 登记、图层实例化与水印由壳办。
    void provisionalRegistrationRequested(const QString &assetId,
                                          const QVariantMap &params);
    // 请求切换到主工作区全屏 QGIS 画布查看
    void requestShowOnMainCanvas();
    // K2：井曲线视图登记变化（装配点登记 / 关闭 / 重建 / 切版本）。
    void wellDisplayChanged(const QString &assetId);

  private:
    RelocationHandler m_sourceRelocation;
    QPointer<paleo::document::DocumentSession> m_document;
    void wireWellNavigation(class PreviewMapPage *page, class QgsVectorLayer *layer);
    void syncDetails();
    void clearDetails(const QString &assetId);
    QPointer<QWidget> m_detailsHost;
    QHash<QString, QPointer<QWidget>> m_detailsOfAsset;
    QWidget *buildContent(const QString &assetId, QWidget *page);
    // 外链 SHA-256 闸门（§3；datapreviewtabs_content.cpp）：返回空 = 放行，
    // 非空 = 死胡同文案。同步/后台两条路 + 失配回填都在里面。
    QString externalShaGateError(const QString &assetId, const CatalogVersion &sourceVersion,
                                 const QString &abs, bool auxOnly,
                                 const QVariantMap &versionExtra, QWidget *host);
    QWidget *buildReferenceDocumentContent(const QString &path, QWidget *host, QVBoxLayout *layout);
    QWidget *buildMapProductContent(CatalogQuery cat, const CatalogAsset &asset,
                                    const CatalogVersion &v, const QString &abs,
                                    const QString &assetId,
                                    QWidget *host, QVBoxLayout *lay);
    // outsource_workbook 分支：原生 sheet 表格预览（datapreviewtabworkbook.cpp）。
    QWidget *buildOutsourceWorkbookContent(const QString &abs, QWidget *host,
                                           QVBoxLayout *lay);
    // 表格预览内容本体（sheet 表 + 截断/issues 说明行，无页尾警告）——
    // .xml「井道图/表格」切换档复用；返回工作簿是否解析成功。
    bool buildWorkbookTable(const QString &abs, QWidget *host, QVBoxLayout *lay);
    bool buildWorkbookTable(const PreviewDocService::WorkbookPreview &data, QWidget *host, QVBoxLayout *lay);
    QWidget *buildAuxiliaryXmlContent(const QString &abs, const QString &assetId, QWidget *host, QVBoxLayout *lay,
                                        const QString &expectedSha = QString(), bool reference = true);
    // 方向20 轮4：buildContent 的「geojson / boundary(.geojson)」分支析出到
    // datapreviewtabgeojson.cpp。双条件匹配（geojson 类型，或 boundary 类型且
    // 文件名以 .geojson 结尾）仍留在 buildContent 调用点。
    QWidget *buildGeoJsonContent(CatalogQuery cat, const CatalogAsset &asset,
                                 const CatalogVersion &v, const QString &abs,
                                 const QString &assetId,
                                 QWidget *host, QVBoxLayout *lay);
    // 方向20 轮4：buildContent 的「image_reference」分支析出到 datapreviewtabimage.cpp。
    QWidget *buildImageReferenceContent(CatalogQuery cat, const CatalogAsset &asset,
                                       const CatalogVersion &v, const QString &abs,
                                       const QString &assetId,
                                       QWidget *host, QVBoxLayout *lay);
    // 方向20 轮4：buildContent 的「well_log」分支析出到 datapreviewtabwelllog.cpp。
    QWidget *buildWellLogContent(CatalogQuery cat, const CatalogAsset &asset,
                                 const CatalogVersion &v, const QString &abs,
                                 const QString &assetId,
                                 const QVector<QPair<QString, QString>> &wells, bool auxOnly,
                                 const QVector<EntityAssetLink> &links,
                                 QWidget *host, QVBoxLayout *lay);
    // 模型 RAW well_log 支路（areaModelSourceId>0）：落定本标签井身份；单井直入
    // 模型正文，多井给井下拉框（buildContent 分支析出，防函数体超预算）。
    QWidget *buildModelWellLogContent(CatalogQuery cat, const QString &assetId,
                                      const QString &abs,
                                      const QVector<QPair<QString, QString>> &wells,
                                      QWidget *host, QVBoxLayout *lay);
    // 方向20 轮4：buildContent 的「horizon」分支析出到 datapreviewtabhorizon.cpp。
    QWidget *buildRawHorizonContent(const CatalogVersion &version, const QString &assetId,
                                   QWidget *host, QVBoxLayout *layout);
    QWidget *buildHorizonContent(CatalogQuery cat, const CatalogAsset &asset,
                                 const CatalogVersion &v, const QString &assetId,
                                 const QString &linkedBoundary,
                                 QWidget *host, QVBoxLayout *lay);
    // 方向20 轮4：buildContent 的「seismic」分支按资产类型析出到
    // datapreviewtabseismic.cpp。输入全是 buildContent 已算好的局部量（不重算）。
    QWidget *buildSeismicContent(CatalogQuery cat, const CatalogAsset &asset,
                                 const CatalogVersion &v, const QString &abs,
                                 const QString &assetId,
                                 const QVector<EntityAssetLink> &links,
                                 QWidget *host, QVBoxLayout *lay);
    QWidget *buildSurveyAreaContent(QWidget *page);
    QgsRectangle loadSurveyWells(class QgsVectorLayer *wellsVl); // 井位灌层 + 并集范围
    QWidget *attachOnlineBasemap(QWidget *content); // #14 井位类页 GIS 底图挂载（datapreviewtabs_basemap.cpp）
    bool rebuildAssetTab(const QString &assetId); // 重试或切换版本后重建内容；false = 未保存编辑询问被取消
    // buildContent 在途时收到的重建请求（服务层转换失败信号在 ensure* 内
    // 同步发射会重入到这里）——外层 buildContent 读到的已是最终态，顺延到
    // 外层收尾后统一重建，避免一页挂两份内容。
    void drainDeferredRebuilds();
    bool m_buildingContent = false;
    QSet<QString> m_rebuildDeferred;
    void focusWellIfNeeded(const QString &assetId, QWidget *page);
    void updateTabTitle(const QString &assetId); // 文件名 + 过滤后缀（井/测线）
    // W4 中央模式：页进文档类，自带标签条只在没接文档类时用（datapreviewtabs_documents.cpp）。
    void showPageAsDocument(const QString &key, QWidget *page, const QString &title, bool owned = true,
                            const QIcon &icon = QIcon());
    void focusPage(const QString &key, QWidget *page);
    void emitActivePreviewContext(const QString &key, QWidget *page);
    void showGraphContextMenu(const QString &key, const QPoint &globalPos);
    void disposeAsset(const QString &assetId); // 页关闭后的登记清理（两条关闭路径共用）
    static bool resolveUnsavedEdits(QWidget *page); // 未保存 TOP 询问；false = 用户取消
    QWidget *currentPageWidget() const;
    QStringList previewKeys() const; // 中央模式下按标签顺序的页键
    int pageOrder(QWidget *page) const;
    void onDocumentCurrentChanged(const QString &id);
    void trackWorkspaceContext(QWidget *widget);
    // 井过滤型正文（well_head / well_stratification / time_depth）：
    // wellName 为空 → 「先选择一口井」占位；否则按该井过滤渲染。
    // 方向97：buildContent 的 wellFilterable 分支析出到 datapreviewtabs_well.cpp
    //（单井直滤/死胡同/多井下拉框；输入是 buildContent 已算好的局部量）。
    QWidget *buildWellFilteredContent(CatalogQuery cat, const CatalogAsset &asset,
                                      const QString &abs, const QString &assetId,
                                      const QVector<QPair<QString, QString>> &wells,
                                      QWidget *host, QVBoxLayout *lay);

    QWidget *buildWellBody(const CatalogAsset &asset, const QString &absPath,
                           const QString &wellEntityId, const QString &wellName,
                           QWidget *parent);
    QWidget *buildVdbTableContent(const CatalogAsset &asset, const CatalogVersion &v,
                                  const QString &abs, QWidget *host, QVBoxLayout *lay);
    QWidget *buildWaveletContent(const CatalogAsset &asset, const QString &abs,
                                 QWidget *host, QVBoxLayout *lay);
    QWidget *buildFaultSummaryContent(const CatalogAsset &asset, const CatalogVersion &v,
                                      const QString &abs, QWidget *host, QVBoxLayout *lay);
    // 「读取失败」+原因+文件名+「重试」（重试=重建该标签）。
    QWidget *failureState(const QString &assetId, const QString &reason, QWidget *parent);
    // 「正在读取」+文件名 标签（同步读取前置；buildContent 完成后隐藏）。
    QLabel *loadingLabel(const QString &fileName, QWidget *parent);
    // 测线解码结果应用（services/previewdoc 信号 → 当前挂起的控件组；
    // 陈旧结果已在服务内丢弃，这里只管最新一代）。
    void onSectionReady(const QString &assetId,
                        const PreviewDocService::SectionDoc &doc);
    void onSectionFailed(const QString &assetId, const QString &reason);
    // F1：LAS 数据行到达/失败/取消（requestLas；key=assetId）。
    void onLasReady(const QString &key, const QStringList &names, const QList<LasCurve> &curves);
    void onLasFailed(const QString &key, const QString &reason);

    // D2.10 同目录组图：把另一资产的地图层叠进本预览页（geojson/带配准
    // 图片/层位栅格；不支持的类型如实跳过）。
    void addSiblingOverlayButton(CatalogQuery catalog, const QString &sourcePath,
                                  const QString &assetId, PreviewMapPage *page, QWidget *owner);
    void addSiblingOverlayLayer(PreviewMapPage *page, const QString &sibAssetId,
                                const QString &sibName, QWidget *owner);

    // 挂接门面（私有）：setDocService 入口。
    void attachDoc(PreviewDocService *doc);

    // ---- I4 typed 导航内部（datapreviewtabs_navigation.cpp）----
    // 同步严格打开（外链 SHA 已过闸的前提下）：固定版本 + 指定井 + 事实
    // 回读（页面创建/聚焦/正文三事实分开）。
    WellViewFacts openWellViewVersion(const QString &versionId, const QString &wellId,
                                      PreviewDocService::ShaGatePolicy policy);
    // typed 打开期间的 per-request SHA 策略深度（>0 → 解码/闸门请求带
    // ReportOnly）。只在同步 typed 调用栈内非零——不是共享全局开关。
    int m_navigationPolicyDepth = 0;
    PreviewDocService::ShaGatePolicy navigationShaPolicy() const;
    // 地震 typed 请求观察：assetId → 挂起的导航回执（结果信号到达时按
    // 目标 (axis,line) 认领；用户换线/关页/重建 → superseded/cancelled）。
    struct NavigationSectionWatch {
      QString versionId, axis;
      int line = 0;
      bool inlineAxis = true;
      // armed=false：建页初始解码（初始测线）尚未被目标解码顶替——非目标
      // 结果静默忽略（不是用户换线）；目标解码发出后置 true，此后非目标
      // 结果才判 superseded。
      bool armed = false;
      std::function<void(const QJsonObject &)> done;
    };
    QHash<QString, NavigationSectionWatch> m_navigationSectionWatch;
    void wireNavigationOutcomeRoutes();          // attachDoc 尾部重接
    void notifyNavigationSectionOutcome(const QString &assetId, const QString &status,
                                        const QString &detail = QString());
    void dropNavigationWatch(const QString &assetId, const QString &status,
                             const QString &detail = QString());
    QString classifyWellBodyState(QWidget *page, const QString &assetId,
                                  const QString &wellId) const;

    // ---- K2 typed 曲线视图内部（datapreviewtabs_welldisplay.cpp）----
    void configureWellCompositePanel(WellComposite::WellCompositePanel *panel) const;
    WellComposite::WellCompositePanel *newWellDisplayPanel(
        QWidget *host, const QString &assetId, const QString &versionId,
        const QVector<QPair<QString, QString>> &wells);
    void registerWellDisplayPanel(WellComposite::WellCompositePanel *panel, const QString &assetId,
                                  const QString &versionId, const QString &wellId,
                                  const QString &wellName, const QString &sourceKind);
    void noteWellCurveSources(WellComposite::WellCompositePanel *panel,
                              const QVector<WellCurveRef> &wellCurves, bool compositeFromWell,
                              const QString &indexBasis);
    void forgetWellDisplay(const QString &assetId);
    WellDisplayOpenFacts openCurveViewSync(const QString &assetId, const QString &versionId,
                                           const QString &wellId);
    WellDisplayOpenFacts wellDisplayOpenFacts(const QString &assetId) const;
    bool wellDisplayReuseable(const QString &assetId, const QString &versionId,
                              const QString &wellId, QWidget **page) const;
    QHash<QString, WellDisplayPage> m_wellDisplayPages; // assetId → 当前登记（关闭/重建即移除）
    quint64 m_wellDisplayGeneration = 0;                // 全局单调：每次登记一个新代次
    int m_wellDisplayOpenDepth = 0;                     // >0 = 处于 Agent typed 打开调用栈
    QString m_wellDisplayOpenTarget;                    // 该调用栈的目标资产（只读 sidecar 策略的归属）
    QHash<QString, quint64> m_wellDisplayOpenSerial;    // assetId → 打开代次（在途打开的作废依据）

    // 瓦片渐进时间片路由（datapreviewtabseismic.cpp 调）：服务信号是广播的，
    // 这里按「画布 → (工作区, 采样号)」登记表逐项匹配。connectTiledTileRoute
    // 每服务接一次（m_tiledSignalService 记已接线的服务，门面重挂时自动重接）；
    // registerTiledTarget 在每次瓦片请求前登记/顶替该画布的世代表。
    void connectTiledTileRoute(seismic::SeismicTaskService *tileService);
    void registerTiledTarget(QWidget *canvas, const QString &workspace, int sampleIndex, quint64 generation = 0);
    void unregisterTiledTarget(QWidget *canvas);

  // 视图侧持有的数据门面：一切解析/解码/SHA/PDF 编排都经它（W1 下沉）。
  PreviewDocService *m_doc = nullptr;             // 挂接的门面（非持有）
  std::function<void(WellComposite::WellCompositePanel *)> m_wellCompositePanelConfigurator;
  PaleoTaskService *m_taskSvc = nullptr; // 仅记忆接线顺序，真用走 m_doc
  QPointer<QgsProject> m_project;
  // 「过时」徽标刷新接线（B 包 staleness-lite）：当前服务 catalog 的
  // changed() → 重算已开标签标题。换绑服务时先断开（见 attachDoc）。
  CatalogQuery m_catalogForTitles;
  QTabWidget *m_tabs = nullptr;
    QLabel *m_emptyLabel = nullptr;
    QHash<QString, QWidget *> m_pageOfAsset;
    QHash<QString, QString> m_wellEntityOfAsset; // assetId → 该标签已选井（多井下拉框）
    QHash<QString, QString> m_titleSuffixOfAsset; // assetId → 「 · 井名」/「 · IL1315」
    // P2 D2.9：assetId → 预览选中的版本 id（RAW/DERIVED 切换；空 = 缺省最新）。
    QHash<QString, QString> m_chosenVersionOfAsset;
    // 解码进行中挂起的控件组（服务发射结果时按 assetId 找回该把图像贴哪）。
    struct SectionPending
    {
      QPointer<QWidget> panel;      // SectionPanel（cpp 内类，按 QWidget 存）
      QPointer<QWidget> mode;       // 测线模式下拉框（解完恢复可用）
      QPointer<QWidget> spin;       // 测线号输入框（同上）
      QPointer<QWidget> tieCaption; // 标定线说明标签（setTieMarker 取其文案）
      QString tieText;
      double tieMs = 0.0;
      bool hasTie = false;
      // A-W2：本消费者正在等的那条线——共享门面广播按 assetId 发，结果
      // 到达时按 (isInline,lineNo) 认领，别的消费者/旧请求的回包不串收。
      bool expectedIsInline = true;
      int expectedLineNo = 0;
    };
    QHash<QString, SectionPending> m_pendingSection;

    // F1（goal/perf-systematize 簇2）：well_log 两段式——页骨架（曲线名/
    // 控件/分层）由 lasHeaderAt 秒铺（代价只与头部行数成正比），整份数据
    // 行 requestLas 池内解析，lasReady 到达后经 fill 回调补曲线数据与单位。
    // 已决 well_log 的综合柱状图用井曲线并集，兄弟文件数据体在同一次
    // requestLas 里解析（失败的兄弟不在 siblings 里）。
    // fill 闭包内持 QPointer 护栏随页生死；页关闭/重建即作废，服务侧世代号
    // 保证到达的是最新代；#1170 起无任务服务即失败，不会同步发射 lasReady。
    struct LasPending
    {
      QPointer<QWidget> page; // 页根（失败换装用）
      std::function<void(const QList<LasCurve> &, const QHash<QString, LasDoc> &)> fill;
    };
    QHash<QString, LasPending> m_pendingLas;

    // 瓦片渐进时间片（wave/seismic-engine-deep 主线2）：服务信号是广播的，
    // 这里按「画布 → (工作区, 采样号, 世代号)」登记表逐项匹配；旧请求和
    // 其他资产标签的瓦片一律丢弃。m_tiledSignalService 记已接线的服务，
    // 门面重挂（换服务实例）时自动重接。
    struct TiledTarget
    {
      QPointer<QWidget> canvas; // SeismicSectionCanvas（cpp 内 qobject_cast）
      QString workspace;        // 工作区或原生 SEG-Y 路径（请求身份）
      int sampleIndex = -1;
      quint64 generation = 0;
    };
    QPointer<QObject> m_tiledSignalService;
    QVector<TiledTarget> m_tiledTargets;

    // 外链 SHA-256 后台复验的失配回填（§3）：versionId → 失败原因。任务回来
    // 发现失配时记一份并 rebuildAssetTab，重入的 buildContent 直接据此上屏
    // （不再整读一遍大文件）；「重新定位文件」后清空重验。
    QHash<QString, QString> m_shaFailedOfVersion;

    // ---- W4 中央模式 ----
    QHash<QString, QPointer<QWidget>> m_workspacePages; // 页键 → 工作区页（资料图谱，不归文档类所有）
    QPointer<WorkspaceDockDocuments> m_documents;
    QVariantMap m_graphContext; // 资料图谱激活时的资产/版本/实体快照
    paleo::dashboard::WorkspaceDashboardHostContext m_dashboardHost;
};

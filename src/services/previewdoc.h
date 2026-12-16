// 层：数据
#pragma once

#include <QHash>
#include <QJsonDocument>
#include <QObject>
#include <QPointer>
#include <QQueue>
#include <QString>
#include <QStringList>
#include <QVariantMap>
#include <QVector>
#include <functional>
#include <memory>

// 方向 59 头文件卫生：本门面头曾被 27 个 ui TU 直接消费，io/domain 重头
// （lasparser.h / sectiontrace.h / wellrecords.h / wellcompositemodel.h）
// 一律不再出闸。io/lasdoc.h 是唯一保留的 include——它是白名单纯类型
// 门面（Qt 类型 + wellnumeric 常量，零解析入口），且 lasReady 信号的
// QList<LasCurve> 参数在 moc 的 qt_incomplete_metaTypeArray 里必须完整
//（QDebug operator<< 对 QList<T> 做 __is_base_of<QList<T>,T>，不完全 T
// 直接 C2139——方向 59 实测）。SectionDoc 值形态需要 domain/sectiontrace.h，
// 拆细头 sectiondoc.h；其余契约类型只留前向声明（出参全是指针/引用）。
#include "../catalog/catalogquery.h" // #977：只读边界能力句柄（轻量前向包装）
#include "../io/lasdoc.h" // LasCurve/LasDoc/LasHeaderInfo（白名单纯类型门面）

class DataCatalog;
class QTemporaryDir;
class DataImportService;
class PaleoTask;
class PaleoTaskService;
struct AreaWellChartQuery;
struct CatalogEntity;
struct CatalogVersion;
struct TimeDepthTable;    // domain/wellrecords.h（timeDepthAt 出参）
struct WellHeadRecord;    // domain/wellrecords.h（wellHeadsAt 出参）
struct WellTopRecord;     // domain/wellrecords.h（wellTopsAt 出参）

namespace WellComposite
{
struct ComprehensiveWellData; // domain/wellcompositemodel.h（XML 出参）
}

namespace seismic {
class SeismicTaskService;
}

// services/ — 数据页预览的数据门面（W1 预览数据下沉）。
//
// 数据页预览标签（ui/datapreview）只做渲染、收输入、发意图；「解析文件、
// 算标定、解码测线、验 SHA、转 PDF」全部经本门面问答——视图不直接碰
// io/* 解析入口，也不写工程/文件（catalog 读走 catalog()，写操作只剩
// markDownstreamStale 这一处如实标过时）。
//
// 剖面异步语义与旧 UI 内实现逐字节一致：
//   · 地震剖面通过 Data_service 查询，按资产世代隔离后台结果；
//   · 每资产世代号——旧请求的结果在发射前就丢弃（UI 无需再判陈旧）；
//   · 新请求协作取消同资产仍在跑的任务；
//   · 外链入库 SHA-256 复验每资产每会话一次；失配 → 失败信号 + 下游
//     DERIVED 如实标过时（catalog 写、幂等，GUI 线程直调）；
//   · 无任务服务时剖面解码立即失败，不在界面线程执行。
// 工区模型库根目录（<project>/artifacts/metadata/area-model）。ui 层不得
// 直接 include io/areamodel.h（层白名单），统一经此转发（previewdoc_area.cpp）。
QString areaModelDirectory(const QString &projectDir);

// 工区三视图平面范围（米）——paleo::data::ProjectPlanarRange 的值形态镜像，
// 服务头不出闸到视图层。rect 无有效坐标时 valid=false。
struct AreaPlanarRange
{
    bool valid = false;
    double minX = 0, minY = 0, maxX = 0, maxY = 0;
    QString coordinateSystem, coordinateUnit;
};
struct AreaPlanarRanges
{
    AreaPlanarRange wells;    // 有井口坐标的井 → 最小外接矩形
    AreaPlanarRange seismic;  // 可换算地震体 → 并集矩形
    AreaPlanarRange merged;   // 工区范围 = 井 ∪ 地震；约定未确认/冲突时无效
    // 服务侧 status 原文（complete / partial / unavailable /
    // conventions-unconfirmed / conventions-mismatch），界面提示直显。
    QString status;
};

// 一条地震测线的时间剖面预览（列优先振幅：column * samples + sample）。
// 时间 = firstTimeMs + sample * sampleIntervalMs；缺道列是 NaN。
struct SurveyLinePreview
{
    bool ok = false;
    QString error;
    int columns = 0, samples = 0;
    double firstTimeMs = 0, sampleIntervalMs = 0;
    QVector<float> amplitudes;
    QString title;   // 如「INLINE 3200 时间剖面」
};

class PreviewDocService : public QObject
{
  Q_OBJECT
  public:
    explicit PreviewDocService(DataImportService *svc, QObject *parent = nullptr);    // out-of-line 析构：m_seismicTaskSvcOwned 是 incomplete-type unique_ptr。
    ~PreviewDocService() override;

    DataImportService *importService() const { return m_svc; }
    // catalog() 仍是壳唯一写实例（workflow/装配根使用）；视图读路径用
    // catalogQuery()——返回类型在编译期只保留 const 查询面（#977）。
    DataCatalog *catalog() const;
    CatalogQuery catalogQuery() const;
    QString absolutePathForVersion(const CatalogVersion &version) const;
    CatalogVersion versionForPreview(const QString &versionId) const;
    QString entityIdForAsset(const QString &assetId) const;
    QString entityIdForModelWell(qlonglong modelWellId) const;
    // ---- 壳只读出口（W2：主窗不再 include io/dataimportservice.h）----
    QString catalogOpenError() const;
    QStringList assetIds(const QString &type = QString()) const; // svc->assets
    QString assetSource(const QString &assetId) const;           // svc->assetSource
    // B2（wave/deepen-perf）：单文件导入门面——导入队列 runner 的生产绑定面
    //（视图层不直接 include io/dataimportservice.h）。语义直通
    // DataImportService::importFile：返回资产 id（空 = 失败 + *error）。
    QString importSingleFile(const QString &kind, const QString &sourcePath,
                             QString *error = nullptr);
    // 审计 02 M-8：单文件导入的 produce/commit 拆分面（导入队列 runner 用）。
    // prepare 在 GUI 线程调（拷 catalog staging 副本）；produce() 可在任意线程
    // 跑（只碰 staging，不碰活 catalog）；commit() 回 GUI 线程一处入库，返回
    // 资产 id（空 = 失败 + *error；提交期 catalog 已被别处改动 → 失败并提示
    // 重试，交队列 D8.2 自动重试）。服务未就绪 → nullptr。
    struct SingleFileImportJob
    {
      std::function<void()> produce;
      std::function<QString(QString *error)> commit;
    };
    std::shared_ptr<SingleFileImportJob> prepareSingleFileImport(const QString &kind,
                                                                 const QString &sourcePath);
    // 外链「重新定位文件」执行半边（datalist/标签共用口径）。
    QString relocateVersionSource(const QString &versionId, const QString &pickedPath,
                                  QString *error);

    // ---- 任务服务（D1 异步解码；空 = 同步旧路径）----
    void setTaskService(PaleoTaskService *svc);
    PaleoTaskService *taskService() const { return m_taskSvc; }
    // A-W1：注入组装根共享的地震服务（与PaleoTaskService 同源）。注入后
    // seismicTaskService() 返回共享实例，本门面不再自建地震缓存；未注入
    // 时保持原行为——首个地震消费者到来时懒建 256 MiB 私有实例（测试/
    // 小环境兜底，纯 LAS 门面不再白占缓存）。替换时旧私有实例须空闲，
    // 在途任务未清空前拒绝替换（qWarning，不悬空 worker）。
    void setSeismicTaskService(seismic::SeismicTaskService *shared);
    seismic::SeismicTaskService *seismicTaskService() const;
    // A-W6：退出排空前由宿主（AppContext::drainTasks）置位——此后所有
    // 生产性请求（剖面/LAS/金字塔/SHA 预取）拒绝启动并以真实原因回报，
    // 排空泵事件期间的迟到请求不得再提交 worker。幂等；不可逆。
    void quiesce();
    bool isQuiesced() const { return m_quiesced; }
    // A-W2：QObject* 消费者的稳定标签（结果信号尾参）。null → 0（匿名）。
    static quint64 consumerTag(const QObject *consumer)
    { return consumer ? quint64(reinterpret_cast<quintptr>(consumer)) : 0; }

    // ---- 工程参数门面（domain/arearules.h 的视图侧出口）----
    static QString targetHorizon();
    // Read-only RAW horizon preview: bin actual Z samples into a temporary
    // raster. Storage survives background work and the rendered layer.
    struct HorizonPreview {
      QString path, error, verticalLabel;
      int rows = 0, columns = 0, filled = 0, rejected = 0;
      double minimum = 0, maximum = 0;
      std::shared_ptr<QTemporaryDir> storage;
    };
    void requestHorizonPreview(const QString &source, QObject *receiver,
                              std::function<void(const HorizonPreview &)> ready);
    static int onnxGridRows();
    static int onnxGridCols();

    // ---- 文件解析门面（同步读；打不开文件 → false + errorString 原文）----
    // lasAt 是纯解析——静态出口（连井剖面等无门面实例的视图也走它）。
    static bool lasAt(const QString &absPath, QStringList *names,
                      QList<LasCurve> *curves, QString *error = nullptr);
    // header-only 快速解析（T1 LAS 解阻）：只读 ~V/~W/~C 到 ~A 段头为止——
    // 代价与头部行数成正比、与数据行数无关，GUI 线程取曲线名不再整文件
    // 解析。曲线名与 lasAt 产出的 names 逐项一致；~A 缺失不算失败
    // （sawAscii 如实报）。WRAP YES / 无 ~C 与 lasAt 同一拒绝语义。
    static bool lasHeaderAt(const QString &absPath, LasHeaderInfo *out,
                            QString *error = nullptr);
    bool wellLogHeaderAt(const QString &absPath, LasHeaderInfo *out,
                         QString *error = nullptr) const;
    static bool wellHeadsAt(const QString &absPath, QVector<WellHeadRecord> *out,
                            QString *error = nullptr);
    static bool wellTopsAt(const QString &absPath, QVector<WellTopRecord> *out,
                           QString *error = nullptr);
    // 综合井图的只读显示副本：优先原始 MD，否则按测斜／MD-TVD 对照换算。
    // 无换算资料时按直井等深展示并告警；不修改工程中的原始分层深度。
    void wellTopsForLog(const QString &wellId, QVector<WellTopRecord> *out,
                        QStringList *warnings = nullptr, QHash<QString, double> *bases = nullptr) const;
    static bool timeDepthAt(const QString &absPath, TimeDepthTable *out,
                            QString *error = nullptr);

    // ---- GeoJSON 门面（io/geojsonaffine 的视图侧出口）----
    static bool geoJsonBounds(const QString &absPath, double bounds[4],
                              QString *error = nullptr);
    // 读整份 GeoJSON（要素表预览的消费形态：属性键集合由视图自己归并）。
    static bool geoJsonDocumentAt(const QString &absPath, QJsonDocument *out,
                                  QString *error = nullptr);
    // F3（goal/perf-systematize 簇2）：属性面板统计出口——bounds + 要素计数
    // + 属性键集合，两遍流式增量扫描（io/streaming：无 DOM、不整读、内存
    // 平坦）。属性键为排序去重集合（确定性）。bounds 缺坐标只置
    // hasBounds=false 不算失败（与旧视图口径一致）。
    struct GeoJsonSummary
    {
        bool hasBounds = false;
        double bounds[4] = {0, 0, 0, 0}; // [minX, minY, maxX, maxY]
        qint64 featureCount = 0;
        QStringList propKeys; // 排序去重
    };
    static bool geoJsonSummaryAt(const QString &absPath, GeoJsonSummary *out,
                                 QString *error = nullptr);
    // 仿射预览：src 四角经 params（tx/ty/sx/sy/rotDeg）变换后的包围盒。
    static void affinePreviewBounds(const double src[4], const QVariantMap &params,
                                    double lo[2], double hi[2]);

    // ---- 单井综合柱状图 XML 门面（io/wellcompositexml 的视图侧出口）----
    static bool wellCompositeAt(const QString &absPath,
                                WellComposite::ComprehensiveWellData *out,
                                QString *error = nullptr);
    static bool wellCompositeForWell(const QString &areaPath, qlonglong wellId,
                                    WellComposite::ComprehensiveWellData *out,
                                    QString *error = nullptr);

    // ---- 外链 SHA-256 闸门（§3/B 包）----
    // I4（W7）：失配副作用策略是**每次请求的受信属性**（宿主/typed 导航
    // 传入，不是模型可设参数）：普通 UI 缺省 MarkDownstreamStale（失配时
    // 下游 DERIVED 如实标过时，既有行为）；Agent 只读导航传 ReportOnly
    //（仅回报失败，不写 Catalog）。
    enum class ShaGatePolicy { MarkDownstreamStale, ReportOnly };
    // 非托管版本带 sha256 时先验后发；会话内每 (asset,version,指纹) 只验
    // 一次（I4 起版本精确——旧版本/另一指纹的晚成功不得给新版本授予通过
    // 证明）；resetSha 供「重新定位文件」后重验。失配时按 policy 处理。
    bool verifyExternalSha(const QString &assetId, const CatalogVersion &version,
                           QString *error, ShaGatePolicy policy = ShaGatePolicy::MarkDownstreamStale) const;
    // 同一道闸门的后台版（镜像地震解码任务的 hash 路径）：整份哈希跑任务池
    // （字节进度/协作取消），结果回主线程再碰 catalog。短路口径与同步版一致
    //（托管/无指纹/本会话已验 → 立即 ok）；无任务服务时退回同步复验（测试/
    // 小夹具环境）。done 只在主线程调一次；receiver 销毁即取消在途校验
    //（大体积外链不白读），取消时不回调（页已关闭，无处回填）。
    void verifyExternalShaAsync(const QString &assetId, const CatalogVersion &version,
                                const QString &absPath, QObject *receiver,
                                std::function<void(bool, const QString &)> done,
                                ShaGatePolicy policy = ShaGatePolicy::MarkDownstreamStale);
    // 本会话是否已有该 (asset,version,指纹) 的通过证明（托管/无指纹 → true）。
    // typed 导航用它决定是否需要先复验再打开（I4）。
    bool externalShaVerified(const QString &assetId, const CatalogVersion &version) const;
    void resetSha(const QString &assetId);
    bool markDownstreamStale(const QString &versionId, const QString &reason,
                             QString *error);

    // ---- 外委工作簿预览（io/outsourceworkbook 的视图侧出口）----
    // 方向59 头文件卫生：WorkbookReadResult 是 io 类型不出闸——镜像为
    // 纯 Qt 结构，字段语义与 io/outsourceworkbook.h 一致。
    struct WorkbookSheetPreview
    {
        QString name;
        QStringList headers;         // 首个非空行（表头）
        QVector<QStringList> rows;   // 表头之后的数据行（每行长度可与 headers 不齐）
    };
    struct WorkbookPreview
    {
        bool ok = false;
        QString error;               // 文件级失败原因
        QString format;              // "spreadsheetml" | "xlsx" | "xml"
        QVector<WorkbookSheetPreview> sheets;
        QStringList issues;          // 文件级 issues
    };
    // Returns false only for sources outside an open Data_service area model.
    // Explicit model identity, independent of source existence and global aliases.
    static bool areaPreviewSource(const QString &project, qlonglong source,
        WorkbookPreview *table, WellComposite::ComprehensiveWellData *chart,
        bool *chartOk, QString *error, qlonglong modelWell = 0,
        const std::function<bool()> &cancelled = {}, const AreaWellChartQuery *query = nullptr);
    // 按数据基座井号读取井道图和该井的资料索引，不解析源文件。
    static bool areaPreviewWell(const QString &project, qlonglong wellId,
        WorkbookPreview *table, WellComposite::ComprehensiveWellData *chart,
        bool *chartOk, QString *error, const std::function<bool()> &cancelled = {},
        const AreaWellChartQuery *query = nullptr);
    static bool areaPreviewAt(const QString &path, WorkbookPreview *table,
        WellComposite::ComprehensiveWellData *chart, bool *chartOk, QString *error);
    static WorkbookPreview workbookPreviewAt(const QString &absPath);
    // SpreadsheetML sheets or a bounded path/value list for ordinary XML.
    static WorkbookPreview xmlDataListAt(const QString &absPath);

    // ---- 剖面标定快照（D61 标定井：分层点坐标→TD 表插值→初始测线）----
    // 一次算好 UI 需要的全部派生量；计算口径与旧 UI 内实现一致：
    // catalog 序第一口有目标层位分层的井；TD 表取该井已决主 time_depth；
    // 分层点 TVD 空退 MD；失败原因如实写 statusText，绝不造时间。
    struct TieMarker
    {
      bool haveTop = false;
      QString wellId;
      QString wellName;
      QString horizon;       // AreaRules::active().targetHorizon
      bool ok = false;       // 插值成功 → timeMs 有效
      double timeMs = 0.0;
      QString statusText;    // ok 为空；否则「无时深表/超出时深表/时深表无序」
      bool hasCoords = false;
      double x = 0.0;
      double y = 0.0;
      int initialInline = -1; // 标定井所在 inline（判不出 = -1，控件回 min）
    };
    TieMarker seismicTieMarker(const QString &assetId) const;

    // ---- 测线解码（见类注释的异步语义）----
    // SectionDoc 完整定义在 sectiondoc.h（方向 59 拆细头）——值成员需要
    // domain/sectiontrace.h，门面头不再出闸重头；信号/引用形参用本嵌套
    // 前向声明即可。要触碰成员的消费 TU include services/sectiondoc.h。
    struct SectionDoc;
    // 请求解码一条测线；同资产重复请求自动作废上一代。结果经信号回来
    // （无任务服务时立即失败，不在界面线程解码）。
    // A-W2：consumer 非空时该请求归属此消费者——世代号/在途取消按
    // 「consumer|assetId」隔离：两个视图同资产不同测线互不顶替，快速换线
    // 只作废本消费者旧代；consumer 析构自动取消其请求。空 consumer 保持
    // 兼容匿名口径（同资产所有匿名请求互相顶替）。
    void requestSection(const QString &assetId, const QString &versionId,
                        const QString &absPath, bool managed, const QString &sha256,
                        bool isInline, int lineNo, QObject *consumer = nullptr,
                        ShaGatePolicy policy = ShaGatePolicy::MarkDownstreamStale);
    // 标签关闭时释放该资产的索引缓存/世代号/进行中任务。带 consumer 只
    // 释放该消费者的请求；匿名（无 consumer）释放该资产全部消费者的世代
    //（兼容旧「资产标签关闭」语义）。
    void releaseSection(const QString &assetId, QObject *consumer = nullptr);

    // ---- 工区三视图范围 / 地震时间剖面（数据服务只读探测，见 previewdoc_area.cpp）----
    // 井/地震/合并平面范围（paleo::data::readProjectPlanarRange 的值形态镜像；
    // 服务头不出闸到视图层）。结果按 area-model 库 stamp 缓存——导入/编辑
    // 后首次请求重探，其后同步命中。done 在 GUI 线程回调（缓存命中时同步）。
    void requestProjectPlanarRange(std::function<void(const AreaPlanarRanges &)> done);
    // 读一条地震测线的时间剖面预览（readSeismicLine，不要求体坐标系已确认）。
    // modelVolumeId 是 area-model volumes.id；direction 是 "inline"/"crossline"；
    // 预算 maxColumns 列（服务侧再按振幅预算抽稀）。每次请求独立，无缓存。
    void requestSurveyLinePreview(long long modelVolumeId, const QString &direction, int lineNumber,
                                  std::function<void(const SurveyLinePreview &)> done);

    // ---- LAS 数据异步填充（T1：GUI 线程零同步整文件解析）----
    // requestLas 在任务池整份解析 LAS（协作取消 + 每 key 世代号防陈旧），
    // 结果经 lasReady 回 GUI。key 是调用方稳定的键（资产 id / 井 id）——
    // 同 key 新请求自动作废旧代，旧任务请求取消。无任务服务时立即失败，
    // 不在界面线程解析。GUI 消费路径建议
    // 先用 lasHeaderAt 铺曲线名，再 requestLas 补数据行。
    // siblingPaths 与 absPath 在同一次后台任务里解析数据体。某个兄弟文件
    // 解析失败则跳过该文件，不让本次请求失败。空列表 = 只解析 absPath。
    // A-W2：consumer 语义同 requestSection（per-consumer 世代号与析构取消；
    // 空 = 兼容匿名口径）。
    void requestLas(const QString &key, const QString &absPath,
                    const QStringList &siblingPaths = {}, QObject *consumer = nullptr);
    // 最近一次成功 requestLas 的兄弟文件（失败的不在表里）。当前文件仍由
    // lasReady 的 curves 交付。只在 lasReady 槽里读；releaseLas / 同 key
    // 新请求会清掉。
    QHash<QString, LasDoc> lasSiblingDocs(const QString &key) const;
    // 释放该 key 的世代号；进行中的解析请求取消——结果没人等了。
    // consumer 语义同 releaseSection。
    void releaseLas(const QString &key, QObject *consumer = nullptr);
    bool hasPendingLasResults() const { return m_lasDeliveryScheduled || !m_lasDeliveryQueue.isEmpty(); }
    // #154：工程切换前清空所有按 assetId 键控的会话缓存（SEG-Y 索引读者、
    // SHA 已验集、金字塔状态、LAS 兄弟文档）并取消在途解码/解析/预热任务。
    // assetId（ast-N）在不同工程间会重复——不清会把旧工程的读者/已验结论
    // 套到新工程同名资产上。世代号不清零而是逐键 +1：迟到的旧代结果与新
    // 工程的第一代请求不会撞号。
    void resetProjectState();

    // ---- B3（wave/deepen-perf）：栅格金字塔版本预热（quiet 异步）----
    // 对资产当前版本的栅格（受管 tif/png/jpg；horizon DERIVED tif 同口径）
    // 后台构建瓦片金字塔（Lazy→Eager 补齐）+ GDAL 外部 .ovr 概览——
    // 完成后 QGIS 渲染自动走概览，大图全图首渲不再整幅降采样重读。
    // 幂等：已就绪/在途/已失败（会话内）不重复；同一资产在途时新请求合并。
    // 无任务服务时立即失败（测试需注入同步执行器）。外链源不建 .ovr（不写用户目录
    // 外的边车），仅工程内瓦片缓存。
    void ensureRasterPyramidVersion(const QString &assetId);
    // 会话内是否已就绪（含同步路径）；视图可据此决定是否提示。
    bool rasterPyramidReady(const QString &assetId) const;

    // ---- D1.3 批量预取：后台低优先级把一批 LAS 解析进缓存 ----
    // 不发 lasReady（调用方按需再 requestLas 即命中缓存）；任务服务空时同步
    // 逐个装载（测试/小环境）。返回提交的任务数（0 = 无任务服务同步完成）。
    int prefetch(const QStringList &absPaths);

  signals:
    // A-W2：结果信号尾带 consumer 标签（PreviewDocService::consumerTag(consumer)；
    // 0 = 匿名/兼容请求）。旧连接（槽参数少于信号）自动忽略尾参，行为不变；
    // 显式消费者据此只认领自己的结果，共享门面下互不串收。
    // Same-generation amplitude, before the optional horizon query completes.
    void seismicSectionImageReady(const QString &assetId,
                                 const PreviewDocService::SectionDoc &doc,
                                 quint64 consumer = 0);
    // 解码成功（已判陈旧——到达的必然是最新一代）。
    void seismicSectionReady(const QString &assetId,
                             const PreviewDocService::SectionDoc &doc,
                             quint64 consumer = 0);
    // 解码失败（原因如实；SHA 失配的下游标过时已在服务内做完）。
    void seismicSectionFailed(const QString &assetId, const QString &reason,
                              quint64 consumer = 0);
    void seismicSectionCancelled(const QString &assetId, quint64 consumer = 0);
    // DataImportService 信号的壳侧转发（主窗只认门面）。
    void catalogOpenFailed(const QString &error);
    // catalog open() 经 .bak 回退恢复（T5）——「已从备份恢复，主文件损坏」
    // 的用户可见告警面；catalog 本身可用。
    void catalogRecoveredFromBackup(const QString &reason);
    void assetImported(const QString &kind, const QString &assetId,
                       const QString &layerId);
    // LAS 数据异步填充结果（requestLas；已判陈旧——到达的必然是最新一代）。
    // 尾参 consumer 标签语义同剖面族（A-W2）。
    void lasReady(const QString &key, const QStringList &names,
                  const QList<LasCurve> &curves, quint64 consumer = 0);
    void lasFailed(const QString &key, const QString &reason, quint64 consumer = 0);
    void lasCancelled(const QString &key, quint64 consumer = 0);
    // B3：栅格金字塔版本预热终态（ok = 瓦片 + 概览均就绪或无需建）。
    void rasterPyramidFinished(const QString &assetId, bool ok);

  private:
    void deliverNextLasResult();
    // A-W2：请求键 = consumer 指针 | 调用方键（assetId/LAS key）。匿名请求
    //（consumer=nullptr）沿用裸键——历史行为：同键请求互相顶替。指针仅在
    // 键内用作消费者身份，不解引用（析构由 QObject::destroyed→requestCancel
    // 覆盖；resetProjectState 逐键 +1 防跨工程撞号，同资产口径）。
    static QString consumerRequestKey(const QString &key, const QObject *consumer);
    DataImportService *m_svc = nullptr;
    PaleoTaskService *m_taskSvc = nullptr;
    // A-W1：共享实例优先（组装根注入，非拥有）；m_seismicTaskSvcOwned 是
    // 未注入时的懒建私有实例（测试/小环境）。
    seismic::SeismicTaskService *m_seismicTaskSvcShared = nullptr;
    mutable std::unique_ptr<seismic::SeismicTaskService> m_seismicTaskSvcOwned; // 懒建（const 读路径可首建，同 m_shaVerified 惯例）
    bool m_quiesced = false;
    // 析构守卫：~QObject 期间（成员已销毁）子对象/自身的 destroyed 信号
    // 仍可能触达本类回调——一律早退，不再碰任何成员。
    bool m_destructing = false;

    // 工区三视图范围缓存：stamp = area-model data.sqlite(+wal) 尺寸+mtime。
    // 同 stamp 命中缓存免重探（井位 SQL + 每体有界道头探测）。
    QString m_planarRangeStamp;
    AreaPlanarRanges m_planarRangeCache;
    int m_planarGeneration = 0;
    QPointer<PaleoTask> m_planarTask;

    // D1 异步解码：按资产（A-W2 起按 consumer|assetId）的世代号（陈旧结果
    // 发射前丢弃）与进行中任务指针（新解码请求取消旧任务）。
    QHash<QString, int> m_decodeSeq;
    QHash<QString, QPointer<PaleoTask>> m_decodeTask;
    // 「assetId|versionId|sha256」→ 本会话已过 SHA 复验（I4 起版本精确，
    // 不再用 asset 级布尔——同资产他版本/他指纹的晚成功不得放行本版本；
    // mutable：verifyExternalSha 是 const——会话级缓存不算对象逻辑状态，
    // seismicTieMarker 等 const 读路径可用）。
    mutable QHash<QString, bool> m_shaVerified;
    // 版本精确缓存键（managed/无指纹版本不会用到——闸门直接短路）。
    static QString shaVerifiedKey(const QString &assetId, const QString &versionId,
                                  const QString &sha256);
    // 移除该资产全部版本的已验结论（resetSha/releaseSection 的按资产收口）。
    void removeShaVerifiedForAsset(const QString &assetId);

    // T1 LAS 异步填充：按 key 的世代号（陈旧结果发射前丢弃）与进行中
    // 任务指针（新解码请求取消旧任务）——与 m_decodeSeq/m_decodeTask 同一模式。
    QHash<QString, int> m_lasSeq;
    QHash<QString, QPointer<PaleoTask>> m_lasTask;
    QHash<QString, QHash<QString, LasDoc>> m_lasSiblings;
    QQueue<std::function<void()>> m_lasDeliveryQueue;
    bool m_lasDeliveryScheduled = false;

    // B3 栅格金字塔预热：按资产的会话状态（Ready/Failed 不重复）与在途
    // 任务指针（同资产新请求合并——在途即视为已受理）。
    enum class PyramidState { None, InFlight, Ready, Failed };
    QHash<QString, int> m_pyramidState;
    QHash<QString, QPointer<PaleoTask>> m_pyramidTask;
    // 切工程时递增：迟到的金字塔回调不得改写新工程同 assetId 的状态。
    quint64 m_pyramidGeneration = 0;
};
// SectionDoc 的 Q_DECLARE_METATYPE 随完整定义移至 sectiondoc.h（方向 59）。

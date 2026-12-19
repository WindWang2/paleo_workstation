// 层：数据
#pragma once
#include "domain/paleoexport.h"
#include "../metadata/layermanifest.h"
#include <QObject>
#include <QHash>
#include <QString>
#include <QVector>
#include <memory>
#include <optional>
#include <functional>
namespace paleo::document {struct InterpretationContext;struct InterpretationReadPlan;struct RelationInput;struct RelationResolveRequest;}

#include "../catalog/entityview.h"
#include "../domain/deviationsurvey.h"

class LayerManifest;
struct WellParseReport;

// services/ — ProjectDataFacade: the READ side of the project_area data
// foundation for the mapping pipeline (docs/PROJECT_AREA_PLAN.md §3, 阶段C)。
// Everything the mapping chain needs from the catalog flows through these four
// queries; nothing in the mapping chain parses entity files itself.
//
// Sources
//   · DataCatalog (src/catalog) — catalog.json 的权威读写面，位于
//     <projectDir>/artifacts/metadata/catalog.json。实体（井：surface_x/y +
//     coordinate_status）、显式关联（role、primary、unresolved）、资产与
//     不可变版本（受管相对路径 {stage}/{asset_id}/{version_id}/{filename}）。
//   · 井文件解析（src/io/wellfileparsers）— tops/时深按 SMI 列契约解析，
//     -99999 视为空；这里不另写解析。
//   · LayerManifest — 声明的地图结果图层（§37）。层位 DERIVED 时间栅格
//     （D61 411×641）登记于此；horizonRasterDecl() 解析声明并直接从文件
//     （GDAL）读网格几何。
//
// 接口契约（两包接缝，主版本 wave/mapping-pipeline）：
//   wells()          → type=="well" 实体（surface 坐标 + coordinate_status）
//   topsFor(id)      → 该井主 tops 版本文件里的分层（WellTop.horizon=层名）
//   tdTableFor(id)   → 该井主 time_depth 版本文件（文件顺序，不排序）
//   horizonRasterDecl(h) → LayerManifest raster 声明（优先精确 id
//     "horizon.<h>"，再退 "horizon." 前缀，最后任何绑到该层位的 raster）
struct ProjectWell
{
  QString id;                 // stable entity id, e.g. "well-1"
  QString name;               // display name, e.g. "A1"
  double surfaceX = 0.0;      // local meter grid (原始坐标；untransformed 时一直用它)
  double surfaceY = 0.0;
  double kb = 0.0;            // 补心海拔 m（海平面以上为正；缺数据 = NaN，经 CatalogEntity::kbValue()，#890）
  QString coordinateStatus;   // ok | untransformed | invalid | missing
  QString coordinateSystem, coordinateUnit; // Source coordinates, never inferred from project CRS.
};

// 图片道数据锚（core/lab_analysis 角色井附件图片）：深度锚来自导入侧
// version.extra["depthMd"]（<井名>,<深度>m 文件名惯例）。无深度锚的图片
// 不收录——不猜（薄片照片深度在文件名无单位，留待深度来源定了再收）。
struct WellImageAnchor
{
  QString assetId;
  QString path;      // 绝对路径（受管相对路径解析 / 外链原路径）
  double depthMd = 0.0;
  QString caption;   // 文件名（道内标注）
};

struct WellTop
{
  QString horizon;            // boundary name as picked, e.g. "D61"
  double md = qQNaN();        // measured depth, meters (NaN = -99999/缺列)
  double tvd = qQNaN();       // true vertical depth, meters
  double x = qQNaN();         // 分层点 X/Y（tops 文件 X/Y 列；NaN = 无坐标）
  double y = qQNaN();
};

struct TdSample
{
  double timeMs = 0.0;        // two-way time, milliseconds
  double tvd = qQNaN();       // true vertical depth, meters (NaN = -99999/缺列)
  double md = qQNaN();        // measured depth, meters (NaN = -99999/缺列)
  QString timeReference;     // confirmed datum from data service; empty for legacy unknowns
  double x = qQNaN(), y = qQNaN(), z = qQNaN(); // source Z retained; XY normalized to positionCrs
  QString positionCrs, positionSource, positionError;
  qlonglong timeDepthId = 0;
};

struct HorizonRasterInfo
{
  bool valid = false;
  QString layerId;            // manifest layer id, e.g. "horizon.D61.derived"
  QString path;               // raster file on disk
  int rows = 0, cols = 0;
  double cellSize = 0.0;      // grid cell size, meters (survey bin size)
  double xmin = 0.0, xmax = 0.0, ymin = 0.0, ymax = 0.0;
  int inlineMin = -1, inlineMax = -1; // PALEO_INLINE_MIN/MAX metadata, -1 unknown
};

class PALEO_DOMAIN_SERVICES_EXPORT ProjectDataFacade : public QObject
{
  Q_OBJECT
  public:
    QVariantList importedWellFactors(const QString &horizon, QString *error = nullptr) const;
    explicit ProjectDataFacade(QObject *parent = nullptr);
    ~ProjectDataFacade() override;

    // 打开 <projectDir>/artifacts/metadata/catalog.json（数据底座的产物）。
    // False（lastError 置位）当目录里没有 catalog；查询随后返回空。
    bool setProjectDir(const QString &projectDir);

    // 直接绑定 catalog（测试/注入用；不接管所有权）。projectDir 用于解析
    // 受管相对路径；留空则从 catalogPath() 推导。
    void setCatalog(DataCatalog *catalog, const QString &projectDir = QString());

    // LayerManifest supplies horizon raster declarations; not owned.
    void setManifest(LayerManifest *manifest);

    QVector<ProjectWell> wells() const;
    QVector<WellTop> topsFor(const QString &wellId) const;      // empty when unlinked
    // 文件级解析诊断（筛井前）；保留旧入口，报告每次复位。
    QVector<WellTop> topsFor(const QString &wellId, WellParseReport *report) const;
    // 编图层序那一套分层。一口井挂多份 tops 时，取含编图层名
    // （C3/C6/D53/D61…）最多的文件，不用只含 C7/Y 的主分层。
    // 没有任何编图层名时回落主 tops。
    QVector<WellTop> topsForMapping(const QString &wellId) const;
    // #826：error 非空时写明「工区模型存在但分层读取失败」。该情形返回空且
    // 不回退更早修订/旧 tops 文件——与「模型里没有这口井的分层」区分开，
    // 调用方必须把 error 报出去。
    QVector<WellTop> topsForMapping(const QString &wellId, QString *error) const;
    QHash<QString,QVector<WellTop>> pinnedMappingTops(const paleo::document::InterpretationContext &context,
        const QStringList &horizons,QString *error,const std::function<bool()> &cancelled={}) const;
    // topsForMapping 实际读的资产；回落主 tops 时也是那个资产。无分层则空。
    QString mappingTopsAssetId(const QString &wellId) const;
    // 指定 tops 资产的分层（连井剖面「分层来源」切换）：assetId 空 = 主 tops
    // 链接（与 topsFor 同口径）；非空时要求该井确有指向此资产的 tops 链接
    //（非 unresolved）——无链接/资产无版本 → 空，不跨井偷读别的资产。
    QVector<WellTop> topsForAsset(const QString &wellId, const QString &assetId,
                                  WellParseReport *report = nullptr) const;
    QVector<TdSample> tdTableFor(const QString &wellId) const;  // empty when unlinked — callers must not fabricate times
    QVector<TdSample> tdTableForSelection(const QString &wellId,const paleo::document::RelationInput &input,
                                        const std::function<bool()> &cancelled={}) const;
    // A request comes from DocumentSession's explicit context/primary choice.
    // Verify its persisted binding and read only that exact object revision.
    QVector<TdSample> tdTableFor(const paleo::document::RelationResolveRequest &request,
        const std::function<bool()> &cancelled={}) const;
    // 人工确认该井主时深来源的时间口径（单位 ms/s、单双程 TWT/OWT、时间基准、
    // negateTimes=原文件按海拔带符号需取反），经工区数据服务落库——作用于该
    // 来源的全部时深关系（一份导出一份口径），原始点值不动。服务侧契约见
    // DataService::confirmTimeDepthSemantics；井未挂时深/来源未进模型 → false
    // + error 如实说明。UI 接线随后续提交（井震标定入口）。
    bool confirmTimeDepthSemantics(const QString &wellId, const QString &timeUnit,
                                   const QString &timeType,
                                   const QString &timeReference, bool negateTimes,
                                   QString *error = nullptr);
    // 图片道锚（core/lab_analysis 角色井附件图片，多成员全量——与 tops 的
    // primary 语义不同：一口井的岩心照片每张都是道内容）。按 depthMd 升序；
    // 无深度锚/链接未决不收。综合柱状图图片道与连井剖面图片道共用此查询。
    QVector<WellImageAnchor> imagesFor(const QString &wellId) const;
    // 主 trajectory 链接（primary、非 unresolved）的测斜站表 → 三维轨迹。
    // 三态（方向 69）：有效站表 → survey；无资料 → nullopt（不等于直井，
    // 沿井时深 XYZ 可另行提供轨迹）；文件不可读/站表
    // 无效 → nullopt + 记因。error 出参按本次调用写明（无链接 = 空串；
    // 坏文件/坏表 = 具体原因）——不依赖 lastError 跨调用残留。失败原因
    // 同样记 lastError。
    std::optional<paleo::WellDeviationSurvey> trajectoryFor(
        const QString &wellId, QString *error = nullptr) const;
    HorizonRasterInfo horizonRasterDecl(const QString &horizon) const;

    QString lastError() const { return m_lastError; }
    std::shared_ptr<DataCatalog> catalogSnapshot() const;
    QString projectDirectory() const { return projectDir(); }
    void setDeclarationSnapshot(const QVector<LayerDeclaration> &declarations);
    using InterpretationPlan=std::shared_ptr<const paleo::document::InterpretationReadPlan>;
    void setInterpretationPlanProvider(std::function<InterpretationPlan()> provider);
    InterpretationPlan interpretationPlan() const;

    // EntityView 查询面直通（data/entity-view）：注册表全角色槽 + primary/成员/
    // 未决分桶 + 下游产物 + 悬空源诊断——DataPage 与派生链消费的稳定出口。
    // catalog 未开/实体未知 → 如实空视图（entity.id 为空），不编造槽位。
    EntityView entityView(const QString &entityId) const;
    // 版本下游闭包（parentVersionIds 反查 BFS）：重派生影响面评估用。
    QVector<CatalogVersion> downstreamClosureOf(const QString &versionId) const;

  private:
    // 关联资产最新版本的绝对路径：assetId 空 = 主关联（primary）；非空 =
    // 该井指向此资产的同角色链接（非 unresolved）。空 = 无该关联。
    QString assetFilePathFor(const QString &wellId, const QString &role,
                             const QString &assetId = QString()) const;
    // tops 文件 → 该井行（井名规范化匹配）；解析诊断记 report。
    QVector<WellTop> topsFromFile(const QString &path, const QString &wellId,
                                  WellParseReport *report) const;
    QString projectDir() const;

    DataCatalog *m_catalog = nullptr;   // setProjectDir 时为自有子对象
    bool m_ownsCatalog = false;
    QString m_projectDirOverride;
    LayerManifest *m_manifest = nullptr;
    std::optional<QVector<LayerDeclaration>> m_declarationSnapshot;
    std::function<InterpretationPlan()> m_interpretationPlan;
    mutable QString m_lastError; // const readers may record lookup failures
};

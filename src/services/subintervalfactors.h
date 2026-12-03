// 层：数据
#pragma once
#include "domain/subintervalfacies.h"
#include "domain/stratigraphicunit.h"
#include "domain/wellsection.h"
#include "paleo_data/seismic.h"
#include "paleo_data/stratigraphic_framework.h"

#include <QString>
#include <QVariantMap>
#include <vector>
#include <QVector>
#include <functional>
#include <optional>

namespace paleo::data
{
class DataService;
}
namespace paleo::domain
{
class LithoLexicon;
}

// services/ — 子层段砂地比/井相/地震相成果：取数、分类、写入 Data Service、编图证据行。
namespace paleo::strat
{

// 稳定井键：UTF-8 FNV-1a 64 位（跨运行稳定；供 DS wellId 与证据行对齐）。
qlonglong stableWellKey( const QString &entityId );

// 自井段岩性在 [top,bottom] 内累计砂厚（m）。无有效段 → nullopt。
// sandIn：优先 lexicon.isSand(litho)，否则名称含「砂」/Sand。
std::optional<double> sandThicknessInRange( const QVector<wellsection::LithoSegment> &segments, double topMd,
                                            double bottomMd, const paleo::domain::LithoLexicon *lexicon );

// 在已提交方案上解析井 × 子层段深度窗并合成砂地比；失败时 metrics.ok=false。
SandRatioMetrics sandRatioForWellSubInterval( const paleo::data::StratigraphicScheme &scheme,
                                              const QString &subIntervalId, qlonglong wellId,
                                              const QVector<wellsection::LithoSegment> &segments,
                                              const paleo::domain::LithoLexicon *lexicon = nullptr,
                                              const SandRatioBins &bins = {} );

// 无已提交方案时：由父单元顶底 + 子层段序号（1..4）等比窗合成砂地比（provisional）。
SandRatioMetrics sandRatioForProvisionalSub( double parentTopMd, double parentBottomMd, int subIndex1to4,
                                             const QVector<wellsection::LithoSegment> &segments,
                                             const paleo::domain::LithoLexicon *lexicon = nullptr,
                                             const SandRatioBins &bins = {} );

struct BindResult
{
  bool ok = false;
  QString error;
  paleo::data::SubIntervalResultBinding stored;
  QVariantMap evidenceRow;
};

// 将砂地比单因素绑定写入 Data Service（kind=single_factor）。
BindResult bindSandRatioFactor( paleo::data::DataService &ds, const UnitSelection &sel, qlonglong wellId,
                                const SandRatioMetrics &metrics, const QString &assetRef = {},const QVariantMap &acquisition = {} );

// 将井相分类绑定写入 DS（kind=well_facies）；detail 含砂地比与分类码。
BindResult bindWellFaciesFromSandRatio( paleo::data::DataService &ds, const UnitSelection &sel, qlonglong wellId,
                                        const SandRatioMetrics &metrics, const QString &assetRef = {},const QVariantMap &acquisition = {} );

// 地震相绑定：scope=slice|interval；interval 必须带 coverage/strategy，禁止切片冒充整段。
BindResult bindSeismicFaciesResult( paleo::data::DataService &ds, const UnitSelection &sel,
                                    SeismicFaciesScope scope, int classCode, double coverage,
                                    const QString &strategyId, const QString &assetRef,
                                    const QString &status = QStringLiteral( "current" ) );

// 已知砂地比 + 深度窗 → 指标（砂厚 = ratio × 层厚）。
SandRatioMetrics metricsFromKnownRatio( double topMd, double bottomMd, double sandRatio,
                                        const SandRatioBins &bins = {} );

struct AutoBindReport
{
  bool attempted = false;
  int boundWells = 0;
  int skipped = 0;
  QString message;
};

// 单因素提取收口：当 UnitSelection 有效且工程有 area-model 时，对 contributing
// 井行自动 bindSandRatioFactor + bindWellFaciesFromSandRatio。
// 深度窗优先行内 windowTopMd/windowBottomMd；否则用 parentTop/Bottom+subIndex 等比窗。
// DS 不可用或选择无效 → attempted=false，不抛错（提取本身已成功）。
AutoBindReport autoBindSandRatioExtraction( const QString &projectDir, const UnitSelection &sel,
                                            const QVariantList &rows, const QString &assetRef,
                                            double parentTopMd = 0, double parentBottomMd = 0 );

// 切片投票 → 层段综合并写入 DS（先可写若干 slice 绑定，再写 interval）。
// Slice 与 Interval 分列；Interval 强制 weighted_mode + coverage。
struct SeismicPublishReport
{
  bool ok = false;
  QString error;
  BindResult intervalBind;
  QVector<BindResult> sliceBinds;
  SeismicIntervalAggregate aggregate;
};

SeismicPublishReport publishSeismicSliceAggregate( paleo::data::DataService &ds, const UnitSelection &sel,
                                                   const QVector<SeismicSliceVote> &votes,
                                                   const QString &intervalAssetRef,
                                                   double minCoverage = 0.5,
                                                   bool alsoBindSlices = false,
                                                   const QString &sliceAssetPrefix = {} );

// 打开工程 area-model 的 Data Service（供视图层绑定，避免 ui→io）。
// 无 data.sqlite / 打开失败 → false，error 可读中文原因。
// openProjectDataService 是可写入口（会走 schema 升级）。查询请用
// openProjectDataServiceReadOnly 或 list/load*FromDir。
bool openProjectDataService( const QString &projectDir, paleo::data::DataService &ds, QString *error = nullptr );
bool openProjectDataServiceReadOnly( const QString &projectDir, paleo::data::DataService &ds, QString *error = nullptr );

// 自 DS bindings 拉编图证据行（按 kind 过滤）；稳定 ID，不匹配 horizon 名。
QVariantList evidenceRowsFromBindings( const std::vector<paleo::data::SubIntervalResultBinding> &bindings,
                                       const QStringList &kinds = {} );

// 方案 / 修订目录（只读；供选择器写入 UnitSelection.schemeId/revision）。
struct SchemeChoice
{
  QString id;
  QString name;
  QString headRevision;
};
struct SchemeRevisionChoice
{
  QString revision;
  QString parentRevision;
  QString created;
  QString author;
  QString note;
};

struct SchemeSelectorChoices
{
  QVector<SchemeChoice> schemes;
  QVector<SchemeRevisionChoice> revisions;
};

QVector<SchemeChoice> listProjectSchemes( paleo::data::DataService &ds, QString *error = nullptr );
QVector<SchemeRevisionChoice> listProjectSchemeRevisions( paleo::data::DataService &ds, const QString &schemeId,
                                                          QString *error = nullptr );
bool loadProjectScheme( paleo::data::DataService &ds, const QString &schemeId, const QString &revision,
                        paleo::data::StratigraphicScheme &out, QString *error = nullptr );

// 只读打开工程 DS 后读取方案（#971：不升级 schema、不建默认框架）。
// 可选拉全方案 bindings（展开红绿灯用）。
// schemeId/revision 空 → 取第一个方案的头修订。无方案 → false。
bool loadProjectSchemeFromDir( const QString &projectDir, const QString &schemeId, const QString &revision,
                               paleo::data::StratigraphicScheme &out,
                               std::vector<paleo::data::SubIntervalResultBinding> *bindings = nullptr,
                               QString *error = nullptr );


// Return the chooser lists using the same open model as the selected scheme.
bool loadProjectSchemeFromDir( const QString &projectDir, const QString &schemeId, const QString &revision,
                               paleo::data::StratigraphicScheme &out,
                               std::vector<paleo::data::SubIntervalResultBinding> *bindings,
                               QString *error, SchemeSelectorChoices *choices );

bool listProjectSchemesFromDir( const QString &projectDir, QVector<SchemeChoice> &out, QString *error = nullptr );
bool listProjectSchemeRevisionsFromDir( const QString &projectDir, const QString &schemeId,
                                        QVector<SchemeRevisionChoice> &out, QString *error = nullptr );

// 方案/修订下拉：关键字过滤 + 分页（超多修订时不全量塞进 popup）。
inline constexpr int kSchemeRevisionPageSize = 40;
struct LabeledIdChoice
{
  QString label;
  QString id;
};
struct PagedLabeledChoices
{
  QVector<LabeledIdChoice> items;
  int filteredTotal = 0;
  int pageIndex = 0; // 0-based，已夹紧
  int pageCount = 0;
  int pageSize = kSchemeRevisionPageSize;
};
// filter 空 = 不过滤；MatchContains、大小写不敏感。page 越界夹到末页。
PagedLabeledChoices pageLabeledChoices( const QVector<LabeledIdChoice> &all, const QString &filter, int page,
                                        int pageSize = kSchemeRevisionPageSize );

// 按 UnitSelection（四等分小层 S1..S4 或父层位）从工程 DataService 读取逐道变时窗/变深窗地震数据。
bool queryProjectSeismicHorizonWindow( const QString &projectDir, const UnitSelection &sel,
                                       paleo::data::SeismicHorizonWindowQuery query,
                                       paleo::data::SeismicHorizonWindowResult &out,
                                       QString *error = nullptr,
                                       const std::function<bool()> &cancelled = {} );

// 列出工程中可用于单井相预测的地层道（含 '地震小层'、'地震层位' 及其他地质分层道 '组'、'段'）。
bool listProjectStratigraphicTracks( const QString &projectDir,
                                     std::vector<paleo::data::StratigraphicTrackDescriptor> &out,
                                     QString *error = nullptr );

// 按地层/四等分小层从工程 DataService 提取单井或多井测井曲线与辅助层段道切片。
bool queryProjectWellLogsByStratigraphy( const QString &projectDir,
                                         const paleo::data::WellIntervalLogQuery &query,
                                         std::vector<paleo::data::WellStratigraphicLogSlice> &out,
                                         QString *error = nullptr );

} // namespace paleo::strat

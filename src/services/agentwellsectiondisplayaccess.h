// 层：数据
#pragma once
#include <QJsonArray>
#include <QJsonObject>
#include <QString>

// services/agentwellsectiondisplayaccess.h — M2：已加载连井图件显示与结构化检查
// 原子的宿主访问接口（纯 Qt 契约，header-only）。
//
// 接口只带纯 Qt 类型，供功能层（workflow/agentwellsectiondisplay 编排、
// aichattoolrunner 分支）与视图层（ui/agentwellsectiondisplayadapter 实现）三方
// 共同消费/实现——落数据层避免功能层反向 include 视图（层契约：workflow/ai
// 不得出现 QtWidgets、不得 include ui/）。组装根把实现注入编排器。
//
// 语义边界（任务书 M2）：
//   · list / get / inspect 恒 Read（只读观察已加载主连井图件；不打开/创建图件、
//     不选井、不触发 workflow/图片解码/地震读取、不写 Catalog/工程库/QSettings）；
//   · set_layout / set_tracks / set_datum / set_window / clear_overrides 恒
//     Read|Presentation（临时显示调整与覆盖清理，仍受宿主 Presentation 写门约束）；
//   · view_ref/content_ref/frame_ref/state_token 及 well/track/curve/top/datum/gap
//     句柄都是宿主在特定文档、视图实例、内容代次与显示修订内签发的临时引用，
//     不是持久科学输入或地层归属证明；
//   · 所有修改先全量校验再一次提交并从原生场景/版头/RenderState 回读实际值。

namespace paleo::agent::wellsectiondisplay {

// 结果契约版本（回执 contract 字段；语义变更时新增版本）。单一权威在本头。
inline constexpr auto kContract = "paleo.wellsection-display.v1";

inline constexpr auto kViewListTool = "paleo.section_view_list";
inline constexpr auto kViewGetTool = "paleo.section_view_get";
inline constexpr auto kViewInspectTool = "paleo.section_view_inspect";
inline constexpr auto kSetLayoutTool = "paleo.section_view_set_layout";
inline constexpr auto kSetTracksTool = "paleo.section_view_set_tracks";
inline constexpr auto kSetDatumTool = "paleo.section_view_set_datum";
inline constexpr auto kSetWindowTool = "paleo.section_view_set_window";
inline constexpr auto kClearOverridesTool = "paleo.section_view_clear_overrides";

// ---- 限额（严格外部档、readiness 与执行面共用单一来源）----
inline constexpr int kHandleHexLength = 24;       // 句柄随机段（小写 hex）
inline constexpr int kStateTokenHexLength = 32;   // 显示修订条件令牌长度
inline constexpr int kMaxViews = 16;              // 单宿主登记的主连井实例上限
inline constexpr int kMaxPageSize = 32;           // section_view_list 每页视图数上限
inline constexpr int kDefaultPageSize = 16;
inline constexpr int kMaxGetCandidatesPageSize = 32;
inline constexpr int kDefaultGetCandidatesPageSize = 16;
inline constexpr int kMaxInspectPageSize = 64;    // inspect 每页条目上限
inline constexpr int kDefaultInspectPageSize = 32;
inline constexpr int kMaxInspectScanBudget = 4096; // 单次 inspect 扫描顶/连线候选上限
inline constexpr int kMaxWells = 64;              // 一次图件检查/变更准入井数上限
inline constexpr int kMaxTracks = 32;             // 一次图件准入轨道数上限
inline constexpr int kMaxCurveBindings = 96;      // 一次图件准入曲线显示绑定上限
inline constexpr int kMaxTrackPatches = 32;       // set_tracks 单次轨道 patch 条数上限
inline constexpr int kMaxCurvesPerTrack = 3;      // 原生 TrackSpec 曲线槽上限
inline constexpr int kMaxClearGroups = 6;         // clear_overrides groups 数组上限
inline constexpr int kMaxTextLength = 200;        // 回执里名称/明文字段截断上限
inline constexpr int kMaxWarnings = 8;            // 回执里 warnings 条数上限
inline constexpr int kMaxCursorLength = 160;

// ---- 首版外部范围（与原生真实范围一致；越界在外部拒绝，不依赖静默 clamp）----
inline constexpr int kMinTrackWidth = 24;
inline constexpr int kMaxTrackWidth = 200;
inline constexpr double kMinGapPx = 48.0;
inline constexpr double kMinGapPxSeismic = 140.0;
inline constexpr double kMaxGapPx = 600.0;
inline constexpr double kMinCustomPxPerMeter = 0.02;
inline constexpr double kMaxCustomPxPerMeter = 40.0;
inline constexpr double kMaxDisplayDepthAbs = 1000000.0;
inline constexpr double kMinWindowSpanM = 0.1;

// ---- 计算与绘制工作量准入上限（提交前估算；超限零变更拒绝）----
inline constexpr qint64 kMaxTotalCurveSamples = 2000000;          // 2M 样点
inline constexpr qint64 kMaxEstimatedRebuildBytes = 128ll * 1024 * 1024; // 128 MiB

// 宿主注入的主连井图件访问（生产实现 ui/agentwellsectiondisplayadapter；
// 编排经 workflow/agentwellsectiondisplay，组装根安装）。所有方法只在 GUI 线程调用。
// 返回值均为完整回执对象：含 ok 与 contract；失败带稳定机器码 code。
class Access {
public:
  virtual ~Access() = default;
  // provider 可用性：空串 = 可用；非空 = 机器可读原因。readiness 广播与
  // 直接调用共用同一来源。
  virtual QString unavailabilityReason(const QString &name) const = 0;

  virtual QJsonObject list(const QJsonObject &request) = 0;
  virtual QJsonObject get(const QString &viewRef, const QJsonObject &pageArgs) = 0;
  virtual QJsonObject inspect(const QString &viewRef, const QString &contentRef,
                              const QString &stateToken, const QJsonObject &request) = 0;
  virtual QJsonObject setLayout(const QString &viewRef, const QString &contentRef,
                                const QString &stateToken, const QJsonObject &patch) = 0;
  virtual QJsonObject setTracks(const QString &viewRef, const QString &contentRef,
                                const QString &stateToken, const QJsonObject &request) = 0;
  virtual QJsonObject setDatum(const QString &viewRef, const QString &contentRef,
                               const QString &stateToken, const QJsonObject &request) = 0;
  virtual QJsonObject setWindow(const QString &viewRef, const QString &contentRef,
                                const QString &stateToken, const QJsonObject &request) = 0;
  virtual QJsonObject clearOverrides(const QString &viewRef, const QString &contentRef,
                                     const QString &stateToken, const QJsonObject &request) = 0;
  virtual void cancelPending() {}
};

} // namespace paleo::agent::wellsectiondisplay

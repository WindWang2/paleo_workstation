// 层：数据
#pragma once
#include <QJsonArray>
#include <QJsonObject>
#include <QString>
#include <functional>

// services/agentwelldisplayaccess.h — K2：原生单井曲线视图显示原子的宿主访问
// 接口（纯 Qt 契约，header-only）。
//
// 接口只带纯 Qt 类型，供功能层（workflow/agentwelldisplay 编排、
// aichattoolrunner 分支）与视图层（ui/agentwelldisplayadapter 实现）三方共同
// 消费/实现——落数据层避免功能层反向 include 视图（层契约：workflow/ai 不得
// 出现 QtWidgets、不得 include ui/）。组装根把实现注入编排器。
//
// 语义边界（任务书 K2）：
//   · list/get/open 恒 Read（观察与原生视图导航；不写 Catalog、不保存工程）；
//   · set_*/clear_overrides 恒 Read|Presentation（临时显示变更，仍受宿主
//     Presentation 写门约束——只读/无身份/恢复态工程如实拒绝，不放宽全局规则）；
//   · view_ref/track_ref/curve_ref 是宿主在特定文档、视图实例与加载代次内签发
//     的临时定位符，不是持久业务身份；关闭重开、切版本、重建即失效；
//   · 所有修改先全量校验再应用，state_token 与当前显示代次不符即零副作用拒绝。

namespace paleo::agent::welldisplay {

// 结果契约版本（回执 contract 字段；语义变更时新增版本）。单一权威在本头。
inline constexpr auto kContract = "paleo.well-display.v1";

inline constexpr auto kViewListTool = "paleo.well_view_list";
inline constexpr auto kViewGetTool = "paleo.well_view_get";
inline constexpr auto kOpenCurveViewTool = "paleo.open_curve_view";
inline constexpr auto kSetTracksTool = "paleo.well_view_set_tracks";
inline constexpr auto kSetCurveDisplayTool = "paleo.well_view_set_curve_display";
inline constexpr auto kSetDepthViewTool = "paleo.well_view_set_depth_view";
inline constexpr auto kClearOverridesTool = "paleo.well_view_clear_overrides";

// ---- 限额（严格外部档、readiness 与执行面共用单一来源）----
inline constexpr int kMaxIdLength = 128;      // asset_id/version_id/well_id 单个字符上限
inline constexpr int kMaxPageSize = 32;       // well_view_list 每页视图数上限
inline constexpr int kDefaultPageSize = 16;
inline constexpr int kMaxPatches = 32;        // well_view_set_tracks 单次 patch 条数上限
inline constexpr int kMaxViews = 64;          // 单宿主登记的曲线视图上限
inline constexpr int kMaxTracksPerView = 64;  // get 返回的轨道条目上限
inline constexpr int kMaxCurvesPerTrack = 16; // get 每条轨道返回的曲线上限
inline constexpr int kMaxCurvesPerView = 128; // get 单个视图返回的曲线总上限
inline constexpr int kMaxTextLength = 200;    // 回执里名称/明文字段的字符截断上限
inline constexpr int kMaxWarnings = 8;        // 回执里 warnings 条数上限
inline constexpr int kMaxCursorLength = 160;
inline constexpr int kHandleHexLength = 24;   // 句柄随机段（小写 hex）
inline constexpr int kStateTokenHexLength = 32;
inline constexpr double kMinTrackWidth = 40.0;
inline constexpr double kMaxTrackWidth = 2000.0;
inline constexpr int kMinGridDensity = 0;
inline constexpr int kMaxGridDensity = 3;
inline constexpr double kMinLineWidth = 0.5;
inline constexpr double kMaxLineWidth = 5.0;
inline constexpr int kMaxOrderValue = 1000000000;
// open_curve_view 的有限截止：真实异步装配（LAS 解析/模型读取）未在该期限内
// 就绪即报 open_timeout；页面可能仍在后台完成，那是用户可见事实而非工具终态。
inline constexpr int kOpenDeadlineMs = 60000;

// 宿主注入的视图显示访问（生产实现 ui/agentwelldisplayadapter；编排经
// workflow/agentwelldisplay，组装根安装）。所有方法只在 GUI 线程调用。
// 返回值均为完整回执对象：含 ok 与 contract；失败带稳定机器码 code。
class Access
{
public:
  virtual ~Access() = default;
  // provider/工程可用性：空串 = 可用；非空 = 机器可读原因。readiness 广播与
  // 直接调用共用同一来源。catalogRequired 置真表示该工具还需要打开的工程目录。
  virtual QString unavailabilityReason(const QString &name,
                                       bool *catalogRequired = nullptr) const = 0;
  // 异步打开的终态回调：恰好在 GUI 线程回调一次（同步可判的拒绝也经 done）。
  using Completion = std::function<void(const QJsonObject &)>;
  // request = {page_size?, cursor?}（已过严格校验）。不打开、不聚焦任何页面。
  virtual QJsonObject list(const QJsonObject &request) = 0;
  // 单视图显示状态、可修改项与 state_token；不返回样点数组。
  virtual QJsonObject get(const QString &viewRef) = 0;
  // 受管 LAS 曲线视图的窄打开入口。返回空对象 = 已受理异步（终态经 done 恰
  // 一次）；非空 = 同步拒绝的完整回执。
  virtual QJsonObject open(const QString &assetId, const QString &versionId,
                           const QString &wellId, const Completion &done) = 0;
  // 四个显示修改：stateToken 与当前显示代次不符时零显示变更拒绝。
  virtual QJsonObject setTracks(const QString &viewRef, const QString &stateToken,
                                const QJsonArray &patches) = 0;
  virtual QJsonObject setCurveDisplay(const QString &viewRef, const QString &trackRef,
                                      const QString &curveRef, const QString &stateToken,
                                      const QJsonObject &display) = 0;
  virtual QJsonObject setDepthView(const QString &viewRef, const QString &stateToken,
                                   const QJsonObject &request) = 0;
  virtual QJsonObject clearOverrides(const QString &viewRef, const QString &stateToken) = 0;
  // 作废全部在途打开（编排层 cancel 时调用）：异步复验/装配的晚回执不再落到页面上，
  // 也不再回调。缺省实现只作废回调（无法触及页面的实现无需覆盖）。
  virtual void cancelOpen() {}
};

} // namespace paleo::agent::welldisplay

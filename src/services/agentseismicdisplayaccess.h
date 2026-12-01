// 层：数据
#pragma once
#include <QJsonArray>
#include <QJsonObject>
#include <QString>
#include <functional>

// services/agentseismicdisplayaccess.h — L2：原生地震剖面导航与显示原子的宿主
// 访问接口（纯 Qt 契约，header-only）。
//
// 接口只带纯 Qt 类型，供功能层（workflow/agentseismicdisplay 编排、
// aichattoolrunner 分支）与视图层（ui/agentseismicdisplayadapter 实现）三方共同
// 消费/实现——落数据层避免功能层反向 include 视图（层契约：workflow/ai 不得
// 出现 QtWidgets、不得 include ui/）。组装根把实现注入编排器。
//
// 语义边界（任务书 L2）：
//   · list/get 恒 Read（观察主剖面；不写 Catalog、不保存工程、不加载任何体）；
//   · select_slice / set_* / clear_overrides 恒 Read|Presentation（导航与临时
//     显示变更，仍受宿主 Presentation 写门约束——只读/无身份/恢复态工程如实
//     拒绝，不放宽全局规则）；
//   · view_ref/content_ref/state_token 都是宿主在特定文档、视图实例、内容代次与
//     显示修订内签发的临时定位符，不是持久业务身份；关闭重开、切体、重建、
//     任何显示变化即失效，不能写入科学 DAG 输入，历史消息不因此重获权限；
//   · 所有修改先全量校验再经原生 setter 一次应用，token 与当前显示修订不符
//     即零副作用拒绝；AGC/增益/色标是显示变换，不是地震成果。

namespace paleo::agent::seismicdisplay {

// 结果契约版本（回执 contract 字段；语义变更时新增版本）。单一权威在本头。
inline constexpr auto kContract = "paleo.seismic-display.v1";

inline constexpr auto kViewListTool = "paleo.seismic_view_list";
inline constexpr auto kViewGetTool = "paleo.seismic_view_get";
inline constexpr auto kSelectSliceTool = "paleo.seismic_view_select_slice";
inline constexpr auto kSetRenderTool = "paleo.seismic_view_set_render";
inline constexpr auto kSetGainTool = "paleo.seismic_view_set_gain";
inline constexpr auto kSetViewportTool = "paleo.seismic_view_set_viewport";
inline constexpr auto kClearOverridesTool = "paleo.seismic_view_clear_overrides";

// ---- 限额（严格外部档、readiness 与执行面共用单一来源）----
inline constexpr int kMaxPageSize = 32;          // seismic_view_list 每页视图数上限
inline constexpr int kMaxAxisPageSize = 64;       // get 每页真实 IL/XL 候选线号上限
inline constexpr int kDefaultAxisPageSize = 64;
inline constexpr int kMaxViews = 16;              // 单宿主登记的主剖面实例上限
inline constexpr int kMaxTextLength = 200;        // 回执里名称/明文字段的字符截断上限
inline constexpr int kMaxWarnings = 8;            // 回执里 warnings 条数上限
inline constexpr int kMaxCursorLength = 160;
inline constexpr int kHandleHexLength = 24;      // 句柄随机段（小写 hex）
inline constexpr int kStateTokenHexLength = 32;
inline constexpr int kMaxGainCurveNodes = 32;     // 手动增益曲线节点上限
inline constexpr int kMaxLineNumber = 1000000000; // 线号绝对值上限（真实线号表成员）
// ---- 首版外部范围（与原生真实范围一致；越界在外部拒绝，不依赖静默 clamp）----
inline constexpr double kMinGain = 0.05;
inline constexpr double kMaxGain = 20.0;
inline constexpr double kMinContrast = 0.2;
inline constexpr double kMaxContrast = 5.0;
inline constexpr double kMinThreshold = 0.0;
inline constexpr double kMaxThreshold = 0.95;
inline constexpr int kMinAgcWindowMs = 20;
inline constexpr int kMaxAgcWindowMs = 5000;
inline constexpr double kMinCurveGain = 0.01;
inline constexpr double kMaxCurveGain = 100.0;
// 曲线节点 TWT 绝对值上限（ms）：有限数之外还要有界，防止 ±1e308 进入插值。
inline constexpr double kMaxCurveTwtMs = 100000.0;
inline constexpr double kMinVerticalExaggeration = 0.1;
inline constexpr double kMaxVerticalExaggeration = 20.0;
// ---- 资源准入（Agent 取片/重绘的独立更小准入；普通 UI 读取合同不变）----
// 一条 IL/XL 切片的格点数上限（traces × samples）：4,194,304。
inline constexpr qint64 kMaxSliceCells = 4194304;
// 一次取片 + 同步重绘的新增工作集上限（字节）：128 MiB。
inline constexpr qint64 kMaxSliceWorksetBytes = 128ll * 1024 * 1024;
// select_slice 的有限截止：真实异步取片未在该期限内就绪即报 select_timeout；
// 画面可能仍在后台完成，那是用户可见事实而非工具终态。
inline constexpr int kSelectDeadlineMs = 60000;

// 宿主注入的主剖面访问（生产实现 ui/agentseismicdisplayadapter；编排经
// workflow/agentseismicdisplay，组装根安装）。所有方法只在 GUI 线程调用。
// 返回值均为完整回执对象：含 ok 与 contract；失败带稳定机器码 code。
class Access
{
public:
  virtual ~Access() = default;
  // provider 可用性：空串 = 可用；非空 = 机器可读原因。readiness 广播与
  // 直接调用共用同一来源。
  virtual QString unavailabilityReason(const QString &name) const = 0;
  // 异步终态回调：恰好在 GUI 线程回调一次（同步可判的拒绝也经 done）。
  using Completion = std::function<void(const QJsonObject &)>;
  // request = {page_size?, cursor?}（已过严格校验）。不创建、不打开、不聚焦窗口。
  virtual QJsonObject list(const QJsonObject &request) = 0;
  // axisPage = {}（不带候选分页）或 {axis, cursor?, page_size?}（已过严格校验）。
  // 返回实际 content_ref、state_token、来源可信度、displayed/pending 分栏与显示值。
  virtual QJsonObject get(const QString &viewRef, const QJsonObject &axisPage) = 0;
  // 在当前已加载体内选择一条真实存在的 IL/XL。返回空对象 = 已受理异步（终态经
  // done 恰一次）；非空 = 同步拒绝/幂等 unchanged 的完整回执。
  virtual QJsonObject selectSlice(const QString &viewRef, const QString &stateToken,
                                 const QString &axis, int lineNumber, const Completion &done) = 0;
  // 三个显示修改：view/content/state_token 与当前不符时零显示变更拒绝。
  virtual QJsonObject setRender(const QString &viewRef, const QString &contentRef,
                                const QString &stateToken, const QJsonObject &patch) = 0;
  virtual QJsonObject setGain(const QString &viewRef, const QString &contentRef,
                              const QString &stateToken, const QJsonObject &patch) = 0;
  virtual QJsonObject setViewport(const QString &viewRef, const QString &contentRef,
                                  const QString &stateToken, const QJsonObject &request) = 0;
  virtual QJsonObject clearOverrides(const QString &viewRef, const QString &contentRef,
                                     const QString &stateToken) = 0;
  // 作废全部在途 select_slice 回执（编排层 cancel 时调用）：只关闭本任务的
  // 回执，不取消用户后来发起的新取片，不回滚已发生的显示事实。
  virtual void cancelPending() {}
};

} // namespace paleo::agent::seismicdisplay

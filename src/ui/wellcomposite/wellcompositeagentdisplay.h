// 层：视图
#pragma once
#include <QColor>
#include <QtGlobal>
#include <QString>
#include <optional>

// ui/wellcomposite/wellcompositeagentdisplay.h — K2：Agent 临时显示的类型化值
// 合同（视图内部；JSON 只在 ui/agentwelldisplayadapter 边界出现）。
//
// 面板（WellCompositePanel）只认这些值类型：句柄解析、参数解码与回执拼装都在
// 适配器；覆盖所有权、基底值与持久化投影在 panelagentdisplay。数值一律已是
// 画布单位（MD 米；ft 由适配器按 0.3048 换算后再进入本合同）。

namespace WellComposite
{

class WellTrack;

// 轨道级可临时覆盖的显示字段。
enum class AgentTrackField { Width, Visible, Grid };
// 曲线显示字段：量程上/下限各算一个字段（工具参数 scale_min / scale_max 同口径），
// 用户在原生界面只改一限时另一限仍归助手所有。
enum class AgentCurveField { ScaleMin, ScaleMax, Logarithmic, Color, LineStyle, LineWidth };

// 一条轨道补丁：出现的字段才修改；全部补丁先整体校验再应用。
struct AgentTrackPatch
{
  std::optional<double> width;
  std::optional<bool> visible;
  std::optional<bool> showGrid;    // 与 gridDensity 同属 Grid 字段
  std::optional<int> gridDensity;
  std::optional<int> order;        // 仅在带 order 的目标轨道之间重排（升序占当前槽位）
};

struct AgentTrackPatchApply
{
  WellTrack *track = nullptr; // 已由适配器解析为目标轨道（属本面板画布）
  AgentTrackPatch patch;
};

// 一条曲线的显示补丁：只动显示元数据，不动 depths/values、名称、单位与来源。
struct AgentCurveDisplayPatch
{
  std::optional<double> scaleMin;
  std::optional<double> scaleMax;
  std::optional<bool> logarithmic;
  std::optional<QColor> color;
  std::optional<Qt::PenStyle> lineStyle;
  std::optional<float> lineWidth;
};

// 测深视窗请求（米）。
struct AgentDepthViewRequest
{
  bool fit = false;               // true = 整井适应（忽略 top/bottom）
  double top = 0.0;
  double bottom = 0.0;
  std::optional<bool> displayFeet; // 深度标签单位（只改标签，不改 MD 值）
};

// 应用后的真实视窗（自画布 getter 回读）。
struct AgentDepthView
{
  double top = 0.0;
  double bottom = 0.0;
  bool clamped = false;           // 被原生缩放限制缩小/夹取
  QString clampReason;            // min_visible_span | outside_data_range（空 = 未夹取）
  bool viewportReady = false;     // 画布视口几何已可实现（≥80px）；否则跨度为暂定值
  bool feet = false;
};

// 真实 MD 覆盖：至少一条曲线道曲线带有限递增深度，范围取自曲线本身
//（识别 loadLasCurves 无数据时的 0–1000 兜底，不把它当真实测井覆盖）。
struct AgentMdCoverage
{
  bool ok = false;
  double dataTop = 0.0;
  double dataBottom = 0.0;
  double viewTop = 0.0;   // 画布深度范围
  double viewBottom = 0.0;
  int curveCount = 0;
  QString reason;         // no_md_curves | md_axis_not_monotonic（ok 时为空）
};

// clear_overrides 的回读报告：只清仍归 Agent 所有的覆盖；已被用户接管的字段
// 保持用户值（takenOver = 自上次清除以来移交的字段数）。
struct AgentClearReport
{
  QStringList trackFields; // "width" / "visible" / "grid"
  QStringList curveFields; // "scale_min" / "scale_max" / "logarithmic" / "color" / "line_style" / "line_width"
  bool order = false;
  bool depthView = false;
  int takenOver = 0;
};

} // namespace WellComposite

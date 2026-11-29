// 层：视图
#pragma once
#include <QHash>
#include <QList>
#include <QString>
#include <QVariant>
#include <QVector>
#include <memory>

#include "trackregistry.h"
#include "wellcompositeagentdisplay.h"
#include "wellcompositetrack.h"

// ui/wellcomposite/panelagentdisplay_internal.h — K2：WellCompositePanel 的
// Agent 临时显示状态（仅 wellcomposite 家族 TU 可 include）。
//
// 覆盖按「字段」记录，每条带两份值：agent = 本任务应用后的生效值；base =
// 覆盖前的用户显示值。持久化（会话道配置/道宽集/sidecar 曲线覆盖）一律写
// 去掉仍归 Agent 所有覆盖后的基底投影；用户在原生界面改了某字段时，按值对账
// 发现生效值 ≠ agent 值即移交用户（覆盖移除、用户值正常保存）。状态只持有
// 有限显示元数据，不复制曲线数值。

namespace WellComposite
{

class WellCompositeCanvas;

// 一条仍归 Agent 所有的字段覆盖。
struct AgentFieldOverride
{
  QVariant agent;
  QVariant base;
};

// 一条曲线上仍归 Agent 所有的显示字段；name/modelSourceId/modelLogSetId/
// sampleCount 是签发时的曲线身份指纹——曲线池替换后指纹不符即失效。
struct AgentCurveOverride
{
  QString name;
  qlonglong modelSourceId = 0, modelLogSetId = 0;
  int sampleCount = 0;
  QHash<AgentCurveField, AgentFieldOverride> fields;
};

struct AgentTrackOverride
{
  std::weak_ptr<WellTrack> track;
  QHash<AgentTrackField, AgentFieldOverride> fields;
  QVector<AgentCurveOverride> curves;
};

class AgentDisplayState
{
public:
  bool applying = false;      // Agent 应用期：面板的用户动作入口据此区分来源
  quint64 revision = 0;       // 任何显示/内容变化 +1（state_token 的材料）
  bool assembled = false;     // 真实数据装配已完成（曲线道已建）
  bool sidecarReadOnly = false;  // Agent 打开栈内创建：坏 sidecar 不备份/覆盖/修复
  bool sidecarUntouched = false; // 只读策略下遇到坏 sidecar：后续持久化如实失败
  bool depthOwned = false;
  double depthBaseTop = 0.0, depthBaseBottom = 0.0;
  bool depthBaseFeet = false;
  int takenOver = 0;
  // 装配完成时算好的真实 MD 覆盖（曲线数据范围；画布范围查询时现读）。
  AgentMdCoverage coverage;
  // 排序覆盖：agentOrder 非空 = 仍归 Agent 所有；当前序列或轨道集合一旦偏离即移交。
  QList<std::weak_ptr<WellTrack>> baseOrder;
  QList<std::weak_ptr<WellTrack>> agentOrder;
  QVector<AgentTrackOverride> tracks;

  AgentTrackOverride *overrideFor(const WellTrack *track)
  {
    if (!track)
      return nullptr;
    for (AgentTrackOverride &override : tracks)
      if (override.track.lock().get() == track)
        return &override;
    return nullptr;
  }
  const AgentTrackOverride *overrideFor(const WellTrack *track) const
  {
    if (!track)
      return nullptr;
    for (const AgentTrackOverride &override : tracks)
      if (override.track.lock().get() == track)
        return &override;
    return nullptr;
  }
  // 仍归 Agent 所有的字段总数（轨道字段 + 曲线字段 + 排序 + 视窗）。
  int overrideCount() const
  {
    int count = agentOrder.isEmpty() ? 0 : 1;
    if (depthOwned)
      ++count;
    for (const AgentTrackOverride &override : tracks) {
      count += int(override.fields.size());
      for (const AgentCurveOverride &curve : override.curves)
        count += int(curve.fields.size());
    }
    return count;
  }
  bool empty() const { return overrideCount() == 0; }
};

// 曲线身份指纹比对（同轨道内按指纹定位，不靠数组下标）。
inline bool agentSameCurve(const AgentCurveOverride &override, const CurveData &curve)
{
  return override.name == curve.name && override.modelSourceId == curve.modelSourceId &&
         override.modelLogSetId == curve.modelLogSetId &&
         override.sampleCount == curve.depths.size();
}

// 在轨道当前曲线里按指纹找到第一条匹配曲线的下标；找不到返回 -1。
inline int agentCurveIndex(const CurveTrack &track, const AgentCurveOverride &override)
{
  const QVector<CurveData> curves = track.curves();
  for (int i = 0; i < curves.size(); ++i)
    if (agentSameCurve(override, curves.at(i)))
      return i;
  return -1;
}

template <typename Field>
const AgentFieldOverride *fieldOf(const QHash<Field, AgentFieldOverride> &fields, Field key) {
  const auto it = fields.constFind(key);
  return it == fields.constEnd() ? nullptr : &it.value();
}

// 按值对账（panelagentdisplay.cpp）：持久化前与用户动作后调用；本身不写显示值。
void reconcileState(const WellCompositeCanvas *canvas, AgentDisplayState *state);

} // namespace WellComposite

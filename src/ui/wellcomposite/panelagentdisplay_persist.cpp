// 层：视图
#include "wellcompositepanel.h"
#include "panelagentdisplay_internal.h"

#include <QVariantList>

// ui/wellcomposite/panelagentdisplay_persist.cpp — K2：WellCompositePanel 的 Agent
// 临时显示的持久基底投影（应用/对账在 panelagentdisplay.cpp；typed 值合同见
// wellcompositeagentdisplay.h）。
//
// 所有持久化写的都是去掉仍归 Agent 所有覆盖后的用户基底：
//   · persistenceSpecs：会话道配置与道宽集（被覆盖的字段换回 base，排序换回基底序列）；
//   · agentProjectSidecarOverride：道配置对话框回写 sidecar 时滤掉仍归 Agent 的键；
//   · agentAfterUserConfigDialog：对话框只移交其差量里的键，其余仍归 Agent 的键在
//     曲线重注入后补回（对话框改不了的量程/颜色随差量，线型/线宽对话框根本不认）。

namespace WellComposite
{

// ---- 持久基底投影（会话道配置 / 道宽集 / sidecar 曲线覆盖）------------------

QList<TrackSpec> WellCompositePanel::persistenceSpecs() const {
  if (!m_agentDisplay)
    return currentSpecs(false);
  reconcileState(m_canvas, m_agentDisplay.get());
  const AgentDisplayState &state = *m_agentDisplay;
  if (state.empty())
    return currentSpecs(false);
  QList<TrackSpec> specs;
  QVector<std::shared_ptr<WellTrack>> owners;
  for (const auto &track : m_canvas->tracks()) {
    if (!track || !track->documentTrackId().isEmpty())
      continue;
    TrackSpec spec = TrackRegistry::instance().captureSpec(track);
    if (spec.typeId.isEmpty())
      spec.typeId = TrackRegistry::typeIdForEnum(track->type());
    specs.append(spec);
    owners.append(track);
  }
  for (int i = 0; i < owners.size(); ++i) {
    const AgentTrackOverride *override = state.overrideFor(owners.at(i).get());
    if (!override)
      continue;
    TrackSpec &spec = specs[i];
    if (const AgentFieldOverride *field = fieldOf(override->fields, AgentTrackField::Width))
      spec.width = field->base.toDouble();
    if (const AgentFieldOverride *field = fieldOf(override->fields, AgentTrackField::Visible))
      spec.visible = field->base.toBool();
    if (const AgentFieldOverride *field = fieldOf(override->fields, AgentTrackField::Grid)) {
      const QVariantList base = field->base.toList();
      spec.params.insert(QStringLiteral("showGrid"), base.value(0));
      spec.params.insert(QStringLiteral("gridDensity"), base.value(1));
    }
    const auto curveTrack = std::dynamic_pointer_cast<CurveTrack>(owners.at(i));
    if (!curveTrack)
      continue;
    QVariantMap curveOverrides = spec.curveOverrides();
    for (const AgentCurveOverride &curveOverride : override->curves) {
      if (agentCurveIndex(*curveTrack, curveOverride) < 0)
        continue;
      QVariantMap one = curveOverrides.value(curveOverride.name).toMap();
      if (const AgentFieldOverride *field = fieldOf(curveOverride.fields, AgentCurveField::ScaleMin))
        one.insert(QStringLiteral("min"), field->base);
      if (const AgentFieldOverride *field = fieldOf(curveOverride.fields, AgentCurveField::ScaleMax))
        one.insert(QStringLiteral("max"), field->base);
      if (const AgentFieldOverride *field =
              fieldOf(curveOverride.fields, AgentCurveField::Logarithmic))
        one.insert(QStringLiteral("log"), field->base);
      if (const AgentFieldOverride *field = fieldOf(curveOverride.fields, AgentCurveField::Color))
        one.insert(QStringLiteral("color"), field->base);
      curveOverrides.insert(curveOverride.name, one);
    }
    spec.setCurveOverrides(curveOverrides);
  }
  if (!state.agentOrder.isEmpty()) {
    // 对账已确认轨道集合未变：按基底序列输出。
    QList<std::shared_ptr<WellTrack>> base;
    for (const std::weak_ptr<WellTrack> &weak : state.baseOrder)
      base.append(weak.lock());
    QVector<int> rank;
    for (const auto &owner : owners)
      rank.append(base.indexOf(owner));
    if (rank.contains(-1))
      return specs; // 基底序列已不可信（防御：对账应已移交），按当前顺序落盘
    QVector<int> indices;
    for (int i = 0; i < specs.size(); ++i)
      indices.append(i);
    std::stable_sort(indices.begin(), indices.end(),
                     [&rank](int a, int b) { return rank.at(a) < rank.at(b); });
    QList<TrackSpec> orderedSpecs;
    for (const int index : indices)
      orderedSpecs.append(specs.at(index));
    return orderedSpecs;
  }
  return specs;
}

QVariantMap WellCompositePanel::agentProjectSidecarOverride(const std::shared_ptr<WellTrack> &track,
                                                            const QString &curveName,
                                                            const QVariantMap &edited) const {
  // 道配置对话框把曲线的全部显示键回写 sidecar：仍归 Agent 所有的键不写（原条目
  // 保持不动），只有用户接管的键按用户值落盘。
  if (!m_agentDisplay || edited.isEmpty())
    return edited;
  const AgentTrackOverride *override = m_agentDisplay->overrideFor(track.get());
  if (!override)
    return edited;
  const auto curveTrack = std::dynamic_pointer_cast<CurveTrack>(track);
  if (!curveTrack)
    return edited;
  QVariantMap out = edited;
  for (const AgentCurveOverride &curveOverride : override->curves) {
    if (curveOverride.name != curveName || agentCurveIndex(*curveTrack, curveOverride) < 0)
      continue;
    if (curveOverride.fields.contains(AgentCurveField::ScaleMin))
      out.remove(QStringLiteral("min"));
    if (curveOverride.fields.contains(AgentCurveField::ScaleMax))
      out.remove(QStringLiteral("max"));
    if (curveOverride.fields.contains(AgentCurveField::Logarithmic))
      out.remove(QStringLiteral("log"));
    if (curveOverride.fields.contains(AgentCurveField::Color))
      out.remove(QStringLiteral("color"));
  }
  return out;
}

void WellCompositePanel::agentAfterUserConfigDialog(const std::shared_ptr<WellTrack> &track,
                                                    const QVariantMap &edited) {
  if (!m_agentDisplay || m_agentDisplay->empty())
    return;
  AgentTrackOverride *override = m_agentDisplay->overrideFor(track.get());
  const auto curveTrack = std::dynamic_pointer_cast<CurveTrack>(track);
  if (!override || !curveTrack)
    return;
  // 对话框差量（edited）只含用户真正改动的键：这些键移交用户。重注入（clearCurves
  // + 曲线池值）会把全部显示键复位——对话框里用户看到并原样确定的仍是 Agent 的
  // 临时值，所以先移交、再把仍归 Agent 所有的键（量程上下限各自/对数/颜色/线型/
  // 线宽）补回，最后按值对账。
  for (AgentCurveOverride &curveOverride : override->curves) {
    const QVariantMap userEdits = edited.value(curveOverride.name).toMap();
    if (userEdits.contains(QStringLiteral("min")))
      curveOverride.fields.remove(AgentCurveField::ScaleMin);
    if (userEdits.contains(QStringLiteral("max")))
      curveOverride.fields.remove(AgentCurveField::ScaleMax);
    if (userEdits.contains(QStringLiteral("log")))
      curveOverride.fields.remove(AgentCurveField::Logarithmic);
    if (userEdits.contains(QStringLiteral("color")))
      curveOverride.fields.remove(AgentCurveField::Color);
  }
  QVector<CurveData> curves = curveTrack->curves();
  for (const AgentCurveOverride &curveOverride : override->curves) {
    const int index = agentCurveIndex(*curveTrack, curveOverride);
    if (index < 0)
      continue;
    CurveData &curve = curves[index];
    if (const AgentFieldOverride *field = fieldOf(curveOverride.fields, AgentCurveField::ScaleMin))
      curve.minScale = field->agent.toFloat();
    if (const AgentFieldOverride *field = fieldOf(curveOverride.fields, AgentCurveField::ScaleMax))
      curve.maxScale = field->agent.toFloat();
    if (const AgentFieldOverride *field = fieldOf(curveOverride.fields, AgentCurveField::Logarithmic))
      curve.isLogarithmic = field->agent.toBool();
    if (const AgentFieldOverride *field = fieldOf(curveOverride.fields, AgentCurveField::Color))
      curve.color = QColor(field->agent.toString());
    if (const AgentFieldOverride *field = fieldOf(curveOverride.fields, AgentCurveField::LineStyle))
      curve.penStyle = Qt::PenStyle(field->agent.toInt());
    if (const AgentFieldOverride *field = fieldOf(curveOverride.fields, AgentCurveField::LineWidth))
      curve.penWidth = field->agent.toFloat();
  }
  curveTrack->setCurves(curves);
  reconcileState(m_canvas, m_agentDisplay.get());
}

} // namespace WellComposite

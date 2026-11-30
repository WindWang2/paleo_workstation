// 层：视图
#include "wellcompositepanel.h"
#include "panelagentdisplay_internal.h"
#include "hiddentrackbar.h"
#include "wellpositionlegendwidget.h"

#include <QComboBox>
#include <QScopeGuard>
#include <QSet>
#include <QToolButton>
#include <QVariantList>

#include <algorithm>
#include <cmath>
#include <limits>

// ui/wellcomposite/panelagentdisplay.cpp — K2：WellCompositePanel 的 Agent 临时
// 显示（typed 值合同见 wellcompositeagentdisplay.h；句柄与 JSON 只在
// ui/agentwelldisplayadapter）。
//
// 语义（任务书 W6–W9）：
//   · 有效显示 = 用户原生基底 + 本任务仍拥有的覆盖；覆盖按字段记 {agent, base}；
//   · 持久化（会话道配置 / 道宽集 / sidecar 曲线覆盖）一律写去掉仍归 Agent
//     所有覆盖后的基底投影（persistenceSpecs / agentProjectSidecarOverride）；
//   · 用户接管 = 按值对账（reconcileState）：仍拥有的字段当前生效值 ≠ agent
//     值即用户改过 → 覆盖移除、用户值正常保存；目标对象消失（恢复默认、重组、
//     重新装载）即覆盖失效，不复活旧值；
//   · 显示修改先整体校验后应用（失败零显示变更），应用结果以真实 getter 回读。
//
// 接线说明：本面的用户动作接线在首次 Agent 访问时懒建（agentDisplay()），不进
// setupUi——该函数体行数受 tools/file-budget-baseline.txt 冻结。

namespace WellComposite {
namespace {

// 画布视口几何可信赖的门槛（与 WellCompositeCanvas::clampViewportToLimits 同口径）。
constexpr double kTrustedBodyHeight = 80.0;

bool sameFloat(float value, const QVariant &stored) {
  return value == static_cast<float>(stored.toDouble());
}


QVariantList gridValue(bool show, int density) { return QVariantList{show, density}; }

bool viewportTrusted(const WellCompositeCanvas *canvas) {
  const QWidget *body = canvas ? canvas->depthViewport() : nullptr;
  return body && body->height() >= kTrustedBodyHeight;
}

std::shared_ptr<WellTrack> sharedTrack(const QList<std::shared_ptr<WellTrack>> &tracks,
                                       const WellTrack *track) {
  for (const auto &candidate : tracks)
    if (candidate && candidate.get() == track)
      return candidate;
  return nullptr;
}

QList<std::weak_ptr<WellTrack>> weakList(const QList<std::shared_ptr<WellTrack>> &tracks) {
  QList<std::weak_ptr<WellTrack>> out;
  for (const auto &track : tracks)
    out.append(std::weak_ptr<WellTrack>(track));
  return out;
}

bool sameSequence(const QList<std::shared_ptr<WellTrack>> &left,
                  const QList<std::weak_ptr<WellTrack>> &right) {
  if (left.size() != right.size())
    return false;
  for (int i = 0; i < left.size(); ++i)
    if (!left.at(i) || right.at(i).lock().get() != left.at(i).get())
      return false;
  return true;
}

// 记一条字段覆盖：首次覆盖时记下当时的用户显示值作 base；重复覆盖只更新 agent 值。
template <typename Field>
void setField(QHash<Field, AgentFieldOverride> &fields, Field key, const QVariant &base,
              const QVariant &agent) {
  if (!fields.contains(key))
    fields.insert(key, AgentFieldOverride{agent, base});
  else
    fields[key].agent = agent;
}

// 真实 MD 覆盖：至少一条曲线道曲线带有限、非递减的深度，范围取自曲线本身
//（识别 loadLasCurves 无数据时的 0–1000 兜底，不把它当真实测井覆盖）。
AgentMdCoverage computeMdCoverage(const WellCompositeCanvas *canvas) {
  AgentMdCoverage out;
  double top = std::numeric_limits<double>::infinity();
  double bottom = -std::numeric_limits<double>::infinity();
  int count = 0;
  bool monotonic = true;
  for (const auto &track : canvas->tracks()) {
    const auto curveTrack = std::dynamic_pointer_cast<CurveTrack>(track);
    if (!curveTrack)
      continue;
    for (const CurveData &curve : curveTrack->curves()) {
      if (curve.depths.isEmpty() || curve.depths.size() != curve.values.size())
        continue;
      bool finiteAscending = std::isfinite(curve.depths.first());
      for (int i = 1; finiteAscending && i < curve.depths.size(); ++i)
        finiteAscending =
            std::isfinite(curve.depths.at(i)) && curve.depths.at(i) >= curve.depths.at(i - 1);
      if (!finiteAscending) {
        monotonic = false;
        continue;
      }
      top = qMin(top, double(curve.depths.first()));
      bottom = qMax(bottom, double(curve.depths.last()));
      ++count;
    }
  }
  out.curveCount = count;
  if (count > 0 && top < bottom) {
    out.ok = true;
    out.dataTop = top;
    out.dataBottom = bottom;
  } else
    out.reason = monotonic ? QStringLiteral("no_md_curves") : QStringLiteral("md_axis_not_monotonic");
  return out;
}

// 把当前新出现的道按当前序列插入一条既有排序序列：新道落在它之前（当前序列里）
// 已输出的已知道之后；序列里已不存在的道被丢弃。
QList<std::weak_ptr<WellTrack>> withNewTracks(const QList<std::weak_ptr<WellTrack>> &sequence,
                                              const QList<std::shared_ptr<WellTrack>> &tracks) {
  QList<std::shared_ptr<WellTrack>> known; // sequence 里仍存活的道（保持 sequence 顺序）
  for (const std::weak_ptr<WellTrack> &weak : sequence)
    if (const std::shared_ptr<WellTrack> track = weak.lock())
      known.append(track);
  QList<std::weak_ptr<WellTrack>> out;
  int emitted = 0;
  for (const std::shared_ptr<WellTrack> &track : tracks) {
    if (!track)
      continue;
    const int at = known.indexOf(track);
    if (at < 0) {
      out.append(track); // 新道
      continue;
    }
    while (emitted < known.size() && emitted <= at)
      out.append(known.at(emitted++));
  }
  return out;
}

// 排序覆盖的结构对账：仍属于助手排序集合的道相对顺序未变 ⇒ 保留覆盖，新出现的道
// 按当前序列插入基底序列与助手序列；相对顺序变了（用户重排）⇒ 整体移交。
// 返回是否改了状态。
bool reconcileOrder(const QList<std::shared_ptr<WellTrack>> &tracks, AgentDisplayState *state) {
  if (state->agentOrder.isEmpty() || sameSequence(tracks, state->agentOrder))
    return false;
  QList<std::shared_ptr<WellTrack>> agentNow; // 助手序列里仍存活的道（保持助手顺序）
  for (const std::weak_ptr<WellTrack> &weak : state->agentOrder)
    if (const std::shared_ptr<WellTrack> track = weak.lock())
      agentNow.append(track);
  QList<std::shared_ptr<WellTrack>> orderedNow; // 当前序列里属于助手排序集合的道
  for (const std::shared_ptr<WellTrack> &track : tracks)
    if (track && agentNow.contains(track))
      orderedNow.append(track);
  bool reordered = orderedNow.size() != agentNow.size();
  for (int i = 0; !reordered && i < orderedNow.size(); ++i)
    reordered = orderedNow.at(i).get() != agentNow.at(i).get();
  if (reordered) {
    state->baseOrder.clear();
    state->agentOrder.clear();
    ++state->takenOver;
    return true;
  }
  state->baseOrder = withNewTracks(state->baseOrder, tracks);
  state->agentOrder = weakList(tracks);
  return true;
}

// 按值对账：仍归 Agent 所有的覆盖若当前生效值已不是 agent 值，说明用户（或其他
// 原生操作）改过该字段 → 移交用户；目标对象消失 → 覆盖失效。对账本身不写任何
// 显示值，也不触发持久化。
void reconcileStateImpl(const WellCompositeCanvas *canvas, AgentDisplayState *state) {
  if (!state || state->applying || state->empty())
    return;
  bool changed = false;
  const QList<std::shared_ptr<WellTrack>> tracks = canvas->tracks();
  // 排序覆盖：相对顺序变了（用户重排）才移交；增删道保留助手的排序（见 reconcileOrder）。
  if (reconcileOrder(tracks, state))
    changed = true;
  QSet<const WellTrack *> alive;
  for (const auto &track : tracks)
    if (track)
      alive.insert(track.get());
  for (int ti = int(state->tracks.size()) - 1; ti >= 0; --ti) {
    AgentTrackOverride &override = state->tracks[ti];
    const std::shared_ptr<WellTrack> track = override.track.lock();
    if (!track || !alive.contains(track.get())) {
      state->tracks.removeAt(ti); // 结构操作：目标已不存在，覆盖失效
      changed = true;
      continue;
    }
    if (const AgentFieldOverride *field = fieldOf(override.fields, AgentTrackField::Width);
        field && !qFuzzyCompare(track->width(), field->agent.toDouble())) {
      override.fields.remove(AgentTrackField::Width);
      ++state->takenOver;
      changed = true;
    }
    if (const AgentFieldOverride *field = fieldOf(override.fields, AgentTrackField::Visible);
        field && track->isVisible() != field->agent.toBool()) {
      override.fields.remove(AgentTrackField::Visible);
      ++state->takenOver;
      changed = true;
    }
    const auto curveTrack = std::dynamic_pointer_cast<CurveTrack>(track);
    if (const AgentFieldOverride *field = fieldOf(override.fields, AgentTrackField::Grid)) {
      const QVariantList agent = field->agent.toList();
      if (!curveTrack || curveTrack->showGrid() != agent.value(0).toBool() ||
          curveTrack->gridDensity() != agent.value(1).toInt()) {
        override.fields.remove(AgentTrackField::Grid);
        ++state->takenOver;
        changed = true;
      }
    }
    for (int ci = int(override.curves.size()) - 1; ci >= 0; --ci) {
      AgentCurveOverride &curveOverride = override.curves[ci];
      const int index = curveTrack ? agentCurveIndex(*curveTrack, curveOverride) : -1;
      if (index < 0) {
        override.curves.removeAt(ci); // 曲线已被移除/替换：指纹不符即失效
        changed = true;
        continue;
      }
      const CurveData curve = curveTrack->curves().at(index);
      const auto differs = [&](AgentCurveField field) {
        const AgentFieldOverride *owned = fieldOf(curveOverride.fields, field);
        if (!owned)
          return false;
        if (field == AgentCurveField::ScaleMin)
          return !sameFloat(curve.minScale, owned->agent);
        if (field == AgentCurveField::ScaleMax)
          return !sameFloat(curve.maxScale, owned->agent);
        if (field == AgentCurveField::Logarithmic)
          return curve.isLogarithmic != owned->agent.toBool();
        if (field == AgentCurveField::Color)
          return QColor(owned->agent.toString()) != curve.color;
        if (field == AgentCurveField::LineStyle)
          return int(curve.penStyle) != owned->agent.toInt();
        return !sameFloat(curve.penWidth, owned->agent); // LineWidth
      };
      for (const AgentCurveField field :
           {AgentCurveField::ScaleMin, AgentCurveField::ScaleMax, AgentCurveField::Logarithmic,
            AgentCurveField::Color, AgentCurveField::LineStyle, AgentCurveField::LineWidth}) {
        if (differs(field)) {
          curveOverride.fields.remove(field);
          ++state->takenOver;
          changed = true;
        }
      }
      if (curveOverride.fields.isEmpty())
        override.curves.removeAt(ci);
    }
    if (override.fields.isEmpty() && override.curves.isEmpty())
      state->tracks.removeAt(ti);
  }
  if (changed)
    ++state->revision;
}

AgentTrackOverride &ensureOverride(AgentDisplayState &state, const std::shared_ptr<WellTrack> &track) {
  if (AgentTrackOverride *existing = state.overrideFor(track.get()))
    return *existing;
  AgentTrackOverride fresh;
  fresh.track = track;
  state.tracks.append(fresh);
  return state.tracks.last();
}

AgentCurveOverride &ensureCurveOverride(AgentTrackOverride &override, const CurveData &curve) {
  for (AgentCurveOverride &existing : override.curves)
    if (agentSameCurve(existing, curve))
      return existing;
  AgentCurveOverride fresh;
  fresh.name = curve.name;
  fresh.modelSourceId = curve.modelSourceId;
  fresh.modelLogSetId = curve.modelLogSetId;
  fresh.sampleCount = curve.depths.size();
  override.curves.append(fresh);
  return override.curves.last();
}

QStringList curveFieldNames(const AgentCurveOverride &curveOverride) {
  QStringList out;
  if (curveOverride.fields.contains(AgentCurveField::ScaleMin))
    out.append(QStringLiteral("scale_min"));
  if (curveOverride.fields.contains(AgentCurveField::ScaleMax))
    out.append(QStringLiteral("scale_max"));
  if (curveOverride.fields.contains(AgentCurveField::Logarithmic))
    out.append(QStringLiteral("logarithmic"));
  if (curveOverride.fields.contains(AgentCurveField::Color))
    out.append(QStringLiteral("color"));
  if (curveOverride.fields.contains(AgentCurveField::LineStyle))
    out.append(QStringLiteral("line_style"));
  if (curveOverride.fields.contains(AgentCurveField::LineWidth))
    out.append(QStringLiteral("line_width"));
  return out;
}

} // namespace

void reconcileState(const WellCompositeCanvas *canvas, AgentDisplayState *state) {
  reconcileStateImpl(canvas, state);
}

// ---- 状态、懒接线与装载观察 ----------------------------------------------

AgentDisplayState &WellCompositePanel::agentDisplay() {
  if (m_agentDisplay)
    return *m_agentDisplay;
  m_agentDisplay = std::make_shared<AgentDisplayState>();
  // 懒接线：用户显式的测深导航使视窗覆盖移交用户——画布手势（滚轮/平移/双击/
  // 键盘/滚动条）经画布窄信号，面板入口（缩放钮、全井适应、比例尺、图例点击）
  // 直接接控件。跳深度/书签在各自槽里确认后标记。
  const auto note = [this] { agentNoteUserDepthNavigation(); };
  connect(m_canvas, &WellCompositeCanvas::userViewportNavigated, this, note);
  connect(m_btnZoomIn, &QToolButton::clicked, this, note);
  connect(m_btnZoomOut, &QToolButton::clicked, this, note);
  connect(m_btnResetZoom, &QToolButton::clicked, this, note);
  connect(m_scaleCombo, &QComboBox::currentTextChanged, this, [note](const QString &) { note(); });
  if (m_legendWidget)
    connect(m_legendWidget, &WellPositionLegendWidget::requestScrollDepth, this,
            [note](double) { note(); });
  return *m_agentDisplay;
}

void WellCompositePanel::setAgentSidecarPolicy(AgentSidecarPolicy policy) {
  // 须在装配数据前设置：Agent 打开栈内创建的面板遇到坏 sidecar 只报告，不做
  // .corrupt 备份/覆盖/修复/迁移；普通用户打开保持既有策略。
  agentDisplay().sidecarReadOnly = policy == AgentSidecarPolicy::ReadOnlyReport;
}

bool WellCompositePanel::agentSidecarReadOnlyPolicy() const {
  return m_agentDisplay && m_agentDisplay->sidecarReadOnly;
}

bool WellCompositePanel::agentSidecarWriteBlocked(QString *reason) const {
  if (!m_agentDisplay || !m_agentDisplay->sidecarUntouched)
    return false;
  if (reason)
    *reason = tr("井组合附属数据损坏；本次为助手只读打开，未修复该文件，本次会话对该井"
                 "附属数据的修改不会持久化。");
  return true;
}

void WellCompositePanel::agentNoteSidecarUntouched() {
  if (m_agentDisplay)
    m_agentDisplay->sidecarUntouched = true;
}

void WellCompositePanel::agentNoteReload() {
  // 重新装载：旧曲线池/道对象全部作废，覆盖不复活；只读 sidecar 策略随面板保留。
  if (!m_agentDisplay)
    return;
  const quint64 revision = m_agentDisplay->revision;
  const bool readOnly = m_agentDisplay->sidecarReadOnly;
  const bool untouched = m_agentDisplay->sidecarUntouched;
  *m_agentDisplay = AgentDisplayState{};
  m_agentDisplay->revision = revision + 1;
  m_agentDisplay->sidecarReadOnly = readOnly;
  m_agentDisplay->sidecarUntouched = untouched;
}

void WellCompositePanel::agentNoteAssembled(bool ok) {
  // 状态在此必建：装配终态（含失败/无数据）之后，const 查询（agentAssembled/
  // agentMdCoverage）即给出如实结论——失败或没有 MD 曲线不再是「仍在装载」。
  // 先落状态再发信号：异步装配（模型支路）的观察方在信号里同步判定就绪，彼时
  // 必须已能读到终态。
  AgentDisplayState &state = agentDisplay();
  state.assembled = true;
  state.coverage = computeMdCoverage(m_canvas);
  ++state.revision;
  emit agentAssemblyFinished(ok);
}

AgentMdCoverage WellCompositePanel::agentMdCoverage() const {
  AgentMdCoverage out = m_agentDisplay && m_agentDisplay->assembled
                            ? m_agentDisplay->coverage
                            : computeMdCoverage(m_canvas);
  out.viewTop = m_canvas->minDepth();
  out.viewBottom = m_canvas->maxDepth();
  return out;
}

bool WellCompositePanel::agentAssembled() const {
  return m_agentDisplay && m_agentDisplay->assembled;
}

bool WellCompositePanel::agentApplying() const {
  return m_agentDisplay && m_agentDisplay->applying;
}

bool WellCompositePanel::agentTrackConfigurable(const WellTrack *track, QString *reasonCode) const {
  const auto reject = [reasonCode](const QString &reason) {
    if (reasonCode)
      *reasonCode = reason;
    return false;
  };
  if (!track)
    return reject(QStringLiteral("unknown_track_ref"));
  if (!track->documentTrackId().isEmpty())
    return reject(QStringLiteral("document_bound_track"));
  bool resultTrack = track == m_predictionTrack.get() || track == m_confidenceTrack.get();
  for (const auto &dominant : m_dominantTracks)
    resultTrack = resultTrack || dominant.get() == track;
  if (resultTrack)
    return reject(QStringLiteral("prediction_result_track"));
  if (track->type() != TrackType::Curve)
    return reject(QStringLiteral("not_curve_track"));
  return true;
}

quint64 WellCompositePanel::agentDisplayRevision() const {
  return m_agentDisplay ? m_agentDisplay->revision : 0;
}

int WellCompositePanel::agentOverrideCount() const {
  return m_agentDisplay ? m_agentDisplay->overrideCount() : 0;
}

bool WellCompositePanel::agentOwnsDepthView() const {
  return m_agentDisplay && m_agentDisplay->depthOwned;
}

QStringList WellCompositePanel::agentOwnedFields(const WellTrack *track, int curveIndex) const {
  QStringList out;
  if (!m_agentDisplay)
    return out;
  const AgentTrackOverride *override = m_agentDisplay->overrideFor(track);
  if (!override)
    return out;
  if (override->fields.contains(AgentTrackField::Width))
    out.append(QStringLiteral("width"));
  if (override->fields.contains(AgentTrackField::Visible))
    out.append(QStringLiteral("visible"));
  if (override->fields.contains(AgentTrackField::Grid))
    out.append(QStringLiteral("grid"));
  if (curveIndex < 0)
    return out;
  const auto curveTrack = std::dynamic_pointer_cast<CurveTrack>(sharedTrack(m_canvas->tracks(), track));
  if (!curveTrack || curveIndex >= curveTrack->curveCount())
    return out;
  const CurveData curve = curveTrack->curves().at(curveIndex);
  for (const AgentCurveOverride &curveOverride : override->curves)
    if (agentSameCurve(curveOverride, curve))
      out.append(curveFieldNames(curveOverride));
  return out;
}

void WellCompositePanel::agentReconcile() { reconcileState(m_canvas, m_agentDisplay.get()); }

void WellCompositePanel::agentNoteUserDisplayChange() {
  // 用户来源的显示变化（会话记忆落盘前调用）：先对账移交被改字段，再推进代次。
  if (!m_agentDisplay || m_agentDisplay->applying)
    return;
  reconcileState(m_canvas, m_agentDisplay.get());
  ++m_agentDisplay->revision;
}

void WellCompositePanel::agentNoteUserDepthNavigation() {
  if (!m_agentDisplay)
    return;
  if (m_agentDisplay->depthOwned) {
    m_agentDisplay->depthOwned = false;
    ++m_agentDisplay->takenOver;
  }
  ++m_agentDisplay->revision;
}

// ---- W7：轨道显示（显隐、宽度、网格、有限顺序）----------------------------

bool WellCompositePanel::agentApplyTrackPatches(const QVector<AgentTrackPatchApply> &patches,
                                                QVector<AgentTrackPatch> *changed, QString *code,
                                                QString *field) {
  const auto fail = [code, field](const QString &failure, const QString &where) {
    if (code)
      *code = failure;
    if (field)
      *field = where;
    return false;
  };
  AgentDisplayState &state = agentDisplay();
  reconcileState(m_canvas, &state);
  const QList<std::shared_ptr<WellTrack>> before = m_canvas->tracks();
  // ---- 预校验：全部目标、字段与取值；任何一项失败即零显示变更 ----
  QSet<const WellTrack *> seen;
  struct OrderedTrack {
    std::shared_ptr<WellTrack> track;
    int order = 0;
  };
  QVector<OrderedTrack> ordered;
  QSet<int> orders;
  for (const AgentTrackPatchApply &apply : patches) {
    QString reason;
    if (!apply.track || !agentTrackConfigurable(apply.track, &reason))
      return fail(reason.isEmpty() ? QStringLiteral("unknown_track_ref") : reason,
                  QStringLiteral("tracks"));
    if (!sharedTrack(before, apply.track))
      return fail(QStringLiteral("unknown_track_ref"), QStringLiteral("tracks"));
    if (seen.contains(apply.track))
      return fail(QStringLiteral("duplicate_track_ref"), QStringLiteral("tracks"));
    seen.insert(apply.track);
    const AgentTrackPatch &patch = apply.patch;
    if (!patch.width && !patch.visible && !patch.showGrid && !patch.gridDensity && !patch.order)
      return fail(QStringLiteral("no_display_field"), QStringLiteral("tracks"));
    if (patch.width && (!std::isfinite(*patch.width) || *patch.width <= 0.0))
      return fail(QStringLiteral("argument_out_of_range"), QStringLiteral("tracks.width"));
    if (patch.gridDensity && (*patch.gridDensity < 0 || *patch.gridDensity > 3))
      return fail(QStringLiteral("argument_out_of_range"), QStringLiteral("tracks.grid_density"));
    if (patch.order) {
      if (orders.contains(*patch.order))
        return fail(QStringLiteral("duplicate_order"), QStringLiteral("tracks.order"));
      orders.insert(*patch.order);
      ordered.append({sharedTrack(before, apply.track), *patch.order});
    }
  }
  // ---- 应用 ----
  state.applying = true;
  const auto restoreApplying = qScopeGuard([&state] { state.applying = false; });
  if (changed)
    changed->clear();
  for (const AgentTrackPatchApply &apply : patches) {
    const std::shared_ptr<WellTrack> track = sharedTrack(before, apply.track);
    AgentTrackOverride &override = ensureOverride(state, track);
    AgentTrackPatch applied;
    if (apply.patch.width) {
      const qreal previous = track->width();
      setField(override.fields, AgentTrackField::Width, previous, *apply.patch.width);
      track->setWidth(*apply.patch.width);
      if (!qFuzzyCompare(previous, *apply.patch.width))
        applied.width = *apply.patch.width;
    }
    if (apply.patch.visible) {
      const bool previous = track->isVisible();
      setField(override.fields, AgentTrackField::Visible, previous, *apply.patch.visible);
      track->setVisible(*apply.patch.visible);
      if (previous != *apply.patch.visible)
        applied.visible = *apply.patch.visible;
    }
    if (apply.patch.showGrid || apply.patch.gridDensity) {
      const auto curveTrack = std::dynamic_pointer_cast<CurveTrack>(track);
      const QVariantList previous = gridValue(curveTrack->showGrid(), curveTrack->gridDensity());
      const bool show = apply.patch.showGrid ? *apply.patch.showGrid : curveTrack->showGrid();
      const int density =
          apply.patch.gridDensity ? *apply.patch.gridDensity : curveTrack->gridDensity();
      curveTrack->setShowGrid(show);
      curveTrack->setGridDensity(density);
      const QVariantList next = gridValue(show, density);
      setField(override.fields, AgentTrackField::Grid, previous, next);
      if (previous != next) {
        applied.showGrid = show;
        applied.gridDensity = density;
      }
    }
    if (changed)
      changed->append(applied);
  }
  if (ordered.size() >= 2) {
    // 带 order 的目标轨道占据它们当前的槽位集合，按 order 升序填入；其余轨道不动。
    QList<int> slotIndices;
    for (int i = 0; i < before.size(); ++i)
      for (const OrderedTrack &entry : ordered)
        if (before.at(i) && before.at(i).get() == entry.track.get())
          slotIndices.append(i);
    std::sort(ordered.begin(), ordered.end(),
              [](const OrderedTrack &a, const OrderedTrack &b) { return a.order < b.order; });
    QList<std::shared_ptr<WellTrack>> after = before;
    for (int k = 0; k < ordered.size(); ++k)
      after[slotIndices.at(k)] = ordered.at(k).track;
    bool same = true;
    for (int i = 0; same && i < before.size(); ++i)
      same = before.at(i).get() == after.at(i).get();
    if (!same) {
      if (state.agentOrder.isEmpty())
        state.baseOrder = weakList(before);
      m_canvas->setTracks(after);
      state.agentOrder = weakList(after);
      if (changed)
        for (int p = 0; p < patches.size(); ++p)
          if (patches.at(p).patch.order)
            (*changed)[p].order = *patches.at(p).patch.order;
    }
  }
  m_hiddenBar->setTracks(currentSpecs());
  updateDefaultLayoutButton();
  m_canvas->syncScrollBars();
  m_canvas->updateAll();
  ++state.revision;
  return true;
}

// ---- W8：曲线显示（量程、对数、受限线符号）--------------------------------

bool WellCompositePanel::agentApplyCurveDisplay(WellTrack *track, int curveIndex,
                                                const AgentCurveDisplayPatch &patch,
                                                QStringList *changed, QString *code) {
  const auto fail = [code](const QString &failure) {
    if (code)
      *code = failure;
    return false;
  };
  AgentDisplayState &state = agentDisplay();
  reconcileState(m_canvas, &state);
  QString reason;
  if (!agentTrackConfigurable(track, &reason))
    return fail(reason);
  const std::shared_ptr<WellTrack> shared = sharedTrack(m_canvas->tracks(), track);
  const auto curveTrack = std::dynamic_pointer_cast<CurveTrack>(shared);
  if (!curveTrack)
    return fail(QStringLiteral("unknown_track_ref"));
  if (curveIndex < 0 || curveIndex >= curveTrack->curveCount())
    return fail(QStringLiteral("unknown_curve_ref"));
  if (!patch.scaleMin && !patch.scaleMax && !patch.logarithmic && !patch.color &&
      !patch.lineStyle && !patch.lineWidth)
    return fail(QStringLiteral("no_display_field"));
  const CurveData current = curveTrack->curves().at(curveIndex);
  const double minScale = patch.scaleMin ? *patch.scaleMin : double(current.minScale);
  const double maxScale = patch.scaleMax ? *patch.scaleMax : double(current.maxScale);
  // 量程在原生曲线上是 float：按 double 校验后还须落成有限、且非零值不下溢成 0 的 float。
  const float floatMin = float(minScale);
  const float floatMax = float(maxScale);
  if (!std::isfinite(minScale) || !std::isfinite(maxScale) || minScale >= maxScale)
    return fail(QStringLiteral("invalid_scale_range"));
  if (!std::isfinite(floatMin) || !std::isfinite(floatMax) ||
      (minScale != 0.0 && floatMin == 0.0f) || (maxScale != 0.0 && floatMax == 0.0f))
    return fail(QStringLiteral("argument_out_of_range"));
  const bool logarithmic = patch.logarithmic ? *patch.logarithmic : current.isLogarithmic;
  if (logarithmic && floatMin <= 0.0f)
    return fail(QStringLiteral("invalid_log_range"));
  if (patch.lineStyle &&
      (*patch.lineStyle < Qt::SolidLine || *patch.lineStyle > Qt::DashDotDotLine))
    return fail(QStringLiteral("invalid_parameter_enum"));
  if (patch.lineWidth && (!std::isfinite(*patch.lineWidth) || *patch.lineWidth <= 0.0f))
    return fail(QStringLiteral("argument_out_of_range"));
  if (patch.color && !patch.color->isValid())
    return fail(QStringLiteral("invalid_color"));
  // ---- 应用：只改显示元数据（原生 setter setCurveAt；样值数组隐式共享不复制）----
  state.applying = true;
  const auto restoreApplying = qScopeGuard([&state] { state.applying = false; });
  AgentTrackOverride &override = ensureOverride(state, shared);
  AgentCurveOverride &curveOverride = ensureCurveOverride(override, current);
  CurveData updated = current;
  QStringList applied;
  if (patch.scaleMin || patch.scaleMax) {
    if (patch.scaleMin)
      setField(curveOverride.fields, AgentCurveField::ScaleMin, current.minScale, minScale);
    if (patch.scaleMax)
      setField(curveOverride.fields, AgentCurveField::ScaleMax, current.maxScale, maxScale);
    if (patch.scaleMin && !sameFloat(current.minScale, QVariant(*patch.scaleMin)))
      applied.append(QStringLiteral("scale_min"));
    if (patch.scaleMax && !sameFloat(current.maxScale, QVariant(*patch.scaleMax)))
      applied.append(QStringLiteral("scale_max"));
    updated.minScale = float(minScale);
    updated.maxScale = float(maxScale);
  }
  if (patch.logarithmic) {
    setField(curveOverride.fields, AgentCurveField::Logarithmic, current.isLogarithmic,
             *patch.logarithmic);
    if (current.isLogarithmic != *patch.logarithmic)
      applied.append(QStringLiteral("logarithmic"));
    updated.isLogarithmic = *patch.logarithmic;
  }
  if (patch.color) {
    setField(curveOverride.fields, AgentCurveField::Color, current.color.name(),
             patch.color->name());
    if (current.color != *patch.color)
      applied.append(QStringLiteral("color"));
    updated.color = *patch.color;
  }
  if (patch.lineStyle) {
    setField(curveOverride.fields, AgentCurveField::LineStyle, int(current.penStyle),
             int(*patch.lineStyle));
    if (current.penStyle != *patch.lineStyle)
      applied.append(QStringLiteral("line_style"));
    updated.penStyle = *patch.lineStyle;
  }
  if (patch.lineWidth) {
    setField(curveOverride.fields, AgentCurveField::LineWidth, current.penWidth,
             *patch.lineWidth);
    if (!qFuzzyCompare(current.penWidth, *patch.lineWidth))
      applied.append(QStringLiteral("line_width"));
    updated.penWidth = *patch.lineWidth;
  }
  curveTrack->setCurveAt(curveIndex, updated);
  m_canvas->updateAll();
  ++state.revision;
  if (changed)
    *changed = applied;
  return true;
}

// ---- W9：MD 视窗与深度标签单位 --------------------------------------------

bool WellCompositePanel::agentApplyDepthView(const AgentDepthViewRequest &request,
                                             AgentDepthView *actual, QString *code) {
  const auto fail = [code](const QString &failure) {
    if (code)
      *code = failure;
    return false;
  };
  AgentDisplayState &state = agentDisplay();
  reconcileState(m_canvas, &state);
  const AgentMdCoverage coverage = agentMdCoverage();
  if (!coverage.ok)
    return fail(QStringLiteral("md_axis_unavailable"));
  const bool ready = viewportTrusted(m_canvas);
  double top = request.fit ? coverage.viewTop : request.top;
  double bottom = request.fit ? coverage.viewBottom : request.bottom;
  if (!std::isfinite(top) || !std::isfinite(bottom) || bottom <= top)
    return fail(QStringLiteral("depth_window_invalid"));
  QString clampReason;
  // 夹取是公开约定：窗口不超出画布深度范围，也不小于原生最小显示段。
  const double inTop = qMax(top, coverage.viewTop);
  const double inBottom = qMin(bottom, coverage.viewBottom);
  if (inTop != top || inBottom != bottom) {
    top = inTop;
    bottom = inBottom;
    clampReason = QStringLiteral("outside_data_range");
  }
  const double minSpan = m_canvas->minVisibleSpan();
  if (bottom - top < minSpan) {
    if (coverage.viewBottom - coverage.viewTop <= minSpan) {
      top = coverage.viewTop;
      bottom = coverage.viewBottom;
    } else {
      bottom = qMin(top + minSpan, coverage.viewBottom);
      top = bottom - minSpan;
    }
    clampReason = QStringLiteral("min_visible_span");
  }
  if (!(bottom > top))
    return fail(QStringLiteral("depth_window_invalid"));
  if (!state.depthOwned) {
    state.depthBaseTop = m_canvas->visibleTopDepth();
    state.depthBaseBottom = m_canvas->visibleBottomDepth();
    state.depthBaseFeet = m_depthFeet;
  }
  state.applying = true;
  const auto restoreApplying = qScopeGuard([&state] { state.applying = false; });
  const double spanNow = m_canvas->visibleDepthSpan();
  if (spanNow > 0.0 && !qFuzzyCompare(spanNow, bottom - top))
    m_canvas->setZoomFactor(m_canvas->zoomFactor() * spanNow / (bottom - top));
  m_canvas->setScrollDepth(top);
  if (request.displayFeet && m_depthFeet != *request.displayFeet)
    setDepthUnitFeet(*request.displayFeet);
  state.depthOwned = true;
  ++state.revision;
  if (actual) {
    // 真实 getter 回读：输入范围与原生 clamp 不一致时如实报告 clamped。
    actual->top = m_canvas->visibleTopDepth();
    actual->bottom = m_canvas->visibleBottomDepth();
    const bool tolerance = std::abs(actual->top - top) <= 1e-6 * qMax(1.0, std::abs(top)) &&
                           std::abs(actual->bottom - bottom) <= 1e-6 * qMax(1.0, std::abs(bottom));
    actual->clamped = !clampReason.isEmpty() || !tolerance;
    actual->clampReason = actual->clamped && clampReason.isEmpty() ? QStringLiteral("native_viewport")
                                                                   : clampReason;
    actual->viewportReady = ready;
    actual->feet = m_depthFeet;
  }
  return true;
}

// ---- 清除仍归 Agent 所有的覆盖 ---------------------------------------------

void WellCompositePanel::agentClearOverrides(AgentClearReport *report) {
  AgentDisplayState &state = agentDisplay();
  reconcileState(m_canvas, &state);
  AgentClearReport cleared;
  cleared.takenOver = state.takenOver;
  state.applying = true;
  const auto restoreApplying = qScopeGuard([&state] { state.applying = false; });
  for (const AgentTrackOverride &override : state.tracks) {
    const std::shared_ptr<WellTrack> track = override.track.lock();
    if (!track)
      continue;
    if (const AgentFieldOverride *field = fieldOf(override.fields, AgentTrackField::Width)) {
      track->setWidth(field->base.toDouble());
      cleared.trackFields.append(QStringLiteral("width"));
    }
    if (const AgentFieldOverride *field = fieldOf(override.fields, AgentTrackField::Visible)) {
      track->setVisible(field->base.toBool());
      cleared.trackFields.append(QStringLiteral("visible"));
    }
    const auto curveTrack = std::dynamic_pointer_cast<CurveTrack>(track);
    if (const AgentFieldOverride *field = fieldOf(override.fields, AgentTrackField::Grid)) {
      const QVariantList base = field->base.toList();
      if (curveTrack) {
        curveTrack->setShowGrid(base.value(0).toBool());
        curveTrack->setGridDensity(base.value(1).toInt());
      }
      cleared.trackFields.append(QStringLiteral("grid"));
    }
    if (!curveTrack)
      continue;
    QVector<CurveData> curves = curveTrack->curves();
    for (const AgentCurveOverride &curveOverride : override.curves) {
      const int index = agentCurveIndex(*curveTrack, curveOverride);
      if (index < 0)
        continue;
      CurveData curve = curves.at(index);
      if (const AgentFieldOverride *field = fieldOf(curveOverride.fields, AgentCurveField::ScaleMin)) {
        curve.minScale = field->base.toFloat();
        cleared.curveFields.append(QStringLiteral("scale_min"));
      }
      if (const AgentFieldOverride *field = fieldOf(curveOverride.fields, AgentCurveField::ScaleMax)) {
        curve.maxScale = field->base.toFloat();
        cleared.curveFields.append(QStringLiteral("scale_max"));
      }
      if (const AgentFieldOverride *field =
              fieldOf(curveOverride.fields, AgentCurveField::Logarithmic)) {
        curve.isLogarithmic = field->base.toBool();
        cleared.curveFields.append(QStringLiteral("logarithmic"));
      }
      if (const AgentFieldOverride *field = fieldOf(curveOverride.fields, AgentCurveField::Color)) {
        curve.color = QColor(field->base.toString());
        cleared.curveFields.append(QStringLiteral("color"));
      }
      if (const AgentFieldOverride *field =
              fieldOf(curveOverride.fields, AgentCurveField::LineStyle)) {
        curve.penStyle = Qt::PenStyle(field->base.toInt());
        cleared.curveFields.append(QStringLiteral("line_style"));
      }
      if (const AgentFieldOverride *field =
              fieldOf(curveOverride.fields, AgentCurveField::LineWidth)) {
        curve.penWidth = field->base.toFloat();
        cleared.curveFields.append(QStringLiteral("line_width"));
      }
      curves[index] = curve;
    }
    curveTrack->setCurves(curves);
  }
  if (!state.agentOrder.isEmpty()) {
    // 对账已确认序列未变：按基底序列放回（对象全部存活）。
    QList<std::shared_ptr<WellTrack>> base;
    for (const std::weak_ptr<WellTrack> &weak : state.baseOrder)
      base.append(weak.lock());
    if (base.size() == m_canvas->trackCount()) {
      m_canvas->setTracks(base);
      cleared.order = true;
    }
  }
  if (state.depthOwned) {
    const double baseSpan = state.depthBaseBottom - state.depthBaseTop;
    const double spanNow = m_canvas->visibleDepthSpan();
    if (baseSpan > 0.0 && spanNow > 0.0 && !qFuzzyCompare(spanNow, baseSpan))
      m_canvas->setZoomFactor(m_canvas->zoomFactor() * spanNow / baseSpan);
    m_canvas->setScrollDepth(state.depthBaseTop);
    if (m_depthFeet != state.depthBaseFeet)
      setDepthUnitFeet(state.depthBaseFeet);
    cleared.depthView = true;
  }
  const quint64 revision = state.revision;
  const bool readOnly = state.sidecarReadOnly;
  const bool untouched = state.sidecarUntouched;
  const AgentMdCoverage coverage = state.coverage;
  const bool assembled = state.assembled;
  state = AgentDisplayState{};
  state.applying = true; // 仍在本调用栈内：restoreApplying 统一复位
  state.revision = revision + 1;
  state.sidecarReadOnly = readOnly;
  state.sidecarUntouched = untouched;
  state.coverage = coverage;
  state.assembled = assembled;
  m_hiddenBar->setTracks(currentSpecs());
  updateDefaultLayoutButton();
  m_canvas->syncScrollBars();
  m_canvas->updateAll();
  if (report)
    *report = cleared;
}

} // namespace WellComposite

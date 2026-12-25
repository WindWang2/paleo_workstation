// 层：视图
#include "wellsection_agentdisplay.h"
#include "services/agentwellsectiondisplayaccess.h"
#include "wellsectionpanel.h"

#include <QGraphicsScene>
#include <QScopeGuard>
#include <QScrollBar>
#include <QSet>
#include <algorithm>
#include <cmath>

namespace ws = paleo::agent::wellsectiondisplay;

namespace wellsectionui {
namespace {

int matchingCurveCount(const wellsection::Well &w, const QString &mnemonic) {
  int n = 0;
  for (const wellsection::Curve &c : w.curves)
    if (c.mnemonic.compare(mnemonic, Qt::CaseInsensitive) == 0)
      ++n;
  return n;
}

} // namespace

QString WellSectionAgentDisplay::checkMutablePreconditions(const QString &op,
                                                           QString *detail) const {
  if (!m_panel) {
    if (detail)
      *detail = QStringLiteral("连井剖面面板不可用");
    return QStringLiteral("wellsection_display_provider_unavailable");
  }
  if (m_panel->m_busy) {
    if (detail)
      *detail = QStringLiteral("连井剖面数据正在异步加载中");
    return QStringLiteral("section_busy");
  }
  if (m_panel->m_wells.isEmpty()) {
    if (detail)
      *detail = QStringLiteral("当前主连井剖面无已加载井集");
    return QStringLiteral("no_content");
  }
  if (m_panel->m_wells.size() > ws::kMaxWells) {
    if (detail)
      *detail = QStringLiteral("当前剖面井数超出首版 64 井限制");
    return QStringLiteral("section_well_limit_exceeded");
  }
  if (qMax(m_panel->m_tpl.tracks.size(), m_panel->m_st.tpl.tracks.size()) > ws::kMaxTracks) {
    if (detail)
      *detail = QStringLiteral("当前轨道数超出首版 32 轨限制");
    return QStringLiteral("section_track_limit_exceeded");
  }
  if (op != QLatin1String("clear") && hasActiveImageTrack()) {
    if (detail)
      *detail = QStringLiteral("当前图件包含活动图片道，首版需由原生界面操作");
    return QStringLiteral("image_track_requires_native_control");
  }
  return {};
}

QString WellSectionAgentDisplay::checkRenderBudget(const QVector<TrackProj> *projectedTracks,
                                                   const std::optional<double> &gapOverride,
                                                   QString *detail) const {
  if (!m_panel)
    return {};
  qint64 totalSamples = 0;
  qint64 visibleCurveSamples = 0;
  for (const wellsection::Well &w : m_panel->m_st.wells) {
    for (const wellsection::Curve &c : w.curves) {
      totalSamples += qint64(c.depths.size());
      if (totalSamples > ws::kMaxTotalCurveSamples) {
        if (detail)
          *detail = QStringLiteral("图件加载曲线总样点数超过 2,000,000 上限");
        return QStringLiteral("render_budget_exceeded");
      }
    }
  }
  const auto countTrack = [&](const wellsection::TrackSpec &tr) {
    if (tr.kind != wellsection::TrackKind::Curve)
      return;
    for (const wellsection::CurveStyle &cs : tr.curves) {
      for (const wellsection::Well &w : m_panel->m_st.wells) {
        if (const wellsection::Curve *c = w.curve(cs.mnemonic)) {
          const qint64 mult = tr.sandFill ? 64ll : 32ll;
          visibleCurveSamples += qint64(c->depths.size()) * mult;
        }
      }
    }
  };
  if (projectedTracks) {
    for (const TrackProj &p : *projectedTracks) {
      if (!p.visible || p.baseIndex < 0 || p.baseIndex >= m_panel->m_tpl.tracks.size())
        continue;
      wellsection::TrackSpec tr = m_panel->m_tpl.tracks.at(p.baseIndex);
      tr.curves = p.curves;
      countTrack(tr);
    }
  } else {
    for (const wellsection::TrackSpec &tr : m_panel->m_st.tpl.tracks)
      countTrack(tr);
  }

  qint64 seismicBytes = 0;
  if (m_panel->m_st.seismicOn && m_panel->m_st.wells.size() >= 2) {
    const qint64 vpH = m_panel->m_view
                           ? qMax(1ll, qint64(m_panel->m_view->viewport()->height()))
                           : 600ll;
    const double gPx = gapOverride.value_or(m_panel->m_st.gapPx);
    const qint64 gaps = qMax(0ll, qint64(m_panel->m_st.wells.size()) - 1);
    const qint64 perGap = qint64(std::ceil(gPx)) * vpH * 4ll;
    if (gaps > 0 && perGap > ws::kMaxEstimatedRebuildBytes / gaps)
      seismicBytes = ws::kMaxEstimatedRebuildBytes + 1;
    else
      seismicBytes = gaps * perGap;
  }
  if (visibleCurveSamples + seismicBytes > ws::kMaxEstimatedRebuildBytes) {
    if (detail)
      *detail = QStringLiteral("本次重绘估算内存超出 128 MiB 准入上限");
    return QStringLiteral("render_budget_exceeded");
  }
  return {};
}

WellSectionAgentDisplay::ApplyOutcome WellSectionAgentDisplay::applyLayout(
    const LayoutPatch &patch) {
  ApplyOutcome out;
  if (const QString code = checkMutablePreconditions(QStringLiteral("layout"), &out.detail);
      !code.isEmpty()) {
    out.code = code;
    return out;
  }
  if (patch.gapPx.has_value()) {
    const double minG = m_panel->m_st.minGap();
    if (*patch.gapPx < minG || *patch.gapPx > m_panel->m_st.maxGap()) {
      out.code = QStringLiteral("argument_out_of_range");
      out.field = QStringLiteral("gap_px");
      out.detail = QStringLiteral("平均缝宽超出当前有效范围 [%1, %2]")
                       .arg(minG)
                       .arg(m_panel->m_st.maxGap());
      return out;
    }
  }
  if (const QString bCode = checkRenderBudget(nullptr, patch.gapPx, &out.detail);
      !bCode.isEmpty()) {
    out.code = bCode;
    return out;
  }

  ++m_internalApplying;
  const auto resetGuard = qScopeGuard([this] { --m_internalApplying; });

  quint32 touched = GNone;
  if (patch.themeId.has_value())
    touched |= GTheme;
  if (patch.spacingMode.has_value())
    touched |= GSpacing;
  if (patch.gapPx.has_value())
    touched |= GGap;
  captureBaseGroups(touched);

  if (patch.themeId.has_value()) {
    const QString tid = wellsection::SectionTheme::byId(*patch.themeId).id;
    if (m_panel->m_themeId != tid)
      out.changed = true;
    m_panel->m_themeId = tid;
    m_panel->m_st.theme = wellsection::SectionTheme::byId(tid);
    if (m_panel->m_scene)
      m_panel->m_scene->setBackgroundBrush(m_panel->m_st.theme.paper);
    if (m_panel->m_header)
      m_panel->m_header->update();
    m_owned |= GTheme;
    m_takenOver &= ~GTheme;
  }
  if (patch.spacingMode.has_value()) {
    if (m_panel->m_spacing != *patch.spacingMode)
      out.changed = true;
    m_panel->m_spacing = *patch.spacingMode;
    m_owned |= GSpacing;
    m_takenOver &= ~GSpacing;
  }
  if (patch.gapPx.has_value()) {
    if (m_panel->m_st.gapPx != *patch.gapPx || m_panel->m_autofit)
      out.changed = true;
    m_panel->m_autofit = false;
    m_panel->m_st.gapPx = *patch.gapPx;
    m_owned |= GGap;
    m_takenOver &= ~GGap;
  }

  if (out.changed) {
    if (patch.spacingMode.has_value() && !patch.gapPx.has_value() && m_panel->m_autofit) {
      m_panel->fitToView();
      ++m_applyLayoutCount;
    } else {
      m_panel->applyLayout();
      ++m_applyLayoutCount;
    }
    m_panel->syncToolbarState();
    m_panel->updateStatus();
  }

  if (m_panel->m_spacing == wellsection::SpacingMode::Proportional) {
    const QStringList unpos =
        wellsection::unpositionedWellNames(m_panel->m_st.wells, m_panel->m_spacing);
    if (!unpos.isEmpty())
      out.warnings << QStringLiteral("未定位井不参与比例间距（已按等距绘制）：%1")
                          .arg(unpos.join(QStringLiteral("、")));
    out.warnings << QStringLiteral("well_xy_display_only：比例仅基于当前 XY 数值，无地面米距实测证明");
  }

  bumpDisplayRevision();
  out.ok = true;
  out.changedGroups = groupNames(touched);
  return out;
}

WellSectionAgentDisplay::ApplyOutcome WellSectionAgentDisplay::applyTracks(
    const QVector<TrackPatch> &patches) {
  ApplyOutcome out;
  if (const QString code = checkMutablePreconditions(QStringLiteral("tracks"), &out.detail);
      !code.isEmpty()) {
    out.code = code;
    return out;
  }
  QVector<TrackProj> next = (m_owned & GTracks) ? m_proj : QVector<TrackProj>();
  if (next.isEmpty()) {
    for (int i = 0; i < m_panel->m_tpl.tracks.size(); ++i) {
      const auto &tr = m_panel->m_tpl.tracks.at(i);
      next.append({i, true, tr.width, tr.curves});
    }
  }
  const QVector<TrackProj> before = next;
  int totalCurves = 0;
  for (const auto &p : next)
    totalCurves += p.curves.size();
  if (totalCurves > ws::kMaxCurveBindings) {
    out.code = QStringLiteral("section_curve_limit_exceeded");
    out.detail = QStringLiteral("图件曲线绑定总数超出 96 条限额");
    return out;
  }

  QVector<int> orderAssign(next.size(), -1);
  QSet<int> orderedItems;
  QSet<int> patchedTracks;
  for (int pi = 0; pi < patches.size(); ++pi) {
    const TrackPatch &tp = patches.at(pi);
    // 同轨重复 patch 会让带 order 的项重复计入 orderedItems 并造成重排越界。
    if (patchedTracks.contains(tp.trackIndex)) {
      out.code = QStringLiteral("duplicate_track_ref");
      out.field = QStringLiteral("tracks.%1.track_ref").arg(pi);
      return out;
    }
    patchedTracks.insert(tp.trackIndex);
    int pos = -1;
    for (int j = 0; j < next.size(); ++j)
      if (next.at(j).baseIndex == tp.trackIndex) {
        pos = j;
        break;
      }
    if (pos < 0) {
      out.code = QStringLiteral("invalid_track_ref");
      out.field = QStringLiteral("tracks.%1.track_ref").arg(pi);
      return out;
    }
    if (tp.widthPx.has_value()) {
      if (*tp.widthPx < ws::kMinTrackWidth || *tp.widthPx > ws::kMaxTrackWidth) {
        out.code = QStringLiteral("argument_out_of_range");
        out.field = QStringLiteral("tracks.%1.width_px").arg(pi);
        return out;
      }
      next[pos].width = *tp.widthPx;
    }
    if (tp.visible.has_value())
      next[pos].visible = *tp.visible;
    if (tp.order.has_value()) {
      const int target = *tp.order;
      if (target < 0 || target >= next.size()) {
        out.code = QStringLiteral("argument_out_of_range");
        out.field = QStringLiteral("tracks.%1.order").arg(pi);
        return out;
      }
      if (orderAssign.at(target) >= 0) {
        out.code = QStringLiteral("duplicate_track_order");
        out.field = QStringLiteral("tracks.%1.order").arg(pi);
        return out;
      }
      orderAssign[target] = pos;
      orderedItems.insert(pos);
    }
    for (int ci = 0; ci < tp.curves.size(); ++ci) {
      const CurvePatch &cp = tp.curves.at(ci);
      if (cp.curveIndex < 0 || cp.curveIndex >= next[pos].curves.size()) {
        out.code = QStringLiteral("invalid_curve_ref");
        out.field = QStringLiteral("tracks.%1.curves.%2.curve_ref").arg(pi).arg(ci);
        return out;
      }
      wellsection::CurveStyle &cs = next[pos].curves[cp.curveIndex];
      for (const wellsection::Well &w : m_panel->m_st.wells) {
        if (matchingCurveCount(w, cs.mnemonic) > 1) {
          out.code = QStringLiteral("ambiguous_curve_binding");
          out.field = QStringLiteral("tracks.%1.curves.%2.curve_ref").arg(pi).arg(ci);
          out.detail = QStringLiteral("井 %1 对曲线 %2 存在同名多绑定，拒绝覆盖")
                           .arg(w.name, cs.mnemonic);
          return out;
        }
      }
      if (cp.min.has_value())
        cs.min = *cp.min;
      if (cp.max.has_value())
        cs.max = *cp.max;
      if (cp.logScale.has_value())
        cs.logScale = *cp.logScale;
      if (cp.color.has_value()) {
        if (!cp.color->isValid()) {
          out.code = QStringLiteral("invalid_color_hex");
          out.field = QStringLiteral("tracks.%1.curves.%2.color").arg(pi).arg(ci);
          return out;
        }
        cs.color = *cp.color;
      }
      if (!std::isfinite(cs.min) || !std::isfinite(cs.max) || !(cs.min < cs.max)) {
        out.code = QStringLiteral("invalid_scale_range");
        out.field = QStringLiteral("tracks.%1.curves.%2.min").arg(pi).arg(ci);
        return out;
      }
      if (cs.logScale && !(cs.min > 0.0)) {
        out.code = QStringLiteral("invalid_log_scale_range");
        out.field = QStringLiteral("tracks.%1.curves.%2.min").arg(pi).arg(ci);
        return out;
      }
    }
  }

  if (!orderedItems.isEmpty()) {
    QVector<TrackProj> reordered(next.size());
    QVector<int> freeSlots;
    for (int s = 0; s < next.size(); ++s) {
      if (orderAssign.at(s) >= 0)
        reordered[s] = next.at(orderAssign.at(s));
      else
        freeSlots.append(s);
    }
    int fi = 0;
    for (int i = 0; i < next.size(); ++i)
      if (!orderedItems.contains(i))
        reordered[freeSlots.at(fi++)] = next.at(i);
    next = std::move(reordered);
  }

  int visibleCount = 0;
  for (const TrackProj &p : next)
    if (p.visible)
      ++visibleCount;
  if (visibleCount == 0) {
    out.code = QStringLiteral("no_visible_tracks");
    out.detail = QStringLiteral("至少须保留一条可见轨道，不能全部隐藏");
    return out;
  }

  if (const QString bCode = checkRenderBudget(&next, std::nullopt, &out.detail);
      !bCode.isEmpty()) {
    out.code = bCode;
    return out;
  }

  bool anyDiff = (before.size() != next.size());
  for (int i = 0; !anyDiff && i < next.size(); ++i) {
    const TrackProj &a = before.at(i);
    const TrackProj &b = next.at(i);
    if (a.baseIndex != b.baseIndex || a.visible != b.visible || a.width != b.width ||
        a.curves.size() != b.curves.size()) {
      anyDiff = true;
      break;
    }
    for (int ci = 0; ci < a.curves.size(); ++ci) {
      const auto &ca = a.curves.at(ci);
      const auto &cb = b.curves.at(ci);
      if (ca.min != cb.min || ca.max != cb.max || ca.logScale != cb.logScale ||
          ca.color != cb.color) {
        anyDiff = true;
        break;
      }
    }
  }

  ++m_internalApplying;
  const auto resetGuard = qScopeGuard([this] { --m_internalApplying; });
  captureBaseGroups(GTracks);
  m_proj = std::move(next);
  m_owned |= GTracks;
  m_takenOver &= ~GTracks;

  if (anyDiff) {
    m_panel->rebuildFiltered();
    ++m_curveVersionBumps;
    m_panel->applyLayout();
    ++m_applyLayoutCount;
    if (m_panel->m_header)
      m_panel->m_header->update();
  }

  bumpDisplayRevision();
  out.ok = true;
  out.changed = anyDiff;
  out.changedGroups = {QStringLiteral("tracks")};
  return out;
}

WellSectionAgentDisplay::ApplyOutcome WellSectionAgentDisplay::applyDatum(
    wellsection::DatumMode mode, const QString &flattenTop) {
  ApplyOutcome out;
  if (const QString code = checkMutablePreconditions(QStringLiteral("datum"), &out.detail);
      !code.isEmpty()) {
    out.code = code;
    return out;
  }
  wellsection::Datum target{mode, mode == wellsection::DatumMode::Flatten ? flattenTop : QString()};
  if (mode == wellsection::DatumMode::Elevation) {
    QStringList missingKb;
    for (const wellsection::Well &w : m_panel->m_st.wells)
      if (!std::isfinite(w.kb))
        missingKb << w.name;
    if (!missingKb.isEmpty()) {
      out.code = QStringLiteral("missing_kb_elevation");
      out.field = QStringLiteral("mode");
      out.detail = QStringLiteral("以下井缺少有限补心海拔（KB），拒绝海拔对齐：%1")
                       .arg(missingKb.join(QStringLiteral("、")));
      return out;
    }
    if (m_panel->m_domain == wellsection::DepthDomain::MD) {
      out.warnings << QStringLiteral("当前处于 MD 域：海拔对齐仅基于 MD-KB 显示偏移，不代表真实 TVD/海拔垂深");
    } else {
      for (const wellsection::Well &w : m_panel->m_st.wells)
        if (w.tvdStatus() != wellsection::TvdStatus::Surveyed) {
          out.code = QStringLiteral("tvd_unverified_for_datum");
          out.detail = QStringLiteral("TVD 域下井 %1 缺少有效测斜，拒绝海拔垂深对齐").arg(w.name);
          return out;
        }
    }
  } else if (mode == wellsection::DatumMode::Flatten) {
    const QVector<DatumCandidate> cands = datumCandidates();
    auto it = std::find_if(cands.begin(), cands.end(), [&](const DatumCandidate &c) {
      return c.topName == flattenTop;
    });
    if (it == cands.end()) {
      out.code = QStringLiteral("invalid_datum_ref");
      out.field = QStringLiteral("datum_ref");
      out.detail = QStringLiteral("拉平候选层顶不在当前有效层顶集合中");
      return out;
    }
    if (!it->eligible) {
      out.code = QStringLiteral("flatten_candidate_ineligible");
      out.field = QStringLiteral("datum_ref");
      out.detail = QStringLiteral("候选层顶 %1 不可唯一拉平（%2）").arg(flattenTop, it->reason);
      return out;
    }
  }
  if (const QString bCode = checkRenderBudget(nullptr, std::nullopt, &out.detail);
      !bCode.isEmpty()) {
    out.code = bCode;
    return out;
  }

  ++m_internalApplying;
  const auto resetGuard = qScopeGuard([this] { --m_internalApplying; });
  captureBaseGroups(GDatum);
  out.changed = (m_panel->m_datum != target);
  m_panel->m_datum = target;
  m_owned |= GDatum;
  m_takenOver &= ~GDatum;

  if (out.changed) {
    m_panel->rebuildFiltered();
    ++m_curveVersionBumps;
    if (m_panel->m_autofit) {
      m_panel->fitToView();
      ++m_applyLayoutCount;
    } else {
      m_panel->applyLayout();
      ++m_applyLayoutCount;
    }
    m_panel->syncToolbarState();
    m_panel->updateStatus();
    m_lastObservedDatum = m_panel->m_datum;
    ++m_frameSerial;
  }
  bumpDisplayRevision();
  out.ok = true;
  out.changedGroups = {QStringLiteral("datum")};
  return out;
}

WellSectionAgentDisplay::ApplyOutcome WellSectionAgentDisplay::applyWindow(
    const WindowRequest &req) {
  ApplyOutcome out;
  if (const QString code = checkMutablePreconditions(QStringLiteral("window"), &out.detail);
      !code.isEmpty()) {
    out.code = code;
    return out;
  }
  if (!isViewportReady()) {
    out.code = QStringLiteral("viewport_not_ready");
    out.detail = QStringLiteral("图件视口未布局或无有效显示深度几何");
    return out;
  }
  const int nWells = m_panel->m_st.wells.size();
  if (req.startWellIndex >= 0) {
    if (req.startWellIndex >= nWells || req.endWellIndex < 0 || req.endWellIndex >= nWells ||
        req.startWellIndex > req.endWellIndex) {
      out.code = QStringLiteral("invalid_well_range");
      out.field = QStringLiteral("start_well_ref");
      out.detail = QStringLiteral("起止井必须属于当前井序且起始不晚于结束");
      return out;
    }
  }
  if (!req.fit) {
    const double winTop = m_panel->m_st.window.top;
    const double winBot = m_panel->m_st.window.base;
    if (req.displayBottom <= winTop || req.displayTop >= winBot) {
      out.code = QStringLiteral("window_outside_section");
      out.field = QStringLiteral("display_top");
      out.detail = QStringLiteral("请求深度区间 [%1, %2] 与图件显示范围 [%3, %4] 完全不相交")
                       .arg(req.displayTop)
                       .arg(req.displayBottom)
                       .arg(winTop)
                       .arg(winBot);
      return out;
    }
  }
  if (const QString bCode = checkRenderBudget(nullptr, std::nullopt, &out.detail);
      !bCode.isEmpty()) {
    out.code = bCode;
    return out;
  }

  ++m_internalApplying;
  const auto resetGuard = qScopeGuard([this] { --m_internalApplying; });
  captureBaseGroups(GWindow);
  m_owned |= GWindow;
  m_takenOver &= ~GWindow;

  const QSize vp = m_panel->m_view->viewport()->size();
  const int vh = qMax(1, vp.height());
  if (req.fit) {
    m_panel->fitToView();
    ++m_applyLayoutCount;
    ++m_curveVersionBumps;
    if (req.startWellIndex >= 0) {
      const int targetX = qMax(0, int(std::floor(m_panel->m_st.columnLeft(req.startWellIndex) -
                                                 m_panel->m_st.margin)));
      m_panel->m_view->horizontalScrollBar()->setValue(targetX);
    }
  } else {
    m_panel->m_autofit = false;
    const double reqSpan = req.displayBottom - req.displayTop;
    const double rawPpm = double(vh) / reqSpan;
    const double boundedPpm = qBound(ws::kMinCustomPxPerMeter, rawPpm, ws::kMaxCustomPxPerMeter);
    if (boundedPpm != rawPpm) {
      out.clamped = true;
      out.clampReason = QStringLiteral("px_per_meter_range_limit");
      out.warnings << QStringLiteral("自定义视窗缩放比率超出 [0.02, 40] px/m 交互上限，已按边界夹取");
    }
    m_panel->m_st.pxPerMeter = boundedPpm;
    ++m_panel->m_st.curveVersion;
    ++m_curveVersionBumps;
    m_panel->applyLayout();
    ++m_applyLayoutCount;

    const double clampedTop = qBound(m_panel->m_st.window.top, req.displayTop, m_panel->m_st.window.base);
    if (clampedTop != req.displayTop || req.displayBottom > m_panel->m_st.window.base + 1e-6) {
      out.clamped = true;
      if (out.clampReason.isEmpty())
        out.clampReason = QStringLiteral("section_depth_bounds");
    }
    const int targetY = qMax(0, int(std::round(m_panel->m_st.yForDisplay(clampedTop))));
    m_panel->m_view->verticalScrollBar()->setValue(targetY);
    if (req.startWellIndex >= 0) {
      const int targetX = qMax(0, int(std::floor(m_panel->m_st.columnLeft(req.startWellIndex) -
                                                 m_panel->m_st.margin)));
      m_panel->m_view->horizontalScrollBar()->setValue(targetX);
    }
  }

  const QRectF visRect = m_panel->m_view->mapToScene(m_panel->m_view->viewport()->rect()).boundingRect();
  out.requestedTop = req.fit ? m_panel->m_st.window.top : req.displayTop;
  out.requestedBottom = req.fit ? m_panel->m_st.window.base : req.displayBottom;
  out.actualTop = m_panel->m_st.displayAtY(visRect.top());
  out.actualBottom = m_panel->m_st.displayAtY(visRect.bottom());
  out.actualPxPerMeter = m_panel->m_st.pxPerMeter;
  out.viewportReady = true;
  out.changed = true;
  bumpDisplayRevision();
  out.ok = true;
  out.changedGroups = {QStringLiteral("window")};
  return out;
}

WellSectionAgentDisplay::ClearOutcome WellSectionAgentDisplay::clearOverrides(quint32 groupMask) {
  ClearOutcome out;
  const quint32 requested = groupMask == 0 ? GAll : groupMask;
  const quint32 toRestore = m_owned & requested;
  const quint32 taken = m_takenOver & requested & ~m_owned;
  out.takenOver = groupNames(taken);
  if (toRestore == GNone) {
    m_takenOver &= ~requested;
    out.changed = false;
    return out;
  }
  out.restored = groupNames(toRestore);
  restoreOwnedInternal(toRestore, true, false);
  m_takenOver &= ~requested;
  bumpDisplayRevision();
  out.changed = true;
  return out;
}

} // namespace wellsectionui

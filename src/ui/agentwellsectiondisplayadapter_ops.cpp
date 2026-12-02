// 层：视图
#include "agentwellsectiondisplayadapter.h"
#include "wellsection/wellsection_agentdisplay.h"
#include "wellsection/wellsectionpanel.h"

#include <QJsonArray>
#include <QJsonObject>
#include <algorithm>
#include <cmath>

namespace ws = paleo::agent::wellsectiondisplay;
using AgentDisplay = wellsectionui::WellSectionAgentDisplay;

namespace {

QJsonObject res(bool ok, const QString &code, const QJsonObject &facts = {}) {
  QJsonObject out;
  out.insert(QStringLiteral("ok"), ok);
  out.insert(QStringLiteral("contract"), QLatin1String(ws::kContract));
  if (!code.isEmpty())
    out.insert(QStringLiteral("code"), code);
  for (auto it = facts.constBegin(); it != facts.constEnd(); ++it)
    out.insert(it.key(), it.value());
  return out;
}

QJsonObject fFact(const QString &field) {
  return QJsonObject{{QStringLiteral("field"), field}};
}

QJsonArray jArr(const QStringList &list) {
  QJsonArray out;
  for (const QString &s : list)
    out.append(s);
  return out;
}

} // namespace

QJsonObject AgentWellSectionDisplayAdapter::inspect(const QString &viewRef,
                                                    const QString &contentRef,
                                                    const QString &stateToken,
                                                    const QJsonObject &request) {
  View *view = nullptr;
  const QJsonObject rejected = precheck(viewRef, contentRef, stateToken, view, true, true);
  if (!view)
    return rejected;
  AgentDisplay *agent = view->panel->agentDisplay();
  const QString kind = request.value(QStringLiteral("kind")).toString();

  int wellIdx = -1;
  if (request.contains(QStringLiteral("well_ref"))) {
    const QString wr = request.value(QStringLiteral("well_ref")).toString();
    if (!view->wellIndexByRef.contains(wr))
      return res(false, QStringLiteral("invalid_well_ref"), fFact(QStringLiteral("well_ref")));
    wellIdx = view->wellIndexByRef.value(wr);
  }
  int gapIdx = -1;
  if (request.contains(QStringLiteral("gap_ref"))) {
    const QString gr = request.value(QStringLiteral("gap_ref")).toString();
    if (!view->gapIndexByRef.contains(gr))
      return res(false, QStringLiteral("invalid_gap_ref"), fFact(QStringLiteral("gap_ref")));
    gapIdx = view->gapIndexByRef.value(gr);
  }
  int trackBaseIdx = -1;
  if (request.contains(QStringLiteral("track_ref"))) {
    const QString tr = request.value(QStringLiteral("track_ref")).toString();
    if (!view->trackBaseByRef.contains(tr))
      return res(false, QStringLiteral("invalid_track_ref"), fFact(QStringLiteral("track_ref")));
    trackBaseIdx = view->trackBaseByRef.value(tr);
  }

  int pageSize = ws::kDefaultInspectPageSize;
  if (request.contains(QStringLiteral("page_size")))
    pageSize = std::clamp(request.value(QStringLiteral("page_size")).toInt(), 1,
                          ws::kMaxInspectPageSize);
  const QString scope = QStringLiteral("inspect:%1:%2:%3:%4")
                            .arg(kind)
                            .arg(wellIdx)
                            .arg(gapIdx)
                            .arg(trackBaseIdx);
  int offset = 0;
  if (request.contains(QStringLiteral("cursor"))) {
    if (!verifyCursor(*view, request.value(QStringLiteral("cursor")).toString(), scope, &offset))
      return res(false, QStringLiteral("stale_cursor"), fFact(QStringLiteral("cursor")));
  }

  AgentDisplay::InspectPage page;
  if (kind == QLatin1String("effective_tops")) {
    const bool incLoaded = request.value(QStringLiteral("include_loaded_tops")).toBool(false);
    page = agent->inspectEffectiveTops(wellIdx, incLoaded, offset, pageSize);
    for (int i = 0; i < page.items.size(); ++i) {
      QJsonObject row = page.items.at(i).toObject();
      const int wi = row.take(QStringLiteral("well_index")).toInt(-1);
      const int ti = row.take(QStringLiteral("top_index")).toInt(-1);
      row.insert(QStringLiteral("well_ref"), view->wellRefs.value(wi));
      row.insert(QStringLiteral("top_ref"), topHandleFor(*view, wi, ti));
      page.items[i] = row;
    }
  } else if (kind == QLatin1String("gap_links")) {
    page = agent->inspectGapLinks(gapIdx, offset, pageSize);
    for (int i = 0; i < page.items.size(); ++i) {
      QJsonObject row = page.items.at(i).toObject();
      const int gi = row.take(QStringLiteral("gap_index")).toInt(-1);
      row.insert(QStringLiteral("gap_ref"), view->gapRefs.value(gi));
      row.insert(QStringLiteral("left_well_ref"), view->wellRefs.value(gi));
      row.insert(QStringLiteral("right_well_ref"), view->wellRefs.value(gi + 1));
      page.items[i] = row;
    }
  } else {
    page = agent->inspectCurveAvailability(wellIdx, trackBaseIdx, offset, pageSize);
    for (int i = 0; i < page.items.size(); ++i) {
      QJsonObject row = page.items.at(i).toObject();
      const int wi = row.take(QStringLiteral("well_index")).toInt(-1);
      const int bti = row.take(QStringLiteral("base_track_index")).toInt(-1);
      row.insert(QStringLiteral("well_ref"), view->wellRefs.value(wi));
      row.insert(QStringLiteral("track_ref"), view->trackRefs.value(bti));
      page.items[i] = row;
    }
  }

  if (!page.ok)
    return res(false, page.code, {{QStringLiteral("detail"), sanitizeText(page.detail)}});

  QJsonObject out{{QStringLiteral("kind"), kind},
                  {QStringLiteral("items"), page.items},
                  {QStringLiteral("has_more"), page.hasMore},
                  {QStringLiteral("meta"), page.meta},
                  {QStringLiteral("frame_ref"), frameRefFor(*view)},
                  {QStringLiteral("state_token"), tokenFor(*view)}};
  out.insert(QStringLiteral("next_cursor"),
             page.hasMore ? QJsonValue(signCursor(*view, scope, page.nextOffset))
                          : QJsonValue(QJsonValue::Null));
  return res(true, QString(), out);
}

QJsonObject AgentWellSectionDisplayAdapter::setLayout(const QString &viewRef,
                                                      const QString &contentRef,
                                                      const QString &stateToken,
                                                      const QJsonObject &patch) {
  View *view = nullptr;
  const QJsonObject rejected = precheck(viewRef, contentRef, stateToken, view, true, true);
  if (!view)
    return rejected;
  AgentDisplay::LayoutPatch lp;
  if (patch.contains(QStringLiteral("theme_id")))
    lp.themeId = patch.value(QStringLiteral("theme_id")).toString();
  if (patch.contains(QStringLiteral("spacing_mode"))) {
    lp.spacingMode = patch.value(QStringLiteral("spacing_mode")).toString() ==
                             QLatin1String("proportional")
                         ? wellsection::SpacingMode::Proportional
                         : wellsection::SpacingMode::Equal;
  }
  if (patch.contains(QStringLiteral("gap_px")))
    lp.gapPx = patch.value(QStringLiteral("gap_px")).toDouble();

  const AgentDisplay::ApplyOutcome app = view->panel->agentDisplay()->applyLayout(lp);
  if (!app.ok) {
    QJsonObject facts{{QStringLiteral("detail"), sanitizeText(app.detail)}};
    if (!app.field.isEmpty())
      facts.insert(QStringLiteral("field"), app.field);
    return res(false, app.code, facts);
  }
  return res(true, QString(),
             {{QStringLiteral("status"),
               app.changed ? QStringLiteral("applied") : QStringLiteral("unchanged")},
              {QStringLiteral("changed"), jArr(app.changedGroups)},
              {QStringLiteral("readback"), buildReadbackJson(*view)},
              {QStringLiteral("presentation"), presentationOf(*view)},
              {QStringLiteral("warnings"), jArr(app.warnings)},
              {QStringLiteral("state_token"), tokenFor(*view)}});
}

QJsonObject AgentWellSectionDisplayAdapter::setTracks(const QString &viewRef,
                                                      const QString &contentRef,
                                                      const QString &stateToken,
                                                      const QJsonObject &request) {
  View *view = nullptr;
  const QJsonObject rejected = precheck(viewRef, contentRef, stateToken, view, true, true);
  if (!view)
    return rejected;
  QVector<AgentDisplay::TrackPatch> patches;
  const QJsonArray arr = request.value(QStringLiteral("tracks")).toArray();
  for (int ti = 0; ti < arr.size(); ++ti) {
    const QJsonObject to = arr.at(ti).toObject();
    const QString tref = to.value(QStringLiteral("track_ref")).toString();
    if (!view->trackBaseByRef.contains(tref))
      return res(false, QStringLiteral("invalid_track_ref"),
                 fFact(QStringLiteral("tracks.%1.track_ref").arg(ti)));
    AgentDisplay::TrackPatch tp;
    tp.trackIndex = view->trackBaseByRef.value(tref);
    if (to.contains(QStringLiteral("width_px")))
      tp.widthPx = to.value(QStringLiteral("width_px")).toInt();
    if (to.contains(QStringLiteral("visible")))
      tp.visible = to.value(QStringLiteral("visible")).toBool();
    if (to.contains(QStringLiteral("order")))
      tp.order = to.value(QStringLiteral("order")).toInt();
    if (to.contains(QStringLiteral("curves"))) {
      const QJsonArray carr = to.value(QStringLiteral("curves")).toArray();
      for (int ci = 0; ci < carr.size(); ++ci) {
        const QJsonObject co = carr.at(ci).toObject();
        const QString cref = co.value(QStringLiteral("curve_ref")).toString();
        if (!view->curveTargetByRef.contains(cref))
          return res(false, QStringLiteral("invalid_curve_ref"),
                     fFact(QStringLiteral("tracks.%1.curves.%2.curve_ref").arg(ti).arg(ci)));
        const auto target = view->curveTargetByRef.value(cref);
        if (target.first != tp.trackIndex)
          return res(false, QStringLiteral("curve_track_mismatch"),
                     fFact(QStringLiteral("tracks.%1.curves.%2.curve_ref").arg(ti).arg(ci)));
        AgentDisplay::CurvePatch cp;
        cp.curveIndex = target.second;
        if (co.contains(QStringLiteral("min")))
          cp.min = co.value(QStringLiteral("min")).toDouble();
        if (co.contains(QStringLiteral("max")))
          cp.max = co.value(QStringLiteral("max")).toDouble();
        if (co.contains(QStringLiteral("log_scale")))
          cp.logScale = co.value(QStringLiteral("log_scale")).toBool();
        if (co.contains(QStringLiteral("color")))
          cp.color = QColor::fromString(co.value(QStringLiteral("color")).toString());
        tp.curves.append(cp);
      }
    }
    patches.append(tp);
  }

  const AgentDisplay::ApplyOutcome app = view->panel->agentDisplay()->applyTracks(patches);
  if (!app.ok) {
    QJsonObject facts{{QStringLiteral("detail"), sanitizeText(app.detail)}};
    if (!app.field.isEmpty())
      facts.insert(QStringLiteral("field"), app.field);
    return res(false, app.code, facts);
  }
  return res(true, QString(),
             {{QStringLiteral("status"),
               app.changed ? QStringLiteral("applied") : QStringLiteral("unchanged")},
              {QStringLiteral("changed"), jArr(app.changedGroups)},
              {QStringLiteral("readback"), buildReadbackJson(*view)},
              {QStringLiteral("presentation"), presentationOf(*view)},
              {QStringLiteral("warnings"), jArr(app.warnings)},
              {QStringLiteral("state_token"), tokenFor(*view)}});
}

QJsonObject AgentWellSectionDisplayAdapter::setDatum(const QString &viewRef,
                                                     const QString &contentRef,
                                                     const QString &stateToken,
                                                     const QJsonObject &request) {
  View *view = nullptr;
  const QJsonObject rejected = precheck(viewRef, contentRef, stateToken, view, true, true);
  if (!view)
    return rejected;
  const QString modeStr = request.value(QStringLiteral("mode")).toString();
  wellsection::DatumMode mode = wellsection::DatumMode::Depth;
  QString flattenTop;
  if (modeStr == QLatin1String("elevation")) {
    mode = wellsection::DatumMode::Elevation;
  } else if (modeStr == QLatin1String("flatten")) {
    mode = wellsection::DatumMode::Flatten;
    const QString dref = request.value(QStringLiteral("datum_ref")).toString();
    if (!view->datumTopByRef.contains(dref))
      return res(false, QStringLiteral("invalid_datum_ref"), fFact(QStringLiteral("datum_ref")));
    flattenTop = view->datumTopByRef.value(dref);
  }
  const AgentDisplay::ApplyOutcome app = view->panel->agentDisplay()->applyDatum(mode, flattenTop);
  if (!app.ok) {
    QJsonObject facts{{QStringLiteral("detail"), sanitizeText(app.detail)}};
    if (!app.field.isEmpty())
      facts.insert(QStringLiteral("field"), app.field);
    return res(false, app.code, facts);
  }
  QJsonObject out{{QStringLiteral("status"),
                   app.changed ? QStringLiteral("applied") : QStringLiteral("unchanged")},
                  {QStringLiteral("readback"), buildReadbackJson(*view)},
                  {QStringLiteral("frame_ref"), frameRefFor(*view)},
                  {QStringLiteral("presentation"), presentationOf(*view)},
                  {QStringLiteral("warnings"), jArr(app.warnings)},
                  {QStringLiteral("state_token"), tokenFor(*view)}};
  if (mode == wellsection::DatumMode::Flatten) {
    QJsonArray anchors;
    const auto &st = view->panel->renderState();
    for (int i = 0; i < st.wells.size() && i < ws::kMaxWells; ++i) {
      const double md = st.wells.at(i).topMd(flattenTop);
      const double disp = st.displayOfMd(i, md);
      const double sy = st.yForMd(i, md);
      anchors.append(QJsonObject{
          {QStringLiteral("well_ref"), view->wellRefs.value(i)},
          {QStringLiteral("raw_md_m"), std::isfinite(md) ? QJsonValue(md) : QJsonValue::Null},
          {QStringLiteral("display_depth_m"),
           std::isfinite(disp) ? QJsonValue(disp) : QJsonValue::Null},
          {QStringLiteral("scene_y"), std::isfinite(sy) ? QJsonValue(sy) : QJsonValue::Null}});
    }
    out.insert(QStringLiteral("anchor_verification"), anchors);
  }
  return res(true, QString(), out);
}

QJsonObject AgentWellSectionDisplayAdapter::setWindow(const QString &viewRef,
                                                      const QString &contentRef,
                                                      const QString &stateToken,
                                                      const QJsonObject &request) {
  View *view = nullptr;
  const QJsonObject rejected = precheck(viewRef, contentRef, stateToken, view, true, true);
  if (!view)
    return rejected;
  if (request.contains(QStringLiteral("frame_ref"))) {
    if (request.value(QStringLiteral("frame_ref")).toString() != frameRefFor(*view))
      return res(false, QStringLiteral("stale_frame_ref"), fFact(QStringLiteral("frame_ref")));
  }
  AgentDisplay::WindowRequest wr;
  wr.fit = request.value(QStringLiteral("mode")).toString() == QLatin1String("fit");
  if (!wr.fit) {
    wr.displayTop = request.value(QStringLiteral("display_top")).toDouble();
    wr.displayBottom = request.value(QStringLiteral("display_bottom")).toDouble();
  }
  if (request.contains(QStringLiteral("start_well_ref"))) {
    const QString sw = request.value(QStringLiteral("start_well_ref")).toString();
    const QString ew = request.value(QStringLiteral("end_well_ref")).toString();
    if (!view->wellIndexByRef.contains(sw))
      return res(false, QStringLiteral("invalid_well_ref"), fFact(QStringLiteral("start_well_ref")));
    if (!view->wellIndexByRef.contains(ew))
      return res(false, QStringLiteral("invalid_well_ref"), fFact(QStringLiteral("end_well_ref")));
    wr.startWellIndex = view->wellIndexByRef.value(sw);
    wr.endWellIndex = view->wellIndexByRef.value(ew);
  }

  const AgentDisplay::ApplyOutcome app = view->panel->agentDisplay()->applyWindow(wr);
  if (!app.ok) {
    QJsonObject facts{{QStringLiteral("detail"), sanitizeText(app.detail)},
                      {QStringLiteral("viewport_ready"),
                       view->panel->agentDisplay()->isViewportReady()}};
    if (!app.field.isEmpty())
      facts.insert(QStringLiteral("field"), app.field);
    return res(false, app.code, facts);
  }
  return res(true, QString(),
             {{QStringLiteral("status"), QStringLiteral("applied")},
              {QStringLiteral("requested"),
               QJsonObject{{QStringLiteral("mode"), wr.fit ? QStringLiteral("fit")
                                                           : QStringLiteral("window")},
                           {QStringLiteral("display_top_m"), app.requestedTop},
                           {QStringLiteral("display_bottom_m"), app.requestedBottom}}},
              {QStringLiteral("actual"),
               QJsonObject{{QStringLiteral("visible_top_m"), app.actualTop},
                           {QStringLiteral("visible_bottom_m"), app.actualBottom},
                           {QStringLiteral("px_per_meter"), app.actualPxPerMeter},
                           {QStringLiteral("frame_ref"), frameRefFor(*view)},
                           {QStringLiteral("visible_well_refs"), visibleWellRefs(*view)}}},
              {QStringLiteral("clamped"), app.clamped},
              {QStringLiteral("clamp_reason"), app.clampReason},
              {QStringLiteral("viewport_ready"), app.viewportReady},
              {QStringLiteral("presentation"), presentationOf(*view)},
              {QStringLiteral("warnings"), jArr(app.warnings)},
              {QStringLiteral("state_token"), tokenFor(*view)}});
}

QJsonObject AgentWellSectionDisplayAdapter::clearOverrides(const QString &viewRef,
                                                           const QString &contentRef,
                                                           const QString &stateToken,
                                                           const QJsonObject &request) {
  View *view = nullptr;
  const QJsonObject rejected = precheck(viewRef, contentRef, stateToken, view, true, true);
  if (!view)
    return rejected;
  quint32 mask = 0;
  if (request.contains(QStringLiteral("groups"))) {
    for (const QJsonValue &gv : request.value(QStringLiteral("groups")).toArray()) {
      const QString g = gv.toString();
      if (g == QLatin1String("theme"))
        mask |= AgentDisplay::GTheme;
      else if (g == QLatin1String("spacing"))
        mask |= AgentDisplay::GSpacing;
      else if (g == QLatin1String("gap"))
        mask |= AgentDisplay::GGap;
      else if (g == QLatin1String("tracks"))
        mask |= AgentDisplay::GTracks;
      else if (g == QLatin1String("datum"))
        mask |= AgentDisplay::GDatum;
      else if (g == QLatin1String("window"))
        mask |= AgentDisplay::GWindow;
    }
  }
  const AgentDisplay::ClearOutcome cleared = view->panel->agentDisplay()->clearOverrides(mask);
  return res(true, QString(),
             {{QStringLiteral("status"), cleared.changed ? QStringLiteral("cleared")
                                                         : QStringLiteral("no_change")},
              {QStringLiteral("restored"), jArr(cleared.restored)},
              {QStringLiteral("taken_over"), jArr(cleared.takenOver)},
              {QStringLiteral("readback"), buildReadbackJson(*view)},
              {QStringLiteral("frame_ref"), frameRefFor(*view)},
              {QStringLiteral("state_token"), tokenFor(*view)}});
}

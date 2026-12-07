// 层：视图
#include "agentwellsectiondisplayadapter.h"
#include "services/agentnavigationaccess.h"
#include "wellsection/wellsection_agentdisplay.h"
#include "wellsection/wellsectionpanel.h"
#include "workspacedockdocuments.h"

#include <QCryptographicHash>
#include <QEvent>
#include <QHash>
#include <QJsonArray>
#include <QPair>
#include <QRegularExpression>
#include <QScrollBar>
#include <QTimer>
#include <QUuid>
#include <algorithm>
#include <cmath>

namespace ws = paleo::agent::wellsectiondisplay;
using AgentDisplay = wellsectionui::WellSectionAgentDisplay;

namespace {

QString randomHex(int digits) {
  QByteArray hex;
  while (hex.size() < digits)
    hex += QUuid::createUuid().toByteArray(QUuid::Id128);
  return QString::fromLatin1(hex.left(digits));
}

QJsonObject result(bool ok, const QString &code, const QJsonObject &facts = {}) {
  QJsonObject out;
  out.insert(QStringLiteral("ok"), ok);
  out.insert(QStringLiteral("contract"), QLatin1String(ws::kContract));
  if (!code.isEmpty())
    out.insert(QStringLiteral("code"), code);
  for (auto it = facts.constBegin(); it != facts.constEnd(); ++it)
    out.insert(it.key(), it.value());
  return out;
}

QJsonObject fieldFact(const QString &field) {
  return QJsonObject{{QStringLiteral("field"), field}};
}

QJsonArray jsonArray(const QStringList &values) {
  QJsonArray out;
  for (const QString &v : values)
    out.append(v);
  return out;
}

QString cleanText(const QString &text) {
  return AgentWellSectionDisplayAdapter::sanitizeText(text).left(ws::kMaxTextLength);
}

QString datumModeKey(wellsection::DatumMode m) {
  switch (m) {
  case wellsection::DatumMode::Depth:
    return QStringLiteral("depth");
  case wellsection::DatumMode::Elevation:
    return QStringLiteral("elevation");
  case wellsection::DatumMode::Flatten:
    return QStringLiteral("flatten");
  }
  return QStringLiteral("depth");
}

QString spacingKey(wellsection::SpacingMode m) {
  return m == wellsection::SpacingMode::Proportional ? QStringLiteral("proportional")
                                                     : QStringLiteral("equal");
}

QString domainKey(wellsection::DepthDomain d) {
  return d == wellsection::DepthDomain::TVD ? QStringLiteral("TVD") : QStringLiteral("MD");
}

QString trackKindKey(wellsection::TrackKind k) {
  switch (k) {
  case wellsection::TrackKind::Zone:
    return QStringLiteral("zone");
  case wellsection::TrackKind::Curve:
    return QStringLiteral("curve");
  case wellsection::TrackKind::Depth:
    return QStringLiteral("depth");
  case wellsection::TrackKind::Lithology:
    return QStringLiteral("lithology");
  case wellsection::TrackKind::Facies:
    return QStringLiteral("facies");
  case wellsection::TrackKind::Image:
    return QStringLiteral("image");
  case wellsection::TrackKind::Cycle:
    return QStringLiteral("cycle");
  }
  return QStringLiteral("curve");
}

QString stateOf(const WellSectionPanel *panel, const AgentDisplay *agent) {
  if (panel->isBusy())
    return QStringLiteral("busy");
  if (panel->wells().isEmpty())
    return QStringLiteral("empty");
  Q_UNUSED(agent);
  return QStringLiteral("ready");
}

} // namespace

AgentWellSectionDisplayAdapter::AgentWellSectionDisplayAdapter(QWidget *hostWidget,
                                                               WellSectionPanel *panel,
                                                               QObject *parent)
    : QObject(parent) {
  m_pepper = QUuid::createUuid().toByteArray(QUuid::Id128) +
             QUuid::createUuid().toByteArray(QUuid::Id128);
  registerPanel(hostWidget, panel);
}

AgentWellSectionDisplayAdapter::~AgentWellSectionDisplayAdapter() {
  for (View *v : std::as_const(m_views))
    delete v;
}

QString AgentWellSectionDisplayAdapter::sanitizeText(const QString &text) {
  static const QRegularExpression windowsPath(QStringLiteral(
      R"((?:[A-Za-z]:[\\/]|\\\\)(?:[^\\/:\x22<>|\n]*?[\\/])*[^\\/\s\x22<>|\n]*)"));
  QString folded = text;
  folded.replace(windowsPath, QStringLiteral("[path]"));
  return paleo::agent::navigation::sanitizeModelText(folded);
}

QString AgentWellSectionDisplayAdapter::unavailabilityReason(const QString &) const {
  for (View *v : std::as_const(m_views))
    if (!v->panel.isNull())
      return {};
  return QStringLiteral("wellsection_display_provider_unavailable");
}

void AgentWellSectionDisplayAdapter::registerPanel(QWidget *hostWidget, WellSectionPanel *panel) {
  if (!panel)
    return;
  for (View *v : std::as_const(m_views))
    if (v->panel == panel)
      return;
  if (m_views.size() >= ws::kMaxViews)
    return;
  QWidget *watched = hostWidget ? hostWidget : static_cast<QWidget *>(panel);
  auto *v = new View;
  v->hostWidget = watched;
  v->panel = panel;
  v->viewRef = QStringLiteral("xv-") + randomHex(ws::kHandleHexLength);
  const auto document = WorkspaceDockDocuments::stateFor(panel);
  v->documentOpen = document.open;
  v->documentGeneration = document.generation;
  v->lastVisible = viewVisible(*v);
  watched->installEventFilter(this);
  if (watched != panel)
    panel->installEventFilter(this);
  panel->agentDisplay();
  m_views.append(v);
}

bool AgentWellSectionDisplayAdapter::eventFilter(QObject *watched, QEvent *event) {
  const QEvent::Type t = event->type();
  if (t != QEvent::Show && t != QEvent::Hide && t != QEvent::Close)
    return QObject::eventFilter(watched, event);
  for (View *view : std::as_const(m_views)) {
    if (view->hostWidget != watched && view->panel != watched)
      continue;
    const QPointer<WellSectionPanel> panel = view->panel;
    if (t == QEvent::Close && panel && panel->agentDisplayIfCreated())
      panel->agentDisplayIfCreated()->onClose();
    const auto observe = [this, panel] {
      if (!panel)
        return;
      for (View *candidate : std::as_const(m_views)) {
        if (candidate->panel == panel) {
          observeVisibility(*candidate);
          break;
        }
      }
    };
    if (panel && !WorkspaceDockDocuments::stateFor(panel).open)
      observe(); // 原生停靠（含提升后释放）：保留每次 Hide/Show 的同步语义
    else
      QTimer::singleShot(0, this, observe); // 中央标签：读取切换后的最终状态
    break;
  }
  return QObject::eventFilter(watched, event);
}

void AgentWellSectionDisplayAdapter::syncViews() {
  for (int i = m_views.size() - 1; i >= 0; --i)
    if (m_views.at(i)->panel.isNull())
      delete m_views.takeAt(i);
}

AgentWellSectionDisplayAdapter::View *
AgentWellSectionDisplayAdapter::viewByRef(const QString &viewRef) {
  for (View *v : std::as_const(m_views))
    if (v->viewRef == viewRef)
      return v;
  return nullptr;
}

bool AgentWellSectionDisplayAdapter::viewVisible(const View &view) const
{
  if (!view.panel)
    return false;
  return WorkspaceDockDocuments::stateFor(view.panel).visible;
}

void AgentWellSectionDisplayAdapter::invalidateLifetime(View &view) {
  view.viewRef = QStringLiteral("xv-") + randomHex(ws::kHandleHexLength);
  view.contentRef.clear();
  view.frameRef.clear();
  view.contentSerial = 0;
  view.frameSerial = 0;
  view.wellRefs.clear();
  view.wellIndexByRef.clear();
  view.trackRefs.clear();
  view.trackBaseByRef.clear();
  view.curveRefs.clear();
  view.curveTargetByRef.clear();
  view.gapRefs.clear();
  view.gapIndexByRef.clear();
  view.datumTopByRef.clear();
  view.datumRefByTop.clear();
  view.topRefByKey.clear();
}

void AgentWellSectionDisplayAdapter::observeVisibility(View &view) {
  if (!view.panel)
    return;
  const auto document = WorkspaceDockDocuments::stateFor(view.panel);
  const bool lifetimeChanged = document.generation != view.documentGeneration ||
                               document.open != view.documentOpen;
  const bool native = !document.open;
  if (lifetimeChanged || (native && document.visible && !view.lastVisible))
    invalidateLifetime(view);
  view.lastVisible = document.visible;
  view.documentOpen = document.open;
  view.documentGeneration = document.generation;
}

void AgentWellSectionDisplayAdapter::syncContentHandles(View &view) {
  if (!view.panel)
    return;
  AgentDisplay *agent = view.panel->agentDisplay();
  if (view.panel->wells().isEmpty()) {
    view.contentRef.clear();
    view.frameRef.clear();
    view.contentSerial = 0;
    view.frameSerial = 0;
    view.wellRefs.clear();
    view.wellIndexByRef.clear();
    view.trackRefs.clear();
    view.trackBaseByRef.clear();
    view.curveRefs.clear();
    view.curveTargetByRef.clear();
    view.gapRefs.clear();
    view.gapIndexByRef.clear();
    view.datumTopByRef.clear();
    view.datumRefByTop.clear();
    view.topRefByKey.clear();
    return;
  }
  if (view.contentRef.isEmpty() || view.contentSerial != agent->contentSerial()) {
    view.contentSerial = agent->contentSerial();
    view.contentRef = QStringLiteral("xc-") + randomHex(ws::kHandleHexLength);
    view.wellRefs.clear();
    view.wellIndexByRef.clear();
    view.trackRefs.clear();
    view.trackBaseByRef.clear();
    view.curveRefs.clear();
    view.curveTargetByRef.clear();
    view.gapRefs.clear();
    view.gapIndexByRef.clear();
    view.datumTopByRef.clear();
    view.datumRefByTop.clear();
    view.topRefByKey.clear();

    const int nWells = view.panel->renderState().wells.size();
    for (int i = 0; i < nWells; ++i) {
      const QString wr = QStringLiteral("xw-") + randomHex(ws::kHandleHexLength);
      view.wellRefs.append(wr);
      view.wellIndexByRef.insert(wr, i);
      if (i + 1 < nWells) {
        const QString gr = QStringLiteral("xg-") + randomHex(ws::kHandleHexLength);
        view.gapRefs.append(gr);
        view.gapIndexByRef.insert(gr, i);
      }
    }
    const auto baseTracks = view.panel->sectionTemplate().tracks;
    for (int ti = 0; ti < baseTracks.size(); ++ti) {
      const QString tr = QStringLiteral("xt-") + randomHex(ws::kHandleHexLength);
      view.trackRefs.append(tr);
      view.trackBaseByRef.insert(tr, ti);
      QStringList cList;
      for (int ci = 0; ci < baseTracks.at(ti).curves.size(); ++ci) {
        const QString cr = QStringLiteral("xu-") + randomHex(ws::kHandleHexLength);
        cList.append(cr);
        view.curveTargetByRef.insert(cr, qMakePair(ti, ci));
      }
      view.curveRefs.append(cList);
    }
    for (const auto &dc : agent->datumCandidates()) {
      if (dc.eligible) {
        const QString dr = QStringLiteral("xd-") + randomHex(ws::kHandleHexLength);
        view.datumTopByRef.insert(dr, dc.topName);
        view.datumRefByTop.insert(dc.topName, dr);
      }
    }
  }
  if (view.frameRef.isEmpty() || view.frameSerial != agent->frameSerial()) {
    view.frameSerial = agent->frameSerial();
    view.frameRef = QStringLiteral("xf-") + randomHex(ws::kHandleHexLength);
  }
}

QString AgentWellSectionDisplayAdapter::contentRefFor(View &view) {
  syncContentHandles(view);
  return view.contentRef;
}

QString AgentWellSectionDisplayAdapter::frameRefFor(View &view) {
  syncContentHandles(view);
  return view.frameRef;
}

QString AgentWellSectionDisplayAdapter::topHandleFor(View &view, int wellIdx, int topIdx) {
  const QPair<int, int> key(wellIdx, topIdx);
  auto it = view.topRefByKey.constFind(key);
  if (it != view.topRefByKey.constEnd())
    return it.value();
  const QString ref = QStringLiteral("xp-") + randomHex(ws::kHandleHexLength);
  view.topRefByKey.insert(key, ref);
  return ref;
}

QString AgentWellSectionDisplayAdapter::tokenFor(View &view) const {
  AgentDisplay *agent = view.panel->agentDisplay();
  const QByteArray source = m_pepper + '|' + view.viewRef.toUtf8() + '|' +
                            QByteArray::number(agent->contentSerial()) + '|' +
                            QByteArray::number(agent->displayRevision());
  return QString::fromLatin1(
      QCryptographicHash::hash(source, QCryptographicHash::Sha256).toHex().left(ws::kStateTokenHexLength));
}

QString AgentWellSectionDisplayAdapter::presentationOf(const View &view) const {
  if (!view.panel)
    return QStringLiteral("hidden");
  if (view.panel->isBusy())
    return QStringLiteral("pending");
  return view.lastVisible ? QStringLiteral("presented") : QStringLiteral("hidden");
}

QString AgentWellSectionDisplayAdapter::signCursor(const View &view, const QString &scope,
                                                   int offset) const {
  AgentDisplay *agent = view.panel->agentDisplay();
  const QByteArray raw = m_pepper + '|' + view.viewRef.toUtf8() + '|' +
                         view.contentRef.toUtf8() + '|' +
                         QByteArray::number(agent->contentSerial()) + '|' +
                         QByteArray::number(agent->displayRevision()) + '|' +
                         scope.toUtf8() + '|' + QByteArray::number(offset);
  const QString sig = QString::fromLatin1(
      QCryptographicHash::hash(raw, QCryptographicHash::Sha256).toHex().left(16));
  return sig + QLatin1Char('.') + QString::number(offset);
}

bool AgentWellSectionDisplayAdapter::verifyCursor(const View &view, const QString &cursor,
                                                  const QString &scope, int *offset) const {
  const int dot = cursor.indexOf(QLatin1Char('.'));
  if (dot <= 0)
    return false;
  bool ok = false;
  const int off = cursor.mid(dot + 1).toInt(&ok);
  if (!ok || off < 0)
    return false;
  if (signCursor(view, scope, off) != cursor)
    return false;
  if (offset)
    *offset = off;
  return true;
}

QJsonObject AgentWellSectionDisplayAdapter::precheck(const QString &viewRef,
                                                     const QString &contentRef,
                                                     const QString &stateToken, View *&view,
                                                     bool checkContent, bool requireToken) {
  view = nullptr;
  syncViews();
  View *found = viewByRef(viewRef);
  if (!found)
    return result(false, QStringLiteral("invalid_view_ref"), fieldFact(QStringLiteral("view_ref")));
  observeVisibility(*found);
  if (found->viewRef != viewRef)
    return result(false, QStringLiteral("invalid_view_ref"), fieldFact(QStringLiteral("view_ref")));
  if (checkContent) {
    const QString current = contentRefFor(*found);
    if (current.isEmpty())
      return result(false, QStringLiteral("no_content"),
                    {{QStringLiteral("status"),
                      found->panel->isBusy() ? QStringLiteral("busy") : QStringLiteral("empty")}});
    if (current != contentRef)
      return result(false, QStringLiteral("invalid_content_ref"),
                    fieldFact(QStringLiteral("content_ref")));
  }
  if (requireToken && tokenFor(*found) != stateToken)
    return result(false, QStringLiteral("state_stale"), fieldFact(QStringLiteral("state_token")));
  view = found;
  return {};
}

QJsonObject AgentWellSectionDisplayAdapter::list(const QJsonObject &request) {
  syncViews();
  if (m_views.isEmpty())
    return result(false, QStringLiteral("wellsection_display_provider_unavailable"));
  for (View *v : std::as_const(m_views))
    if (v->panel) observeVisibility(*v); // 先稳定生命周期，再签列表游标
  QStringList refs;
  for (View *v : std::as_const(m_views))
    refs << v->viewRef;
  const QByteArray listSeed = m_pepper + '|' + refs.join(QLatin1Char(',')).toUtf8() + '|';
  const auto signListCursor = [&](int off) {
    const QString sig = QString::fromLatin1(
        QCryptographicHash::hash(listSeed + QByteArray::number(off), QCryptographicHash::Sha256)
            .toHex()
            .left(12));
    return sig + QLatin1Char('.') + QString::number(off);
  };
  int pageSize = ws::kMaxPageSize;
  if (request.contains(QStringLiteral("page_size")))
    pageSize = std::clamp(request.value(QStringLiteral("page_size")).toInt(), 1, ws::kMaxPageSize);
  int offset = 0;
  if (request.contains(QStringLiteral("cursor"))) {
    const QString cur = request.value(QStringLiteral("cursor")).toString();
    const int dot = cur.indexOf(QLatin1Char('.'));
    bool ok = false;
    offset = dot > 0 ? cur.mid(dot + 1).toInt(&ok) : 0;
    if (dot <= 0 || !ok || offset < 0 || offset > m_views.size() ||
        signListCursor(offset) != cur)
      return result(false, QStringLiteral("stale_cursor"), fieldFact(QStringLiteral("cursor")));
  }
  QJsonArray views;
  const int end = int(std::min<qsizetype>(m_views.size(), qsizetype(offset) + pageSize));
  for (int i = offset; i < end; ++i) {
    View *v = m_views.at(i);
    AgentDisplay *agent = v->panel->agentDisplay();
    const QString cref = contentRefFor(*v);
    const QStringList blockers = agent->displayBlockerCodes();
    QJsonObject item{{QStringLiteral("view_ref"), v->viewRef},
                     {QStringLiteral("visible"), v->lastVisible},
                     {QStringLiteral("presentation"), presentationOf(*v)},
                     {QStringLiteral("state"), stateOf(v->panel, agent)},
                     {QStringLiteral("well_count"), v->panel->wells().size()},
                     {QStringLiteral("requested_well_count"), v->panel->wellIds().size()},
                     {QStringLiteral("supported"), blockers.isEmpty()},
                     {QStringLiteral("unsupported_reasons"), jsonArray(blockers)},
                     {QStringLiteral("agent_overrides"),
                      int(AgentDisplay::groupNames(agent->ownedGroups()).size())}};
    item.insert(QStringLiteral("content_ref"),
                cref.isEmpty() ? QJsonValue(QJsonValue::Null) : QJsonValue(cref));
    views.append(item);
  }
  const bool hasMore = end < m_views.size();
  QJsonObject out = result(true, QString(), {{QStringLiteral("views"), views},
                                              {QStringLiteral("has_more"), hasMore},
                                              {QStringLiteral("total_count"), m_views.size()}});
  out.insert(QStringLiteral("next_cursor"),
             hasMore ? QJsonValue(signListCursor(end)) : QJsonValue(QJsonValue::Null));
  return out;
}

QJsonObject AgentWellSectionDisplayAdapter::buildWellsPage(View &view, int offset, int limit) const {
  const auto &wells = view.panel->renderState().wells;
  const int end = int(std::min<qsizetype>(wells.size(), qsizetype(offset) + limit));
  QJsonArray items;
  for (int i = offset; i < end; ++i) {
    const wellsection::Well &w = wells.at(i);
    QJsonObject item{
        {QStringLiteral("well_ref"), view.wellRefs.value(i)},
        {QStringLiteral("well_index"), i},
        {QStringLiteral("well_id"), w.id},
        {QStringLiteral("name"), cleanText(w.name)},
        {QStringLiteral("has_coordinates"), w.hasCoordinates()},
        {QStringLiteral("kb_m"), std::isfinite(w.kb) ? QJsonValue(w.kb) : QJsonValue::Null},
        {QStringLiteral("tvd_status"),
         w.tvdStatus() == wellsection::TvdStatus::Surveyed
             ? QStringLiteral("surveyed")
             : (w.tvdStatus() == wellsection::TvdStatus::NoSurvey ? QStringLiteral("no_survey")
                                                                  : QStringLiteral("broken_survey"))},
        {QStringLiteral("has_time_depth"), w.timeDepth.has_value()},
        {QStringLiteral("top_count"), w.tops.size()},
        {QStringLiteral("curve_count"), w.curves.size()},
        {QStringLiteral("provenance_status"), QStringLiteral("display_snapshot_unverified")}};
    items.append(item);
  }
  const bool hasMore = end < wells.size();
  QJsonObject page{{QStringLiteral("section_page"), QStringLiteral("wells")},
                   {QStringLiteral("items"), items},
                   {QStringLiteral("total"), wells.size()},
                   {QStringLiteral("has_more"), hasMore}};
  page.insert(QStringLiteral("next_cursor"),
              hasMore ? QJsonValue(signCursor(view, QStringLiteral("wells"), end))
                      : QJsonValue(QJsonValue::Null));
  return page;
}

QJsonObject AgentWellSectionDisplayAdapter::buildTracksPage(View &view, int offset, int limit) const {
  const AgentDisplay *agent = view.panel->agentDisplay();
  const auto baseTracks = view.panel->sectionTemplate().tracks;
  const auto effTracks = view.panel->effectiveSectionTemplate().tracks;
  QHash<int, int> visibleOrderByBase;
  for (int vi = 0; vi < effTracks.size(); ++vi)
    visibleOrderByBase.insert(agent->lastProjectedBaseIndex(vi), vi);
  const int end = int(std::min<qsizetype>(baseTracks.size(), qsizetype(offset) + limit));
  QJsonArray items;
  for (int bi = offset; bi < end; ++bi) {
    const bool visible = visibleOrderByBase.contains(bi);
    const wellsection::TrackSpec &tr =
        visible ? effTracks.at(visibleOrderByBase.value(bi)) : baseTracks.at(bi);
    QJsonArray curvesArr;
    for (int ci = 0; ci < tr.curves.size(); ++ci) {
      const wellsection::CurveStyle &cs = tr.curves.at(ci);
      curvesArr.append(QJsonObject{
          {QStringLiteral("curve_ref"), view.curveRefs.value(bi).value(ci)},
          {QStringLiteral("mnemonic"), cleanText(cs.mnemonic)},
          {QStringLiteral("label"), cleanText(cs.label)},
          {QStringLiteral("min"), cs.min},
          {QStringLiteral("max"), cs.max},
          {QStringLiteral("log_scale"), cs.logScale},
          {QStringLiteral("color"), cs.color.name(QColor::HexArgb)}});
    }
    QJsonObject item{
        {QStringLiteral("track_ref"), view.trackRefs.value(bi)},
        {QStringLiteral("base_index"), bi},
        {QStringLiteral("visible"), visible},
        {QStringLiteral("display_order"), visible ? visibleOrderByBase.value(bi) : -1},
        {QStringLiteral("kind"), trackKindKey(tr.kind)},
        {QStringLiteral("title"), cleanText(tr.displayTitle())},
        {QStringLiteral("width_px"), qBound(ws::kMinTrackWidth, tr.width, ws::kMaxTrackWidth)},
        {QStringLiteral("curves"), curvesArr}};
    if (tr.kind == wellsection::TrackKind::Lithology)
      item.insert(QStringLiteral("source_mnemonic"), cleanText(tr.sourceMnemonic));
    items.append(item);
  }
  const bool hasMore = end < baseTracks.size();
  QJsonObject page{{QStringLiteral("section_page"), QStringLiteral("tracks")},
                   {QStringLiteral("items"), items},
                   {QStringLiteral("total"), baseTracks.size()},
                   {QStringLiteral("has_more"), hasMore}};
  page.insert(QStringLiteral("next_cursor"),
              hasMore ? QJsonValue(signCursor(view, QStringLiteral("tracks"), end))
                      : QJsonValue(QJsonValue::Null));
  return page;
}

QJsonObject AgentWellSectionDisplayAdapter::buildDatumPage(View &view, int offset, int limit) const {
  const auto cands = view.panel->agentDisplay()->datumCandidates();
  const int end = int(std::min<qsizetype>(cands.size(), qsizetype(offset) + limit));
  QJsonArray items;
  for (int i = offset; i < end; ++i) {
    const auto &c = cands.at(i);
    QJsonObject item{{QStringLiteral("name"), cleanText(c.topName)},
                     {QStringLiteral("eligible"), c.eligible},
                     {QStringLiteral("missing_count"), c.missingCount},
                     {QStringLiteral("duplicate_count"), c.duplicateCount},
                     {QStringLiteral("unverified_tvd_count"), c.unverifiedTvdCount}};
    if (c.eligible)
      item.insert(QStringLiteral("datum_ref"), view.datumRefByTop.value(c.topName));
    else {
      item.insert(QStringLiteral("datum_ref"), QJsonValue::Null);
      item.insert(QStringLiteral("ineligible_reason"), c.reason);
    }
    items.append(item);
  }
  const bool hasMore = end < cands.size();
  QJsonObject page{{QStringLiteral("section_page"), QStringLiteral("datum_candidates")},
                   {QStringLiteral("items"), items},
                   {QStringLiteral("total"), cands.size()},
                   {QStringLiteral("has_more"), hasMore}};
  page.insert(QStringLiteral("next_cursor"),
              hasMore ? QJsonValue(signCursor(view, QStringLiteral("datum_candidates"), end))
                      : QJsonValue(QJsonValue::Null));
  return page;
}

QJsonObject AgentWellSectionDisplayAdapter::buildGapsPage(View &view, int offset, int limit) const {
  const auto &st = view.panel->renderState();
  const int total = qMax(0, st.wells.size() - 1);
  const int end = qMin(total, offset + limit);
  QJsonArray items;
  for (int gi = offset; gi < end; ++gi) {
    const wellsection::SeismicGap *sg =
        gi < st.strip.gaps.size() ? &st.strip.gaps.at(gi) : nullptr;
    QJsonObject item{{QStringLiteral("gap_ref"), view.gapRefs.value(gi)},
                     {QStringLiteral("gap_index"), gi},
                     {QStringLiteral("left_well_ref"), view.wellRefs.value(gi)},
                     {QStringLiteral("right_well_ref"), view.wellRefs.value(gi + 1)},
                     {QStringLiteral("width_px"), st.gapWidth(gi)},
                     {QStringLiteral("seismic_valid"), bool(sg && sg->valid())}};
    if (sg && !sg->reason.isEmpty())
      item.insert(QStringLiteral("seismic_reason"), cleanText(sg->reason));
    items.append(item);
  }
  const bool hasMore = end < total;
  QJsonObject page{{QStringLiteral("section_page"), QStringLiteral("gaps")},
                   {QStringLiteral("items"), items},
                   {QStringLiteral("total"), total},
                   {QStringLiteral("has_more"), hasMore}};
  page.insert(QStringLiteral("next_cursor"),
              hasMore ? QJsonValue(signCursor(view, QStringLiteral("gaps"), end))
                      : QJsonValue(QJsonValue::Null));
  return page;
}

QJsonArray AgentWellSectionDisplayAdapter::visibleWellRefs(const View &view) const {
  QJsonArray out;
  if (!view.panel || !view.panel->graphicsView())
    return out;
  const AgentDisplay *agent = const_cast<WellSectionPanel *>(view.panel.data())->agentDisplay();
  if (!agent || !agent->isViewportReady())
    return out;
  const QRectF visRect = view.panel->graphicsView()
                             ->mapToScene(view.panel->graphicsView()->viewport()->rect())
                             .boundingRect();
  const auto &st = view.panel->renderState();
  const double colW = st.columnWidth();
  for (int i = 0; i < st.wells.size() && i < view.wellRefs.size(); ++i) {
    const double x0 = st.columnLeft(i);
    const double x1 = x0 + colW;
    if (x1 > visRect.left() && x0 < visRect.right())
      out.append(view.wellRefs.at(i));
  }
  return out;
}

QJsonObject AgentWellSectionDisplayAdapter::buildReadbackJson(View &view) const {
  const auto *panel = view.panel.data();
  const auto &st = panel->renderState();
  const AgentDisplay *agent = const_cast<WellSectionPanel *>(panel)->agentDisplay();
  const QRectF visRect =
      panel->graphicsView()
          ? panel->graphicsView()->mapToScene(panel->graphicsView()->viewport()->rect()).boundingRect()
          : QRectF();
  const double visTop = agent->isViewportReady() ? st.displayAtY(visRect.top()) : st.window.top;
  const double visBot = agent->isViewportReady() ? st.displayAtY(visRect.bottom()) : st.window.base;
  QJsonArray unposRefs;
  QJsonArray datumFallbackWells;
  for (int i = 0; i < st.wells.size(); ++i) {
    if (!st.wells.at(i).hasCoordinates())
      unposRefs.append(view.wellRefs.value(i));
    if (!std::isfinite(st.offsets.value(i, qQNaN())))
      datumFallbackWells.append(view.wellRefs.value(i));
  }
  QJsonArray gapWidthsPx;
  double sumKnownDist = 0.0;
  for (int gi = 0; gi + 1 < st.wells.size(); ++gi) {
    gapWidthsPx.append(st.gapWidth(gi));
    if (st.wells.at(gi).hasCoordinates() && st.wells.at(gi + 1).hasCoordinates()) {
      const double dx = st.wells.at(gi + 1).x - st.wells.at(gi).x;
      const double dy = st.wells.at(gi + 1).y - st.wells.at(gi).y;
      sumKnownDist += std::sqrt(dx * dx + dy * dy);
    }
  }
  const bool propFallback =
      panel->spacingMode() == wellsection::SpacingMode::Proportional &&
      (st.wells.size() < 2 || !unposRefs.isEmpty() || st.gapWidths.isEmpty() ||
       !(sumKnownDist > 1e-12));
  return QJsonObject{
      {QStringLiteral("theme_id"), panel->themeId()},
      {QStringLiteral("spacing_mode"), spacingKey(panel->spacingMode())},
      {QStringLiteral("persistent_spacing_mode"), spacingKey(panel->persistentSpacingMode())},
      {QStringLiteral("proportional_fallback_active"), propFallback},
      {QStringLiteral("unpositioned_well_refs"), unposRefs},
      {QStringLiteral("distance_basis"), QStringLiteral("well_xy_display_only")},
      {QStringLiteral("gap_px"), st.gapPx},
      {QStringLiteral("gap_widths_px"), gapWidthsPx},
      {QStringLiteral("depth_domain"), domainKey(panel->depthDomain())},
      {QStringLiteral("datum"),
       QJsonObject{{QStringLiteral("mode"), datumModeKey(panel->datum().mode)},
                   {QStringLiteral("flatten_top"), panel->datum().flattenTop}}},
      {QStringLiteral("datum_fallback_active"), !datumFallbackWells.isEmpty()},
      {QStringLiteral("datum_fallback_wells"), datumFallbackWells},
      {QStringLiteral("autofit"), panel->isAutofit()},
      {QStringLiteral("px_per_meter"), st.pxPerMeter},
      {QStringLiteral("window"),
       QJsonObject{{QStringLiteral("section_top_m"), st.window.top},
                   {QStringLiteral("section_bottom_m"), st.window.base},
                   {QStringLiteral("visible_top_m"), visTop},
                   {QStringLiteral("visible_bottom_m"), visBot},
                   {QStringLiteral("viewport_ready"), agent->isViewportReady()},
                   {QStringLiteral("visible_well_refs"), visibleWellRefs(view)}}},
      {QStringLiteral("seismic_enabled"), panel->seismicEnabled()},
      {QStringLiteral("faults_enabled"), panel->faultsEnabled()},
      {QStringLiteral("column_width_px"), st.columnWidth()},
      {QStringLiteral("visible_track_count"), st.tpl.tracks.size()},
      {QStringLiteral("base_track_count"), panel->sectionTemplate().tracks.size()},
      {QStringLiteral("owned_groups"), jsonArray(AgentDisplay::groupNames(agent->ownedGroups()))}};
}

QJsonObject AgentWellSectionDisplayAdapter::get(const QString &viewRef,
                                                const QJsonObject &pageArgs) {
  View *view = nullptr;
  const QJsonObject rejected = precheck(viewRef, QString(), QString(), view, false, false);
  if (!view)
    return rejected;
  AgentDisplay *agent = view->panel->agentDisplay();
  const QString cref = contentRefFor(*view);
  const QString fref = frameRefFor(*view);
  const QStringList blockers = agent->displayBlockerCodes();
  const auto &st = view->panel->renderState();
  const bool corrActive = std::any_of(
      st.wells.begin(), st.wells.end(),
      [](const wellsection::Well &w) { return w.correlationTops.has_value(); });
  const bool stripValid = std::any_of(
      st.strip.gaps.begin(), st.strip.gaps.end(),
      [](const wellsection::SeismicGap &g) { return g.valid(); });
  QJsonObject source{
      {QStringLiteral("snapshot_kind"), QStringLiteral("display_snapshot")},
      {QStringLiteral("provenance_status"), QStringLiteral("source_unverified")},
      {QStringLiteral("tops_source_id"),
       view->panel->topsSource().isEmpty() ? QJsonValue(QJsonValue::Null)
                                           : QJsonValue(cleanText(view->panel->topsSource()))},
      {QStringLiteral("correlation_tops_active"), corrActive},
      {QStringLiteral("seismic_enabled"), view->panel->seismicEnabled()},
      {QStringLiteral("seismic_strip_valid"), stripValid},
      {QStringLiteral("faults_enabled"), view->panel->faultsEnabled()},
      {QStringLiteral("fault_trace_count"), view->panel->faultTraceCount()}};
  QJsonObject v{{QStringLiteral("view_ref"), view->viewRef},
                {QStringLiteral("visible"), view->lastVisible},
                {QStringLiteral("presentation"), presentationOf(*view)},
                {QStringLiteral("state"), stateOf(view->panel, agent)},
                {QStringLiteral("well_count"), view->panel->wells().size()},
                {QStringLiteral("requested_well_count"), view->panel->wellIds().size()},
                {QStringLiteral("seismic_pending"), agent->isSeismicPending()},
                {QStringLiteral("viewport_ready"), agent->isViewportReady()},
                {QStringLiteral("supported"), blockers.isEmpty()},
                {QStringLiteral("unsupported_reasons"), jsonArray(blockers)},
                {QStringLiteral("source"), source},
                {QStringLiteral("display"), buildReadbackJson(*view)},
                {QStringLiteral("status_text"), cleanText(view->panel->statusText())},
                {QStringLiteral("depth_caption"), cleanText(view->panel->depthCaption())}};
  v.insert(QStringLiteral("content_ref"),
           cref.isEmpty() ? QJsonValue(QJsonValue::Null) : QJsonValue(cref));
  v.insert(QStringLiteral("frame_ref"),
           fref.isEmpty() ? QJsonValue(QJsonValue::Null) : QJsonValue(fref));
  if (!cref.isEmpty()) {
    const QString kindPage = pageArgs.value(QStringLiteral("section_page")).toString();
    int pageSize = ws::kDefaultGetCandidatesPageSize;
    if (pageArgs.contains(QStringLiteral("page_size")))
      pageSize = std::clamp(pageArgs.value(QStringLiteral("page_size")).toInt(), 1,
                            ws::kMaxGetCandidatesPageSize);
    const QString scope = kindPage.isEmpty() ? QStringLiteral("wells") : kindPage;
    int offset = 0;
    if (pageArgs.contains(QStringLiteral("page_cursor"))) {
      if (!verifyCursor(*view, pageArgs.value(QStringLiteral("page_cursor")).toString(), scope,
                        &offset))
        return result(false, QStringLiteral("stale_cursor"),
                      fieldFact(QStringLiteral("page_cursor")));
    }
    if (kindPage.isEmpty()) {
      v.insert(QStringLiteral("wells_page"), buildWellsPage(*view, 0, ws::kDefaultGetCandidatesPageSize));
      v.insert(QStringLiteral("tracks_page"), buildTracksPage(*view, 0, ws::kDefaultGetCandidatesPageSize));
      v.insert(QStringLiteral("datum_candidates_page"),
               buildDatumPage(*view, 0, ws::kDefaultGetCandidatesPageSize));
      v.insert(QStringLiteral("gaps_page"), buildGapsPage(*view, 0, ws::kDefaultGetCandidatesPageSize));
    } else if (kindPage == QLatin1String("wells")) {
      v.insert(QStringLiteral("page"), buildWellsPage(*view, offset, pageSize));
    } else if (kindPage == QLatin1String("tracks")) {
      v.insert(QStringLiteral("page"), buildTracksPage(*view, offset, pageSize));
    } else if (kindPage == QLatin1String("datum_candidates")) {
      v.insert(QStringLiteral("page"), buildDatumPage(*view, offset, pageSize));
    } else {
      v.insert(QStringLiteral("page"), buildGapsPage(*view, offset, pageSize));
    }
  }
  return result(true, QString(),
                {{QStringLiteral("state_token"), tokenFor(*view)}, {QStringLiteral("view"), v}});
}

void AgentWellSectionDisplayAdapter::cancelPending() {
  // 当前所有 M2 操作在 GUI 线程同步收口；保留接口供编排层 cancel 对称调用。
}

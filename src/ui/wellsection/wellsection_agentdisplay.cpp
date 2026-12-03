// 层：视图
#include "wellsection_agentdisplay.h"
#include "services/agentwellsectiondisplayaccess.h"
#include "wellsectionpanel.h"

#include <QAction>
#include <QGraphicsScene>
#include <QMenu>
#include <QScopeGuard>
#include <QScrollBar>
#include <QToolButton>
#include <algorithm>
#include <cmath>

namespace ws = paleo::agent::wellsectiondisplay;

namespace wellsectionui {
namespace {

bool sameEffectiveTops(const QVector<wellsection::Well> &a,
                       const QVector<wellsection::Well> &b) {
  if (a.size() != b.size())
    return false;
  for (int i = 0; i < a.size(); ++i) {
    if (a[i].tops.size() != b[i].tops.size())
      return false;
    for (int j = 0; j < a[i].tops.size(); ++j) {
      if (a[i].tops[j].name != b[i].tops[j].name ||
          a[i].tops[j].md != b[i].tops[j].md)
        return false;
    }
  }
  return true;
}

QString effectiveZoneTitle(const wellsection::SectionTemplate &baseTpl, int baseIndex) {
  if (baseIndex >= 0 && baseIndex < baseTpl.tracks.size())
    return baseTpl.tracks.at(baseIndex).title;
  return QString();
}

} // namespace

WellSectionAgentDisplay::WellSectionAgentDisplay(WellSectionPanel *panel)
    : QObject(panel), m_panel(panel) {
  if (m_panel)
    m_lastObservedDatum = m_panel->m_datum;
  initTrackProjectionFromPanel();
}

WellSectionAgentDisplay::~WellSectionAgentDisplay() {
  if (m_panel && m_owned != GNone)
    restoreOwnedInternal(m_owned, false, true);
  m_owned = GNone;
}

void WellSectionAgentDisplay::installHooks() {
  if (m_hooksInstalled || !m_panel)
    return;
  m_hooksInstalled = true;

  if (m_panel->m_themeMenu) {
    for (QAction *a : m_panel->m_themeMenu->actions()) {
      if (a->isCheckable() && !a->data().isNull())
        connect(a, &QAction::triggered, this, [this] { onUserIntent(GTheme); });
    }
  }
  if (m_panel->m_spacingMenu) {
    for (QAction *a : m_panel->m_spacingMenu->actions())
      connect(a, &QAction::triggered, this, [this] { onUserIntent(GSpacing); });
  }
  connect(m_panel, &WellSectionPanel::spacingModeChanged, this,
          [this](wellsection::SpacingMode) {
            if (m_internalApplying == 0)
              onUserIntent(GSpacing);
          });
  if (m_panel->m_flattenMenu) {
    connect(m_panel->m_flattenMenu, &QMenu::triggered, this, [this](QAction *a) {
      if (a && a->objectName() != QLatin1String("wellSectionTvdAction"))
        onUserIntent(GDatum);
    });
  }
  if (m_panel->m_fitBtn) {
    connect(m_panel->m_fitBtn, &QToolButton::clicked, this, [this] {
      onUserIntent(GWindow | GGap);
    });
  }
  if (m_panel->m_seismicBtn) {
    connect(m_panel->m_seismicBtn, &QToolButton::clicked, this, [this](bool on) {
      if (on && (m_owned & GGap) && m_panel->m_st.gapPx == m_panel->m_st.minGap())
        onUserIntent(GGap);
      else
        bumpDisplayRevision();
    });
  }
  if (m_panel->m_faultBtn) {
    connect(m_panel->m_faultBtn, &QToolButton::clicked, this, [this] {
      bumpDisplayRevision();
    });
  }
  if (m_panel->m_view) {
    connect(m_panel->m_view, &View::depthZoomRequested, this, [this] {
      onUserIntent(GWindow);
    });
    connect(m_panel->m_view, &View::gapZoomRequested, this, [this] {
      onUserIntent(GWindow | GGap);
    });
    const auto scrollHook = [this] {
      if (m_internalApplying == 0)
        onUserIntent(GWindow);
    };
    connect(m_panel->m_view->verticalScrollBar(), &QScrollBar::valueChanged, this, scrollHook);
    connect(m_panel->m_view->horizontalScrollBar(), &QScrollBar::valueChanged, this, scrollHook);
  }
  connect(m_panel, &WellSectionPanel::seismicRequested, this, [this] {
    onSeismicRequested();
  });
}

void WellSectionAgentDisplay::onSeismicRequested() {
  m_seismicPending = true;
}

void WellSectionAgentDisplay::notifyDisplayStateChanged() {
  if (m_panel && !(m_panel->m_datum == m_lastObservedDatum)) {
    m_lastObservedDatum = m_panel->m_datum;
    ++m_frameSerial;
  }
  bumpDisplayRevision();
}

void WellSectionAgentDisplay::beginInternalApply() {
  ++m_internalApplying;
}

void WellSectionAgentDisplay::endInternalApply() {
  if (m_internalApplying > 0)
    --m_internalApplying;
}

void WellSectionAgentDisplay::bumpDisplayRevision() {
  ++m_displayRevision;
}

void WellSectionAgentDisplay::bumpContentAndFrame() {
  ++m_contentSerial;
  ++m_frameSerial;
  ++m_displayRevision;
}

void WellSectionAgentDisplay::initTrackProjectionFromPanel() {
  m_proj.clear();
  if (!m_panel)
    return;
  for (int i = 0; i < m_panel->m_tpl.tracks.size(); ++i) {
    const wellsection::TrackSpec &tr = m_panel->m_tpl.tracks.at(i);
    TrackProj p;
    p.baseIndex = i;
    p.visible = true;
    p.width = tr.width;
    p.curves = tr.curves;
    m_proj.append(p);
  }
}

void WellSectionAgentDisplay::applyActiveProjection() {
  if (!m_panel || !(m_owned & GTracks))
    return;
  wellsection::SectionTemplate projected = m_panel->m_tpl;
  projected.tracks.clear();
  const bool corrActive = std::any_of(
      m_panel->m_st.wells.begin(), m_panel->m_st.wells.end(),
      [](const wellsection::Well &w) { return w.correlationTops.has_value(); });
  for (const TrackProj &p : std::as_const(m_proj)) {
    if (!p.visible || p.baseIndex < 0 || p.baseIndex >= m_panel->m_tpl.tracks.size())
      continue;
    wellsection::TrackSpec tr = m_panel->m_tpl.tracks.at(p.baseIndex);
    tr.width = p.width;
    tr.curves = p.curves;
    if (corrActive && tr.kind == wellsection::TrackKind::Zone)
      tr.title = QObject::tr("地震层位");
    projected.tracks.append(tr);
  }
  if (!projected.tracks.isEmpty())
    m_panel->m_st.tpl = projected;
}

void WellSectionAgentDisplay::captureBaseGroups(quint32 groups) {
  if (!m_panel)
    return;
  if ((groups & GTheme) && !(m_owned & GTheme))
    m_baseThemeId = m_panel->m_themeId;
  if ((groups & GSpacing) && !(m_owned & GSpacing))
    m_baseSpacing = m_panel->m_spacing;
  if ((groups & GDatum) && !(m_owned & GDatum))
    m_baseDatum = m_panel->m_datum;
  if ((groups & GTracks) && !(m_owned & GTracks))
    initTrackProjectionFromPanel();
  if ((groups & (GWindow | GGap | GSpacing | GDatum)) && !m_hasBaseViewport) {
    m_hasBaseViewport = true;
    m_takenOver &= ~GWindow;
    m_baseAutofit = m_panel->m_autofit;
    m_basePxPerMeter = m_panel->m_st.pxPerMeter;
    m_baseGapPx = m_panel->m_st.gapPx;
    m_baseScrollH = m_panel->m_view ? m_panel->m_view->horizontalScrollBar()->value() : 0;
    m_baseScrollV = m_panel->m_view ? m_panel->m_view->verticalScrollBar()->value() : 0;
  }
}

void WellSectionAgentDisplay::onUserIntent(quint32 groups) {
  if (m_internalApplying > 0)
    return;
  const quint32 hit = m_owned & groups;
  if (hit != 0)
    m_takenOver |= hit;
  m_owned &= ~groups;
  // 若 datum/spacing 在 autofit 下触发了布局变化，而用户随后手动改了 viewport，
  // 记录 GWindow 被接管以阻止 clear_overrides 用第二次 fit 覆盖用户视窗。
  if ((groups & GWindow) && (m_owned & (GDatum | GSpacing | GGap)))
    m_takenOver |= GWindow;
  if ((m_owned & (GWindow | GGap | GSpacing | GDatum)) == 0) {
    m_hasBaseViewport = false;
    m_takenOver &= ~GWindow;
  }
  bumpDisplayRevision();
}

void WellSectionAgentDisplay::markNextTemplateUserAccepted() {
  m_nextTemplateIsUserAccepted = true;
}

void WellSectionAgentDisplay::onTemplateReplaced(const wellsection::SectionTemplate &newTpl) {
  const bool userAccepted = m_nextTemplateIsUserAccepted;
  m_nextTemplateIsUserAccepted = false;
  onTemplateReplaced(newTpl, userAccepted);
}

void WellSectionAgentDisplay::onTemplateReplaced(const wellsection::SectionTemplate &newTpl,
                                                 bool userAccepted) {
  if (userAccepted && (m_owned & GTracks))
    m_takenOver |= GTracks;
  m_owned &= ~GTracks;
  const bool hasImg = std::any_of(newTpl.tracks.begin(), newTpl.tracks.end(),
                                  [](const wellsection::TrackSpec &t) {
                                    return t.kind == wellsection::TrackKind::Image;
                                  });
  if (hasImg && m_owned != GNone)
    restoreOwnedInternal(m_owned, true, false);
  initTrackProjectionFromPanel();
  bumpContentAndFrame();
}

void WellSectionAgentDisplay::beforeContentChange(
    const QVector<wellsection::Well> &incomingWells) {
  m_seismicPending = false;
  if (m_owned != GNone)
    restoreOwnedInternal(m_owned, false, true);
  m_owned = GNone;
  m_takenOver = GNone;
  m_hasBaseViewport = false;
  initTrackProjectionFromPanel();
  Q_UNUSED(incomingWells);
  bumpContentAndFrame();
}

void WellSectionAgentDisplay::beforeStripChange(
    const wellsection::SeismicStrip &incomingStrip) {
  m_seismicPending = false;
  if (m_panel && incomingStrip.gaps.size() == m_panel->m_wells.size() - 1) {
    QVector<wellsection::Well> probe = wellsection::filterTops(m_panel->m_wells, m_panel->m_tpl);
    wellsection::useSeismicCorrelationTops(probe, incomingStrip);
    if (!sameEffectiveTops(m_panel->m_st.wells, probe)) {
      if (m_owned != GNone)
        restoreOwnedInternal(m_owned, false, true);
      m_owned = GNone;
      m_takenOver = GNone;
      m_hasBaseViewport = false;
      initTrackProjectionFromPanel();
    }
    ++m_stripVersionBumps;
    bumpContentAndFrame();
  }
}

void WellSectionAgentDisplay::onStructuralUserChange(quint32 takenGroups) {
  if (takenGroups != GNone)
    onUserIntent(takenGroups);
  if (m_owned != GNone)
    restoreOwnedInternal(m_owned, false, true);
  m_owned = GNone;
  m_takenOver = GNone;
  m_hasBaseViewport = false;
  initTrackProjectionFromPanel();
  bumpContentAndFrame();
}

void WellSectionAgentDisplay::onClose() {
  m_seismicPending = false;
  if (m_owned != GNone)
    restoreOwnedInternal(m_owned, true, false);
  m_owned = GNone;
  m_takenOver = GNone;
  m_hasBaseViewport = false;
  bumpContentAndFrame();
}

wellsection::SpacingMode WellSectionAgentDisplay::persistentSpacingMode() const {
  if (!m_panel)
    return wellsection::SpacingMode::Equal;
  return (m_owned & GSpacing) ? m_baseSpacing : m_panel->m_spacing;
}

wellsection::SectionTemplate WellSectionAgentDisplay::templateForTracksDialog() const {
  if (!m_panel)
    return wellsection::SectionTemplate::defaults();
  if (!(m_owned & GTracks))
    return m_panel->m_tpl;
  wellsection::SectionTemplate out = m_panel->m_st.tpl;
  // 还原被地震层位临时改名的 Zone 标题，避免用户确定后把临时标题写入 m_tpl。
  int visIdx = 0;
  for (const TrackProj &p : m_proj) {
    if (!p.visible)
      continue;
    if (visIdx < out.tracks.size() && out.tracks.at(visIdx).kind == wellsection::TrackKind::Zone)
      out.tracks[visIdx].title = effectiveZoneTitle(m_panel->m_tpl, p.baseIndex);
    ++visIdx;
  }
  return out;
}

bool WellSectionAgentDisplay::hasActiveImageTrack() const {
  if (!m_panel)
    return false;
  for (const wellsection::TrackSpec &tr : m_panel->m_st.tpl.tracks)
    if (tr.kind == wellsection::TrackKind::Image)
      return true;
  return false;
}

bool WellSectionAgentDisplay::isViewportReady() const {
  if (!m_panel || !m_panel->m_view)
    return false;
  if (!m_panel->isVisible() || !m_panel->m_view->isVisible())
    return false;
  const QSize vp = m_panel->m_view->viewport()->size();
  return vp.width() >= 40 && vp.height() >= 40 && hasVisibleGeometry();
}

bool WellSectionAgentDisplay::hasVisibleGeometry() const {
  if (!m_panel || m_panel->m_st.wells.isEmpty())
    return false;
  const double span = m_panel->m_st.window.base - m_panel->m_st.window.top;
  if (!(span > 0.0) || !std::isfinite(span))
    return false;
  for (int i = 0; i < m_panel->m_st.wells.size(); ++i) {
    if (m_panel->m_domain == wellsection::DepthDomain::MD ||
        m_panel->m_st.wells.at(i).tvdDisplayable()) {
      if (std::isfinite(m_panel->m_st.offsets.value(i, 0.0)))
        return true;
    }
  }
  return false;
}

QStringList WellSectionAgentDisplay::displayBlockerCodes() const {
  QStringList out;
  if (!m_panel) {
    out << QStringLiteral("provider_unavailable");
    return out;
  }
  if (m_panel->m_busy)
    out << QStringLiteral("section_busy");
  if (m_panel->m_wells.isEmpty())
    out << QStringLiteral("no_content");
  if (m_panel->m_wells.size() > ws::kMaxWells)
    out << QStringLiteral("section_well_limit_exceeded");
  if (qMax(m_panel->m_tpl.tracks.size(), m_panel->m_st.tpl.tracks.size()) > ws::kMaxTracks)
    out << QStringLiteral("section_track_limit_exceeded");
  if (hasActiveImageTrack())
    out << QStringLiteral("image_track_requires_native_control");
  return out;
}

QStringList WellSectionAgentDisplay::groupNames(quint32 mask) {
  QStringList out;
  if (mask & GTheme)
    out << QStringLiteral("theme");
  if (mask & GSpacing)
    out << QStringLiteral("spacing");
  if (mask & GGap)
    out << QStringLiteral("gap");
  if (mask & GTracks)
    out << QStringLiteral("tracks");
  if (mask & GDatum)
    out << QStringLiteral("datum");
  if (mask & GWindow)
    out << QStringLiteral("window");
  return out;
}

int WellSectionAgentDisplay::lastProjectedBaseIndex(int visibleTrackIndex) const {
  if (!m_panel)
    return -1;
  if (!(m_owned & GTracks))
    return (visibleTrackIndex >= 0 && visibleTrackIndex < m_panel->m_tpl.tracks.size())
               ? visibleTrackIndex
               : -1;
  int vis = 0;
  for (const TrackProj &p : m_proj) {
    if (!p.visible)
      continue;
    if (vis == visibleTrackIndex)
      return p.baseIndex;
    ++vis;
  }
  return -1;
}

void WellSectionAgentDisplay::restoreOwnedInternal(quint32 mask, bool rebuild, bool suppressLayout) {
  if (!m_panel)
    return;
  const quint32 target = m_owned & mask;
  if (target == GNone)
    return;

  ++m_internalApplying;
  const auto resetGuard = qScopeGuard([this] { --m_internalApplying; });

  if (target & GTheme) {
    m_panel->m_themeId = wellsection::SectionTheme::byId(m_baseThemeId).id;
    m_panel->m_st.theme = wellsection::SectionTheme::byId(m_panel->m_themeId);
    if (m_panel->m_scene)
      m_panel->m_scene->setBackgroundBrush(m_panel->m_st.theme.paper);
    if (m_panel->m_header)
      m_panel->m_header->update();
  }
  if (target & GSpacing)
    m_panel->m_spacing = m_baseSpacing;
  if (target & GGap)
    m_panel->m_st.gapPx = m_baseGapPx;
  if (target & GTracks)
    initTrackProjectionFromPanel();
  if (target & GDatum)
    m_panel->m_datum = m_baseDatum;

  // 耦合视窗恢复：只有当用户未接管 GWindow 时才恢复 autofit / pxPerMeter / gapPx / scroll。
  const quint32 remainingOwned = m_owned & ~target;
  const bool restoreViewport =
      (target & GWindow) ||
      ((target & (GDatum | GSpacing | GGap)) && !(m_takenOver & GWindow) &&
       !(remainingOwned & GWindow));
  if (restoreViewport && m_hasBaseViewport) {
    m_panel->m_autofit = m_baseAutofit;
    if (!m_baseAutofit) {
      if (m_panel->m_st.pxPerMeter != m_basePxPerMeter) {
        m_panel->m_st.pxPerMeter = m_basePxPerMeter;
        ++m_panel->m_st.curveVersion;
        ++m_curveVersionBumps;
      }
      if (!(m_takenOver & GGap) && !(remainingOwned & GGap))
        m_panel->m_st.gapPx = m_baseGapPx;
    }
  }

  m_owned = remainingOwned;
  if ((m_owned & (GWindow | GGap | GSpacing | GDatum)) == 0) {
    m_hasBaseViewport = false;
    m_takenOver &= ~GWindow;
  }
  if (target & GDatum) {
    m_lastObservedDatum = m_panel->m_datum;
    ++m_frameSerial;
  }

  if (!suppressLayout) {
    const bool needRebuild = rebuild && (target & (GTracks | GDatum));
    if (needRebuild) {
      m_panel->rebuildFiltered();
      ++m_curveVersionBumps;
    }
    if (restoreViewport && m_panel->m_autofit && !m_panel->m_st.wells.isEmpty()) {
      m_panel->fitToView();
      ++m_applyLayoutCount;
    } else {
      m_panel->applyLayout();
      ++m_applyLayoutCount;
      if (restoreViewport && !m_baseAutofit && m_panel->m_view) {
        m_panel->m_view->horizontalScrollBar()->setValue(m_baseScrollH);
        m_panel->m_view->verticalScrollBar()->setValue(m_baseScrollV);
      }
    }
    m_panel->syncToolbarState();
    m_panel->updateStatus();
  }
}

} // namespace wellsectionui

// ---- WellSectionPanel 的窄生命周期胶水（实现放此 TU 以维持 wellsectionpanel.cpp 规模冻结线）----
WellSectionPanel::AgentInternalGuard::AgentInternalGuard(wellsectionui::WellSectionAgentDisplay *d)
    : display(d) {
  if (display)
    display->beginInternalApply();
}

WellSectionPanel::AgentInternalGuard::~AgentInternalGuard() {
  if (display)
    display->endInternalApply();
}

WellSectionPanel::~WellSectionPanel() {
  delete m_agentDisplay;
  m_agentDisplay = nullptr;
}

wellsectionui::WellSectionAgentDisplay *WellSectionPanel::agentDisplay() {
  if (!m_agentDisplay) {
    m_agentDisplay = new wellsectionui::WellSectionAgentDisplay(this);
    m_agentDisplay->installHooks();
  }
  return m_agentDisplay;
}

wellsection::SpacingMode WellSectionPanel::persistentSpacingMode() const {
  return m_agentDisplay ? m_agentDisplay->persistentSpacingMode() : m_spacing;
}

wellsection::SectionTemplate WellSectionPanel::effectiveSectionTemplate() const {
  return (m_agentDisplay &&
          (m_agentDisplay->ownedGroups() & wellsectionui::WellSectionAgentDisplay::GTracks))
             ? m_st.tpl
             : m_tpl;
}

wellsection::SectionTemplate WellSectionPanel::effectiveSectionTemplateForDialog() const {
  return m_agentDisplay ? m_agentDisplay->templateForTracksDialog() : m_tpl;
}

WellSectionPanel::AgentInternalGuard WellSectionPanel::makeAgentInternalGuard() {
  return AgentInternalGuard(m_agentDisplay);
}

void WellSectionPanel::applyAgentTrackProjection() {
  if (m_agentDisplay)
    m_agentDisplay->applyActiveProjection();
}

void WellSectionPanel::notifyAgentContentChange(const QVector<wellsection::Well> &incomingWells) {
  if (m_agentDisplay)
    m_agentDisplay->beforeContentChange(incomingWells);
}

void WellSectionPanel::notifyAgentStripChange(const wellsection::SeismicStrip &incomingStrip) {
  if (m_agentDisplay)
    m_agentDisplay->beforeStripChange(incomingStrip);
}

void WellSectionPanel::markAgentNextTemplateUserAccepted() {
  if (m_agentDisplay)
    m_agentDisplay->markNextTemplateUserAccepted();
}

void WellSectionPanel::notifyAgentTemplate(const wellsection::SectionTemplate &newTpl) {
  if (m_agentDisplay)
    m_agentDisplay->onTemplateReplaced(newTpl);
}

void WellSectionPanel::notifyAgentStructuralChange() {
  if (m_agentDisplay)
    m_agentDisplay->onStructuralUserChange();
}

void WellSectionPanel::notifyAgentUserIntent(quint32 groups) {
  if (m_agentDisplay)
    m_agentDisplay->onUserIntent(groups);
}

void WellSectionPanel::notifyAgentDisplayStateChanged() {
  if (m_agentDisplay)
    m_agentDisplay->notifyDisplayStateChanged();
}

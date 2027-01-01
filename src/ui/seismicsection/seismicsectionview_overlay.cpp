// 层：视图
#include "seismicsectionview.h"

#include "linkage/viewlinkagehub.h"
#include "seismicsectioncanvas.h"
#include "ui/paleotheme_tokens.h"
#include "workflow/seismicsectionobjectcontroller.h"

#include <QAction>
#include <QDoubleSpinBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QMenu>
#include <QPointer>
#include <QSettings>
#include <QSlider>
#include <QToolButton>
#include <QWidgetAction>

#include <algorithm>
#include <cmath>

namespace seismic {

namespace {
namespace DataItemKinds = paleo::workspace::DataItemKinds;
using paleo::workspace::DataItemRef;
using paleo::workspace::LinkageChannel;
using paleo::workspace::LinkageEventKind;
using paleo::workspace::ViewLinkageEvent;
using paleo::workspace::ViewLinkageHub;

constexpr const char *kPrefOrg = "PaleoWorkstation";
constexpr const char *kPrefApp = "SeismicSection";
constexpr const char *kPrefPrefix = "seismicSection/overlays/";
} // namespace

QList<DataItemRef> SeismicSectionView::boundItems() const {
  QList<DataItemRef> out;
  if (const auto p = primaryItem(); p.isValid()) out.append(p);
  for (const DataItemRef &ov : m_overlayItems) out.append(ov);
  return out;
}

paleo::VoidResult SeismicSectionView::addOverlayItem(const DataItemRef &item) {
  if (!item.isValid()) {
    return paleo::VoidResult::error(QStringLiteral("view.invalid_overlay"), tr("无效的叠加对象"));
  }
  if (!m_overlayItems.contains(item)) {
    m_overlayItems.append(item);
  }
  if (item.kind == QLatin1String(DataItemKinds::kModelWell)) {
    m_ovWells = true;
    m_ovTops = true;
  } else if (item.kind == QLatin1String(DataItemKinds::kCatalogAsset)) {
    m_ovHorizons = true;
  }
  syncOverlayStateToCanvas();
  saveOverlayPreferences();
  syncFromController();
  return paleo::VoidResult::ok({});
}

bool SeismicSectionView::removeOverlayItem(const DataItemRef &item) {
  return m_overlayItems.removeAll(item) > 0;
}

void SeismicSectionView::applyOverlayPreferences() {
  QSettings s(QString::fromLatin1(kPrefOrg), QString::fromLatin1(kPrefApp));
  const QString p = QString::fromLatin1(kPrefPrefix);
  m_ovHorizons = s.value(p + QStringLiteral("horizons"), true).toBool();
  m_ovSecondary = s.value(p + QStringLiteral("secondaryHorizons"), false).toBool();
  m_ovStrataBands = s.value(p + QStringLiteral("strataBands"), false).toBool();
  m_ovStrataAlpha = std::clamp(s.value(p + QStringLiteral("strataAlpha"), 0.22).toDouble(), 0.05, 0.55);
  m_ovWells = s.value(p + QStringLiteral("wells"), true).toBool();
  m_ovTops = s.value(p + QStringLiteral("formationTops"), true).toBool();
  m_ovFaults = s.value(p + QStringLiteral("faults"), true).toBool();
  m_ovMarkers = s.value(p + QStringLiteral("markers"), true).toBool();
  m_ovZones = s.value(p + QStringLiteral("zones"), true).toBool();
  m_ovIntersections = s.value(p + QStringLiteral("intersections"), true).toBool();
  m_ovWellBufferM = std::clamp(s.value(p + QStringLiteral("wellBufferM"), 500.0).toDouble(), 0.0, 5000.0);
  if (m_ovSecondary && !m_ovHorizons) m_ovHorizons = true;
  syncOverlayStateToCanvas();
}

void SeismicSectionView::saveOverlayPreferences() const {
  QSettings s(QString::fromLatin1(kPrefOrg), QString::fromLatin1(kPrefApp));
  const QString p = QString::fromLatin1(kPrefPrefix);
  s.setValue(p + QStringLiteral("horizons"), m_ovHorizons);
  s.setValue(p + QStringLiteral("secondaryHorizons"), m_ovSecondary);
  s.setValue(p + QStringLiteral("strataBands"), m_ovStrataBands);
  s.setValue(p + QStringLiteral("strataAlpha"), m_ovStrataAlpha);
  s.setValue(p + QStringLiteral("wells"), m_ovWells);
  s.setValue(p + QStringLiteral("formationTops"), m_ovTops);
  s.setValue(p + QStringLiteral("faults"), m_ovFaults);
  s.setValue(p + QStringLiteral("markers"), m_ovMarkers);
  s.setValue(p + QStringLiteral("zones"), m_ovZones);
  s.setValue(p + QStringLiteral("intersections"), m_ovIntersections);
  s.setValue(p + QStringLiteral("wellBufferM"), m_ovWellBufferM);
}

void SeismicSectionView::syncOverlayStateToCanvas() {
  if (!m_canvas) return;
  m_canvas->setHorizonOverlaysVisible(m_ovHorizons);
  m_canvas->setSecondaryHorizonsVisible(m_ovSecondary);
  m_canvas->setShowStrataBands(m_ovStrataBands);
  m_canvas->setStrataBandAlpha(m_ovStrataAlpha);
  m_canvas->setShowWells(m_ovWells);
  m_canvas->setShowFormationTops(m_ovTops);
  m_canvas->setShowFaults(m_ovFaults);
  m_canvas->setShowPointMarkers(m_ovMarkers);
  m_canvas->setShowZoneAnnotations(m_ovZones);
  m_canvas->setShowIntersections(m_ovIntersections);
  m_canvas->setBufferDistanceM(m_ovWellBufferM);
  m_canvas->update();
}

void SeismicSectionView::enableStrataPresentation() {
  m_ovHorizons = true;
  m_ovStrataBands = true;
  m_ovTops = true;
  syncOverlayStateToCanvas();
  saveOverlayPreferences();
}

QWidget *SeismicSectionView::buildOverlayContextButton(QWidget *parent) {
  auto *btn = new QToolButton(parent);
  btn->setObjectName(QStringLiteral("ssvCtxOverlays"));
  btn->setText(tr("叠加层"));
  btn->setToolTip(tr("控制一级/二级层位、地层色带、穿切井与缓冲半径、断层与标注叠加"));
  btn->setAutoRaise(true);
  btn->setFixedHeight(24);
  btn->setPopupMode(QToolButton::InstantPopup);
  btn->setFocusPolicy(Qt::TabFocus);

  auto *menu = new QMenu(btn);
  menu->setObjectName(QStringLiteral("ssvOverlayMenu"));
  auto addToggle = [menu](const QString &name, const QString &text, bool checked) {
    auto *act = menu->addAction(text);
    act->setObjectName(name);
    act->setCheckable(true);
    act->setChecked(checked);
    return act;
  };
  const auto &tok = PaleoTheme::tokens();
  auto *actPrimary = addToggle(QStringLiteral("ssvOvHorizons"), tr("一级地震层位"), m_ovHorizons);
  auto *actSecondary = addToggle(QStringLiteral("ssvOvSecondary"), tr("二级层位 (horizon_charisma)"), m_ovSecondary);
  auto *actBands = addToggle(QStringLiteral("ssvOvStrataBands"), tr("地层色带填色"), m_ovStrataBands);

  auto *alphaHost = new QWidget(menu);
  auto *alphaLay = new QHBoxLayout(alphaHost);
  alphaLay->setContentsMargins(tok.spacingSm, tok.spacingXs, tok.spacingSm, tok.spacingXs);
  alphaLay->addWidget(new QLabel(tr("色带透明度"), alphaHost));
  auto *alphaSlider = new QSlider(Qt::Horizontal, alphaHost);
  alphaSlider->setObjectName(QStringLiteral("ssvOvStrataAlphaSlider"));
  alphaSlider->setRange(5, 55);
  alphaSlider->setValue(qRound(m_ovStrataAlpha * 100.0));
  auto *alphaVal = new QLabel(QStringLiteral("%1%").arg(alphaSlider->value()), alphaHost);
  alphaLay->addWidget(alphaSlider, 1);
  alphaLay->addWidget(alphaVal);
  auto *alphaAct = new QWidgetAction(menu);
  alphaAct->setDefaultWidget(alphaHost);
  menu->addAction(alphaAct);

  menu->addSeparator();
  auto *actWells = addToggle(QStringLiteral("ssvOvWells"), tr("穿切井轨迹"), m_ovWells);
  auto *actTops = addToggle(QStringLiteral("ssvOvTops"), tr("井地层分层"), m_ovTops);
  auto *bufHost = new QWidget(menu);
  auto *bufLay = new QHBoxLayout(bufHost);
  bufLay->setContentsMargins(tok.spacingSm, tok.spacingXs, tok.spacingSm, tok.spacingXs);
  bufLay->addWidget(new QLabel(tr("井缓冲半径"), bufHost));
  auto *bufSpin = new QDoubleSpinBox(bufHost);
  bufSpin->setObjectName(QStringLiteral("ssvOvBufferSpin"));
  bufSpin->setRange(0.0, 5000.0);
  bufSpin->setSingleStep(50.0);
  bufSpin->setDecimals(0);
  bufSpin->setSuffix(QStringLiteral(" m"));
  bufSpin->setValue(m_ovWellBufferM);
  bufLay->addWidget(bufSpin);
  auto *bufAct = new QWidgetAction(menu);
  bufAct->setDefaultWidget(bufHost);
  menu->addAction(bufAct);

  menu->addSeparator();
  auto *actFaults = addToggle(QStringLiteral("ssvOvFaults"), tr("断层棒 / 断层面"), m_ovFaults);
  auto *actMarkers = addToggle(QStringLiteral("ssvOvMarkers"), tr("点位标注"), m_ovMarkers);
  auto *actZones = addToggle(QStringLiteral("ssvOvZones"), tr("异常带区间"), m_ovZones);
  auto *actInter = addToggle(QStringLiteral("ssvOvIntersections"), tr("相交剖面线"), m_ovIntersections);
  menu->addSeparator();
  auto *act3d = menu->addAction(tr("投影到 3D 幕帘"));
  act3d->setObjectName(QStringLiteral("ssvOvProject3D"));
  auto *actExport = menu->addAction(tr("汇报导出 (PNG/SVG/PDF)…"));
  actExport->setObjectName(QStringLiteral("ssvOvExport"));

  QPointer<SeismicSectionView> self(this);
  connect(menu, &QMenu::aboutToShow, btn,
          [self, actPrimary, actSecondary, actBands, actWells, actTops, actFaults, actMarkers, actZones, actInter, alphaSlider, bufSpin] {
    if (!self) return;
    int nPrimary = 0, nSecondary = 0;
    bool depthMismatch = false;
    if (self->m_canvas) {
      const auto &ov = self->m_canvas->horizonOverlays();
      for (const auto &c : ov.curves) (c.level == 2 ? nSecondary : nPrimary)++;
      depthMismatch = self->m_canvas->verticalUnit() == SectionVerticalUnit::DepthMeters &&
                      !self->m_canvas->faultStickOverlays().isEmpty();
    }
    actPrimary->setText(nPrimary > 0 ? tr("一级地震层位 (%1)").arg(nPrimary) : tr("一级地震层位"));
    actSecondary->setText(nSecondary > 0 ? tr("二级层位 horizon_charisma (%1)").arg(nSecondary)
                                         : tr("二级层位 (horizon_charisma)"));
    actFaults->setToolTip(depthMismatch
                              ? tr("当前为深度域剖面，时间域断层棒可能存在纵深差异，请核对域属性")
                              : tr("显示断层棒与断层面交线"));
    actPrimary->setChecked(self->m_ovHorizons);
    actSecondary->setChecked(self->m_ovSecondary);
    actBands->setChecked(self->m_ovStrataBands);
    actWells->setChecked(self->m_ovWells);
    actTops->setChecked(self->m_ovTops);
    actFaults->setChecked(self->m_ovFaults);
    actMarkers->setChecked(self->m_ovMarkers);
    actZones->setChecked(self->m_ovZones);
    actInter->setChecked(self->m_ovIntersections);
    alphaSlider->setValue(qRound(self->m_ovStrataAlpha * 100.0));
    bufSpin->setValue(self->m_ovWellBufferM);
  });

  auto bindBool = [self](QAction *act, bool SeismicSectionView::*field) {
    connect(act, &QAction::toggled, act, [self, field](bool on) {
      if (!self) return;
      self->*field = on;
      self->syncOverlayStateToCanvas();
      self->saveOverlayPreferences();
    });
  };
  bindBool(actPrimary, &SeismicSectionView::m_ovHorizons);
  bindBool(actBands, &SeismicSectionView::m_ovStrataBands);
  bindBool(actWells, &SeismicSectionView::m_ovWells);
  bindBool(actTops, &SeismicSectionView::m_ovTops);
  bindBool(actFaults, &SeismicSectionView::m_ovFaults);
  bindBool(actMarkers, &SeismicSectionView::m_ovMarkers);
  bindBool(actZones, &SeismicSectionView::m_ovZones);
  bindBool(actInter, &SeismicSectionView::m_ovIntersections);
  connect(actSecondary, &QAction::toggled, actSecondary, [self, actPrimary](bool on) {
    if (!self) return;
    self->m_ovSecondary = on;
    if (on && !self->m_ovHorizons) {
      self->m_ovHorizons = true;
      actPrimary->setChecked(true);
    }
    self->syncOverlayStateToCanvas();
    self->saveOverlayPreferences();
  });
  connect(alphaSlider, &QSlider::valueChanged, alphaSlider, [self, alphaVal](int v) {
    alphaVal->setText(QStringLiteral("%1%").arg(v));
    if (!self) return;
    self->m_ovStrataAlpha = double(v) / 100.0;
    self->syncOverlayStateToCanvas();
    self->saveOverlayPreferences();
  });
  connect(bufSpin, QOverload<double>::of(&QDoubleSpinBox::valueChanged), bufSpin, [self](double v) {
    if (!self) return;
    self->m_ovWellBufferM = v;
    self->syncOverlayStateToCanvas();
    self->saveOverlayPreferences();
  });
  connect(act3d, &QAction::triggered, btn, [self] {
    if (self && !self->m_sectionId.isEmpty()) emit self->projectTo3DRequested(self->m_sectionId);
  });
  connect(actExport, &QAction::triggered, btn, [self] {
    if (self && !self->m_sectionId.isEmpty()) emit self->exportPresentationRequested(self->m_sectionId);
  });

  btn->setMenu(menu);
  return btn;
}

void SeismicSectionView::wireExtendedLinkage() {
  if (!m_canvas) return;
  connect(m_canvas, &SeismicSectionCanvas::traceClicked, this,
          [this](int traceIdx, double twtMs, double depthM, float, double mapX, double mapY) {
            if (m_channel == LinkageChannel::None || !m_linkageHub) return;
            const double frac = m_canvas->traceCount() > 1
                                    ? double(traceIdx) / double(m_canvas->traceCount() - 1)
                                    : 0.0;
            ViewLinkageEvent ev;
            ev.kind = LinkageEventKind::LocationFocus;
            ev.channel = m_channel;
            ev.originViewId = m_instanceId;
            ev.cursorVisible = true;
            ev.worldX = mapX;
            ev.worldY = mapY;
            ev.sectionId = m_sectionId;
            ev.traceFraction = frac;
            ev.twtMs = twtMs;
            ev.hasTwtMs = std::isfinite(twtMs);
            ev.mdMeters = depthM;
            ev.hasMdMeters = std::isfinite(depthM);
            m_linkageHub->publish(ev);
          });
}

void SeismicSectionView::onLinkageEvent(const ViewLinkageEvent &event) {
  if (!m_canvas || event.originViewId == m_instanceId) return;
  if (event.kind == LinkageEventKind::StratigraphicContext) {
    if (!event.activeHorizon.trimmed().isEmpty()) {
      m_ovHorizons = true;
      syncOverlayStateToCanvas();
      m_statusReadout.modeBadge = event.activeHorizon.trimmed();
      emit statusReadoutChanged(m_statusReadout);
    }
    return;
  }
  if (m_channel == LinkageChannel::None || event.channel != m_channel) return;
  if (event.kind == LinkageEventKind::SpatialCursor) {
    if (!event.cursorVisible) { m_canvas->setMapSyncCursor(false, 0.0); return; }
    if (m_controller && std::isfinite(event.worldX) && std::isfinite(event.worldY)) {
      if (const auto *sec = m_controller->sectionById(m_sectionId); sec && sec->planar.isValid()) {
        double frac = 0.0, dist = 0.0, perp = 0.0;
        if (sec->planar.projectMapPoint(event.worldX, event.worldY, &frac, &dist, &perp))
          m_canvas->setMapSyncCursor(true, frac);
      }
    }
  } else if (event.kind == LinkageEventKind::LocationFocus) {
    if (event.sectionId == m_sectionId && event.traceFraction >= 0.0) {
      m_canvas->centerOnTraceFrac(event.traceFraction, event.hasTwtMs ? event.twtMs : qQNaN());
    } else if (m_controller && std::isfinite(event.worldX) && std::isfinite(event.worldY)) {
      if (const auto *sec = m_controller->sectionById(m_sectionId); sec && sec->planar.isValid()) {
        double frac = 0.0, dist = 0.0, perp = 0.0;
        if (sec->planar.projectMapPoint(event.worldX, event.worldY, &frac, &dist, &perp) &&
            perp <= std::max(250.0, m_ovWellBufferM)) {
          m_canvas->setMapSyncCursor(true, frac);
          if (event.hasTwtMs && std::isfinite(event.twtMs)) {
            m_statusReadout.cursorText = tr("联动 TWT %1 ms").arg(QString::number(event.twtMs, 'f', 1));
            emit statusReadoutChanged(m_statusReadout);
          }
        }
      }
    }
  } else if (event.kind == LinkageEventKind::SelectionSync &&
             ViewLinkageHub::isWellSelectionDomain(event.selectionDomain) &&
             !event.selectedIds.isEmpty()) {
    m_statusReadout.primaryMetrics = tr("联动井：%1").arg(event.selectedIds.join(QStringLiteral(", ")));
    emit statusReadoutChanged(m_statusReadout);
    m_canvas->update();
  }
}

} // namespace seismic

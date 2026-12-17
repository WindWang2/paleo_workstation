// 层：视图
// paleomainwindow_sectionobjects — 地震剖面数据对象的壳接线：
// 停靠面板、QGIS 平面测线叠加器、剖面画布点位标注叠加、双向位置联动与命令/功能区入口。
#include "paleomainwindow.h"

#include <QAction>
#include <QDebug>
#include <QDialog>
#include <QDockWidget>
#include <SARibbon.h>

#include "notifications/paleonotify.h"
#include "paleoicons.h"
#include "qgis/qgiscanvascontroller.h"
#include "qgis/seismicsectionmapoverlay.h"
#include "seismicsection/seismicsectioncanvas.h"
#include "seismicsection/seismicsectiondockwidget.h"
#include "seismicsection/seismicsectionobjectdialogs.h"
#include "seismicsection/seismicsectionobjectpanel.h"
#include "workspacedockdocuments.h"
#include "workflow/seismicsectionobjectcontroller.h"

#include <algorithm>
#include <cmath>

namespace {

using paleo::seismicobj::SectionKind;
using paleo::seismicobj::SectionPointMarker;
using paleo::seismicobj::SectionPointMarkerEditDialog;
using paleo::seismicobj::SectionPlanarEditDialog;
using paleo::seismicobj::SeismicSectionObject;
using paleo::seismicobj::SeismicSectionObjectController;
using paleo::seismicobj::SeismicSectionObjectPanel;

QVector<seismic::SeismicSectionCanvas::SectionPointMarkerDisplay>
buildCanvasMarkers(const SeismicSectionObject *sec, const QString &activeMarkerId) {
  QVector<seismic::SeismicSectionCanvas::SectionPointMarkerDisplay> out;
  if (!sec) return out;
  out.reserve(sec->markers.size());
  for (const auto &m : sec->markers) {
    seismic::SeismicSectionCanvas::SectionPointMarkerDisplay d;
    d.id = m.id;
    d.name = m.name;
    d.category = m.category;
    d.traceFrac = m.traceFrac;
    d.twtMs = m.twtMs;
    d.color = QColor(m.colorHex);
    d.selected = (!activeMarkerId.isEmpty() && m.id == activeMarkerId);
    d.visible = m.visible;
    out.append(d);
  }
  return out;
}

SeismicSectionObject buildCapturedSectionObject(seismic::SeismicSectionDockWidget *dock) {
  SeismicSectionObject sec;
  if (!dock || !dock->canvas()) return sec;
  auto *canvas = dock->canvas();

  sec.name = dock->currentSectionTitle();
  if (sec.name.trimmed().isEmpty()) sec.name = QObject::tr("地震剖面");

  const int sliceIdx = dock->currentSliceIndex();
  const auto &route = dock->currentRoute();
  const auto &gridPath = dock->currentPathPoints();
  if (!gridPath.empty()) {
    sec.profile.kind = dock->selectedWellIds().isEmpty() ? SectionKind::ArbitraryLine
                                                         : SectionKind::WellLine;
  } else {
    switch (dock->currentSliceType()) {
    case seismic::SgySliceType::Inline: sec.profile.kind = SectionKind::Inline; break;
    case seismic::SgySliceType::Xline: sec.profile.kind = SectionKind::Crossline; break;
    case seismic::SgySliceType::Time: sec.profile.kind = SectionKind::TimeSlice; break;
    }
  }
  sec.profile.lineIndex = sliceIdx;
  sec.profile.sourceVolumePath = dock->currentSourcePath();
  sec.profile.traceCount = canvas->traceCount();
  sec.profile.sampleCount = canvas->sampleCount();
  sec.profile.startTimeMs = canvas->startSampleMs();
  sec.profile.sampleIntervalMs = canvas->sampleIntervalMs();
  sec.profile.endTimeMs =
      canvas->startSampleMs() + std::max(0, canvas->sampleCount() - 1) * canvas->sampleIntervalMs();
  sec.profile.wellIds = dock->selectedWellIds();
  for (const auto &gp : gridPath)
    sec.profile.gridPath.append({gp.x, gp.y});

  sec.planar.crs = canvas->property("seismicSourceCrs").toString();
  if (!route.empty()) {
    for (const auto &pt : route)
      sec.planar.polyline.append({pt.x, pt.y});
  } else {
    const auto &coords = canvas->mapCoords();
    if (coords.size() >= 2) {
      sec.planar.polyline.append({coords.front().x, coords.front().y});
      sec.planar.polyline.append({coords.back().x, coords.back().y});
    } else if (coords.size() == 1) {
      sec.planar.polyline.append({coords.front().x, coords.front().y});
    }
  }
  sec.planar.recomputeMetrics();
  return sec;
}

void wireCanvasAndOverlaySync(PaleoMainWindow *win,
                              SeismicSectionObjectController *ctl,
                              seismic::SeismicSectionDockWidget *secDock,
                              SeismicSectionObjectPanel *panel,
                              SeismicSectionMapOverlay *overlay) {
  auto *canvas = secDock ? secDock->canvas() : nullptr;

  const auto syncViews = [ctl, canvas, overlay] {
    if (!ctl) return;
    if (overlay) {
      overlay->setSections(ctl->collection(), ctl->activeSectionId(), ctl->activeMarkerId());
    }
    if (canvas) {
      canvas->setPointMarkerOverlays(
          buildCanvasMarkers(ctl->activeSection(), ctl->activeMarkerId()));
    }
  };
  QObject::connect(ctl, &SeismicSectionObjectController::collectionChanged, win, syncViews);
  QObject::connect(ctl, &SeismicSectionObjectController::activeSectionChanged, win, syncViews);
  QObject::connect(ctl, &SeismicSectionObjectController::sectionUpdated, win, syncViews);
  QObject::connect(ctl, &SeismicSectionObjectController::activeMarkerChanged, win, syncViews);

  if (canvas) {
    QObject::connect(canvas, &seismic::SeismicSectionCanvas::traceHovered, ctl,
                     [ctl, canvas](int traceIndex, double twtMs, double, float, double mapX, double mapY) {
                       const double frac = canvas->traceCount() > 1
                                               ? static_cast<double>(traceIndex) /
                                                     static_cast<double>(canvas->traceCount() - 1)
                                               : 0.0;
                       ctl->onSectionCursorMoved(frac, twtMs, mapX, mapY);
                     });
    QObject::connect(canvas, &seismic::SeismicSectionCanvas::traceHoverLeft, ctl,
                     &SeismicSectionObjectController::onSectionCursorLeft);
    QObject::connect(canvas, &seismic::SeismicSectionCanvas::traceClicked, ctl,
                     [ctl, canvas](int traceIndex, double twtMs, double, float, double mapX, double mapY) {
                       const double frac = canvas->traceCount() > 1
                                               ? static_cast<double>(traceIndex) /
                                                     static_cast<double>(canvas->traceCount() - 1)
                                               : 0.0;
                       ctl->onSectionPositionClicked(frac, twtMs, mapX, mapY);
                     });
    QObject::connect(canvas, &seismic::SeismicSectionCanvas::pointMarkerPlaced, win,
                     [win, ctl, panel](int traceCol, double traceFrac, double twtMs,
                                        double depthM, double mapX, double mapY) {
                       const auto *sec = ctl->activeSection();
                       if (!sec) {
                         PaleoNotify::warning(win, QObject::tr("无法添加点位标注"),
                                              QObject::tr("请先捕获或选中一个地震剖面对象"));
                         return;
                       }
                       SectionPointMarker seed;
                       seed.tracePos = traceCol;
                       seed.traceFrac = traceFrac;
                       seed.twtMs = twtMs;
                       seed.depthM = depthM;
                       seed.mapX = mapX;
                       seed.mapY = mapY;
                       seed.category = QObject::tr("亮点");
                       QStringList strata;
                       for (const auto &s : sec->strata) strata << s.name;
                       SectionPointMarkerEditDialog dlg(seed, strata, win);
                       if (dlg.exec() != QDialog::Accepted) return;
                       QString err;
                       if (ctl->addMarker(sec->id, dlg.result(), &err).isEmpty()) {
                         PaleoNotify::warning(win, QObject::tr("添加点位标注失败"), err);
                       } else if (panel) {
                         panel->setPointPickModeActive(false);
                       }
                     });
    QObject::connect(canvas, &seismic::SeismicSectionCanvas::pointMarkerClicked, ctl,
                     [ctl](const QString &markerId) {
                       if (!ctl->activeSectionId().isEmpty())
                         ctl->locateMarker(ctl->activeSectionId(), markerId);
                     });
  }

  if (overlay) {
    QObject::connect(overlay, &SeismicSectionMapOverlay::mapPointHovered, ctl,
                     &SeismicSectionObjectController::onMapPointHovered);
    QObject::connect(overlay, &SeismicSectionMapOverlay::mapHoverLeft, ctl,
                     [canvas] {
                       if (canvas) canvas->setMapSyncCursor(false, 0.0);
                     });
    QObject::connect(overlay, &SeismicSectionMapOverlay::mapPointClicked, ctl,
                     &SeismicSectionObjectController::onMapPointClicked);
    QObject::connect(ctl, &SeismicSectionObjectController::mapCursorPositionChanged, overlay,
                     &SeismicSectionMapOverlay::setSectionCursor);
    QObject::connect(ctl, &SeismicSectionObjectController::mapFocusRequested, overlay,
                     &SeismicSectionMapOverlay::focusMapPoint);
  }

  QObject::connect(ctl, &SeismicSectionObjectController::sectionCursorHighlightChanged, win,
                   [canvas](bool visible, double traceFrac, double) {
                     if (canvas) canvas->setMapSyncCursor(visible, traceFrac);
                   });
  QObject::connect(ctl, &SeismicSectionObjectController::sectionPositionFocused, win,
                   [win, canvas, secDock](const QString &, double traceFrac, double, const QString &) {
                     if (canvas) {
                       canvas->setMapSyncCursor(true, traceFrac);
                       canvas->centerOnTraceFrac(traceFrac);
                     }
                     if (secDock) WorkspaceDockDocuments::open(win, secDock);
                   });
}

void wirePanelAndActivation(PaleoMainWindow *win,
                            SeismicSectionObjectController *ctl,
                            seismic::SeismicSectionDockWidget *secDock,
                            SeismicSectionObjectPanel *panel,
                            SeismicSectionMapOverlay *overlay) {
  QObject::connect(panel, &SeismicSectionObjectPanel::pointPickModeToggled, win,
                   [secDock](bool enabled) {
                     if (secDock) {
                       secDock->setPickMode(enabled ? seismic::SectionPickMode::PointMarker
                                                    : seismic::SectionPickMode::None);
                     }
                   });
  QObject::connect(panel, &SeismicSectionObjectPanel::mapOverlayVisibleToggled, win,
                   [overlay](bool visible) {
                     if (overlay) overlay->setOverlayVisible(visible);
                   });
  QObject::connect(panel, &SeismicSectionObjectPanel::mapFocusSectionRequested, win,
                   [ctl, overlay](const QString &sectionId) {
                     const auto *sec = ctl ? ctl->sectionById(sectionId) : nullptr;
                     if (sec && overlay) overlay->focusSectionExtent(*sec);
                   });
  QObject::connect(panel, &SeismicSectionObjectPanel::captureCurrentSectionRequested, win,
                   [win, ctl, secDock] {
                     if (!secDock || !secDock->canvas() || !secDock->canvas()->hasData()) {
                       PaleoNotify::warning(win, QObject::tr("无法捕获剖面"),
                                            QObject::tr("当前地震剖面视口尚无已提取的数据"));
                       return;
                     }
                     SeismicSectionObject seed = buildCapturedSectionObject(secDock);
                     SectionPlanarEditDialog dlg(seed, win);
                     if (dlg.exec() != QDialog::Accepted) return;
                     QString err;
                     if (ctl->createSection(dlg.result(), &err).isEmpty()) {
                       PaleoNotify::warning(win, QObject::tr("保存剖面对象失败"), err);
                     }
                   });
  QObject::connect(ctl, &SeismicSectionObjectController::sectionActivationRequested, win,
                   [win, secDock, overlay](const SeismicSectionObject &sec) {
                     if (overlay) overlay->focusSectionExtent(sec);
                     if (!secDock) return;
                     WorkspaceDockDocuments::open(win, secDock);
                     auto vol = secDock->volume();
                     if (!vol) return;
                     if (sec.profile.kind == SectionKind::Inline && sec.profile.lineIndex >= 0) {
                       secDock->setSectionMode(0);
                       secDock->extractSliceAsync(seismic::SgySliceType::Inline, sec.profile.lineIndex);
                     } else if (sec.profile.kind == SectionKind::Crossline && sec.profile.lineIndex >= 0) {
                       secDock->setSectionMode(1);
                       secDock->extractSliceAsync(seismic::SgySliceType::Xline, sec.profile.lineIndex);
                     } else if (sec.profile.kind == SectionKind::TimeSlice && sec.profile.lineIndex >= 0) {
                       secDock->setSectionMode(2);
                       secDock->extractSliceAsync(seismic::SgySliceType::Time, sec.profile.lineIndex);
                     } else if (sec.profile.gridPath.size() >= 2) {
                       std::vector<glm::ivec2> path;
                       path.reserve(sec.profile.gridPath.size());
                       for (const auto &gp : sec.profile.gridPath)
                         path.push_back(glm::ivec2(gp.first, gp.second));
                       std::vector<glm::dvec2> polyline;
                       polyline.reserve(sec.planar.polyline.size());
                       for (const auto &pt : sec.planar.polyline)
                         polyline.push_back(glm::dvec2(pt.first, pt.second));
                       secDock->extractSectionFromVolumeAsync(
                           vol, path, sec.name, polyline, secDock->candidateWells(), sec.profile.wellIds);
                     }
                   });
}

} // namespace

void PaleoMainWindow::attachSeismicSectionObjects(paleo::seismicobj::SeismicSectionObjectController *controller) {
  if (!controller || m_seismicSectionObjectsDock) return;

  m_seismicSectionObjectsCtl = controller;
  m_seismicSectionObjectsPanel = new paleo::seismicobj::SeismicSectionObjectPanel(controller, this);
  m_seismicSectionObjectsPanel->setReadOnly(m_isProjectReadOnly);

  m_seismicSectionObjectsDock = new PaleoDockWidget(tr("地震剖面对象"), this);
  m_seismicSectionObjectsDock->setObjectName(QStringLiteral("seismicSectionObjectsDock"));
  m_seismicSectionObjectsDock->setWidget(m_seismicSectionObjectsPanel);
  addDockWidget(Qt::RightDockWidgetArea, m_seismicSectionObjectsDock);
  if (m_rightDock)
    tabifyDockWidget(m_rightDock, m_seismicSectionObjectsDock);
  m_seismicSectionObjectsDock->hide();

  connect(this, &PaleoMainWindow::projectReadOnlyChanged, m_seismicSectionObjectsPanel,
          &paleo::seismicobj::SeismicSectionObjectPanel::setReadOnly);

  if (m_canvasCtl && m_canvasCtl->canvas()) {
    m_seismicSectionMapOverlay = new SeismicSectionMapOverlay(m_canvasCtl->canvas(), this);
    m_seismicSectionMapOverlay->setSections(
        controller->collection(), controller->activeSectionId(), controller->activeMarkerId());
  }

  wireCanvasAndOverlaySync(this, controller, m_seismicSectionDock,
                           m_seismicSectionObjectsPanel, m_seismicSectionMapOverlay);
  wirePanelAndActivation(this, controller, m_seismicSectionDock,
                         m_seismicSectionObjectsPanel, m_seismicSectionMapOverlay);

  bindCommand(QStringLiteral("view.seismicSectionObjects"),
              [this](const QVariantMap &) {
                if (!m_seismicSectionObjectsDock) return;
                m_seismicSectionObjectsDock->show();
                m_seismicSectionObjectsDock->raise();
              },
              [this] {
                return m_seismicSectionObjectsDock ? QString() : tr("地震剖面对象面板不可用");
              });
}

void PaleoMainWindow::attachSeismicSectionObjectsRibbonEntry() {
  if (findChild<QAction *>(QStringLiteral("ribbonPredictSeismicSectionObjects"))) return;
  auto *panel = findChild<SARibbonPanel *>(QStringLiteral("ribbonPanel.predict.compare"));
  if (!panel) return;

  auto *act = new QAction(PaleoIcons::qgisTheme(QLatin1String("mActionAddPolyline.svg")),
                          tr("剖面对象"), this);
  act->setObjectName(QStringLiteral("ribbonPredictSeismicSectionObjects"));
  act->setToolTip(tr("管理地震剖面数据对象、地层属性、平面测线与点位标注联动"));
  act->setWhatsThis(act->toolTip());
  panel->addLargeAction(act);
  routeCommand(act, QStringLiteral("view.seismicSectionObjects"));
}

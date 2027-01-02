// 层：视图
#include "ui/seismicsection/seismicsectionobjectdockwiring.h"

#include "domain/seismic/seismicsectionintersection.h"
#include "ui/docking/shellwidgetregistry.h"
#include "ui/notifications/paleonotify.h"
#include "ui/seismicsection/seismicsectioncanvas.h"
#include "ui/seismicsection/seismicsectiondockwidget.h"
#include "ui/seismicsection/seismicsectionobjectdialogs.h"
#include "ui/seismicsection/seismicsectionobjectpanel.h"
#include "ui/workspacedockdocuments.h"
#include "workflow/seismicsectionobjectcontroller.h"

#include <QDialog>
#include <QObject>

#include <algorithm>

namespace paleo::seismicobj {
namespace {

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
    d.symbolShape = m.symbolShape;
    d.note = m.note;
    out.append(d);
  }
  return out;
}

QVector<seismic::SeismicSectionCanvas::SectionZoneDisplay>
buildCanvasZones(const SeismicSectionObject *sec, const QString &activeZoneId) {
  QVector<seismic::SeismicSectionCanvas::SectionZoneDisplay> out;
  if (!sec) return out;
  out.reserve(sec->zones.size());
  for (const auto &z : sec->zones) {
    out.append({z.id, z.name, z.category, z.startFrac, z.endFrac, z.topTwtMs, z.bottomTwtMs,
                QColor(z.colorHex), z.note, !activeZoneId.isEmpty() && z.id == activeZoneId,
                z.visible});
  }
  return out;
}

QVector<seismic::SeismicSectionCanvas::SectionIntersectionDisplay>
buildCanvasIntersections(SeismicSectionObjectController *ctl, const QString &sectionId) {
  QVector<seismic::SeismicSectionCanvas::SectionIntersectionDisplay> out;
  if (!ctl || sectionId.isEmpty()) return out;
  const auto hits = ctl->intersectionsForSection(sectionId, true);
  out.reserve(hits.size());
  for (const auto &h : hits) {
    const QString lbl = h.otherLineCode.isEmpty() ? h.otherSectionName : h.otherLineCode;
    out.append({h.otherSectionId, lbl, h.thisFrac, h.otherFrac, QString()});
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

void wireCanvasSignals(QWidget *dialogParent,
                       SeismicSectionObjectController *ctl,
                       seismic::SeismicSectionDockWidget *secDock,
                       SeismicSectionObjectPanel *panel) {
  auto *canvas = secDock ? secDock->canvas() : nullptr;

  const auto syncCanvas = [ctl, canvas] {
    if (!ctl || !canvas) return;
    const auto *sec = ctl->activeSection();
    canvas->setPointMarkerOverlays(buildCanvasMarkers(sec, ctl->activeMarkerId()));
    canvas->setZoneOverlays(buildCanvasZones(sec, ctl->activeZoneId()));
    canvas->setIntersectionOverlays(
        sec ? buildCanvasIntersections(ctl, sec->id)
            : QVector<seismic::SeismicSectionCanvas::SectionIntersectionDisplay>{});
  };
  QObject::connect(ctl, &SeismicSectionObjectController::collectionChanged, canvas, syncCanvas);
  QObject::connect(ctl, &SeismicSectionObjectController::activeSectionChanged, canvas, syncCanvas);
  QObject::connect(ctl, &SeismicSectionObjectController::sectionUpdated, canvas, syncCanvas);
  QObject::connect(ctl, &SeismicSectionObjectController::activeMarkerChanged, canvas, syncCanvas);
  QObject::connect(ctl, &SeismicSectionObjectController::activeZoneChanged, canvas, syncCanvas);

  if (!canvas) return;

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
  QObject::connect(canvas, &seismic::SeismicSectionCanvas::pointMarkerPlaced, dialogParent,
                   [dialogParent, ctl, panel](int traceCol, double traceFrac, double twtMs,
                                               double depthM, double mapX, double mapY) {
                     const auto *sec = ctl->activeSection();
                     if (!sec) {
                       PaleoNotify::warning(dialogParent, QObject::tr("无法添加点位标注"),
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
                     SectionPointMarkerEditDialog dlg(seed, strata, dialogParent);
                     if (dlg.exec() != QDialog::Accepted) return;
                     if (const auto res = ctl->addMarker(sec->id, dlg.result()); !res) {
                       PaleoNotify::warning(dialogParent, QObject::tr("添加点位标注失败"), res.message());
                     } else if (panel) {
                       panel->setPointPickModeActive(false);
                     }
                   });
  QObject::connect(canvas, &seismic::SeismicSectionCanvas::pointMarkerClicked, ctl,
                   [ctl](const QString &markerId) {
                     if (!ctl->activeSectionId().isEmpty())
                       ctl->locateMarker(ctl->activeSectionId(), markerId);
                   });
  QObject::connect(canvas, &seismic::SeismicSectionCanvas::pointMarkerMoved, ctl,
                   [ctl](const QString &markerId, double traceFrac, double twtMs,
                         double depthM, double mapX, double mapY) {
                     const auto *sec = ctl->activeSection();
                     if (!sec) return;
                     const auto *existing = sec->findMarker(markerId);
                     if (!existing) return;
                     SectionPointMarker moved = *existing;
                     moved.traceFrac = traceFrac;
                     moved.twtMs = twtMs;
                     moved.depthM = depthM;
                     moved.mapX = mapX;
                     moved.mapY = mapY;
                     (void)ctl->updateMarker(sec->id, moved);
                   });
  QObject::connect(canvas, &seismic::SeismicSectionCanvas::zoneAnnotationPlaced, ctl,
                   [ctl](double startFrac, double endFrac, double topTwtMs, double bottomTwtMs) {
                     const auto *sec = ctl->activeSection();
                     if (!sec) return;
                     SectionZoneAnnotation zone;
                     zone.startFrac = startFrac;
                     zone.endFrac = endFrac;
                     zone.topTwtMs = topTwtMs;
                     zone.bottomTwtMs = bottomTwtMs;
                     (void)ctl->addZone(sec->id, zone);
                   });
  QObject::connect(ctl, &SeismicSectionObjectController::sectionCursorHighlightChanged, canvas,
                   [canvas, secDock](bool visible, double traceFrac, double) {
                     // 同一图上光标只由一条通道驱动，避免与联动总线互相覆盖而闪烁。
                     if (!secDock->followsMapCursorViaHub())
                       canvas->setMapSyncCursor(visible, traceFrac);
                   });
  QObject::connect(ctl, &SeismicSectionObjectController::sectionPositionFocused, canvas,
                   [dialogParent, canvas, secDock](const QString &, double traceFrac, double, const QString &) {
                     canvas->setMapSyncCursor(true, traceFrac);
                     canvas->centerOnTraceFrac(traceFrac);
                     if (secDock && dialogParent) {
                       if (auto *docs = paleo::docking::ShellWidgetRegistry::findObjectIn<WorkspaceDockDocuments>(
                               dialogParent, QStringLiteral("workspaceDockDocuments"));
                           docs && docs->openDocument(QStringLiteral("seismicSectionDock")))
                         return;
                       WorkspaceDockDocuments::open(dialogParent, secDock);
                     }
                   });
}

} // namespace

void wireSeismicSectionObjectDock(
    QWidget *dialogParent,
    SeismicSectionObjectController *controller,
    seismic::SeismicSectionDockWidget *secDock,
    SeismicSectionObjectPanel *panel,
    const std::function<void(const SeismicSectionObject &)> &focusSectionOnMap) {
  if (!controller || !dialogParent) return;

  wireCanvasSignals(dialogParent, controller, secDock, panel);

  if (panel) {
    QObject::connect(panel, &SeismicSectionObjectPanel::pointPickModeToggled, dialogParent,
                     [secDock](bool enabled) {
                       if (secDock) {
                         secDock->setPickMode(enabled ? seismic::SectionPickMode::PointMarker
                                                      : seismic::SectionPickMode::None);
                       }
                     });
    QObject::connect(panel, &SeismicSectionObjectPanel::captureCurrentSectionRequested, dialogParent,
                     [dialogParent, controller, secDock] {
                       if (!secDock || !secDock->canvas() || !secDock->canvas()->hasData()) {
                         PaleoNotify::warning(dialogParent, QObject::tr("无法捕获剖面"),
                                              QObject::tr("当前地震剖面视口尚无已提取的数据"));
                         return;
                       }
                       SeismicSectionObject seed = buildCapturedSectionObject(secDock);
                       SectionPlanarEditDialog dlg(seed, dialogParent);
                       if (dlg.exec() != QDialog::Accepted) return;
                       if (const auto res = controller->createSection(dlg.result()); !res) {
                         PaleoNotify::warning(dialogParent, QObject::tr("保存剖面对象失败"), res.message());
                       }
                     });
  }

  QObject::connect(controller, &SeismicSectionObjectController::sectionActivationRequested, dialogParent,
                   [dialogParent, secDock, focusSectionOnMap](const SeismicSectionObject &sec) {
                     if (focusSectionOnMap) focusSectionOnMap(sec);
                     if (!secDock) return;
                     if (auto *docs = paleo::docking::ShellWidgetRegistry::findObjectIn<WorkspaceDockDocuments>(
                             dialogParent, QStringLiteral("workspaceDockDocuments"));
                         !docs || !docs->openDocument(QStringLiteral("seismicSectionDock")))
                       WorkspaceDockDocuments::open(dialogParent, secDock);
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

} // namespace paleo::seismicobj

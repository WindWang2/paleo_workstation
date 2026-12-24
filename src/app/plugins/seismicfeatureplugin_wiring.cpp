// 层：组装根
#include "seismicfeatureplugin_wiring.h"

#include "../../domain/seismic/sectiongeometry.h"
#include "../../domain/seismic/sgycoordinatemapper.h"
#include "../../domain/seismic/sgyvolume.h"
#include "../../linkage/seismicmaplink.h"
#include "../../linkage/viewlinkagehub.h"
#include "../../qgis/qgiscanvascontroller.h"
#include "../../qgis/seismicsectionmapoverlay.h"
#include "../../services/host/ipaleoappcontext.h"
#include "../../services/paleotaskservice.h"
#include "../../services/seismictaskservice.h"
#include "../../services/workspace/viewdescriptor.h"
#include "../../ui/host/ipaleoshellhost.h"
#include "../../ui/host/viewregistry.h"
#include "../../ui/paleoicons.h"
#include "../../ui/seismicsection/seismicsectioncanvas.h"
#include "../../ui/seismicsection/seismicsectiondockwidget.h"
#include "../../ui/seismicsection/seismicsectionobjectdockwiring.h"
#include "../../ui/seismicsection/seismicsectionobjectpanel.h"
#include "../../ui/seismicsection/seismicsectionview.h"
#include "../../workflow/seismicsectionobjectcontroller.h"

#include <QApplication>
#include <QCoreApplication>
#include <QDockWidget>
#include <QPointer>
#include <QWidget>

#include <algorithm>
#include <cmath>

namespace paleo::app::plugins::detail {

seismic::SeismicSectionView *resolveActiveSectionView(
    QWidget *mw,
    paleo::seismicobj::SeismicSectionObjectController *controller) {
  if (!mw) return nullptr;
  // 1. Prefer the view enclosing the currently focused widget.
  for (QWidget *w = QApplication::focusWidget(); w; w = w->parentWidget()) {
    if (auto *sv = qobject_cast<seismic::SeismicSectionView *>(w)) {
      if (mw->isAncestorOf(sv) || sv == mw) return sv;
    }
  }
  const auto views = mw->findChildren<seismic::SeismicSectionView *>();
  // 2. Prefer the focused pane inside a visible CompositeViewTab.
  for (auto *v : views) {
    if (v && v->isVisible() && v->property("paleo.paneFocused").toBool()) return v;
  }
  // 3. Prefer a visible view showing the controller's active section.
  const QString activeId = controller ? controller->activeSectionId() : QString();
  if (!activeId.isEmpty()) {
    for (auto *v : views) {
      if (v && v->isVisible() && v->sectionId() == activeId) return v;
    }
  }
  // 4. Fallback to first visible view.
  for (auto *v : views) {
    if (v && v->isVisible()) return v;
  }
  return nullptr;
}

seismic::SeismicSectionCanvas *resolveActiveSectionCanvas(
    QWidget *mw,
    seismic::SeismicSectionDockWidget *secDock,
    paleo::seismicobj::SeismicSectionObjectController *controller) {
  if (auto *v = resolveActiveSectionView(mw, controller)) {
    if (v->canvas()) return v->canvas();
  }
  return secDock ? secDock->canvas() : nullptr;
}

QString resolveActiveSectionId(
    QWidget *mw,
    paleo::seismicobj::SeismicSectionObjectController *controller) {
  if (auto *v = resolveActiveSectionView(mw, controller)) {
    if (!v->sectionId().isEmpty()) return v->sectionId();
  }
  return controller ? controller->activeSectionId() : QString();
}

namespace {

void startSectionViewExtraction(
    paleo::host::IPaleoAppContext &app,
    const QPointer<seismic::SeismicSectionDockWidget> &safeSecDock,
    seismic::SeismicSectionView *view,
    const paleo::seismicobj::SeismicSectionObject &sec) {
  if (!view || !view->canvas()) return;
  std::shared_ptr<const seismic::SgyVolume> volume;
  if (safeSecDock && safeSecDock->volume() && safeSecDock->volume()->IsLoaded()) {
    volume = safeSecDock->volume();
  } else if (QObject *appObj = app.asQObject()) {
    if (auto *link = appObj->findChild<SeismicMapLink *>()) {
      if (auto v = link->activeVolume(); v && v->IsLoaded()) {
        volume = v;
      }
    }
  }
  if (!volume || !volume->IsLoaded() || !volume->Index()) {
    view->canvas()->setNoDataReason(
        QCoreApplication::translate("SeismicSectionView",
                                    "请先载入三维地震体，再打开「%1」提取剖面波形").arg(sec.name));
    return;
  }
  const auto &idx = *volume->Index();
  std::vector<glm::ivec2> pathPoints;
  auto appendUnique = [&pathPoints, &idx](int il, int xl) {
    const int cIl = std::clamp(il, idx.inlineMin, idx.inlineMax);
    const int cXl = std::clamp(xl, idx.xlineMin, idx.xlineMax);
    if (pathPoints.empty() || pathPoints.back().x != cIl || pathPoints.back().y != cXl) {
      pathPoints.emplace_back(cIl, cXl);
    }
  };
  if (sec.profile.gridPath.size() >= 2) {
    for (const auto &pt : sec.profile.gridPath) {
      appendUnique(pt.first, pt.second);
    }
  } else if (sec.planar.isValid()) {
    const auto mapper = seismic::SgyCoordinateMapper::Fit(idx);
    if (mapper.valid()) {
      for (const auto &pt : sec.planar.polyline) {
        double il = 0.0, xl = 0.0;
        if (mapper.MapXY(pt.first, pt.second, il, xl)) {
          appendUnique(static_cast<int>(std::lround(il)), static_cast<int>(std::lround(xl)));
        }
      }
    }
  }
  if (pathPoints.size() < 2) {
    view->canvas()->setNoDataReason(
        QCoreApplication::translate("SeismicSectionView",
                                    "剖面「%1」测线在当前地震体范围内有效点数不足").arg(sec.name));
    return;
  }
  auto *taskSvc = safeSecDock ? safeSecDock->taskService() : nullptr;
  if (!taskSvc) {
    view->canvas()->setNoDataReason(
        QCoreApplication::translate("SeismicSectionView",
                                    "地震任务服务未就绪，无法提取「%1」").arg(sec.name));
    return;
  }
  std::vector<glm::dvec2> mapPolyline;
  mapPolyline.reserve(static_cast<std::size_t>(sec.planar.polyline.size()));
  for (const auto &pt : sec.planar.polyline) {
    mapPolyline.emplace_back(pt.first, pt.second);
  }
  view->canvas()->setNoDataReason(
      QCoreApplication::translate("SeismicSectionView", "正在提取「%1」剖面波形…").arg(sec.name));
  seismic::SgySectionOptions opts;
  opts.maxColumns = 2048;
  opts.interpolate = false;
  const QPointer<seismic::SeismicSectionView> safeView(view);
  const QString targetSecId = sec.id;
  const QString secName = sec.name;
  PaleoTask *task = taskSvc->startSectionExtraction(
      std::make_shared<seismic::SgyVolume>(*volume), pathPoints, opts,
      [safeView, targetSecId, secName, volume, pathPoints, mapPolyline](
          bool ok, std::shared_ptr<const seismic::SgySliceImage> image,
          const seismic::SeismicSectionExtractionStats &stats, const QString &error) {
        if (!safeView || !safeView->canvas() || safeView->sectionId() != targetSecId) return;
        if (!ok || !image) {
          safeView->canvas()->setNoDataReason(
              QCoreApplication::translate("SeismicSectionView", "剖面「%1」提取失败：%2")
                  .arg(secName, error));
          return;
        }
        std::vector<glm::dvec2> route = mapPolyline;
        if (route.size() != pathPoints.size() && volume->Index()) {
          const auto mapper = seismic::SgyCoordinateMapper::Fit(*volume->Index());
          if (mapper.valid()) {
            route.clear();
            for (const auto &p : pathPoints) {
              double x = 0.0, y = 0.0;
              if (mapper.MapInlineXline(p.x, p.y, x, y)) route.emplace_back(x, y);
            }
          }
        }
        const auto geometry = seismic::SectionGeometry::fromColumns(
            pathPoints, route, stats.columnDistances);
        safeView->canvas()->setProperty("seismicSourceCrs",
                                        QString::fromStdString(stats.coordinateSystem));
        safeView->canvas()->setSectionData(
            *image, float(stats.sampleIntervalMs), stats.firstTimeMs,
            geometry.distancesM, geometry.coordinates);
        safeView->canvas()->setHorizonOverlays(stats.horizons);
        safeView->canvas()->setNoDataReason(QString());
        safeView->syncFromController();
      });
  if (task) {
    const QPointer<PaleoTask> safeTask(task);
    QObject::connect(view, &QObject::destroyed, view, [safeTask] {
      if (safeTask) safeTask->requestCancel();
    });
  }
}

} // namespace

void wireMapOverlayLinkage(
    paleo::host::IPaleoShellHost &shell,
    paleo::seismicobj::SeismicSectionObjectController *controller,
    SeismicSectionMapOverlay *overlay) {
  auto *hub = shell.linkageHub();
  if (!hub || !overlay) return;
  const QString mapEndpointId = QStringLiteral("seismic.map_overlay");
  const QPointer<SeismicSectionMapOverlay> safeOverlay(overlay);
  const QPointer<paleo::seismicobj::SeismicSectionObjectController> safeCtl(controller);
  const QPointer<paleo::workspace::ViewLinkageHub> safeHub(hub);
  hub->registerView(
      mapEndpointId, paleo::workspace::LinkageChannel::A,
      paleo::workspace::ViewCapability::SupportsCursorSync |
          paleo::workspace::ViewCapability::SupportsStratigraphicContext,
      [safeOverlay, safeCtl](const paleo::workspace::ViewLinkageEvent &ev) {
        if (!safeOverlay || ev.originViewId == QLatin1String("seismic.map_overlay")) return;
        const QString crs = (safeCtl && safeCtl->activeSection()) ? safeCtl->activeSection()->planar.crs : QString();
        if (ev.kind == paleo::workspace::LinkageEventKind::SpatialCursor &&
            std::isfinite(ev.worldX) && std::isfinite(ev.worldY)) {
          safeOverlay->setSectionCursor(ev.cursorVisible, ev.worldX, ev.worldY, crs);
        } else if (ev.kind == paleo::workspace::LinkageEventKind::SpatialCursor && !ev.cursorVisible) {
          safeOverlay->setSectionCursor(false, 0.0, 0.0, crs);
        } else if (ev.kind == paleo::workspace::LinkageEventKind::LocationFocus &&
                   std::isfinite(ev.worldX) && std::isfinite(ev.worldY)) {
          safeOverlay->focusMapPoint(ev.worldX, ev.worldY, crs);
        }
      });
  QObject::connect(hub, &paleo::workspace::ViewLinkageHub::viewChannelChanged, overlay,
                   [safeHub, mapEndpointId](const QString &viewId, paleo::workspace::LinkageChannel ch) {
                     if (safeHub && viewId == QLatin1String("surface.compose")) {
                       safeHub->setViewChannel(mapEndpointId, ch);
                     }
                   });
  QObject::connect(overlay, &SeismicSectionMapOverlay::mapPointHovered, overlay,
                   [safeHub](double mapX, double mapY, double) {
                     if (!safeHub) return;
                     const auto ch = safeHub->viewChannel(QStringLiteral("surface.compose"));
                     if (ch == paleo::workspace::LinkageChannel::None) return;
                     paleo::workspace::ViewLinkageEvent ev;
                     ev.kind = paleo::workspace::LinkageEventKind::SpatialCursor;
                     ev.channel = ch;
                     ev.originViewId = QStringLiteral("seismic.map_overlay");
                     ev.cursorVisible = true;
                     ev.worldX = mapX;
                     ev.worldY = mapY;
                     safeHub->publish(ev);
                   });
  QObject::connect(overlay, &SeismicSectionMapOverlay::mapHoverLeft, overlay, [safeHub] {
    if (!safeHub) return;
    const auto ch = safeHub->viewChannel(QStringLiteral("surface.compose"));
    if (ch == paleo::workspace::LinkageChannel::None) return;
    paleo::workspace::ViewLinkageEvent ev;
    ev.kind = paleo::workspace::LinkageEventKind::SpatialCursor;
    ev.channel = ch;
    ev.originViewId = QStringLiteral("seismic.map_overlay");
    ev.cursorVisible = false;
    safeHub->publish(ev);
  });
  QObject::connect(controller, &paleo::seismicobj::SeismicSectionObjectController::activeMarkerChanged,
                   overlay, [safeHub, safeCtl](const QString &sectionId, const QString &markerId) {
                     if (!safeHub || !safeCtl || markerId.isEmpty()) return;
                     const auto ch = safeHub->viewChannel(QStringLiteral("surface.compose"));
                     // fall back to map overlay channel if compose not set
                     const auto channel = (ch == paleo::workspace::LinkageChannel::None)
                                             ? safeHub->viewChannel(QStringLiteral("seismic.map_overlay"))
                                             : ch;
                     if (channel == paleo::workspace::LinkageChannel::None) return;
                     const auto *sec = safeCtl->sectionById(sectionId);
                     const auto *mk = sec ? sec->findMarker(markerId) : nullptr;
                     paleo::workspace::ViewLinkageEvent ev;
                     ev.kind = paleo::workspace::LinkageEventKind::SelectionSync;
                     ev.channel = channel;
                     ev.originViewId = QStringLiteral("seismic.section_marker");
                     ev.sectionId = sectionId;
                     ev.markerId = markerId;
                     if (mk) {
                       ev.traceFraction = mk->traceFrac;
                       if (std::isfinite(mk->twtMs)) {
                         ev.twtMs = mk->twtMs;
                         ev.hasTwtMs = true;
                       }
                       if (std::isfinite(mk->mapX) && std::isfinite(mk->mapY)) {
                         ev.worldX = mk->mapX;
                         ev.worldY = mk->mapY;
                       }
                       ev.unitId = mk->strat.unitId;
                       ev.unitDisplayName = mk->stratumName;
                     }
                     ev.selectionDomain = QStringLiteral("seismic.section_marker");
                     ev.selectedIds = QStringList{
                         sectionId + QLatin1Char('#') + QStringLiteral("marker:") + markerId};
                     safeHub->publish(ev);
                   });

  QObject::connect(overlay, &QObject::destroyed, overlay, [safeHub, mapEndpointId] {
    if (safeHub) safeHub->unregisterView(mapEndpointId);
  });
}

void attachWindowSeismicSectionObjects(
    paleo::host::IPaleoAppContext &app,
    paleo::host::IPaleoShellHost &shell,
    paleo::seismicobj::SeismicSectionObjectController *controller) {
  QWidget *mw = shell.mainWindowWidget();
  if (!mw || !controller) return;
  if (shell.findDockWidget(QStringLiteral("seismicSectionObjectsDock"))) return;

  auto *panel = new paleo::seismicobj::SeismicSectionObjectPanel(controller, mw);
  panel->setReadOnly(shell.isProjectReadOnly());

  QDockWidget *dock = shell.addDomainDock(
      QStringLiteral("seismicSectionObjectsDock"),
      QCoreApplication::translate("PaleoMainWindow", "地震剖面对象"),
      Qt::RightDockWidgetArea,
      panel,
      QStringLiteral("pagePanelDock"),
      true);

  const QPointer<paleo::seismicobj::SeismicSectionObjectPanel> safePanel(panel);
  shell.registerReadOnlyHook([safePanel](bool readOnly) {
    if (safePanel) safePanel->setReadOnly(readOnly);
  });

  SeismicSectionMapOverlay *overlay = nullptr;
  auto *canvasCtl = app.findService<QgisCanvasController>(
      QString::fromLatin1(paleo::host::ServiceIds::kQgisCanvasController));
  if (canvasCtl && canvasCtl->canvas()) {
    overlay = new SeismicSectionMapOverlay(canvasCtl->canvas(), mw);
    overlay->setObjectName(QStringLiteral("seismicSectionMapOverlay"));
    overlay->setSections(controller->collection(), controller->activeSectionId(), controller->activeMarkerId());

    const QPointer<SeismicSectionMapOverlay> safeOverlay(overlay);
    const QPointer<paleo::seismicobj::SeismicSectionObjectController> safeCtl(controller);
    const auto syncOverlay = [safeCtl, safeOverlay] {
      if (!safeCtl || !safeOverlay) return;
      safeOverlay->setSections(safeCtl->collection(), safeCtl->activeSectionId(),
                               safeCtl->activeMarkerId(), safeCtl->activeZoneId());
    };
    QObject::connect(controller, &paleo::seismicobj::SeismicSectionObjectController::collectionChanged,
                     overlay, syncOverlay);
    QObject::connect(controller, &paleo::seismicobj::SeismicSectionObjectController::activeSectionChanged,
                     overlay, syncOverlay);
    QObject::connect(controller, &paleo::seismicobj::SeismicSectionObjectController::sectionUpdated,
                     overlay, syncOverlay);
    QObject::connect(controller, &paleo::seismicobj::SeismicSectionObjectController::activeMarkerChanged,
                     overlay, syncOverlay);
    QObject::connect(controller, &paleo::seismicobj::SeismicSectionObjectController::activeZoneChanged,
                     overlay, syncOverlay);
    QObject::connect(overlay, &SeismicSectionMapOverlay::mapPointHovered, controller,
                     &paleo::seismicobj::SeismicSectionObjectController::onMapPointHovered);
    QObject::connect(overlay, &SeismicSectionMapOverlay::mapHoverLeft, controller,
                     [safeCtl] {
                       if (safeCtl) safeCtl->sectionCursorHighlightChanged(false, 0.0, 0.0);
                     });
    QObject::connect(overlay, &SeismicSectionMapOverlay::mapPointClicked, controller,
                     &paleo::seismicobj::SeismicSectionObjectController::onMapPointClicked);
    QObject::connect(controller, &paleo::seismicobj::SeismicSectionObjectController::mapCursorPositionChanged,
                     overlay, &SeismicSectionMapOverlay::setSectionCursor);
    QObject::connect(controller, &paleo::seismicobj::SeismicSectionObjectController::mapFocusRequested,
                     overlay, &SeismicSectionMapOverlay::focusMapPoint);
    QObject::connect(panel, &paleo::seismicobj::SeismicSectionObjectPanel::mapOverlayVisibleToggled,
                     overlay, &SeismicSectionMapOverlay::setOverlayVisible);
    QObject::connect(panel, &paleo::seismicobj::SeismicSectionObjectPanel::mapFocusSectionRequested,
                     overlay, [safeCtl, safeOverlay](const QString &sectionId) {
                       if (!safeCtl || !safeOverlay) return;
                       if (const auto *sec = safeCtl->sectionById(sectionId)) {
                         safeOverlay->focusSectionExtent(*sec);
                       }
                     });
    wireMapOverlayLinkage(shell, controller, overlay);
  }

  wireDataListSeismicSections(mw, shell, controller, overlay);
  wireOneStepSectionDraw(app, shell, controller, overlay);
  bindProjectSectionTo3DCommand(mw, shell, controller);

  auto *secDock = mw->findChild<seismic::SeismicSectionDockWidget *>(QStringLiteral("seismicSectionDock"));
  const QPointer<QWidget> safeMwRes(mw);
  const QPointer<seismic::SeismicSectionDockWidget> safeDockRes(secDock);
  const QPointer<paleo::seismicobj::SeismicSectionObjectController> safeCtlRes(controller);
  auto resolveCanvas = [safeMwRes, safeDockRes, safeCtlRes]() -> seismic::SeismicSectionCanvas * {
    return resolveActiveSectionCanvas(safeMwRes.data(), safeDockRes.data(), safeCtlRes.data());
  };
  bindSectionExportAndEvidenceCommands(app, mw, shell, controller, resolveCanvas);
  if (auto *registry = shell.viewRegistry()) {
    const QString viewTypeId = QString::fromLatin1(paleo::workspace::ViewTypeIds::kSeismicSection);
    registry->unregisterFactory(viewTypeId);
    seismic::SeismicSectionViewFactoryHooks hooks;
    const QPointer<seismic::SeismicSectionDockWidget> safeSecDock(secDock);
    const QPointer<SeismicSectionMapOverlay> safeOverlayForViews(overlay);
    const QPointer<paleo::seismicobj::SeismicSectionObjectController> safeCtlForViews(controller);
    auto openViews = std::make_shared<QList<QPointer<seismic::SeismicSectionView>>>();
    auto syncCompanionIds = [openViews, safeOverlayForViews, safeCtlForViews]() {
      if (!safeOverlayForViews || !safeCtlForViews) return;
      QSet<QString> ids;
      for (int i = openViews->size() - 1; i >= 0; --i) {
        const auto v = openViews->at(i);
        if (!v) {
          openViews->removeAt(i);
        } else if (!v->sectionId().isEmpty()) {
          ids.insert(v->sectionId());
        }
      }
      safeOverlayForViews->setCompanionSectionIds(ids);
      safeOverlayForViews->setSections(safeCtlForViews->collection(),
                                       safeCtlForViews->activeSectionId(),
                                       safeCtlForViews->activeMarkerId(),
                                       safeCtlForViews->activeZoneId());
    };
    hooks.linkageHub = shell.linkageHub();
    hooks.isReadOnly = [&shell] { return shell.isProjectReadOnly(); };
    hooks.onViewCreated = [&shell, openViews, syncCompanionIds](seismic::SeismicSectionView *view) {
      const QPointer<seismic::SeismicSectionView> safeView(view);
      shell.registerReadOnlyHook([safeView](bool readOnly) {
        if (safeView) safeView->setReadOnly(readOnly);
      });
      if (view) {
        openViews->append(view);
        QObject::connect(view, &QObject::destroyed, view, [syncCompanionIds] {
          syncCompanionIds();
        });
        QObject::connect(view, &seismic::SeismicSectionView::titleChanged, view,
                         [syncCompanionIds](const QString &) { syncCompanionIds(); });
        syncCompanionIds();
      }
    };
    hooks.loadSectionData = [&app, safeSecDock](seismic::SeismicSectionView *view,
                                                const paleo::seismicobj::SeismicSectionObject &sec) {
      startSectionViewExtraction(app, safeSecDock, view, sec);
    };
    hooks.jumpToIntersection = [&shell](const QString &otherId, double) {
      shell.triggerCommand(QStringLiteral("view.openSeismicSectionTab"),
                           QVariantMap{{QStringLiteral("sectionId"), otherId}});
    };
    hooks.projectTo3D = [&shell](const QString &sectionId) {
      shell.triggerCommand(QStringLiteral("view.projectSectionTo3D"),
                           QVariantMap{{QStringLiteral("sectionId"), sectionId}});
    };
    hooks.exportPresentation = [&shell](const QString &sectionId) {
      shell.triggerCommand(QStringLiteral("seismic.exportPresentation"),
                           QVariantMap{{QStringLiteral("sectionId"), sectionId}});
    };
    hooks.markAsEvidence = [&shell](const QString &sectionId, const QString &markerId) {
      shell.triggerCommand(QStringLiteral("seismic.linkMarkerAsEvidence"),
                           QVariantMap{{QStringLiteral("sectionId"), sectionId},
                                       {QStringLiteral("markerId"), markerId}});
    };
    hooks.addMarkerAsSource = [&shell](const QString &sectionId, const QString &markerId) {
      shell.triggerCommand(QStringLiteral("compose.sourcesink.addFromSeismicMarker"),
                           QVariantMap{{QStringLiteral("sectionId"), sectionId},
                                       {QStringLiteral("markerId"), markerId}});
    };
    (void)registry->registerFactory(seismic::createSeismicSectionViewFactory(controller, hooks));
  }
  wireSeismicOutlineAndInspector(mw, shell, controller, secDock, overlay);
  const QPointer<SeismicSectionMapOverlay> safeOverlayForDock(overlay);
  paleo::seismicobj::wireSeismicSectionObjectDock(
      mw, controller, secDock, panel,
      [safeOverlayForDock](const paleo::seismicobj::SeismicSectionObject &sec) {
        if (safeOverlayForDock) safeOverlayForDock->focusSectionExtent(sec);
      });

  const QPointer<QDockWidget> safeDock(dock);
  shell.bindCommand(
      QStringLiteral("view.seismicSectionObjects"),
      [safeDock](const paleo::command::CommandContext &, const QVariantMap &) {
        if (!safeDock) return;
        safeDock->show();
        safeDock->raise();
      },
      [safeDock](const paleo::command::CommandContext &) {
        paleo::command::CommandState st;
        st.enabled = !safeDock.isNull();
        if (!st.enabled) {
          st.reason = QCoreApplication::translate("PaleoMainWindow", "地震剖面对象面板不可用");
        }
        return st;
      });

  shell.addRibbonLargeAction(
      QStringLiteral("ribbonPanel.predict.compare"),
      QStringLiteral("ribbonPredictSeismicSectionObjects"),
      PaleoIcons::qgisTheme(QLatin1String("mActionAddPolyline.svg")),
      QCoreApplication::translate("PaleoMainWindow", "剖面对象"),
      QCoreApplication::translate("PaleoMainWindow",
                                  "管理地震剖面数据对象、地层属性、平面测线与点位标注联动"),
      QStringLiteral("view.seismicSectionObjects"));
}

} // namespace paleo::app::plugins::detail

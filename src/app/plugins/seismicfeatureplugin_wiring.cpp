// 层：组装根
#include "seismicfeatureplugin_wiring.h"

#include "../../linkage/viewlinkagehub.h"
#include "../../qgis/qgiscanvascontroller.h"
#include "../../qgis/seismicsectionmapoverlay.h"
#include "../../services/host/ipaleoappcontext.h"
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

#include <QCoreApplication>
#include <QDockWidget>
#include <QPointer>
#include <QWidget>

#include <cmath>

namespace paleo::app::plugins::detail {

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
  auto resolveCanvas = [safeMwRes, safeDockRes]() -> seismic::SeismicSectionCanvas * {
    if (safeMwRes) {
      for (auto *v : safeMwRes->findChildren<seismic::SeismicSectionView *>()) {
        if (v && v->isVisible() && v->canvas()) return v->canvas();
      }
    }
    return safeDockRes ? safeDockRes->canvas() : nullptr;
  };
  bindSectionExportAndEvidenceCommands(app, mw, shell, controller, resolveCanvas);
  if (auto *registry = shell.viewRegistry()) {
    const QString viewTypeId = QString::fromLatin1(paleo::workspace::ViewTypeIds::kSeismicSection);
    registry->unregisterFactory(viewTypeId);
    seismic::SeismicSectionViewFactoryHooks hooks;
    const QPointer<seismic::SeismicSectionDockWidget> safeSecDock(secDock);
    hooks.linkageHub = shell.linkageHub();
    hooks.loadSectionData = [safeSecDock](seismic::SeismicSectionView *view,
                                          const paleo::seismicobj::SeismicSectionObject &sec) {
      if (!view || !view->canvas() || !safeSecDock || !safeSecDock->canvas()) return;
      if (safeSecDock->currentSectionTitle() == sec.name && safeSecDock->canvas()->hasData()) {
        // Mirror current dock display state until dedicated per-view extraction is triggered.
        view->canvas()->setNoDataReason(QString());
      } else {
        view->canvas()->setNoDataReason(
            QCoreApplication::translate("SeismicSectionView",
                                        "双击「工区数据」中的剖面或载入地震体以提取「%1」").arg(sec.name));
      }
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

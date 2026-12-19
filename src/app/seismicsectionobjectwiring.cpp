// 层：组装根
#include "seismicsectionobjectwiring.h"

#include "appcontexthostadapter.h"
#include "../metadata/seismicsectionobjectstore.h"
#include "../qgis/qgiscanvascontroller.h"
#include "../qgis/seismicsectionmapoverlay.h"
#include "../services/host/ipaleoappcontext.h"
#include "../ui/host/ipaleoshellhost.h"
#include "../ui/host/paleoshellhostadapter.h"
#include "../ui/paleoicons.h"
#include "../ui/seismicsection/seismicsectiondockwidget.h"
#include "../ui/seismicsection/seismicsectionobjectdockwiring.h"
#include "../ui/seismicsection/seismicsectionobjectpanel.h"
#include "../workflow/seismicsectionobjectcontroller.h"

#include <QCoreApplication>
#include <QDebug>
#include <QDockWidget>
#include <QObject>
#include <QPointer>

namespace paleo::app {
namespace {

class SectionObjectWiringHost : public QObject {
public:
  SectionObjectWiringHost(::metadata::SeismicSectionObjectStore &&s,
                          paleo::seismicobj::SeismicSectionObjectController *c,
                          QObject *parent)
      : QObject(parent), store(std::move(s)), controller(c) {
    if (controller) controller->setStore(&store);
  }

  ::metadata::SeismicSectionObjectStore store;
  paleo::seismicobj::SeismicSectionObjectController *controller = nullptr;
};

void bindToProject(paleo::host::IPaleoAppContext &app,
                   SectionObjectWiringHost *host,
                   const QString &qgzPath) {
  if (!host || !host->controller) return;
  if (qgzPath.isEmpty()) {
    host->controller->clear();
    host->store.rebind(QString(), nullptr);
    return;
  }
  const QString metaPath = qgzPath + QStringLiteral(".project.sqlite");
  host->store.rebind(metaPath, app.projectStore());
  host->store.setReadOnly(app.isProjectReadOnly());
  const auto opened = host->store.open();
  if (!opened) {
    qWarning() << "AppContext: seismic section object store open failed" << metaPath << opened.message();
    return;
  }
  const auto loaded = host->controller->loadFromStore();
  if (!loaded) {
    qWarning() << "AppContext: seismic section object load failed" << metaPath << loaded.message();
  }
}

void attachWindowSeismicSectionObjects(
    paleo::host::IPaleoAppContext &app,
    paleo::host::IPaleoShellHost &shell,
    paleo::seismicobj::SeismicSectionObjectController *controller) {
  QWidget *mw = shell.mainWindowWidget();
  if (!mw) return;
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

    const auto syncOverlay = [controller, overlay] {
      overlay->setSections(controller->collection(), controller->activeSectionId(), controller->activeMarkerId());
    };
    QObject::connect(controller, &paleo::seismicobj::SeismicSectionObjectController::collectionChanged,
                     overlay, syncOverlay);
    QObject::connect(controller, &paleo::seismicobj::SeismicSectionObjectController::activeSectionChanged,
                     overlay, syncOverlay);
    QObject::connect(controller, &paleo::seismicobj::SeismicSectionObjectController::sectionUpdated,
                     overlay, syncOverlay);
    QObject::connect(controller, &paleo::seismicobj::SeismicSectionObjectController::activeMarkerChanged,
                     overlay, syncOverlay);
    QObject::connect(overlay, &SeismicSectionMapOverlay::mapPointHovered, controller,
                     &paleo::seismicobj::SeismicSectionObjectController::onMapPointHovered);
    QObject::connect(overlay, &SeismicSectionMapOverlay::mapHoverLeft, controller,
                     [controller] { controller->sectionCursorHighlightChanged(false, 0.0, 0.0); });
    QObject::connect(overlay, &SeismicSectionMapOverlay::mapPointClicked, controller,
                     &paleo::seismicobj::SeismicSectionObjectController::onMapPointClicked);
    QObject::connect(controller, &paleo::seismicobj::SeismicSectionObjectController::mapCursorPositionChanged,
                     overlay, &SeismicSectionMapOverlay::setSectionCursor);
    QObject::connect(controller, &paleo::seismicobj::SeismicSectionObjectController::mapFocusRequested,
                     overlay, &SeismicSectionMapOverlay::focusMapPoint);
    QObject::connect(panel, &paleo::seismicobj::SeismicSectionObjectPanel::mapOverlayVisibleToggled,
                     overlay, &SeismicSectionMapOverlay::setOverlayVisible);
    QObject::connect(panel, &paleo::seismicobj::SeismicSectionObjectPanel::mapFocusSectionRequested,
                     overlay, [controller, overlay](const QString &sectionId) {
                       const auto *sec = controller->sectionById(sectionId);
                       if (sec) overlay->focusSectionExtent(*sec);
                     });
  }

  auto *secDock = mw->findChild<seismic::SeismicSectionDockWidget *>(QStringLiteral("seismicSectionDock"));
  paleo::seismicobj::wireSeismicSectionObjectDock(
      mw, controller, secDock, panel,
      [overlay](const paleo::seismicobj::SeismicSectionObject &sec) {
        if (overlay) overlay->focusSectionExtent(sec);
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

} // namespace

void installSeismicSectionObjectsOnHost(paleo::host::IPaleoAppContext &app,
                                        paleo::host::IPaleoShellHost &shell) {
  QObject *appObj = app.asQObject();
  if (!appObj) return;

  auto *controller = appObj->findChild<paleo::seismicobj::SeismicSectionObjectController *>(
      QStringLiteral("seismicSectionObjectController"));
  auto *host = static_cast<SectionObjectWiringHost *>(
      appObj->findChild<QObject *>(QStringLiteral("seismicSectionObjectWiringHost")));

  if (!controller || !host) {
    controller = new paleo::seismicobj::SeismicSectionObjectController(appObj);
    controller->setObjectName(QStringLiteral("seismicSectionObjectController"));
    app.registerService(
        QString::fromLatin1(paleo::host::ServiceIds::kSeismicSectionObjectController),
        controller);

    ::metadata::SeismicSectionObjectStore store;
    host = new SectionObjectWiringHost(std::move(store), controller, appObj);
    host->setObjectName(QStringLiteral("seismicSectionObjectWiringHost"));

    const QPointer<SectionObjectWiringHost> safeHost(host);
    app.registerProjectOpenedHook([&app, safeHost](const QString &qgzPath) {
      if (safeHost) bindToProject(app, safeHost.data(), qgzPath);
    });
    app.registerProjectClosingHook([safeHost] {
      if (!safeHost) return;
      if (safeHost->controller) safeHost->controller->clear();
      safeHost->store.rebind(QString(), nullptr);
    });
    app.registerReadOnlyChangedHook([safeHost](bool readOnly) {
      if (safeHost) safeHost->store.setReadOnly(readOnly);
    });

    const QString openPath = app.currentProjectPath();
    if (!openPath.isEmpty()) {
      bindToProject(app, host, openPath);
    }
  }

  attachWindowSeismicSectionObjects(app, shell, controller);
}

void installSeismicSectionObjects(AppContext *ctx, PaleoMainWindow *window) {
  if (!ctx || !window) return;
  auto *appHost = AppContextHostAdapter::ensureForContext(ctx);
  auto *shellHost = paleo::host::PaleoShellHostAdapter::ensureForWindow(window);
  if (!appHost || !shellHost) return;
  installSeismicSectionObjectsOnHost(*appHost, *shellHost);
}

} // namespace paleo::app

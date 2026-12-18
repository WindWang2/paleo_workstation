// 层：组装根
#include "seismicsectionobjectwiring.h"

#include "appcontext.h"
#include "../metadata/seismicsectionobjectstore.h"
#include "../qgis/qgiscanvascontroller.h"
#include "../qgis/qgisprojectservice.h"
#include "../qgis/seismicsectionmapoverlay.h"
#include "../ui/commandactionbinder.h"
#include "../ui/paleoicons.h"
#include "../ui/paleomainwindow.h"
#include "../ui/seismicsection/seismicsectiondockwidget.h"
#include "../ui/seismicsection/seismicsectionobjectdockwiring.h"
#include "../ui/seismicsection/seismicsectionobjectpanel.h"
#include "../workflow/commanddispatcher.h"
#include "../workflow/seismicsectionobjectcontroller.h"

#include <QAction>
#include <QCoreApplication>
#include <QDebug>
#include <QDockWidget>
#include <QFileInfo>
#include <QObject>
#include <SARibbon.h>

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

void bindToProject(AppContext *ctx, SectionObjectWiringHost *host, const QString &qgzPath) {
  if (!ctx || !host || !host->controller) return;
  if (qgzPath.isEmpty()) {
    host->controller->clear();
    host->store.rebind(QString(), nullptr);
    return;
  }
  const QString metaPath = qgzPath + QStringLiteral(".project.sqlite");
  host->store.rebind(metaPath, ctx->store());
  host->store.setReadOnly(ctx->isProjectReadOnly());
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
    AppContext *ctx,
    PaleoMainWindow *window,
    paleo::seismicobj::SeismicSectionObjectController *controller) {
  if (window->findChild<QDockWidget *>(QStringLiteral("seismicSectionObjectsDock"))) return;

  auto *panel = new paleo::seismicobj::SeismicSectionObjectPanel(controller, window);
  panel->setReadOnly(window->isProjectReadOnly());

  auto *dock = new PaleoDockWidget(
      QCoreApplication::translate("PaleoMainWindow", "地震剖面对象"), window);
  dock->setObjectName(QStringLiteral("seismicSectionObjectsDock"));
  dock->setWidget(panel);
  window->addDockWidget(Qt::RightDockWidgetArea, dock);
  if (auto *rightDock = window->findChild<QDockWidget *>(QStringLiteral("pagePanelDock"))) {
    window->tabifyDockWidget(rightDock, dock);
  }
  dock->hide();

  QObject::connect(window, &PaleoMainWindow::projectReadOnlyChanged, panel,
                   &paleo::seismicobj::SeismicSectionObjectPanel::setReadOnly);

  SeismicSectionMapOverlay *overlay = nullptr;
  if (ctx->canvasCtl() && ctx->canvasCtl()->canvas()) {
    overlay = new SeismicSectionMapOverlay(ctx->canvasCtl()->canvas(), window);
    overlay->setObjectName(QStringLiteral("seismicSectionMapOverlay"));
    overlay->setSections(controller->collection(), controller->activeSectionId(), controller->activeMarkerId());

    const auto syncOverlay = [controller, overlay] {
      overlay->setSections(controller->collection(), controller->activeSectionId(), controller->activeMarkerId());
    };
    QObject::connect(controller, &paleo::seismicobj::SeismicSectionObjectController::collectionChanged, overlay, syncOverlay);
    QObject::connect(controller, &paleo::seismicobj::SeismicSectionObjectController::activeSectionChanged, overlay, syncOverlay);
    QObject::connect(controller, &paleo::seismicobj::SeismicSectionObjectController::sectionUpdated, overlay, syncOverlay);
    QObject::connect(controller, &paleo::seismicobj::SeismicSectionObjectController::activeMarkerChanged, overlay, syncOverlay);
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

  auto *secDock = window->findChild<seismic::SeismicSectionDockWidget *>(QStringLiteral("seismicSectionDock"));
  paleo::seismicobj::wireSeismicSectionObjectDock(
      window, controller, secDock, panel,
      [overlay](const paleo::seismicobj::SeismicSectionObject &sec) {
        if (overlay) overlay->focusSectionExtent(sec);
      });

  if (auto *dispatcher = window->commandDispatcher()) {
    dispatcher->bind(QStringLiteral("view.seismicSectionObjects"),
                     [dock](const paleo::command::CommandContext &, const QVariantMap &) {
          if (!dock) return;
          dock->show();
          dock->raise();
        },
        [dock](const paleo::command::CommandContext &) {
          paleo::command::CommandState st;
          st.enabled = dock != nullptr;
          if (!st.enabled) {
            st.reason = QCoreApplication::translate("PaleoMainWindow", "地震剖面对象面板不可用");
          }
          return st;
        });
  }

  if (!window->findChild<QAction *>(QStringLiteral("ribbonPredictSeismicSectionObjects"))) {
    if (auto *ribbonPanel = window->findChild<SARibbonPanel *>(QStringLiteral("ribbonPanel.predict.compare"))) {
      auto *act = new QAction(PaleoIcons::qgisTheme(QLatin1String("mActionAddPolyline.svg")),
                              QCoreApplication::translate("PaleoMainWindow", "剖面对象"), window);
      act->setObjectName(QStringLiteral("ribbonPredictSeismicSectionObjects"));
      act->setToolTip(QCoreApplication::translate(
          "PaleoMainWindow", "管理地震剖面数据对象、地层属性、平面测线与点位标注联动"));
      act->setWhatsThis(act->toolTip());
      ribbonPanel->addLargeAction(act);
      if (auto *binder = window->commandBinder()) {
        binder->route(act, QStringLiteral("view.seismicSectionObjects"));
      }
    }
  }
}

} // namespace

void installSeismicSectionObjects(AppContext *ctx, PaleoMainWindow *window) {
  if (!ctx || !window) return;

  auto *controller = ctx->findChild<paleo::seismicobj::SeismicSectionObjectController *>(
      QStringLiteral("seismicSectionObjectController"));
  SectionObjectWiringHost *host = static_cast<SectionObjectWiringHost *>(
      ctx->findChild<QObject *>(QStringLiteral("seismicSectionObjectWiringHost")));

  if (!controller || !host) {
    controller = new paleo::seismicobj::SeismicSectionObjectController(ctx);
    controller->setObjectName(QStringLiteral("seismicSectionObjectController"));

    ::metadata::SeismicSectionObjectStore store;
    host = new SectionObjectWiringHost(std::move(store), controller, ctx);
    host->setObjectName(QStringLiteral("seismicSectionObjectWiringHost"));

    if (QgisProjectService *projSvc = ctx->projectSvc()) {
      QObject::connect(projSvc, &QgisProjectService::projectOpened, host,
                       [ctx, host](const QString &qgzPath) { bindToProject(ctx, host, qgzPath); });
      QObject::connect(projSvc, &QgisProjectService::projectAboutToClose, host,
                       [host] {
                         if (host->controller) host->controller->clear();
                         host->store.rebind(QString(), nullptr);
                       });
      if (!projSvc->projectPath().isEmpty() && !projSvc->isOpening()) {
        bindToProject(ctx, host, projSvc->projectPath());
      }
    }
    QObject::connect(ctx, &AppContext::projectReadOnlyChanged, host, [host](bool readOnly) {
      host->store.setReadOnly(readOnly);
    });
  }

  attachWindowSeismicSectionObjects(ctx, window, controller);
}

} // namespace paleo::app

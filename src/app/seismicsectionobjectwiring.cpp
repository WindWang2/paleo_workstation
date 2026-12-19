// 层：组装根
#include "seismicsectionobjectwiring.h"

#include "appcontext.h"
#include "../metadata/seismicsectionobjectstore.h"
#include "../qgis/qgisprojectservice.h"
#include "../ui/paleomainwindow.h"
#include "../workflow/seismicsectionobjectcontroller.h"

#include <QDebug>
#include <QFileInfo>
#include <QObject>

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

  window->attachSeismicSectionObjects(controller);
  window->attachSeismicSectionObjectsRibbonEntry();
}

} // namespace paleo::app

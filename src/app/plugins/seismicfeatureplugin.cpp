// 层：组装根
#include "seismicfeatureplugin.h"
#include "seismicfeatureplugin_wiring.h"

#include "../../metadata/seismicsectionobjectstore.h"
#include "../../qgis/seismicsectionmapoverlay.h"
#include "../../services/host/ipaleoappcontext.h"
#include "../../ui/host/ipaleoshellhost.h"
#include "../../workflow/seismicsectionobjectcontroller.h"

#include <QDebug>
#include <QDockWidget>
#include <QPointer>
#include <QWidget>

namespace paleo::app::plugins {
namespace {

class SectionObjectWiringHost final : public QObject {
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
  if (const auto opened = host->store.open(); !opened) {
    qWarning() << "SeismicFeaturePlugin: seismic section object store open failed" << metaPath
               << opened.code() << opened.message();
    return;
  }
  if (const auto loaded = host->controller->loadFromStore(); !loaded) {
    qWarning() << "SeismicFeaturePlugin: seismic section object load failed" << metaPath
               << loaded.code() << loaded.message();
  }
}

} // namespace

SeismicFeaturePlugin::SeismicFeaturePlugin(QObject *parent) : QObject(parent) {}

SeismicFeaturePlugin::~SeismicFeaturePlugin() {
  shutdown();
}

QString SeismicFeaturePlugin::pluginId() const {
  return QStringLiteral("paleo.seismic");
}

QString SeismicFeaturePlugin::displayName() const {
  return QStringLiteral("Seismic Section & 3D Workspace");
}

QStringList SeismicFeaturePlugin::dependsOn() const {
  return {QStringLiteral("paleo.data_preview")};
}

paleo::VoidResult SeismicFeaturePlugin::initialize(paleo::host::IPaleoAppContext &app) {
  QObject *appObj = app.asQObject();
  if (!appObj) {
    return paleo::VoidResult::error(QStringLiteral("plugin.seismic.init"),
                                    QStringLiteral("Host app context QObject is null"));
  }
  m_app = &app;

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
    m_projectOpenedHandle = app.registerProjectOpenedHook([&app, safeHost](const QString &qgzPath) {
      if (safeHost) bindToProject(app, safeHost.data(), qgzPath);
    });
    m_projectClosingHandle = app.registerProjectClosingHook([safeHost] {
      if (!safeHost) return;
      if (safeHost->controller) safeHost->controller->clear();
      safeHost->store.rebind(QString(), nullptr);
    });
    m_readOnlyHandle = app.registerReadOnlyChangedHook([safeHost](bool readOnly) {
      if (safeHost) safeHost->store.setReadOnly(readOnly);
    });

    const QString openPath = app.currentProjectPath();
    if (!openPath.isEmpty()) {
      bindToProject(app, host, openPath);
    }
  }

  m_controller = controller;
  m_hostObject = host;
  return paleo::VoidResult::ok({});
}

paleo::VoidResult SeismicFeaturePlugin::attachWindow(paleo::host::IPaleoShellHost &shell) {
  if (!m_app || !m_controller) {
    return paleo::VoidResult::error(QStringLiteral("plugin.seismic.attach"),
                                    QStringLiteral("Seismic plugin not initialized"));
  }
  detail::attachWindowSeismicSectionObjects(*m_app, shell, m_controller.data());
  return paleo::VoidResult::ok({});
}

void SeismicFeaturePlugin::detachWindow(paleo::host::IPaleoShellHost &shell) {
  QWidget *mw = shell.mainWindowWidget();
  if (!mw) return;
  if (QDockWidget *dock = shell.findDockWidget(QStringLiteral("seismicSectionObjectsDock"))) {
    dock->close();
    dock->deleteLater();
  }
  if (auto *overlay = mw->findChild<SeismicSectionMapOverlay *>(QStringLiteral("seismicSectionMapOverlay"))) {
    overlay->deleteLater();
  }
}

void SeismicFeaturePlugin::shutdown() {
  if (m_app) {
    if (m_projectOpenedHandle > 0) {
      m_app->unregisterLifecycleHook(m_projectOpenedHandle);
      m_projectOpenedHandle = 0;
    }
    if (m_projectClosingHandle > 0) {
      m_app->unregisterLifecycleHook(m_projectClosingHandle);
      m_projectClosingHandle = 0;
    }
    if (m_readOnlyHandle > 0) {
      m_app->unregisterLifecycleHook(m_readOnlyHandle);
      m_readOnlyHandle = 0;
    }
    m_app->unregisterService(
        QString::fromLatin1(paleo::host::ServiceIds::kSeismicSectionObjectController));
    m_app = nullptr;
  }
  if (m_hostObject) {
    if (auto *host = static_cast<SectionObjectWiringHost *>(m_hostObject.data())) {
      if (host->controller) host->controller->setStore(nullptr);
    }
    m_hostObject->deleteLater();
    m_hostObject.clear();
  }
  if (m_controller) {
    m_controller->deleteLater();
    m_controller.clear();
  }
}

} // namespace paleo::app::plugins

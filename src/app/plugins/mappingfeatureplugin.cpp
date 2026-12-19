// 层：组装根
#include "mappingfeatureplugin.h"

#include "../../services/host/ipaleoappcontext.h"
#include "../../ui/host/ipaleoshellhost.h"
#include "../../workflow/mappingworkbench.h"

namespace paleo::app::plugins {

MappingFeaturePlugin::MappingFeaturePlugin(QObject *parent) : QObject(parent) {}

QString MappingFeaturePlugin::pluginId() const {
  return QStringLiteral("paleo.mapping");
}

QString MappingFeaturePlugin::displayName() const {
  return QStringLiteral("Mapping & Layout Workspace");
}

QStringList MappingFeaturePlugin::dependsOn() const {
  return {QStringLiteral("paleo.data_preview"),
          QStringLiteral("paleo.stratigraphy"),
          QStringLiteral("paleo.seismic")};
}

paleo::VoidResult MappingFeaturePlugin::initialize(paleo::host::IPaleoAppContext &app) {
  m_app = &app;
  (void)app.findService<MappingWorkbench>(
      QString::fromLatin1(paleo::host::ServiceIds::kMappingWorkbench));
  return paleo::VoidResult::ok({});
}

paleo::VoidResult MappingFeaturePlugin::attachWindow(paleo::host::IPaleoShellHost &shell) {
  (void)shell;
  return paleo::VoidResult::ok({});
}

void MappingFeaturePlugin::detachWindow(paleo::host::IPaleoShellHost &shell) {
  (void)shell;
}

void MappingFeaturePlugin::shutdown() {
  m_app = nullptr;
}

} // namespace paleo::app::plugins

// 层：组装根
#include "stratigraphyfeatureplugin.h"

#include "../../services/host/ipaleoappcontext.h"
#include "../../ui/host/ipaleoshellhost.h"
#include "../../workflow/stratigraphyworkflow.h"

namespace paleo::app::plugins {

StratigraphyFeaturePlugin::StratigraphyFeaturePlugin(QObject *parent) : QObject(parent) {}

QString StratigraphyFeaturePlugin::pluginId() const {
  return QStringLiteral("paleo.stratigraphy");
}

QString StratigraphyFeaturePlugin::displayName() const {
  return QStringLiteral("Stratigraphy & Well Section");
}

QStringList StratigraphyFeaturePlugin::dependsOn() const {
  return {QStringLiteral("paleo.data_preview")};
}

paleo::host::PluginShellDeclaration StratigraphyFeaturePlugin::shellDeclaration() const {
  paleo::host::PluginShellDeclaration decl;
  decl.modules.append({QStringLiteral("correlation"), "地层", QStringLiteral("layers"),
                       QStringLiteral("view.stage.correlation"), 20});
  return decl;
}

paleo::VoidResult StratigraphyFeaturePlugin::initialize(paleo::host::IPaleoAppContext &app) {
  m_app = &app;
  // Touch StratigraphyWorkflow service resolution when present in the host context.
  (void)app.findService<StratigraphyWorkflow>(
      QString::fromLatin1(paleo::host::ServiceIds::kStratigraphyWorkflow));
  return paleo::VoidResult::ok({});
}

paleo::VoidResult StratigraphyFeaturePlugin::attachWindow(paleo::host::IPaleoShellHost &shell) {
  (void)shell;
  return paleo::VoidResult::ok({});
}

void StratigraphyFeaturePlugin::detachWindow(paleo::host::IPaleoShellHost &shell) {
  (void)shell;
}

void StratigraphyFeaturePlugin::shutdown() {
  m_app = nullptr;
}

} // namespace paleo::app::plugins

// 层：组装根
#include "vdbfeatureplugin.h"

#include "vdbhostwiring.h"
#include "../../services/host/ipaleoappcontext.h"

namespace paleo::vdb {

VdbFeaturePlugin::VdbFeaturePlugin(QObject *parent) : QObject(parent) {}

QString VdbFeaturePlugin::pluginId() const {
  return QStringLiteral("paleo.vdb");
}

QString VdbFeaturePlugin::displayName() const {
  return QStringLiteral("VDB Data Exchange");
}

QStringList VdbFeaturePlugin::dependsOn() const {
  return {QStringLiteral("paleo.data_preview")};
}

paleo::host::PluginShellDeclaration VdbFeaturePlugin::shellDeclaration() const {
  return vdbShellDeclaration();
}

paleo::VoidResult VdbFeaturePlugin::initialize(paleo::host::IPaleoAppContext &app) {
  m_app = &app;
  if (!ensureVdbExchangeWorkflow(app)) {
    return paleo::VoidResult::error(QStringLiteral("plugin.vdb.init"),
                                    QStringLiteral("Failed to create VDB exchange workflow"));
  }
  return paleo::VoidResult::ok({});
}

paleo::VoidResult VdbFeaturePlugin::attachWindow(paleo::host::IPaleoShellHost &shell) {
  if (!m_app) {
    return paleo::VoidResult::error(QStringLiteral("plugin.vdb.attach"),
                                    QStringLiteral("VDB plugin not initialized"));
  }
  attachVdbExchangeWindow(*m_app, shell);
  return paleo::VoidResult::ok({});
}

void VdbFeaturePlugin::detachWindow(paleo::host::IPaleoShellHost &shell) {
  detachVdbExchangeWindow(shell);
}

void VdbFeaturePlugin::shutdown() {
  if (m_app) {
    m_app->unregisterService(QString::fromLatin1(paleo::host::ServiceIds::kVdbExchangeWorkflow));
    m_app = nullptr;
  }
}

} // namespace paleo::vdb

// 层：组装根
#pragma once

#include "../../services/host/ipaleofeatureplugin.h"

#include <QObject>

namespace paleo::vdb {

// Dynamically loaded feature plugin owning VDB data exchange (service + workflow + dialogs).
class VdbFeaturePlugin final : public QObject, public paleo::host::IPaleoFeaturePlugin {
  Q_OBJECT
  Q_PLUGIN_METADATA(IID PALEO_FEATURE_PLUGIN_IID)
  Q_INTERFACES(paleo::host::IPaleoFeaturePlugin)

public:
  explicit VdbFeaturePlugin(QObject *parent = nullptr);
  ~VdbFeaturePlugin() override = default;

  QString pluginId() const override;
  QString displayName() const override;
  QStringList dependsOn() const override;
  paleo::host::PluginShellDeclaration shellDeclaration() const override;

  paleo::VoidResult initialize(paleo::host::IPaleoAppContext &app) override;
  paleo::VoidResult attachWindow(paleo::host::IPaleoShellHost &shell) override;
  void detachWindow(paleo::host::IPaleoShellHost &shell) override;
  void shutdown() override;

private:
  paleo::host::IPaleoAppContext *m_app = nullptr;
};

} // namespace paleo::vdb

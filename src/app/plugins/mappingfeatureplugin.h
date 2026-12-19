// 层：组装根
#pragma once

#include "../../services/host/ipaleofeatureplugin.h"

#include <QObject>

namespace paleo::app::plugins {

// Runtime feature plugin for Constraint, Mapping Workbench, and Layout Workspace.
class MappingFeaturePlugin final : public QObject, public paleo::host::IPaleoFeaturePlugin {
  Q_OBJECT
  Q_PLUGIN_METADATA(IID PALEO_FEATURE_PLUGIN_IID)
  Q_INTERFACES(paleo::host::IPaleoFeaturePlugin)

public:
  explicit MappingFeaturePlugin(QObject *parent = nullptr);
  ~MappingFeaturePlugin() override = default;

  QString pluginId() const override;
  QString displayName() const override;
  QStringList dependsOn() const override;

  paleo::VoidResult initialize(paleo::host::IPaleoAppContext &app) override;
  paleo::VoidResult attachWindow(paleo::host::IPaleoShellHost &shell) override;
  void detachWindow(paleo::host::IPaleoShellHost &shell) override;
  void shutdown() override;

private:
  paleo::host::IPaleoAppContext *m_app = nullptr;
};

} // namespace paleo::app::plugins

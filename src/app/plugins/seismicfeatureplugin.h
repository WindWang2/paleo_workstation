// 层：组装根
#pragma once

#include "../../services/host/ipaleofeatureplugin.h"

#include <QObject>
#include <QPointer>

namespace paleo::seismicobj {
class SeismicSectionObjectController;
}

namespace paleo::app::plugins {

// Runtime feature plugin owning Seismic Section Objects, map overlay linkage,
// and shell panel/ribbon command mounting.
class SeismicFeaturePlugin final : public QObject, public paleo::host::IPaleoFeaturePlugin {
  Q_OBJECT
  Q_PLUGIN_METADATA(IID PALEO_FEATURE_PLUGIN_IID)
  Q_INTERFACES(paleo::host::IPaleoFeaturePlugin)

public:
  explicit SeismicFeaturePlugin(QObject *parent = nullptr);
  ~SeismicFeaturePlugin() override;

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
  QPointer<QObject> m_hostObject;
  QPointer<paleo::seismicobj::SeismicSectionObjectController> m_controller;
  int m_projectOpenedHandle = 0;
  int m_projectClosingHandle = 0;
  int m_readOnlyHandle = 0;
};

} // namespace paleo::app::plugins

// 层：数据
#pragma once

#include "../../domain/result.h"
#include "pluginshelldeclaration.h"

#include <QObject>
#include <QString>
#include <QStringList>

namespace paleo::host {

class IPaleoAppContext;
class IPaleoShellHost;

inline constexpr int kPaleoPluginAbiVersion = 2;

// Qt QPluginLoader / Q_PLUGIN_METADATA entrypoint implemented by every runtime domain plugin.
class IPaleoFeaturePlugin {
public:
  virtual ~IPaleoFeaturePlugin() = default;

  virtual int abiVersion() const { return kPaleoPluginAbiVersion; }
  virtual QString pluginId() const = 0;
  virtual QString displayName() const = 0;
  virtual QStringList dependsOn() const { return {}; }
  virtual PluginShellDeclaration shellDeclaration() const { return {}; }

  virtual paleo::VoidResult initialize(IPaleoAppContext &app) = 0;
  virtual paleo::VoidResult attachWindow(IPaleoShellHost &shell) = 0;
  virtual void detachWindow(IPaleoShellHost &shell) = 0;
  virtual void shutdown() = 0;
};

} // namespace paleo::host

#define PALEO_FEATURE_PLUGIN_IID "com.paleo.IPaleoFeaturePlugin/2.0"
Q_DECLARE_INTERFACE(paleo::host::IPaleoFeaturePlugin, PALEO_FEATURE_PLUGIN_IID)

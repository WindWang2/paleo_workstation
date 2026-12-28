// 层：测试壳
#include <QtPlugin>
#include <QObject>

#include "../../src/services/host/ipaleoappcontext.h"
#include "../../src/services/host/ipaleofeatureplugin.h"

class TstPluginBeta final : public QObject, public paleo::host::IPaleoFeaturePlugin {
  Q_OBJECT
  Q_PLUGIN_METADATA(IID PALEO_FEATURE_PLUGIN_IID)
  Q_INTERFACES(paleo::host::IPaleoFeaturePlugin)
public:
  int abiVersion() const override { return paleo::host::kPaleoPluginAbiVersion; }
  QString pluginId() const override { return QStringLiteral("test.beta"); }
  QString displayName() const override { return QStringLiteral("Test Beta"); }
  QStringList dependsOn() const override { return {QStringLiteral("test.alpha")}; }

  paleo::VoidResult initialize(paleo::host::IPaleoAppContext &app) override {
    if (auto *order = app.findService<QStringList>(QStringLiteral("test.initOrder"))) {
      order->append(pluginId());
    }
    return paleo::VoidResult::ok({});
  }

  paleo::VoidResult attachWindow(paleo::host::IPaleoShellHost &) override {
    return paleo::VoidResult::ok({});
  }
  void detachWindow(paleo::host::IPaleoShellHost &) override {}
  void shutdown() override {}
};

#include "tst_plugin_beta.moc"

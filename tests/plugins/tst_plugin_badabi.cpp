// 层：测试壳
#include <QtPlugin>
#include <QObject>

#include "../../src/services/host/ipaleofeatureplugin.h"

class TstPluginBadAbi final : public QObject, public paleo::host::IPaleoFeaturePlugin {
  Q_OBJECT
  Q_PLUGIN_METADATA(IID PALEO_FEATURE_PLUGIN_IID)
  Q_INTERFACES(paleo::host::IPaleoFeaturePlugin)
public:
  // 模拟按 ABI v2 编译的旧插件：IID 相同但 abiVersion 为 2，宿主必须拒绝加载。
  int abiVersion() const override { return 2; }
  QString pluginId() const override { return QStringLiteral("test.badabi"); }
  QString displayName() const override { return QStringLiteral("Test Bad ABI"); }

  paleo::VoidResult initialize(paleo::host::IPaleoAppContext &) override {
    return paleo::VoidResult::ok({});
  }
  paleo::VoidResult attachWindow(paleo::host::IPaleoShellHost &) override {
    return paleo::VoidResult::ok({});
  }
  void detachWindow(paleo::host::IPaleoShellHost &) override {}
  void shutdown() override {}
};

#include "tst_plugin_badabi.moc"

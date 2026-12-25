// 层：组装根
#pragma once

#include "../../services/host/ipaleofeatureplugin.h"

#include <QObject>
#include <memory>
#include <unordered_map>

class QWidget;

namespace paleo::app::plugins {

class DataPageHostBridge;

// Feature plugin anchoring the Data & Preview domain host bridge (IDataPageHost)
// so downstream domain plugins can navigate DataPage without linking shell headers.
class DataPreviewFeaturePlugin final : public QObject, public paleo::host::IPaleoFeaturePlugin {
  Q_OBJECT
  Q_PLUGIN_METADATA(IID PALEO_FEATURE_PLUGIN_IID)
  Q_INTERFACES(paleo::host::IPaleoFeaturePlugin)

public:
  explicit DataPreviewFeaturePlugin(QObject *parent = nullptr);
  ~DataPreviewFeaturePlugin() override;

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
  std::unordered_map<QWidget *, std::unique_ptr<DataPageHostBridge>> m_bridges;
};

} // namespace paleo::app::plugins

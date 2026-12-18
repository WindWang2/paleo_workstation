// 层：功能
#pragma once

#include "../services/host/ipaleofeatureplugin.h"

#include <QObject>

#include <memory>

class PaleoOnnxService;

namespace paleo::ai {

class LocalOnnxBackendAdapter;

// Dynamically loaded feature plugin owning local ONNX Runtime inference
// (built when PALEO_LOCKED_ORT is enabled).
class PaleoOnnxPlugin final : public QObject, public paleo::host::IPaleoFeaturePlugin {
  Q_OBJECT
  Q_PLUGIN_METADATA(IID PALEO_FEATURE_PLUGIN_IID)
  Q_INTERFACES(paleo::host::IPaleoFeaturePlugin)

public:
  explicit PaleoOnnxPlugin(QObject *parent = nullptr);
  ~PaleoOnnxPlugin() override;

  QString pluginId() const override;
  QString displayName() const override;

  paleo::VoidResult initialize(paleo::host::IPaleoAppContext &app) override;
  paleo::VoidResult attachWindow(paleo::host::IPaleoShellHost &shell) override;
  void detachWindow(paleo::host::IPaleoShellHost &shell) override;
  void shutdown() override;

private:
  paleo::host::IPaleoAppContext *m_app = nullptr;
  int m_projectOpenedHandle = 0;
  std::unique_ptr<PaleoOnnxService> m_service;
  std::unique_ptr<LocalOnnxBackendAdapter> m_backend;
};

} // namespace paleo::ai

// 层：组装根
#pragma once

#include "../../services/host/ipaleofeatureplugin.h"

#include <QMetaObject>
#include <QObject>
#include <QVector>

#include <unordered_map>

class QWidget;

namespace paleo::app::plugins {

// Runtime feature plugin representing the Stratigraphy & Well-Correlation domain.
class StratigraphyFeaturePlugin final : public QObject, public paleo::host::IPaleoFeaturePlugin {
  Q_OBJECT
  Q_PLUGIN_METADATA(IID PALEO_FEATURE_PLUGIN_IID)
  Q_INTERFACES(paleo::host::IPaleoFeaturePlugin)

public:
  explicit StratigraphyFeaturePlugin(QObject *parent = nullptr);
  ~StratigraphyFeaturePlugin() override;

  QString pluginId() const override;
  QString displayName() const override;
  QStringList dependsOn() const override;
  paleo::host::PluginShellDeclaration shellDeclaration() const override;

  paleo::VoidResult initialize(paleo::host::IPaleoAppContext &app) override;
  paleo::VoidResult attachWindow(paleo::host::IPaleoShellHost &shell) override;
  void detachWindow(paleo::host::IPaleoShellHost &shell) override;
  void shutdown() override;

private:
  struct WindowAttachment {
    QVector<int> shellHookHandles;
    QVector<QMetaObject::Connection> connections;
  };

  paleo::host::IPaleoAppContext *m_app = nullptr;
  bool m_projectReadOnly = false;
  std::unordered_map<QWidget *, WindowAttachment> m_attachments;
};

} // namespace paleo::app::plugins

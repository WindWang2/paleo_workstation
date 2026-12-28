// 层：组装根
#pragma once

#include "../../services/host/ipaleofeatureplugin.h"

#include <QMetaObject>
#include <QObject>
#include <QVector>
#include <QPointer>

namespace SourceSink {
class SourceSinkWorkflow;
class SourceSinkDrawController;
} // namespace SourceSink

namespace paleo::app::plugins {

// Runtime feature plugin for Constraint, Mapping Workbench, Source-Sink, and Layout Workspace.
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
  paleo::host::PluginShellDeclaration shellDeclaration() const override;

  paleo::VoidResult initialize(paleo::host::IPaleoAppContext &app) override;
  paleo::VoidResult attachWindow(paleo::host::IPaleoShellHost &shell) override;
  void detachWindow(paleo::host::IPaleoShellHost &shell) override;
  void shutdown() override;

private:
  paleo::host::IPaleoAppContext *m_app = nullptr;
  QPointer<SourceSink::SourceSinkWorkflow> m_sourceSinkWf;
  QPointer<SourceSink::SourceSinkDrawController> m_sourceSinkCtl;
  int m_projectOpenedHandle = 0;
  int m_readOnlyHandle = 0;
  int m_shellReadOnlyHandle = 0;
  int m_sourceSinkInspectorReadOnlyHandle = 0;
  int m_shellProjectResetHandle = 0;
  QVector<QMetaObject::Connection> m_windowConnections;
};

} // namespace paleo::app::plugins

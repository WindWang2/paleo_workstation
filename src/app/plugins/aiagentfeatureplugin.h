// 层：组装根
#pragma once

#include "../../services/host/ipaleofeatureplugin.h"

#include <QMetaObject>
#include <QObject>
#include <QPointer>
#include <QVector>

#include <unordered_map>

class PythonConsoleController;
class QWidget;

namespace paleo::app::plugins {

// Runtime feature plugin for the AI & Agent Workspace (gracefully degrades when local ONNX plugin is absent).
// Owns LLM diagnostics workflow, AI configuration dialogs, and the Python scripting console/REPL UI & controller.
class AiAgentFeaturePlugin final : public QObject, public paleo::host::IPaleoFeaturePlugin {
  Q_OBJECT
  Q_PLUGIN_METADATA(IID PALEO_FEATURE_PLUGIN_IID)
  Q_INTERFACES(paleo::host::IPaleoFeaturePlugin)

public:
  explicit AiAgentFeaturePlugin(QObject *parent = nullptr);
  ~AiAgentFeaturePlugin() override;

  QString pluginId() const override;
  QString displayName() const override;
  QStringList dependsOn() const override;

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
  QPointer<PythonConsoleController> m_pythonConsole;
  bool m_hasLocalOnnx = false;
  bool m_projectReadOnly = false;
  std::unordered_map<QWidget *, WindowAttachment> m_attachments;
};

} // namespace paleo::app::plugins

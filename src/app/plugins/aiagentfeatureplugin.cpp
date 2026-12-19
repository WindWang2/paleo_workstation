// 层：组装根
#include "aiagentfeatureplugin.h"

#include "../../services/host/ilocalonnxbackend.h"
#include "../../services/host/ipaleoappcontext.h"
#include "../../ui/host/ipaleoshellhost.h"
#include "../../workflow/aichatcontroller.h"

namespace paleo::app::plugins {

AiAgentFeaturePlugin::AiAgentFeaturePlugin(QObject *parent) : QObject(parent) {}

QString AiAgentFeaturePlugin::pluginId() const {
  return QStringLiteral("paleo.ai_agent");
}

QString AiAgentFeaturePlugin::displayName() const {
  return QStringLiteral("AI & Agent Workspace");
}

QStringList AiAgentFeaturePlugin::dependsOn() const {
  return {QStringLiteral("paleo.data_preview")};
}

paleo::VoidResult AiAgentFeaturePlugin::initialize(paleo::host::IPaleoAppContext &app) {
  m_app = &app;
  auto *onnx = app.findService<paleo::host::ILocalOnnxBackend>(
      QString::fromLatin1(paleo::host::ServiceIds::kLocalOnnxBackend));
  m_hasLocalOnnx = (onnx != nullptr && onnx->isRuntimeAvailable());
  (void)app.findService<AiChatController>(
      QString::fromLatin1(paleo::host::ServiceIds::kAiChatController));
  return paleo::VoidResult::ok({});
}

paleo::VoidResult AiAgentFeaturePlugin::attachWindow(paleo::host::IPaleoShellHost &shell) {
  (void)shell;
  return paleo::VoidResult::ok({});
}

void AiAgentFeaturePlugin::detachWindow(paleo::host::IPaleoShellHost &shell) {
  (void)shell;
}

void AiAgentFeaturePlugin::shutdown() {
  m_hasLocalOnnx = false;
  m_app = nullptr;
}

} // namespace paleo::app::plugins

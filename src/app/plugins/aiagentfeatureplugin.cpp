// 层：组装根
#include "aiagentfeatureplugin.h"

#include "../../services/host/ilocalonnxbackend.h"
#include "../../services/host/ipaleoappcontext.h"
#include "../../ui/host/ipaleoshellhost.h"
#include "../../workflow/aichatcontroller.h"

#include <QPointer>
#include <QWidget>

namespace paleo::app::plugins {

AiAgentFeaturePlugin::AiAgentFeaturePlugin(QObject *parent) : QObject(parent) {}

AiAgentFeaturePlugin::~AiAgentFeaturePlugin() {
  shutdown();
}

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
  QWidget *mw = shell.mainWindowWidget();
  if (!mw) {
    return paleo::VoidResult::ok({});
  }
  if (m_attachments.find(mw) != m_attachments.end()) {
    return paleo::VoidResult::ok({});
  }

  WindowAttachment att;
  m_projectReadOnly = shell.isProjectReadOnly();

  const QPointer<AiAgentFeaturePlugin> self(this);
  att.shellHookHandles.append(shell.registerProjectResetHook([self]() {
    if (!self || !self->m_app) return;
    if (auto *chat = self->m_app->findService<AiChatController>(
            QString::fromLatin1(paleo::host::ServiceIds::kAiChatController))) {
      chat->cancel();
    }
  }));
  att.shellHookHandles.append(shell.registerReadOnlyHook([self](bool readOnly) {
    if (!self) return;
    self->m_projectReadOnly = readOnly;
  }));

  m_attachments.emplace(mw, std::move(att));
  return paleo::VoidResult::ok({});
}

void AiAgentFeaturePlugin::detachWindow(paleo::host::IPaleoShellHost &shell) {
  QWidget *mw = shell.mainWindowWidget();
  if (!mw) {
    return;
  }
  auto it = m_attachments.find(mw);
  if (it == m_attachments.end()) {
    return;
  }
  for (const auto &conn : it->second.connections) {
    QObject::disconnect(conn);
  }
  for (int handle : it->second.shellHookHandles) {
    if (handle > 0) {
      shell.unregisterShellHook(handle);
    }
  }
  m_attachments.erase(it);
}

void AiAgentFeaturePlugin::shutdown() {
  for (auto &[mw, att] : m_attachments) {
    (void)mw;
    for (const auto &conn : att.connections) {
      QObject::disconnect(conn);
    }
  }
  m_attachments.clear();
  m_hasLocalOnnx = false;
  m_projectReadOnly = false;
  m_app = nullptr;
}

} // namespace paleo::app::plugins

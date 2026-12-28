// 层：组装根
#include "stratigraphyfeatureplugin.h"

#include "../../services/host/ipaleoappcontext.h"
#include "../../ui/host/ipaleoshellhost.h"
#include "../../workflow/stratigraphyworkflow.h"

#include <QPointer>
#include <QWidget>

namespace paleo::app::plugins {

StratigraphyFeaturePlugin::StratigraphyFeaturePlugin(QObject *parent) : QObject(parent) {}

StratigraphyFeaturePlugin::~StratigraphyFeaturePlugin() {
  shutdown();
}

QString StratigraphyFeaturePlugin::pluginId() const {
  return QStringLiteral("paleo.stratigraphy");
}

QString StratigraphyFeaturePlugin::displayName() const {
  return QStringLiteral("Stratigraphy & Well Section");
}

QStringList StratigraphyFeaturePlugin::dependsOn() const {
  return {QStringLiteral("paleo.data_preview")};
}

paleo::host::PluginShellDeclaration StratigraphyFeaturePlugin::shellDeclaration() const {
  paleo::host::PluginShellDeclaration decl;
  decl.modules.append({QStringLiteral("correlation"), "地层", QStringLiteral("layers"),
                       QStringLiteral("view.stage.correlation"), 20});
  return decl;
}

paleo::VoidResult StratigraphyFeaturePlugin::initialize(paleo::host::IPaleoAppContext &app) {
  m_app = &app;
  (void)app.findService<StratigraphyWorkflow>(
      QString::fromLatin1(paleo::host::ServiceIds::kStratigraphyWorkflow));
  return paleo::VoidResult::ok({});
}

paleo::VoidResult StratigraphyFeaturePlugin::attachWindow(paleo::host::IPaleoShellHost &shell) {
  QWidget *mw = shell.mainWindowWidget();
  if (!mw) {
    return paleo::VoidResult::ok({});
  }
  if (m_attachments.find(mw) != m_attachments.end()) {
    return paleo::VoidResult::ok({});
  }

  WindowAttachment att;
  m_projectReadOnly = shell.isProjectReadOnly();

  const QPointer<StratigraphyFeaturePlugin> self(this);
  att.shellHookHandles.append(shell.registerProjectResetHook([self]() {
    if (!self || !self->m_app) return;
    if (auto *wf = self->m_app->findService<StratigraphyWorkflow>(
            QString::fromLatin1(paleo::host::ServiceIds::kStratigraphyWorkflow))) {
      wf->cancel();
    }
  }));
  att.shellHookHandles.append(shell.registerReadOnlyHook([self](bool readOnly) {
    if (!self) return;
    self->m_projectReadOnly = readOnly;
  }));

  m_attachments.emplace(mw, std::move(att));
  return paleo::VoidResult::ok({});
}

void StratigraphyFeaturePlugin::detachWindow(paleo::host::IPaleoShellHost &shell) {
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

void StratigraphyFeaturePlugin::shutdown() {
  for (auto &[mw, att] : m_attachments) {
    (void)mw;
    for (const auto &conn : att.connections) {
      QObject::disconnect(conn);
    }
  }
  m_attachments.clear();
  m_projectReadOnly = false;
  m_app = nullptr;
}

} // namespace paleo::app::plugins

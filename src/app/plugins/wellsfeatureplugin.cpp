// 层：组装根
#include "wellsfeatureplugin.h"

#include "../../services/host/ipaleoappcontext.h"
#include "../../ui/host/ipaleoshellhost.h"
#include "../../ui/welltops/welltopseditordialog.h"

#include <QMainWindow>
#include <QPointer>
#include <QStatusBar>
#include <QWidget>

namespace paleo::app::plugins {

WellsFeaturePlugin::WellsFeaturePlugin(QObject *parent) : QObject(parent) {}

WellsFeaturePlugin::~WellsFeaturePlugin() {
  shutdown();
}

QString WellsFeaturePlugin::pluginId() const {
  return QStringLiteral("paleo.wells");
}

QString WellsFeaturePlugin::displayName() const {
  return QStringLiteral("Wells & Well Composite");
}

QStringList WellsFeaturePlugin::dependsOn() const {
  return {QStringLiteral("paleo.data_preview")};
}

paleo::VoidResult WellsFeaturePlugin::initialize(paleo::host::IPaleoAppContext &app) {
  m_app = &app;
  m_projectReadOnly = app.isProjectReadOnly();
  return paleo::VoidResult::ok({});
}

paleo::VoidResult WellsFeaturePlugin::attachWindow(paleo::host::IPaleoShellHost &shell) {
  QWidget *mw = shell.mainWindowWidget();
  if (!mw) {
    return paleo::VoidResult::ok({});
  }
  if (m_attachments.find(mw) != m_attachments.end()) {
    return paleo::VoidResult::ok({});
  }

  WindowAttachment att;
  m_projectReadOnly = shell.isProjectReadOnly();

  const QPointer<WellsFeaturePlugin> self(this);
  const QPointer<QWidget> mwPtr(mw);

  att.shellHookHandles.append(shell.registerProjectResetHook([self]() {
    if (!self) return;
  }));
  att.shellHookHandles.append(shell.registerReadOnlyHook([self](bool readOnly) {
    if (!self) return;
    self->m_projectReadOnly = readOnly;
  }));

  shell.bindCommand(
      QStringLiteral("wells.editTops"),
      [self, mwPtr](const paleo::command::CommandContext &, const QVariantMap &params) {
        if (!self || !self->m_app || !mwPtr) return;
        const QString projectDir = self->m_app->currentProjectDir();
        if (projectDir.isEmpty()) {
          if (auto *mainWin = qobject_cast<QMainWindow *>(mwPtr.data())) {
            if (auto *sb = mainWin->statusBar()) {
              sb->showMessage(QObject::tr("先打开工程再编辑分层（新版本需要受管目录）"));
            }
          }
          return;
        }
        const QString assetId = params.value(QStringLiteral("assetId")).toString();
        WellTopsEditorDialog dlg(self->m_app->catalog(), projectDir, assetId, mwPtr.data());
        dlg.exec();
      });

  m_attachments.emplace(mw, std::move(att));
  return paleo::VoidResult::ok({});
}

void WellsFeaturePlugin::detachWindow(paleo::host::IPaleoShellHost &shell) {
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

void WellsFeaturePlugin::shutdown() {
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

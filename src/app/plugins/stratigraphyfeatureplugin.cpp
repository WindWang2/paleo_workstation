// 层：组装根
#include "stratigraphyfeatureplugin.h"

#include "../../linkage/viewlinkagehub.h"
#include "../../services/host/ipaleoappcontext.h"
#include "../../services/workspace/viewdescriptor.h"
#include "../../ui/host/ipaleoshellhost.h"
#include "../../ui/host/viewregistry.h"
#include "../../ui/pages/stratigraphypage.h"
#include "../../ui/workspace/stratigraphycorrview.h"
#include "../../workflow/stratigraphyworkflow.h"

#include <QAction>
#include <QCoreApplication>
#include <QFileInfo>
#include <QMetaObject>
#include <QStackedWidget>
#include <QWidget>

namespace paleo::app::plugins {

StratigraphyFeaturePlugin::SaveParticipant::SaveParticipant(QPointer<StratigraphyWorkflow> wf)
    : m_workflow(std::move(wf)) {}

bool StratigraphyFeaturePlugin::SaveParticipant::isBusy() const {
  return m_workflow && m_workflow->isRunning();
}

QString StratigraphyFeaturePlugin::SaveParticipant::busyWarningTitle() const {
  return QCoreApplication::translate("PaleoMainWindow", "地层对比仍在计算");
}

QString StratigraphyFeaturePlugin::SaveParticipant::busyWarningText() const {
  return QCoreApplication::translate(
      "PaleoMainWindow", "请等待计算完成或取消计算后再关闭或切换工程。");
}

bool StratigraphyFeaturePlugin::SaveParticipant::hasUnsavedChanges() const {
  return m_workflow && m_workflow->hasUnsavedChanges();
}

paleo::VoidResult StratigraphyFeaturePlugin::SaveParticipant::savePendingChanges() {
  if (!m_workflow || !m_workflow->hasUnsavedChanges()) {
    return paleo::VoidResult::ok({});
  }
  m_workflow->save();
  if (m_workflow->hasUnsavedChanges()) {
    return paleo::VoidResult::error(
        QStringLiteral("stratigraphy.save_failed"),
        QCoreApplication::translate(
            "PaleoMainWindow",
            "地层解释修订未能保存，工程保持打开；请查看地层对比中的错误提示。"));
  }
  return paleo::VoidResult::ok({});
}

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
  m_projectReadOnly = app.isProjectReadOnly();

  if (!m_workflow) {
    m_workflow = new StratigraphyWorkflow(app.taskService(), this);
    m_workflow->setObjectName(QStringLiteral("stratigraphyWorkflow"));
    app.registerService(QString::fromLatin1(paleo::host::ServiceIds::kStratigraphyWorkflow),
                        m_workflow.data());

    if (QObject *appObj = app.asQObject()) {
      m_appConnections.append(QObject::connect(
          m_workflow.data(), &StratigraphyWorkflow::classificationChanged, appObj,
          [safeApp = QPointer<QObject>(appObj)](const QStringList &) {
            if (safeApp) {
              QMetaObject::invokeMethod(safeApp.data(), "refreshAnalysisResults",
                                        Qt::DirectConnection);
            }
          }));
    }

    const QPointer<StratigraphyFeaturePlugin> self(this);
    m_appHookHandles.append(app.registerProjectOpenedHook([self](const QString &projectPath) {
      if (!self || !self->m_workflow || !self->m_app) return;
      const QString dir = QFileInfo(projectPath).absolutePath();
      self->m_projectReadOnly = self->m_app->isProjectReadOnly();
      self->m_workflow->setProject(dir, self->m_projectReadOnly);
    }));
    m_appHookHandles.append(app.registerProjectClosingHook([self]() {
      if (!self || !self->m_workflow) return;
      self->m_workflow->setProject({}, false);
    }));
    m_appHookHandles.append(app.registerReadOnlyChangedHook([self](bool readOnly) {
      if (!self) return;
      self->m_projectReadOnly = readOnly;
    }));

    const QString existingDir = app.currentProjectDir();
    if (!existingDir.isEmpty()) {
      m_workflow->setProject(existingDir, m_projectReadOnly);
    }
  }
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

  if (m_workflow) {
    if (auto *corrHost = mw->findChild<QStackedWidget *>(QStringLiteral("correlationPageHost"))) {
      auto *page = new StratigraphyPage(m_workflow.data(), corrHost);
      corrHost->addWidget(page);
      corrHost->setCurrentWidget(page);
      att.page = page;
    }

    att.saveParticipant = std::make_unique<SaveParticipant>(m_workflow);
    shell.registerUiBridge(
        QString::fromLatin1(paleo::host::UiBridgeIds::kStratigraphySaveParticipant),
        att.saveParticipant.get());

    if (auto *registry = shell.viewRegistry()) {
      registry->unregisterFactory(
          QString::fromLatin1(paleo::workspace::ViewTypeIds::kStratigraphyCorr));
      StratigraphyCorrViewHooks hooks;
      hooks.workflow = m_workflow.data();
      hooks.linkageHub = shell.linkageHub();
      (void)registry->registerFactory(createStratigraphyCorrViewFactory(std::move(hooks)));
      att.registeredViewFactory = true;
    }

    auto *shellPtr = &shell;
    att.connections.append(QObject::connect(
        m_workflow.data(), &StratigraphyWorkflow::classificationChanged, mw,
        [shellPtr](const QStringList &horizons) {
          shellPtr->triggerCommand(QStringLiteral("shell.onClassificationChanged"),
                                   QVariantMap{{QStringLiteral("horizons"), horizons}});
        }));

    const QPointer<StratigraphyPage> safePage = att.page;
    const auto bindPageCmd = [shellPtr, safePage](const QString &commandId,
                                                  auto &&fn) {
      shellPtr->bindCommand(
          commandId,
          [shellPtr, safePage, fn = std::forward<decltype(fn)>(fn)](
              const paleo::command::CommandContext &, const QVariantMap &) {
            if (!safePage) return;
            shellPtr->showPage(QStringLiteral("correlation"));
            fn(safePage.data());
          });
    };
    bindPageCmd(QStringLiteral("stratigraphy.cluster"),
                [](StratigraphyPage *p) { p->cmdClusterWells(); });
    bindPageCmd(QStringLiteral("stratigraphy.framework"),
                [](StratigraphyPage *p) { p->cmdComputeFramework(); });
    bindPageCmd(QStringLiteral("stratigraphy.sequence"),
                [](StratigraphyPage *p) { p->cmdDivideSequences(); });
    bindPageCmd(QStringLiteral("stratigraphy.crosswell"),
                [](StratigraphyPage *p) { p->cmdRunCrosswellStep(); });

    const QPointer<QAction> linkEditAction =
        mw->findChild<QAction *>(QStringLiteral("action_stratigraphy.linkEdit"));
    shellPtr->bindCommand(
        QStringLiteral("stratigraphy.linkEdit"),
        [shellPtr, safePage, linkEditAction](const paleo::command::CommandContext &,
                                             const QVariantMap &params) {
          if (!safePage) return;
          shellPtr->showPage(QStringLiteral("correlation"));
          const bool target = params.contains(QStringLiteral("checked"))
                                  ? params.value(QStringLiteral("checked")).toBool()
                                  : !safePage->linkEditModeActive();
          safePage->cmdSetLinkEditMode(target);
          if (linkEditAction) {
            linkEditAction->setChecked(safePage->linkEditModeActive());
          }
        });

    bindPageCmd(QStringLiteral("stratigraphy.undoEdit"),
                [](StratigraphyPage *p) { p->cmdUndoEdit(); });
    bindPageCmd(QStringLiteral("stratigraphy.redoEdit"),
                [](StratigraphyPage *p) { p->cmdRedoEdit(); });
    bindPageCmd(QStringLiteral("stratigraphy.saveVersion"),
                [](StratigraphyPage *p) { p->cmdSaveVersion(); });
    bindPageCmd(QStringLiteral("stratigraphy.loadWells"),
                [](StratigraphyPage *p) { p->cmdPressButton("loadCorrelationWells"); });
    bindPageCmd(QStringLiteral("stratigraphy.fitAll"),
                [](StratigraphyPage *p) { p->cmdFitAll(); });
    bindPageCmd(QStringLiteral("stratigraphy.resultsTable"),
                [](StratigraphyPage *p) { p->cmdPressButton("stratigraphyTableToggle"); });
    bindPageCmd(QStringLiteral("stratigraphy.advanced"),
                [](StratigraphyPage *p) { p->cmdPressButton("stratigraphyAdvancedToggle"); });
    bindPageCmd(QStringLiteral("stratigraphy.results"),
                [](StratigraphyPage *p) { p->cmdPressButton("stratigraphyResultsButton"); });
  }

  const QPointer<StratigraphyFeaturePlugin> self(this);
  att.shellHookHandles.append(shell.registerProjectResetHook([self]() {
    if (!self || !self->m_workflow) return;
    self->m_workflow->cancel();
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
  if (it->second.registeredViewFactory) {
    if (auto *registry = shell.viewRegistry()) {
      registry->unregisterFactory(
          QString::fromLatin1(paleo::workspace::ViewTypeIds::kStratigraphyCorr));
    }
  }
  shell.unregisterUiBridge(
      QString::fromLatin1(paleo::host::UiBridgeIds::kStratigraphySaveParticipant));
  if (it->second.page) {
    if (auto *corrHost = mw->findChild<QStackedWidget *>(QStringLiteral("correlationPageHost"))) {
      corrHost->removeWidget(it->second.page.data());
      if (corrHost->count() > 0) {
        corrHost->setCurrentIndex(0);
      }
    }
    delete it->second.page.data();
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
  for (const auto &conn : m_appConnections) {
    QObject::disconnect(conn);
  }
  m_appConnections.clear();
  if (m_app) {
    for (int handle : m_appHookHandles) {
      if (handle > 0) {
        m_app->unregisterLifecycleHook(handle);
      }
    }
    m_app->unregisterService(
        QString::fromLatin1(paleo::host::ServiceIds::kStratigraphyWorkflow));
  }
  m_appHookHandles.clear();
  if (m_workflow) {
    delete m_workflow.data();
    m_workflow.clear();
  }
  m_projectReadOnly = false;
  m_app = nullptr;
}

} // namespace paleo::app::plugins

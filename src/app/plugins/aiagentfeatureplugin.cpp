// 层：组装根
#include "aiagentfeatureplugin.h"

#include "../../io/dataimportservice.h"
#include "../../services/host/ilocalonnxbackend.h"
#include "../../services/host/ipaleoappcontext.h"
#include "../../services/pythonrepl.h"
#include "../../services/scriptrunner.h"
#include "../../ui/ai/aiassistdock.h"
#include "../../ui/ai/aiconfigurationwiring.h"
#include "../../ui/host/ipaleoshellhost.h"
#include "../../ui/python/pythonconsolepanel.h"
#include "../../ui/python/pythonreplpanel.h"
#include "../../workflow/aichatcontroller.h"
#include "../../workflow/pythonconsolecontroller.h"

#include <QCoreApplication>
#include <QPointer>
#include <QTabWidget>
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
  return QStringLiteral("AI Agent & Python Scripting");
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

  auto *runner = app.findService<ScriptRunnerService>(
      QString::fromLatin1(paleo::host::ServiceIds::kScriptRunnerService));
  auto *repl = app.findService<PythonReplSession>(
      QString::fromLatin1(paleo::host::ServiceIds::kPythonReplSession));
  if (runner && repl && !m_pythonConsole) {
    m_pythonConsole = new PythonConsoleController(runner, repl, this);
    app.registerService(QString::fromLatin1(paleo::host::ServiceIds::kPythonConsoleController),
                        m_pythonConsole.data());
  }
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
  const QPointer<QWidget> mwPtr(mw);

  att.shellHookHandles.append(shell.registerProjectResetHook([self]() {
    if (!self || !self->m_app) return;
    if (auto *chat = self->m_app->findService<AiChatController>(
            QString::fromLatin1(paleo::host::ServiceIds::kAiChatController))) {
      chat->cancel();
    }
    if (self->m_pythonConsole) {
      self->m_pythonConsole->cancelAll();
    }
  }));
  att.shellHookHandles.append(shell.registerReadOnlyHook([self](bool readOnly) {
    if (!self) return;
    self->m_projectReadOnly = readOnly;
  }));

  shell.bindCommand(
      QStringLiteral("ai.openConfiguration"),
      [mwPtr](const paleo::command::CommandContext &, const QVariantMap &) {
        if (!mwPtr) return;
        if (auto *dock = mwPtr->findChild<AiAssistDock *>()) {
          openAiConfiguration(dock, mwPtr.data());
        }
      });

  // 方向68：Python 脚本面装配（幂等；结果导入经 DataImportService 宿主服务）。
  if (m_pythonConsole) {
    if (auto *bottomTabs = mw->findChild<QTabWidget *>(QStringLiteral("bottomTabs"))) {
      auto *panel = bottomTabs->findChild<PythonConsolePanel *>(QStringLiteral("pythonConsolePanel"));
      if (!panel) {
        auto *terminalTabs = new QTabWidget(bottomTabs);
        terminalTabs->setObjectName(QStringLiteral("pythonTerminalTabs"));
        panel = new PythonConsolePanel(m_pythonConsole.data(), terminalTabs);
        panel->setObjectName(QStringLiteral("pythonConsolePanel"));
        terminalTabs->addTab(panel, QObject::tr("Python 脚本"));
        auto *repl = new PythonReplPanel(m_pythonConsole.data(), terminalTabs);
        repl->setObjectName(QStringLiteral("pythonReplPanel"));
        terminalTabs->addTab(repl, QObject::tr("Python REPL（实验性）"));
        bottomTabs->addTab(terminalTabs, QObject::tr("终端"));
      }
      QPointer<PythonConsolePanel> panelPtr(panel);
      att.connections.append(QObject::connect(
          panel, &PythonConsolePanel::importRequested, this,
          [self, panelPtr](const QString &path) {
            if (!self || !self->m_app || !panelPtr) return;
            auto *importSvc = self->m_app->findService<DataImportService>(
                QString::fromLatin1(paleo::host::ServiceIds::kDataImportService));
            if (!importSvc) return;
            QString error;
            const DataImportService::ImportResult result = importSvc->importProjectFileEx(path, &error);
            QString message;
            switch (result.outcome) {
              case DataImportService::ImportOutcome::Imported:
                message = QCoreApplication::translate("PythonScripting", "已导入：%1").arg(path);
                break;
              case DataImportService::ImportOutcome::AlreadyStored:
                message = QCoreApplication::translate("PythonScripting", "已在工程中（跳过重复导入）：%1").arg(path);
                break;
              case DataImportService::ImportOutcome::Failed:
                message = QCoreApplication::translate("PythonScripting", "导入失败：%1——%2").arg(path, error);
                break;
            }
            panelPtr->appendSystemLine(message);
          }));
    }
  }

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
  if (m_app && m_pythonConsole) {
    m_app->unregisterService(QString::fromLatin1(paleo::host::ServiceIds::kPythonConsoleController));
  }
  delete m_pythonConsole.data();
  m_pythonConsole = nullptr;
  m_hasLocalOnnx = false;
  m_projectReadOnly = false;
  m_app = nullptr;
}

} // namespace paleo::app::plugins

// 层：视图
#include "paleoshellhostadapter.h"

#include "../commandactionbinder.h"
#include "../edittools/undogrouprouter.h"
#include "../paleodockwidget.h"
#include "../paleomainwindow.h"
#include "shellhookregistry.h"
#include "../../workflow/commanddispatcher.h"

#include <QAction>
#include <QDockWidget>
#include <SARibbon.h>

namespace paleo::host {

PaleoShellHostAdapter::PaleoShellHostAdapter(PaleoMainWindow *window)
    : QObject(window), m_window(window) {
  setObjectName(QStringLiteral("paleoShellHostAdapter"));
}

PaleoShellHostAdapter *PaleoShellHostAdapter::ensureForWindow(PaleoMainWindow *window) {
  if (!window) return nullptr;
  if (auto *existing = window->findChild<PaleoShellHostAdapter *>(QStringLiteral("paleoShellHostAdapter"),
                                                                Qt::FindDirectChildrenOnly)) {
    return existing;
  }
  return new PaleoShellHostAdapter(window);
}

QWidget *PaleoShellHostAdapter::mainWindowWidget() const {
  return m_window.data();
}

bool PaleoShellHostAdapter::isProjectReadOnly() const {
  return m_window ? m_window->isProjectReadOnly() : false;
}

QDockWidget *PaleoShellHostAdapter::addDomainDock(const QString &objectName, const QString &title,
                                                  Qt::DockWidgetArea area, QWidget *content,
                                                  const QString &tabifyWithObjectName,
                                                  bool initiallyHidden) {
  if (!m_window || !content) return nullptr;
  if (auto *existing = findDockWidget(objectName)) {
    return existing;
  }
  auto *dock = new PaleoDockWidget(title, m_window.data());
  dock->setObjectName(objectName);
  dock->setWidget(content);
  m_window->addDockWidget(area, dock);
  if (!tabifyWithObjectName.isEmpty()) {
    if (auto *peer = findDockWidget(tabifyWithObjectName)) {
      m_window->tabifyDockWidget(peer, dock);
    }
  }
  if (initiallyHidden) {
    dock->hide();
  }
  return dock;
}

QDockWidget *PaleoShellHostAdapter::findDockWidget(const QString &objectName) const {
  if (!m_window || objectName.isEmpty()) return nullptr;
  return m_window->findChild<QDockWidget *>(objectName);
}

QAction *PaleoShellHostAdapter::addRibbonLargeAction(const QString &ribbonPanelObjectName,
                                                     const QString &actionObjectName,
                                                     const QIcon &icon, const QString &text,
                                                     const QString &toolTip,
                                                     const QString &commandId) {
  if (!m_window || ribbonPanelObjectName.isEmpty() || actionObjectName.isEmpty()) {
    return nullptr;
  }
  if (auto *existing = m_window->findChild<QAction *>(actionObjectName)) {
    return existing;
  }
  auto *ribbonPanel = m_window->findChild<SARibbonPanel *>(ribbonPanelObjectName);
  if (!ribbonPanel) {
    return nullptr;
  }
  auto *action = new QAction(icon, text, m_window.data());
  action->setObjectName(actionObjectName);
  action->setToolTip(toolTip);
  action->setWhatsThis(toolTip);
  ribbonPanel->addLargeAction(action);
  if (!commandId.isEmpty()) {
    if (auto *binder = m_window->commandBinder()) {
      binder->route(action, commandId);
    }
  }
  return action;
}

void PaleoShellHostAdapter::bindCommand(
    const QString &commandId,
    std::function<void(const paleo::command::CommandContext &, const QVariantMap &)> execute,
    std::function<paleo::command::CommandState(const paleo::command::CommandContext &)> queryState) {
  if (!m_window || commandId.isEmpty()) return;
  if (auto *dispatcher = m_window->commandDispatcher()) {
    dispatcher->bind(commandId, std::move(execute), std::move(queryState));
  }
}

bool PaleoShellHostAdapter::triggerCommand(const QString &commandId, const QVariantMap &params) {
  if (!m_window) return false;
  auto *d = m_window->commandDispatcher();
  return d ? d->trigger(commandId, d->currentContext(), params) : false;
}

void PaleoShellHostAdapter::showPage(const QString &pageId) {
  if (m_window) {
    m_window->showPage(pageId);
  }
}

int PaleoShellHostAdapter::registerProjectResetHook(std::function<void()> hook) {
  return m_window ? m_window->shellHooks()->addProjectResetHook(std::move(hook)) : 0;
}

int PaleoShellHostAdapter::registerUnsavedGuard(std::function<bool()> guard) {
  return m_window ? m_window->shellHooks()->addUnsavedGuard(std::move(guard)) : 0;
}

int PaleoShellHostAdapter::registerReadOnlyHook(std::function<void(bool readOnly)> hook) {
  return m_window ? m_window->shellHooks()->addReadOnlyHook(std::move(hook)) : 0;
}

int PaleoShellHostAdapter::registerUndoScope(QWidget *scopeWidget,
                                             std::function<QString(bool undo)> describe,
                                             std::function<bool(bool undo)> step) {
  if (!m_window || !scopeWidget) return 0;
  auto *router = m_window->undoRouter();
  if (!router) return 0;
  PaleoUndoTarget target;
  if (describe) {
    target.describe = [fn = std::move(describe)](bool undo) -> PaleoUndoStep {
      const QString label = fn(undo);
      return {!label.isEmpty(), label};
    };
  }
  target.step = std::move(step);
  router->registerScope(scopeWidget, nullptr, std::move(target));
  QPointer<PaleoMainWindow> safeWindow = m_window;
  return m_window->shellHooks()->trackUndoScope(scopeWidget, [safeWindow](QWidget *w) {
    if (safeWindow && w) {
      if (auto *r = safeWindow->undoRouter()) {
        r->unregisterScope(w);
      }
    }
  });
}

void PaleoShellHostAdapter::unregisterShellHook(int handle) {
  if (m_window) {
    m_window->shellHooks()->removeHook(handle);
  }
}

bool PaleoShellHostAdapter::registerUiBridge(const QString &bridgeId, void *bridgePtr) {
  return m_window ? m_window->shellHooks()->registerUiBridge(bridgeId, bridgePtr) : false;
}

void PaleoShellHostAdapter::unregisterUiBridge(const QString &bridgeId) {
  if (m_window) {
    m_window->shellHooks()->unregisterUiBridge(bridgeId);
  }
}

void *PaleoShellHostAdapter::findUiBridgeRaw(const QString &bridgeId) const {
  return m_window ? m_window->shellHooks()->findUiBridgeRaw(bridgeId) : nullptr;
}

paleo::workspace::ViewRegistry *PaleoShellHostAdapter::viewRegistry() const {
  return m_window ? m_window->viewRegistry() : nullptr;
}

paleo::workspace::ViewLinkageHub *PaleoShellHostAdapter::linkageHub() const {
  return m_window ? m_window->linkageHub() : nullptr;
}

} // namespace paleo::host

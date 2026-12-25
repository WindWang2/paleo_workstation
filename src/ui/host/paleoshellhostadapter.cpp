// 层：视图
#include "paleoshellhostadapter.h"
#include "ui/docking/shellwidgetregistry.h"

#include "../commandactionbinder.h"
#include "../edittools/undogrouprouter.h"
#include "../paleodockwidget.h"
#include "../paleoicons.h"
#include "../paleomainwindow.h"
#include "../../services/commandplacement.h"
#include "../../workflow/commanddispatcher.h"
#include "shellhookregistry.h"

#include <QAction>
#include <QCoreApplication>
#include <QDockWidget>
#include <SARibbon.h>

#include <algorithm>

namespace paleo::host {
namespace {

Qt::DockWidgetArea dockAreaForSlot(PanelSlot slot) {
  switch (slot) {
  case PanelSlot::Left:
    return Qt::LeftDockWidgetArea;
  case PanelSlot::Bottom:
    return Qt::BottomDockWidgetArea;
  case PanelSlot::Right:
  default:
    return Qt::RightDockWidgetArea;
  }
}

QIcon resolvePlacementIcon(const QString &iconName) {
  if (iconName.isEmpty()) return {};
  if (iconName.endsWith(QLatin1String(".svg"), Qt::CaseInsensitive)) {
    return PaleoIcons::qgisTheme(iconName);
  }
  return PaleoIcons::commandIcon(iconName);
}

QString resolvePlacementText(const paleo::command::CommandPlacement &cp) {
  if (cp.uiText && *cp.uiText) {
    const char *ctx = (cp.uiContext && *cp.uiContext) ? cp.uiContext : "PaleoMainWindow";
    return QCoreApplication::translate(ctx, cp.uiText);
  }
  const auto spec = paleo::command::CommandRegistry::spec(cp.commandId);
  return spec.isValid() ? QCoreApplication::translate("PaleoCommands", spec.title) : cp.commandId;
}

QString resolvePlacementTooltip(const paleo::command::CommandPlacement &cp) {
  if (cp.uiTooltip && *cp.uiTooltip) {
    const char *ctx = (cp.uiContext && *cp.uiContext) ? cp.uiContext : "PaleoMainWindow";
    return QCoreApplication::translate(ctx, cp.uiTooltip);
  }
  const auto spec = paleo::command::CommandRegistry::spec(cp.commandId);
  return (spec.isValid() && spec.tooltip && *spec.tooltip)
             ? QCoreApplication::translate("PaleoCommands", spec.tooltip)
             : QString();
}

} // namespace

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

paleo::VoidResult PaleoShellHostAdapter::applyPluginDeclaration(const QString &pluginId,
                                                                const PluginShellDeclaration &decl) {
  if (pluginId.isEmpty()) {
    return paleo::VoidResult::error(QStringLiteral("plugin.declaration_invalid"),
                                    QStringLiteral("pluginId cannot be empty"));
  }
  if (m_appliedPlugins.contains(pluginId)) {
    return paleo::VoidResult::ok({});
  }

  AppliedPluginShell applied;
  applied.modules = decl.modules;
  applied.panels = decl.panels;
  applied.viewTypes = decl.viewTypes;

  // 1. Register declarative command placements before materializing UI actions.
  for (const auto &cp : decl.commandPlacements) {
    const auto reg = paleo::command::CommandPlacementRegistry::registerPluginPlacement(pluginId, cp);
    if (!reg) {
      for (const QString &id : applied.createdPanelIds) {
        if (auto *dock = m_panels.take(id).data()) {
          dock->close();
          dock->deleteLater();
        }
      }
      paleo::command::CommandPlacementRegistry::unregisterPluginPlacements(pluginId);
      return reg;
    }
    applied.registeredPlacementIds.append(cp.commandId);
  }

  // 2. Materialize declared panels by ID (internal QDockWidget stays hidden behind ID API).
  if (m_window) {
    for (const auto &p : decl.panels) {
      if (p.panelId.isEmpty() || resolvePanel(p.panelId)) continue;
      const char *ctx = (p.translateContext && *p.translateContext) ? p.translateContext : "PaleoMainWindow";
      auto *dock = new PaleoDockWidget(QCoreApplication::translate(ctx, p.title), m_window.data());
      dock->setObjectName(p.panelId);
      m_window->addDockWidget(dockAreaForSlot(p.slot), dock);
      if (!p.tabifyWithPanelId.isEmpty()) {
        if (auto *peer = resolvePanel(p.tabifyWithPanelId)) {
          m_window->tabifyDockWidget(peer, dock);
        }
      }
      dock->setVisible(p.initiallyVisible);
      m_panels.insert(p.panelId, dock);
      if (auto *reg = m_window->widgetRegistry())
        reg->registerWidget(p.panelId, dock, QStringLiteral("dock"));
      applied.createdPanelIds.append(p.panelId);
    }

    // 3. Materialize transitional Ribbon actions declared by this plugin.
    for (const auto &cp : decl.commandPlacements) {
      if (cp.ribbonMode == paleo::command::RibbonButtonMode::None ||
          cp.ribbonPanelObjectName.isEmpty() || cp.actionObjectName.isEmpty()) {
        continue;
      }
      if (auto *existing = m_window->findChild<QAction *>(cp.actionObjectName)) {
        applied.commandActions.insert(cp.commandId, existing);
        continue;
      }
      auto *ribbonPanel = m_window->findChild<SARibbonPanel *>(cp.ribbonPanelObjectName);
      if (!ribbonPanel) continue;
      auto *action = new QAction(resolvePlacementIcon(cp.iconName),
                                 resolvePlacementText(cp), m_window.data());
      action->setObjectName(cp.actionObjectName);
      const QString tip = resolvePlacementTooltip(cp);
      action->setToolTip(tip);
      action->setWhatsThis(tip);
      if (cp.ribbonMode == paleo::command::RibbonButtonMode::Small) {
        ribbonPanel->addSmallAction(action);
      } else {
        ribbonPanel->addLargeAction(action);
      }
      if (auto *binder = m_window->commandBinder()) {
        binder->route(action, cp.commandId);
      }
      action->setVisible(cp.initiallyVisible);
      applied.commandActions.insert(cp.commandId, action);
    }
  }

  m_appliedPlugins.insert(pluginId, std::move(applied));
  m_appliedOrder.append(pluginId);
  if (m_window)
    m_window->refreshWorkbenchShellCommands();
  return paleo::VoidResult::ok({});
}

void PaleoShellHostAdapter::removePluginDeclaration(const QString &pluginId) {
  auto it = m_appliedPlugins.find(pluginId);
  if (it == m_appliedPlugins.end()) return;
  AppliedPluginShell applied = std::move(it.value());
  m_appliedPlugins.erase(it);
  m_appliedOrder.removeAll(pluginId);

  for (auto actIt = applied.commandActions.cbegin(); actIt != applied.commandActions.cend(); ++actIt) {
    if (QAction *act = actIt.value().data()) {
      delete act;
    }
  }
  for (const QString &panelId : applied.createdPanelIds) {
    if (QDockWidget *dock = m_panels.take(panelId).data()) {
      if (m_window && m_window->widgetRegistry())
        m_window->widgetRegistry()->unregisterWidget(panelId);
      dock->close();
      dock->deleteLater();
    }
  }
  paleo::command::CommandPlacementRegistry::unregisterPluginPlacements(pluginId);
}

QDockWidget *PaleoShellHostAdapter::resolvePanel(const QString &panelId) const {
  if (panelId.isEmpty()) return nullptr;
  if (const auto it = m_panels.constFind(panelId); it != m_panels.constEnd() && it.value()) {
    return it.value().data();
  }
  if (!m_window) return nullptr;
  return paleo::docking::ShellWidgetRegistry::findIn<QDockWidget>(m_window.data(), panelId);
}

bool PaleoShellHostAdapter::hasPanel(const QString &panelId) const {
  return resolvePanel(panelId) != nullptr;
}

bool PaleoShellHostAdapter::setPanelContent(const QString &panelId, QWidget *content) {
  QDockWidget *dock = resolvePanel(panelId);
  if (!dock || !content) return false;
  dock->setWidget(content);
  return true;
}

QWidget *PaleoShellHostAdapter::panelContent(const QString &panelId) const {
  QDockWidget *dock = resolvePanel(panelId);
  return dock ? dock->widget() : nullptr;
}

void PaleoShellHostAdapter::setPanelVisible(const QString &panelId, bool visible) {
  if (QDockWidget *dock = resolvePanel(panelId)) {
    dock->setVisible(visible);
  }
}

bool PaleoShellHostAdapter::isPanelVisible(const QString &panelId) const {
  QDockWidget *dock = resolvePanel(panelId);
  return dock ? dock->isVisible() : false;
}

void PaleoShellHostAdapter::raisePanel(const QString &panelId) {
  if (QDockWidget *dock = resolvePanel(panelId)) {
    dock->raise();
  }
}

QList<QAction *> PaleoShellHostAdapter::actionsForCommand(const QString &commandId) const {
  QList<QAction *> out;
  if (commandId.isEmpty()) return out;
  for (const auto &applied : m_appliedPlugins) {
    if (const auto it = applied.commandActions.constFind(commandId);
        it != applied.commandActions.constEnd() && it.value()) {
      out.append(it.value().data());
    }
  }
  if (!out.isEmpty() || !m_window) return out;
  const auto cp = paleo::command::CommandPlacementRegistry::placement(commandId);
  if (!cp.actionObjectName.isEmpty()) {
    if (auto *a = m_window->findChild<QAction *>(cp.actionObjectName)) {
      out.append(a);
    }
  }
  return out;
}

void PaleoShellHostAdapter::setCommandVisible(const QString &commandId, bool visible) {
  m_commandVisibilityOverrides.insert(commandId, visible);
  for (QAction *a : actionsForCommand(commandId)) {
    a->setVisible(visible);
  }
  if (m_window)
    m_window->refreshWorkbenchShellCommands();
}

std::optional<bool> PaleoShellHostAdapter::explicitCommandVisibility(const QString &commandId) const {
  if (const auto it = m_commandVisibilityOverrides.constFind(commandId);
      it != m_commandVisibilityOverrides.constEnd()) {
    return it.value();
  }
  return std::nullopt;
}

bool PaleoShellHostAdapter::isCommandVisible(const QString &commandId) const {
  for (QAction *a : actionsForCommand(commandId)) {
    if (a->isVisible()) return true;
  }
  return false;
}

QVector<PluginModuleDeclaration> PaleoShellHostAdapter::declaredModules() const {
  QVector<PluginModuleDeclaration> out;
  for (const QString &id : m_appliedOrder) {
    if (const auto it = m_appliedPlugins.constFind(id); it != m_appliedPlugins.constEnd()) {
      out.append(it.value().modules);
    }
  }
  std::stable_sort(out.begin(), out.end(),
                   [](const PluginModuleDeclaration &a, const PluginModuleDeclaration &b) {
                     return a.order < b.order;
                   });
  return out;
}

QVector<PluginPanelDeclaration> PaleoShellHostAdapter::declaredPanels() const {
  QVector<PluginPanelDeclaration> out;
  for (const QString &id : m_appliedOrder) {
    if (const auto it = m_appliedPlugins.constFind(id); it != m_appliedPlugins.constEnd()) {
      out.append(it.value().panels);
    }
  }
  return out;
}

QVector<paleo::workspace::ViewTypeDescriptor> PaleoShellHostAdapter::declaredViewTypes() const {
  QVector<paleo::workspace::ViewTypeDescriptor> out;
  for (const QString &id : m_appliedOrder) {
    if (const auto it = m_appliedPlugins.constFind(id); it != m_appliedPlugins.constEnd()) {
      out.append(it.value().viewTypes);
    }
  }
  return out;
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

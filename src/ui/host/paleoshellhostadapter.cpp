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
#include "../chrome/workbenchcontexttoolbar.h"
#include "../chrome/workbenchinspector.h"
#include "../chrome/workbenchshell.h"

#include <QAction>
#include <QCoreApplication>
#include <QDebug>
#include <QDockWidget>

#include <algorithm>
#include <utility>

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
  applied.inspectors = decl.inspectors;
  applied.contextToolbars = decl.contextToolbars;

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

    // 3. Materialize command actions declared by this plugin (hosted by WorkbenchShell).
    for (const auto &cp : decl.commandPlacements) {
      if (cp.actionObjectName.isEmpty()) {
        continue;
      }
      if (auto *existing = m_window->findChild<QAction *>(cp.actionObjectName)) {
        applied.commandActions.insert(cp.commandId, existing);
        continue;
      }
      auto *action = new QAction(resolvePlacementIcon(cp.iconName),
                                 resolvePlacementText(cp), m_window.data());
      action->setObjectName(cp.actionObjectName);
      const QString tip = resolvePlacementTooltip(cp);
      action->setToolTip(tip);
      action->setWhatsThis(tip);
      if (auto *binder = m_window->commandBinder()) {
        binder->route(action, cp.commandId);
      }
      action->setVisible(cp.initiallyVisible);
      applied.commandActions.insert(cp.commandId, action);
      applied.ownedCommandActions.append(action);
    }
  }

  m_appliedPlugins.insert(pluginId, std::move(applied));
  m_appliedOrder.append(pluginId);
  m_activePluginId = pluginId;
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

  // ABI v3：兜底回收插件声明的检查器 / 上下文工具栏提供者，防止 detachWindow
  // 遗漏注销后留下悬空指针。
  for (const auto &insp : std::as_const(applied.inspectors)) {
    if (!insp.providerId.isEmpty()) unregisterInspectorProvider(insp.providerId);
  }
  for (const auto &tb : std::as_const(applied.contextToolbars)) {
    if (!tb.providerId.isEmpty()) unregisterContextToolbarProvider(tb.providerId);
  }

  for (const QPointer<QAction> &actPtr : std::as_const(applied.ownedCommandActions)) {
    if (QAction *act = actPtr.data()) {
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
  if (m_activePluginId == pluginId)
    m_activePluginId.clear();
  if (m_window) {
    if (auto *dispatcher = m_window->commandDispatcher()) {
      for (const QString &cmdId : std::as_const(applied.boundCommandIds))
        dispatcher->unbind(cmdId);
    }
  }
  paleo::command::CommandPlacementRegistry::unregisterPluginPlacements(pluginId);
  if (m_window)
    m_window->refreshWorkbenchShellCommands();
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
  if (const auto it = m_commandVisibilityOverrides.constFind(commandId);
      it != m_commandVisibilityOverrides.constEnd()) {
    return it.value();
  }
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

QVector<PluginInspectorDeclaration> PaleoShellHostAdapter::declaredInspectors() const {
  QVector<PluginInspectorDeclaration> out;
  for (const QString &id : m_appliedOrder) {
    if (const auto it = m_appliedPlugins.constFind(id); it != m_appliedPlugins.constEnd()) {
      out.append(it.value().inspectors);
    }
  }
  std::stable_sort(out.begin(), out.end(),
                   [](const PluginInspectorDeclaration &a, const PluginInspectorDeclaration &b) {
                     return a.order < b.order;
                   });
  return out;
}

QVector<PluginContextToolbarDeclaration> PaleoShellHostAdapter::declaredContextToolbars() const {
  QVector<PluginContextToolbarDeclaration> out;
  for (const QString &id : m_appliedOrder) {
    if (const auto it = m_appliedPlugins.constFind(id); it != m_appliedPlugins.constEnd()) {
      out.append(it.value().contextToolbars);
    }
  }
  std::stable_sort(out.begin(), out.end(),
                   [](const PluginContextToolbarDeclaration &a, const PluginContextToolbarDeclaration &b) {
                     return a.order < b.order;
                   });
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
    QString error;
    const bool bound = dispatcher->bind(commandId, std::move(execute), std::move(queryState), &error);
    if (!bound) {
      qWarning().noquote() << "PaleoShellHostAdapter::bindCommand:" << commandId << error;
      return;
    }
    if (!m_activePluginId.isEmpty()) {
      auto it = m_appliedPlugins.find(m_activePluginId);
      if (it != m_appliedPlugins.end() && !it.value().boundCommandIds.contains(commandId))
        it.value().boundCommandIds.append(commandId);
    }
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

paleo::chrome::WorkbenchInspector *PaleoShellHostAdapter::workbenchInspector() const {
  if (!m_window) return nullptr;
  auto *shell = m_window->workbenchShell();
  return shell ? shell->inspector() : nullptr;
}

paleo::chrome::WorkbenchContextToolbar *PaleoShellHostAdapter::workbenchContextToolbar() const {
  if (!m_window) return nullptr;
  auto *shell = m_window->workbenchShell();
  return shell ? shell->contextToolbar() : nullptr;
}

bool PaleoShellHostAdapter::registerInspectorProvider(const QString &providerId,
                                                     paleo::chrome::IInspectorProvider *provider) {
  if (!m_window || !provider) return false;
  auto *hooks = const_cast<PaleoMainWindow *>(m_window.data())->shellHooks();
  if (!hooks || !hooks->registerInspectorProvider(providerId, provider)) return false;
  if (auto *inspector = workbenchInspector()) {
    if (!inspector->registerInspectorProvider(providerId, provider)) {
      hooks->unregisterInspectorProvider(providerId);
      return false;
    }
    // 提供者控件先于插件注销被销毁时，检查器会自行摘除；同步清理登记表。
    if (QWidget *w = provider->inspectorWidget()) {
      connect(w, &QObject::destroyed, this, [this, providerId, provider] {
        // 仅当登记的仍是同一个提供者时才清理，避免 ID 被重新注册后误删新实例。
        if (m_window && const_cast<PaleoMainWindow *>(m_window.data())->shellHooks() &&
            const_cast<PaleoMainWindow *>(m_window.data())->shellHooks()->inspectorProviderRaw(providerId) == provider)
          const_cast<PaleoMainWindow *>(m_window.data())->shellHooks()->unregisterInspectorProvider(providerId);
      });
    }
  }
  return true;
}

void PaleoShellHostAdapter::detachInspectorProviderFromShell(const QString &providerId) {
  if (auto *inspector = workbenchInspector()) inspector->unregisterInspectorProvider(providerId);
}

bool PaleoShellHostAdapter::unregisterInspectorProvider(const QString &providerId) {
  if (!m_window || !const_cast<PaleoMainWindow *>(m_window.data())->shellHooks()) return false;
  auto *hooks = const_cast<PaleoMainWindow *>(m_window.data())->shellHooks();
  if (!hooks->inspectorProviderRaw(providerId)) return false;
  detachInspectorProviderFromShell(providerId);
  return hooks->unregisterInspectorProvider(providerId);
}

paleo::chrome::IInspectorProvider *PaleoShellHostAdapter::inspectorProvider(const QString &providerId) const {
  if (!m_window || !const_cast<PaleoMainWindow *>(m_window.data())->shellHooks()) return nullptr;
  return static_cast<paleo::chrome::IInspectorProvider *>(
      const_cast<PaleoMainWindow *>(m_window.data())->shellHooks()->inspectorProviderRaw(providerId));
}

QStringList PaleoShellHostAdapter::registeredInspectorProviderIds() const {
  if (!m_window || !const_cast<PaleoMainWindow *>(m_window.data())->shellHooks()) return {};
  return const_cast<PaleoMainWindow *>(m_window.data())->shellHooks()->inspectorProviderIds();
}

bool PaleoShellHostAdapter::registerContextToolbarProvider(
    const QString &providerId, paleo::chrome::IContextToolbarProvider *provider) {
  if (!m_window || !provider) return false;
  auto *hooks = const_cast<PaleoMainWindow *>(m_window.data())->shellHooks();
  if (!hooks || !hooks->registerContextToolbarProvider(providerId, provider)) return false;
  if (auto *toolbar = workbenchContextToolbar()) {
    if (!toolbar->registerContextToolbarProvider(providerId, provider)) {
      hooks->unregisterContextToolbarProvider(providerId);
      return false;
    }
    if (QWidget *w = provider->contextToolbarWidget()) {
      connect(w, &QObject::destroyed, this, [this, providerId, provider] {
        if (m_window && const_cast<PaleoMainWindow *>(m_window.data())->shellHooks() &&
            const_cast<PaleoMainWindow *>(m_window.data())->shellHooks()->contextToolbarProviderRaw(providerId) == provider)
          const_cast<PaleoMainWindow *>(m_window.data())->shellHooks()->unregisterContextToolbarProvider(providerId);
      });
    }
  }
  return true;
}

void PaleoShellHostAdapter::detachContextToolbarProviderFromShell(const QString &providerId) {
  if (auto *toolbar = workbenchContextToolbar()) toolbar->unregisterContextToolbarProvider(providerId);
}

bool PaleoShellHostAdapter::unregisterContextToolbarProvider(const QString &providerId) {
  if (!m_window || !const_cast<PaleoMainWindow *>(m_window.data())->shellHooks()) return false;
  auto *hooks = const_cast<PaleoMainWindow *>(m_window.data())->shellHooks();
  if (!hooks->contextToolbarProviderRaw(providerId)) return false;
  detachContextToolbarProviderFromShell(providerId);
  return hooks->unregisterContextToolbarProvider(providerId);
}

paleo::chrome::IContextToolbarProvider *PaleoShellHostAdapter::contextToolbarProvider(
    const QString &providerId) const {
  if (!m_window || !const_cast<PaleoMainWindow *>(m_window.data())->shellHooks()) return nullptr;
  return static_cast<paleo::chrome::IContextToolbarProvider *>(
      const_cast<PaleoMainWindow *>(m_window.data())->shellHooks()->contextToolbarProviderRaw(providerId));
}

QStringList PaleoShellHostAdapter::registeredContextToolbarProviderIds() const {
  if (!m_window || !const_cast<PaleoMainWindow *>(m_window.data())->shellHooks()) return {};
  return const_cast<PaleoMainWindow *>(m_window.data())->shellHooks()->contextToolbarProviderIds();
}

} // namespace paleo::host

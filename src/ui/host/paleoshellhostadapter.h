// 层：视图
#pragma once
#include "domain/paleoexport.h"

#include "ipaleoshellhost.h"

#include <QHash>
#include <QObject>
#include <QPointer>
#include <QVector>

#include <optional>

class PaleoMainWindow;
class QAction;
class QDockWidget;

namespace paleo::host {

// View-layer IPaleoShellHost implementation delegating dock, ribbon, command,
// undo, and lifecycle hook operations to a PaleoMainWindow instance.
class PALEO_SHELL_EXPORT PaleoShellHostAdapter : public QObject, public IPaleoShellHost {
  Q_OBJECT
public:
  explicit PaleoShellHostAdapter(PaleoMainWindow *window);
  ~PaleoShellHostAdapter() override = default;

  static PaleoShellHostAdapter *ensureForWindow(PaleoMainWindow *window);

  QWidget *mainWindowWidget() const override;
  bool isProjectReadOnly() const override;

  paleo::VoidResult applyPluginDeclaration(const QString &pluginId,
                                           const PluginShellDeclaration &decl) override;
  void removePluginDeclaration(const QString &pluginId) override;

  bool hasPanel(const QString &panelId) const override;
  bool setPanelContent(const QString &panelId, QWidget *content) override;
  QWidget *panelContent(const QString &panelId) const override;
  void setPanelVisible(const QString &panelId, bool visible) override;
  bool isPanelVisible(const QString &panelId) const override;
  void raisePanel(const QString &panelId) override;

  void setCommandVisible(const QString &commandId, bool visible) override;
  bool isCommandVisible(const QString &commandId) const override;
  std::optional<bool> explicitCommandVisibility(const QString &commandId) const;

  QVector<PluginModuleDeclaration> declaredModules() const;
  QVector<PluginPanelDeclaration> declaredPanels() const;
  QVector<paleo::workspace::ViewTypeDescriptor> declaredViewTypes() const;

  void bindCommand(
      const QString &commandId,
      std::function<void(const paleo::command::CommandContext &, const QVariantMap &)> execute,
      std::function<paleo::command::CommandState(const paleo::command::CommandContext &)> queryState = {}) override;
  bool triggerCommand(const QString &commandId, const QVariantMap &params = {}) override;

  void showPage(const QString &pageId) override;

  int registerProjectResetHook(std::function<void()> hook) override;
  int registerUnsavedGuard(std::function<bool()> guard) override;
  int registerReadOnlyHook(std::function<void(bool readOnly)> hook) override;
  int registerUndoScope(QWidget *scopeWidget,
                        std::function<QString(bool undo)> describe,
                        std::function<bool(bool undo)> step) override;
  void unregisterShellHook(int handle) override;

  bool registerUiBridge(const QString &bridgeId, void *bridgePtr) override;
  void unregisterUiBridge(const QString &bridgeId) override;
  void *findUiBridgeRaw(const QString &bridgeId) const override;
  paleo::workspace::ViewRegistry *viewRegistry() const override;
  paleo::workspace::ViewLinkageHub *linkageHub() const override;

private:
  struct AppliedPluginShell {
    QVector<PluginModuleDeclaration> modules;
    QVector<PluginPanelDeclaration> panels;
    QVector<paleo::workspace::ViewTypeDescriptor> viewTypes;
    QStringList createdPanelIds;
    QStringList registeredPlacementIds;
    QHash<QString, QPointer<QAction>> commandActions;
    QVector<QPointer<QAction>> ownedCommandActions;
  };

  QDockWidget *resolvePanel(const QString &panelId) const;
  QList<QAction *> actionsForCommand(const QString &commandId) const;

  QPointer<PaleoMainWindow> m_window;
  QHash<QString, QPointer<QDockWidget>> m_panels;
  QHash<QString, AppliedPluginShell> m_appliedPlugins;
  QHash<QString, bool> m_commandVisibilityOverrides;
  QStringList m_appliedOrder;
};

} // namespace paleo::host

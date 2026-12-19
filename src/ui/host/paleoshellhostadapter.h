// 层：视图
#pragma once
#include "domain/paleoexport.h"

#include "ipaleoshellhost.h"

#include <QObject>
#include <QPointer>

class PaleoMainWindow;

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

  QDockWidget *addDomainDock(const QString &objectName, const QString &title,
                             Qt::DockWidgetArea area, QWidget *content,
                             const QString &tabifyWithObjectName = {},
                             bool initiallyHidden = true) override;
  QDockWidget *findDockWidget(const QString &objectName) const override;

  QAction *addRibbonLargeAction(const QString &ribbonPanelObjectName,
                                const QString &actionObjectName,
                                const QIcon &icon, const QString &text,
                                const QString &toolTip,
                                const QString &commandId = {}) override;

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
  QPointer<PaleoMainWindow> m_window;
};

} // namespace paleo::host

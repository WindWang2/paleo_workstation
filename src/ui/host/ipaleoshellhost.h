// 层：视图
#pragma once

#include "../../domain/result.h"
#include "../../services/commandspec.h"
#include "../../services/host/pluginshelldeclaration.h"

#include <QString>
#include <QStringList>
#include <QVariantMap>

#include <functional>

class QWidget;

namespace paleo::workspace {
class ViewRegistry;
class ViewLinkageHub;
} // namespace paleo::workspace

namespace paleo::chrome {
class IInspectorProvider;
class IContextToolbarProvider;
} // namespace paleo::chrome

namespace paleo::host {

namespace UiBridgeIds {
inline constexpr const char *kDataPageHost = "paleo.ui.dataPageHost";
inline constexpr const char *kSeismicDisplayHost = "paleo.ui.seismicDisplayHost";
inline constexpr const char *kMappingHost = "paleo.ui.mappingHost";
inline constexpr const char *kStratigraphySaveParticipant = "paleo.stratigraphy.saveParticipant";
} // namespace UiBridgeIds

// View-layer host contract (v3, WORKBENCH_SHELL_PLAN.md §5) exposed by PaleoMainWindow
// to feature plugins and composition-root wiring. Panels are strictly ID-addressed;
// Ribbon/shell surfaces are generated declaratively from PluginShellDeclaration.
class IPaleoShellHost : public IPaleoShellDeclarationHost {
public:
  ~IPaleoShellHost() override = default;

  virtual QWidget *mainWindowWidget() const = 0;
  virtual bool isProjectReadOnly() const = 0;

  virtual bool hasPanel(const QString &panelId) const = 0;
  virtual bool setPanelContent(const QString &panelId, QWidget *content) = 0;
  virtual QWidget *panelContent(const QString &panelId) const = 0;
  virtual void setPanelVisible(const QString &panelId, bool visible) = 0;
  virtual bool isPanelVisible(const QString &panelId) const = 0;
  virtual void raisePanel(const QString &panelId) = 0;

  virtual void setCommandVisible(const QString &commandId, bool visible) = 0;
  virtual bool isCommandVisible(const QString &commandId) const = 0;

  virtual void bindCommand(
      const QString &commandId,
      std::function<void(const paleo::command::CommandContext &, const QVariantMap &)> execute,
      std::function<paleo::command::CommandState(const paleo::command::CommandContext &)> queryState = {}) = 0;
  virtual bool triggerCommand(const QString &commandId, const QVariantMap &params = {}) = 0;

  virtual void showPage(const QString &pageId) = 0;

  virtual int registerProjectResetHook(std::function<void()> hook) = 0;
  virtual int registerUnsavedGuard(std::function<bool()> guard) = 0;
  virtual int registerReadOnlyHook(std::function<void(bool readOnly)> hook) = 0;
  virtual int registerUndoScope(QWidget *scopeWidget,
                                std::function<QString(bool undo)> describe,
                                std::function<bool(bool undo)> step) = 0;
  virtual void unregisterShellHook(int handle) = 0;

  virtual bool registerUiBridge(const QString &bridgeId, void *bridgePtr) = 0;
  virtual void unregisterUiBridge(const QString &bridgeId) = 0;
  virtual void *findUiBridgeRaw(const QString &bridgeId) const = 0;

  // ABI v3 扩展点：功能插件注册 / 注销右侧检查器与上下文工具栏提供者，
  // 无需修改 PaleoMainWindow 即可接入 Office 工作台。providerId 应与
  // PluginShellDeclaration::inspectors / contextToolbars 中声明的 ID 一致。
  // 宿主不持有提供者所有权；插件必须在 detachWindow 中注销（外壳在
  // removePluginDeclaration 时也会按声明 ID 兜底注销）。
  virtual bool registerInspectorProvider(const QString &providerId,
                                         paleo::chrome::IInspectorProvider *provider) = 0;
  virtual bool unregisterInspectorProvider(const QString &providerId) = 0;
  virtual paleo::chrome::IInspectorProvider *inspectorProvider(const QString &providerId) const = 0;
  virtual QStringList registeredInspectorProviderIds() const = 0;

  virtual bool registerContextToolbarProvider(const QString &providerId,
                                              paleo::chrome::IContextToolbarProvider *provider) = 0;
  virtual bool unregisterContextToolbarProvider(const QString &providerId) = 0;
  virtual paleo::chrome::IContextToolbarProvider *contextToolbarProvider(const QString &providerId) const = 0;
  virtual QStringList registeredContextToolbarProviderIds() const = 0;

  virtual paleo::workspace::ViewRegistry *viewRegistry() const = 0;
  virtual paleo::workspace::ViewLinkageHub *linkageHub() const = 0;

  template <typename T>
  T *findUiBridge(const QString &bridgeId) const {
    return static_cast<T *>(findUiBridgeRaw(bridgeId));
  }
};

} // namespace paleo::host

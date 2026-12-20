// 层：视图
#pragma once

#include "../../domain/result.h"
#include "../../services/commandspec.h"

#include <QIcon>
#include <QString>
#include <QVariantMap>
#include <Qt>

#include <functional>

class QAction;
class QDockWidget;
class QWidget;

namespace paleo::workspace {
class ViewRegistry;
class ViewLinkageHub;
} // namespace paleo::workspace

namespace paleo::host {

namespace UiBridgeIds {
inline constexpr const char *kDataPageHost = "paleo.ui.dataPageHost";
inline constexpr const char *kSeismicDisplayHost = "paleo.ui.seismicDisplayHost";
inline constexpr const char *kMappingHost = "paleo.ui.mappingHost";
} // namespace UiBridgeIds

// View-layer host contract exposed by PaleoMainWindow to feature plugins and
// composition-root wiring without exposing concrete shell/page headers.
class IPaleoShellHost {
public:
  virtual ~IPaleoShellHost() = default;

  virtual QWidget *mainWindowWidget() const = 0;
  virtual bool isProjectReadOnly() const = 0;

  virtual QDockWidget *addDomainDock(const QString &objectName, const QString &title,
                                     Qt::DockWidgetArea area, QWidget *content,
                                     const QString &tabifyWithObjectName = {},
                                     bool initiallyHidden = true) = 0;
  virtual QDockWidget *findDockWidget(const QString &objectName) const = 0;

  virtual QAction *addRibbonLargeAction(const QString &ribbonPanelObjectName,
                                        const QString &actionObjectName,
                                        const QIcon &icon, const QString &text,
                                        const QString &toolTip,
                                        const QString &commandId = {}) = 0;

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

  virtual paleo::workspace::ViewRegistry *viewRegistry() const = 0;
  virtual paleo::workspace::ViewLinkageHub *linkageHub() const = 0;

  template <typename T>
  T *findUiBridge(const QString &bridgeId) const {
    return static_cast<T *>(findUiBridgeRaw(bridgeId));
  }
};

} // namespace paleo::host

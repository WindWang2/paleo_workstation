// 层：视图
#pragma once

#include "domain/paleoexport.h"

#include <QHash>
#include <QMap>
#include <QPointer>
#include <QString>
#include <QWidget>

#include <functional>

namespace paleo::host {

// Declarative hook table backing PaleoMainWindow project reset, unsaved guards,
// read-only notifications, undo scopes, and peer UI bridge lookup.
class PALEO_UI_KIT_EXPORT ShellHookRegistry {
public:
  int addProjectResetHook(std::function<void()> hook);
  int addUnsavedGuard(std::function<bool()> guard);
  int addReadOnlyHook(std::function<void(bool)> hook);
  int trackUndoScope(QWidget *scopeWidget, std::function<void(QWidget *)> onRemove = {});
  void removeHook(int handle);

  void runProjectResetHooks() const;
  bool runUnsavedGuards() const;
  void runReadOnlyHooks(bool readOnly) const;

  bool registerUiBridge(const QString &bridgeId, void *bridgePtr);
  void unregisterUiBridge(const QString &bridgeId);
  void *findUiBridgeRaw(const QString &bridgeId) const;

private:
  struct UndoScopeEntry {
    QPointer<QWidget> widget;
    std::function<void(QWidget *)> cleanup;
  };

  int m_nextHandle = 1;
  QMap<int, std::function<void()>> m_resetHooks;
  QMap<int, std::function<bool()>> m_unsavedGuards;
  QMap<int, std::function<void(bool)>> m_readOnlyHooks;
  QMap<int, UndoScopeEntry> m_undoScopes;
  QHash<QString, void *> m_uiBridges;
};

} // namespace paleo::host

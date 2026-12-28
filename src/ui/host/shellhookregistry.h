// 层：视图
#pragma once

#include "domain/paleoexport.h"

#include <QHash>
#include <QList>
#include <QPair>
#include <QMap>
#include <QPointer>
#include <QString>
#include <QStringList>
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

  // ABI v3 插件扩展点登记表：记录插件注册的检查器 / 上下文工具栏提供者（不持有所有权）。
  bool registerInspectorProvider(const QString &providerId, void *provider);
  bool unregisterInspectorProvider(const QString &providerId);
  void *inspectorProviderRaw(const QString &providerId) const;
  QStringList inspectorProviderIds() const;

  bool registerContextToolbarProvider(const QString &providerId, void *provider);
  bool unregisterContextToolbarProvider(const QString &providerId);
  void *contextToolbarProviderRaw(const QString &providerId) const;
  QStringList contextToolbarProviderIds() const;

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
  QList<QPair<QString, void *>> m_inspectorProviders;
  QList<QPair<QString, void *>> m_contextToolbarProviders;
};

} // namespace paleo::host

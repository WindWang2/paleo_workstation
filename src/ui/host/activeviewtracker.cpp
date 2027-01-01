// 层：视图
#include "ui/host/activeviewtracker.h"

#include <QApplication>
#include <QCoreApplication>
#include <QEvent>
#include <QWidget>

#include <algorithm>

namespace paleo::workspace {

ActiveViewTracker::ActiveViewTracker(QObject *parent) : QObject(parent) {
  installAppHooks();
}

ActiveViewTracker::~ActiveViewTracker() {
  m_trackingEnabled = false;
  removeAppHooks();
  for (auto it = m_entries.begin(); it != m_entries.end(); ++it) {
    QObject::disconnect(it.value().widgetDestroyedConn);
    QObject::disconnect(it.value().viewDestroyedConn);
    QObject::disconnect(it.value().guardDestroyedConn);
  }
  m_entries.clear();
  m_widgetToId.clear();
  m_activeViewId.clear();
}

void ActiveViewTracker::installAppHooks() {
  if (m_appHooksInstalled) {
    return;
  }
  auto *app = qobject_cast<QApplication *>(QCoreApplication::instance());
  if (!app) {
    return;
  }
  app->installEventFilter(this);
  connect(app, &QApplication::focusChanged, this,
          &ActiveViewTracker::onApplicationFocusChanged, Qt::UniqueConnection);
  m_appHooksInstalled = true;
}

void ActiveViewTracker::removeAppHooks() {
  if (!m_appHooksInstalled) {
    return;
  }
  if (auto *app = qobject_cast<QApplication *>(QCoreApplication::instance())) {
    app->removeEventFilter(this);
    disconnect(app, &QApplication::focusChanged, this,
               &ActiveViewTracker::onApplicationFocusChanged);
  }
  m_appHooksInstalled = false;
}

bool ActiveViewTracker::registerView(const QString &id, IPaleoView *view, QWidget *widget,
                                    QObject *lifetimeGuard) {
  const QString trimmedId = id.trimmed();
  if (trimmedId.isEmpty()) {
    return false;
  }
  QWidget *rootWidget = widget ? widget : (view ? view->widget() : nullptr);
  if (!view && !rootWidget) {
    return false;
  }
  if (!m_appHooksInstalled && m_trackingEnabled) {
    installAppHooks();
  }

  const bool existed = m_entries.contains(trimmedId);
  if (existed) {
    Entry &oldEntry = m_entries[trimmedId];
    QObject::disconnect(oldEntry.widgetDestroyedConn);
    QObject::disconnect(oldEntry.viewDestroyedConn);
    QObject::disconnect(oldEntry.guardDestroyedConn);
    if (oldEntry.rawWidget && m_widgetToId.value(oldEntry.rawWidget) == trimmedId) {
      m_widgetToId.remove(oldEntry.rawWidget);
    }
  }

  Entry entry;
  entry.view = view;
  entry.widget = rootWidget;
  entry.rawWidget = rootWidget;
  entry.hasWidget = (rootWidget != nullptr);

  auto *viewObj = dynamic_cast<QObject *>(view);
  entry.viewIsQObject = (viewObj != nullptr);
  entry.viewObject = viewObj;

  if (rootWidget) {
    m_widgetToId.insert(rootWidget, trimmedId);
    entry.widgetDestroyedConn =
        connect(rootWidget, &QObject::destroyed, this,
                [this, trimmedId] { handleObjectDestroyed(trimmedId); });
  }
  if (viewObj && viewObj != rootWidget) {
    entry.viewDestroyedConn =
        connect(viewObj, &QObject::destroyed, this,
                [this, trimmedId] { handleObjectDestroyed(trimmedId); });
  }
  if (lifetimeGuard && lifetimeGuard != rootWidget && lifetimeGuard != viewObj) {
    entry.lifetimeGuard = lifetimeGuard;
    entry.guardDestroyedConn =
        connect(lifetimeGuard, &QObject::destroyed, this,
                [this, trimmedId] { handleObjectDestroyed(trimmedId); });
  }

  m_entries.insert(trimmedId, entry);
  if (!existed) {
    emit viewRegistered(trimmedId);
  }
  return true;
}

bool ActiveViewTracker::unregisterView(const QString &id) {
  return removeEntry(id.trimmed(), true);
}

void ActiveViewTracker::clear() {
  const QStringList ids = registeredViewIds();
  for (const QString &id : ids) {
    removeEntry(id, true);
  }
}

bool ActiveViewTracker::contains(const QString &id) const {
  return m_entries.contains(id.trimmed());
}

int ActiveViewTracker::count() const {
  return static_cast<int>(m_entries.size());
}

QStringList ActiveViewTracker::registeredViewIds() const {
  QStringList ids = m_entries.keys();
  std::sort(ids.begin(), ids.end());
  return ids;
}

QString ActiveViewTracker::activeViewId() const {
  return m_activeViewId;
}

IPaleoView *ActiveViewTracker::activeView() const {
  return viewForId(m_activeViewId);
}

QWidget *ActiveViewTracker::activeWidget() const {
  return widgetForId(m_activeViewId);
}

IPaleoView *ActiveViewTracker::viewForId(const QString &id) const {
  const auto it = m_entries.constFind(id.trimmed());
  if (it == m_entries.cend()) {
    return nullptr;
  }
  return liveView(it.value());
}

QWidget *ActiveViewTracker::widgetForId(const QString &id) const {
  const auto it = m_entries.constFind(id.trimmed());
  if (it == m_entries.cend()) {
    return nullptr;
  }
  return it.value().widget.data();
}

QString ActiveViewTracker::viewIdForWidget(const QWidget *widget) const {
  for (const QWidget *w = widget; w != nullptr; w = w->parentWidget()) {
    const auto it = m_widgetToId.constFind(w);
    if (it != m_widgetToId.cend()) {
      return it.value();
    }
  }
  return {};
}

bool ActiveViewTracker::isTrackingEnabled() const {
  return m_trackingEnabled;
}

void ActiveViewTracker::setTrackingEnabled(bool enabled) {
  if (m_trackingEnabled == enabled) {
    return;
  }
  m_trackingEnabled = enabled;
  if (m_trackingEnabled) {
    installAppHooks();
  }
}

bool ActiveViewTracker::setActiveView(const QString &id) {
  const QString targetId = id.trimmed();
  if (m_inSetActiveView) {
    m_pendingActiveId = targetId;
    m_hasPendingActiveId = true;
    return false;
  }

  m_inSetActiveView = true;
  bool changed = applyActiveViewTransition(targetId);
  while (m_hasPendingActiveId) {
    const QString nextId = m_pendingActiveId;
    m_hasPendingActiveId = false;
    m_pendingActiveId.clear();
    if (applyActiveViewTransition(nextId)) {
      changed = true;
    }
  }
  m_inSetActiveView = false;
  return changed;
}

bool ActiveViewTracker::applyActiveViewTransition(const QString &targetId) {
  if (targetId == m_activeViewId) {
    return false;
  }
  if (!targetId.isEmpty() && !m_entries.contains(targetId)) {
    return false;
  }

  const QString previousId = m_activeViewId;
  if (!previousId.isEmpty()) {
    IPaleoView *prevView = nullptr;
    const auto prevIt = m_entries.constFind(previousId);
    if (prevIt != m_entries.cend()) {
      prevView = liveView(prevIt.value());
    }
    if (prevView) {
      // 标记停用中的视图：若其 onViewDeactivated() 内注销自己，removeEntry() 不再重复停用。
      const QString outerDeactivating = m_deactivatingViewId;
      m_deactivatingViewId = previousId;
      prevView->onViewDeactivated();
      m_deactivatingViewId = outerDeactivating;
    }
  }

  if (!targetId.isEmpty() && !m_entries.contains(targetId)) {
    // 若旧视图 onViewDeactivated() 期间注销了目标视图，则回退为空真源。
    m_activeViewId.clear();
    emit activeViewChanged(QString(), nullptr, previousId);
    return true;
  }

  m_activeViewId = targetId;
  if (IPaleoView *newView = viewForId(m_activeViewId)) {
    newView->onViewActivated();
  }

  // onViewActivated() 可能注销或销毁目标视图（removeEntry 已发出空的活跃变更），
  // 因此重新按 id 查找仍然存活的条目，绝不把回调前取得的局部指针发给监听方。
  if (targetId.isEmpty()) {
    if (previousId.isEmpty() || !m_activeViewId.isEmpty()) {
      return true;
    }
    if (!m_entries.contains(previousId) && m_activeViewId.isEmpty()) {
      // 旧视图在停用回调中注销了自己，removeEntry() 已经发出空的活跃变更。
      return true;
    }
    emit activeViewChanged(QString(), nullptr, previousId);
    return true;
  }
  if (m_activeViewId != targetId || !m_entries.contains(targetId)) {
    return true;
  }
  emit activeViewChanged(targetId, viewForId(targetId), previousId);
  return true;
}

bool ActiveViewTracker::eventFilter(QObject *watched, QEvent *event) {
  if (m_trackingEnabled && event && event->type() == QEvent::MouseButtonPress) {
    if (const auto *w = qobject_cast<const QWidget *>(watched)) {
      const QString id = viewIdForWidget(w);
      if (!id.isEmpty() && id != m_activeViewId) {
        setActiveView(id);
      }
    }
  }
  return QObject::eventFilter(watched, event);
}

void ActiveViewTracker::onApplicationFocusChanged(QWidget *oldWidget, QWidget *newWidget) {
  Q_UNUSED(oldWidget);
  if (!m_trackingEnabled || !newWidget) {
    return;
  }
  const QString id = viewIdForWidget(newWidget);
  if (!id.isEmpty() && id != m_activeViewId) {
    setActiveView(id);
  }
}

void ActiveViewTracker::handleObjectDestroyed(const QString &id) {
  auto it = m_entries.find(id);
  if (it == m_entries.end()) {
    return;
  }
  // 控件或视图对象已进入析构流程，绝不能再解引用 IPaleoView* 调用 onViewDeactivated()。
  it.value().view = nullptr;
  it.value().widget = nullptr;
  removeEntry(id, false);
}

IPaleoView *ActiveViewTracker::liveView(const Entry &entry) const {
  if (!entry.view) {
    return nullptr;
  }
  if (entry.viewIsQObject && entry.viewObject.isNull()) {
    return nullptr;
  }
  if (entry.hasWidget && entry.widget.isNull()) {
    return nullptr;
  }
  return entry.view;
}

bool ActiveViewTracker::removeEntry(const QString &id, bool notifyDeactivate) {
  auto it = m_entries.find(id);
  if (it == m_entries.end()) {
    return false;
  }

  const Entry removed = it.value();
  QObject::disconnect(removed.widgetDestroyedConn);
  QObject::disconnect(removed.viewDestroyedConn);
  QObject::disconnect(removed.guardDestroyedConn);
  if (removed.rawWidget && m_widgetToId.value(removed.rawWidget) == id) {
    m_widgetToId.remove(removed.rawWidget);
  }
  m_entries.erase(it);

  const bool wasActive = (m_activeViewId == id);
  if (wasActive) {
    if (notifyDeactivate && m_deactivatingViewId != id) {
      if (IPaleoView *prevView = liveView(removed)) {
        prevView->onViewDeactivated();
      }
    }
    m_activeViewId.clear();
  }

  emit viewUnregistered(id);
  if (wasActive) {
    emit activeViewChanged(QString(), nullptr, id);
  }
  return true;
}

} // namespace paleo::workspace

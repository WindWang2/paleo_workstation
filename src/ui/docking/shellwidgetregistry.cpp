// 层：视图
#include "ui/docking/shellwidgetregistry.h"

#include <QMutex>
#include <QMutexLocker>
#include <QWidget>

namespace paleo::docking {

namespace {

struct GlobalRegistryMaps {
  QMutex mutex;
  QHash<const QWidget *, QPointer<ShellWidgetRegistry>> owners;
};

GlobalRegistryMaps &globalMaps() {
  static GlobalRegistryMaps maps;
  return maps;
}

void mapOwner(const QWidget *widget, ShellWidgetRegistry *registry) {
  if (!widget || !registry)
    return;
  auto &maps = globalMaps();
  QMutexLocker lock(&maps.mutex);
  maps.owners.insert(widget, registry);
}

void unmapOwner(const QWidget *widget, const ShellWidgetRegistry *registry) {
  if (!widget)
    return;
  auto &maps = globalMaps();
  QMutexLocker lock(&maps.mutex);
  auto it = maps.owners.find(widget);
  if (it != maps.owners.end() && (it->isNull() || it->data() == registry))
    maps.owners.erase(it);
}

ShellWidgetRegistry *lookupOwner(const QWidget *widget) {
  if (!widget)
    return nullptr;
  auto &maps = globalMaps();
  QMutexLocker lock(&maps.mutex);
  for (const QWidget *cur = widget; cur; cur = cur->parentWidget()) {
    const auto it = maps.owners.constFind(cur);
    if (it != maps.owners.cend() && !it->isNull())
      return it->data();
  }
  return nullptr;
}

} // namespace

ShellWidgetRegistry::ShellWidgetRegistry(QWidget *hostWindow, QObject *parent)
    : QObject(parent ? parent : hostWindow), m_hostWindow(hostWindow) {
  setObjectName(QStringLiteral("shellWidgetRegistry"));
  if (m_hostWindow) {
    mapOwner(m_hostWindow.data(), this);
    connect(m_hostWindow.data(), &QObject::destroyed, this, [this](QObject *obj) {
      unmapOwner(static_cast<QWidget *>(obj), this);
    });
  }
}

ShellWidgetRegistry::~ShellWidgetRegistry() {
  if (m_hostWindow)
    unmapOwner(m_hostWindow.data(), this);
  for (const auto &container : std::as_const(m_sessionContainers)) {
    if (container)
      unmapOwner(container.data(), this);
  }
  for (auto it = m_widgetIds.cbegin(); it != m_widgetIds.cend(); ++it)
    unmapOwner(it.key(), this);
  for (const auto &list : std::as_const(m_roles)) {
    for (const auto &ptr : list) {
      if (ptr)
        unmapOwner(ptr.data(), this);
    }
  }
}

QWidget *ShellWidgetRegistry::hostWindow() const {
  return m_hostWindow.data();
}

void ShellWidgetRegistry::registerWidget(const QString &id, QWidget *widget, const QString &role) {
  if (id.isEmpty() || !widget)
    return;
  if (const auto existing = m_widgets.constFind(id);
      existing != m_widgets.cend() && existing->data() != widget) {
    if (existing->data()) {
      m_widgetIds.remove(existing->data());
      unmapOwner(existing->data(), this);
    }
  }
  if (const auto oldId = m_widgetIds.constFind(widget);
      oldId != m_widgetIds.cend() && oldId.value() != id) {
    m_widgets.remove(oldId.value());
  }
  const bool alreadyTracked = m_widgetIds.contains(widget);
  m_widgets.insert(id, widget);
  m_widgetIds.insert(widget, id);
  mapOwner(widget, this);
  if (!alreadyTracked) {
    connect(widget, &QObject::destroyed, this, [this, widget](QObject *) {
      const QString trackedId = m_widgetIds.take(widget);
      if (!trackedId.isEmpty() && m_widgets.value(trackedId).data() == widget)
        m_widgets.remove(trackedId);
      unmapOwner(widget, this);
    });
  }
  if (!role.isEmpty())
    registerWidgetRole(role, widget);
}

void ShellWidgetRegistry::registerWidgetRole(const QString &role, QWidget *widget) {
  if (role.isEmpty() || !widget)
    return;
  auto &list = m_roles[role];
  pruneRole(role);
  for (const auto &ptr : std::as_const(list)) {
    if (ptr.data() == widget) {
      mapOwner(widget, this);
      return;
    }
  }
  list.append(widget);
  mapOwner(widget, this);
  connect(widget, &QObject::destroyed, this, [this, role, widget](QObject *) {
    pruneRole(role);
    unmapOwner(widget, this);
  });
}

void ShellWidgetRegistry::unregisterWidget(const QString &id) {
  const auto it = m_widgets.find(id);
  if (it == m_widgets.end())
    return;
  QWidget *w = it->data();
  m_widgets.erase(it);
  if (w)
    detachWidgetPointer(w);
}

void ShellWidgetRegistry::unregisterWidget(QWidget *widget) {
  if (!widget)
    return;
  const QString id = m_widgetIds.value(widget);
  if (!id.isEmpty() && m_widgets.value(id).data() == widget)
    m_widgets.remove(id);
  detachWidgetPointer(widget);
}

void ShellWidgetRegistry::detachWidgetPointer(QWidget *widget) {
  m_widgetIds.remove(widget);
  for (auto it = m_roles.begin(); it != m_roles.end(); ++it) {
    auto &list = it.value();
    list.erase(std::remove_if(list.begin(), list.end(),
                              [widget](const QPointer<QWidget> &p) {
                                return p.isNull() || p.data() == widget;
                              }),
               list.end());
  }
  unmapOwner(widget, this);
}

void ShellWidgetRegistry::pruneRole(const QString &role) {
  auto it = m_roles.find(role);
  if (it == m_roles.end())
    return;
  auto &list = it.value();
  list.erase(std::remove_if(list.begin(), list.end(),
                            [](const QPointer<QWidget> &p) { return p.isNull(); }),
             list.end());
}

void ShellWidgetRegistry::registerObject(const QString &id, QObject *object) {
  if (id.isEmpty() || !object)
    return;
  const bool same = m_objects.value(id).data() == object;
  m_objects.insert(id, object);
  if (!same) {
    connect(object, &QObject::destroyed, this, [this, id, object](QObject *) {
      if (m_objects.value(id).data() == object)
        m_objects.remove(id);
    });
  }
}

void ShellWidgetRegistry::unregisterObject(const QString &id) {
  m_objects.remove(id);
}

void ShellWidgetRegistry::registerSessionContainer(QWidget *container) {
  if (!container)
    return;
  m_sessionContainers.erase(
      std::remove_if(m_sessionContainers.begin(), m_sessionContainers.end(),
                     [](const QPointer<QWidget> &p) { return p.isNull(); }),
      m_sessionContainers.end());
  for (const auto &p : std::as_const(m_sessionContainers)) {
    if (p.data() == container) {
      mapOwner(container, this);
      return;
    }
  }
  m_sessionContainers.append(container);
  mapOwner(container, this);
  connect(container, &QObject::destroyed, this, [this, container](QObject *) {
    m_sessionContainers.removeAll(QPointer<QWidget>(container));
    unmapOwner(container, this);
  });
}

void ShellWidgetRegistry::unregisterSessionContainer(QWidget *container) {
  if (!container)
    return;
  m_sessionContainers.erase(
      std::remove_if(m_sessionContainers.begin(), m_sessionContainers.end(),
                     [container](const QPointer<QWidget> &p) {
                       return p.isNull() || p.data() == container;
                     }),
      m_sessionContainers.end());
  unmapOwner(container, this);
}

QWidget *ShellWidgetRegistry::findWidget(const QString &id) const {
  return m_widgets.value(id).data();
}

QObject *ShellWidgetRegistry::findObject(const QString &id) const {
  return m_objects.value(id).data();
}

QList<QWidget *> ShellWidgetRegistry::widgetsByRole(const QString &role) const {
  QList<QWidget *> out;
  const auto it = m_roles.constFind(role);
  if (it == m_roles.cend())
    return out;
  for (const auto &ptr : it.value()) {
    if (ptr)
      out.append(ptr.data());
  }
  return out;
}

QStringList ShellWidgetRegistry::registeredWidgetIds() const {
  QStringList ids;
  for (auto it = m_widgets.cbegin(); it != m_widgets.cend(); ++it) {
    if (!it.value().isNull())
      ids.append(it.key());
  }
  ids.sort();
  return ids;
}

ShellWidgetRegistry *ShellWidgetRegistry::forWindow(const QWidget *widget) {
  if (!widget)
    return nullptr;
  if (auto *direct = lookupOwner(widget))
    return direct;
  if (const QWidget *top = widget->window(); top && top != widget)
    return lookupOwner(top);
  return nullptr;
}

bool ShellWidgetRegistry::belongToSameSession(const QWidget *a, const QWidget *b) {
  if (!a || !b)
    return false;
  if (a->window() == b->window())
    return true;
  auto *regA = forWindow(a);
  auto *regB = forWindow(b);
  return regA != nullptr && regA == regB;
}

} // namespace paleo::docking

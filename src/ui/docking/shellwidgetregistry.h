// 层：视图
#pragma once

#include "domain/paleoexport.h"

#include <QHash>
#include <QList>
#include <QObject>
#include <QPointer>
#include <QString>
#include <QStringList>
#include <QWidget>

namespace paleo::docking {

// ID-based widget and object registry for cross-dock / cross-floating-window lookups.
// ADS reparents inactive tabs and floating dock containers outside QMainWindow's
// child tree, where window->findChild() breaks.
class PALEO_UI_KIT_EXPORT ShellWidgetRegistry final : public QObject {
  Q_OBJECT
public:
  explicit ShellWidgetRegistry(QWidget *hostWindow, QObject *parent = nullptr);
  ~ShellWidgetRegistry() override;

  QWidget *hostWindow() const;

  void registerWidget(const QString &id, QWidget *widget, const QString &role = {});
  void registerWidgetRole(const QString &role, QWidget *widget);
  void unregisterWidget(const QString &id);
  void unregisterWidget(QWidget *widget);

  void registerObject(const QString &id, QObject *object);
  void unregisterObject(const QString &id);

  void registerSessionContainer(QWidget *container);
  void unregisterSessionContainer(QWidget *container);

  QWidget *findWidget(const QString &id) const;
  QObject *findObject(const QString &id) const;

  template <typename T>
  T *find(const QString &id) const {
    return qobject_cast<T *>(findWidget(id));
  }

  template <typename T>
  T *findObjectAs(const QString &id) const {
    return qobject_cast<T *>(findObject(id));
  }

  QList<QWidget *> widgetsByRole(const QString &role) const;
  QStringList registeredWidgetIds() const;

  static ShellWidgetRegistry *forWindow(const QWidget *widget);
  static bool belongToSameSession(const QWidget *a, const QWidget *b);

  template <typename T>
  static T *findIn(const QWidget *host, const QString &id) {
    if (auto *reg = forWindow(host)) {
      if (auto *found = reg->find<T>(id))
        return found;
    }
    return host ? host->findChild<T *>(id) : nullptr;
  }

  template <typename T>
  static T *findObjectIn(const QWidget *host, const QString &id) {
    if (auto *reg = forWindow(host)) {
      if (auto *found = reg->findObjectAs<T>(id))
        return found;
    }
    return host ? host->findChild<T *>(id) : nullptr;
  }

  template <typename T>
  static QList<T *> findAllIn(const QWidget *host, const QString &role) {
    QList<T *> result;
    if (auto *reg = forWindow(host)) {
      const auto widgets = reg->widgetsByRole(role);
      for (QWidget *w : widgets) {
        if (auto *typed = qobject_cast<T *>(w); typed && !result.contains(typed))
          result.append(typed);
      }
    }
    if (host) {
      const auto children = host->findChildren<T *>();
      for (T *c : children) {
        if (c && !result.contains(c))
          result.append(c);
      }
    }
    return result;
  }

private:
  void detachWidgetPointer(QWidget *widget);
  void pruneRole(const QString &role);

  QPointer<QWidget> m_hostWindow;
  QHash<QString, QPointer<QWidget>> m_widgets;
  QHash<QWidget *, QString> m_widgetIds;
  QHash<QString, QList<QPointer<QWidget>>> m_roles;
  QHash<QString, QPointer<QObject>> m_objects;
  QList<QPointer<QWidget>> m_sessionContainers;
};

} // namespace paleo::docking

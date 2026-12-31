// 层：视图
#pragma once

#include "domain/paleoexport.h"
#include "ui/host/ipaleoview.h"

#include <QHash>
#include <QMetaObject>
#include <QObject>
#include <QPointer>
#include <QString>
#include <QStringList>

class QEvent;
class QWidget;

namespace paleo::workspace {

// 多视图并排时的单一活跃视图真源：
// 同时接收显式切换（停靠焦点/标签切换）与应用级焦点/点击事件过滤，
// 按序驱动旧视图 onViewDeactivated() 与新视图 onViewActivated()，
// 并安全防护已销毁控件导致的悬空指针。
class PALEO_UI_KIT_EXPORT ActiveViewTracker final : public QObject {
  Q_OBJECT
public:
  explicit ActiveViewTracker(QObject *parent = nullptr);
  ~ActiveViewTracker() override;

  bool registerView(const QString &id, IPaleoView *view, QWidget *widget = nullptr);
  bool unregisterView(const QString &id);
  void clear();

  bool contains(const QString &id) const;
  int count() const;
  QStringList registeredViewIds() const;

  QString activeViewId() const;
  IPaleoView *activeView() const;
  QWidget *activeWidget() const;

  IPaleoView *viewForId(const QString &id) const;
  QWidget *widgetForId(const QString &id) const;
  QString viewIdForWidget(const QWidget *widget) const;

  bool isTrackingEnabled() const;
  void setTrackingEnabled(bool enabled);

public slots:
  bool setActiveView(const QString &id);

signals:
  void activeViewChanged(const QString &viewId,
                         paleo::workspace::IPaleoView *view,
                         const QString &previousViewId);
  void viewRegistered(const QString &viewId);
  void viewUnregistered(const QString &viewId);

protected:
  bool eventFilter(QObject *watched, QEvent *event) override;

private slots:
  void onApplicationFocusChanged(QWidget *oldWidget, QWidget *newWidget);

private:
  struct Entry {
    IPaleoView *view = nullptr;
    QPointer<QObject> viewObject;
    QPointer<QWidget> widget;
    const QWidget *rawWidget = nullptr;
    bool viewIsQObject = false;
    bool hasWidget = false;
    QMetaObject::Connection widgetDestroyedConn;
    QMetaObject::Connection viewDestroyedConn;
  };

  void installAppHooks();
  void removeAppHooks();
  void handleObjectDestroyed(const QString &id);
  IPaleoView *liveView(const Entry &entry) const;
  bool removeEntry(const QString &id, bool notifyDeactivate);
  bool applyActiveViewTransition(const QString &targetId);

  QHash<QString, Entry> m_entries;
  QHash<const QWidget *, QString> m_widgetToId;
  QString m_activeViewId;
  bool m_trackingEnabled = true;
  bool m_appHooksInstalled = false;
  bool m_inSetActiveView = false;
  bool m_hasPendingActiveId = false;
  QString m_pendingActiveId;
};

} // namespace paleo::workspace

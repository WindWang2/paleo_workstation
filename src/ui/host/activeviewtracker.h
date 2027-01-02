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
//
// 生命周期约定：
// - 视图对象本身是 QObject 时，tracker 监听其 destroyed，视图销毁即自动注销。
// - 视图对象不是 QObject（如 PlaceholderHostView）时，tracker 无法观察其寿命，
//   且其控件可能在视图对象销毁后继续存活；因此注册方必须在销毁非 QObject 视图前
//   调用 unregisterView()，或在注册时传入随视图对象一起销毁的 lifetimeGuard，
//   由 guard 的 destroyed 触发自动注销。控件存活不作为非 QObject 视图存活的依据。
class PALEO_UI_KIT_EXPORT ActiveViewTracker final : public QObject {
  Q_OBJECT
public:
  explicit ActiveViewTracker(QObject *parent = nullptr);
  ~ActiveViewTracker() override;

  // lifetimeGuard：非 QObject 视图的可选生命周期哨兵（随视图对象销毁的 QObject）。
  // 传入后 guard 销毁即自动注销该条目，之后不再解引用对应的 IPaleoView*。
  bool registerView(const QString &id, IPaleoView *view, QWidget *widget = nullptr,
                    QObject *lifetimeGuard = nullptr);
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
  // 返回 true 表示本次调用实际改变了活跃视图。
  // 在切换回调中重入调用时，请求会排队并在外层切换结束后生效，此时返回 false
  // 仅表示“尚未生效”，不代表请求被拒绝。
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
    QPointer<QObject> lifetimeGuard;
    QPointer<QWidget> widget;
    const QWidget *rawWidget = nullptr;
    bool viewIsQObject = false;
    bool hasWidget = false;
    QMetaObject::Connection widgetDestroyedConn;
    QMetaObject::Connection viewDestroyedConn;
    QMetaObject::Connection guardDestroyedConn;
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
  // 切换过程中正在执行 onViewDeactivated() 的旧视图 id；其回调内自行注销时不再重复停用。
  QString m_deactivatingViewId;
};

// 命令宿主上下文里的 activeViewId：有活跃视图取视图 id，没有则回退当前页。
// PaleoMainWindow::commandDispatcher 的 contextProvider 与回归测试共用这一份口径。
inline QString commandContextActiveViewId(const ActiveViewTracker *tracker, const QString &fallbackPage)
{
  const QString activeViewId = tracker ? tracker->activeViewId() : QString();
  return activeViewId.isEmpty() ? fallbackPage : activeViewId;
}

} // namespace paleo::workspace

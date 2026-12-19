// 层：视图
#pragma once
#include "domain/paleoexport.h"
#include <QObject>
#include <QByteArray>
#include <QPointer>
#include <QRect>
#include <QTimer>
#include <QVariantMap>
#include <QVector>

#include <functional>

class QDockWidget;
class QWidget;
class QLabel;
class QMainWindow;
class QMenu;
class QRubberBand;

// Owns presentation policy only. Qt retains split/tab layout and native dragging.
// Content changes never call resizeDocks: only explicit layout commands do.
class PALEO_DOMAIN_UI_WELLS_EXPORT PaleoDockManager : public QObject
{
  Q_OBJECT
public:
  explicit PaleoDockManager(QMainWindow *window, const QString &settingsKey);
  ~PaleoDockManager() override;
  void addDock(Qt::DockWidgetArea area, QDockWidget *dock);
  void removeDock(QDockWidget *dock);
  void captureDefaultLayout();
  void restoreDefaultLayout();
  void fitLayout();
  /// 中央区宽度不足窗口一半时执行 fitLayout()（首开/窄屏/主窗缩窗时自动调用，不覆盖正常布局）。
  void fitIfCentralCramped();
  QMenu *createMenu(QWidget *parent = nullptr);

  // restoreState 会经 dock->setVisible 把「页面策略隐藏」读成用户意愿；
  // 意图钩子由宿主（如 PaleoMainWindow）提供：capture 取各 dock 的
  // 用户意愿快照，apply 在恢复后还原意愿并重落当前页策略。未安装时
  // 一切行为同旧版（设计器壳/预览页不带钩子）。
  struct IntentHooks {
    std::function<QVariantMap()> capture;
    std::function<void(const QVariantMap &)> apply;
  };
  void setIntentHooks(IntentHooks hooks);
  QVariantMap captureIntent() const;
  bool restoreLayout(const QByteArray &state, const QVariantMap *savedIntent);

protected:
  bool eventFilter(QObject *object, QEvent *event) override;

private:
  void pollDrag();
  void updateDrag(const QPoint &global, Qt::KeyboardModifiers modifiers);
  void endDrag(bool commit);
  void setAppDragFilter(bool on);
  void showLayoutMessage(const QString &text);
  QMainWindow *m_window;
  QString m_settingsKey;
  QByteArray m_defaultState;
  IntentHooks m_intentHooks;
  QVariantMap m_defaultIntent;
  QVector<QPointer<QDockWidget>> m_docks;
  QPointer<QDockWidget> m_dragDock;
  QPoint m_pressPosition;
  QPoint m_pointerPosition;
  QPoint m_lastSystemCursor;
  bool m_dragging = false;
  bool m_appDragFilter = false; // 仅拖动期间挂上 qApp，平时不进全应用热路径
  Qt::DockWidgetArea m_target = Qt::NoDockWidgetArea;
  QTimer m_dragTimer;
  QTimer m_crampTimer; // R7 #886：主窗 resize → fitIfCentralCramped（合并）
  QVector<QLabel *> m_guides;
  QRubberBand *m_preview;
};

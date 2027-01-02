// 层：视图
#include "ui/docking/shellwidgetregistry.h"
#include "workspacefocus.h"
#include <QDockWidget>
#include "paleodockwidget.h"
#include "workspacedockdocuments.h"
#include "workspacelayoutscope.h"

#include "paleomainwindow.h"
#include "ui/chrome/workbenchcontexttoolbar.h"
#include "ui/chrome/workbenchshell.h"
#include "paleoicons.h"
#include "paleotheme.h"
#include "shortcuts/shortcutcatalog.h"

#include <QApplication>
#include <QEvent>
#include <QBoxLayout>
#include <QKeyEvent>
#include <QShortcut>
#include <QTabBar>
#include <QToolButton>
#include <QTimer>

namespace {
QToolButton *button(QWidget *parent, const char *name, const QString &text)
{
  auto *control = new QToolButton(parent);
  control->setObjectName(QString::fromLatin1(name));
  control->setText(text);
  control->setAccessibleName(text);
  control->setAutoRaise(true);
  control->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
  control->setIconSize(PaleoIcons::toolbarSize());
  control->setFixedHeight(PaleoTheme::tokens().spacingLg);
  control->setFont(PaleoTheme::bodyFont(PaleoTheme::tokens().labelPt));
  control->setFocusPolicy(Qt::TabFocus);
  return control;
}

void setPresentationVisible(QDockWidget *dock, bool visible)
{
  if (auto *panel = qobject_cast<PaleoDockWidget *>(dock))
    panel->setProgrammaticVisible(visible);
  else
    dock->setVisible(visible);
}
}

class WorkspaceFocus final : public QObject, public WorkspaceLayoutControl
{
  Q_DECLARE_TR_FUNCTIONS(WorkspaceFocus)
public:
  WorkspaceFocus(PaleoMainWindow *window, QTabBar *tabs, QBoxLayout *layout)
    : QObject(window), m_window(window), m_tabs(tabs)
  {
    setObjectName(QStringLiteral("workspaceFocusController"));
    tabs->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    layout->addWidget(tabs);
    m_controls = new QWidget(tabs->parentWidget());
    QWidget *strip = m_controls.data();
    strip->setObjectName(QStringLiteral("workspaceDocumentStrip"));
    strip->setAutoFillBackground(false);
    strip->setSizePolicy(QSizePolicy::Maximum, QSizePolicy::Fixed);
    auto *row = new QHBoxLayout(strip);
    row->setContentsMargins(0, 0, 0, 0);
    row->setSpacing(PaleoTheme::tokens().spacingXs);
    m_toggle = button(strip, "workspaceFocusButton", tr("专注"));
    m_toggle->setIcon(PaleoIcons::maximize());
    m_toggle->setCheckable(true);
    m_toggle->setToolTip(tr("切换专注工作区 (F8)"));
    row->addWidget(m_toggle);
    layout->addWidget(strip);
    connect(m_toggle, &QToolButton::toggled, this, &WorkspaceFocus::setFocused);
    auto *shortcut = paleo::shortcuts::bindShortcut(QStringLiteral("main.workspace.focus"), window);
    connect(shortcut, &QShortcut::activated, this, [this] {
      const bool toolbarVisible = m_window && m_window->workbenchShell() &&
                                  m_window->workbenchShell()->contextToolbar() &&
                                  m_window->workbenchShell()->contextToolbar()->isVisible();
      if (m_toggle->isVisible() || toolbarVisible) m_toggle->toggle();
    });
    qApp->installEventFilter(this);
  }

  void exit() { m_toggle->setChecked(false); }
  QWidget *controlsWidget() const { return m_controls.data(); }

  bool suspendWorkspaceLayout() override
  {
    if (!m_masked) return false;
    unmask();
    return true;
  }

  void resumeWorkspaceLayout() override
  {
    if (m_toggle->isChecked()) mask();
  }

protected:
  bool eventFilter(QObject *receiver, QEvent *event) override
  {
    if (!m_masked) return false;
    if (event->type() == QEvent::Hide && receiver->parent() == m_window) {
      // 被页策略/用户再次隐藏的受管 dock 不再属于「专注期间被我们隐藏」，退出专注不恢复。
      if (auto *dock = qobject_cast<QDockWidget *>(receiver); dock && dock != m_hidingDock)
        m_visible.removeAll(QPointer<QDockWidget>(dock));
    }
    if (event->type() == QEvent::Show && receiver->parent() == m_window) {
      if (auto *dock = qobject_cast<QDockWidget *>(receiver)) {
        // A background refresh may request a panel after the original snapshot.
        // Defer the mask until Qt has finished its native show transition.
        QTimer::singleShot(0, this, [this, dock = QPointer<QDockWidget>(dock)] {
          if (!m_masked || !dock || dock->isHidden()) return;
          if (!m_visible.contains(dock)) m_visible.append(dock);
          m_hidingDock = dock;
          setPresentationVisible(dock, false);
          m_hidingDock.clear();
        });
      }
    }
    if (event->type() == QEvent::KeyRelease) m_escapeReserved = false;
    if (event->type() == QEvent::KeyPress) {
      auto *key = static_cast<QKeyEvent *>(event);
      if (key->key() != Qt::Key_Escape || key->modifiers() != Qt::NoModifier) return false;
      auto *widget = qobject_cast<QWidget *>(receiver);
      if (QApplication::activePopupWidget() || QApplication::activeModalWidget()) {
        m_escapeReserved = true;
        return false;
      }
      if (!widget || widget->window() != m_window) return false;
      if (widget->property("workspaceMapToolKeys").toBool()) {
        auto *stop = m_window->findChild<QToolButton *>(QStringLiteral("stopMapToolButton"));
        if (stop && stop->isVisible() && stop->isEnabled()) m_escapeReserved = true;
      }
      // Let child controls cancel editing first. Protect a map tool's original
      // keystroke if it propagates Escape after its own synchronous deactivation.
      if (receiver == m_window && !m_escapeReserved) {
        exit();
        return true;
      }
    }
    return QObject::eventFilter(receiver, event);
  }

private:
  void setFocused(bool enabled)
  {
    if (enabled) {
      m_previousFocus = QApplication::focusWidget();
      m_window->setProperty("workspaceFocused", true);
      mask();
      if (!QApplication::focusWidget() || !QApplication::focusWidget()->isVisible()) {
        auto *docs = m_window->workspaceDocuments();
        if (docs && docs->isNativeDockMode() && docs->dockHost()) {
          // 原生模式下旧 m_tabs 已隐藏，改为聚焦当前活跃视图内容或 DockHost。
          const QString id = docs->activeViewId();
          QWidget *target = id.isEmpty() ? nullptr : docs->dockHost()->viewContent(id);
          if (!target || !target->isVisible()) target = docs->dockHost();
          target->setFocus(Qt::ShortcutFocusReason);
        } else if (m_tabs && m_tabs->isVisible()) {
          m_tabs->setFocus(Qt::ShortcutFocusReason);
        }
      }
    } else {
      unmask();
      m_window->setProperty("workspaceFocused", false);
      if (m_previousFocus && m_previousFocus->isVisible())
        m_previousFocus->setFocus(Qt::OtherFocusReason);
      m_previousFocus.clear();
    }
    m_toggle->setIcon(enabled ? PaleoIcons::restore() : PaleoIcons::maximize());
    m_toggle->setText(enabled ? tr("退出专注") : tr("专注"));
    m_toggle->setAccessibleName(m_toggle->text());
  }

  void mask()
  {
    if (auto *shell = m_window->workbenchShell()) {
      shell->setFocusMode(true);
      m_masked = true;
    }
  }

  void unmask()
  {
    if (!m_masked) return;
    m_masked = false;
    if (auto *shell = m_window->workbenchShell())
      shell->setFocusMode(false);
    // 专注期间被 Show 拦截而隐藏的受管 dock：退出专注后恢复可见并清空记录，
    // 与 userWantsVisible/页策略一致（此前 m_visible 只写不读，面板退出专注后仍缺失）。
    const QList<QPointer<QDockWidget>> restore = m_visible;
    m_visible.clear();
    for (const QPointer<QDockWidget> &dock : restore)
      if (dock) setPresentationVisible(dock.data(), true);
  }

  PaleoMainWindow *m_window;
  QTabBar *m_tabs;
  QPointer<QWidget> m_controls;
  QToolButton *m_toggle = nullptr;
  QPointer<QWidget> m_previousFocus;
  QList<QPointer<QDockWidget>> m_visible;
  QPointer<QDockWidget> m_hidingDock;
  bool m_escapeReserved = false;
  bool m_masked = false;
};

namespace {
WorkspaceFocus *controller(QMainWindow *window)
{
  return static_cast<WorkspaceFocus *>(window->findChild<QObject *>(
      QStringLiteral("workspaceFocusController"), Qt::FindDirectChildrenOnly));
}
}

void installWorkspaceFocus(QMainWindow *window, QTabBar *tabs, QBoxLayout *layout)
{
  if (auto *shell = qobject_cast<PaleoMainWindow *>(window))
    new WorkspaceFocus(shell, tabs, layout);
}

QWidget *workspaceFocusControls(QMainWindow *window)
{
  auto *focus = controller(window);
  return focus ? focus->controlsWidget() : nullptr;
}

void exitWorkspaceFocus(QMainWindow *window)
{
  if (auto *focus = controller(window)) focus->exit();
}

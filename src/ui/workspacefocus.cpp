// 层：视图
#include "ui/docking/shellwidgetregistry.h"
#include "workspacefocus.h"
#include <QDockWidget>
#include "paleodockwidget.h"
#include "workspacedockdocuments.h"
#include "workspace/compositeviewtab.h"
#include "workspacelayoutscope.h"

#include "paleomainwindow.h"
#include "ui/chrome/workbenchcontexttoolbar.h"
#include "ui/chrome/workbenchinspector.h"
#include "ui/chrome/workbenchshell.h"
#include "paleoicons.h"
#include "paleotheme.h"
#include "shortcuts/shortcutcatalog.h"
#include "workflow/workspace/workspacesessionservice.h"

#include <QApplication>
#include <QEvent>
#include <QBoxLayout>
#include <QKeyEvent>
#include <QMenu>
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
    auto *composite = button(strip, "workspaceCompositeButton", tr("组合"));
    composite->setIcon(PaleoIcons::qgisTheme(QStringLiteral("grid.svg")));
    composite->setPopupMode(QToolButton::InstantPopup);
    composite->setToolTip(tr("打开预设组合分屏视图或将当前标签移至独立窗口"));
    auto *compMenu = new QMenu(composite);
    compMenu->setObjectName(QStringLiteral("workspaceCompositeMenu"));
    for (const auto &preset : paleo::workspace::WorkspaceSessionService::builtinPresets()) {
      QAction *act = compMenu->addAction(preset.name);
      act->setObjectName(QStringLiteral("openCompositePreset.") + preset.id);
      act->setToolTip(preset.description);
      connect(act, &QAction::triggered, this, [this, id = preset.id] {
        m_window->openCompositePreset(id);
      });
    }
    compMenu->addSeparator();
    QAction *splitRight = compMenu->addAction(tr("当前视图向右分屏"));
    splitRight->setObjectName(QStringLiteral("splitCurrentTabRightAction"));
    connect(splitRight, &QAction::triggered, this, [this] {
      if (auto *docs = m_window->workspaceDocuments()) {
        const QString id = docs->isNativeDockMode() ? docs->activeViewId() : docs->currentDocumentId();
        if (!id.isEmpty()) (void)docs->splitView(id, paleo::docking::DockSide::Right);
      }
    });
    QAction *splitDown = compMenu->addAction(tr("当前视图向下分屏"));
    splitDown->setObjectName(QStringLiteral("splitCurrentTabBottomAction"));
    connect(splitDown, &QAction::triggered, this, [this] {
      if (auto *docs = m_window->workspaceDocuments()) {
        const QString id = docs->isNativeDockMode() ? docs->activeViewId() : docs->currentDocumentId();
        if (!id.isEmpty()) (void)docs->splitView(id, paleo::docking::DockSide::Bottom);
      }
    });
    QAction *expandComp = compMenu->addAction(tr("展开当前复合视图为自由分屏"));
    expandComp->setObjectName(QStringLiteral("expandCompositeTabAction"));
    connect(expandComp, &QAction::triggered, this, [this] { m_window->expandCurrentCompositeToNativeDock(); });
    QAction *tearOff = compMenu->addAction(tr("移至独立窗口"));
    tearOff->setObjectName(QStringLiteral("tearOffCurrentTabAction"));
    connect(tearOff, &QAction::triggered, this, [this] { m_window->tearOffCurrentTab(); });
    QAction *redockAll = compMenu->addAction(tr("全部合并为标签"));
    redockAll->setObjectName(QStringLiteral("redockAllTabsAction"));
    connect(redockAll, &QAction::triggered, this, [this] {
      if (auto *docs = m_window->workspaceDocuments())
        docs->redockAllDocuments();
    });
    connect(compMenu, &QMenu::aboutToShow, this, [this, splitRight, splitDown, expandComp, tearOff, redockAll] {
      auto *docs = m_window->workspaceDocuments();
      const bool hasTarget = docs && (docs->isNativeDockMode() ? !docs->activeViewId().isEmpty() : !docs->currentDocumentId().isEmpty());
      const bool canSplit = docs && (docs->isNativeDockMode() ? docs->count() > 1 : hasTarget);
      const bool anyDocked = docs && docs->hasAnyDockedDocuments();
      const bool hasComp = docs && docs->isNativeDockMode() &&
                           qobject_cast<CompositeViewTab *>(docs->currentDocumentContent()) != nullptr;
      splitRight->setEnabled(canSplit);
      splitDown->setEnabled(canSplit);
      expandComp->setEnabled(hasComp);
      tearOff->setEnabled(hasTarget);
      redockAll->setEnabled(anyDocked);
    });
    composite->setMenu(compMenu);
    auto *navigation = button(strip, "workspaceNavigationButton", tr("导航"));
    auto *inspector = button(strip, "workspaceInspectorButton", tr("选中"));
    m_toggle = button(strip, "workspaceFocusButton", tr("专注"));
    navigation->setIcon(PaleoIcons::qgisTheme(QStringLiteral("mIconFolderOpen.svg")));
    // 左栏收敛方案 A（N2）：提示按页面语义写明按钮会开/收哪一个左栏，与下方点击分支同一判断。
    m_navigation = navigation;
    syncNavigationToolTip();
    inspector->setIcon(PaleoIcons::qgisTheme(QStringLiteral("mActionIdentify.svg")));
    inspector->setToolTip(tr("打开右侧「选中上下文」：查看选中了什么、依据与下一步"));
    m_toggle->setIcon(PaleoIcons::maximize());
    m_toggle->setCheckable(true);
    m_toggle->setToolTip(tr("切换专注工作区 (F8)"));
    row->addWidget(composite);
    row->addWidget(navigation);
    row->addWidget(inspector);
    row->addWidget(m_toggle);
    layout->addWidget(strip);
    connect(navigation, &QToolButton::clicked, this, [this] {
      toggleUnifiedNavigation();
    });
    connect(inspector, &QToolButton::clicked, this, [this] {
      exit();
      if (auto *shell = m_window->workbenchShell()) {
        shell->setInspectorVisible(true);
        if (shell->inspector()) {
          // 页签是「属性 | 任务 | 证据」。当前选中在属性页，不打开任务空态。
          shell->inspector()->setCurrentTab(
              paleo::chrome::WorkbenchInspector::PropertiesTab);
        }
        return;
      }
      if (auto *dock = paleo::docking::ShellWidgetRegistry::findIn<QDockWidget>(
              m_window, QStringLiteral("pagePanelDock"))) {
        dock->show();
        dock->raise();
      }
    });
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
    // 悬停/键盘聚焦到「导航」时按当前页面刷新提示（切页没有现成信号可接）。
    if (m_navigation && receiver == m_navigation &&
        (event->type() == QEvent::ToolTip || event->type() == QEvent::Enter ||
         event->type() == QEvent::HoverEnter || event->type() == QEvent::FocusIn))
      syncNavigationToolTip();
    if (!m_masked) return false;
    if (event->type() == QEvent::Show && receiver->parent() == m_window) {
      if (auto *dock = qobject_cast<QDockWidget *>(receiver)) {
        // A background refresh may request a panel after the original snapshot.
        // Defer the mask until Qt has finished its native show transition.
        QTimer::singleShot(0, this, [this, dock = QPointer<QDockWidget>(dock)] {
          if (!m_masked || !dock || dock->isHidden()) return;
          if (!m_visible.contains(dock)) m_visible.append(dock);
          setPresentationVisible(dock, false);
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
  // 与页策略一致：数据管理页左侧是「数据列表」，其余页面语义对应「图层」。
  bool navigationTargetsDataList() const
  {
    return m_window->currentPage() == QLatin1String("data");
  }

  void syncNavigationToolTip()
  {
    if (!m_navigation) return;
    const QString tip = tr("显示或收起左侧『工区数据』");
    if (m_navigation->toolTip() != tip) m_navigation->setToolTip(tip);
  }

  void toggleUnifiedNavigation()
  {
    exit();
    if (auto *shell = m_window->workbenchShell()) {
      shell->setSidebarVisible(!shell->isSidebarVisible());
      return;
    }
    auto *dataList = paleo::docking::ShellWidgetRegistry::findIn<QDockWidget>(
        m_window, QStringLiteral("dataListDock"));
    auto *layerTree = paleo::docking::ShellWidgetRegistry::findIn<QDockWidget>(
        m_window, QStringLiteral("layerTreeDock"));
    if (!dataList && !layerTree) return;
    const bool anyVisible = (dataList && !dataList->isHidden()) || (layerTree && !layerTree->isHidden());
    if (anyVisible) {
      if (dataList) dataList->setVisible(false);
      if (layerTree) layerTree->setVisible(false);
    } else {
      if (dataList) dataList->setVisible(true);
      if (layerTree) layerTree->setVisible(true);
      QDockWidget *front = navigationTargetsDataList()
          ? (dataList ? dataList : layerTree)
          : (layerTree ? layerTree : dataList);
      if (front) front->raise();
    }
  }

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
  }

  PaleoMainWindow *m_window;
  QTabBar *m_tabs;
  QPointer<QWidget> m_controls;
  QToolButton *m_toggle = nullptr;
  QToolButton *m_navigation = nullptr;
  QPointer<QWidget> m_previousFocus;
  QList<QPointer<QDockWidget>> m_visible;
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

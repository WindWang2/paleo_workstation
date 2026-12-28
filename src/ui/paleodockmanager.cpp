// 层：视图
#include "paleodockmanager.h"
#include "ui/docking/shellwidgetregistry.h"
#include "workspacelayoutscope.h"
#include "workspacedockdocuments.h"
#include "paleotheme_tokens.h"

#include <QApplication>
#include <QDockWidget>
#include <QKeyEvent>
#include <QLabel>
#include <QLayout>
#include <QMainWindow>
#include <QMenu>
#include <QMouseEvent>
#include <QRubberBand>
#include <QScrollArea>
#include <QSettings>
#include <QStatusBar>
#include <QTabWidget>
#include <QCursor>

namespace {
// Constant hints isolate dock geometry from changing tables, page stacks and
// asynchronously populated forms. The viewport, not the dock, absorbs overflow.
class DockScrollArea final : public QScrollArea
{
public:
  explicit DockScrollArea(QWidget *parent) : QScrollArea(parent)
  {
    setObjectName(QStringLiteral("dockScrollHost"));
    setProperty("paleo.scrollHost", true);
    setFrameShape(QFrame::NoFrame);
    setWidgetResizable(true);
    setSizeAdjustPolicy(QAbstractScrollArea::AdjustIgnored);
    setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
  }
  QSize sizeHint() const override {
    const QString name = parentWidget() ? parentWidget()->objectName() : QString();
    const bool navigation = name == QLatin1String("layerTreeDock") || name == QLatin1String("dataListDock");
    return {navigation ? PaleoTheme::tokens().spacingLg * 9 : 320, 240};
  }
  QSize minimumSizeHint() const override { return {120, 80}; }
};
constexpr Qt::DockWidgetArea areas[] = {Qt::LeftDockWidgetArea, Qt::RightDockWidgetArea,
                                       Qt::TopDockWidgetArea, Qt::BottomDockWidgetArea};
}

PaleoDockManager::PaleoDockManager(QMainWindow *window, const QString &settingsKey)
  : QObject(window), m_window(window), m_settingsKey(settingsKey),
    m_preview(new QRubberBand(QRubberBand::Rectangle, window))
{
  setObjectName(QStringLiteral("dockLayoutManager"));
  window->setDockOptions(QMainWindow::AllowNestedDocks | QMainWindow::AllowTabbedDocks);
  window->setAnimated(false); // Native drop preview must follow the pointer immediately.
  window->setTabPosition(Qt::AllDockWidgetAreas, QTabWidget::South);
  m_preview->setAttribute(Qt::WA_TransparentForMouseEvents);
  m_crampTimer.setSingleShot(true);
  m_crampTimer.setInterval(0);
  connect(&m_crampTimer, &QTimer::timeout, this, &PaleoDockManager::fitIfCentralCramped);
  const QStringList labels = {tr("← 左侧停靠"), tr("右侧停靠 →"),
                              tr("↑ 顶部停靠"), tr("↓ 底部停靠")};
  for (const QString &label : labels) {
    auto *guide = new QLabel(label, window);
    guide->setObjectName(QStringLiteral("dockDropGuide"));
    guide->setAlignment(Qt::AlignCenter);
    guide->setWindowFlags(Qt::ToolTip | Qt::FramelessWindowHint |
                         Qt::WindowDoesNotAcceptFocus | Qt::WindowTransparentForInput);
    guide->setAttribute(Qt::WA_ShowWithoutActivating);
    guide->setAttribute(Qt::WA_TransparentForMouseEvents);
    guide->hide();
    m_guides.append(guide);
  }
  m_dragTimer.setInterval(16);
  connect(&m_dragTimer, &QTimer::timeout, this, &PaleoDockManager::pollDrag);
  // #993：平时只听本窗口。全应用过滤器仅在拖动期间挂上，多实例不再线性
  // 分摊 paint/鼠标热路径。
  m_window->installEventFilter(this);
}

PaleoDockManager::~PaleoDockManager()
{
  setAppDragFilter(false);
  if (m_window)
    m_window->removeEventFilter(this);
  for (const auto &dock : m_docks)
    if (dock)
      dock->removeEventFilter(this);
}

void PaleoDockManager::setAppDragFilter(bool on)
{
  if (on == m_appDragFilter || !qApp)
    return;
  if (on)
    qApp->installEventFilter(this);
  else
    qApp->removeEventFilter(this);
  m_appDragFilter = on;
}

void PaleoDockManager::addDock(Qt::DockWidgetArea area, QDockWidget *dock)
{
  if (!dock)
    return;
  if (m_docks.contains(dock)) {
    m_window->addDockWidget(area, dock);
    return;
  }
  dock->setFeatures(QDockWidget::DockWidgetClosable | QDockWidget::DockWidgetMovable |
                    QDockWidget::DockWidgetFloatable);
  dock->setAllowedAreas(Qt::AllDockWidgetAreas);
  if (QWidget *content = dock->widget(); content && !content->property("paleo.scrollHost").toBool()) {
    auto *scroll = new DockScrollArea(dock);
    scroll->setWidget(content);
    dock->setWidget(scroll);
  }
  m_docks.append(dock);
  dock->installEventFilter(this);
  dock->setProperty("paleo.defaultDockArea", int(area));
  // Qt keeps placeholders for docks constructed after restoreState (e.g. wells).
  // Restore BEFORE adding: addDockWidget would consume the saved placeholder.
  dock->setParent(m_window);
  if (!m_window->restoreDockWidget(dock))
    m_window->addDockWidget(area, dock);
}

void PaleoDockManager::removeDock(QDockWidget *dock)
{
  if (m_dragDock == dock)
    endDrag(false);
  if (dock)
    dock->removeEventFilter(this);
  m_docks.removeAll(dock);
  m_window->removeDockWidget(dock);
}

void PaleoDockManager::captureDefaultLayout()
{
  m_defaultState = m_window->saveState();
  m_defaultIntent = captureIntent();
}

void PaleoDockManager::restoreDefaultLayout()
{
  WorkspaceLayoutScope ordinaryLayout(m_window);
  if (m_defaultState.isEmpty())
    return;
  // Late-created panels are not part of the initial snapshot.
  for (const auto &dock : m_docks)
    if (dock) {
      dock->setFloating(false);
      m_window->addDockWidget(Qt::DockWidgetArea(dock->property("paleo.defaultDockArea").toInt()), dock);
      dock->hide();
    }
  restoreLayout(m_defaultState, &m_defaultIntent);
  showLayoutMessage(tr("已恢复默认布局"));
}

void PaleoDockManager::setIntentHooks(IntentHooks hooks)
{
  m_intentHooks = std::move(hooks);
}

QVariantMap PaleoDockManager::captureIntent() const
{
  auto intent = m_intentHooks.capture ? m_intentHooks.capture() : QVariantMap();
  if (auto *docs = paleo::docking::ShellWidgetRegistry::findObjectIn<WorkspaceDockDocuments>(
          m_window, QStringLiteral("workspaceDockDocuments"))) {
    const auto visibility = docs->promotedDockVisibility();
    if (!visibility.isEmpty()) intent.insert(QStringLiteral("workspaceDockVisibility"), visibility);
  }
  return intent;
}

bool PaleoDockManager::restoreLayout(const QByteArray &state, const QVariantMap *savedIntent)
{
  WorkspaceLayoutScope ordinaryLayout(m_window);
  const QVariantMap before = captureIntent();
  // restoreState 驱动 dock->setVisible，PaleoDockWidget 会把它当作用户意愿；
  // 恢复后先还原意愿快照，再让宿主按当前页策略重落显隐。
  if (!m_window->restoreState(state))
    return false;
  const auto &intent = savedIntent ? *savedIntent : before;
  if (auto *docs = paleo::docking::ShellWidgetRegistry::findObjectIn<WorkspaceDockDocuments>(
          m_window, QStringLiteral("workspaceDockDocuments")))
    docs->restoreDockVisibility(m_window, intent.value(QStringLiteral("workspaceDockVisibility")).toMap());
  if (m_intentHooks.apply)
    m_intentHooks.apply(intent);
  return true;
}

void PaleoDockManager::showLayoutMessage(const QString &text)
{
  // findChild 而不是 statusBar()：后者在无状态栏时会现场创建一个。
  if (auto *bar = m_window->findChild<QStatusBar *>())
    bar->showMessage(text, 4000);
}

void PaleoDockManager::fitLayout()
{
  // An explicit user command (or the cramped-central guard); never connected to content or page changes.
  // R7 #886：不再钉 120/360/280 任意像素帽。每个 dock 的目标 = 当前宽/高夹在
  // [dock 自身 minimumSizeHint, 可用区 1/4] 之间：大屏上 1/4 随窗口变大、用户拖宽的合理
  // 宽度保留；只把挤占中央区的过宽栏收回、把塌到内容下限以下的栏撑回内容下限。
  for (Qt::DockWidgetArea area : areas) {
    QList<QDockWidget *> docks;
    QList<int> sizes;
    const bool side = area == Qt::LeftDockWidgetArea || area == Qt::RightDockWidgetArea;
    const int available = side ? m_window->width() : m_window->height();
    for (const auto &dock : m_docks)
      if (dock && dock->isVisible() && !dock->isFloating() && m_window->dockWidgetArea(dock) == area) {
        const QSize hint = dock->minimumSizeHint();
        const int lo = side ? hint.width() : hint.height();
        const int hi = qMax(lo, available / 4);
        docks.append(dock);
        sizes.append(qBound(lo, side ? dock->width() : dock->height(), hi));
      }
    if (!docks.isEmpty())
      m_window->resizeDocks(docks, sizes, side ? Qt::Horizontal : Qt::Vertical);
  }
}

void PaleoDockManager::fitIfCentralCramped()
{
  QWidget *center = m_window->centralWidget();
  if (!center || center->width() >= m_window->width() / 2)
    return;
  fitLayout();
  if (QLayout *l = m_window->layout())
    l->activate();
}

QMenu *PaleoDockManager::createMenu(QWidget *parent)
{
  auto *menu = new QMenu(tr("布局与面板"), parent ? parent : m_window);
  menu->setObjectName(QStringLiteral("layoutManagementMenu"));
  menu->addAction(tr("自适应布局"), this, &PaleoDockManager::fitLayout);
  menu->addAction(tr("保存当前布局"), this, [this] {
    QSettings settings(QStringLiteral("paleo"), QStringLiteral("paleo"));
    WorkspaceLayoutScope ordinaryLayout(m_window);
    settings.setValue(m_settingsKey, m_window->saveState());
    const QString intentKey = m_settingsKey + QStringLiteral("Intent");
    const QVariantMap intent = captureIntent();
    if (intent.isEmpty())
      settings.remove(intentKey);
    else
      settings.setValue(intentKey, intent);
    showLayoutMessage(tr("布局已保存"));
  });
  auto *restore = menu->addAction(tr("恢复保存的布局"), this, [this] {
    QSettings settings(QStringLiteral("paleo"), QStringLiteral("paleo"));
    const QString intentKey = m_settingsKey + QStringLiteral("Intent");
    QVariantMap intent;
    const bool hasIntent = settings.contains(intentKey);
    if (hasIntent)
      intent = settings.value(intentKey).toMap();
    if (restoreLayout(settings.value(m_settingsKey).toByteArray(),
                      hasIntent ? &intent : nullptr))
      showLayoutMessage(tr("已恢复保存的布局"));
    else
      showLayoutMessage(tr("保存的布局与当前面板不兼容，未能恢复"));
  });
  QSettings settings(QStringLiteral("paleo"), QStringLiteral("paleo"));
  restore->setEnabled(settings.contains(m_settingsKey));
  restore->setToolTip(restore->isEnabled() ? tr("恢复上次手动保存的面板位置与尺寸")
                                         : tr("请先保存当前布局"));
  menu->addAction(tr("恢复默认布局"), this, &PaleoDockManager::restoreDefaultLayout);
  menu->addSeparator();
  for (const auto &dock : m_docks) {
    if (!dock)
      continue;
    menu->addAction(dock->toggleViewAction());
  }
  auto *positions = menu->addMenu(tr("移动面板"));
  const QStringList labels = {tr("停靠到左侧"), tr("停靠到右侧"), tr("停靠到顶部"), tr("停靠到底部")};
  for (const auto &dock : m_docks) {
    if (!dock)
      continue;
    auto *panel = positions->addMenu(dock->windowTitle());
    panel->addAction(tr("浮动窗口"), dock, [dock] {
      dock->setFloating(true);
      dock->show();
      dock->raise();
    });
    for (int i = 0; i < 4; ++i)
      panel->addAction(labels[i], dock, [this, dock, i] {
        dock->setFloating(false);
        m_window->addDockWidget(areas[i], dock);
        dock->show();
        dock->raise();
      });
  }
  // Visible nested preview workspaces use the same management entry point.
  for (auto *nested : m_window->findChildren<PaleoDockManager *>())
    if (nested != this && nested->m_window->isVisible()) {
      auto *sub = nested->createMenu(menu);
      sub->setTitle(nested->m_window->windowTitle());
      menu->addMenu(sub);
    }
  return menu;
}

bool PaleoDockManager::eventFilter(QObject *object, QEvent *event)
{
  // #993：非拖动时只处理窗口 chrome 与停靠标题按下。paint 及无关鼠标
  // 在进 dock 查找之前返回，且平时不挂 qApp。
  const auto type = event->type();
  const bool chrome = object == m_window &&
                      (type == QEvent::Resize || type == QEvent::Hide || type == QEvent::Show);
  const bool press = type == QEvent::MouseButtonPress ||
                     type == QEvent::NonClientAreaMouseButtonPress;
  const bool dragEvent = m_dragDock &&
                         (type == QEvent::MouseMove || type == QEvent::NonClientAreaMouseMove ||
                          type == QEvent::MouseButtonRelease ||
                          type == QEvent::NonClientAreaMouseButtonRelease ||
                          type == QEvent::KeyPress);
  if (!chrome && !press && !dragEvent)
    return false;
  // R7 #886：主窗口缩窗时与布局设计器同口径——中央区被侧栏挤到不足一半才自动让位
  // （合并到下一轮事件循环，拖拽缩窗期间只跑一次）。
  if (object == m_window && m_window->isWindow() && event->type() == QEvent::Resize)
    m_crampTimer.start();
  // Floating panels belong to their preview tab, not to every preview at once.
  if (object == m_window && !m_window->isWindow()) {
    if (event->type() == QEvent::Hide)
      for (const auto &panel : m_docks)
        if (panel && panel->isFloating() && !panel->isHidden()) {
          panel->setProperty("paleo.resumeFloating", true);
          panel->hide();
        }
    if (event->type() == QEvent::Show)
      for (const auto &panel : m_docks)
        if (panel && panel->property("paleo.resumeFloating").toBool()) {
          panel->setProperty("paleo.resumeFloating", false);
          panel->show();
        }
  }
  auto *dock = qobject_cast<QDockWidget *>(object);
  if (dock && m_docks.contains(dock) &&
      (event->type() == QEvent::MouseButtonPress || event->type() == QEvent::NonClientAreaMouseButtonPress)) {
    auto *mouse = static_cast<QMouseEvent *>(event);
    // Only native title-bar drags, never scrolling or resizing the content.
    const QRect content = dock->widget() ? dock->widget()->geometry() : QRect();
    if (mouse->button() == Qt::LeftButton &&
        ((event->type() == QEvent::NonClientAreaMouseButtonPress &&
          mouse->position().y() < 0 && mouse->position().x() > 8 &&
          mouse->position().x() < dock->width() - 8) ||
         (event->type() == QEvent::MouseButtonPress &&
          mouse->position().y() < content.top() && !content.contains(mouse->position().toPoint())))) {
      m_dragDock = dock;
      m_pressPosition = mouse->globalPosition().toPoint();
      m_pointerPosition = m_pressPosition;
      m_lastSystemCursor = QCursor::pos();
      m_dragTimer.start();
      setAppDragFilter(true);
    }
  }
  if (m_dragDock && event->type() == QEvent::KeyPress &&
      static_cast<QKeyEvent *>(event)->key() == Qt::Key_Escape)
    endDrag(false);
  if (m_dragDock && (event->type() == QEvent::MouseMove ||
                     event->type() == QEvent::NonClientAreaMouseMove)) {
    auto *mouse = static_cast<QMouseEvent *>(event);
    if (mouse->buttons().testFlag(Qt::LeftButton)) {
      m_lastSystemCursor = QCursor::pos();
      updateDrag(mouse->globalPosition().toPoint(), mouse->modifiers());
    }
  }
  if (m_dragDock && (event->type() == QEvent::MouseButtonRelease ||
                    event->type() == QEvent::NonClientAreaMouseButtonRelease)) {
    auto *mouse = static_cast<QMouseEvent *>(event);
    if (mouse->button() == Qt::LeftButton) {
      updateDrag(mouse->globalPosition().toPoint(), mouse->modifiers());
      endDrag(true);
    }
  }
  return QObject::eventFilter(object, event);
}

void PaleoDockManager::pollDrag()
{
  if (!m_dragDock) {
    endDrag(false);
    return;
  }
  const QPoint global = QCursor::pos();
  // Window managers can move a floating dock without delivering Qt mouse
  // moves. Only a new system position may supersede a delivered pointer event.
  if (global != m_lastSystemCursor)
    m_pointerPosition = global;
  m_lastSystemCursor = global;
  updateDrag(m_pointerPosition, QApplication::keyboardModifiers());
  if (!(QApplication::mouseButtons() & Qt::LeftButton))
    endDrag(true);
}

void PaleoDockManager::updateDrag(const QPoint &global, Qt::KeyboardModifiers modifiers)
{
  m_pointerPosition = global;
  if (!m_dragging && (global - m_pressPosition).manhattanLength() < QApplication::startDragDistance())
    return;
  m_dragging = true;
  const QPoint pos = m_window->mapFromGlobal(global);
  // Exclude Ribbon/menu/status chrome. Guides use standard labels + rubber band;
  // splitting and tabbing elsewhere continue to use Qt's native drop preview.
  QRect bounds = m_window->rect();
  if (m_window->menuWidget())
    bounds.setTop(m_window->menuWidget()->geometry().bottom() + 1);
  bounds.adjust(8, 8, -8, -32);
  const QSize labelSize(qMax(112, m_guides.first()->sizeHint().width() + 16), 32);
  const QPoint c = bounds.center();
  const QRect targets[] = {
    QRect(QPoint(bounds.left(), c.y() - 16), labelSize),
    QRect(QPoint(bounds.right() - labelSize.width(), c.y() - 16), labelSize),
    QRect(QPoint(c.x() - labelSize.width() / 2, bounds.top()), labelSize),
    QRect(QPoint(c.x() - labelSize.width() / 2, bounds.bottom() - 32), labelSize)};
  m_target = Qt::NoDockWidgetArea;
  const bool allowed = m_window->isVisible() && bounds.contains(pos) &&
                       !modifiers.testFlag(Qt::ControlModifier);
  const auto &t = PaleoTheme::tokens(PaleoTheme::currentTheme());
  for (int i = 0; i < 4; ++i) {
    const bool active = allowed && targets[i].adjusted(-8, -8, 8, 8).contains(pos);
    auto *guide = m_guides[i];
    guide->setGeometry(QRect(m_window->mapToGlobal(targets[i].topLeft()), targets[i].size()));
    guide->setFrameShape(QFrame::Box);
    guide->setAutoFillBackground(true);
    QPalette pal = guide->palette();
    pal.setColor(QPalette::Window, active ? t.primary : t.surface);
    pal.setColor(QPalette::WindowText, active ? t.onPrimary : t.text);
    pal.setColor(QPalette::Dark, t.border);
    guide->setPalette(pal);
    guide->setVisible(allowed);
    guide->raise();
    if (active)
      m_target = areas[i];
  }
  QRect preview = bounds;
  if (m_target == Qt::LeftDockWidgetArea) preview.setWidth(bounds.width() / 4);
  if (m_target == Qt::RightDockWidgetArea) preview.setLeft(bounds.right() - bounds.width() / 4);
  if (m_target == Qt::TopDockWidgetArea) preview.setHeight(bounds.height() / 4);
  if (m_target == Qt::BottomDockWidgetArea) preview.setTop(bounds.bottom() - bounds.height() / 4);
  m_preview->setGeometry(preview);
  m_preview->setVisible(m_target != Qt::NoDockWidgetArea);
}

void PaleoDockManager::endDrag(bool commit)
{
  const auto dock = m_dragDock;
  const auto target = m_target;
  m_dragDock.clear();
  m_dragging = false;
  m_target = Qt::NoDockWidgetArea;
  m_dragTimer.stop();
  setAppDragFilter(false);
  for (auto *guide : m_guides)
    guide->hide();
  m_preview->hide();
  // Finish after Qt's native release handler; a deleted/closed dock is harmless.
  if (commit && dock && target != Qt::NoDockWidgetArea)
    QTimer::singleShot(0, this, [this, dock, target] {
      if (!dock) return;
      dock->setFloating(false);
      m_window->addDockWidget(target, dock);
      dock->show();
      dock->raise();
    });
}

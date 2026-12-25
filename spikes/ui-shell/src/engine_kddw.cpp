// P0 备选停靠：KDDockWidgets v2.5.1（qtwidgets 前端）。
// MainWindow 带 HasCentralGroup 当子控件嵌进外壳；视图 addDockWidgetAsTab
// 进中央组，面板 addDockWidgetToSide 挂边；存档 = LayoutSaver。
#include "dockengine.h"

#include <kddockwidgets/KDDockWidgets.h>
#include <kddockwidgets/Config.h>
#include <kddockwidgets/LayoutSaver.h>
#include <kddockwidgets/core/FloatingWindow.h>
#include <kddockwidgets/core/Group.h>
#include <kddockwidgets/core/Stack.h>
#include <kddockwidgets/core/TabBar.h>
#include <kddockwidgets/core/TitleBar.h>
#include <kddockwidgets/qtwidgets/views/DockWidget.h>
#include <kddockwidgets/qtwidgets/views/MainWindow.h>

#include <QHash>
#include <QPointer>
#include <QTimer>

namespace {

KDDockWidgets::Location edgeToLocation(Qt::Edge e) {
  switch (e) {
  case Qt::LeftEdge: return KDDockWidgets::Location_OnLeft;
  case Qt::RightEdge: return KDDockWidgets::Location_OnRight;
  case Qt::TopEdge: return KDDockWidgets::Location_OnTop;
  default: return KDDockWidgets::Location_OnBottom;
  }
}

KDDockWidgets::Location sideToLocation(IDockEngine::Side s) {
  switch (s) {
  case IDockEngine::Side::Left: return KDDockWidgets::Location_OnLeft;
  case IDockEngine::Side::Right: return KDDockWidgets::Location_OnRight;
  default: return KDDockWidgets::Location_OnBottom;
  }
}

class KddwEngine final : public IDockEngine {
public:
  explicit KddwEngine(QWidget *parent) {
    static bool frontendReady = false;
    if (!frontendReady) {
      KDDockWidgets::initFrontend(KDDockWidgets::FrontendType::QtWidgets);
      // 标签常显 + 有标签时不画标题栏（两份镀铬不重复）。
      KDDockWidgets::Config::self().setFlags(KDDockWidgets::Config::Flag_Default |
                                             KDDockWidgets::Config::Flag_AlwaysShowTabs |
                                             KDDockWidgets::Config::
                                                 Flag_HideTitleBarWhenTabsVisible |
                                             KDDockWidgets::Config::Flag_TabsHaveCloseButton);
      frontendReady = true;
    }
    mw_ = new KDDockWidgets::QtWidgets::MainWindow(
        QStringLiteral("spike.main"), KDDockWidgets::MainWindowOption_HasCentralGroup,
        parent, Qt::Widget);
    // QMainWindow force Qt::Window à la construction : passé dans un layout il
    // reste une fenêtre séparée jamais montrée — zone centrale vide, docks
    // invisibles, GL jamais initialisé. Rebasculer en widget enfant + show.
    mw_->setWindowFlags(Qt::Widget);
    mw_->show();
  }

  QString name() const override { return QStringLiteral("kddw 2.5.1"); }
  QWidget *root() const override { return mw_; }

  void addView(const QString &id, const QString &title, const QIcon &icon,
               QWidget *content) override {
    auto *d = makeDock(QStringLiteral("view."), id, title, icon, content);
    views_[id] = d;
    mw_->addDockWidgetAsTab(d); // 进中央组（HasCentralGroup 保证它常在）
  }

  void addPanel(const QString &id, const QString &title, QWidget *content, Side side,
                int extent) override {
    auto *d = makeDock(QStringLiteral("panel."), id, title, {}, content,
                       KDDockWidgets::DockWidgetOptions(KDDockWidgets::DockWidgetOption_NotClosable) |
                           KDDockWidgets::DockWidgetOption_NoDrops);
    panels_[id] = d;
    KDDockWidgets::InitialOption opt;
    opt.preferredSize = KDDockWidgets::Size(extent, extent);
    mw_->addDockWidget(d, sideToLocation(side), nullptr, opt);
    applyPanelChrome();
    QTimer::singleShot(0, mw_, [this] { applyPanelChrome(); });
  }

  void activate(const QString &id) override {
    auto *d = views_.value(id);
    if (!d)
      return;
    if (!d->isOpen())
      d->show(); // open() 与 QWidget::open 二义，show() 已显式覆写
    d->setAsCurrentTab();
  }

  bool isCurrent(const QString &id) const override {
    const auto *d = views_.value(id);
    return d && d->dockWidget()->isCurrentTab();
  }

  bool isFloating(const QString &id) const override {
    const auto *d = views_.value(id);
    return d && d->isFloating();
  }

  void floatView(const QString &id, const QRect &globalGeometry) override {
    auto *d = views_.value(id);
    if (!d)
      return;
    d->setFloating(true);
    if (auto *fw = d->dockWidget()->floatingWindow()) {
      fw->setSuggestedGeometry(globalGeometry);
      fw->view()->show();
    }
  }

  void splitView(const QString &id, const QString &referenceId, Qt::Edge edge) override {
    auto *d = views_.value(id), *ref = views_.value(referenceId);
    if (!d || !ref)
      return;
    ref->addDockWidgetToContainingWindow(d, edgeToLocation(edge), ref);
    d->setAsCurrentTab();
  }

  void dockToCenter(const QString &id) override {
    auto *d = views_.value(id);
    if (!d)
      return;
    mw_->addDockWidgetAsTab(d);
    if (!d->isOpen())
      d->show(); // open() 与 QWidget::open 二义，show() 已显式覆写
    d->setAsCurrentTab();
  }

  void setPanelVisible(const QString &id, bool visible) override {
    if (auto *d = panels_.value(id)) {
      if (visible) {
        d->show();
        applyPanelChrome();
      } else {
        d->forceClose();
      }
    }
  }
  bool isPanelVisible(const QString &id) const override {
    const auto *d = panels_.value(id);
    return d && d->isOpen();
  }

  QByteArray saveLayout() const override {
    KDDockWidgets::LayoutSaver saver;
    return saver.serializeLayout();
  }
  bool restoreLayout(const QByteArray &state) override {
    KDDockWidgets::LayoutSaver saver;
    const bool ok = saver.restoreLayout(state);
    applyPanelChrome();
    return ok;
  }

private:
  void applyPanelChrome() {
    for (auto *d : std::as_const(panels_)) {
      if (auto *g = d ? d->group() : nullptr) {
        if (auto *st = g->stack())
          st->setTabBarAutoHide(true);
        if (auto *tb = g->titleBar(); tb && tb->view())
          tb->view()->setVisible(false);
        if (auto *tab = g->tabBar(); tab && tab->view())
          tab->view()->setVisible(false);
      }
    }
  }

  KDDockWidgets::QtWidgets::DockWidget *makeDock(const QString &prefix, const QString &id,
                                               const QString &title, const QIcon &icon,
                                               QWidget *content,
                                               KDDockWidgets::DockWidgetOptions options = {}) {
    auto *d = new KDDockWidgets::QtWidgets::DockWidget(prefix + id, options);
    d->setTitle(title);
    if (!icon.isNull())
      d->setIcon(icon);
    d->setWidget(content);
    // 焦点信号 → 前置视图变化（覆盖用户点击标签/浮窗）。
    QObject::connect(d, &KDDockWidgets::QtWidgets::DockWidget::isFocusedChanged, mw_,
                     [this, id](bool focused) {
      if (focused && onCurrentViewChanged && views_.contains(id))
        onCurrentViewChanged(id);
    });
    return d;
  }

  KDDockWidgets::QtWidgets::MainWindow *mw_ = nullptr;
  QHash<QString, KDDockWidgets::QtWidgets::DockWidget *> views_;
  QHash<QString, KDDockWidgets::QtWidgets::DockWidget *> panels_;
};

} // namespace

std::unique_ptr<IDockEngine> createKddwDockEngine(QWidget *parent) {
  return std::make_unique<KddwEngine>(parent);
}

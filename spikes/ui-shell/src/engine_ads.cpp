// P0 首选停靠：Qt Advanced Docking System v5.1.1。
// 视图全部进中央标签组（第一个 addDockWidget(CenterDockWidgetArea) 建组，
// 之后一律 addDockWidgetTabToArea 回到同一组）；面板挂左右侧边；
// 存档 = CDockManager::saveState/restoreState（dock objectName 是键）。
#include "dockengine.h"
#include "theme.h"

#include <DockAreaWidget.h>
#include <DockManager.h>
#include <DockWidget.h>
#include <FloatingDockContainer.h>

#include <numeric>

#include <QHash>
#include <QPointer>
#include <QSplitter>
#include <QTimer>

namespace {

ads::DockWidgetArea edgeToArea(Qt::Edge e) {
  switch (e) {
  case Qt::LeftEdge: return ads::LeftDockWidgetArea;
  case Qt::RightEdge: return ads::RightDockWidgetArea;
  case Qt::TopEdge: return ads::TopDockWidgetArea;
  default: return ads::BottomDockWidgetArea;
  }
}

class AdsEngine final : public IDockEngine {
public:
  explicit AdsEngine(QWidget *parent) {
    // 全局 flag 必须先于 CDockManager 构造（setConfigFlag 写静态表）。
    // AlwaysShowTabs=false 才能让侧面板的 HideSingleWidgetTitleBar 生效；
    // 中央与分屏视图未设该标志，单视图窗格仍会保留视图标签栏。
    ads::CDockManager::setConfigFlag(ads::CDockManager::AlwaysShowTabs, false);
    ads::CDockManager::setConfigFlag(ads::CDockManager::FocusHighlighting, true);
    ads::CDockManager::setConfigFlag(ads::CDockManager::ActiveTabHasCloseButton, true);
    ads::CDockManager::setConfigFlag(ads::CDockManager::DockAreaHasCloseButton, false);
    ads::CDockManager::setConfigFlag(ads::CDockManager::DockAreaHasUndockButton, false);
    ads::CDockManager::setConfigFlag(
        ads::CDockManager::DockAreaDynamicTabsMenuButtonVisibility, true);
    ads::CDockManager::setConfigFlag(ads::CDockManager::EqualSplitOnInsertion, true);
    ads::CDockManager::setConfigFlag(ads::CDockManager::FloatingContainerHasWidgetTitle, true);
    // Windows 上游默认即原生标题栏；显式再钉一次，防默认翻转。
    ads::CDockManager::setConfigFlag(ads::CDockManager::FloatingContainerForceNativeTitleBar,
                                   true);
    ads::CDockManager::setConfigFlag(ads::CDockManager::OpaqueSplitterResize, true);
    ads::CDockManager::setAutoHideConfigFlags({}); // 原型不需要自动隐藏

    mgr_ = new ads::CDockManager(parent);
    mgr_->setStyleSheet(spike::adsStyleSheet());
    QObject::connect(mgr_, &ads::CDockManager::focusedDockWidgetChanged, mgr_,
                     [this](ads::CDockWidget *, ads::CDockWidget *now) {
      if (onCurrentViewChanged)
        for (auto it = views_.cbegin(); it != views_.cend(); ++it)
          if (it.value() == now) {
            onCurrentViewChanged(it.key());
            break;
          }
    });
  }

  QString name() const override { return QStringLiteral("ads 5.1.1"); }
  QWidget *root() const override { return mgr_; }

  void addView(const QString &id, const QString &title, const QIcon &icon,
               QWidget *content) override {
    auto *d = makeDock(QStringLiteral("view."), id, title, content);
    d->setIcon(icon);
    views_[id] = d;
    if (center_)
      mgr_->addDockWidgetTabToArea(d, center_);
    else
      center_ = mgr_->addDockWidget(ads::CenterDockWidgetArea, d);
  }

  void addPanel(const QString &id, const QString &title, QWidget *content, Side side,
                int extent) override {
    auto *d = makeDock(QStringLiteral("panel."), id, title, content);
    d->setFeature(ads::CDockWidget::NoTab, true);
    d->setFeature(ads::CDockWidget::DockWidgetClosable, false);
    d->setFeature(ads::CDockWidget::DockWidgetFloatable, false);
    d->setFeature(ads::CDockWidget::DockWidgetMovable, false);
    panels_[id] = d;
    const auto area = side == Side::Left   ? ads::LeftDockWidgetArea
                      : side == Side::Right ? ads::RightDockWidgetArea
                                            : ads::BottomDockWidgetArea;
    mgr_->addDockWidget(area, d);
    applyPanelChrome();
    // 侧边宽度：ADS 没有 InitialSize，等窗口可见后拨 splitter。
    QTimer::singleShot(0, mgr_, [d, extent, side] { applyExtent(d, side, extent); });
  }

  void activate(const QString &id) override {
    auto *d = views_.value(id);
    if (!d)
      return;
    if (d->isClosed())
      d->toggleView(true);
    d->raise(); // 标签组内提到前置页；浮动时 raise 其顶层窗
  }

  bool isCurrent(const QString &id) const override {
    auto *d = views_.value(id);
    if (!d)
      return false;
    if (d->isFloating())
      return true;
    const auto *area = d->dockAreaWidget();
    return area && area->currentDockWidget() == d;
  }

  bool isFloating(const QString &id) const override {
    const auto *d = views_.value(id);
    return d && d->isFloating();
  }

  void floatView(const QString &id, const QRect &globalGeometry) override {
    auto *d = views_.value(id);
    if (!d)
      return;
    if (!d->isFloating())
      d->setFloating();
    if (auto *fc = d->floatingDockContainer()) {
      fc->move(globalGeometry.topLeft());
      fc->resize(globalGeometry.size());
      fc->show();
    }
  }

  void splitView(const QString &id, const QString &referenceId, Qt::Edge edge) override {
    auto *d = views_.value(id), *ref = views_.value(referenceId);
    if (!d || !ref)
      return;
    auto *refArea = ref->dockAreaWidget();
    if (refArea)
      mgr_->addDockWidget(edgeToArea(edge), d, refArea);
    else if (center_)
      mgr_->addDockWidgetTabToArea(d, center_); // 参照物不在停靠态时的兜底
    else
      center_ = mgr_->addDockWidget(ads::CenterDockWidgetArea, d);
  }

  void dockToCenter(const QString &id) override {
    auto *d = views_.value(id);
    if (!d)
      return;
    if (center_)
      mgr_->addDockWidgetTabToArea(d, center_);
    else
      center_ = mgr_->addDockWidget(ads::CenterDockWidgetArea, d);
    d->raise();
  }

  void setPanelVisible(const QString &id, bool visible) override {
    if (auto *d = panels_.value(id)) {
      d->toggleView(visible);
      applyPanelChrome();
    }
  }
  bool isPanelVisible(const QString &id) const override {
    const auto *d = panels_.value(id);
    return d && !d->isClosed();
  }

  QByteArray saveLayout() const override { return mgr_->saveState(0); }

  bool restoreLayout(const QByteArray &state) override {
    const bool ok = mgr_->restoreState(state, 0);
    // restore 会重建区域：中央组指针可能已经失效，回到第一个停着的视图那里找。
    center_ = nullptr;
    for (auto it = views_.cbegin(); it != views_.cend() && !center_; ++it)
      if (auto *d = it.value(); d && !d->isFloating() && !d->isClosed())
        center_ = d->dockAreaWidget();
    applyPanelChrome();
    return ok;
  }

private:
  void applyPanelChrome() {
    for (auto *d : std::as_const(panels_))
      if (auto *area = d ? d->dockAreaWidget() : nullptr) {
        area->setDockAreaFlag(ads::CDockAreaWidget::HideSingleWidgetTitleBar, true);
        area->setAllowedAreas(ads::NoDockWidgetArea);
      }
  }
  ads::CDockWidget *makeDock(const QString &prefix, const QString &id, const QString &title,
                             QWidget *content) {
    auto *d = new ads::CDockWidget(title, mgr_);
    d->setObjectName(prefix + id); // saveState 的存档键
    d->setFeature(ads::CDockWidget::DockWidgetDeleteOnClose, false);
    d->setWidget(content, ads::CDockWidget::ForceNoScrollArea);
    return d;
  }

  // 侧边面板的目标宽度：找到包住它 dockAreaWidget 的 splitter，按比例调。
  static void applyExtent(ads::CDockWidget *d, Side side, int extent) {
    if (!d || extent <= 0)
      return;
    auto *area = d->dockAreaWidget();
    if (!area)
      return;
    auto *splitter = area->parentWidget();
    while (splitter && !qobject_cast<QSplitter *>(splitter))
      splitter = splitter->parentWidget();
    auto *sp = qobject_cast<QSplitter *>(splitter);
    if (!sp)
      return;
    const int idx = sp->indexOf(area);
    if (idx < 0)
      return;
    auto sizes = sp->sizes();
    const int total = std::accumulate(sizes.begin(), sizes.end(), 0);
    if (idx >= sizes.size() || total <= extent)
      return;
    const int before = sizes[idx];
    sizes[idx] = extent;
    // 差额摊给最大的邻居，保持总量。
    int biggest = -1;
    for (int i = 0; i < sizes.size(); ++i)
      if (i != idx && (biggest < 0 || sizes[i] > sizes[biggest]))
        biggest = i;
    if (biggest >= 0)
      sizes[biggest] = std::max(60, sizes[biggest] + before - extent);
    Q_UNUSED(side);
    sp->setSizes(sizes);
  }

  ads::CDockManager *mgr_ = nullptr;
  QPointer<ads::CDockAreaWidget> center_;
  QHash<QString, ads::CDockWidget *> views_;
  QHash<QString, ads::CDockWidget *> panels_;
};

} // namespace

std::unique_ptr<IDockEngine> createAdsDockEngine(QWidget *parent) {
  return std::make_unique<AdsEngine>(parent);
}

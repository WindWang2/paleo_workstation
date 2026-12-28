// 层：视图
#include "ui/docking/dockhost.h"
#include "ui/docking/shellwidgetregistry.h"
#include "ui/paleotheme.h"

#include <DockAreaWidget.h>
#include <DockManager.h>
#include <DockWidget.h>
#include <FloatingDockContainer.h>

#include <QEvent>
#include <QHash>
#include <QPointer>
#include <QSet>
#include <QSplitter>
#include <QTimer>
#include <QVBoxLayout>
#include <QXmlStreamReader>
#include <QXmlStreamWriter>

#include <algorithm>
#include <mutex>
#include <numeric>
#include <utility>

namespace paleo::docking {

namespace {

void configureAdsFlagsOnce() {
  static std::once_flag once;
  std::call_once(once, [] {
    // Same verified flag set as P0 (spikes/ui-shell/src/engine_ads.cpp).
    ads::CDockManager::setConfigFlag(ads::CDockManager::AlwaysShowTabs, false);
    ads::CDockManager::setConfigFlag(ads::CDockManager::FocusHighlighting, true);
    ads::CDockManager::setConfigFlag(ads::CDockManager::ActiveTabHasCloseButton, true);
    ads::CDockManager::setConfigFlag(ads::CDockManager::DockAreaHasCloseButton, false);
    ads::CDockManager::setConfigFlag(ads::CDockManager::DockAreaHasUndockButton, false);
    ads::CDockManager::setConfigFlag(
        ads::CDockManager::DockAreaDynamicTabsMenuButtonVisibility, true);
    ads::CDockManager::setConfigFlag(ads::CDockManager::EqualSplitOnInsertion, true);
    ads::CDockManager::setConfigFlag(ads::CDockManager::FloatingContainerHasWidgetTitle, true);
    ads::CDockManager::setConfigFlag(ads::CDockManager::FloatingContainerForceNativeTitleBar, true);
    ads::CDockManager::setConfigFlag(ads::CDockManager::OpaqueSplitterResize, true);
    ads::CDockManager::setAutoHideConfigFlags({});
  });
}

ads::DockWidgetArea sideToArea(DockSide side) {
  switch (side) {
  case DockSide::Left:
    return ads::LeftDockWidgetArea;
  case DockSide::Right:
    return ads::RightDockWidgetArea;
  case DockSide::Top:
    return ads::TopDockWidgetArea;
  case DockSide::Bottom:
    return ads::BottomDockWidgetArea;
  case DockSide::Center:
    return ads::CenterDockWidgetArea;
  }
  return ads::CenterDockWidgetArea;
}

void applySideExtent(ads::CDockWidget *dock, int extent) {
  if (!dock || extent <= 0)
    return;
  auto *area = dock->dockAreaWidget();
  if (!area)
    return;
  QWidget *p = area->parentWidget();
  while (p && !qobject_cast<QSplitter *>(p))
    p = p->parentWidget();
  auto *sp = qobject_cast<QSplitter *>(p);
  if (!sp)
    return;
  const int idx = sp->indexOf(area);
  auto sizes = sp->sizes();
  if (idx < 0 || idx >= sizes.size())
    return;
  const int total = std::accumulate(sizes.begin(), sizes.end(), 0);
  if (total <= extent)
    return;
  const int before = sizes[idx];
  sizes[idx] = extent;
  int biggest = -1;
  for (int i = 0; i < sizes.size(); ++i) {
    if (i != idx && (biggest < 0 || sizes[i] > sizes[biggest]))
      biggest = i;
  }
  if (biggest >= 0)
    sizes[biggest] = std::max(60, sizes[biggest] + before - extent);
  sp->setSizes(sizes);
}

QSplitter *findCommonSplitter(QWidget *a, QWidget *b, QWidget *stopAt) {
  if (!a || !b)
    return nullptr;
  for (QWidget *pa = a->parentWidget(); pa && pa != stopAt; pa = pa->parentWidget()) {
    auto *sp = qobject_cast<QSplitter *>(pa);
    if (!sp)
      continue;
    if (sp->isAncestorOf(b))
      return sp;
  }
  return nullptr;
}

QWidget *directChildInSplitter(QSplitter *sp, QWidget *descendant) {
  for (QWidget *w = descendant; w && w != sp; w = w->parentWidget()) {
    if (w->parentWidget() == sp)
      return w;
  }
  return nullptr;
}

} // namespace

struct DockHost::Impl {
  struct Entry {
    QString id;
    QPointer<ads::CDockWidget> dock;
    QPointer<QWidget> content;
    bool owned = false;
    bool isPanel = false;
  };

  explicit Impl(DockHost *owner) : host(owner) {}

  DockHost *host = nullptr;
  ads::CDockManager *mgr = nullptr;
  QPointer<ads::CDockAreaWidget> centerArea;
  QPointer<ShellWidgetRegistry> registry;
  QHash<QString, Entry> views;
  QHash<QString, Entry> panels;
  std::function<bool(const QString &id)> mayClose;
  bool hideSingleTitleBar = false;
  bool destroying = false;

  void applyChromeFlags() {
    for (const auto &entry : std::as_const(panels)) {
      if (auto *area = entry.dock ? entry.dock->dockAreaWidget() : nullptr) {
        area->setDockAreaFlag(ads::CDockAreaWidget::HideSingleWidgetTitleBar, true);
        area->setAllowedAreas(ads::NoDockWidgetArea);
      }
    }
    for (const auto &entry : std::as_const(views)) {
      if (auto *area = entry.dock ? entry.dock->dockAreaWidget() : nullptr) {
        area->setDockAreaFlag(ads::CDockAreaWidget::HideSingleWidgetTitleBar,
                              hideSingleTitleBar);
      }
    }
  }

  void refreshCenterArea() {
    centerArea = nullptr;
    for (auto it = views.cbegin(); it != views.cend(); ++it) {
      if (auto *dw = it.value().dock.data(); dw && !dw->isFloating() && !dw->isClosed()) {
        centerArea = dw->dockAreaWidget();
        if (centerArea)
          break;
      }
    }
  }

  void bindFloatingContainer(ads::CFloatingDockContainer *fc) {
    if (!fc)
      return;
    if (registry)
      registry->registerSessionContainer(fc);
  }

  QString idForDock(const ads::CDockWidget *dw) const {
    if (!dw)
      return {};
    for (auto it = views.cbegin(); it != views.cend(); ++it) {
      if (it.value().dock.data() == dw)
        return it.key();
    }
    return {};
  }

  ads::CDockWidget *createDockWidget(const QString &prefix,
                                     const QString &id,
                                     const QString &title,
                                     QWidget *content,
                                     bool closable,
                                     bool floatable,
                                     bool movable,
                                     bool isPanel) {
    auto *dw = new ads::CDockWidget(title, mgr);
    dw->setObjectName(prefix + id);
    dw->setFeature(ads::CDockWidget::DockWidgetDeleteOnClose, false);
    dw->setFeature(ads::CDockWidget::DockWidgetClosable, closable);
    dw->setFeature(ads::CDockWidget::DockWidgetFloatable, floatable);
    dw->setFeature(ads::CDockWidget::DockWidgetMovable, movable);
    if (!isPanel)
      dw->setFeature(ads::CDockWidget::CustomCloseHandling, true);
    dw->setWidget(content, ads::CDockWidget::ForceNoScrollArea);
    return dw;
  }

  void connectViewSignals(const QString &id, ads::CDockWidget *dw) {
    QObject::connect(dw, &ads::CDockWidget::closeRequested, host, [this, id] {
      if (destroying)
        return;
      if (mayClose && !mayClose(id))
        return;
      host->notifyViewCloseRequested(id);
      if (const auto it = views.constFind(id); it != views.cend() && it->dock) {
        if (!it->dock->isClosed())
          it->dock->toggleView(false);
      }
    });
    QObject::connect(dw, &ads::CDockWidget::closed, host, [this, id] {
      if (!destroying)
        host->notifyViewClosed(id);
    });
    QObject::connect(dw, &ads::CDockWidget::visibilityChanged, host, [this, id](bool vis) {
      if (!destroying)
        host->notifyViewVisibilityChanged(id, vis);
    });
    QObject::connect(dw, &ads::CDockWidget::topLevelChanged, host, [this, id](bool floating) {
      if (destroying)
        return;
      if (floating) {
        if (const auto it = views.constFind(id); it != views.cend() && it->dock)
          bindFloatingContainer(it->dock->floatingDockContainer());
      }
      refreshCenterArea();
      applyChromeFlags();
      host->notifyViewFloatingChanged(id, floating);
    });
  }
};

DockHost::DockHost(QWidget *parent)
    : QWidget(parent), d(std::make_unique<Impl>(this)) {
  configureAdsFlagsOnce();
  setObjectName(QStringLiteral("workbenchDockHost"));

  auto *lay = new QVBoxLayout(this);
  lay->setContentsMargins(0, 0, 0, 0);
  lay->setSpacing(0);

  d->mgr = new ads::CDockManager(this);
  d->mgr->setObjectName(QStringLiteral("adsDockManager"));
  PaleoTheme::applyDockingStyleSheet(d->mgr);
  lay->addWidget(d->mgr, 1);

  connect(d->mgr, &ads::CDockManager::focusedDockWidgetChanged, this,
          [this](ads::CDockWidget *, ads::CDockWidget *now) {
            if (d->destroying)
              return;
            const QString id = d->idForDock(now);
            if (!id.isEmpty())
              emit focusedViewChanged(id);
          });
  connect(d->mgr, &ads::CDockManager::floatingWidgetCreated, this,
          [this](ads::CFloatingDockContainer *fc) {
            d->bindFloatingContainer(fc);
          });
}

DockHost::~DockHost() {
  d->destroying = true;
  if (d->registry) {
    d->registry->unregisterSessionContainer(this);
    if (d->mgr)
      d->registry->unregisterSessionContainer(d->mgr);
    for (auto *fc : d->mgr->floatingWidgets())
      d->registry->unregisterSessionContainer(fc);
  }
  auto releaseUnowned = [this](QHash<QString, Impl::Entry> &map) {
    for (auto it = map.begin(); it != map.end(); ++it) {
      if (!it->owned && it->dock && it->content) {
        it->dock->takeWidget();
        it->content->setParent(nullptr);
      }
    }
    map.clear();
  };
  releaseUnowned(d->views);
  releaseUnowned(d->panels);
}

void DockHost::applyTheme() {
  PaleoTheme::applyDockingStyleSheet(d->mgr);
}

void DockHost::setWidgetRegistry(ShellWidgetRegistry *registry) {
  if (d->registry == registry)
    return;
  if (d->registry) {
    d->registry->unregisterSessionContainer(this);
    if (d->mgr) {
      d->registry->unregisterSessionContainer(d->mgr);
      for (auto *fc : d->mgr->floatingWidgets())
        d->registry->unregisterSessionContainer(fc);
    }
    for (const auto &entry : std::as_const(d->views)) {
      if (entry.content)
        d->registry->unregisterWidget(entry.content.data());
    }
    for (const auto &entry : std::as_const(d->panels)) {
      if (entry.content)
        d->registry->unregisterWidget(entry.content.data());
    }
  }
  d->registry = registry;
  if (d->registry) {
    d->registry->registerSessionContainer(this);
    if (d->mgr) {
      d->registry->registerSessionContainer(d->mgr);
      for (auto *fc : d->mgr->floatingWidgets())
        d->registry->registerSessionContainer(fc);
    }
    for (const auto &entry : std::as_const(d->views)) {
      if (entry.content)
        d->registry->registerWidget(entry.id, entry.content.data());
    }
    for (const auto &entry : std::as_const(d->panels)) {
      if (entry.content)
        d->registry->registerWidget(entry.id, entry.content.data());
    }
  }
}

ShellWidgetRegistry *DockHost::widgetRegistry() const {
  return d->registry.data();
}

void DockHost::setSingleWidgetTitleBarHidden(bool hidden) {
  d->hideSingleTitleBar = hidden;
  d->applyChromeFlags();
}

bool DockHost::isSingleWidgetTitleBarHidden() const {
  return d->hideSingleTitleBar;
}

void DockHost::setCloseVeto(std::function<bool(const QString &id)> mayClose) {
  d->mayClose = std::move(mayClose);
}

bool DockHost::addView(const QString &id,
                       const QString &title,
                       QWidget *content,
                       const QIcon &icon,
                       bool closable,
                       bool owned,
                       bool floatable,
                       bool movable) {
  if (id.isEmpty() || !content)
    return false;
  if (d->views.contains(id))
    return activateView(id);

  auto *dw = d->createDockWidget(QStringLiteral("view."), id, title, content,
                                 closable, floatable, movable, false);
  if (!icon.isNull())
    dw->setIcon(icon);
  content->show();
  d->connectViewSignals(id, dw);
  d->views.insert(id, Impl::Entry{id, dw, content, owned, false});
  if (d->registry)
    d->registry->registerWidget(id, content);

  if (d->centerArea) {
    d->mgr->addDockWidgetTabToArea(dw, d->centerArea);
  } else {
    d->centerArea = d->mgr->addDockWidget(ads::CenterDockWidgetArea, dw);
  }
  d->applyChromeFlags();
  return true;
}

bool DockHost::splitView(const QString &id, const QString &referenceId, DockSide side) {
  const auto it = d->views.constFind(id);
  const auto refIt = d->views.constFind(referenceId);
  if (it == d->views.cend() || !it->dock || refIt == d->views.cend() || !refIt->dock)
    return false;
  auto *refArea = refIt->dock->dockAreaWidget();
  if (refArea) {
    d->mgr->addDockWidget(sideToArea(side), it->dock, refArea);
  } else if (d->centerArea) {
    d->mgr->addDockWidgetTabToArea(it->dock, d->centerArea);
  } else {
    d->centerArea = d->mgr->addDockWidget(ads::CenterDockWidgetArea, it->dock);
  }
  d->applyChromeFlags();
  return true;
}

bool DockHost::splitNewView(const QString &id,
                            const QString &title,
                            QWidget *content,
                            const QString &referenceId,
                            DockSide side,
                            const QIcon &icon,
                            bool closable,
                            bool owned) {
  if (id.isEmpty() || !content)
    return false;
  if (d->views.contains(id))
    return activateView(id);

  auto *dw = d->createDockWidget(QStringLiteral("view."), id, title, content,
                                 closable, true, true, false);
  if (!icon.isNull())
    dw->setIcon(icon);
  content->show();
  d->connectViewSignals(id, dw);
  d->views.insert(id, Impl::Entry{id, dw, content, owned, false});
  if (d->registry)
    d->registry->registerWidget(id, content);

  const auto refIt = d->views.constFind(referenceId);
  auto *refArea = (refIt != d->views.cend() && refIt->dock)
                      ? refIt->dock->dockAreaWidget()
                      : nullptr;
  if (refArea) {
    d->mgr->addDockWidget(sideToArea(side), dw, refArea);
  } else if (d->centerArea) {
    d->mgr->addDockWidgetTabToArea(dw, d->centerArea);
  } else {
    d->centerArea = d->mgr->addDockWidget(ads::CenterDockWidgetArea, dw);
  }
  d->applyChromeFlags();
  return true;
}

bool DockHost::setSplitRatio(const QString &firstId, const QString &secondId, double ratio) {
  const auto itA = d->views.constFind(firstId);
  const auto itB = d->views.constFind(secondId);
  if (itA == d->views.cend() || itB == d->views.cend() || !itA->dock || !itB->dock)
    return false;
  auto *areaA = itA->dock->dockAreaWidget();
  auto *areaB = itB->dock->dockAreaWidget();
  if (!areaA || !areaB || areaA == areaB)
    return false;
  QSplitter *sp = findCommonSplitter(areaA, areaB, d->mgr);
  if (!sp)
    return false;
  QWidget *childA = directChildInSplitter(sp, areaA);
  QWidget *childB = directChildInSplitter(sp, areaB);
  const int idxA = sp->indexOf(childA);
  const int idxB = sp->indexOf(childB);
  if (idxA < 0 || idxB < 0 || idxA == idxB)
    return false;
  const double clamped = std::clamp(ratio, 0.1, 0.9);
  auto sizes = sp->sizes();
  int total = sizes[idxA] + sizes[idxB];
  if (total <= 2)
    total = 1000;
  const int r1 = std::max(1, qRound(total * clamped));
  const int r2 = std::max(1, total - r1);
  sizes[idxA] = r1;
  sizes[idxB] = r2;
  sp->setStretchFactor(idxA, qMax(1, qRound(clamped * 1000.0)));
  sp->setStretchFactor(idxB, qMax(1, qRound((1.0 - clamped) * 1000.0)));
  sp->setSizes(sizes);
  return true;
}

bool DockHost::activateView(const QString &id) {
  const auto it = d->views.constFind(id);
  if (it == d->views.cend() || !it->dock)
    return false;
  if (it->dock->isClosed())
    it->dock->toggleView(true);
  it->dock->raise();
  if (it->dock->isFloating()) {
    if (auto *fc = it->dock->floatingDockContainer()) {
      fc->show();
      fc->raise();
      fc->activateWindow();
    }
  }
  return true;
}

bool DockHost::floatView(const QString &id, const QRect &globalGeometry) {
  const auto it = d->views.constFind(id);
  if (it == d->views.cend() || !it->dock)
    return false;
  if (it->dock->isClosed())
    it->dock->toggleView(true);
  if (!it->dock->isFloating())
    it->dock->setFloating();
  if (auto *fc = it->dock->floatingDockContainer()) {
    d->bindFloatingContainer(fc);
    if (globalGeometry.isValid()) {
      fc->move(globalGeometry.topLeft());
      fc->resize(globalGeometry.size());
    }
    fc->show();
    fc->raise();
  }
  d->refreshCenterArea();
  d->applyChromeFlags();
  return true;
}

bool DockHost::dockViewToCenter(const QString &id) {
  const auto it = d->views.constFind(id);
  if (it == d->views.cend() || !it->dock)
    return false;
  if (d->centerArea) {
    d->mgr->addDockWidgetTabToArea(it->dock, d->centerArea);
  } else {
    d->centerArea = d->mgr->addDockWidget(ads::CenterDockWidgetArea, it->dock);
  }
  it->dock->raise();
  d->applyChromeFlags();
  return true;
}

bool DockHost::removeView(const QString &id, QWidget **outContent) {
  const auto it = d->views.find(id);
  if (it == d->views.end())
    return false;
  const Impl::Entry entry = it.value();
  d->views.erase(it);
  if (d->registry && entry.content)
    d->registry->unregisterWidget(entry.content.data());
  QWidget *taken = entry.content.data();
  if (entry.dock) {
    if (entry.dock->widget()) {
      taken = entry.dock->takeWidget();
      if (taken)
        taken->setParent(nullptr);
    }
    d->mgr->removeDockWidget(entry.dock);
    delete entry.dock.data();
  } else if (taken) {
    taken->setParent(nullptr);
  }
  d->refreshCenterArea();
  d->applyChromeFlags();
  if (outContent) {
    *outContent = taken;
  } else if (entry.owned && taken) {
    taken->deleteLater();
  }
  return true;
}

void DockHost::clearViewsWithoutDeleting() {
  const QStringList ids = d->views.keys();
  for (const QString &id : ids) {
    const auto it = d->views.find(id);
    if (it == d->views.end())
      continue;
    const Impl::Entry entry = it.value();
    d->views.erase(it);
    if (d->registry && entry.content)
      d->registry->unregisterWidget(entry.content.data());
    if (entry.dock) {
      if (QWidget *w = entry.dock->takeWidget())
        w->setParent(nullptr);
      d->mgr->removeDockWidget(entry.dock);
      delete entry.dock.data();
    }
  }
  d->centerArea = nullptr;
}

bool DockHost::setViewTitle(const QString &id, const QString &title, const QString &toolTip) {
  const auto it = d->views.constFind(id);
  if (it == d->views.cend() || !it->dock)
    return false;
  it->dock->setWindowTitle(title);
  if (!toolTip.isEmpty())
    it->dock->setToolTip(toolTip);
  return true;
}

bool DockHost::addPanel(const QString &id,
                        const QString &title,
                        QWidget *content,
                        DockSide side,
                        int initialExtent) {
  if (id.isEmpty() || !content)
    return false;
  if (d->panels.contains(id))
    return setPanelVisible(id, true);

  auto *dw = d->createDockWidget(QStringLiteral("panel."), id, title, content,
                                 false, false, false, true);
  dw->setFeature(ads::CDockWidget::NoTab, true);
  d->panels.insert(id, Impl::Entry{id, dw, content, false, true});
  if (d->registry)
    d->registry->registerWidget(id, content);

  d->mgr->addDockWidget(sideToArea(side), dw);
  d->applyChromeFlags();
  if (initialExtent > 0) {
    QPointer<ads::CDockWidget> safeDock(dw);
    QTimer::singleShot(0, d->mgr, [safeDock, initialExtent] {
      applySideExtent(safeDock.data(), initialExtent);
    });
  }
  return true;
}

bool DockHost::setPanelVisible(const QString &id, bool visible) {
  const auto it = d->panels.constFind(id);
  if (it == d->panels.cend() || !it->dock)
    return false;
  it->dock->toggleView(visible);
  d->applyChromeFlags();
  return true;
}

bool DockHost::isPanelVisible(const QString &id) const {
  const auto it = d->panels.constFind(id);
  return it != d->panels.cend() && it->dock && !it->dock->isClosed();
}

bool DockHost::hasView(const QString &id) const {
  return d->views.contains(id);
}

QStringList DockHost::viewIds() const {
  return d->views.keys();
}

QString DockHost::focusedViewId() const {
  return d->idForDock(d->mgr->focusedDockWidget());
}

QWidget *DockHost::viewContent(const QString &id) const {
  const auto it = d->views.constFind(id);
  return it != d->views.cend() ? it->content.data() : nullptr;
}

DockViewState DockHost::viewState(const QString &id) const {
  DockViewState st;
  const auto it = d->views.constFind(id);
  if (it == d->views.cend() || !it->dock)
    return st;
  ads::CDockWidget *dw = it->dock.data();
  st.exists = true;
  st.open = !dw->isClosed();
  st.floating = dw->isFloating();
  auto *area = dw->dockAreaWidget();
  st.currentInArea = st.floating ? dw->isCurrentTab() : (area && area->currentDockWidget() == dw);
  const bool contentVisible = !it->content || it->content->isVisible();
  st.visible = st.open && st.currentInArea && dw->isVisible() && contentVisible;
  return st;
}

QString DockHost::viewIdForWidget(const QWidget *widget) const {
  if (!widget)
    return {};
  for (auto it = d->views.cbegin(); it != d->views.cend(); ++it) {
    const QWidget *c = it->content.data();
    if (c && (c == widget || c->isAncestorOf(widget)))
      return it.key();
  }
  return {};
}

bool DockHost::ownsWidget(const QWidget *widget) const {
  if (!widget)
    return false;
  if (this == widget || this->isAncestorOf(widget))
    return true;
  for (auto *fc : d->mgr->floatingWidgets()) {
    if (fc && (fc == widget || fc->isAncestorOf(widget)))
      return true;
  }
  for (const auto &entry : std::as_const(d->views)) {
    if (entry.content && (entry.content == widget || entry.content->isAncestorOf(widget)))
      return true;
  }
  for (const auto &entry : std::as_const(d->panels)) {
    if (entry.content && (entry.content == widget || entry.content->isAncestorOf(widget)))
      return true;
  }
  return false;
}

QByteArray DockHost::saveLayout() const {
  return d->mgr->saveState(kLayoutFormatVersion);
}

namespace {
QString mapLegacyDockName(const QString &name, const QSet<QString> &knownIds) {
  if (knownIds.contains(name))
    return name;
  static const QHash<QString, QString> kLegacyAliases = {
      {QStringLiteral("seismic3d"), QStringLiteral("seismic3dDock")},
      {QStringLiteral("seismic3dPanel"), QStringLiteral("seismic3dDock")},
      {QStringLiteral("mapBook"), QStringLiteral("mapBookDock")},
      {QStringLiteral("mapBookPanel"), QStringLiteral("mapBookDock")},
      {QStringLiteral("faciesMapping"), QStringLiteral("faciesMappingDock")},
      {QStringLiteral("faciesMappingPanel"), QStringLiteral("faciesMappingDock")},
      {QStringLiteral("propertyModel"), QStringLiteral("propertyModelDock")},
      {QStringLiteral("propertyModelPanel"), QStringLiteral("propertyModelDock")},
  };
  // 旧 QDockWidget 名（或别名）若对应的工作台文档当前已登记在 DockHost，映射到其 objectName。
  const QString bare = name.startsWith(QLatin1String("view.")) ? name.mid(5) : name;
  const auto it = kLegacyAliases.constFind(bare);
  const QString target = it != kLegacyAliases.cend() ? it.value() : bare;
  for (const auto &prefix : {QStringLiteral("view."), QStringLiteral("panel.")}) {
    if (knownIds.contains(prefix + target))
      return prefix + target;
  }
  if (knownIds.contains(target))
    return target;
  return {};
}

QByteArray sanitizeLegacyAdsLayout(const QByteArray &state, const QSet<QString> &knownIds) {
  // ADS 默认以 qCompress 压缩保存布局（非 "<?xml" 开头）；先解压再清洗，改写后按原格式压回。
  const bool compressed = !state.startsWith("<?xml");
  const QByteArray xml = compressed ? qUncompress(state) : state;
  if (xml.isEmpty() || !xml.contains("QtAdvancedDockingSystem"))
    return state;
  QXmlStreamReader reader(xml);
  QByteArray out;
  QXmlStreamWriter writer(&out);
  QSet<QString> emittedWidgets;
  bool sawRoot = false;
  bool modified = false;

  while (!reader.atEnd()) {
    const auto token = reader.readNext();
    if (reader.hasError())
      return state;
    if (token == QXmlStreamReader::StartDocument) {
      writer.writeStartDocument();
      continue;
    }
    if (token == QXmlStreamReader::EndDocument) {
      writer.writeEndDocument();
      continue;
    }
    if (token == QXmlStreamReader::StartElement) {
      const QString elemName = reader.name().toString();
      if (elemName == QLatin1String("QtAdvancedDockingSystem"))
        sawRoot = true;
      if (elemName == QLatin1String("Area")) {
        const QXmlStreamAttributes areaAttrs = reader.attributes();
        struct WidgetNode {
          QXmlStreamAttributes attrs;
        };
        QVector<WidgetNode> keptWidgets;
        int depth = 1;
        while (!reader.atEnd() && depth > 0) {
          const auto inner = reader.readNext();
          if (reader.hasError())
            return state;
          if (inner == QXmlStreamReader::StartElement) {
            ++depth;
            if (depth == 2 && reader.name() == QLatin1String("Widget")) {
              const QXmlStreamAttributes wAttrs = reader.attributes();
              const QString origName = wAttrs.value(QLatin1String("Name")).toString();
              const QString mapped = mapLegacyDockName(origName, knownIds);
              if (mapped.isEmpty() || emittedWidgets.contains(mapped)) {
                modified = true;
              } else {
                emittedWidgets.insert(mapped);
                QXmlStreamAttributes newAttrs;
                for (const auto &a : wAttrs) {
                  if (a.name() == QLatin1String("Name")) {
                    if (mapped != origName)
                      modified = true;
                    newAttrs.append(QStringLiteral("Name"), mapped);
                  } else {
                    newAttrs.append(a);
                  }
                }
                keptWidgets.append({std::move(newAttrs)});
              }
            }
          } else if (inner == QXmlStreamReader::EndElement) {
            --depth;
          }
        }
        writer.writeStartElement(QStringLiteral("Area"));
        const int tabCount = keptWidgets.size();
        int curIdx = areaAttrs.value(QLatin1String("CurrentIndex")).toInt();
        if (tabCount <= 0)
          curIdx = -1;
        else if (curIdx < 0 || curIdx >= tabCount)
          curIdx = 0;
        // ADS 以 Current=<dock 名> 记录当前标签；若该 dock 已被剔除/改名，改指到保留的首个。
        QString current = areaAttrs.value(QLatin1String("Current")).toString();
        if (!current.isEmpty()) {
          const QString mappedCurrent = mapLegacyDockName(current, knownIds);
          bool kept = false;
          for (const auto &w : keptWidgets)
            kept = kept || w.attrs.value(QLatin1String("Name")) == mappedCurrent;
          if (!kept || mappedCurrent != current) {
            current = kept ? mappedCurrent
                           : (keptWidgets.isEmpty()
                                  ? QString()
                                  : keptWidgets.first().attrs.value(QLatin1String("Name")).toString());
            modified = true;
          }
        }
        for (const auto &a : areaAttrs) {
          if (a.name() == QLatin1String("Tabs"))
            writer.writeAttribute(QStringLiteral("Tabs"), QString::number(tabCount));
          else if (a.name() == QLatin1String("CurrentIndex"))
            writer.writeAttribute(QStringLiteral("CurrentIndex"), QString::number(curIdx));
          else if (a.name() == QLatin1String("Current"))
            writer.writeAttribute(QStringLiteral("Current"), current);
          else
            writer.writeAttribute(a);
        }
        for (const auto &w : keptWidgets) {
          writer.writeEmptyElement(QStringLiteral("Widget"));
          writer.writeAttributes(w.attrs);
        }
        writer.writeEndElement();
        continue;
      }
      writer.writeStartElement(elemName);
      writer.writeAttributes(reader.attributes());
    } else if (token == QXmlStreamReader::EndElement) {
      writer.writeEndElement();
    } else if (token == QXmlStreamReader::Characters) {
      writer.writeCharacters(reader.text().toString());
    }
  }
  if (!(sawRoot && modified))
    return state;
  return compressed ? qCompress(out, 9) : out;
}
} // namespace

bool DockHost::restoreLayout(const QByteArray &state) {
  if (state.isEmpty())
    return false;
  QSet<QString> knownIds;
  // ADS 布局里的 Widget Name 是 dock 的 objectName（"view."/"panel." + 标识），按 objectName 比对。
  for (auto it = d->views.cbegin(); it != d->views.cend(); ++it)
    knownIds.insert(it->dock ? it->dock->objectName() : QStringLiteral("view.") + it.key());
  for (auto it = d->panels.cbegin(); it != d->panels.cend(); ++it)
    knownIds.insert(it->dock ? it->dock->objectName() : QStringLiteral("panel.") + it.key());
  const QByteArray normalized = sanitizeLegacyAdsLayout(state, knownIds);
  const bool ok = d->mgr->restoreState(normalized, kLayoutFormatVersion);
  if (ok) {
    for (auto *fc : d->mgr->floatingWidgets())
      d->bindFloatingContainer(fc);
    d->refreshCenterArea();
    d->applyChromeFlags();
  }
  return ok;
}

void DockHost::resetLayoutToTabs() {
  d->centerArea = nullptr;
  for (auto it = d->views.cbegin(); it != d->views.cend(); ++it) {
    ads::CDockWidget *dw = it->dock.data();
    if (!dw)
      continue;
    if (dw->isClosed())
      dw->toggleView(true);
    if (d->centerArea) {
      d->mgr->addDockWidgetTabToArea(dw, d->centerArea);
    } else {
      d->centerArea = d->mgr->addDockWidget(ads::CenterDockWidgetArea, dw);
    }
  }
  d->applyChromeFlags();
}

void DockHost::changeEvent(QEvent *event) {
  QWidget::changeEvent(event);
  if (event && event->type() == QEvent::ApplicationPaletteChange)
    applyTheme();
}

void DockHost::notifyViewCloseRequested(const QString &id) {
  emit viewCloseRequested(id);
}

void DockHost::notifyViewClosed(const QString &id) {
  emit viewClosed(id);
}

void DockHost::notifyViewVisibilityChanged(const QString &id, bool visible) {
  emit viewVisibilityChanged(id, visible);
}

void DockHost::notifyViewFloatingChanged(const QString &id, bool floating) {
  emit viewFloatingChanged(id, floating);
}

} // namespace paleo::docking

// 层：视图
#include "ui/docking/dockhost.h"
#include "ui/docking/shellwidgetregistry.h"
#include "ui/host/ipaleoview.h"
#include "ui/paleotheme.h"
#include <DockAreaWidget.h>
#include <DockManager.h>
#include <DockWidget.h>
#include <DockWidgetTab.h>
#include <FloatingDockContainer.h>
#include <QEvent>
#include <QGuiApplication>
#include <QHash>
#include <QMouseEvent>
#include <QMenu>
#include <QPointer>
#include <QScreen>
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
    ads::CDockManager::setConfigFlag(ads::CDockManager::DockAreaDynamicTabsMenuButtonVisibility, true);
    ads::CDockManager::setConfigFlag(ads::CDockManager::EqualSplitOnInsertion, true);
    ads::CDockManager::setConfigFlag(ads::CDockManager::FloatingContainerHasWidgetTitle, true);
    ads::CDockManager::setConfigFlag(ads::CDockManager::FloatingContainerForceNativeTitleBar, true);
    ads::CDockManager::setConfigFlag(ads::CDockManager::OpaqueSplitterResize, true); ads::CDockManager::setAutoHideConfigFlags({});
  });
}
ads::DockWidgetArea sideToArea(DockSide side) {
  switch (side) {
  case DockSide::Left: return ads::LeftDockWidgetArea; case DockSide::Right: return ads::RightDockWidgetArea;
  case DockSide::Top: return ads::TopDockWidgetArea; case DockSide::Bottom: return ads::BottomDockWidgetArea;
  case DockSide::Center: return ads::CenterDockWidgetArea;
  }
  return ads::CenterDockWidgetArea;
}
void applySideExtent(ads::CDockWidget *dock, int extent) {
  auto *area = (dock && extent > 0) ? dock->dockAreaWidget() : nullptr; if (!area) return;
  QWidget *p = area->parentWidget(); while (p && !qobject_cast<QSplitter *>(p)) p = p->parentWidget();
  auto *sp = qobject_cast<QSplitter *>(p); if (!sp) return;
  const int idx = sp->indexOf(area); auto sizes = sp->sizes();
  if (idx < 0 || idx >= sizes.size()) return;
  const int total = std::accumulate(sizes.begin(), sizes.end(), 0);
  if (total <= extent) return;
  const int before = sizes[idx];
  sizes[idx] = extent; int biggest = -1;
  for (int i = 0; i < sizes.size(); ++i) {
    if (i != idx && (biggest < 0 || sizes[i] > sizes[biggest])) biggest = i;
  }
  if (biggest >= 0) sizes[biggest] = std::max(60, sizes[biggest] + before - extent);
  sp->setSizes(sizes);
}
QSplitter *findCommonSplitter(QWidget *a, QWidget *b, QWidget *stopAt) {
  if (!a || !b) return nullptr;
  for (QWidget *pa = a->parentWidget(); pa && pa != stopAt; pa = pa->parentWidget()) {
    if (auto *sp = qobject_cast<QSplitter *>(pa); sp && sp->isAncestorOf(b)) return sp;
  }
  return nullptr;
}
QWidget *directChildInSplitter(QSplitter *sp, QWidget *descendant) {
  for (QWidget *w = descendant; w && w != sp; w = w->parentWidget()) {
    if (w->parentWidget() == sp) return w;
  }
  return nullptr;
}
void clampFloatingToScreens(ads::CFloatingDockContainer *fc) {
  if (!fc) return;
  const QList<QScreen *> screens = QGuiApplication::screens();
  if (screens.isEmpty()) return;
  const QRect frame = fc->frameGeometry();
  for (QScreen *s : screens) {
    if (!s) continue;
    const QRect inter = frame.intersected(s->availableGeometry());
    if (inter.width() >= 40 && inter.height() >= 24) return;
  }
  QScreen *primary = QGuiApplication::primaryScreen();
  if (!primary) primary = screens.first();
  if (!primary) return;
  const QRect avail = primary->availableGeometry();
  if (!avail.isValid()) return;
  const QSize sz(std::min(std::max(fc->width(), 240), avail.width()),
                 std::min(std::max(fc->height(), 180), avail.height()));
  fc->resize(sz);
  const int x = std::clamp(fc->x(), avail.left(), std::max(avail.left(), avail.right() - sz.width() + 1));
  const int y = std::clamp(fc->y(), avail.top(), std::max(avail.top(), avail.bottom() - sz.height() + 1));
  fc->move(x, y);
}
bool isValidAdsLayoutPayload(const QByteArray &state) {
  if (state.isEmpty()) return false;
  const QByteArray xml = state.startsWith("<?xml") ? state : qUncompress(state);
  if (xml.isEmpty() || !xml.contains("QtAdvancedDockingSystem")) return false;
  QXmlStreamReader reader(xml);
  bool sawRoot = false;
  while (!reader.atEnd()) {
    const auto tok = reader.readNext();
    if (reader.hasError()) return false;
    if (tok == QXmlStreamReader::StartElement &&
        reader.name() == QLatin1String("QtAdvancedDockingSystem")) {
      sawRoot = true;
    }
  }
  return sawRoot && !reader.hasError();
}
QList<paleo::workspace::IPaleoView *> paleoViewsIn(QWidget *content) {
  QList<paleo::workspace::IPaleoView *> out;
  if (!content) return out;
  if (auto *self = dynamic_cast<paleo::workspace::IPaleoView *>(content)) out.append(self);
  const auto children = content->findChildren<QWidget *>();
  for (QWidget *child : children) {
    if (auto *pv = dynamic_cast<paleo::workspace::IPaleoView *>(child); pv && !out.contains(pv)) out.append(pv);
  }
  return out;
}
QString mapLegacyDockName(const QString &name, const QSet<QString> &knownIds) {
  if (knownIds.contains(name)) return name;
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
  const QString bare = name.startsWith(QLatin1String("view.")) ? name.mid(5) : name;
  const auto it = kLegacyAliases.constFind(bare);
  const QString target = it != kLegacyAliases.cend() ? it.value() : bare;
  for (const auto &prefix : {QStringLiteral("view."), QStringLiteral("panel.")}) {
    if (knownIds.contains(prefix + target)) return prefix + target;
  }
  return knownIds.contains(target) ? target : QString();
}
QByteArray sanitizeLegacyAdsLayout(const QByteArray &state, const QSet<QString> &knownIds) {
  // ADS 默认以 qCompress 压缩保存布局（非 "<?xml" 开头）；先解压再清洗，改写后按原格式压回。
  const bool compressed = !state.startsWith("<?xml");
  const QByteArray xml = compressed ? qUncompress(state) : state;
  if (xml.isEmpty() || !xml.contains("QtAdvancedDockingSystem")) return state;
  QXmlStreamReader reader(xml);
  QByteArray out;
  QXmlStreamWriter writer(&out);
  QSet<QString> emittedWidgets;
  bool sawRoot = false;
  bool modified = false;
  while (!reader.atEnd()) {
    const auto token = reader.readNext();
    if (reader.hasError()) return state;
    if (token == QXmlStreamReader::StartDocument) { writer.writeStartDocument(); continue; }
    if (token == QXmlStreamReader::EndDocument) { writer.writeEndDocument(); continue; }
    if (token == QXmlStreamReader::StartElement) {
      const QString elemName = reader.name().toString();
      if (elemName == QLatin1String("QtAdvancedDockingSystem")) sawRoot = true;
      if (elemName == QLatin1String("Area")) {
        const QXmlStreamAttributes areaAttrs = reader.attributes();
        QVector<QXmlStreamAttributes> keptWidgets;
        for (int depth = 1; !reader.atEnd() && depth > 0;) {
          const auto inner = reader.readNext();
          if (reader.hasError()) return state;
          if (inner == QXmlStreamReader::StartElement) {
            if (++depth == 2 && reader.name() == QLatin1String("Widget")) {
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
                    if (mapped != origName) modified = true;
                    newAttrs.append(QStringLiteral("Name"), mapped);
                  } else {
                    newAttrs.append(a);
                  }
                }
                keptWidgets.append(std::move(newAttrs));
              }
            }
          } else if (inner == QXmlStreamReader::EndElement) {
            --depth;
          }
        }
        writer.writeStartElement(QStringLiteral("Area"));
        const int tabCount = keptWidgets.size();
        int curIdx = areaAttrs.value(QLatin1String("CurrentIndex")).toInt();
        if (tabCount <= 0) curIdx = -1;
        else if (curIdx < 0 || curIdx >= tabCount) curIdx = 0;
        QString current = areaAttrs.value(QLatin1String("Current")).toString();
        if (!current.isEmpty()) {
          const QString mappedCurrent = mapLegacyDockName(current, knownIds);
          bool kept = false;
          for (const auto &w : keptWidgets) kept = kept || w.value(QLatin1String("Name")) == mappedCurrent;
          if (!kept || mappedCurrent != current) {
            current = kept ? mappedCurrent
                           : (keptWidgets.isEmpty() ? QString()
                                                    : keptWidgets.first().value(QLatin1String("Name")).toString());
            modified = true;
          }
        }
        for (const auto &a : areaAttrs) {
          if (a.name() == QLatin1String("Tabs")) writer.writeAttribute(QStringLiteral("Tabs"), QString::number(tabCount));
          else if (a.name() == QLatin1String("CurrentIndex")) writer.writeAttribute(QStringLiteral("CurrentIndex"), QString::number(curIdx));
          else if (a.name() == QLatin1String("Current")) writer.writeAttribute(QStringLiteral("Current"), current);
          else writer.writeAttribute(a);
        }
        for (const auto &w : keptWidgets) {
          writer.writeEmptyElement(QStringLiteral("Widget"));
          writer.writeAttributes(w);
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
  if (!(sawRoot && modified)) return state;
  return compressed ? qCompress(out, 9) : out;
}
} // namespace
struct DockHost::Impl {
  struct Entry {
    QString id;
    QPointer<ads::CDockWidget> dock;
    QPointer<QWidget> content;
    bool owned = false;
    bool isPanel = false;
    bool origClosable = true;
    bool pinned = false;
  };
  explicit Impl(DockHost *owner) : host(owner) {}
  DockHost *host = nullptr;
  ads::CDockManager *mgr = nullptr;
  QPointer<ads::CDockAreaWidget> centerArea;
  QPointer<ShellWidgetRegistry> registry;
  QHash<QString, Entry> views;
  QHash<QString, Entry> panels;
  std::function<bool(const QString &id)> mayClose;
  std::function<void(const QString &id, bool toFloating)> beforeReparent;
  std::function<void(const QString &id, bool isFloating)> afterReparent;
  QSet<QString> reparentGuarded;
  QSet<QString> reparentPending;  // 交互拖拽/外部重排：before 已派发、after 尚未派发
  QHash<QObject *, QPoint> tabPressPos;
  bool groupMaximized = false;
  QString maximizedId;
  QByteArray preMaximizeLayout;
  QStringList hiddenViewsDuringMax;
  QStringList hiddenPanelsDuringMax;
  bool hideSingleTitleBar = false;
  bool destroying = false;
  void clearMaximizeState() {
    if (!groupMaximized) return;
    const QStringList restoreViews = hiddenViewsDuringMax;
    const QStringList restorePanels = hiddenPanelsDuringMax;
    groupMaximized = false;
    maximizedId.clear();
    preMaximizeLayout.clear();
    hiddenViewsDuringMax.clear();
    hiddenPanelsDuringMax.clear();
    if (!destroying) {
      for (const QString &vid : restoreViews)
        if (const auto vit = views.constFind(vid); vit != views.cend() && vit->dock && vit->dock->isClosed()) vit->dock->toggleView(true);
      for (const QString &pid : restorePanels)
        if (const auto pit = panels.constFind(pid); pit != panels.cend() && pit->dock && pit->dock->isClosed()) pit->dock->toggleView(true);
    }
    host->notifyGroupMaximizedChanged(false, {});
  }
  void notifyBeforeReparent(const QString &id, bool toFloating) {
    if (destroying) return;
    if (const auto it = views.constFind(id); it != views.cend())
      for (auto *pv : paleoViewsIn(it->content.data())) pv->prepareForReparent(toFloating);
    if (beforeReparent) beforeReparent(id, toFloating);
    host->notifyViewAboutToReparent(id, toFloating);
  }
  void notifyAfterReparent(const QString &id, bool isFloating) {
    if (destroying) return;
    if (const auto it = views.constFind(id); it != views.cend())
      for (auto *pv : paleoViewsIn(it->content.data())) pv->finishReparent(isFloating);
    if (afterReparent) afterReparent(id, isFloating);
    host->notifyViewReparented(id, isFloating);
  }
  void syncRegistry(ShellWidgetRegistry *reg, bool attach) {
    if (!reg) return;
    auto toggleContainer = [reg, attach](QWidget *c) {
      if (!c) return;
      if (attach) reg->registerSessionContainer(c);
      else reg->unregisterSessionContainer(c);
    };
    toggleContainer(host);
    if (mgr) {
      toggleContainer(mgr);
      for (auto *fc : mgr->floatingWidgets()) toggleContainer(fc);
    }
    auto toggleEntries = [reg, attach](const QHash<QString, Entry> &map) {
      for (const auto &entry : map) {
        if (!entry.content) continue;
        if (attach) reg->registerWidget(entry.id, entry.content.data());
        else reg->unregisterWidget(entry.content.data());
      }
    };
    toggleEntries(views);
    toggleEntries(panels);
  }
  void applyChromeFlags() {
    for (const auto &entry : std::as_const(panels)) {
      if (auto *area = entry.dock ? entry.dock->dockAreaWidget() : nullptr) {
        area->setDockAreaFlag(ads::CDockAreaWidget::HideSingleWidgetTitleBar, true);
        area->setAllowedAreas(ads::NoDockWidgetArea);
      }
    }
    for (const auto &entry : std::as_const(views)) {
      if (auto *area = entry.dock ? entry.dock->dockAreaWidget() : nullptr)
        area->setDockAreaFlag(ads::CDockAreaWidget::HideSingleWidgetTitleBar, hideSingleTitleBar);
    }
  }
  void refreshCenterArea() {
    centerArea = nullptr;
    for (auto it = views.cbegin(); it != views.cend(); ++it) {
      if (auto *dw = it.value().dock.data(); dw && !dw->isFloating() && !dw->isClosed()) {
        centerArea = dw->dockAreaWidget();
        if (centerArea) break;
      }
    }
  }
  void bindFloatingContainer(ads::CFloatingDockContainer *fc) {
    if (fc && registry) registry->registerSessionContainer(fc);
  }
  QString idForDock(const ads::CDockWidget *dw) const {
    if (!dw) return {};
    for (auto it = views.cbegin(); it != views.cend(); ++it) {
      if (it.value().dock.data() == dw) return it.key();
    }
    return {};
  }
  ads::CDockWidget *createDockWidget(const QString &prefix, const QString &id,
                                     const QString &title, QWidget *content,
                                     bool closable, bool floatable, bool movable, bool isPanel) {
    auto *dw = new ads::CDockWidget(title, mgr);
    dw->setObjectName(prefix + id);
    dw->setFeature(ads::CDockWidget::DockWidgetDeleteOnClose, false);
    dw->setFeature(ads::CDockWidget::DockWidgetClosable, closable);
    dw->setFeature(ads::CDockWidget::DockWidgetFloatable, floatable);
    dw->setFeature(ads::CDockWidget::DockWidgetMovable, movable);
    if (!isPanel) dw->setFeature(ads::CDockWidget::CustomCloseHandling, true);
    dw->setWidget(content, ads::CDockWidget::ForceNoScrollArea);
    return dw;
  }
  bool tryCloseView(const QString &id) {
    const auto it = views.constFind(id);
    if (it == views.cend() || !it->dock || it->dock->isClosed() || it->pinned) return false;
    if (!it->dock->features().testFlag(ads::CDockWidget::DockWidgetClosable)) return false;
    if (mayClose && !mayClose(id)) return false;
    host->notifyViewCloseRequested(id);
    if (const auto after = views.constFind(id); after != views.cend() && after->dock && !after->dock->isClosed())
      after->dock->toggleView(false);
    return true;
  }
  void connectViewSignals(const QString &id, ads::CDockWidget *dw) {
    QObject::connect(dw, &ads::CDockWidget::closeRequested, host, [this, id] {
      if (!destroying) tryCloseView(id);
    });
    QObject::connect(dw, &ads::CDockWidget::closed, host, [this, id] {
      if (!destroying) host->notifyViewClosed(id);
    });
    QObject::connect(dw, &ads::CDockWidget::visibilityChanged, host, [this, id](bool vis) {
      if (!destroying) host->notifyViewVisibilityChanged(id, vis);
    });
    dw->installEventFilter(host);
    if (dw->dockAreaWidget()) dw->dockAreaWidget()->installEventFilter(host);
    if (dw->widget()) dw->widget()->installEventFilter(host);
    QObject::connect(dw, &ads::CDockWidget::topLevelChanged, host, [this, id](bool floating) {
      if (destroying) return;
      const bool external = !reparentGuarded.contains(id);
      if (external && !reparentPending.contains(id)) notifyBeforeReparent(id, floating);
      if (floating) {
        if (const auto it = views.constFind(id); it != views.cend() && it->dock)
          bindFloatingContainer(it->dock->floatingDockContainer());
      }
      refreshCenterArea();
      applyChromeFlags();
      if (external) notifyAfterReparent(id, floating);
      reparentPending.remove(id);
      host->notifyViewFloatingChanged(id, floating);
    });
    if (auto *tab = dw->tabWidget()) {
      tab->setContextMenuPolicy(Qt::CustomContextMenu);
      tab->installEventFilter(host);
      QObject::connect(tab, &QWidget::customContextMenuRequested, host,
                       [this, id, safeTab = QPointer<ads::CDockWidgetTab>(tab)](const QPoint &pos) {
                         if (destroying || !safeTab) return;
                         const QPoint globalPos = safeTab->mapToGlobal(pos);
                         host->notifyTabContextMenuRequested(id, globalPos);
                         if (host->receivers(SIGNAL(tabContextMenuRequested(QString,QPoint))) == 0) {
                           if (QMenu *menu = host->buildTabContextMenu(id, host)) {
                             menu->setAttribute(Qt::WA_DeleteOnClose);
                             menu->popup(globalPos);
                           }
                         }
                       });
    }
  }
  ads::CDockWidget *registerNewView(const QString &id, const QString &title, QWidget *content,
                                    const QIcon &icon, bool closable, bool owned,
                                    bool floatable, bool movable) {
    clearMaximizeState();
    auto *dw = createDockWidget(QStringLiteral("view."), id, title, content,
                                closable, floatable, movable, false);
    if (!icon.isNull()) dw->setIcon(icon);
    content->show();
    connectViewSignals(id, dw);
    views.insert(id, Entry{id, dw, content, owned, false, closable, false});
    if (registry) registry->registerWidget(id, content);
    return dw;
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
            if (d->destroying) return;
            const QString id = d->idForDock(now);
            if (!id.isEmpty()) emit focusedViewChanged(id);
          });
  connect(d->mgr, &ads::CDockManager::floatingWidgetCreated, this,
          [this](ads::CFloatingDockContainer *fc) { d->bindFloatingContainer(fc); });
}
DockHost::~DockHost() {
  d->destroying = true;
  if (d->registry) {
    d->registry->unregisterSessionContainer(this);
    if (d->mgr) {
      d->registry->unregisterSessionContainer(d->mgr);
      for (auto *fc : d->mgr->floatingWidgets()) d->registry->unregisterSessionContainer(fc);
    }
  }
  // #1688：owned=false 的内容随 dock 子树按单父 ownership 正常销毁。
  d->views.clear();
  d->panels.clear();
}
void DockHost::applyTheme() { PaleoTheme::applyDockingStyleSheet(d->mgr); }
void DockHost::setWidgetRegistry(ShellWidgetRegistry *registry) {
  if (d->registry == registry) return;
  d->syncRegistry(d->registry.data(), false);
  d->registry = registry;
  d->syncRegistry(d->registry.data(), true);
}
ShellWidgetRegistry *DockHost::widgetRegistry() const { return d->registry.data(); }
void DockHost::setSingleWidgetTitleBarHidden(bool hidden) {
  d->hideSingleTitleBar = hidden;
  d->applyChromeFlags();
}
bool DockHost::isSingleWidgetTitleBarHidden() const { return d->hideSingleTitleBar; }
void DockHost::setCloseVeto(std::function<bool(const QString &id)> mayClose) {
  d->mayClose = std::move(mayClose);
}
void DockHost::setReparentHooks(std::function<void(const QString &id, bool toFloating)> beforeHook,
                                std::function<void(const QString &id, bool isFloating)> afterHook) {
  d->beforeReparent = std::move(beforeHook);
  d->afterReparent = std::move(afterHook);
}
bool DockHost::addView(const QString &id, const QString &title, QWidget *content,
                       const QIcon &icon, bool closable, bool owned, bool floatable, bool movable) {
  if (id.isEmpty() || !content) return false;
  if (d->views.contains(id)) return activateView(id);
  auto *dw = d->registerNewView(id, title, content, icon, closable, owned, floatable, movable);
  if (d->centerArea) d->mgr->addDockWidgetTabToArea(dw, d->centerArea);
  else d->centerArea = d->mgr->addDockWidget(ads::CenterDockWidgetArea, dw);
  d->applyChromeFlags();
  return true;
}
bool DockHost::splitView(const QString &id, const QString &referenceId, DockSide side) {
  const auto it = d->views.constFind(id);
  const auto refIt = d->views.constFind(referenceId);
  if (it == d->views.cend() || !it->dock || refIt == d->views.cend() || !refIt->dock) return false;
  d->clearMaximizeState();
  auto *refArea = refIt->dock->dockAreaWidget();
  if (refArea) d->mgr->addDockWidget(sideToArea(side), it->dock, refArea);
  else if (d->centerArea) d->mgr->addDockWidgetTabToArea(it->dock, d->centerArea);
  else d->centerArea = d->mgr->addDockWidget(ads::CenterDockWidgetArea, it->dock);
  d->applyChromeFlags();
  return true;
}
bool DockHost::splitNewView(const QString &id, const QString &title, QWidget *content,
                            const QString &referenceId, DockSide side, const QIcon &icon,
                            bool closable, bool owned) {
  if (id.isEmpty() || !content) return false;
  if (d->views.contains(id)) return activateView(id);
  auto *dw = d->registerNewView(id, title, content, icon, closable, owned, true, true);
  const auto refIt = d->views.constFind(referenceId);
  auto *refArea = (refIt != d->views.cend() && refIt->dock) ? refIt->dock->dockAreaWidget() : nullptr;
  if (refArea) d->mgr->addDockWidget(sideToArea(side), dw, refArea);
  else if (d->centerArea) d->mgr->addDockWidgetTabToArea(dw, d->centerArea);
  else d->centerArea = d->mgr->addDockWidget(ads::CenterDockWidgetArea, dw);
  d->applyChromeFlags();
  return true;
}
bool DockHost::setSplitRatio(const QString &firstId, const QString &secondId, double ratio) {
  const auto itA = d->views.constFind(firstId);
  const auto itB = d->views.constFind(secondId);
  if (itA == d->views.cend() || itB == d->views.cend() || !itA->dock || !itB->dock) return false;
  auto *areaA = itA->dock->dockAreaWidget();
  auto *areaB = itB->dock->dockAreaWidget();
  if (!areaA || !areaB || areaA == areaB) return false;
  QSplitter *sp = findCommonSplitter(areaA, areaB, d->mgr);
  if (!sp) return false;
  const int idxA = sp->indexOf(directChildInSplitter(sp, areaA));
  const int idxB = sp->indexOf(directChildInSplitter(sp, areaB));
  if (idxA < 0 || idxB < 0 || idxA == idxB) return false;
  const double clamped = std::clamp(ratio, 0.1, 0.9);
  auto sizes = sp->sizes();
  int total = sizes[idxA] + sizes[idxB];
  if (total <= 2) total = 1000;
  const int r1 = std::max(1, qRound(total * clamped));
  sizes[idxA] = r1;
  sizes[idxB] = std::max(1, total - r1);
  sp->setStretchFactor(idxA, qMax(1, qRound(clamped * 1000.0)));
  sp->setStretchFactor(idxB, qMax(1, qRound((1.0 - clamped) * 1000.0)));
  sp->setSizes(sizes);
  return true;
}
bool DockHost::setViewPinned(const QString &id, bool pinned) {
  const auto it = d->views.find(id);
  if (it == d->views.end() || !it->dock) return false;
  if (it->pinned == pinned) return true;
  it->pinned = pinned;
  ads::CDockWidget *dw = it->dock.data();
  dw->setFeature(ads::CDockWidget::DockWidgetClosable, pinned ? false : it->origClosable);
  if (pinned) {
    if (auto *area = dw->dockAreaWidget(); area && area->dockWidgetsCount() > 1) {
      int targetIdx = 0;
      for (ads::CDockWidget *other : area->dockWidgets()) {
        if (other == dw) continue;
        const QString oid = d->idForDock(other);
        if (!oid.isEmpty() && d->views.value(oid).pinned) ++targetIdx;
      }
      const int curIdx = area->dockWidgets().indexOf(dw);
      if (curIdx >= 0 && curIdx != targetIdx) {
        auto *prevCurrent = area->currentDockWidget();
        d->mgr->addDockWidgetTabToArea(dw, area, targetIdx);
        if (prevCurrent && prevCurrent != dw)
          prevCurrent->raise();
      }
    }
  }
  emit viewPinnedChanged(id, pinned);
  return true;
}
bool DockHost::isViewPinned(const QString &id) const {
  const auto it = d->views.constFind(id);
  return it != d->views.cend() && it->pinned;
}
int DockHost::closeOtherViewsInGroup(const QString &keepId) {
  const auto it = d->views.constFind(keepId);
  auto *area = (it != d->views.cend() && it->dock) ? it->dock->dockAreaWidget() : nullptr;
  if (!area) return 0;
  QStringList candidates;
  for (ads::CDockWidget *dw : area->dockWidgets()) {
    const QString cid = d->idForDock(dw);
    if (!cid.isEmpty() && cid != keepId) candidates.append(cid);
  }
  int closed = 0;
  for (const QString &cid : candidates) {
    if (d->tryCloseView(cid)) ++closed;
  }
  return closed;
}
int DockHost::closeViewsToRightInGroup(const QString &anchorId) {
  const auto it = d->views.constFind(anchorId);
  auto *area = (it != d->views.cend() && it->dock) ? it->dock->dockAreaWidget() : nullptr;
  if (!area) return 0;
  const auto list = area->dockWidgets();
  const int anchorIdx = list.indexOf(it->dock.data());
  if (anchorIdx < 0) return 0;
  QStringList candidates;
  for (int i = anchorIdx + 1; i < list.size(); ++i) {
    const QString cid = d->idForDock(list.at(i));
    if (!cid.isEmpty()) candidates.append(cid);
  }
  int closed = 0;
  for (const QString &cid : candidates) {
    if (d->tryCloseView(cid)) ++closed;
  }
  return closed;
}
bool DockHost::toggleMaximizeGroup(const QString &viewId) {
  if (d->groupMaximized) {
    const QByteArray saved = d->preMaximizeLayout;
    const QStringList restoreViews = d->hiddenViewsDuringMax;
    const QStringList restorePanels = d->hiddenPanelsDuringMax;
    d->clearMaximizeState();
    if (saved.isEmpty() || !restoreLayout(saved)) {
      for (const QString &vid : restoreViews) {
        if (const auto vit = d->views.constFind(vid); vit != d->views.cend() && vit->dock)
          vit->dock->toggleView(true);
      }
      for (const QString &pid : restorePanels) {
        if (const auto pit = d->panels.constFind(pid); pit != d->panels.cend() && pit->dock)
          pit->dock->toggleView(true);
      }
      d->applyChromeFlags();
    }
    return true;
  }
  const auto it = d->views.constFind(viewId);
  auto *targetArea = (it != d->views.cend() && it->dock) ? it->dock->dockAreaWidget() : nullptr;
  if (!targetArea) return false;
  d->preMaximizeLayout = d->mgr->saveState(kLayoutFormatVersion);
  d->hiddenViewsDuringMax.clear();
  d->hiddenPanelsDuringMax.clear();
  for (auto vit = d->views.cbegin(); vit != d->views.cend(); ++vit) {
    ads::CDockWidget *dw = vit->dock.data();
    if (!dw || dw->isClosed() || dw->dockAreaWidget() == targetArea) continue;
    d->hiddenViewsDuringMax.append(vit.key());
    dw->toggleView(false);
  }
  for (auto pit = d->panels.cbegin(); pit != d->panels.cend(); ++pit) {
    ads::CDockWidget *dw = pit->dock.data();
    if (!dw || dw->isClosed()) continue;
    d->hiddenPanelsDuringMax.append(pit.key());
    dw->toggleView(false);
  }
  d->groupMaximized = true;
  d->maximizedId = viewId;
  d->applyChromeFlags();
  emit groupMaximizedChanged(true, viewId);
  return true;
}
bool DockHost::isGroupMaximized() const { return d->groupMaximized; }
QString DockHost::maximizedViewId() const { return d->maximizedId; }
QMenu *DockHost::buildTabContextMenu(const QString &id, QWidget *parent) {
  const auto it = d->views.constFind(id);
  if (it == d->views.cend() || !it->dock) return nullptr;
  auto *menu = new QMenu(parent ? parent : this);
  const bool pinned = it->pinned;
  const bool floating = it->dock->isFloating();
  const bool closable = !pinned && it->dock->features().testFlag(ads::CDockWidget::DockWidgetClosable);
  menu->addAction(pinned ? tr("取消固定") : tr("锁定"), this,
                  [this, id, pinned] { setViewPinned(id, !pinned); });
  menu->addSeparator();
  auto *area = it->dock->dockAreaWidget();
  QString peerId;
  if (area) {
    for (ads::CDockWidget *dw : area->dockWidgets()) {
      const QString oid = d->idForDock(dw);
      if (!oid.isEmpty() && oid != id) { peerId = oid; break; }
    }
  }
  auto *splitRightAct = menu->addAction(tr("向右分屏"), this, [this, id, peerId] {
    if (!peerId.isEmpty()) splitView(id, peerId, DockSide::Right);
  });
  splitRightAct->setEnabled(!peerId.isEmpty());
  auto *splitDownAct = menu->addAction(tr("向下分屏"), this, [this, id, peerId] {
    if (!peerId.isEmpty()) splitView(id, peerId, DockSide::Bottom);
  });
  splitDownAct->setEnabled(!peerId.isEmpty());
  menu->addSeparator();
  auto *closeOthersAct = menu->addAction(tr("关其他"), this, [this, id] { closeOtherViewsInGroup(id); });
  closeOthersAct->setEnabled(!peerId.isEmpty());
  const QString closeRightLabel = tr("关闭") + tr("右侧");
  auto *closeRightAct = menu->addAction(closeRightLabel, this, [this, id] { closeViewsToRightInGroup(id); });
  const int idx = area ? area->dockWidgets().indexOf(it->dock.data()) : -1;
  closeRightAct->setEnabled(area && idx >= 0 && idx + 1 < area->dockWidgetsCount());
  auto *closeAct = menu->addAction(tr("关闭标签"), this, [this, id] { d->tryCloseView(id); });
  closeAct->setEnabled(closable);
  menu->addSeparator();
  menu->addAction(floating ? tr("停回标签栏") : tr("移至独立窗口"), this, [this, id, floating] {
    if (floating) dockViewToCenter(id);
    else floatView(id);
  });
  menu->addAction(d->groupMaximized ? tr("还原") : tr("最大化"), this,
                  [this, id] { toggleMaximizeGroup(id); });
  return menu;
}
bool DockHost::activateView(const QString &id) {
  const auto it = d->views.constFind(id);
  if (it == d->views.cend() || !it->dock) return false;
  if (it->dock->isClosed()) it->dock->toggleView(true);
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
  if (it == d->views.cend() || !it->dock) return false;
  if (it->dock->isClosed()) it->dock->toggleView(true);
  const bool wasFloating = it->dock->isFloating();
  if (!wasFloating) {
    d->reparentGuarded.insert(id);
    d->notifyBeforeReparent(id, true);
    it->dock->setFloating();
    d->reparentGuarded.remove(id);
  }
  if (auto *fc = it->dock->floatingDockContainer()) {
    d->bindFloatingContainer(fc);
    if (globalGeometry.isValid()) {
      fc->move(globalGeometry.topLeft());
      fc->resize(globalGeometry.size());
      clampFloatingToScreens(fc);
    }
    fc->show();
    fc->raise();
  }
  d->refreshCenterArea();
  d->applyChromeFlags();
  if (!wasFloating) d->notifyAfterReparent(id, true);
  return true;
}
bool DockHost::dockViewToCenter(const QString &id) {
  const auto it = d->views.constFind(id);
  if (it == d->views.cend() || !it->dock) return false;
  const bool wasFloating = it->dock->isFloating();
  if (wasFloating) {
    d->reparentGuarded.insert(id);
    d->notifyBeforeReparent(id, false);
  }
  if (d->centerArea) d->mgr->addDockWidgetTabToArea(it->dock, d->centerArea);
  else d->centerArea = d->mgr->addDockWidget(ads::CenterDockWidgetArea, it->dock);
  if (wasFloating) d->reparentGuarded.remove(id);
  it->dock->raise();
  d->applyChromeFlags();
  if (wasFloating) d->notifyAfterReparent(id, false);
  return true;
}
bool DockHost::removeView(const QString &id, QWidget **outContent) {
  const auto it = d->views.find(id);
  if (it == d->views.end()) return false;
  d->clearMaximizeState();
  const Impl::Entry entry = it.value();
  d->views.erase(it);
  if (d->registry && entry.content) d->registry->unregisterWidget(entry.content.data());
  QWidget *taken = entry.content.data();
  if (entry.dock) {
    if (entry.dock->widget()) {
      taken = entry.dock->takeWidget();
      if (taken) taken->setParent(nullptr);
    }
    d->mgr->removeDockWidget(entry.dock);
    delete entry.dock.data();
  } else if (taken) {
    taken->setParent(nullptr);
  }
  d->refreshCenterArea();
  d->applyChromeFlags();
  if (outContent) *outContent = taken;
  else if (entry.owned && taken) taken->deleteLater();
  return true;
}
void DockHost::clearViewsWithoutDeleting() {
  d->clearMaximizeState();
  const QStringList ids = d->views.keys();
  for (const QString &id : ids) {
    const auto it = d->views.find(id);
    if (it == d->views.end()) continue;
    const Impl::Entry entry = it.value();
    d->views.erase(it);
    if (d->registry && entry.content) d->registry->unregisterWidget(entry.content.data());
    if (entry.dock) {
      if (QWidget *w = entry.dock->takeWidget()) w->setParent(nullptr);
      d->mgr->removeDockWidget(entry.dock);
      delete entry.dock.data();
    }
  }
  d->centerArea = nullptr;
}
bool DockHost::setViewTitle(const QString &id, const QString &title, const QString &toolTip) {
  const auto it = d->views.constFind(id);
  if (it == d->views.cend() || !it->dock) return false;
  it->dock->setWindowTitle(title);
  if (!toolTip.isEmpty()) it->dock->setToolTip(toolTip);
  return true;
}
bool DockHost::addPanel(const QString &id, const QString &title, QWidget *content,
                        DockSide side, int initialExtent) {
  if (id.isEmpty() || !content) return false;
  if (d->panels.contains(id)) return setPanelVisible(id, true);
  auto *dw = d->createDockWidget(QStringLiteral("panel."), id, title, content,
                                 false, false, false, true);
  dw->setFeature(ads::CDockWidget::NoTab, true);
  d->panels.insert(id, Impl::Entry{id, dw, content, false, true, false, false});
  if (d->registry) d->registry->registerWidget(id, content);
  d->mgr->addDockWidget(sideToArea(side), dw);
  d->applyChromeFlags();
  if (initialExtent > 0) {
    QPointer<ads::CDockWidget> safeDock(dw);
    QTimer::singleShot(0, d->mgr, [safeDock, initialExtent] { applySideExtent(safeDock.data(), initialExtent); });
  }
  return true;
}
bool DockHost::setPanelVisible(const QString &id, bool visible) {
  const auto it = d->panels.constFind(id);
  if (it == d->panels.cend() || !it->dock) return false;
  it->dock->toggleView(visible);
  d->applyChromeFlags();
  return true;
}
bool DockHost::isPanelVisible(const QString &id) const {
  const auto it = d->panels.constFind(id);
  return it != d->panels.cend() && it->dock && !it->dock->isClosed();
}
bool DockHost::hasView(const QString &id) const { return d->views.contains(id); }
QStringList DockHost::viewIds() const { return d->views.keys(); }
QString DockHost::focusedViewId() const { return d->idForDock(d->mgr->focusedDockWidget()); }
QWidget *DockHost::viewContent(const QString &id) const {
  const auto it = d->views.constFind(id);
  return it != d->views.cend() ? it->content.data() : nullptr;
}
DockViewState DockHost::viewState(const QString &id) const {
  DockViewState st;
  const auto it = d->views.constFind(id);
  if (it == d->views.cend() || !it->dock) return st;
  ads::CDockWidget *dw = it->dock.data();
  st.exists = true;
  st.open = !dw->isClosed();
  st.floating = dw->isFloating();
  st.pinned = it->pinned;
  auto *area = dw->dockAreaWidget();
  st.currentInArea = st.floating ? dw->isCurrentTab() : (area && area->currentDockWidget() == dw);
  const bool contentVisible = !it->content || it->content->isVisible();
  st.visible = st.open && st.currentInArea && dw->isVisible() && contentVisible;
  return st;
}
QString DockHost::viewIdForWidget(const QWidget *widget) const {
  if (!widget) return {};
  for (auto it = d->views.cbegin(); it != d->views.cend(); ++it) {
    const QWidget *c = it->content.data();
    if (c && (c == widget || c->isAncestorOf(widget))) return it.key();
  }
  return {};
}
bool DockHost::ownsWidget(const QWidget *widget) const {
  if (!widget) return false;
  if (this == widget || this->isAncestorOf(widget)) return true;
  for (auto *fc : d->mgr->floatingWidgets()) {
    if (fc && (fc == widget || fc->isAncestorOf(widget))) return true;
  }
  for (const auto &entry : std::as_const(d->views)) {
    if (entry.content && (entry.content == widget || entry.content->isAncestorOf(widget))) return true;
  }
  for (const auto &entry : std::as_const(d->panels)) {
    if (entry.content && (entry.content == widget || entry.content->isAncestorOf(widget))) return true;
  }
  return false;
}
QByteArray DockHost::saveLayout() const { return d->mgr->saveState(kLayoutFormatVersion); }
bool DockHost::restoreLayout(const QByteArray &state) {
  if (!isValidAdsLayoutPayload(state)) return false;
  d->clearMaximizeState();
  QSet<QString> knownIds;
  for (auto it = d->views.cbegin(); it != d->views.cend(); ++it)
    knownIds.insert(it->dock ? it->dock->objectName() : QStringLiteral("view.") + it.key());
  for (auto it = d->panels.cbegin(); it != d->panels.cend(); ++it)
    knownIds.insert(it->dock ? it->dock->objectName() : QStringLiteral("panel.") + it.key());
  const QByteArray normalized = sanitizeLegacyAdsLayout(state, knownIds);
  if (!isValidAdsLayoutPayload(normalized)) return false;
  const bool ok = d->mgr->restoreState(normalized, kLayoutFormatVersion);
  if (ok) {
    for (auto *fc : d->mgr->floatingWidgets()) {
      d->bindFloatingContainer(fc);
      clampFloatingToScreens(fc);
    }
    d->refreshCenterArea();
    d->applyChromeFlags();
  }
  return ok;
}
void DockHost::resetLayoutToTabs() {
  d->clearMaximizeState();
  d->centerArea = nullptr;
  for (auto it = d->views.cbegin(); it != d->views.cend(); ++it) {
    ads::CDockWidget *dw = it->dock.data();
    if (!dw) continue;
    if (dw->isClosed()) dw->toggleView(true);
    if (d->centerArea) d->mgr->addDockWidgetTabToArea(dw, d->centerArea);
    else d->centerArea = d->mgr->addDockWidget(ads::CenterDockWidgetArea, dw);
  }
  d->applyChromeFlags();
}
bool DockHost::eventFilter(QObject *watched, QEvent *event) {
  if (!event || d->destroying) return QWidget::eventFilter(watched, event);
  const auto type = event->type();
  auto viewIdOf = [this](QObject *obj) -> QString {
    for (auto it = d->views.cbegin(); it != d->views.cend(); ++it) {
      ads::CDockWidget *dw = it->dock.data();
      if (!dw) continue;
      if (dw == obj || dw->widget() == obj || dw->tabWidget() == obj || dw->dockAreaWidget() == obj) return it.key();
    }
    return {};
  };
  auto beginInteractive = [this](const QString &id, bool toFloating) {
    if (id.isEmpty() || d->reparentGuarded.contains(id) || d->reparentPending.contains(id)) return;
    d->reparentPending.insert(id);
    d->notifyBeforeReparent(id, toFloating);
  };
  auto scheduleFinish = [this](const QString &id) {
    if (id.isEmpty() || !d->reparentPending.contains(id)) return;
    QTimer::singleShot(0, this, [this, id] {
      if (d->destroying || !d->reparentPending.contains(id) || d->reparentGuarded.contains(id)) return;
      const auto it = d->views.constFind(id);
      const bool floating = it != d->views.cend() && it->dock && it->dock->isFloating();
      d->reparentPending.remove(id);
      d->notifyAfterReparent(id, floating);
    });
  };
  if (type == QEvent::MouseButtonPress || type == QEvent::MouseMove) {
    auto *tab = qobject_cast<ads::CDockWidgetTab *>(watched);
    if (tab) {
      if (type == QEvent::MouseButtonPress) {
        d->tabPressPos.insert(tab, static_cast<QMouseEvent *>(event)->globalPosition().toPoint());
      } else if (auto *me = static_cast<QMouseEvent *>(event); (me->buttons() & Qt::LeftButton) && d->tabPressPos.contains(tab)) {
        const QPoint start = d->tabPressPos.value(tab);
        const QPoint now = me->globalPosition().toPoint();
        const QPoint mapped = tab->mapToParent(me->position().toPoint());
        const bool outsideBar = tab->parentWidget() && (mapped.x() < 0 || mapped.x() > tab->parentWidget()->rect().right());
        if (qAbs(now.y() - start.y()) >= ads::CDockManager::startDragDistance() || outsideBar) {
          const QString id = viewIdOf(tab);
          const auto it = d->views.constFind(id);
          if (it != d->views.cend() && it->dock && it->dock->features().testFlag(ads::CDockWidget::DockWidgetFloatable))
            beginInteractive(id, !it->dock->isFloating());
        }
      }
    }
  } else if (type == QEvent::MouseButtonRelease) {
    if (auto *tab = qobject_cast<ads::CDockWidgetTab *>(watched)) {
      d->tabPressPos.remove(tab);
      scheduleFinish(viewIdOf(tab));
    }
  } else if (type == QEvent::ParentAboutToChange) {
    if (auto *dw = qobject_cast<ads::CDockWidget *>(watched)) {
      auto *area = dw->dockAreaWidget();
      const bool tabShuffle = area && area->currentDockWidget() == dw && dw->parentWidget() == area;
      const bool inactiveTabShown = dw->parentWidget() == nullptr; const bool initialInsert = dw->parentWidget() == d->mgr;
      if (inactiveTabShown || initialInsert) return QWidget::eventFilter(watched, event);
      if (!tabShuffle) beginInteractive(d->idForDock(dw), !dw->isFloating());
    } else if (auto *area = qobject_cast<ads::CDockAreaWidget *>(watched)) {
      for (ads::CDockWidget *dw : area->dockWidgets()) beginInteractive(d->idForDock(dw), !dw->isFloating());
    } else if (auto *w = qobject_cast<QWidget *>(watched)) {
      beginInteractive(viewIdForWidget(w), false);
    }
  } else if (type == QEvent::ParentChange) {
    if (auto *dw = qobject_cast<ads::CDockWidget *>(watched)) {
      if (auto *area = dw->dockAreaWidget()) area->installEventFilter(this);
      scheduleFinish(d->idForDock(dw));
    } else if (auto *area = qobject_cast<ads::CDockAreaWidget *>(watched)) {
      for (ads::CDockWidget *dw : area->dockWidgets()) scheduleFinish(d->idForDock(dw));
    } else if (auto *w = qobject_cast<QWidget *>(watched)) {
      scheduleFinish(viewIdForWidget(w));
    }
  }
  return QWidget::eventFilter(watched, event);
}
void DockHost::changeEvent(QEvent *event) {
  QWidget::changeEvent(event);
  if (event && event->type() == QEvent::ApplicationPaletteChange) applyTheme();
}
void DockHost::notifyViewCloseRequested(const QString &id) { emit viewCloseRequested(id); }
void DockHost::notifyViewClosed(const QString &id) { emit viewClosed(id); }
void DockHost::notifyViewVisibilityChanged(const QString &id, bool visible) { emit viewVisibilityChanged(id, visible); }
void DockHost::notifyViewFloatingChanged(const QString &id, bool floating) { emit viewFloatingChanged(id, floating); }
void DockHost::notifyGroupMaximizedChanged(bool maximized, const QString &viewId) { emit groupMaximizedChanged(maximized, viewId); }
void DockHost::notifyViewAboutToReparent(const QString &id, bool toFloating) { emit viewAboutToReparent(id, toFloating); }
void DockHost::notifyViewReparented(const QString &id, bool isFloating) { emit viewReparented(id, isFloating); }
void DockHost::notifyTabContextMenuRequested(const QString &id, const QPoint &globalPos) { emit tabContextMenuRequested(id, globalPos); }
} // namespace paleo::docking

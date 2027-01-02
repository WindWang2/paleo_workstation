// 层：视图
#include "workspacedockdocuments.h"

#include "paleodockwidget.h"
#include "ui/host/activeviewtracker.h"
#include "ui/host/ipaleoview.h"

#include <QAction>
#include <QDockWidget>
#include <QMenu>
#include <QStackedWidget>
#include <QTabBar>
#include <QTimer>
#include <QVariantMap>

namespace {
void showDockNative(QDockWidget *dock, bool visible)
{
  if (auto *managed = qobject_cast<PaleoDockWidget *>(dock))
    managed->setProgrammaticVisible(visible);
  else
    dock->setVisible(visible);
}
} // namespace

void WorkspaceDockDocuments::setNativeDockMode(bool enabled)
{
  if (m_nativeDockMode == enabled) return;
  m_nativeDockMode = enabled;
  if (m_nativeDockMode) {
    removeTabDragHandler();
    if (m_tabs) m_tabs->setVisible(false);
  } else {
    if (m_tabs) m_tabs->setVisible(true);
    if (m_dockHost) installTabDragHandler();
  }
}

void WorkspaceDockDocuments::removeTabDragHandler()
{
  if (!m_tabDragFilter) return;
  if (m_tabs) m_tabs->removeEventFilter(m_tabDragFilter);
  m_tabDragFilter->deleteLater();
  m_tabDragFilter = nullptr;
}

void WorkspaceDockDocuments::setActiveViewTracker(paleo::workspace::ActiveViewTracker *tracker)
{
  if (m_activeViewTracker == tracker) return;
  if (m_activeViewTracker) disconnect(m_activeViewTracker, nullptr, this, nullptr);
  m_activeViewTracker = tracker;
  if (!m_activeViewTracker) return;
  connect(m_activeViewTracker, &paleo::workspace::ActiveViewTracker::activeViewChanged, this,
          [this](const QString &viewId, paleo::workspace::IPaleoView *, const QString &) {
            if (!m_nativeDockMode || !m_dockHost || viewId.isEmpty() || !m_dockHost->hasView(viewId))
              return;
            if (m_nativeFocusedViewId == viewId) return;
            m_nativeFocusedViewId = viewId;
            if (!m_routing) {
              emit currentChanged(m_documents.contains(viewId) ? viewId : QString());
              emit openViewsChanged();
            }
          });
  if (m_dockHost) {
    for (const QString &id : m_dockHost->viewIds()) {
      if (QWidget *w = m_dockHost->viewContent(id)) registerInActiveTracker(id, w);
    }
    const QString fid = effectiveNativeFocusedId();
    if (!fid.isEmpty() && m_activeViewTracker->contains(fid))
      m_activeViewTracker->setActiveView(fid);
  }
}

paleo::workspace::ActiveViewTracker *WorkspaceDockDocuments::activeViewTracker() const
{
  return m_activeViewTracker.data();
}

void WorkspaceDockDocuments::registerInActiveTracker(const QString &id, QWidget *content)
{
  if (!m_activeViewTracker || id.isEmpty() || !content) return;
  auto *ipView = dynamic_cast<paleo::workspace::IPaleoView *>(content);
  QObject *guard = (ipView && !dynamic_cast<QObject *>(ipView)) ? static_cast<QObject *>(content) : nullptr;
  m_activeViewTracker->registerView(id, ipView, content, guard);
}

void WorkspaceDockDocuments::unregisterFromActiveTracker(const QString &id)
{
  if (m_activeViewTracker && !id.isEmpty()) m_activeViewTracker->unregisterView(id);
}

QString WorkspaceDockDocuments::decoratedDocumentTitle(const QString &name, QString *outToolTip) const
{
  const auto it = m_documents.constFind(name);
  if (it == m_documents.cend()) return name;
  const QString base = it->baseTitle.isEmpty() ? name : it->baseTitle;
  QString text = base;
  QString tip = base;
  if (it->dirty) { text.prepend(QStringLiteral("● ")); tip.append(QLatin1Char('\n') + tr("有未保存修改")); }
  if (it->readOnly) { text.append(tr(" [只读]")); tip.append(QLatin1Char('\n') + tr("当前文档为只读状态")); }
  if (outToolTip) *outToolTip = tip;
  return text;
}

QString WorkspaceDockDocuments::effectiveNativeFocusedId() const
{
  if (!m_dockHost) return {};
  // 优先采用本类记录的焦点：ActiveViewTracker 驱动的切换（鼠标按下阶段、编程式激活）
  // 往往早于 ADS focusedDockWidget() 更新，此时宿主焦点仍指向旧视图。
  // 所有激活入口与 focusedViewChanged 都会同步 m_nativeFocusedViewId，不会形成双向重入。
  if (!m_nativeFocusedViewId.isEmpty() && m_dockHost->hasView(m_nativeFocusedViewId))
    return m_nativeFocusedViewId;
  const QString hostFocus = m_dockHost->focusedViewId();
  if (!hostFocus.isEmpty() && m_dockHost->hasView(hostFocus)) return hostFocus;
  const QStringList ids = m_dockHost->viewIds();
  return ids.isEmpty() ? QString() : ids.first();
}

bool WorkspaceDockDocuments::registerSurfaceWidget(const QString &surface, QWidget *widget,
                                                   const QString &title, bool closable, bool openNow)
{
  if (surface.isEmpty() || !widget) return false;
  SurfaceEntry entry;
  entry.surface = surface;
  entry.viewId = QStringLiteral("surface:") + surface;
  entry.content = widget;
  entry.title = title.isEmpty() ? surface : title;
  entry.toolTip = entry.title;
  entry.defaultTitle = entry.title;
  entry.defaultToolTip = entry.toolTip;
  entry.pageId = surface;
  entry.closable = closable;
  if (m_stack && m_stack->indexOf(widget) >= 0) m_stack->removeWidget(widget);
  m_surfaces.insert(surface, entry);
  if (openNow && m_nativeDockMode && m_dockHost)
    return ensureSurfaceInDockHost(surface, entry.pageId, entry.title);
  return true;
}

void WorkspaceDockDocuments::updateSurfaceCaption(const QString &surface, const QString &title,
                                                  const QString &toolTip)
{
  auto it = m_surfaces.find(surface);
  if (it == m_surfaces.end()) return;
  if (!title.isEmpty()) it->title = title;
  it->toolTip = toolTip.isEmpty() ? it->title : toolTip;
  if (m_nativeDockMode && m_dockHost && m_dockHost->hasView(it->viewId)) {
    m_dockHost->setViewTitle(it->viewId, it->title, it->toolTip);
    emit openViewsChanged();
  }
}

bool WorkspaceDockDocuments::ensureSurfaceInDockHost(const QString &surface, const QString &pageId,
                                                     const QString &title)
{
  if (!m_dockHost) return false;
  auto it = m_surfaces.find(surface);
  if (it == m_surfaces.end() || !it->content) return false;
  if (!pageId.isEmpty()) it->pageId = pageId;
  if (!title.isEmpty() && it->title.isEmpty()) it->title = title;
  const QString effectiveTitle = it->title.isEmpty() ? (title.isEmpty() ? surface : title) : it->title;
  if (!m_dockHost->hasView(it->viewId)) {
    it->content->setParent(nullptr);
    it->content->show();
    if (!m_dockHost->addView(it->viewId, effectiveTitle, it->content, {},
                             it->closable, false, true, true))
      return false;
    registerInActiveTracker(it->viewId, it->content);
  }
  return true;
}

void WorkspaceDockDocuments::removeSurfaceFromDockHost(const QString &viewId)
{
  if (!m_dockHost || !viewId.startsWith(QLatin1String("surface:"))) return;
  const QString surface = viewId.mid(8);
  const auto it = m_surfaces.constFind(surface);
  if (it == m_surfaces.cend() || !it->closable) return;
  QWidget *taken = nullptr;
  if (m_dockHost->hasView(viewId)) m_dockHost->removeView(viewId, &taken);
  rehomeClosedSurface(taken);
  unregisterFromActiveTracker(viewId);
  if (m_nativeFocusedViewId == viewId) m_nativeFocusedViewId = m_dockHost->focusedViewId();
  if (m_dockHost->viewIds().isEmpty()) {
    emit currentChanged(QString());
    emit openViewsChanged();
    if (m_host.showStartup) m_host.showStartup();
    return;
  }
  const QString nextId = effectiveNativeFocusedId();
  m_nativeFocusedViewId = nextId;
  if (m_activeViewTracker && m_activeViewTracker->contains(nextId))
    m_activeViewTracker->setActiveView(nextId);
  emit currentChanged(m_documents.contains(nextId) ? nextId : QString());
  emit openViewsChanged();
}

void WorkspaceDockDocuments::handleNativeFocusedViewChanged(const QString &id)
{
  if (id.isEmpty() || !m_dockHost || !m_dockHost->hasView(id)) return;
  m_nativeFocusedViewId = id;
  if (m_activeViewTracker && m_activeViewTracker->contains(id))
    m_activeViewTracker->setActiveView(id);
  if (!m_routing) {
    emit currentChanged(m_documents.contains(id) ? id : QString());
    emit openViewsChanged();
  }
}

void WorkspaceDockDocuments::handleNativeViewCloseRequested(const QString &id)
{
  if (m_documents.contains(id)) {
    nativeCloseDocument(id, false, true);
    return;
  }
  if (id.startsWith(QLatin1String("surface:")))
    removeSurfaceFromDockHost(id);
}

void WorkspaceDockDocuments::rehomeClosedSurface(QWidget *taken)
{
  if (!taken) return;
  // 常驻面移出 DockHost 后必须回到 PaleoMainWindow 对象树（隐藏的 m_stack），
  // 否则成为无父顶级控件：退出时泄漏 QGIS 资源，findChild("canvasPane") 也会失效。
  if (m_stack) taken->setParent(m_stack);
  else taken->setParent(nullptr);
  taken->hide();
}

void WorkspaceDockDocuments::handleNativeViewClosed(const QString &id)
{
  // DockHost::viewClosed 源自 ads::CDockWidget::closed，不仅用户关闭会触发，
  // toggleMaximizeGroup / restoreLayout 通过 toggleView(false) 临时隐藏视图时同样会触发。
  // 用户主动关闭已由 CustomCloseHandling → viewCloseRequested → handleNativeViewCloseRequested
  // 闭环（含 mayClose 否决），因此这里绝不销毁文档或把视图移出 DockHost，只刷新列表状态。
  if (!m_dockHost || id.isEmpty() || !m_dockHost->hasView(id)) return;
  if (!m_documents.contains(id) && !id.startsWith(QLatin1String("surface:"))) return;
  emit openViewsChanged();
}

void WorkspaceDockDocuments::handleNativeTabContextMenu(const QString &id, const QPoint &globalPos)
{
  if (!m_dockHost || id.isEmpty()) return;
  if (m_documents.contains(id)) emit documentContextMenuRequested(id, globalPos);
  QMenu *menu = m_dockHost->buildTabContextMenu(id, m_dockHost);
  if (!menu) return;
  if (m_tabMenuExtender && m_documents.contains(id)) {
    menu->addSeparator();
    m_tabMenuExtender(id, menu);
  }
  menu->setAttribute(Qt::WA_DeleteOnClose);
  menu->popup(globalPos);
}

bool WorkspaceDockDocuments::nativeAdoptDocument(const QString &name, QWidget *content,
                                                 const QString &title, bool owned)
{
  const QVariant rememberedOwned = content->property("paleo.documentOwned");
  if (rememberedOwned.isValid()) {
    owned = rememberedOwned.toBool();
    content->setProperty("paleo.documentOwned", QVariant());
  }
  if (m_documents.contains(name)) {
    if (m_documents.value(name).content == content) {
      m_dockHost->activateView(name);
      m_nativeFocusedViewId = name;
      if (m_activeViewTracker && m_activeViewTracker->contains(name))
        m_activeViewTracker->setActiveView(name);
      emit currentChanged(name);
      emit openViewsChanged();
      return true;
    }
    nativeCloseDocument(name, false, false);
    if (m_documents.contains(name)) return false;
  }
  nextGeneration(content);
  Document document;
  document.content = content;
  document.homeParent = (!owned && content->parentWidget() != m_dockHost) ? content->parentWidget() : nullptr;
  document.lastFocus = content->focusWidget();
  document.owned = owned;
  document.baseTitle = title.isEmpty() ? name : title;
  document.inDockHost = true;
  m_documents.insert(name, document);
  content->setWindowTitle(document.baseTitle);
  if (m_stack && m_stack->indexOf(content) >= 0) m_stack->removeWidget(content);
  content->setParent(nullptr);
  content->show();
  QString tip;
  const QString decTitle = decoratedDocumentTitle(name, &tip);
  if (!m_dockHost->addView(name, decTitle, content, {}, true, false, true, true)) {
    m_documents.remove(name);
    return false;
  }
  if (!tip.isEmpty() && tip != decTitle) m_dockHost->setViewTitle(name, decTitle, tip);
  registerInActiveTracker(name, content);
  m_dockHost->activateView(name);
  m_nativeFocusedViewId = name;
  if (m_activeViewTracker && m_activeViewTracker->contains(name))
    m_activeViewTracker->setActiveView(name);
  emit currentChanged(name);
  emit openViewsChanged();
  return true;
}

void WorkspaceDockDocuments::nativePromoteDock(QDockWidget *dock)
{
  const QString name = dock->objectName();
  if (m_documents.contains(name)) {
    m_dockHost->activateView(name);
    m_nativeFocusedViewId = name;
    if (m_activeViewTracker && m_activeViewTracker->contains(name))
      m_activeViewTracker->setActiveView(name);
    emit currentChanged(name);
    emit openViewsChanged();
    return;
  }
  QWidget *content = dock->widget();
  if (!content) return;
  nextGeneration(content);
  Document document;
  document.dock = dock;
  document.content = content;
  document.lastFocus = content->focusWidget();
  document.wasShown = !dock->isHidden();
  document.baseTitle = dock->windowTitle().isEmpty() ? name : dock->windowTitle();
  document.inDockHost = true;
  dock->setProperty("workspaceCentralDocument", true);
  showDockNative(dock, false);
  document.requestedDock = connect(dock->toggleViewAction(), &QAction::triggered, this,
                                   [this, dock, name](bool shown) {
    if (!shown || !m_documents.contains(name)) return;
    nativeCloseDocument(name, false, false);
    showDockNative(dock, true);
    dock->raise();
  });
  document.visibility = connect(dock, &QDockWidget::visibilityChanged, this, [this, name](bool shown) {
    if (shown) QTimer::singleShot(0, this, [this, name] {
      const auto doc = m_documents.value(name);
      if (doc.dock && !doc.dock->isHidden()) showDockNative(doc.dock, false);
    });
  });
  m_documents.insert(name, document);
  content->setParent(nullptr);
  content->show();
  if (!m_dockHost->addView(name, document.baseTitle, content, {}, true, false, true, true)) {
    disconnect(document.requestedDock);
    disconnect(document.visibility);
    m_documents.remove(name);
    dock->setWidget(content);
    return;
  }
  registerInActiveTracker(name, content);
  m_dockHost->activateView(name);
  m_nativeFocusedViewId = name;
  if (m_activeViewTracker && m_activeViewTracker->contains(name))
    m_activeViewTracker->setActiveView(name);
  emit currentChanged(name);
  emit openViewsChanged();
}

bool WorkspaceDockDocuments::nativeOpenDocument(const QString &name)
{
  if (m_documents.contains(name) && m_dockHost->hasView(name)) {
    m_dockHost->activateView(name);
    m_nativeFocusedViewId = name;
    if (m_activeViewTracker && m_activeViewTracker->contains(name))
      m_activeViewTracker->setActiveView(name);
    emit currentChanged(name);
    emit openViewsChanged();
    return true;
  }
  const auto factory = m_factories.constFind(name);
  if (factory == m_factories.cend()) {
    if (QDockWidget *dock = m_registeredDocks.value(name).data()) {
      nativePromoteDock(dock);
      return isDocumentOpen(name);
    }
    if (m_host.openDocument && m_host.openDocument(name) && isDocumentOpen(name)) return true;
    emit openFailed(name);
    return false;
  }
  QWidget *content = factory.value()();
  if (!content) { emit openFailed(name); return false; }
  const QString title = content->windowTitle().isEmpty() ? name : content->windowTitle();
  return nativeAdoptDocument(name, content, title, true);
}

void WorkspaceDockDocuments::nativeShowSurface(const QString &surface, const QString &pageId,
                                               const QString &title, const QString &mapTitle,
                                               bool projectOpen)
{
  if (projectOpen && surface != QLatin1String("compose"))
    ensureSurfaceInDockHost(QStringLiteral("compose"), QStringLiteral("compose"), mapTitle);
  if (ensureSurfaceInDockHost(surface, pageId, title)) {
    const QString viewId = QStringLiteral("surface:") + surface;
    m_dockHost->activateView(viewId);
    m_nativeFocusedViewId = viewId;
    if (m_activeViewTracker && m_activeViewTracker->contains(viewId))
      m_activeViewTracker->setActiveView(viewId);
  }
  if (!m_routing) emit currentChanged(QString());
  emit openViewsChanged();
}

bool WorkspaceDockDocuments::nativeCloseDocument(const QString &name, bool askHost,
                                                 bool restoreVisibility)
{
  if (!m_documents.contains(name)) return false;
  const QPointer<QWidget> original = m_documents.value(name).content;
  if (askHost && m_host.mayClose && !m_host.mayClose(name)) return false;
  if (!m_documents.contains(name) || m_documents.value(name).content != original) return false;
  Document document = m_documents.take(name);
  disconnect(document.requestedDock);
  disconnect(document.visibility);
  QWidget *taken = nullptr;
  if (m_dockHost->hasView(name)) m_dockHost->removeView(name, &taken);
  if (taken) document.content = taken;
  unregisterFromActiveTracker(name);
  if (!document.dock) {
    if (document.content) {
      if (document.owned) { document.content->setParent(nullptr); document.content->deleteLater(); }
      else if (document.homeParent) { document.content->setParent(document.homeParent.data()); document.content->hide(); }
      else rehomeClosedSurface(document.content);
    }
  } else {
    document.dock->setProperty("workspaceCentralDocument", false);
    if (document.content) { document.dock->setWidget(document.content); document.content->show(); }
    if (restoreVisibility && document.wasShown) showDockNative(document.dock, true);
  }
  emit documentClosed(name);
  if (m_dockHost->viewIds().isEmpty()) {
    m_nativeFocusedViewId.clear();
    emit currentChanged(QString());
    emit openViewsChanged();
    if (m_host.showStartup) m_host.showStartup();
    return true;
  }
  const QString nextId = effectiveNativeFocusedId();
  m_nativeFocusedViewId = nextId;
  if (m_activeViewTracker && m_activeViewTracker->contains(nextId))
    m_activeViewTracker->setActiveView(nextId);
  emit currentChanged(m_documents.contains(nextId) ? nextId : QString());
  emit openViewsChanged();
  return true;
}

void WorkspaceDockDocuments::nativeCloseAll()
{
  const QStringList docNames = m_documents.keys();
  for (const QString &name : docNames) {
    Document doc = m_documents.take(name);
    disconnect(doc.requestedDock);
    disconnect(doc.visibility);
    QWidget *taken = nullptr;
    if (m_dockHost->hasView(name)) m_dockHost->removeView(name, &taken);
    if (taken) doc.content = taken;
    unregisterFromActiveTracker(name);
    if (!doc.dock) {
      if (doc.content) {
        if (doc.owned) { doc.content->setParent(nullptr); doc.content->deleteLater(); }
        else if (doc.homeParent) { doc.content->setParent(doc.homeParent.data()); doc.content->hide(); }
        else rehomeClosedSurface(doc.content);
      }
    } else {
      doc.dock->setProperty("workspaceCentralDocument", false);
      if (doc.content) { doc.dock->setWidget(doc.content); doc.content->show(); }
    }
    emit documentClosed(name);
  }
  for (auto it = m_surfaces.begin(); it != m_surfaces.end(); ++it) {
    if (m_dockHost->hasView(it->viewId)) {
      QWidget *taken = nullptr;
      m_dockHost->removeView(it->viewId, &taken);
      rehomeClosedSurface(taken);
    }
    unregisterFromActiveTracker(it->viewId);
    // 重置动态标题缓存，避免切换工程后沿用上一工程的常驻面标题。
    it->title = it->defaultTitle;
    it->toolTip = it->defaultToolTip;
  }
  if (m_tabs) {
    auto captions = m_tabs->property("workspaceDocumentCaptions").toMap();
    for (auto it = m_surfaces.cbegin(); it != m_surfaces.cend(); ++it) captions.remove(it.key());
    m_tabs->setProperty("workspaceDocumentCaptions", captions);
  }
  m_nativeFocusedViewId.clear();
  emit currentChanged(QString());
  emit openViewsChanged();
}

bool WorkspaceDockDocuments::closeView(const QString &viewId, bool askHost)
{
  if (viewId.isEmpty()) return false;
  if (viewId.startsWith(QLatin1String("surface:"))) {
    if (!m_nativeDockMode || !m_dockHost || !m_dockHost->hasView(viewId)) return false;
    const auto it = m_surfaces.constFind(viewId.mid(8));
    if (it == m_surfaces.cend() || !it->closable) return false;
    removeSurfaceFromDockHost(viewId);
    return !m_dockHost->hasView(viewId);
  }
  return closeDocument(viewId, askHost);
}

bool WorkspaceDockDocuments::nativeDetachDocument(const QString &name, QWidget **outContent,
                                                  QString *outTitle)
{
  const auto it = m_documents.constFind(name);
  if (it == m_documents.cend() || it->dock || !it->content) return false;
  Document doc = m_documents.take(name);
  const QString title = doc.baseTitle.isEmpty() ? name : doc.baseTitle;
  QWidget *detached = doc.content.data();
  detached->setProperty("paleo.documentOwned", doc.owned);
  disconnect(doc.requestedDock);
  disconnect(doc.visibility);
  QWidget *taken = nullptr;
  if (m_dockHost->hasView(name)) m_dockHost->removeView(name, &taken);
  if (taken) detached = taken;
  unregisterFromActiveTracker(name);
  detached->setParent(nullptr);
  if (outContent) *outContent = detached;
  if (outTitle) *outTitle = title;
  m_nativeFocusedViewId = effectiveNativeFocusedId();
  if (m_activeViewTracker && m_activeViewTracker->contains(m_nativeFocusedViewId))
    m_activeViewTracker->setActiveView(m_nativeFocusedViewId);
  emit currentChanged(currentDocumentId());
  emit openViewsChanged();
  return true;
}

bool WorkspaceDockDocuments::splitView(const QString &viewId, paleo::docking::DockSide side,
                                       const QString &referenceId)
{
  if (!m_dockHost || viewId.isEmpty()) return false;
  if (!m_nativeDockMode) return splitDocument(viewId, side);
  if (!m_dockHost->hasView(viewId)) return false;
  QString refId = referenceId;
  if (refId.isEmpty() || refId == viewId || !m_dockHost->hasView(refId)) {
    refId.clear();
    if (viewId != QLatin1String("surface:compose") &&
        m_dockHost->hasView(QStringLiteral("surface:compose"))) {
      refId = QStringLiteral("surface:compose");
    } else {
      for (const QString &id : m_dockHost->viewIds()) {
        if (id != viewId) { refId = id; break; }
      }
    }
  }
  if (refId.isEmpty()) return false;
  const bool ok = m_dockHost->splitView(viewId, refId, side);
  if (ok && side != paleo::docking::DockSide::Center)
    (void)m_dockHost->setSplitRatio(refId, viewId, 0.5);
  if (ok) emit openViewsChanged();
  return ok;
}

bool WorkspaceDockDocuments::floatView(const QString &viewId, const QRect &globalGeometry)
{
  if (!m_dockHost || viewId.isEmpty()) return false;
  if (!m_nativeDockMode) return floatDocument(viewId, globalGeometry);
  if (!m_dockHost->hasView(viewId)) return false;
  if (QWidget *content = m_dockHost->viewContent(viewId)) {
    const QVariant allowFloat = content->property("workspaceAllowFloatingPromotion");
    if (allowFloat.isValid() && !allowFloat.toBool()) return false;
  }
  const bool ok = m_dockHost->floatView(viewId, globalGeometry);
  if (ok) emit openViewsChanged();
  return ok;
}

QString WorkspaceDockDocuments::activeViewId() const
{
  if (m_nativeDockMode && m_dockHost) return effectiveNativeFocusedId();
  const QString doc = currentDocumentId();
  if (!doc.isEmpty()) return doc;
  const QString surf = currentSurface();
  return surf.isEmpty() ? QString() : QStringLiteral("surface:") + surf;
}

void WorkspaceDockDocuments::cycleOpenView(int step)
{
  if (m_nativeDockMode && m_dockHost) {
    // 只循环当前打开的视图：组最大化期间被 toggleView(false) 临时隐藏的视图
    // 不能借 Ctrl+Tab 重新打开（会破坏最大化布局），顺序取标签/区域视觉序。
    const QStringList ids = m_dockHost->openedViewIds();
    if (ids.isEmpty()) return;
    const int cur = qMax(0, ids.indexOf(effectiveNativeFocusedId()));
    const int next = (cur + step + ids.size()) % ids.size();
    const QString target = ids.at(next);
    if (m_dockHost->activateView(target)) {
      m_nativeFocusedViewId = target;
      if (m_activeViewTracker && m_activeViewTracker->contains(target))
        m_activeViewTracker->setActiveView(target);
      emit currentChanged(m_documents.contains(target) ? target : QString());
      emit openViewsChanged();
    }
    return;
  }
  if (!m_tabs || m_tabs->count() == 0) return;
  const int n = m_tabs->count();
  m_tabs->setCurrentIndex((m_tabs->currentIndex() + step + n) % n);
}

QVector<WorkspaceDockDocuments::OpenViewEntry> WorkspaceDockDocuments::nativeOpenViews() const
{
  QVector<OpenViewEntry> out;
  if (!m_dockHost) return out;
  const QString focused = effectiveNativeFocusedId();
  const QStringList ids = m_dockHost->viewIds();
  out.reserve(ids.size());
  for (const QString &id : ids) {
    OpenViewEntry entry;
    const auto st = m_dockHost->viewState(id);
    entry.active = (id == focused);
    entry.floating = st.floating;
    if (id.startsWith(QLatin1String("surface:"))) {
      entry.surface = id.mid(8);
      const auto sit = m_surfaces.constFind(entry.surface);
      entry.title = sit != m_surfaces.cend() ? sit->title : entry.surface;
      entry.closable = sit != m_surfaces.cend() ? sit->closable : (entry.surface != QLatin1String("compose"));
      entry.content = sit != m_surfaces.cend() ? sit->content.data() : m_dockHost->viewContent(id);
      if (entry.surface == QLatin1String("compose"))
        entry.viewTypeId = QStringLiteral("paleo.view.map2d");
    } else if (const auto dit = m_documents.constFind(id); dit != m_documents.cend()) {
      entry.id = id;
      entry.title = dit->baseTitle.isEmpty() ? id : dit->baseTitle;
      entry.viewTypeId = dit->viewTypeId;
      entry.dirty = dit->dirty;
      entry.readOnly = dit->readOnly;
      entry.closable = true;
      entry.content = dit->content.data();
    } else {
      entry.id = id;
      entry.title = id;
      entry.closable = true;
      entry.content = m_dockHost->viewContent(id);
    }
    out.append(std::move(entry));
  }
  return out;
}

bool WorkspaceDockDocuments::nativeActivateOpenView(const QString &id, const QString &surface)
{
  if (!m_dockHost) return false;
  if (!id.isEmpty()) {
    if (!m_dockHost->hasView(id)) return false;
    const bool ok = m_dockHost->activateView(id);
    if (ok) {
      m_nativeFocusedViewId = id;
      if (m_activeViewTracker && m_activeViewTracker->contains(id))
        m_activeViewTracker->setActiveView(id);
      emit currentChanged(m_documents.contains(id) ? id : QString());
      emit openViewsChanged();
    }
    return ok;
  }
  if (!surface.isEmpty()) {
    if (!ensureSurfaceInDockHost(surface)) return false;
    const QString viewId = QStringLiteral("surface:") + surface;
    const bool ok = m_dockHost->activateView(viewId);
    if (ok) {
      m_nativeFocusedViewId = viewId;
      if (m_activeViewTracker && m_activeViewTracker->contains(viewId))
        m_activeViewTracker->setActiveView(viewId);
      emit currentChanged(QString());
      emit openViewsChanged();
    }
    return ok;
  }
  return false;
}

QVector<WorkspaceDockDocuments::OpenViewEntry> WorkspaceDockDocuments::openViews() const
{
  if (m_nativeDockMode && m_dockHost) return nativeOpenViews();
  QVector<OpenViewEntry> out;
  if (!m_tabs) return out;
  out.reserve(m_tabs->count());
  for (int index = 0; index < m_tabs->count(); ++index) {
    const QVariantMap data = m_tabs->tabData(index).toMap();
    OpenViewEntry entry;
    entry.surface = data.value(QStringLiteral("surface")).toString();
    entry.id = key(index);
    entry.active = (index == m_tabs->currentIndex());
    if (!entry.id.isEmpty()) {
      const auto it = m_documents.constFind(entry.id);
      if (it != m_documents.cend()) {
        entry.title = it->baseTitle.isEmpty() ? m_tabs->tabText(index) : it->baseTitle;
        entry.viewTypeId = it->viewTypeId;
        entry.dirty = it->dirty;
        entry.readOnly = it->readOnly;
        entry.floating = it->inDockHost && m_dockHost && m_dockHost->viewState(entry.id).floating;
        entry.closable = true;
        entry.content = it->content.data();
      } else {
        entry.title = m_tabs->tabText(index);
        entry.closable = true;
      }
    } else {
      entry.title = m_tabs->tabText(index);
      if (entry.surface == QLatin1String("compose")) {
        entry.viewTypeId = QStringLiteral("paleo.view.map2d");
        entry.closable = false;
      } else if (entry.surface == QLatin1String("data")) {
        entry.closable = true;
      }
    }
    out.append(std::move(entry));
  }
  return out;
}

bool WorkspaceDockDocuments::activateOpenView(const QString &id, const QString &surface)
{
  if (m_nativeDockMode && m_dockHost) return nativeActivateOpenView(id, surface);
  if (!m_tabs) return false;
  if (!id.isEmpty()) {
    const int idx = indexOf(id);
    return idx >= 0 && selectAndActivate(idx);
  }
  if (!surface.isEmpty()) {
    for (int index = 0; index < m_tabs->count(); ++index) {
      if (m_tabs->tabData(index).toMap().value(QStringLiteral("surface")).toString() == surface)
        return selectAndActivate(index);
    }
  }
  return false;
}

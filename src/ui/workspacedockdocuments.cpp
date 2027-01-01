// 层：视图
#include "workspacedockdocuments.h"

#include "paleodockwidget.h"
#include "ui/docking/shellwidgetregistry.h"
#include "workspacedocumentcaptions.h"
#include <QAction>
#include <QApplication>
#include <QCoreApplication>
#include <QDockWidget>
#include <QScrollArea>
#include <QScopedValueRollback>
#include <QSet>
#include <QSignalBlocker>
#include <QStackedWidget>
#include <QTabBar>
#include <QTimer>
#include <QVariantMap>

#include <algorithm>

namespace {
void showDock(QDockWidget *dock, bool visible)
{
  if (auto *managed = qobject_cast<PaleoDockWidget *>(dock))
    managed->setProgrammaticVisible(visible);
  else
    dock->setVisible(visible);
}

QVector<QPointer<WorkspaceDockDocuments>> &liveDocuments()
{
  static QVector<QPointer<WorkspaceDockDocuments>> instances;
  return instances;
}

WorkspaceDockDocuments *findOwningDocuments(const QWidget *widget)
{
  auto &instances = liveDocuments();
  instances.erase(std::remove_if(instances.begin(), instances.end(),
                                 [](const QPointer<WorkspaceDockDocuments> &p) {
                                   return p.isNull();
                                 }),
                  instances.end());
  for (const auto &ptr : std::as_const(instances)) {
    WorkspaceDockDocuments *docs = ptr.data();
    if (docs && docs->dockHost() && docs->dockHost()->ownsWidget(widget))
      return docs;
  }
  if (auto *reg = paleo::docking::ShellWidgetRegistry::forWindow(widget)) {
    if (auto *docs = reg->findObjectAs<WorkspaceDockDocuments>(
            QStringLiteral("workspaceDockDocuments")))
      return docs;
  }
  for (const auto &ptr : std::as_const(instances)) {
    if (ptr && ptr->parent() && ptr->parent()->isWidgetType()) {
      auto *owner = static_cast<QWidget *>(ptr->parent());
      if (owner->window() == widget->window())
        return ptr.data();
    }
  }
  return nullptr;
}
}


void refreshWorkspaceDocumentCaptions(QTabBar *tabs)
{
  if (!tabs) return;
  const auto captions = tabs->property("workspaceDocumentCaptions").toMap();
  const auto metrics = tabs->fontMetrics();
  const int limit = metrics.horizontalAdvance(QString(18, QChar(0x4e00)));
  for (int index = 0; index < tabs->count(); ++index) {
    const auto surface = tabs->tabData(index).toMap().value(QStringLiteral("surface")).toString();
    if (surface != QLatin1String("data") && surface != QLatin1String("compose")) continue;
    const auto caption = captions.value(surface).toStringList();
    const QString fallback = surface == QLatin1String("data")
        ? QCoreApplication::translate("PaleoMainWindow", "数据可视化") : QCoreApplication::translate("PaleoMainWindow", "QGIS 视图");
    const QString title = caption.value(0).isEmpty() ? fallback : caption.first();
    tabs->setTabText(index, metrics.elidedText(title, Qt::ElideMiddle, limit));
    tabs->setTabToolTip(index, caption.value(1).isEmpty() ? title : title + QLatin1Char('\n') + caption.at(1));
    tabs->setAccessibleTabName(index, title);
  }
}

void setWorkspaceDocumentCaption(QTabBar *tabs, const QString &surface,
                                 const QString &title, const QString &detail)
{
  if (!tabs) return;
  auto captions = tabs->property("workspaceDocumentCaptions").toMap();
  const QStringList caption{title, detail};
  if (captions.value(surface).toStringList() == caption) return;
  captions.insert(surface, caption);
  tabs->setProperty("workspaceDocumentCaptions", captions);
  refreshWorkspaceDocumentCaptions(tabs);
  if (auto *docs = findOwningDocuments(tabs); docs && docs->isNativeDockMode())
    docs->updateSurfaceCaption(surface, title, detail.isEmpty() ? title : title + QLatin1Char('\n') + detail);
}

WorkspaceDockDocuments::WorkspaceDockDocuments(QTabBar *tabs, QStackedWidget *stack, const Host &host)
    : QObject(tabs), m_tabs(tabs), m_stack(stack), m_host(host)
{
  setObjectName(QStringLiteral("workspaceDockDocuments"));
  liveDocuments().append(this);
  if (auto *reg = paleo::docking::ShellWidgetRegistry::forWindow(tabs))
    reg->registerObject(QStringLiteral("workspaceDockDocuments"), this);
  connect(qApp, &QApplication::focusChanged, this, [this](QWidget *, QWidget *now) {
    auto doc = m_documents.find(m_nativeDockMode ? currentDocumentId() : key(m_tabs->currentIndex()));
    if (doc != m_documents.end() && now && doc->content &&
        (doc->content == now || doc->content->isAncestorOf(now)))
      doc->lastFocus = now;
  });
  connect(m_tabs, &QTabBar::tabCloseRequested, this, &WorkspaceDockDocuments::onCloseRequested);
  connect(m_tabs, &QTabBar::currentChanged, this, &WorkspaceDockDocuments::onCurrentChanged);
  m_tabs->setContextMenuPolicy(Qt::CustomContextMenu);
  connect(m_tabs, &QWidget::customContextMenuRequested, this, [this](const QPoint &point) {
    const int index = m_tabs->tabAt(point);
    const QString id = key(index);
    const QPoint globalPos = m_tabs->mapToGlobal(point);
    if (!id.isEmpty()) emit documentContextMenuRequested(id, globalPos);
    if (m_dockHost && index >= 0) showTabContextMenu(id, globalPos);
  });
  // 重点击当前标签不触发 currentChanged：画面被别处拨走（如 requestShowOnMainCanvas）时跟回标签。
  connect(m_tabs, &QTabBar::tabBarClicked, this, [this](int index) {
    selectAndActivate(index);
    const QString id = key(index);
    if (!id.isEmpty()) emit documentUserActivated(id);
  });
}

WorkspaceDockDocuments::~WorkspaceDockDocuments()
{
  if (auto *reg = paleo::docking::ShellWidgetRegistry::forWindow(m_tabs))
    reg->unregisterObject(QStringLiteral("workspaceDockDocuments"));
  liveDocuments().removeAll(QPointer<WorkspaceDockDocuments>(this));
}

void WorkspaceDockDocuments::pruneGenerations()
{
  for (auto it = m_generations.begin(); it != m_generations.end();) {
    if (it->first.isNull())
      it = m_generations.erase(it);
    else
      ++it;
  }
}

quint64 WorkspaceDockDocuments::nextGeneration(QWidget *content)
{
  if (!content)
    return 0;
  pruneGenerations();
  const quint64 generation = m_nextDocumentGeneration++;
  m_generations.erase(std::remove_if(m_generations.begin(), m_generations.end(),
                                     [content](const auto &entry) {
                                       return entry.first.data() == content;
                                     }),
                      m_generations.end());
  m_generations.append({content, generation});
  return generation;
}

WorkspaceDockDocuments::DocumentState WorkspaceDockDocuments::stateFor(const QWidget *widget)
{
  if (!widget)
    return {};
  WorkspaceDockDocuments *documents = findOwningDocuments(widget);
  if (!documents) {
    // Also check live instances directly in case widget is hosted in m_stack with a separate window.
    for (const auto &ptr : std::as_const(liveDocuments())) {
      if (!ptr)
        continue;
      for (auto it = ptr->m_documents.cbegin(); it != ptr->m_documents.cend(); ++it) {
        const QWidget *c = it->content.data();
        if (c && (c == widget || c->isAncestorOf(widget))) {
          documents = ptr.data();
          break;
        }
      }
      if (documents)
        break;
    }
  }
  if (!documents)
    return {false, widget->isVisible(), 0};
  documents->pruneGenerations();
  for (auto it = documents->m_documents.cbegin(); it != documents->m_documents.cend(); ++it) {
    const QWidget *content = it.value().content.data();
    if (!content || (content != widget && !content->isAncestorOf(widget)))
      continue;
    const int index = documents->m_nativeDockMode ? -1 : documents->indexOf(it.key());
    const bool open = documents->m_nativeDockMode
        ? (documents->m_dockHost && documents->m_dockHost->hasView(it.key()))
        : (index >= 0);
    bool visible = false;
    if (open && it.value().inDockHost && documents->m_dockHost) {
      const auto st = documents->m_dockHost->viewState(it.key());
      visible = st.open && st.visible && content->isVisible() && widget->isVisible();
    } else {
      visible = open && documents->m_tabs->currentIndex() == index &&
                documents->m_stack->currentWidget() == content &&
                content->isVisible() && widget->isVisible();
    }
    quint64 generation = 0;
    for (const auto &entry : documents->m_generations) {
      if (entry.first.data() == content) {
        generation = entry.second;
        break;
      }
    }
    return {open, visible, generation};
  }
  for (const auto &entry : documents->m_generations) {
    const QWidget *content = entry.first.data();
    if (content && (content == widget || content->isAncestorOf(widget)))
      return {false, widget->isVisible(), entry.second};
  }
  return {false, widget->isVisible(), 0};
}

QString WorkspaceDockDocuments::key(int index) const
{
  const auto data = m_tabs->tabData(index).toMap();
  const QString dock = data.value(QStringLiteral("dockDocument")).toString();
  return dock.isEmpty() ? data.value(QStringLiteral("document")).toString() : dock;
}

int WorkspaceDockDocuments::indexOf(const QString &name) const
{
  for (int index = 0; index < m_tabs->count(); ++index)
    if (key(index) == name) return index;
  return -1;
}

void WorkspaceDockDocuments::open(QWidget *window, QDockWidget *dock)
{
  if (!dock) return;
  if (auto *documents = paleo::docking::ShellWidgetRegistry::findObjectIn<WorkspaceDockDocuments>(
          window, QStringLiteral("workspaceDockDocuments")))
    documents->openDock(dock);
  else {
    dock->show();
    dock->raise();
  }
}

bool WorkspaceDockDocuments::openDock(QDockWidget *dock)
{
  if (!dock) return false;
  const QVariant floatingPromotion = dock->property("workspaceAllowFloatingPromotion");
  if (dock->isFloating() && floatingPromotion.isValid() && !floatingPromotion.toBool()) {
    dock->show();
    dock->raise();
    return false;
  }
  if (m_nativeDockMode && m_dockHost) { nativePromoteDock(dock); return isDocumentOpen(dock->objectName()); }
  if (count() == 0) {
    dock->show();
    dock->raise();
    return true;
  }
  promote(dock);
  return indexOf(dock->objectName()) >= 0;
}

void WorkspaceDockDocuments::registerDockDocument(QDockWidget *dock)
{
  if (!dock || dock->objectName().isEmpty()) return;
  m_registeredDocks.insert(dock->objectName(), dock);
}

void WorkspaceDockDocuments::registerDocument(const QString &name, std::function<QWidget *()> create)
{
  if (!name.isEmpty() && create) m_factories.insert(name, std::move(create));
}

bool WorkspaceDockDocuments::openDocument(const QString &name)
{
  if (m_nativeDockMode && m_dockHost) return nativeOpenDocument(name);
  int index = indexOf(name);
  if (index >= 0)
    return selectAndActivate(index);
  const auto factory = m_factories.constFind(name);
  if (factory == m_factories.cend()) {
    if (QDockWidget *dock = m_registeredDocks.value(name).data())
      return openDock(dock);
    // 没有登记工厂的标识（预览页按页键）交给宿主开；宿主也开不了才如实失败。
    if (m_host.openDocument && m_host.openDocument(name) && isDocumentOpen(name))
      return true;
    emit openFailed(name);
    return false;
  }
  QWidget *content = factory.value()();
  if (!content) {
    emit openFailed(name);
    return false;
  }
  nextGeneration(content);
  Document document{{}, content, content->focusWidget(), false, {}, {}};
  document.baseTitle = content->windowTitle().isEmpty() ? name : content->windowTitle();
  m_documents.insert(name, document);
  m_stack->addWidget(content);
  {
    const QSignalBlocker block(m_tabs);
    index = m_tabs->addTab(document.baseTitle);
    m_tabs->setTabData(index, QVariantMap{{QStringLiteral("document"), name}});
    refreshTabDecoration(index);
  }
  return selectAndActivate(index);
}

bool WorkspaceDockDocuments::isDocumentOpen(const QString &name) const
{
  return (m_nativeDockMode && m_dockHost)
      ? (m_documents.contains(name) && m_dockHost->hasView(name))
      : (m_documents.contains(name) && indexOf(name) >= 0);
}

QVariantList WorkspaceDockDocuments::saveSession() const
{
  QVariantList session;
  if (m_nativeDockMode && m_dockHost) {
    const QString activeId = currentDocumentId();
    const QStringList names = documentNames();
    QStringList selected;
    if (!activeId.isEmpty() && names.contains(activeId)) selected.append(activeId);
    for (const QString &id : names) if (selected.size() < 8 && !selected.contains(id)) selected.append(id);
    for (const QString &id : names)
      if (selected.contains(id))
        session.append(QVariantMap{{QStringLiteral("id"), id}, {QStringLiteral("active"), id == activeId}});
    return session;
  }
  const int active = m_tabs->currentIndex();
  QList<int> documentIndices;
  for (int index = 0; index < m_tabs->count(); ++index) {
    const auto data = m_tabs->tabData(index).toMap();
    const QString id = data.contains(QStringLiteral("dockDocument"))
                           ? data.value(QStringLiteral("dockDocument")).toString()
                           : data.value(QStringLiteral("document")).toString();
    if (!id.isEmpty()) documentIndices.append(index);
  }
  QList<int> selected;
  if (documentIndices.contains(active)) selected.append(active);
  for (int index : documentIndices) {
    if (selected.size() >= 8) break;
    if (!selected.contains(index)) selected.append(index);
  }
  std::sort(selected.begin(), selected.end());
  for (int index : selected) {
    const auto data = m_tabs->tabData(index).toMap();
    const QString id = data.contains(QStringLiteral("dockDocument"))
                           ? data.value(QStringLiteral("dockDocument")).toString()
                           : data.value(QStringLiteral("document")).toString();
    session.append(QVariantMap{{QStringLiteral("id"), id},
                                {QStringLiteral("active"), index == active}});
  }
  return session;
}

int WorkspaceDockDocuments::restoreSession(const QVariantList &session,
                                            const std::function<void(const QString &id)> &prepare,
                                            const std::function<bool()> &cancel)
{
  if (session.isEmpty()) return 0;
  struct Entry {
    QString id;
    bool active = false;
    int order = 0;
  };
  QList<Entry> valid;
  QSet<QString> seen;
  int order = 0;
  for (const QVariant &value : session) {
    const auto map = value.toMap();
    const QString id = map.value(QStringLiteral("id")).toString();
    if (id.isEmpty() || seen.contains(id)) continue;
    seen.insert(id);
    QDockWidget *dock = paleo::docking::ShellWidgetRegistry::findIn<QDockWidget>(
        m_tabs->window(), id);
    const bool factory = m_factories.contains(id);
    const bool hostCanOpen = m_host.canOpenDocument ? m_host.canOpenDocument(id)
                                                   : (m_host.openDocument != nullptr);
    if (!dock && !factory && !hostCanOpen) continue;
    valid.append({id, map.value(QStringLiteral("active")).toBool(), order++});
  }
  int activeOrder = -1;
  for (int index = 0; index < valid.size(); ++index)
    if (valid.at(index).active) { activeOrder = index; break; }
  QList<int> selected;
  if (activeOrder >= 0) selected.append(activeOrder);
  for (int index = 0; index < valid.size() && selected.size() < 8; ++index)
    if (!selected.contains(index)) selected.append(index);
  std::sort(selected.begin(), selected.end());

  if (count() == 0)
    showSurface(QStringLiteral("compose"), QStringLiteral("compose"), {}, {}, true);
  int restored = 0;
  QString activeId;
  for (int index : selected) {
    if (cancel && cancel()) break;
    const Entry entry = valid.at(index);
    QDockWidget *dock = paleo::docking::ShellWidgetRegistry::findIn<QDockWidget>(
        m_tabs->window(), entry.id);
    if (prepare) prepare(entry.id);
    const bool opened = dock ? openDock(dock) : openDocument(entry.id);
    if (!opened) continue;
    ++restored;
    if (entry.active) activeId = entry.id;
  }
  if (!activeId.isEmpty()) {
    if (m_nativeDockMode && m_dockHost) activateOpenView(activeId);
    else if (const int index = indexOf(activeId); index >= 0) selectAndActivate(index);
  }
  return restored;
}

void WorkspaceDockDocuments::promote(QDockWidget *dock)
{
  const QString name = dock->objectName();
  int index = indexOf(name);
  if (index < 0) {
    QWidget *content = dock->widget();
    if (!content) return;
    nextGeneration(content);
    Document document{dock, content, content->focusWidget(), !dock->isHidden(), {}, {}};
    document.baseTitle = dock->windowTitle().isEmpty() ? name : dock->windowTitle();
    dock->setProperty("workspaceCentralDocument", true);
    showDock(dock, false);
    // Keep the dock, its saved position and the view's undo/selection model alive.
    m_stack->addWidget(content);
    document.requestedDock = connect(dock->toggleViewAction(), &QAction::triggered, this, [this, dock, name](bool shown) {
      const int tab = indexOf(name);
      if (!shown || tab < 0) return;
      finishClose(tab, false, false);
      // Closing the active tab can apply the fallback page's dock policy.
      // The user's explicit request to open this panel takes precedence.
      showDock(dock, true);
      dock->raise();
    });
    // QMainWindow::restoreState() can show the empty dock independently of user
    // intent. Let an explicit menu action return the view before hiding its host.
    document.visibility = connect(dock, &QDockWidget::visibilityChanged, this, [this, name](bool shown) {
      if (shown) QTimer::singleShot(0, this, [this, name] {
        const auto doc = m_documents.value(name);
        if (doc.dock && !doc.dock->isHidden()) showDock(doc.dock, false);
      });
    });
    m_documents.insert(name, document);
    QSignalBlocker block(m_tabs);
    index = m_tabs->addTab(document.baseTitle);
    m_tabs->setTabData(index, QVariantMap{{QStringLiteral("dockDocument"), name}});
    refreshTabDecoration(index);
  }
  selectAndActivate(index);
}

bool WorkspaceDockDocuments::activate(int index)
{
  const auto document = m_documents.value(key(index));
  if (!document.content) return false;
  if (document.inDockHost && m_dockHost) {
    m_dockHost->activateView(key(index));
  } else {
    m_stack->setCurrentWidget(document.content);
  }
  QWidget *focus = document.lastFocus;
  if (!focus || focus == document.content || !document.content->isAncestorOf(focus) || !focus->isVisible()) {
    auto *scroll = qobject_cast<QScrollArea *>(document.content.data());
    focus = scroll && scroll->widget() ? scroll->widget() : document.content.data();
  }
  focus->setFocus(Qt::OtherFocusReason);
  return true;
}

void WorkspaceDockDocuments::release(int index, bool restoreVisibility)
{
  const QString name = key(index);
  auto document = m_documents.take(name);
  if (!document.content) return;
  disconnect(document.requestedDock);
  disconnect(document.visibility);
  if (document.inDockHost && m_dockHost) {
    QWidget *taken = nullptr;
    m_dockHost->removeView(name, &taken);
    if (taken)
      document.content = taken;
    document.inDockHost = false;
  }
  if (!document.dock) {
    m_stack->removeWidget(document.content);
    // 工作区页（资料图谱等）不归文档类所有：只摘标签，由登记方收回。
    if (document.owned) {
      document.content->setParent(nullptr);
      document.content->deleteLater();
    } else {
      document.content->hide();
    }
    emit documentClosed(name);
    return;
  }
  document.dock->setProperty("workspaceCentralDocument", false);
  m_stack->removeWidget(document.content);
  document.dock->setWidget(document.content);
  document.content->show();
  if (restoreVisibility && document.wasShown) showDock(document.dock, true);
  emit documentClosed(name);
}

void WorkspaceDockDocuments::showSurface(const QString &surface, const QString &pageId,
                                         const QString &title, const QString &mapTitle,
                                         bool projectOpen)
{
  if (m_nativeDockMode && m_dockHost) { nativeShowSurface(surface, pageId, title, mapTitle, projectOpen); return; }
  int tab = -1;
  {
    const QSignalBlocker blocker(m_tabs);
    const auto surfaceOf = [this](int index) {
      return m_tabs->tabData(index).toMap().value(QStringLiteral("surface")).toString();
    };
    const auto find = [&](const QString &which) {
      for (int index = 0; index < m_tabs->count(); ++index)
        if (surfaceOf(index) == which) return index;
      return -1;
    };
    const auto add = [&](const QString &which, const QString &text) {
      const int index = m_tabs->addTab(text);
      m_tabs->setTabData(index, QVariantMap{{QStringLiteral("surface"), which},
                                            {QStringLiteral("page"), QStringLiteral("compose")}});
      if (which == QLatin1String("compose")) {
        m_tabs->setTabButton(index, QTabBar::LeftSide, nullptr);
        m_tabs->setTabButton(index, QTabBar::RightSide, nullptr);
      }
      return index;
    };
    if (projectOpen && surface != QStringLiteral("compose") && find(QStringLiteral("compose")) < 0)
      add(QStringLiteral("compose"), mapTitle);
    tab = find(surface);
    if (tab < 0) tab = add(surface, title);
    m_tabs->setTabData(tab, QVariantMap{{QStringLiteral("surface"), surface},
                                        {QStringLiteral("page"), pageId}});
    refreshWorkspaceDocumentCaptions(m_tabs);
    m_tabs->setCurrentIndex(tab);
  }
  // 面切换由 showPage 负责页面/堆叠路由；这里只通知文档观察者清空旧预览上下文，
  // 不再走 selectAndActivate，避免 showPage → showSurface → showPage 重入。
  if (!m_routing)
    emit currentChanged(QString());
  emit openViewsChanged();
}

void WorkspaceDockDocuments::routeCurrent(int index, const QString &forcedPage)
{
  if (m_routing)
    return;
  QScopedValueRollback<bool> routing(m_routing, true);
  ++m_routeSerial;
  if (index < 0) {
    emit currentChanged(QString());
    return;
  }
  const QString id = m_documents.contains(key(index)) ? key(index) : QString();
  emit currentChanged(id);
  emit openViewsChanged();
  const auto data = m_tabs->tabData(index).toMap();
  if (data.contains(QStringLiteral("dockDocument")) || data.contains(QStringLiteral("document"))) {
    const QString page = m_host.currentPage();
    // 预览文档属于数据管理页；停靠文档属于画布页。
    const bool preview = data.value(QStringLiteral("document")).toString().startsWith(
        QLatin1String("preview:"));
    const bool leave = preview ? page != QLatin1String("data")
                               : (page == QLatin1String("correlation") || page == QLatin1String("data") ||
                                  page == QLatin1String("startup"));
    if (leave)
      m_host.showPage(preview ? QStringLiteral("data") : QStringLiteral("compose"));
    if (m_tabs->currentIndex() != index) {
      const QSignalBlocker block(m_tabs);
      m_tabs->setCurrentIndex(index);
    }
    activate(index);
  } else {
    m_host.showPage(forcedPage.isEmpty() ? data.value(QStringLiteral("page")).toString()
                                         : forcedPage);
  }
}

bool WorkspaceDockDocuments::selectAndActivate(int index)
{
  if (index < 0)
    return false;
  const quint64 before = m_routeSerial;
  if (m_tabs->currentIndex() == index)
    routeCurrent(index);
  else
    m_tabs->setCurrentIndex(index);
  if (m_routeSerial == before)
    routeCurrent(index);
  return m_tabs->currentIndex() == index;
}

void WorkspaceDockDocuments::finishClose(int index, bool restoreVisibility, bool askHost)
{
  if (index < 0 || m_tabs->tabData(index).toMap().value(QStringLiteral("surface")) == QStringLiteral("compose"))
    return;
  const QString id = key(index);
  if (askHost && !id.isEmpty() && m_host.mayClose && !m_host.mayClose(id))
    return;
  // mayClose 可能进入模态事件循环，期间标签顺序/当前项会变化；按稳定标识重新定位。
  if (!id.isEmpty()) {
    index = indexOf(id);
    if (index < 0)
      return;
  }
  const bool wasActive = m_tabs->currentIndex() == index;
  const QString priorPage = m_host.currentPage();
  {
    const QSignalBlocker block(m_tabs);
    release(index, restoreVisibility);
    m_tabs->removeTab(index);
  }
  if (m_tabs->count() == 0) {
    emit currentChanged(QString());
    emit openViewsChanged();
    m_host.showStartup();
    return;
  }
  if (!wasActive) {
    emit openViewsChanged();
    return;
  }
  int fallback = m_tabs->currentIndex();
  if (fallback < 0) fallback = 0;
  QString forcedPage;
  if (priorPage == QLatin1String("data") &&
      m_tabs->tabData(fallback).toMap().value(QStringLiteral("surface")) == QStringLiteral("compose"))
    forcedPage = QStringLiteral("data");
  routeCurrent(fallback, forcedPage);
  emit openViewsChanged();
}

void WorkspaceDockDocuments::onCloseRequested(int index)
{
  finishClose(index, true, true);
}

void WorkspaceDockDocuments::onCurrentChanged(int index)
{
  routeCurrent(index);
}

void WorkspaceDockDocuments::closeAll()
{
  if (m_nativeDockMode && m_dockHost) { nativeCloseAll(); return; }
  const QSignalBlocker blocker(m_tabs);
  clear();
  setWorkspaceDocumentCaption(m_tabs, QStringLiteral("data"), {});
  setWorkspaceDocumentCaption(m_tabs, QStringLiteral("compose"), {});
  while (m_tabs->count()) m_tabs->removeTab(0);
  emit currentChanged(QString());
  emit openViewsChanged();
}

void WorkspaceDockDocuments::clear()
{
  for (int index = 0; index < m_tabs->count(); ++index)
    release(index, false);
}

QVariantMap WorkspaceDockDocuments::promotedDockVisibility() const
{
  QVariantMap visibility;
  for (auto doc = m_documents.cbegin(); doc != m_documents.cend(); ++doc) {
    // Managed docks already have a persisted userWantsVisible independent of Qt's hidden bit.
    if (doc->dock && !qobject_cast<PaleoDockWidget *>(doc->dock.data()))
      visibility.insert(doc.key(), doc->wasShown);
  }
  return visibility;
}

void WorkspaceDockDocuments::restoreDockVisibility(QWidget *window, const QVariantMap &visibility)
{
  // restoreState supplies the visibility of ordinary, unpromoted docks in older layouts.
  // During promotion the saved override restores the original preference instead of the empty host.
  for (auto it = m_documents.begin(); it != m_documents.end(); ++it) {
    if (!it->dock || qobject_cast<PaleoDockWidget *>(it->dock.data())) continue;
    it->wasShown = visibility.value(it.key(), !it->dock->isHidden()).toBool();
    showDock(it->dock, false);
  }
  for (auto it = visibility.cbegin(); it != visibility.cend(); ++it) {
    if (m_documents.contains(it.key())) continue;
    if (auto *dock = paleo::docking::ShellWidgetRegistry::findIn<QDockWidget>(window, it.key()))
      showDock(dock, it.value().toBool());
  }
}

bool WorkspaceDockDocuments::adoptDocument(const QString &name, QWidget *content, const QString &title,
                                           bool owned)
{
  if (name.isEmpty() || !content) return false;
  if (m_nativeDockMode && m_dockHost) return nativeAdoptDocument(name, content, title, owned);
  // 撕下再停回的文档沿用撕下前的所有权标志（停回调用方固定传 owned=true）。
  const QVariant rememberedOwned = content->property("paleo.documentOwned");
  if (rememberedOwned.isValid()) {
    owned = rememberedOwned.toBool();
    content->setProperty("paleo.documentOwned", QVariant());
  }
  int index = indexOf(name);
  if (index >= 0) {
    if (m_documents.value(name).content == content)
      return selectAndActivate(index);
    // 同名文档已由另一实例占用：旧实例按所有权释放，新内容接管（不留孤儿）。
    {
      const QSignalBlocker block(m_tabs);
      release(index, false);
      if (index < m_tabs->count() && key(index) == name)
        m_tabs->removeTab(index);
    }
    if (m_documents.contains(name))
      return false;
    index = indexOf(name);
  }
  if (m_documents.contains(name))
    return false;
  nextGeneration(content);
  Document document{{}, content, content->focusWidget(), false, {}, {}, owned};
  document.baseTitle = title.isEmpty() ? name : title;
  m_documents.insert(name, document);
  content->setWindowTitle(title);
  m_stack->addWidget(content);
  {
    const QSignalBlocker block(m_tabs);
    index = m_tabs->addTab(document.baseTitle);
    m_tabs->setTabData(index, QVariantMap{{QStringLiteral("document"), name}});
    refreshTabDecoration(index);
  }
  return selectAndActivate(index);
}

void WorkspaceDockDocuments::refreshTabDecoration(int index)
{
  if (index < 0 || index >= m_tabs->count())
    return;
  const QString name = key(index);
  const auto it = m_documents.constFind(name);
  if (it == m_documents.cend())
    return;
  const Document &doc = it.value();
  const QString base = doc.baseTitle.isEmpty() ? name : doc.baseTitle;
  QString text = base;
  QString tip = base;
  if (doc.dirty) {
    text.prepend(QStringLiteral("● "));
    tip.append(QLatin1Char('\n') + tr("有未保存修改"));
  }
  if (doc.readOnly) {
    text.append(tr(" [只读]"));
    tip.append(QLatin1Char('\n') + tr("当前文档为只读状态"));
  }
  m_tabs->setTabText(index, text);
  m_tabs->setTabToolTip(index, tip);
}

void WorkspaceDockDocuments::renameDocument(const QString &name, const QString &title)
{
  if (title.isEmpty()) return;
  if (m_nativeDockMode && m_dockHost) {
    if (auto it = m_documents.find(name); it != m_documents.end()) {
      it->baseTitle = title;
      QString tip;
      m_dockHost->setViewTitle(name, decoratedDocumentTitle(name, &tip), tip);
      emit openViewsChanged();
    }
    return;
  }
  const int index = indexOf(name);
  if (index < 0) return;
  auto it = m_documents.find(name);
  if (it != m_documents.end()) {
    it->baseTitle = title;
    refreshTabDecoration(index);
  } else {
    m_tabs->setTabText(index, title);
    m_tabs->setTabToolTip(index, title);
  }
  emit openViewsChanged();
}

void WorkspaceDockDocuments::setDocumentDirty(const QString &name, bool dirty)
{
  auto it = m_documents.find(name);
  if (it == m_documents.end() || it->dirty == dirty)
    return;
  it->dirty = dirty;
  if (m_nativeDockMode && m_dockHost) { QString tip; m_dockHost->setViewTitle(name, decoratedDocumentTitle(name, &tip), tip); }
  else refreshTabDecoration(indexOf(name));
  emit openViewsChanged();
}

bool WorkspaceDockDocuments::isDocumentDirty(const QString &name) const
{
  return m_documents.value(name).dirty;
}

void WorkspaceDockDocuments::setDocumentReadOnly(const QString &name, bool readOnly)
{
  auto it = m_documents.find(name);
  if (it == m_documents.end() || it->readOnly == readOnly)
    return;
  it->readOnly = readOnly;
  if (m_nativeDockMode && m_dockHost) { QString tip; m_dockHost->setViewTitle(name, decoratedDocumentTitle(name, &tip), tip); }
  else refreshTabDecoration(indexOf(name));
  emit openViewsChanged();
}

bool WorkspaceDockDocuments::isDocumentReadOnly(const QString &name) const
{
  return m_documents.value(name).readOnly;
}

void WorkspaceDockDocuments::setDocumentViewType(const QString &name, const QString &viewTypeId)
{
  auto it = m_documents.find(name);
  if (it != m_documents.end() && it->viewTypeId != viewTypeId) {
    it->viewTypeId = viewTypeId;
    emit openViewsChanged();
  }
}

QString WorkspaceDockDocuments::documentViewType(const QString &name) const
{
  return m_documents.value(name).viewTypeId;
}

QString WorkspaceDockDocuments::documentTitle(const QString &name) const
{
  if (m_nativeDockMode && m_dockHost) return m_documents.contains(name) ? decoratedDocumentTitle(name) : QString();
  const int index = indexOf(name);
  return index < 0 ? QString() : m_tabs->tabText(index);
}

bool WorkspaceDockDocuments::isDocumentVisible(const QString &name) const
{
  if (m_nativeDockMode && m_dockHost) return m_documents.contains(name) && m_dockHost->viewState(name).visible;
  const int index = indexOf(name);
  return index >= 0 && m_tabs->currentIndex() == index;
}

QString WorkspaceDockDocuments::currentSurface() const
{
  if (m_nativeDockMode && m_dockHost) {
    const QString fid = effectiveNativeFocusedId();
    return fid.startsWith(QLatin1String("surface:")) ? fid.mid(8) : QString();
  }
  const int index = m_tabs->currentIndex();
  return index < 0 ? QString() : m_tabs->tabData(index).toMap().value(QStringLiteral("surface")).toString();
}

int WorkspaceDockDocuments::count() const
{
  return (m_nativeDockMode && m_dockHost) ? m_dockHost->viewIds().size() : m_tabs->count();
}

QStringList WorkspaceDockDocuments::documentNames() const
{
  QStringList names;
  if (m_nativeDockMode && m_dockHost) {
    for (const QString &id : m_dockHost->viewIds()) if (m_documents.contains(id)) names << id;
    return names;
  }
  for (int index = 0; index < m_tabs->count(); ++index) {
    const QString name = key(index);
    if (!name.isEmpty())
      names << name;
  }
  return names;
}

QString WorkspaceDockDocuments::currentDocumentId() const
{
  if (m_nativeDockMode && m_dockHost) {
    const QString fid = effectiveNativeFocusedId();
    return m_documents.contains(fid) ? fid : QString();
  }
  const QString name = key(m_tabs->currentIndex());
  return m_documents.contains(name) ? name : QString();
}

QWidget *WorkspaceDockDocuments::currentDocumentContent() const
{
  return documentContent(currentDocumentId());
}

QWidget *WorkspaceDockDocuments::documentContent(const QString &name) const
{
  const auto doc = m_documents.constFind(name);
  return doc != m_documents.cend() ? doc->content.data() : nullptr;
}

bool WorkspaceDockDocuments::closeDocument(const QString &name, bool askHost)
{
  if (m_nativeDockMode && m_dockHost) return nativeCloseDocument(name, askHost, true);
  int index = indexOf(name);
  if (index < 0)
    return false;
  const QPointer<QWidget> original = m_documents.value(name).content;
  if (askHost && m_host.mayClose && !m_host.mayClose(name))
    return false;
  index = indexOf(name); // 模态询问期间标签可能被关闭、重排或同名重开
  if (index < 0 || m_documents.value(name).content != original)
    return false; // 同名新实例不是本次请求要关闭的文档
  finishClose(index, true, false);
  return !isDocumentOpen(name);
}

bool WorkspaceDockDocuments::detachDocument(const QString &name, QWidget **outContent, QString *outTitle)
{
  if (m_nativeDockMode && m_dockHost) return nativeDetachDocument(name, outContent, outTitle);
  const int index = indexOf(name);
  if (index < 0 || !m_documents.contains(name))
    return false;
  Document doc = m_documents.value(name);
  if (doc.dock)
    return false; // Dock-promoted documents use dock floating instead of tear-off ownership transfer.
  if (!doc.content)
    return false;
  const QString title = doc.baseTitle.isEmpty() ? m_tabs->tabText(index) : doc.baseTitle;
  const bool wasActive = m_tabs->currentIndex() == index;
  QWidget *detached = doc.content.data();
  detached->setProperty("paleo.documentOwned", doc.owned);
  {
    const QSignalBlocker block(m_tabs);
    m_documents.remove(name);
    disconnect(doc.requestedDock);
    disconnect(doc.visibility);
    if (doc.inDockHost && m_dockHost) {
      QWidget *taken = nullptr;
      m_dockHost->removeView(name, &taken);
      if (taken)
        detached = taken;
    } else {
      m_stack->removeWidget(detached);
    }
    detached->setParent(nullptr);
    m_tabs->removeTab(index);
  }
  if (outContent)
    *outContent = detached;
  if (outTitle)
    *outTitle = title;
  if (wasActive && m_tabs->count() > 0)
    routeCurrent(qMax(0, m_tabs->currentIndex()));
  emit openViewsChanged();
  return true;
}

void WorkspaceDockDocuments::userActivateCurrent()
{
  const QString id = currentDocumentId();
  if (!id.isEmpty())
    emit documentUserActivated(id);
}

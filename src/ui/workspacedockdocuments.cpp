// 层：视图
#include "workspacedockdocuments.h"

#include "paleomainwindow.h"
#include "workspacefocus.h"
#include <QAction>
#include <QApplication>
#include <QDockWidget>
#include <QScrollArea>
#include <QSignalBlocker>
#include <QStackedWidget>
#include <QTabBar>
#include <QTimer>
#include <QVariantMap>

namespace {
void showDock(QDockWidget *dock, bool visible)
{
  if (auto *managed = qobject_cast<PaleoDockWidget *>(dock))
    managed->setProgrammaticVisible(visible);
  else
    dock->setVisible(visible);
}
}

WorkspaceDockDocuments::WorkspaceDockDocuments(QTabBar *tabs, QStackedWidget *stack, const Host &host)
    : QObject(tabs), m_tabs(tabs), m_stack(stack), m_host(host)
{
  connect(qApp, &QApplication::focusChanged, this, [this](QWidget *, QWidget *now) {
    auto doc = m_documents.find(key(m_tabs->currentIndex()));
    if (doc != m_documents.end() && now && doc->content &&
        (doc->content == now || doc->content->isAncestorOf(now)))
      doc->lastFocus = now;
  });
  connect(m_tabs, &QTabBar::tabCloseRequested, this, &WorkspaceDockDocuments::onCloseRequested);
  connect(m_tabs, &QTabBar::currentChanged, this, &WorkspaceDockDocuments::onCurrentChanged);
  // 重点击当前标签不触发 currentChanged：画面被别处拨走（如 requestShowOnMainCanvas）时跟回标签。
  connect(m_tabs, &QTabBar::tabBarClicked, this, [this](int index) {
    if (index == m_tabs->currentIndex()) activate(index);
  });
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
  if (auto *documents = window->findChild<WorkspaceDockDocuments *>())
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
  if (m_tabs->count() == 0) {
    dock->show();
    dock->raise();
    return true;
  }
  promote(dock);
  return indexOf(dock->objectName()) >= 0;
}

void WorkspaceDockDocuments::registerDocument(const QString &name, std::function<QWidget *()> create)
{
  if (!name.isEmpty() && create) m_factories.insert(name, std::move(create));
}

bool WorkspaceDockDocuments::openDocument(const QString &name)
{
  int index = indexOf(name);
  if (index >= 0) {
    m_tabs->setCurrentIndex(index);
    activate(index);
    return true;
  }
  const auto factory = m_factories.constFind(name);
  if (factory == m_factories.cend()) {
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
  Document document{{}, content, content->focusWidget(), false, {}, {}};
  m_documents.insert(name, document);
  m_stack->addWidget(content);
  {
    const QSignalBlocker block(m_tabs);
    index = m_tabs->addTab(content->windowTitle().isEmpty() ? name : content->windowTitle());
    m_tabs->setTabData(index, QVariantMap{{QStringLiteral("document"), name}});
    m_tabs->setTabToolTip(index, m_tabs->tabText(index));
  }
  m_tabs->setCurrentIndex(index);
  activate(index);
  return true;
}

bool WorkspaceDockDocuments::isDocumentOpen(const QString &name) const
{
  return m_documents.contains(name) && indexOf(name) >= 0;
}

QVariantList WorkspaceDockDocuments::saveSession() const
{
  QVariantList session;
  const int active = m_tabs->currentIndex();
  for (int index = 0; index < m_tabs->count(); ++index) {
    const auto data = m_tabs->tabData(index).toMap();
    const QString id = data.contains(QStringLiteral("dockDocument"))
                           ? data.value(QStringLiteral("dockDocument")).toString()
                           : data.value(QStringLiteral("document")).toString();
    if (id.isEmpty()) continue; // 固定的面不进会话
    session.append(QVariantMap{{QStringLiteral("id"), id},
                                {QStringLiteral("active"), index == active}});
  }
  return session;
}

int WorkspaceDockDocuments::restoreSession(const QVariantList &session,
                                            const std::function<void(const QString &id)> &prepare)
{
  if (session.isEmpty()) return 0;
  if (m_tabs->count() == 0)
    showSurface(QStringLiteral("compose"), QStringLiteral("compose"), {}, {}, true);
  int restored = 0;
  QString activeId;
  for (const QVariant &entry : session) {
    const auto map = entry.toMap();
    const QString id = map.value(QStringLiteral("id")).toString();
    if (id.isEmpty()) continue;
    QDockWidget *dock = m_tabs->window()->findChild<QDockWidget *>(id);
    const auto factory = m_factories.constFind(id);
    if (!dock && factory == m_factories.cend() && !m_host.openDocument) continue;
    if (prepare) prepare(id);
    const bool opened = dock ? openDock(dock) : openDocument(id);
    if (!opened) continue;
    ++restored;
    if (map.value(QStringLiteral("active")).toBool()) activeId = id;
  }
  if (!activeId.isEmpty()) {
    const int index = indexOf(activeId);
    if (index >= 0) m_tabs->setCurrentIndex(index);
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
    Document document{dock, content, content->focusWidget(), !dock->isHidden(), {}, {}};
    dock->setProperty("workspaceCentralDocument", true);
    showDock(dock, false);
    // Keep the dock, its saved position and the view's undo/selection model alive.
    m_stack->addWidget(content);
    document.requestedDock = connect(dock->toggleViewAction(), &QAction::triggered, this, [this, dock, name](bool shown) {
      const int tab = indexOf(name);
      if (!shown || tab < 0) return;
      release(tab, false);
      m_tabs->removeTab(tab);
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
    index = m_tabs->addTab(dock->windowTitle());
    m_tabs->setTabData(index, QVariantMap{{QStringLiteral("dockDocument"), name}});
    m_tabs->setTabToolTip(index, dock->windowTitle());
  }
  m_tabs->setCurrentIndex(index);
  activate(index);
}

bool WorkspaceDockDocuments::activate(int index)
{
  const auto document = m_documents.value(key(index));
  if (!document.content) return false;
  m_stack->setCurrentWidget(document.content);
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
  const auto document = m_documents.take(name);
  if (!document.content) return;
  disconnect(document.requestedDock);
  disconnect(document.visibility);
  if (!document.dock) {
    m_stack->removeWidget(document.content);
    // 工作区页（资料图谱等）不归文档类所有：只摘标签，由登记方收回。
    if (document.owned)
      delete document.content;
    else
      document.content->hide();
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
  int tab = find(surface);
  if (tab < 0) tab = add(surface, title);
  m_tabs->setTabData(tab, QVariantMap{{QStringLiteral("surface"), surface},
                                      {QStringLiteral("page"), pageId}});
  refreshWorkspaceDocumentCaptions(m_tabs);
  m_tabs->setCurrentIndex(tab);
}

void WorkspaceDockDocuments::onCloseRequested(int index)
{
  if (m_tabs->tabData(index).toMap().value(QStringLiteral("surface")) == QStringLiteral("compose")) return;
  const QString id = key(index);
  // 关闭前先问宿主（未保存的 TOP 编辑）：被否决则标签原样保留。
  if (!id.isEmpty() && m_host.mayClose && !m_host.mayClose(id)) return;
  release(index, true);
  m_tabs->removeTab(index);
  if (m_tabs->count() == 0) m_host.showStartup();
}

void WorkspaceDockDocuments::onCurrentChanged(int index)
{
  if (index < 0) return;
  emit currentChanged(m_documents.contains(key(index)) ? key(index) : QString());
  const auto data = m_tabs->tabData(index).toMap();
  if (data.contains(QStringLiteral("dockDocument")) || data.contains(QStringLiteral("document"))) {
    const QString page = m_host.currentPage();
    // 预览文档属于数据管理页；停靠文档属于画布页。
    const bool preview = data.value(QStringLiteral("document")).toString().startsWith(
        QLatin1String("preview:"));
    const bool leave = preview ? page != QLatin1String("data")
                               : (page == QLatin1String("correlation") || page == QLatin1String("data") ||
                                  page == QLatin1String("startup"));
    if (leave) {
      m_host.showPage(preview ? QStringLiteral("data") : QStringLiteral("compose"));
      const QSignalBlocker block(m_tabs);
      m_tabs->setCurrentIndex(index);
    }
    activate(index);
  } else {
    m_host.showPage(data.value(QStringLiteral("page")).toString());
  }
}

void WorkspaceDockDocuments::closeAll()
{
  const QSignalBlocker blocker(m_tabs);
  clear();
  setWorkspaceDocumentCaption(m_tabs, QStringLiteral("data"), {});
  setWorkspaceDocumentCaption(m_tabs, QStringLiteral("compose"), {});
  while (m_tabs->count()) m_tabs->removeTab(0);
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
    if (auto *dock = window->findChild<QDockWidget *>(it.key(), Qt::FindDirectChildrenOnly))
      showDock(dock, it.value().toBool());
  }
}

bool WorkspaceDockDocuments::adoptDocument(const QString &name, QWidget *content, const QString &title,
                                           bool owned)
{
  if (name.isEmpty() || !content)
    return false;
  int index = indexOf(name);
  if (index >= 0) {
    m_tabs->setCurrentIndex(index);
    activate(index);
    return true;
  }
  if (m_documents.contains(name))
    return false;
  Document document{{}, content, content->focusWidget(), false, {}, {}, owned};
  m_documents.insert(name, document);
  content->setWindowTitle(title);
  m_stack->addWidget(content);
  {
    const QSignalBlocker block(m_tabs);
    index = m_tabs->addTab(title.isEmpty() ? name : title);
    m_tabs->setTabData(index, QVariantMap{{QStringLiteral("document"), name}});
    m_tabs->setTabToolTip(index, m_tabs->tabText(index));
  }
  m_tabs->setCurrentIndex(index);
  activate(index);
  return true;
}

void WorkspaceDockDocuments::renameDocument(const QString &name, const QString &title)
{
  const int index = indexOf(name);
  if (index < 0 || title.isEmpty())
    return;
  m_tabs->setTabText(index, title);
  m_tabs->setTabToolTip(index, title);
}

bool WorkspaceDockDocuments::isDocumentVisible(const QString &name) const
{
  const int index = indexOf(name);
  return index >= 0 && m_tabs->currentIndex() == index;
}

QString WorkspaceDockDocuments::currentSurface() const
{
  const int index = m_tabs->currentIndex();
  if (index < 0)
    return {};
  return m_tabs->tabData(index).toMap().value(QStringLiteral("surface")).toString();
}

int WorkspaceDockDocuments::count() const
{
  return m_tabs->count();
}

QStringList WorkspaceDockDocuments::documentNames() const
{
  QStringList names;
  for (int index = 0; index < m_tabs->count(); ++index) {
    const QString name = key(index);
    if (!name.isEmpty())
      names << name;
  }
  return names;
}

QString WorkspaceDockDocuments::currentDocumentId() const
{
  const QString name = key(m_tabs->currentIndex());
  return m_documents.contains(name) ? name : QString();
}

QWidget *WorkspaceDockDocuments::currentDocumentContent() const
{
  const auto doc = m_documents.constFind(currentDocumentId());
  return doc != m_documents.cend() ? doc->content.data() : nullptr;
}

bool WorkspaceDockDocuments::closeDocument(const QString &name, bool askHost)
{
  const int index = indexOf(name);
  if (index < 0)
    return false;
  if (askHost && m_host.mayClose && !m_host.mayClose(name))
    return false;
  release(index, true);
  m_tabs->removeTab(index);
  if (m_tabs->count() == 0) m_host.showStartup();
  return true;
}

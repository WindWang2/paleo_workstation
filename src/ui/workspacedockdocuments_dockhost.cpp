// 层：视图
#include "workspacedockdocuments.h"

#include "ui/docking/shellwidgetregistry.h"

#include <QDataStream>
#include <QIODevice>
#include <QSignalBlocker>
#include <QStackedWidget>
#include <QTabBar>

namespace {
constexpr quint32 kDockLayoutMagic = 0x50444C33u; // "PDL3"
constexpr quint32 kDockLayoutVersion = 1u;
} // namespace

void WorkspaceDockDocuments::setDockHost(paleo::docking::DockHost *host)
{
  if (m_dockHost == host)
    return;
  if (m_dockHost)
    disconnect(m_dockHost, nullptr, this, nullptr);
  m_dockHost = host;
  if (!m_dockHost)
    return;
  if (auto *reg = m_dockHost->widgetRegistry())
    reg->registerObject(QStringLiteral("workspaceDockDocuments"), this);
  m_dockHost->setCloseVeto([this](const QString &id) {
    if (!m_documents.contains(id))
      return true;
    return !m_host.mayClose || m_host.mayClose(id);
  });
  connect(m_dockHost, &paleo::docking::DockHost::viewCloseRequested, this,
          [this](const QString &id) {
            if (m_documents.contains(id))
              closeDocument(id, false);
          });
  connect(m_dockHost, &paleo::docking::DockHost::focusedViewChanged, this,
          [this](const QString &id) {
            if (!m_documents.contains(id))
              return;
            const int idx = indexOf(id);
            if (idx >= 0 && m_tabs->currentIndex() != idx && !m_routing) {
              const QSignalBlocker block(m_tabs);
              m_tabs->setCurrentIndex(idx);
            }
            if (!m_routing) {
              emit currentChanged(id);
              emit openViewsChanged();
            }
          });
  connect(m_dockHost, &paleo::docking::DockHost::viewFloatingChanged, this,
          [this](const QString &, bool) { emit openViewsChanged(); });
}

bool WorkspaceDockDocuments::floatDocument(const QString &name, const QRect &globalGeometry)
{
  if (!m_dockHost)
    return false;
  auto it = m_documents.find(name);
  if (it == m_documents.end() || !it->content)
    return false;
  QWidget *content = it->content.data();
  const QVariant allowFloat = content->property("workspaceAllowFloatingPromotion");
  if (allowFloat.isValid() && !allowFloat.toBool())
    return false;
  const QString title = it->baseTitle.isEmpty() ? name : it->baseTitle;
  if (!it->inDockHost) {
    m_stack->removeWidget(content);
    content->setParent(nullptr);
    content->show();
    it->inDockHost = true;
    if (!m_dockHost->addView(name, title, content, {}, true, false, true, true)) {
      it->inDockHost = false;
      m_stack->addWidget(content);
      return false;
    }
  }
  return m_dockHost->floatView(name, globalGeometry);
}

bool WorkspaceDockDocuments::splitDocument(const QString &name, paleo::docking::DockSide side)
{
  if (!m_dockHost)
    return false;
  auto it = m_documents.find(name);
  if (it == m_documents.end() || !it->content)
    return false;
  const QString refId = m_dockHost->hasView(QStringLiteral("surface:workspace"))
                            ? QStringLiteral("surface:workspace")
                            : (m_dockHost->viewIds().isEmpty() ? QString()
                                                               : m_dockHost->viewIds().first());
  QWidget *content = it->content.data();
  const QString title = it->baseTitle.isEmpty() ? name : it->baseTitle;
  if (!it->inDockHost) {
    m_stack->removeWidget(content);
    content->setParent(nullptr);
    content->show();
    it->inDockHost = true;
    const bool ok = refId.isEmpty()
                        ? m_dockHost->addView(name, title, content, {}, true, false, true, true)
                        : m_dockHost->splitNewView(name, title, content, refId, side, {}, true, false);
    if (!ok) {
      it->inDockHost = false;
      m_stack->addWidget(content);
      return false;
    }
    return true;
  }
  return refId.isEmpty() ? m_dockHost->dockViewToCenter(name)
                         : m_dockHost->splitView(name, refId, side);
}

bool WorkspaceDockDocuments::redockDocument(const QString &name)
{
  auto it = m_documents.find(name);
  if (it == m_documents.end() || !it->content)
    return false;
  if (!it->inDockHost)
    return selectAndActivate(indexOf(name));
  QWidget *content = it->content.data();
  if (m_dockHost) {
    QWidget *taken = nullptr;
    m_dockHost->removeView(name, &taken);
    if (taken)
      content = taken;
  }
  it->inDockHost = false;
  it->content = content;
  if (m_stack->indexOf(content) < 0)
    m_stack->addWidget(content);
  return selectAndActivate(indexOf(name));
}

bool WorkspaceDockDocuments::isDocumentFloating(const QString &name) const
{
  const auto it = m_documents.constFind(name);
  if (it == m_documents.cend() || !it->inDockHost || !m_dockHost)
    return false;
  return m_dockHost->viewState(name).floating;
}

bool WorkspaceDockDocuments::isDocumentInDockHost(const QString &name) const
{
  return m_documents.value(name).inDockHost;
}

void WorkspaceDockDocuments::redockAllFromHost()
{
  const QStringList names = m_documents.keys();
  for (const QString &name : names) {
    if (m_documents.value(name).inDockHost)
      redockDocument(name);
  }
}

QByteArray WorkspaceDockDocuments::saveDockLayout() const
{
  if (!m_dockHost)
    return {};
  QStringList floatingIds;
  QStringList splitIds;
  for (auto it = m_documents.cbegin(); it != m_documents.cend(); ++it) {
    if (!it->inDockHost)
      continue;
    if (m_dockHost->viewState(it.key()).floating)
      floatingIds.append(it.key());
    else
      splitIds.append(it.key());
  }
  if (floatingIds.isEmpty() && splitIds.isEmpty())
    return {};
  QByteArray payload;
  QDataStream out(&payload, QIODevice::WriteOnly);
  out << kDockLayoutMagic << kDockLayoutVersion << floatingIds << splitIds
      << m_dockHost->saveLayout();
  return payload;
}

bool WorkspaceDockDocuments::restoreDockLayout(const QByteArray &state)
{
  if (!m_dockHost || state.isEmpty())
    return false;
  QDataStream in(state);
  quint32 magic = 0;
  quint32 version = 0;
  QStringList floatingIds;
  QStringList splitIds;
  QByteArray adsState;
  in >> magic >> version >> floatingIds >> splitIds >> adsState;
  if (in.status() != QDataStream::Ok || magic != kDockLayoutMagic ||
      version != kDockLayoutVersion || adsState.isEmpty()) {
    redockAllFromHost();
    return false;
  }
  for (const QString &id : std::as_const(splitIds)) {
    if (m_documents.contains(id))
      splitDocument(id, paleo::docking::DockSide::Right);
  }
  for (const QString &id : std::as_const(floatingIds)) {
    if (m_documents.contains(id))
      floatDocument(id);
  }
  if (!m_dockHost->restoreLayout(adsState)) {
    redockAllFromHost();
    return false;
  }
  return true;
}

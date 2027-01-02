// 层：视图
#include "workspacedockdocuments.h"

#include "ui/docking/shellwidgetregistry.h"
#include "ui/host/activeviewtracker.h"

#include <QApplication>
#include <QDataStream>
#include "ui/paleotheme.h"
#include <QEvent>
#include <QIODevice>
#include <QKeyEvent>
#include <QLabel>
#include <QMenu>
#include <QMouseEvent>
#include <QScopedValueRollback>
#include <QSignalBlocker>
#include <QStackedWidget>
#include <QTabBar>

namespace {
constexpr quint32 kDockLayoutMagic = 0x50444C33u; // "PDL3"
constexpr quint32 kDockLayoutVersion = 1u;
constexpr quint32 kNativeDockLayoutVersion = 2u;
// 布局负载的合理性上限：超出即视为损坏，避免按声明长度分配内存。
constexpr quint32 kMaxDockLayoutStringListCount = 4096u;
constexpr qint64 kMaxDockLayoutFieldBytes = qint64(64) * 1024 * 1024;
constexpr quint32 kDataStreamNullSize = 0xffffffffu;
constexpr quint32 kDataStreamExtendedSize = 0xfffffffeu;

// 读取 QDataStream 的尺寸字段（与 Qt 6 的 readQSizeType 线格式一致）。
// 扩展长度（>= 4GiB）对本负载不合理，直接拒绝；allowNull 时 0xffffffff 表示 null。
bool readBoundedSizeField(QDataStream &in, qint64 &size, bool allowNull)
{
  quint32 raw = 0;
  in >> raw;
  if (in.status() != QDataStream::Ok)
    return false;
  if (raw == kDataStreamNullSize) {
    if (!allowNull)
      return false;
    size = -1;
    return true;
  }
  if (raw == kDataStreamExtendedSize)
    return false;
  size = qint64(raw);
  return true;
}

// 以下读取器在分配前先按剩余字节数校验声明长度，不走会先大分配再失败的
// QDataStream 标准 operator>> 路径。
bool readBoundedString(QDataStream &in, QString &out)
{
  out.clear();
  qint64 byteLength = 0;
  if (!readBoundedSizeField(in, byteLength, true))
    return false;
  if (byteLength == -1)
    return true; // null QString
  if (byteLength < 0 || (byteLength & 1) != 0 || byteLength > kMaxDockLayoutFieldBytes)
    return false;
  QIODevice *dev = in.device();
  if (!dev || byteLength > dev->bytesAvailable())
    return false;
  const qsizetype charCount = qsizetype(byteLength / 2);
  if (charCount == 0)
    return true;
  out.resize(charCount);
  QChar *dst = out.data();
  for (qsizetype i = 0; i < charCount; ++i) {
    quint16 unit = 0;
    in >> unit;
    if (in.status() != QDataStream::Ok) {
      out.clear();
      return false;
    }
    dst[i] = QChar(unit);
  }
  return true;
}

bool readBoundedByteArray(QDataStream &in, QByteArray &out)
{
  out.clear();
  qint64 length = 0;
  if (!readBoundedSizeField(in, length, true))
    return false;
  if (length == -1)
    return true; // null QByteArray
  if (length < 0 || length > kMaxDockLayoutFieldBytes)
    return false;
  QIODevice *dev = in.device();
  if (!dev || length > dev->bytesAvailable())
    return false;
  if (length == 0)
    return true;
  out.resize(qsizetype(length));
  if (in.readRawData(out.data(), int(length)) != int(length)) {
    out.clear();
    return false;
  }
  return true;
}

bool readBoundedStringList(QDataStream &in, QStringList &out)
{
  out.clear();
  qint64 count = 0;
  if (!readBoundedSizeField(in, count, false))
    return false;
  if (count < 0 || count > qint64(kMaxDockLayoutStringListCount))
    return false;
  QIODevice *dev = in.device();
  // 每个 QString 至少含 4 字节长度字段。
  if (!dev || count > dev->bytesAvailable() / 4)
    return false;
  out.reserve(qsizetype(count));
  for (qint64 i = 0; i < count; ++i) {
    QString item;
    if (!readBoundedString(in, item)) {
      out.clear();
      return false;
    }
    out.append(item);
  }
  return true;
}

struct DropZone {
  enum class Kind { None, Left, Right, Top, Bottom, Center, Float };
  Kind kind = Kind::None;
  QRect globalRect;
  QString label;
};

DropZone computeDropZone(paleo::docking::DockHost *host, const QPoint &globalPos, bool inDockHost)
{
  if (!host)
    return {};
  const QRect hostRect(host->mapToGlobal(QPoint(0, 0)), host->size());
  if (!hostRect.isValid() || !hostRect.contains(globalPos)) {
    return {DropZone::Kind::Float,
            QRect(globalPos - QPoint(80, 22), QSize(160, 44)),
            WorkspaceDockDocuments::tr("移至独立窗口")};
  }
  const double rx = double(globalPos.x() - hostRect.x()) / qMax(1, hostRect.width());
  const double ry = double(globalPos.y() - hostRect.y()) / qMax(1, hostRect.height());
  const int hw = hostRect.width() / 2;
  const int hh = hostRect.height() / 2;
  if (rx >= 0.65)
    return {DropZone::Kind::Right, QRect(hostRect.x() + hw, hostRect.y(), hw, hostRect.height()),
            WorkspaceDockDocuments::tr("向右分屏")};
  if (rx <= 0.35)
    return {DropZone::Kind::Left, QRect(hostRect.x(), hostRect.y(), hw, hostRect.height()),
            WorkspaceDockDocuments::tr("向左分屏")};
  if (ry >= 0.65)
    return {DropZone::Kind::Bottom, QRect(hostRect.x(), hostRect.y() + hh, hostRect.width(), hh),
            WorkspaceDockDocuments::tr("向下分屏")};
  if (ry <= 0.25)
    return {DropZone::Kind::Top, QRect(hostRect.x(), hostRect.y(), hostRect.width(), hh),
            WorkspaceDockDocuments::tr("向上分屏")};
  if (inDockHost) {
    return {DropZone::Kind::Center, hostRect.adjusted(24, 24, -24, -24),
            WorkspaceDockDocuments::tr("停回标签栏")};
  }
  return {};
}

class TabBarDockDragFilter final : public QObject {
public:
  TabBarDockDragFilter(WorkspaceDockDocuments *docs, QTabBar *tabs)
      : QObject(tabs), m_docs(docs), m_tabs(tabs) {}
  ~TabBarDockDragFilter() override
  {
    // 浮层是无父顶级 ToolTip 窗口：过滤器删除（切换原生模式/关窗）时一并释放，
    // 否则每次拖拽泄漏一个 QLabel，拖拽中关窗还会残留顶层浮层。
    if (m_overlay) {
      m_overlay->hide();
      delete m_overlay.data();
    }
  }

protected:
  bool eventFilter(QObject *watched, QEvent *ev) override
  {
    if (watched != m_tabs || !m_docs || !m_docs->dockHost())
      return false;
    if (ev->type() == QEvent::MouseButtonPress) {
      auto *me = static_cast<QMouseEvent *>(ev);
      if (me->button() == Qt::LeftButton) {
        const int idx = m_tabs->tabAt(me->position().toPoint());
        const QString id = idx >= 0 ? tabKey(idx) : QString();
        m_pressDocId = id;
        m_pressGlobal = me->globalPosition().toPoint();
        m_dragging = false;
      }
      return false;
    }
    if (ev->type() == QEvent::MouseMove) {
      auto *me = static_cast<QMouseEvent *>(ev);
      if (m_pressDocId.isEmpty() || !(me->buttons() & Qt::LeftButton))
        return false;
      const QPoint gp = me->globalPosition().toPoint();
      const QRect barZone = m_tabs->rect().adjusted(0, -10, 0, 14);
      if (!m_dragging) {
        const bool leftBar = !barZone.contains(me->position().toPoint());
        const bool farVert = qAbs(gp.y() - m_pressGlobal.y()) >= 18;
        if (!leftBar && !farVert)
          return false;
        m_dragging = true;
      }
      updateOverlay(gp);
      return true;
    }
    if (ev->type() == QEvent::MouseButtonRelease && m_dragging) {
      auto *me = static_cast<QMouseEvent *>(ev);
      const QString docId = m_pressDocId;
      const QPoint gp = me->globalPosition().toPoint();
      cancelDrag();
      (void)m_docs->handleTabDropAtGlobalPos(docId, gp);
      return true;
    }
    if (ev->type() == QEvent::MouseButtonRelease) {
      m_pressDocId.clear();
      return false;
    }
    if (ev->type() == QEvent::KeyPress && m_dragging) {
      if (static_cast<QKeyEvent *>(ev)->key() == Qt::Key_Escape) {
        cancelDrag();
        return true;
      }
    }
    if (ev->type() == QEvent::FocusOut && m_dragging)
      cancelDrag();
    return false;
  }

private:
  QString tabKey(int idx) const
  {
    const auto data = m_tabs->tabData(idx).toMap();
    const QString doc = data.value(QStringLiteral("dockDocument")).toString();
    return doc.isEmpty() ? data.value(QStringLiteral("document")).toString() : doc;
  }

  void updateOverlay(const QPoint &globalPos)
  {
    const DropZone z = computeDropZone(m_docs->dockHost(), globalPos,
                                       m_docs->isDocumentInDockHost(m_pressDocId));
    if (z.kind == DropZone::Kind::None || !z.globalRect.isValid()) {
      if (m_overlay)
        m_overlay->hide();
      return;
    }
    if (!m_overlay) {
      m_overlay = new QLabel();
      m_overlay->setWindowFlags(Qt::ToolTip | Qt::FramelessWindowHint |
                                Qt::WindowTransparentForInput);
      m_overlay->setAttribute(Qt::WA_ShowWithoutActivating);
      m_overlay->setAlignment(Qt::AlignCenter);
      PaleoTheme::styleDropZoneOverlay(m_overlay);
    }
    m_overlay->setText(z.label);
    m_overlay->setGeometry(z.globalRect);
    m_overlay->show();
    m_overlay->raise();
  }

  void cancelDrag()
  {
    m_dragging = false;
    m_pressDocId.clear();
    if (m_overlay)
      m_overlay->hide();
  }

  QPointer<WorkspaceDockDocuments> m_docs;
  QPointer<QTabBar> m_tabs;
  QPointer<QLabel> m_overlay;
  QString m_pressDocId;
  QPoint m_pressGlobal;
  bool m_dragging = false;
};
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
            if (m_nativeDockMode) {
              handleNativeViewCloseRequested(id);
              return;
            }
            if (m_documents.contains(id))
              closeDocument(id, false);
          });
  connect(m_dockHost, &paleo::docking::DockHost::viewClosed, this,
          [this](const QString &id) {
            if (m_nativeDockMode)
              handleNativeViewClosed(id);
          });
  connect(m_dockHost, &paleo::docking::DockHost::focusedViewChanged, this,
          [this](const QString &id) {
            if (m_nativeDockMode) {
              handleNativeFocusedViewChanged(id);
              return;
            }
            if (m_activeViewTracker && m_activeViewTracker->contains(id))
              m_activeViewTracker->setActiveView(id);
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
  connect(m_dockHost, &paleo::docking::DockHost::tabContextMenuRequested, this,
          [this](const QString &id, const QPoint &globalPos) {
            if (m_nativeDockMode) {
              handleNativeTabContextMenu(id, globalPos);
              return;
            }
            // 本连接使 DockHost 的 receivers()==0 兜底失效，非原生模式必须自行弹菜单，
            // 否则 legacy 停靠标签右键完全没有菜单（浮出/分屏的文档无法关闭或还原）。
            if (!m_dockHost)
              return;
            QMenu *menu = m_dockHost->buildTabContextMenu(id, m_dockHost);
            if (!menu)
              return;
            if (m_tabMenuExtender && m_documents.contains(id)) {
              menu->addSeparator();
              m_tabMenuExtender(id, menu);
            }
            menu->setAttribute(Qt::WA_DeleteOnClose);
            menu->popup(globalPos);
          });
  if (m_nativeDockMode) {
    removeTabDragHandler();
    if (m_tabs) m_tabs->setVisible(false);
  } else {
    installTabDragHandler();
  }
}

void WorkspaceDockDocuments::installTabDragHandler()
{
  if (!m_tabs || m_tabDragFilter)
    return;
  auto *filter = new TabBarDockDragFilter(this, m_tabs);
  m_tabs->installEventFilter(filter);
  m_tabDragFilter = filter;
}

void WorkspaceDockDocuments::ensureWorkspaceBaseVisible(const QString &movedId)
{
  if (!m_tabs || !m_host.showPage)
    return;
  // 只有被移动的文档就是当前标签时才需要回退到主画布；移动非当前标签不抢走当前视图。
  const int movedIdx = indexOf(movedId);
  if (movedIdx < 0 || m_tabs->currentIndex() != movedIdx)
    return;
  // 与 routeCurrent 的页面规则一致：预览文档属于数据管理页，数据页上的文档不切 compose。
  const auto movedData = m_tabs->tabData(movedIdx).toMap();
  if (movedData.value(QStringLiteral("document")).toString().startsWith(
          QLatin1String("preview:")))
    return;
  if (m_host.currentPage && m_host.currentPage() == QLatin1String("data"))
    return;
  int composeIdx = -1;
  for (int i = 0; i < m_tabs->count(); ++i) {
    if (m_tabs->tabData(i).toMap().value(QStringLiteral("surface")).toString() ==
        QLatin1String("compose")) {
      composeIdx = i;
      break;
    }
  }
  if (composeIdx < 0)
    return;
  QScopedValueRollback<bool> routing(m_routing, true);
  {
    const QSignalBlocker block(m_tabs);
    m_tabs->setCurrentIndex(composeIdx);
  }
  m_host.showPage(QStringLiteral("compose"));
}

bool WorkspaceDockDocuments::floatDocument(const QString &name, const QRect &globalGeometry)
{
  if (!m_dockHost)
    return false;
  if (m_nativeDockMode)
    return floatView(name, globalGeometry);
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
  const bool ok = m_dockHost->floatView(name, globalGeometry);
  if (ok) {
    ensureWorkspaceBaseVisible(name);
    emit openViewsChanged();
  }
  return ok;
}

bool WorkspaceDockDocuments::splitDocument(const QString &name, paleo::docking::DockSide side)
{
  if (!m_dockHost)
    return false;
  if (m_nativeDockMode)
    return splitView(name, side);
  auto it = m_documents.find(name);
  if (it == m_documents.end() || !it->content)
    return false;
  const QString refId = m_dockHost->hasView(QStringLiteral("surface:workspace"))
                            ? QStringLiteral("surface:workspace")
                            : (m_dockHost->viewIds().isEmpty() ? QString()
                                                               : m_dockHost->viewIds().first());
  QWidget *content = it->content.data();
  const QString title = it->baseTitle.isEmpty() ? name : it->baseTitle;
  bool ok = false;
  if (!it->inDockHost) {
    m_stack->removeWidget(content);
    content->setParent(nullptr);
    content->show();
    it->inDockHost = true;
    ok = refId.isEmpty()
             ? m_dockHost->addView(name, title, content, {}, true, false, true, true)
             : m_dockHost->splitNewView(name, title, content, refId, side, {}, true, false);
    if (!ok) {
      it->inDockHost = false;
      m_stack->addWidget(content);
      return false;
    }
  } else {
    ok = refId.isEmpty() ? m_dockHost->dockViewToCenter(name)
                         : m_dockHost->splitView(name, refId, side);
  }
  if (ok) {
    if (!refId.isEmpty() && side != paleo::docking::DockSide::Center)
      (void)m_dockHost->setSplitRatio(refId, name, 0.5);
    ensureWorkspaceBaseVisible(name);
    emit openViewsChanged();
  }
  return ok;
}

bool WorkspaceDockDocuments::redockDocument(const QString &name)
{
  if (m_nativeDockMode && m_dockHost) {
    if (!m_dockHost->hasView(name)) return false;
    const bool ok = m_dockHost->dockViewToCenter(name);
    if (ok) emit openViewsChanged();
    return ok;
  }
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
  const bool ok = selectAndActivate(indexOf(name));
  emit openViewsChanged();
  return ok;
}

void WorkspaceDockDocuments::redockAllDocuments()
{
  if (m_nativeDockMode && m_dockHost) {
    m_dockHost->resetLayoutToTabs();
    emit openViewsChanged();
    return;
  }
  redockAllFromHost();
  emit openViewsChanged();
}

bool WorkspaceDockDocuments::hasAnyDockedDocuments() const
{
  if (m_nativeDockMode && m_dockHost)
    return m_dockHost->viewIds().size() > 1;
  for (auto it = m_documents.cbegin(); it != m_documents.cend(); ++it) {
    if (it->inDockHost)
      return true;
  }
  return false;
}

void WorkspaceDockDocuments::setTabContextMenuExtender(
    std::function<void(const QString &id, QMenu *menu)> extender)
{
  m_tabMenuExtender = std::move(extender);
}

QMenu *WorkspaceDockDocuments::buildTabContextMenu(const QString &id, QWidget *parent)
{
  if (!m_dockHost)
    return nullptr;
  const bool isDoc = !id.isEmpty() && m_documents.contains(id);
  const bool anyDocked = hasAnyDockedDocuments();
  if (!isDoc && !anyDocked)
    return nullptr;

  auto *menu = new QMenu(parent);
  if (isDoc) {
    QAction *splitRight = menu->addAction(tr("向右分屏"));
    splitRight->setObjectName(QStringLiteral("tabSplitRightAction"));
    connect(splitRight, &QAction::triggered, this,
            [this, id] { (void)splitDocument(id, paleo::docking::DockSide::Right); });

    QAction *splitBottom = menu->addAction(tr("向下分屏"));
    splitBottom->setObjectName(QStringLiteral("tabSplitBottomAction"));
    connect(splitBottom, &QAction::triggered, this,
            [this, id] { (void)splitDocument(id, paleo::docking::DockSide::Bottom); });

    QAction *splitLeft = menu->addAction(tr("向左分屏"));
    splitLeft->setObjectName(QStringLiteral("tabSplitLeftAction"));
    connect(splitLeft, &QAction::triggered, this,
            [this, id] { (void)splitDocument(id, paleo::docking::DockSide::Left); });

    menu->addSeparator();
    const bool docked = isDocumentInDockHost(id);
    const bool floating = isDocumentFloating(id);
    if (docked) {
      QAction *redockAct = menu->addAction(tr("停回标签栏"));
      redockAct->setObjectName(QStringLiteral("tabRedockAction"));
      connect(redockAct, &QAction::triggered, this, [this, id] { (void)redockDocument(id); });
    }
    if (!floating) {
      QAction *floatAct = menu->addAction(tr("移至独立窗口"));
      floatAct->setObjectName(QStringLiteral("tabFloatAction"));
      connect(floatAct, &QAction::triggered, this, [this, id] { (void)floatDocument(id); });
    }
    if (m_tabMenuExtender) {
      menu->addSeparator();
      m_tabMenuExtender(id, menu);
    }
    if (anyDocked) {
      menu->addSeparator();
      QAction *redockAll = menu->addAction(tr("全部合并为标签"));
      redockAll->setObjectName(QStringLiteral("tabRedockAllAction"));
      connect(redockAll, &QAction::triggered, this, [this] { redockAllDocuments(); });
    }
    menu->addSeparator();
    QAction *closeAct = menu->addAction(tr("关闭标签"));
    closeAct->setObjectName(QStringLiteral("tabCloseAction"));
    connect(closeAct, &QAction::triggered, this, [this, id] { (void)closeDocument(id, true); });
  } else {
    QAction *redockAll = menu->addAction(tr("全部合并为标签"));
    redockAll->setObjectName(QStringLiteral("tabRedockAllAction"));
    connect(redockAll, &QAction::triggered, this, [this] { redockAllDocuments(); });
  }
  return menu;
}

void WorkspaceDockDocuments::showTabContextMenu(const QString &id, const QPoint &globalPos)
{
  QMenu *menu = buildTabContextMenu(id, m_tabs);
  if (!menu)
    return;
  menu->setAttribute(Qt::WA_DeleteOnClose);
  menu->exec(globalPos);
}

bool WorkspaceDockDocuments::handleTabDropAtGlobalPos(const QString &name, const QPoint &globalPos)
{
  if (!m_dockHost || !m_documents.contains(name))
    return false;
  const DropZone z = computeDropZone(m_dockHost, globalPos, isDocumentInDockHost(name));
  switch (z.kind) {
  case DropZone::Kind::Float:
    return floatDocument(name, QRect(globalPos - QPoint(120, 20), QSize(960, 640)));
  case DropZone::Kind::Right:
    return splitDocument(name, paleo::docking::DockSide::Right);
  case DropZone::Kind::Left:
    return splitDocument(name, paleo::docking::DockSide::Left);
  case DropZone::Kind::Bottom:
    return splitDocument(name, paleo::docking::DockSide::Bottom);
  case DropZone::Kind::Top:
    return splitDocument(name, paleo::docking::DockSide::Top);
  case DropZone::Kind::Center:
    return redockDocument(name);
  case DropZone::Kind::None:
    return false;
  }
  return false;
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
  if (m_nativeDockMode) {
    // 工程关闭后宿主无任何视图，ADS 仍返回合法但空的 XML；返回空载荷以免覆盖已保存布局。
    if (m_dockHost->viewIds().isEmpty()) return {};
    const QByteArray adsState = m_dockHost->saveLayout();
    if (adsState.isEmpty()) return {};
    QByteArray payload;
    QDataStream out(&payload, QIODevice::WriteOnly);
    out << kDockLayoutMagic << kNativeDockLayoutVersion << adsState << effectiveNativeFocusedId();
    return payload;
  }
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
  // 先只读取并校验 magic/version；无效时按模式回退，不触碰后续负载。
  QDataStream in(state);
  quint32 magic = 0;
  quint32 version = 0;
  in >> magic >> version;
  if (in.status() != QDataStream::Ok || magic != kDockLayoutMagic) {
    if (!m_nativeDockMode)
      redockAllFromHost();
    return false;
  }
  if (m_nativeDockMode) {
    auto finalizeNativeRestore = [this](const QString &preferredFocus) {
      // 主画布保护：若已登记 surface:compose，恢复后确保主地图未丢失或被隐藏。
      const QString composeId = QStringLiteral("surface:compose");
      if (const auto sit = m_surfaces.constFind(QStringLiteral("compose"));
          sit != m_surfaces.cend() && sit->content) {
        if (!m_dockHost->hasView(composeId))
          ensureSurfaceInDockHost(QStringLiteral("compose"), sit->pageId, sit->title);
        else if (!m_dockHost->viewState(composeId).open)  // 同组非当前标签不算缺失，避免抢走焦点
          m_dockHost->activateView(composeId);
      }
      const QString hostFocus = m_dockHost->focusedViewId();
      if (!preferredFocus.isEmpty() && m_dockHost->hasView(preferredFocus)) {
        m_dockHost->activateView(preferredFocus);
        m_nativeFocusedViewId = preferredFocus;
      } else if (!hostFocus.isEmpty() && m_dockHost->hasView(hostFocus)) {
        m_nativeFocusedViewId = hostFocus;
      } else if (m_nativeFocusedViewId.isEmpty() || !m_dockHost->hasView(m_nativeFocusedViewId)) {
        m_nativeFocusedViewId.clear();
      }
      const QString fid = effectiveNativeFocusedId();
      m_nativeFocusedViewId = fid;
      if (m_activeViewTracker && !fid.isEmpty() && m_activeViewTracker->contains(fid))
        m_activeViewTracker->setActiveView(fid);
      emit openViewsChanged();
    };
    if (version == kNativeDockLayoutVersion) {
      // 先完整解析并校验 adsState 与 savedFocus，成功后才修改界面。
      QByteArray adsState;
      if (!readBoundedByteArray(in, adsState) || adsState.isEmpty()) return false;
      QString savedFocus;
      if (!in.atEnd() && !readBoundedString(in, savedFocus)) return false;
      if (!m_dockHost->restoreLayout(adsState)) return false;
      finalizeNativeRestore(savedFocus);
      return true;
    }
    if (version == kDockLayoutVersion) {
      // v1 布局向原生 DockHost v2 兼容迁移：优先还原 ADS 状态，失败时按 splitIds/floatingIds 重建。
      QStringList floatingIds;
      QStringList splitIds;
      QByteArray adsState;
      if (!readBoundedStringList(in, floatingIds) || !readBoundedStringList(in, splitIds) ||
          !readBoundedByteArray(in, adsState))
        return false;
      bool restored = !adsState.isEmpty() && m_dockHost->restoreLayout(adsState);
      if (!restored) {
        bool anyKnown = false;
        for (const QString &id : std::as_const(splitIds)) anyKnown |= m_dockHost->hasView(id);
        for (const QString &id : std::as_const(floatingIds)) anyKnown |= m_dockHost->hasView(id);
        if (!anyKnown) return false;
        m_dockHost->resetLayoutToTabs();
        const QString anchor = m_dockHost->hasView(QStringLiteral("surface:compose"))
                                   ? QStringLiteral("surface:compose")
                                   : m_dockHost->viewIds().value(0);
        for (const QString &id : std::as_const(splitIds)) {
          if (m_dockHost->hasView(id) && id != anchor)
            m_dockHost->splitView(id, anchor, paleo::docking::DockSide::Right);
        }
        for (const QString &id : std::as_const(floatingIds)) {
          if (m_dockHost->hasView(id)) m_dockHost->floatView(id);
        }
      }
      finalizeNativeRestore({});
      return true;
    }
    return false;
  }
  if (version != kDockLayoutVersion) {
    redockAllFromHost();
    return false;
  }
  // 先完整解析并校验整个负载，全部成功后才修改界面。
  QStringList floatingIds;
  QStringList splitIds;
  QByteArray adsState;
  if (!readBoundedStringList(in, floatingIds) || !readBoundedStringList(in, splitIds) ||
      !readBoundedByteArray(in, adsState) || adsState.isEmpty()) {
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

bool WorkspaceDockDocuments::restoreDockLayoutWithFallback(const QList<QByteArray> &candidates)
{
  if (!m_dockHost) return false;
  bool triedAny = false;
  for (const QByteArray &state : candidates) {
    if (state.isEmpty()) continue;
    triedAny = true;
    if (restoreDockLayout(state)) return true;
  }
  if (!triedAny) return false;
  // 所有候选布局均版本不匹配或损坏：静默安全回退到默认标签布局，绝不丢主画布。
  if (m_nativeDockMode) {
    m_dockHost->resetLayoutToTabs();
    const QString composeId = QStringLiteral("surface:compose");
    if (const auto sit = m_surfaces.constFind(QStringLiteral("compose"));
        sit != m_surfaces.cend() && sit->content) {
      if (!m_dockHost->hasView(composeId))
        ensureSurfaceInDockHost(QStringLiteral("compose"), sit->pageId, sit->title);
      m_dockHost->activateView(composeId);
      m_nativeFocusedViewId = composeId;
    } else {
      m_nativeFocusedViewId = effectiveNativeFocusedId();
    }
    if (m_activeViewTracker && !m_nativeFocusedViewId.isEmpty() &&
        m_activeViewTracker->contains(m_nativeFocusedViewId)) {
      m_activeViewTracker->setActiveView(m_nativeFocusedViewId);
    }
    emit openViewsChanged();
  } else {
    redockAllFromHost();
  }
  return false;
}

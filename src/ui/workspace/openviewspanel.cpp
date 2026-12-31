// 层：视图
#include "ui/workspace/openviewspanel.h"

#include "linkage/viewlinkagehub.h"
#include "services/workspace/viewdescriptor.h"
#include "ui/docking/dockhost.h"
#include "ui/paleoicons.h"
#include "ui/paleotheme.h"
#include "ui/workspacedockdocuments.h"

#include <QAction>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QListWidget>
#include <QMenu>
#include <QSignalBlocker>
#include <QToolButton>
#include <QVBoxLayout>

namespace {

constexpr int kRowHeight = 28;
constexpr int kHeaderHeight = 26;
constexpr int kIconPx = 16;

constexpr int kRoleDocId = Qt::UserRole;
constexpr int kRoleSurface = Qt::UserRole + 1;
constexpr int kRoleClosable = Qt::UserRole + 2;
constexpr int kRoleFloating = Qt::UserRole + 3;

QString channelShortLabel(paleo::workspace::LinkageChannel ch) {
  switch (ch) {
  case paleo::workspace::LinkageChannel::A:
    return QStringLiteral("A");
  case paleo::workspace::LinkageChannel::B:
    return QStringLiteral("B");
  case paleo::workspace::LinkageChannel::C:
    return QStringLiteral("C");
  case paleo::workspace::LinkageChannel::None:
    return QString();
  }
  return QString();
}

} // namespace

OpenViewsPanel::OpenViewsPanel(WorkspaceDockDocuments *documents,
                               paleo::workspace::ViewLinkageHub *linkageHub,
                               QWidget *parent)
    : QWidget(parent) {
  setObjectName(QStringLiteral("openViewsPanel"));
  const auto &t = PaleoTheme::tokens();

  auto *root = new QVBoxLayout(this);
  root->setContentsMargins(0, 0, 0, 0);
  root->setSpacing(0);

  auto *header = new QWidget(this);
  header->setObjectName(QStringLiteral("openViewsHeader"));
  header->setFixedHeight(kHeaderHeight);
  auto *hl = new QHBoxLayout(header);
  hl->setContentsMargins(t.spacingSm, 0, t.spacingXs, 0);
  hl->setSpacing(t.spacingXs);

  m_countLabel = new QLabel(tr("无已打开视图"), header);
  m_countLabel->setObjectName(QStringLiteral("openViewsCountLabel"));
  m_countLabel->setFont(PaleoTheme::bodyFont(t.labelPt));
  m_countLabel->setForegroundRole(QPalette::PlaceholderText);
  hl->addWidget(m_countLabel, 1);

  m_redockAllBtn = new QToolButton(header);
  m_redockAllBtn->setObjectName(QStringLiteral("openViewsRedockAllBtn"));
  m_redockAllBtn->setAutoRaise(true);
  m_redockAllBtn->setText(tr("收回"));
  m_redockAllBtn->setFont(PaleoTheme::bodyFont(t.labelPt));
  m_redockAllBtn->setEnabled(false);
  m_redockAllBtn->setToolTip(tr("当前没有浮窗视图可收回"));
  connect(m_redockAllBtn, &QToolButton::clicked, this, [this] {
    if (!m_docs)
      return;
    for (const auto &v : m_docs->openViews()) {
      if (!v.floating)
        continue;
      if (!v.id.isEmpty())
        (void)m_docs->redockDocument(v.id);
      else if (!v.surface.isEmpty() && m_docs->isNativeDockMode())
        (void)m_docs->redockDocument(QStringLiteral("surface:") + v.surface);
    }
    refresh();
  });
  hl->addWidget(m_redockAllBtn);

  m_closeOthersBtn = new QToolButton(header);
  m_closeOthersBtn->setObjectName(QStringLiteral("openViewsCloseOthersBtn"));
  m_closeOthersBtn->setAutoRaise(true);
  m_closeOthersBtn->setText(tr("关其他"));
  m_closeOthersBtn->setFont(PaleoTheme::bodyFont(t.labelPt));
  m_closeOthersBtn->setEnabled(false);
  m_closeOthersBtn->setToolTip(tr("没有其他可关闭的视图"));
  connect(m_closeOthersBtn, &QToolButton::clicked, this, [this] {
    if (!m_docs)
      return;
    const auto snapshot = m_docs->openViews();
    for (const auto &v : snapshot) {
      if (!v.active && v.closable && !v.id.isEmpty())
        (void)m_docs->closeDocument(v.id, true);
      else if (!v.active && v.closable && v.id.isEmpty() && !v.surface.isEmpty() &&
               m_docs->isNativeDockMode())
        (void)m_docs->closeView(QStringLiteral("surface:") + v.surface, true);
    }
    refresh();
  });
  hl->addWidget(m_closeOthersBtn);

  root->addWidget(header);

  m_list = new QListWidget(this);
  m_list->setObjectName(QStringLiteral("openViewsList"));
  m_list->setAccessibleName(tr("已打开视图列表"));
  m_list->setFrameShape(QFrame::NoFrame);
  m_list->setIconSize(QSize(kIconPx, kIconPx));
  m_list->setUniformItemSizes(true);
  m_list->setContextMenuPolicy(Qt::CustomContextMenu);
  connect(m_list, &QListWidget::itemClicked, this, [this](QListWidgetItem *item) {
    if (!item || !m_docs || !(item->flags() & Qt::ItemIsEnabled))
      return;
    const QString id = item->data(kRoleDocId).toString();
    const QString surface = item->data(kRoleSurface).toString();
    if (m_docs->activateOpenView(id, surface))
      emit viewActivated(id, surface);
  });
  connect(m_list, &QListWidget::customContextMenuRequested, this,
          &OpenViewsPanel::showContextMenu);
  root->addWidget(m_list, 1);

  setDocuments(documents);
  setLinkageHub(linkageHub);
}

void OpenViewsPanel::setDocuments(WorkspaceDockDocuments *documents) {
  if (m_docs == documents) {
    refresh();
    return;
  }
  if (m_docsConn) { QObject::disconnect(m_docsConn); m_docsConn = {}; }
  if (m_docClosedConn) { QObject::disconnect(m_docClosedConn); m_docClosedConn = {}; }
  if (m_curConn) { QObject::disconnect(m_curConn); m_curConn = {}; }
  m_docs = documents;
  if (m_docs) {
    m_docsConn = connect(m_docs, &WorkspaceDockDocuments::openViewsChanged, this,
                         &OpenViewsPanel::refresh);
    m_docClosedConn = connect(m_docs, &WorkspaceDockDocuments::documentClosed, this,
                              [this](const QString &) { refresh(); });
    m_curConn = connect(m_docs, &WorkspaceDockDocuments::currentChanged, this,
                        [this](const QString &) { refresh(); });
  }
  refresh();
}

void OpenViewsPanel::setLinkageHub(paleo::workspace::ViewLinkageHub *hub) {
  if (m_linkageHub == hub)
    return;
  if (m_hubConn) { QObject::disconnect(m_hubConn); m_hubConn = {}; }
  m_linkageHub = hub;
  if (m_linkageHub) {
    m_hubConn = connect(m_linkageHub, &paleo::workspace::ViewLinkageHub::viewChannelChanged,
                        this, [this](const QString &, paleo::workspace::LinkageChannel) {
                          refresh();
                        });
  }
  refresh();
}

int OpenViewsPanel::viewCount() const {
  return m_docs ? static_cast<int>(m_docs->openViews().size()) : 0;
}

QIcon OpenViewsPanel::iconForViewType(const QString &viewTypeId, const QString &surface) const {
  using namespace paleo::workspace;
  if (surface == QLatin1String("compose") || viewTypeId == QLatin1String(ViewTypeIds::kMap2D))
    return PaleoIcons::qgisTheme(QStringLiteral("mIconPolygonLayer.svg"));
  if (viewTypeId == QLatin1String(ViewTypeIds::kSeismic3D))
    return PaleoIcons::qgisTheme(QStringLiteral("mIconRasterLayer.svg"));
  if (viewTypeId == QLatin1String(ViewTypeIds::kSeismicSection))
    return PaleoIcons::shellIcon(QStringLiteral("misc/wave"), kIconPx);
  if (viewTypeId == QLatin1String(ViewTypeIds::kWellSection) ||
      viewTypeId == QLatin1String(ViewTypeIds::kWellComposite))
    return PaleoIcons::shellIcon(QStringLiteral("misc/function-curve"), kIconPx);
  if (viewTypeId == QLatin1String(ViewTypeIds::kDashboard))
    return PaleoIcons::shellIcon(QStringLiteral("misc/library"), kIconPx);
  return PaleoIcons::qgisTheme(QStringLiteral("mActionOpenTable.svg"));
}

QString OpenViewsPanel::channelBadgeFor(const QString &id,
                                        const QString &surface,
                                        QWidget *content) const {
  if (!m_linkageHub)
    return {};
  QString instanceId = content ? content->property("paleo.viewInstanceId").toString() : QString();
  if (instanceId.isEmpty())
    instanceId = !id.isEmpty() ? id : (surface.isEmpty() ? QString() : QStringLiteral("surface.") + surface);
  if (instanceId.isEmpty())
    return {};
  return channelShortLabel(m_linkageHub->viewChannel(instanceId));
}

void OpenViewsPanel::updateHeaderActions(int totalCount, int closableOtherCount, int floatingCount) {
  if (m_countLabel) {
    m_countLabel->setText(totalCount > 0 ? tr("已打开 %1 个").arg(totalCount) : tr("无已打开视图"));
  }
  if (m_redockAllBtn) {
    m_redockAllBtn->setEnabled(floatingCount > 0);
    m_redockAllBtn->setToolTip(floatingCount > 0 ? tr("把 %1 个浮窗视图收回主窗口").arg(floatingCount)
                                                 : tr("当前没有浮窗视图可收回"));
  }
  if (m_closeOthersBtn) {
    m_closeOthersBtn->setEnabled(closableOtherCount > 0);
    m_closeOthersBtn->setToolTip(closableOtherCount > 0
                                     ? tr("关闭除当前视图外的 %1 个可关闭视图").arg(closableOtherCount)
                                     : tr("没有其他可关闭的视图"));
  }
}

void OpenViewsPanel::refresh() {
  if (!m_list)
    return;
  const QSignalBlocker block(m_list);
  m_list->clear();
  if (!m_docs) {
    updateHeaderActions(0, 0, 0);
    return;
  }

  const auto views = m_docs->openViews();
  if (views.isEmpty()) {
    auto *empty = new QListWidgetItem(tr("尚未打开视图"), m_list);
    empty->setFlags(Qt::NoItemFlags);
    empty->setSizeHint(QSize(0, kRowHeight));
    PaleoTheme::setItemTextColor(empty, PaleoTheme::ItemTextColor::Muted);
    updateHeaderActions(0, 0, 0);
    return;
  }

  int closableOthers = 0;
  int floatingCount = 0;
  QListWidgetItem *activeItem = nullptr;
  for (const auto &v : views) {
    if (v.floating)
      ++floatingCount;
    if (!v.active && v.closable && (!v.id.isEmpty() || m_docs->isNativeDockMode()))
      ++closableOthers;

    QString label = v.title.isEmpty() ? (v.id.isEmpty() ? v.surface : v.id) : v.title;
    QStringList badges;
    if (v.dirty)
      badges.append(tr("未保存"));
    if (v.readOnly)
      badges.append(tr("只读"));
    if (v.floating)
      badges.append(tr("浮窗"));
    const QString ch = channelBadgeFor(v.id, v.surface, v.content);
    if (!ch.isEmpty())
      badges.append(ch);
    const QString display = badges.isEmpty()
                                ? label
                                : tr("%1  [%2]").arg(label, badges.join(QStringLiteral("·")));
    auto *it = new QListWidgetItem(iconForViewType(v.viewTypeId, v.surface), display, m_list);
    it->setData(kRoleDocId, v.id);
    it->setData(kRoleSurface, v.surface);
    // 原生模式下常驻面（surface:data / surface:correlation）以空 id 列出，按 closable 决定可否关闭。
    it->setData(kRoleClosable, v.closable && (!v.id.isEmpty() || m_docs->isNativeDockMode()));
    it->setData(kRoleFloating, v.floating);
    it->setSizeHint(QSize(0, kRowHeight));
    it->setToolTip(badges.isEmpty() ? label : label + QLatin1Char('\n') + badges.join(QStringLiteral(" / ")));
    if (v.active)
      activeItem = it;
  }
  if (activeItem)
    m_list->setCurrentItem(activeItem);
  updateHeaderActions(static_cast<int>(views.size()), closableOthers, floatingCount);
}

void OpenViewsPanel::showContextMenu(const QPoint &pos) {
  if (!m_list || !m_docs)
    return;
  QListWidgetItem *item = m_list->itemAt(pos);
  if (!item || !(item->flags() & Qt::ItemIsEnabled))
    return;
  const QString id = item->data(kRoleDocId).toString();
  const QString surface = item->data(kRoleSurface).toString();
  const bool closable = item->data(kRoleClosable).toBool();
  const bool floating = item->data(kRoleFloating).toBool();

  QMenu menu(this);
  menu.setToolTipsVisible(true);
  QAction *activateAct = menu.addAction(tr("切换到此视图"));
  connect(activateAct, &QAction::triggered, this, [this, id, surface] {
    if (m_docs && m_docs->activateOpenView(id, surface))
      emit viewActivated(id, surface);
  });

  menu.addSeparator();
  QAction *splitRight = menu.addAction(tr("向右分屏"));
  QAction *splitDown = menu.addAction(tr("向下分屏"));
  QAction *floatAct = menu.addAction(floating ? tr("停回主窗口") : tr("浮窗显示"));
  const QString viewId = !id.isEmpty() ? id : (surface.isEmpty() ? QString() : QStringLiteral("surface:") + surface);
  const bool nativeMode = m_docs->isNativeDockMode();
  const bool canLayout = m_docs->dockHost() != nullptr && (nativeMode ? !viewId.isEmpty() : !id.isEmpty());
  splitRight->setEnabled(canLayout && (!nativeMode || m_docs->count() > 1));
  splitDown->setEnabled(canLayout && (!nativeMode || m_docs->count() > 1));
  floatAct->setEnabled(canLayout);
  if (!canLayout) {
    const QString why = id.isEmpty() ? tr("固定主视图不支持分屏或浮窗操作") : tr("停靠宿主未就绪");
    splitRight->setToolTip(why);
    splitDown->setToolTip(why);
    floatAct->setToolTip(why);
  }
  connect(splitRight, &QAction::triggered, this, [this, viewId] {
    if (m_docs) { (void)m_docs->splitView(viewId, paleo::docking::DockSide::Right); refresh(); }
  });
  connect(splitDown, &QAction::triggered, this, [this, viewId] {
    if (m_docs) { (void)m_docs->splitView(viewId, paleo::docking::DockSide::Bottom); refresh(); }
  });
  connect(floatAct, &QAction::triggered, this, [this, viewId, floating] {
    if (!m_docs)
      return;
    if (floating)
      (void)m_docs->redockDocument(viewId);
    else
      (void)m_docs->floatView(viewId);
    refresh();
  });

  menu.addSeparator();
  QAction *closeAct = menu.addAction(tr("关闭视图"));
  closeAct->setEnabled(closable);
  if (!closable)
    closeAct->setToolTip(tr("主地图视图不可关闭"));
  connect(closeAct, &QAction::triggered, this, [this, id, viewId, nativeMode] {
    if (!m_docs)
      return;
    if (nativeMode)
      (void)m_docs->closeView(viewId, true);
    else
      (void)m_docs->closeDocument(id, true);
    refresh();
  });

  menu.exec(m_list->mapToGlobal(pos));
}

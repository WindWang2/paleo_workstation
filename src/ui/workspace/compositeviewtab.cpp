// 层：视图
#include "ui/workspace/compositeviewtab.h"
#include "ui/host/ipaleoview.h"

#include "services/workspace/viewdescriptor.h"
#include "ui/docking/dockhost.h"
#include "ui/paleoicons.h"
#include "ui/paleotheme_tokens.h"
#include "ui/workspace/dragsplitoverlay.h"
#include "ui/workspace/workspacestatusbar.h"

#include <QApplication>
#include <QDragEnterEvent>
#include <QDragLeaveEvent>
#include <QDragMoveEvent>
#include <QDropEvent>
#include <QHBoxLayout>
#include <QLabel>
#include <QMimeData>
#include <QMouseEvent>
#include <QPainter>
#include <QResizeEvent>
#include <QSignalBlocker>
#include <QSplitter>
#include <QStackedWidget>
#include <QTabBar>
#include <QToolButton>
#include <QVBoxLayout>

using namespace paleo::workspace;

namespace {

// Minimal 24px pane header painting a crisp 2px focus top line via QPainter (zero raw QSS px).
class PaneHeaderWidget final : public QWidget {
public:
  explicit PaneHeaderWidget(QWidget *parent = nullptr) : QWidget(parent) {
    setFixedHeight(CompositeViewTab::kPaneHeaderHeight);
    setAutoFillBackground(false);
  }

  void setFocused(bool focused) {
    if (m_focused == focused) {
      return;
    }
    m_focused = focused;
    update();
  }

protected:
  void paintEvent(QPaintEvent *) override {
    const auto &t = PaleoTheme::tokens();
    QPainter p(this);
    p.fillRect(rect(), m_focused ? t.surface : t.surfaceAlt);
    p.fillRect(0, height() - 1, width(), 1, t.border);
    if (m_focused) {
      p.fillRect(0, 0, width(), 2, t.primaryText);
    }
  }

private:
  bool m_focused = false;
};

QString friendlyViewTitle(const QString &viewTypeId) {
  if (viewTypeId == QLatin1String(ViewTypeIds::kMap2D)) {
    return CompositeViewTab::tr("2D 地图");
  }
  if (viewTypeId == QLatin1String(ViewTypeIds::kSeismic3D)) {
    return CompositeViewTab::tr("三维地震");
  }
  if (viewTypeId == QLatin1String(ViewTypeIds::kSeismicSection)) {
    return CompositeViewTab::tr("地震剖面");
  }
  if (viewTypeId == QLatin1String(ViewTypeIds::kWellComposite)) {
    return CompositeViewTab::tr("单井柱状图");
  }
  if (viewTypeId == QLatin1String(ViewTypeIds::kWellSection)) {
    return CompositeViewTab::tr("连井剖面");
  }
  if (viewTypeId == QLatin1String(ViewTypeIds::kStratigraphyCorr)) {
    return CompositeViewTab::tr("地层对比");
  }
  if (viewTypeId == QLatin1String(ViewTypeIds::kTable)) {
    return CompositeViewTab::tr("属性表");
  }
  return viewTypeId;
}

DataItemRef decodeDragPayload(const QByteArray &bytes, QString *outAssetType) {
  const QString raw = QString::fromUtf8(bytes);
  const QStringList parts = raw.split(QLatin1Char('\n'));
  if (outAssetType) {
    *outAssetType = parts.size() >= 2 ? parts.at(1) : QString();
  }
  if (parts.isEmpty()) {
    return {};
  }
  const auto res = DataItemRef::fromCanonicalKey(parts.first());
  return res ? res.value() : DataItemRef{};
}

QString dropCaption(DragSplitOverlay::DropZone zone, bool compatible) {
  switch (zone) {
  case DragSplitOverlay::DropZone::CenterOverlay:
    return compatible ? CompositeViewTab::tr("叠加到当前视图")
                      : CompositeViewTab::tr("不支持叠加该类型，拖至边缘可拆分");
  case DragSplitOverlay::DropZone::SplitLeft:
    return CompositeViewTab::tr("向左拆分打开");
  case DragSplitOverlay::DropZone::SplitRight:
    return CompositeViewTab::tr("向右拆分打开");
  case DragSplitOverlay::DropZone::SplitTop:
    return CompositeViewTab::tr("向上拆分打开");
  case DragSplitOverlay::DropZone::SplitBottom:
    return CompositeViewTab::tr("向下拆分打开");
  case DragSplitOverlay::DropZone::None:
    return {};
  }
  return {};
}

} // namespace

CompositeViewTab::CompositeViewTab(QWidget *parent) : QWidget(parent) {
  setObjectName(QStringLiteral("compositeViewTab"));
  auto *rootLay = new QVBoxLayout(this);
  rootLay->setContentsMargins(0, 0, 0, 0);
  rootLay->setSpacing(0);

  m_modeStack = new QStackedWidget(this);
  rootLay->addWidget(m_modeStack, 1);

  m_splitPage = new QWidget(m_modeStack);
  m_splitPageLayout = new QVBoxLayout(m_splitPage);
  m_splitPageLayout->setContentsMargins(0, 0, 0, 0);
  m_splitPageLayout->setSpacing(0);
  m_splitHost = new paleo::docking::DockHost(m_splitPage);
  m_splitHost->setSingleWidgetTitleBarHidden(true);
  m_splitPageLayout->addWidget(m_splitHost, 1);
  m_modeStack->addWidget(m_splitPage);

  connect(m_splitHost, &paleo::docking::DockHost::focusedViewChanged, this,
          [this](const QString &id) { focusPane(id); });

  m_maxPage = new QWidget(m_modeStack);
  m_maxPageLayout = new QVBoxLayout(m_maxPage);
  m_maxPageLayout->setContentsMargins(0, 0, 0, 0);
  m_maxPageLayout->setSpacing(0);
  m_modeStack->addWidget(m_maxPage);

  m_narrowPage = new QWidget(m_modeStack);
  auto *narrowLay = new QVBoxLayout(m_narrowPage);
  narrowLay->setContentsMargins(0, 0, 0, 0);
  narrowLay->setSpacing(0);
  m_narrowTabs = new QTabBar(m_narrowPage);
  m_narrowTabs->setObjectName(QStringLiteral("compositeNarrowTabs"));
  m_narrowTabs->setDocumentMode(true);
  m_narrowTabs->setExpanding(false);
  m_narrowTabs->setUsesScrollButtons(true);
  m_narrowStack = new QStackedWidget(m_narrowPage);
  narrowLay->addWidget(m_narrowTabs);
  narrowLay->addWidget(m_narrowStack, 1);
  m_modeStack->addWidget(m_narrowPage);

  // 子控件接受鼠标/焦点事件后不会冒泡到 content：按获得焦点的控件反查所属窗格。
  connect(qApp, &QApplication::focusChanged, this, [this](QWidget *, QWidget *now) {
    if (now && (now == this || isAncestorOf(now))) {
      const QString paneId = now->property("paleo.paneId").toString();
      if (!paneId.isEmpty() && m_panes.contains(paneId)) {
        focusPane(paneId);
        return;
      }
      for (auto it = m_panes.cbegin(); it != m_panes.cend(); ++it) {
        if (it->container && it->container->isAncestorOf(now)) {
          focusPane(it.key());
          return;
        }
      }
    }
  });
  connect(m_narrowTabs, &QTabBar::currentChanged, this, [this](int idx) {
    if (!m_narrowMode || idx < 0) {
      return;
    }
    const QString id = m_narrowTabs->tabData(idx).toString();
    if (!id.isEmpty() && m_panes.contains(id)) {
      m_narrowStack->setCurrentWidget(m_panes.value(id).container);
      focusPane(id);
    }
  });
}

CompositeViewTab::PaneFrame CompositeViewTab::createPaneFrame(const ViewLayoutNode &leaf,
                                                              const PaneWidgetFactory &factory) {
  PaneFrame pane;
  pane.instanceId = leaf.viewInstanceId;
  pane.viewTypeId = leaf.viewTypeId;
  pane.baseTitle = friendlyViewTitle(leaf.viewTypeId);
  pane.channel = leaf.linkageChannel;

  auto *container = new QWidget(this);
  container->setObjectName(QStringLiteral("compositePane.") + leaf.viewInstanceId);
  container->setAcceptDrops(true);
  container->setProperty("paleo.paneId", leaf.viewInstanceId);
  container->installEventFilter(this);

  auto *lay = new QVBoxLayout(container);
  lay->setContentsMargins(0, 0, 0, 0);
  lay->setSpacing(0);

  auto *header = new PaneHeaderWidget(container);
  header->setObjectName(QStringLiteral("compositePaneHeader.") + leaf.viewInstanceId);
  header->setProperty("paleo.paneId", leaf.viewInstanceId);
  header->installEventFilter(this);

  auto *hLay = new QHBoxLayout(header);
  const auto &t = PaleoTheme::tokens();
  hLay->setContentsMargins(t.spacingXs + 2, 1, t.spacingXs, 1);
  hLay->setSpacing(t.spacingXs / 2);

  auto *titleLabel = new QLabel(pane.baseTitle, header);
  titleLabel->setObjectName(QStringLiteral("compositePaneTitle.") + leaf.viewInstanceId);
  titleLabel->setFont(PaleoTheme::bodyFont(t.labelPt));
  titleLabel->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
  titleLabel->setProperty("paleo.paneId", leaf.viewInstanceId);
  titleLabel->installEventFilter(this);

  auto *pill = new LinkageChannelPill(header);
  pill->setObjectName(QStringLiteral("compositePaneChannel.") + leaf.viewInstanceId);
  pill->setMaximumHeight(20);
  pill->setChannel(leaf.linkageChannel);
  connect(pill, &LinkageChannelPill::channelSelected, this, [this, id = leaf.viewInstanceId](LinkageChannel ch) {
    setPaneChannel(id, ch);
  });

  auto *maxBtn = new QToolButton(header);
  maxBtn->setObjectName(QStringLiteral("compositePaneMax.") + leaf.viewInstanceId);
  maxBtn->setIcon(PaleoIcons::maximize());
  maxBtn->setIconSize(QSize(12, 12));
  maxBtn->setToolButtonStyle(Qt::ToolButtonIconOnly);
  maxBtn->setText(QStringLiteral("⤢"));
  maxBtn->setToolTip(tr("最大化或还原此窗格"));
  maxBtn->setFixedSize(20, 20);
  maxBtn->setAutoRaise(true);
  connect(maxBtn, &QToolButton::clicked, this, [this, id = leaf.viewInstanceId] {
    toggleMaximizePane(id);
  });

  auto *closeBtn = new QToolButton(header);
  closeBtn->setObjectName(QStringLiteral("compositePaneClose.") + leaf.viewInstanceId);
  closeBtn->setIcon(PaleoIcons::shellIcon(QStringLiteral("action/close-small"), 12, false));
  closeBtn->setIconSize(QSize(12, 12));
  closeBtn->setToolButtonStyle(Qt::ToolButtonIconOnly);
  closeBtn->setText(QStringLiteral("×"));
  closeBtn->setToolTip(tr("从组合中移除此窗格"));
  closeBtn->setFixedSize(20, 20);
  closeBtn->setAutoRaise(true);
  connect(closeBtn, &QToolButton::clicked, this, [this, id = leaf.viewInstanceId] {
    if (removePane(id)) {
      emit paneClosed(id);
    }
  });

  hLay->addWidget(titleLabel, 1);
  hLay->addWidget(pill);
  hLay->addWidget(maxBtn);
  hLay->addWidget(closeBtn);
  lay->addWidget(header);

  QWidget *content = factory ? factory(leaf, container) : nullptr;
  if (!content) {
    content = new QLabel(pane.baseTitle, container);
    qobject_cast<QLabel *>(content)->setAlignment(Qt::AlignCenter);
  }
  content->setParent(container);
  content->setProperty("paleo.paneId", leaf.viewInstanceId);
  content->installEventFilter(this);
  // 视图内容区常被子控件占满（表格/画布/图形视图）：递归装过滤，点击子控件也能聚焦窗格。
  for (QWidget *child : content->findChildren<QWidget *>()) {
    if (child->property("paleo.paneId").toString().isEmpty()) {
      child->setProperty("paleo.paneId", leaf.viewInstanceId);
      child->installEventFilter(this);
    }
  }
  lay->addWidget(content, 1);

  auto *overlay = new DragSplitOverlay(container);

  pane.container = container;
  pane.header = header;
  pane.titleLabel = titleLabel;
  pane.channelPill = pill;
  pane.maxButton = maxBtn;
  pane.closeButton = closeBtn;
  pane.content = content;
  pane.overlay = overlay;
  return pane;
}

void CompositeViewTab::loadLayout(const ViewLayoutNode &root, PaneWidgetFactory factory) {
  if (!root.isValid()) {
    return;
  }
  detachAllPaneContainers();
  const QStringList oldIds = m_panes.keys();
  for (const QString &id : oldIds) {
    clearPaneEntry(id);
  }

  m_layout = root;
  m_hasLayout = true;
  m_maximizedPaneId.clear();

  const QStringList ids = m_layout.leafInstanceIds();
  for (const QString &id : ids) {
    const ViewLayoutNode *leaf = m_layout.findLeaf(id);
    if (leaf) {
      m_panes.insert(id, createPaneFrame(*leaf, factory));
    }
  }
  m_focusedPaneId = ids.isEmpty() ? QString() : ids.first();
  m_narrowMode = width() > 0 && width() < kNarrowCollapseWidth && ids.size() > 1;
  rebuildPresentation();
  if (!m_focusedPaneId.isEmpty()) {
    const auto &pane = m_panes.value(m_focusedPaneId);
    emit focusedPaneChanged(pane.instanceId, pane.viewTypeId, pane.baseTitle, pane.channel);
  }
  emit layoutChanged();
}

bool CompositeViewTab::splitPane(const QString &targetInstanceId,
                                 Qt::Orientation orientation,
                                 bool insertBefore,
                                 const ViewLayoutNode &newLeaf,
                                 PaneWidgetFactory factory,
                                 double ratio) {
  if (!m_hasLayout || !m_layout.splitLeaf(targetInstanceId, orientation, insertBefore, newLeaf, ratio)) {
    return false;
  }
  m_panes.insert(newLeaf.viewInstanceId, createPaneFrame(newLeaf, factory));
  m_maximizedPaneId.clear();
  m_narrowMode = width() > 0 && width() < kNarrowCollapseWidth && m_layout.leafCount() > 1;
  rebuildPresentation();
  focusPane(newLeaf.viewInstanceId);
  emit layoutChanged();
  return true;
}

void CompositeViewTab::setPaneCloseGuard(PaneCloseGuard guard) {
  m_paneCloseGuard = std::move(guard);
}

bool CompositeViewTab::canClosePane(const QString &instanceId) const {
  const auto it = m_panes.constFind(instanceId);
  if (it == m_panes.cend()) {
    return true;
  }
  QWidget *content = it->content.data();
  if (m_paneCloseGuard) {
    return m_paneCloseGuard(instanceId, content);
  }
  if (auto *view = dynamic_cast<paleo::workspace::IPaleoView *>(content)) {
    return view->mayClose();
  }
  return true;
}

bool CompositeViewTab::canCloseAllPanes() const {
  if (!m_hasLayout) {
    return true;
  }
  for (const QString &id : m_layout.leafInstanceIds()) {
    if (!canClosePane(id)) {
      return false;
    }
  }
  return true;
}

bool CompositeViewTab::removePane(const QString &instanceId) {
  if (!m_hasLayout || !m_panes.contains(instanceId)) {
    return false;
  }
  if (!canClosePane(instanceId)) {
    return false;
  }
  if (!m_layout.removeLeaf(instanceId)) {
    return false;
  }
  detachAllPaneContainers();
  clearPaneEntry(instanceId);
  if (m_maximizedPaneId == instanceId) {
    m_maximizedPaneId.clear();
  }
  const QStringList remaining = m_layout.leafInstanceIds();
  if (m_focusedPaneId == instanceId) {
    m_focusedPaneId = remaining.isEmpty() ? QString() : remaining.first();
  }
  m_narrowMode = width() > 0 && width() < kNarrowCollapseWidth && remaining.size() > 1;
  rebuildPresentation();
  if (!m_focusedPaneId.isEmpty()) {
    const auto &pane = m_panes.value(m_focusedPaneId);
    emit focusedPaneChanged(pane.instanceId, pane.viewTypeId, pane.baseTitle, pane.channel);
  }
  emit layoutChanged();
  return true;
}

bool CompositeViewTab::swapPanes(const QString &instanceA, const QString &instanceB) {
  if (!m_hasLayout || !m_layout.swapLeaves(instanceA, instanceB)) {
    return false;
  }
  rebuildPresentation();
  emit layoutChanged();
  return true;
}

void CompositeViewTab::focusPane(const QString &instanceId) {
  if (!m_panes.contains(instanceId)) {
    return;
  }
  const bool changed = m_focusedPaneId != instanceId;
  m_focusedPaneId = instanceId;
  syncHeaderDecorations();
  if (changed) {
    const auto &pane = m_panes.value(instanceId);
    emit focusedPaneChanged(pane.instanceId, pane.viewTypeId, pane.baseTitle, pane.channel);
  }
}

void CompositeViewTab::toggleMaximizePane(const QString &instanceId) {
  if (!m_panes.contains(instanceId)) {
    return;
  }
  if (m_maximizedPaneId == instanceId) {
    m_maximizedPaneId.clear();
  } else {
    m_maximizedPaneId = instanceId;
    m_focusedPaneId = instanceId;
  }
  rebuildPresentation();
  const auto &pane = m_panes.value(m_focusedPaneId);
  emit focusedPaneChanged(pane.instanceId, pane.viewTypeId, pane.baseTitle, pane.channel);
}

void CompositeViewTab::setPaneDirty(const QString &instanceId, bool dirty) {
  auto it = m_panes.find(instanceId);
  if (it == m_panes.end() || it->dirty == dirty) {
    return;
  }
  it->dirty = dirty;
  syncHeaderDecorations();
}

void CompositeViewTab::setPaneChannel(const QString &instanceId, LinkageChannel channel) {
  auto it = m_panes.find(instanceId);
  if (it == m_panes.end()) {
    return;
  }
  if (ViewLayoutNode *leaf = m_layout.findLeaf(instanceId)) {
    leaf->linkageChannel = channel;
  }
  if (it->channelPill && it->channelPill->channel() != channel) {
    it->channelPill->setChannel(channel);
  }
  if (it->channel == channel) {
    return;
  }
  it->channel = channel;
  emit paneChannelChanged(instanceId, channel);
  if (m_focusedPaneId == instanceId) {
    emit focusedPaneChanged(it->instanceId, it->viewTypeId, it->baseTitle, it->channel);
  }
}

void CompositeViewTab::setOverlayCompatibilityChecker(OverlayCompatibilityChecker checker) {
  m_overlayChecker = std::move(checker);
}

QWidget *CompositeViewTab::paneContent(const QString &instanceId) const {
  return m_panes.value(instanceId).content.data();
}

QString CompositeViewTab::paneTitle(const QString &instanceId) const {
  const auto it = m_panes.constFind(instanceId);
  if (it == m_panes.cend()) {
    return {};
  }
  return it->dirty ? QStringLiteral("● ") + it->baseTitle : it->baseTitle;
}

namespace {

QString firstLeafIdOf(const ViewLayoutNode &node) {
  if (node.kind == ViewLayoutNode::NodeKind::Leaf)
    return node.viewInstanceId;
  if (node.first) {
    if (const QString id = firstLeafIdOf(*node.first); !id.isEmpty())
      return id;
  }
  return node.second ? firstLeafIdOf(*node.second) : QString();
}

} // namespace

void CompositeViewTab::detachAllPaneContainers() {
  if (m_splitHost) {
    m_splitHost->clearViewsWithoutDeleting();
  }
  for (auto it = m_panes.begin(); it != m_panes.end(); ++it) {
    if (it->container) {
      it->container->setParent(this);
      it->container->hide();
    }
  }
  while (m_maxPageLayout->count() > 0) {
    QLayoutItem *item = m_maxPageLayout->takeAt(0);
    delete item;
  }
  while (m_narrowStack->count() > 0) {
    m_narrowStack->removeWidget(m_narrowStack->widget(0));
  }
}

QString CompositeViewTab::populateDockHost(const ViewLayoutNode &node,
                                           const QString &refId,
                                           int sideValue) {
  if (!m_splitHost)
    return {};
  const auto side = static_cast<paleo::docking::DockSide>(sideValue);
  auto ensureLeaf = [this](const QString &leafId, const QString &anchor,
                           paleo::docking::DockSide s) {
    if (leafId.isEmpty() || m_splitHost->hasView(leafId))
      return;
    const auto it = m_panes.constFind(leafId);
    if (it == m_panes.cend() || !it->container)
      return;
    it->container->show();
    if (anchor.isEmpty()) {
      m_splitHost->addView(leafId, it->baseTitle, it->container,
                           {}, false, false, false, false);
    } else {
      m_splitHost->splitNewView(leafId, it->baseTitle, it->container,
                                anchor, s, {}, false, false);
    }
  };
  if (node.kind == ViewLayoutNode::NodeKind::Leaf) {
    ensureLeaf(node.viewInstanceId, refId, side);
    return node.viewInstanceId;
  }
  const QString anchorA = node.first ? firstLeafIdOf(*node.first) : QString();
  const QString anchorB = node.second ? firstLeafIdOf(*node.second) : QString();
  const auto childSide = node.orientation == Qt::Horizontal
                             ? paleo::docking::DockSide::Right
                             : paleo::docking::DockSide::Bottom;
  ensureLeaf(anchorA, refId, side);
  ensureLeaf(anchorB, anchorA.isEmpty() ? refId : anchorA,
             anchorA.isEmpty() ? side : childSide);
  if (node.first)
    populateDockHost(*node.first, refId, sideValue);
  if (node.second)
    populateDockHost(*node.second, anchorA.isEmpty() ? refId : anchorA,
                     int(anchorA.isEmpty() ? side : childSide));
  if (!anchorA.isEmpty() && !anchorB.isEmpty())
    m_splitHost->setSplitRatio(anchorA, anchorB, node.ratio);
  return !anchorA.isEmpty() ? anchorA : anchorB;
}

void CompositeViewTab::rebuildPresentation() {
  if (!m_hasLayout) {
    return;
  }
  detachAllPaneContainers();

  if (!m_maximizedPaneId.isEmpty() && m_panes.contains(m_maximizedPaneId)) {
    QWidget *c = m_panes.value(m_maximizedPaneId).container;
    if (c) {
      c->setParent(m_maxPage);
      c->show();
      m_maxPageLayout->addWidget(c, 1);
    }
    m_modeStack->setCurrentWidget(m_maxPage);
    syncHeaderDecorations();
    return;
  }

  if (m_narrowMode && m_layout.leafCount() > 1) {
    const QSignalBlocker block(m_narrowTabs);
    while (m_narrowTabs->count() > 0) {
      m_narrowTabs->removeTab(0);
    }
    const QStringList ids = m_layout.leafInstanceIds();
    int activeIdx = 0;
    for (int i = 0; i < ids.size(); ++i) {
      const QString &id = ids.at(i);
      const auto &pane = m_panes.value(id);
      const int idx = m_narrowTabs->addTab(paneTitle(id));
      m_narrowTabs->setTabData(idx, id);
      if (pane.container) {
        m_narrowStack->addWidget(pane.container);
        pane.container->show();
      }
      if (id == m_focusedPaneId) {
        activeIdx = idx;
      }
    }
    m_narrowTabs->setCurrentIndex(activeIdx);
    m_narrowStack->setCurrentIndex(activeIdx);
    m_modeStack->setCurrentWidget(m_narrowPage);
    syncHeaderDecorations();
    return;
  }

  populateDockHost(m_layout, QString(), int(paleo::docking::DockSide::Center));
  m_modeStack->setCurrentWidget(m_splitPage);
  syncHeaderDecorations();
}

void CompositeViewTab::syncHeaderDecorations() {
  const bool multi = m_layout.leafCount() > 1;
  for (auto it = m_panes.begin(); it != m_panes.end(); ++it) {
    const bool isFocused = it->instanceId == m_focusedPaneId;
    if (it->content) {
      it->content->setProperty("paleo.paneFocused", isFocused);
    }
    if (auto *hdr = static_cast<PaneHeaderWidget *>(it->header.data())) {
      hdr->setFocused(isFocused);
    }
    if (it->titleLabel) {
      it->titleLabel->setText(it->dirty ? QStringLiteral("● ") + it->baseTitle : it->baseTitle);
    }
    if (it->maxButton) {
      const bool isMax = (m_maximizedPaneId == it->instanceId);
      it->maxButton->setVisible(multi);
      it->maxButton->setIcon(isMax ? PaleoIcons::restore() : PaleoIcons::maximize());
      it->maxButton->setText(isMax ? QStringLiteral("↙") : QStringLiteral("⤢"));
    }
    if (it->closeButton) {
      it->closeButton->setVisible(multi);
    }
  }
}

void CompositeViewTab::clearPaneEntry(const QString &instanceId) {
  auto it = m_panes.find(instanceId);
  if (it == m_panes.end()) {
    return;
  }
  if (it->container) {
    it->container->deleteLater();
  }
  m_panes.erase(it);
}

void CompositeViewTab::updateNarrowState() {
  if (!m_hasLayout) {
    return;
  }
  const bool shouldBeNarrow = width() < kNarrowCollapseWidth && m_layout.leafCount() > 1;
  if (shouldBeNarrow != m_narrowMode) {
    m_narrowMode = shouldBeNarrow;
    rebuildPresentation();
  }
}

void CompositeViewTab::resizeEvent(QResizeEvent *event) {
  QWidget::resizeEvent(event);
  updateNarrowState();
}

void CompositeViewTab::handlePaneDropMove(PaneFrame *pane, const QPoint &pos, const QByteArray &mimePayload) {
  if (!pane || !pane->overlay || !pane->container) {
    return;
  }
  QString assetType;
  const DataItemRef ref = decodeDragPayload(mimePayload, &assetType);
  const auto zone = DragSplitOverlay::hitTest(pane->container->rect(), pos);
  bool compatible = true;
  if (zone == DragSplitOverlay::DropZone::CenterOverlay && m_overlayChecker && ref.isValid()) {
    compatible = m_overlayChecker(pane->viewTypeId, ref, assetType);
  }
  pane->overlay->setPreview(zone, compatible, dropCaption(zone, compatible));
}

void CompositeViewTab::handlePaneDrop(PaneFrame *pane, const QPoint &pos, const QByteArray &mimePayload) {
  if (!pane || !pane->container) {
    return;
  }
  if (pane->overlay) {
    pane->overlay->clearPreview();
  }
  QString assetType;
  const DataItemRef ref = decodeDragPayload(mimePayload, &assetType);
  if (!ref.isValid()) {
    return;
  }
  const auto zone = DragSplitOverlay::hitTest(pane->container->rect(), pos);
  if (zone == DragSplitOverlay::DropZone::CenterOverlay) {
    const bool compatible = !m_overlayChecker || m_overlayChecker(pane->viewTypeId, ref, assetType);
    if (compatible) {
      emit dataItemOverlayDropped(pane->instanceId, ref);
    }
    return;
  }
  if (zone == DragSplitOverlay::DropZone::SplitLeft) {
    emit dataItemSplitDropped(pane->instanceId, Qt::Horizontal, true, ref);
  } else if (zone == DragSplitOverlay::DropZone::SplitRight) {
    emit dataItemSplitDropped(pane->instanceId, Qt::Horizontal, false, ref);
  } else if (zone == DragSplitOverlay::DropZone::SplitTop) {
    emit dataItemSplitDropped(pane->instanceId, Qt::Vertical, true, ref);
  } else if (zone == DragSplitOverlay::DropZone::SplitBottom) {
    emit dataItemSplitDropped(pane->instanceId, Qt::Vertical, false, ref);
  }
}

bool CompositeViewTab::eventFilter(QObject *watched, QEvent *event) {
  const QString paneId = watched ? watched->property("paleo.paneId").toString() : QString();
  if (!paneId.isEmpty()) {
    if (event->type() == QEvent::MouseButtonPress) {
      focusPane(paneId);
    } else if (auto it = m_panes.find(paneId); it != m_panes.end() && watched == it->container) {
      if (event->type() == QEvent::DragEnter) {
        auto *de = static_cast<QDragEnterEvent *>(event);
        if (de->mimeData()->hasFormat(QLatin1String(kDataItemMimeType))) {
          de->acceptProposedAction();
          return true;
        }
      } else if (event->type() == QEvent::DragMove) {
        auto *dm = static_cast<QDragMoveEvent *>(event);
        if (dm->mimeData()->hasFormat(QLatin1String(kDataItemMimeType))) {
          handlePaneDropMove(&it.value(), dm->position().toPoint(),
                             dm->mimeData()->data(QLatin1String(kDataItemMimeType)));
          dm->acceptProposedAction();
          return true;
        }
      } else if (event->type() == QEvent::DragLeave) {
        if (it->overlay) {
          it->overlay->clearPreview();
        }
      } else if (event->type() == QEvent::Drop) {
        auto *dr = static_cast<QDropEvent *>(event);
        if (dr->mimeData()->hasFormat(QLatin1String(kDataItemMimeType))) {
          handlePaneDrop(&it.value(), dr->position().toPoint(),
                         dr->mimeData()->data(QLatin1String(kDataItemMimeType)));
          dr->acceptProposedAction();
          return true;
        }
      }
    }
  }
  return QWidget::eventFilter(watched, event);
}

QList<CompositeViewTab::ExtractedPane> CompositeViewTab::takePanesForNativeDock() {
  QList<ExtractedPane> out;
  if (!m_hasLayout || m_panes.isEmpty()) {
    return out;
  }
  const QStringList ids = m_layout.leafInstanceIds();
  for (const QString &id : ids) {
    auto it = m_panes.find(id);
    if (it == m_panes.end() || !it->content) {
      continue;
    }
    QWidget *content = it->content.data();
    content->setParent(nullptr);
    content->show();
    ExtractedPane pane;
    pane.instanceId = it->instanceId;
    pane.viewTypeId = it->viewTypeId;
    pane.title = it->baseTitle;
    pane.channel = it->channel;
    pane.content = content;
    out.append(pane);
    it->content = nullptr;
  }
  detachAllPaneContainers();
  for (auto it = m_panes.begin(); it != m_panes.end(); ++it) {
    if (it->container) {
      delete it->container;
    }
  }
  m_panes.clear();
  m_focusedPaneId.clear();
  m_maximizedPaneId.clear();
  m_hasLayout = false;
  emit layoutChanged();
  return out;
}

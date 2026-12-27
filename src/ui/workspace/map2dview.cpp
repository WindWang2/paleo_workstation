// 层：视图
#include "ui/workspace/map2dview.h"

#include "linkage/viewlinkagehub.h"
#include "qgis/map2dviewhost.h"
#include "qgis/qgiscanvascontroller.h"
#include "qgis/qgisprojectservice.h"
#include "ui/paleotheme.h"

#include <QAction>
#include <QCoreApplication>
#include <QHBoxLayout>
#include <QLabel>
#include <QMenu>
#include <QPainter>
#include <QScopedValueRollback>
#include <QSignalBlocker>
#include <QSplitter>
#include <QStringList>
#include <QToolButton>
#include <QTreeWidget>
#include <QUuid>
#include <QVBoxLayout>

#include <cmath>

namespace {

using namespace paleo::workspace;

constexpr int kMiniToolbarHeight = 26;

class Map2DMiniToolbar final : public QWidget {
public:
  explicit Map2DMiniToolbar(QWidget *parent = nullptr) : QWidget(parent) {
    setObjectName(QStringLiteral("map2dMiniToolbar"));
    setFixedHeight(kMiniToolbarHeight);
    setAutoFillBackground(false);
  }

protected:
  void paintEvent(QPaintEvent *) override {
    const auto &t = PaleoTheme::tokens();
    QPainter p(this);
    p.fillRect(rect(), t.surfaceAlt);
    p.fillRect(0, height() - 1, width(), 1, t.border);
  }
};

QToolButton *makeMiniToolButton(const QString &objectName,
                                const QString &text,
                                const QString &toolTip,
                                QWidget *parent,
                                bool checkable = false) {
  auto *btn = new QToolButton(parent);
  btn->setObjectName(objectName);
  btn->setText(text);
  btn->setToolTip(toolTip);
  btn->setAutoRaise(true);
  btn->setCheckable(checkable);
  btn->setFocusPolicy(Qt::TabFocus);
  return btn;
}

class Map2DViewFactory final : public IPaleoViewFactory {
public:
  explicit Map2DViewFactory(Map2DViewHooks hooks) : m_hooks(std::move(hooks)) {
    m_desc.viewTypeId = QString::fromLatin1(ViewTypeIds::kMap2D);
    m_desc.displayName = QCoreApplication::translate("BuiltinViewFactories", "2D 地图视图");
    m_desc.iconName = QStringLiteral("mIconPolygonLayer.svg");
    m_desc.capabilities = ViewCapability::Editable | ViewCapability::MultiInstance |
                          ViewCapability::SupportsOverlayDrop | ViewCapability::SupportsCursorSync |
                          ViewCapability::SupportsViewportSync |
                          ViewCapability::SupportsUndoRedo | ViewCapability::SupportsExport;
    const QString kAsset = QString::fromLatin1(DataItemKinds::kCatalogAsset);
    const QString kQgisLayer = QString::fromLatin1(DataItemKinds::kQgisLayer);
    const QString kMapVersion = QString::fromLatin1(DataItemKinds::kFaciesMapVersion);
    const QString kSectionObj = QString::fromLatin1(DataItemKinds::kSeismicSectionObject);
    const QStringList primaryAssetTypes = {
        QStringLiteral("facies_polygons"), QStringLiteral("edited_facies"),
        QStringLiteral("composed_facies"), QStringLiteral("geojson"),
        QStringLiteral("boundary"), QStringLiteral("contour_lines"),
        QStringLiteral("single_factor_raster"), QStringLiteral("seismic_prediction"),
        QStringLiteral("facies_fusion_raster"), QStringLiteral("horizon"),
        QStringLiteral("paleogeographic_map"), QStringLiteral("source_sink_system")};
    for (const QString &t : primaryAssetTypes) {
      m_desc.bindings.append({kAsset, t, ViewBindingRole::Primary, 10});
    }
    m_desc.bindings.append({kAsset, QStringLiteral("source_sink_system"), ViewBindingRole::Overlay, 15});
    m_desc.bindings.append({kQgisLayer, {}, ViewBindingRole::Primary, 10});
    m_desc.bindings.append({kMapVersion, {}, ViewBindingRole::Primary, 10});
    m_desc.bindings.append({kAsset, QStringLiteral("well_head"), ViewBindingRole::Secondary, 5});
    m_desc.bindings.append({kAsset, QStringLiteral("well_head"), ViewBindingRole::Overlay, 10});
    m_desc.bindings.append({kSectionObj, {}, ViewBindingRole::Overlay, 10});
    m_desc.bindings.append({kSectionObj, {}, ViewBindingRole::Secondary, 5});
  }

  const ViewTypeDescriptor &descriptor() const override { return m_desc; }

  paleo::Result<IPaleoView *> createView(const ViewOpenRequest &request,
                                         QWidget *parent) override {
    const QString instanceId =
        QStringLiteral("map2d:") + QUuid::createUuid().toString(QUuid::WithoutBraces);
    auto *view = new Map2DView(instanceId, m_hooks, parent);
    view->setLinkageChannel(request.linkageChannel);
    if (request.primaryItem.isValid()) {
      (void)view->bindPrimary(request.primaryItem);
    }
    return paleo::Result<IPaleoView *>::ok(view);
  }

private:
  ViewTypeDescriptor m_desc;
  Map2DViewHooks m_hooks;
};

} // namespace

Map2DView::Map2DView(const QString &instanceId, Map2DViewHooks hooks, QWidget *parent)
    : QWidget(parent),
      m_instanceId(instanceId),
      m_hooks(std::move(hooks)) {
  setObjectName(QStringLiteral("map2dView.") + m_instanceId);
  setProperty("paleo.viewInstanceId", m_instanceId);
  setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
  setMinimumSize(0, 0);

  auto *lay = new QVBoxLayout(this);
  lay->setContentsMargins(0, 0, 0, 0);
  lay->setSpacing(0);
  m_miniToolbar = buildMiniToolbar(this);
  lay->addWidget(m_miniToolbar);

  m_splitter = new QSplitter(Qt::Horizontal, this);
  m_splitter->setObjectName(QStringLiteral("map2dLayerSplitter"));
  m_splitter->setChildrenCollapsible(false);
  m_splitter->setHandleWidth(PaleoTheme::tokens().spacingXs);

  m_layerDrawer = buildLayerDrawer(m_splitter);
  m_layerDrawer->setVisible(m_layerPanelVisible);
  m_splitter->addWidget(m_layerDrawer);

  m_host = new Map2DViewHost(m_hooks.projectSvc, m_hooks.referenceCanvasCtl, m_splitter);
  m_splitter->addWidget(m_host);
  m_splitter->setStretchFactor(0, 0);
  m_splitter->setStretchFactor(1, 1);
  m_splitter->setSizes({200, 680});
  lay->addWidget(m_splitter, 1);

  if (m_hooks.linkageHub) {
    m_hooks.linkageHub->registerView(
        m_instanceId,
        m_channel,
        ViewCapability::SupportsCursorSync | ViewCapability::SupportsViewportSync,
        [this](const ViewLinkageEvent &ev) { onLinkageEvent(ev); });
  }
  wireHostSignals();
  refreshMetricsReadout();
}

Map2DView::~Map2DView() {
  if (m_hooks.linkageHub) {
    m_hooks.linkageHub->unregisterView(m_instanceId);
  }
}

QWidget *Map2DView::buildMiniToolbar(QWidget *parent) {
  auto *bar = new Map2DMiniToolbar(parent);
  auto *row = new QHBoxLayout(bar);
  const int gap = PaleoTheme::tokens().spacingXs;
  row->setContentsMargins(gap, 0, gap, 0);
  row->setSpacing(gap);

  auto *panBtn = makeMiniToolButton(
      QStringLiteral("map2dPanBtn"), tr("平移"), tr("拖动平移地图视图"), bar);
  auto *zoomInBtn = makeMiniToolButton(
      QStringLiteral("map2dZoomInBtn"), tr("+"), tr("放大"), bar);
  auto *zoomOutBtn = makeMiniToolButton(
      QStringLiteral("map2dZoomOutBtn"), tr("−"), tr("缩小"), bar);
  auto *fullBtn = makeMiniToolButton(
      QStringLiteral("map2dFullExtentBtn"), tr("全图"), tr("缩放至全图范围"), bar);
  m_themeBtn = makeMiniToolButton(
      QStringLiteral("map2dThemeBtn"), tr("图层：跟随主树"),
      tr("为当前地图视图选择独立图层可见组合（基于 QGIS 地图主题）"), bar, false);
  m_themeBtn->setPopupMode(QToolButton::InstantPopup);
  m_themeMenu = new QMenu(m_themeBtn);
  m_themeBtn->setMenu(m_themeMenu);
  connect(m_themeMenu, &QMenu::aboutToShow, this, &Map2DView::rebuildThemeMenu);

  m_layersBtn = makeMiniToolButton(
      QStringLiteral("map2dLayersToggleBtn"), tr("图层"),
      tr("展开或折叠当前二维地图的图层列表"), bar, true);
  m_layersBtn->setChecked(m_layerPanelVisible);
  m_syncBtn = makeMiniToolButton(
      QStringLiteral("map2dSyncViewportBtn"), tr("同步视野"),
      tr("与同频道二维地图同步显示范围"), bar, true);
  m_syncBtn->setChecked(m_syncViewport);

  row->addWidget(panBtn);
  row->addWidget(zoomInBtn);
  row->addWidget(zoomOutBtn);
  row->addWidget(fullBtn);
  row->addStretch(1);
  row->addWidget(m_layersBtn);
  row->addWidget(m_themeBtn);
  row->addWidget(m_syncBtn);

  connect(m_layersBtn, &QToolButton::toggled, this, &Map2DView::setLayerPanelVisible);

  connect(panBtn, &QToolButton::clicked, this, [this] {
    if (m_host) m_host->activatePanTool();
  });
  connect(zoomInBtn, &QToolButton::clicked, this, [this] {
    if (m_host) m_host->zoomIn();
  });
  connect(zoomOutBtn, &QToolButton::clicked, this, [this] {
    if (m_host) m_host->zoomOut();
  });
  connect(fullBtn, &QToolButton::clicked, this, [this] {
    if (m_host) m_host->zoomToFullExtent();
  });
  connect(m_syncBtn, &QToolButton::toggled, this, [this](bool checked) {
    setSyncViewport(checked);
  });
  return bar;
}

QString Map2DView::viewTypeId() const {
  return QString::fromLatin1(ViewTypeIds::kMap2D);
}

QList<DataItemRef> Map2DView::boundItems() const {
  return m_primaryItem.isValid() ? QList<DataItemRef>{m_primaryItem} : QList<DataItemRef>{};
}

paleo::VoidResult Map2DView::bindPrimary(const DataItemRef &item) {
  m_primaryItem = item;
  emit titleChanged(title());
  return paleo::VoidResult::ok({});
}

QString Map2DView::title() const {
  if (m_primaryItem.isValid() && m_hooks.resolveItemTitle) {
    const QString resolved = m_hooks.resolveItemTitle(m_primaryItem).trimmed();
    if (!resolved.isEmpty()) {
      return resolved;
    }
  }
  return tr("2D 地图视图");
}

QWidget *Map2DView::buildLayerDrawer(QWidget *parent) {
  const auto &t = PaleoTheme::tokens();
  auto *drawer = new QWidget(parent);
  drawer->setObjectName(QStringLiteral("map2dLayerDrawer"));
  drawer->setAttribute(Qt::WA_StyledBackground, true);
  drawer->setMinimumWidth(180);
  drawer->setMaximumWidth(320);
  PaleoTheme::applyThemedStyleSheet(drawer, [] {
    const auto &tk = PaleoTheme::tokens();
    return QStringLiteral("QWidget#map2dLayerDrawer { background: %1; border-right: 1px solid %2; }")
        .arg(tk.surface.name(), tk.border.name());
  });
  auto *vl = new QVBoxLayout(drawer);
  vl->setContentsMargins(0, 0, 0, 0);
  vl->setSpacing(0);

  auto *header = new QWidget(drawer);
  header->setObjectName(QStringLiteral("map2dLayerDrawerHeader"));
  header->setAttribute(Qt::WA_StyledBackground, true);
  header->setFixedHeight(kMiniToolbarHeight);
  PaleoTheme::applyThemedStyleSheet(header, [] {
    const auto &tk = PaleoTheme::tokens();
    return QStringLiteral("QWidget#map2dLayerDrawerHeader { background: %1; border-bottom: 1px solid %2; }")
        .arg(tk.surface.name(), tk.border.name());
  });
  auto *hl = new QHBoxLayout(header);
  hl->setContentsMargins(t.spacingSm, 0, t.spacingXs, 0);
  hl->setSpacing(t.spacingXs);
  auto *title = new QLabel(tr("图层"), header);
  PaleoTheme::applyThemedStyleSheet(title, [] {
    const auto &tk = PaleoTheme::tokens();
    return PaleoTheme::metricStyleSheet(QStringLiteral(
        "QLabel { color: %1; font-size: {typography.title}pt; font-weight: 600; }")).arg(tk.text.name());
  });
  hl->addWidget(title);
  m_layerDrawerMode = new QLabel(header);
  m_layerDrawerMode->setObjectName(QStringLiteral("map2dLayerDrawerMode"));
  PaleoTheme::applyThemedStyleSheet(m_layerDrawerMode, [] { return PaleoTheme::mutedCaptionStyleSheet(); });
  hl->addWidget(m_layerDrawerMode, 1);
  auto *hideBtn = makeMiniToolButton(QStringLiteral("map2dLayerDrawerCloseBtn"), tr("收起"),
                                     tr("折叠当前地图的图层列表"), header);
  connect(hideBtn, &QToolButton::clicked, this, [this] { setLayerPanelVisible(false); });
  hl->addWidget(hideBtn);
  vl->addWidget(header);

  m_layerTree = new QTreeWidget(drawer);
  m_layerTree->setObjectName(QStringLiteral("map2dLayerList"));
  m_layerTree->setHeaderHidden(true);
  m_layerTree->setRootIsDecorated(false);
  connect(m_layerTree, &QTreeWidget::itemChanged, this, [this](QTreeWidgetItem *item, int col) {
    if (!item || col != 0 || !m_host)
      return;
    const QString layerId = item->data(0, Qt::UserRole).toString();
    if (!layerId.isEmpty())
      (void)m_host->setLayerVisible(layerId, item->checkState(0) == Qt::Checked);
  });
  vl->addWidget(m_layerTree, 1);

  auto *footer = new QHBoxLayout;
  footer->setContentsMargins(t.spacingXs, t.spacingXs, t.spacingXs, t.spacingXs);
  footer->setSpacing(t.spacingXs);
  auto *followBtn = makeMiniToolButton(QStringLiteral("map2dLayerFollowBtn"), tr("跟随主树"),
                                       tr("恢复跟随主图层树可见性"), drawer);
  connect(followBtn, &QToolButton::clicked, this, [this] {
    if (m_host) (void)m_host->setMapTheme(QString());
  });
  auto *lockBtn = makeMiniToolButton(QStringLiteral("map2dLayerLockBtn"), tr("独立组合"),
                                     tr("将当前可见图层锁定为独立主题，单独开关不影响主图"), drawer);
  connect(lockBtn, &QToolButton::clicked, this, [this] {
    if (m_host) (void)m_host->captureCurrentVisibilityAsTheme();
  });
  footer->addWidget(followBtn);
  footer->addWidget(lockBtn);
  footer->addStretch(1);
  vl->addLayout(footer);
  return drawer;
}

void Map2DView::setLayerPanelVisible(bool visible) {
  m_layerPanelVisible = visible;
  if (m_layerDrawer)
    m_layerDrawer->setVisible(visible);
  if (m_layersBtn) {
    QSignalBlocker block(m_layersBtn);
    m_layersBtn->setChecked(visible);
  }
  if (m_ctxLayersBtn) {
    QSignalBlocker block(m_ctxLayersBtn);
    m_ctxLayersBtn->setChecked(visible);
  }
  if (visible)
    refreshLayerList();
}

bool Map2DView::isLayerPanelVisible() const {
  return m_layerPanelVisible;
}

void Map2DView::refreshLayerList() {
  if (!m_layerTree || !m_host)
    return;
  const QSignalBlocker block(m_layerTree);
  m_layerTree->clear();
  const auto entries = m_host->layerEntries();
  if (m_layerDrawerMode) {
    const QString active = m_host->activeMapTheme();
    m_layerDrawerMode->setText(active.isEmpty() ? tr("主树") : active);
  }
  if (entries.isEmpty()) {
    auto *empty = new QTreeWidgetItem(m_layerTree, QStringList{tr("暂无图层")});
    empty->setFlags(Qt::NoItemFlags);
    PaleoTheme::setItemTextColor(empty, 0, PaleoTheme::ItemTextColor::Muted);
    return;
  }
  for (const auto &e : entries) {
    auto *it = new QTreeWidgetItem(m_layerTree, QStringList{e.name.isEmpty() ? e.layerId : e.name});
    it->setData(0, Qt::UserRole, e.layerId);
    it->setFlags((it->flags() & ~Qt::ItemIsEditable) | Qt::ItemIsUserCheckable);
    it->setCheckState(0, e.visible ? Qt::Checked : Qt::Unchecked);
    it->setToolTip(0, e.isBasemap ? tr("底图图层：%1").arg(e.name) : e.name);
  }
}

void Map2DView::setSyncViewport(bool sync) {
  m_syncViewport = sync;
  if (m_syncBtn) {
    QSignalBlocker block(m_syncBtn);
    m_syncBtn->setChecked(sync);
  }
  if (m_ctxSyncBtn) {
    QSignalBlocker block(m_ctxSyncBtn);
    m_ctxSyncBtn->setChecked(sync);
  }
}

void Map2DView::setEmbeddedToolbarVisible(bool visible) {
  if (m_miniToolbar)
    m_miniToolbar->setVisible(visible);
}

bool Map2DView::ensureExtentVisible(double minX, double minY, double maxX, double maxY, const QString &crsAuthId) {
  if (!m_host) return false;
  QScopedValueRollback<bool> guard(m_applyingRemoteViewport, true);
  return m_host->ensureExtentVisible(minX, minY, maxX, maxY, crsAuthId);
}

bool Map2DView::isEmbeddedToolbarVisible() const {
  return m_miniToolbar && !m_miniToolbar->isHidden();
}

QWidget *Map2DView::createContextToolWidget(QWidget *parent) {
  auto *strip = new QWidget(parent);
  strip->setObjectName(QStringLiteral("map2dContextTools"));
  auto *row = new QHBoxLayout(strip);
  row->setContentsMargins(0, 0, 0, 0);
  row->setSpacing(PaleoTheme::tokens().spacingXs);

  auto *panBtn = makeMiniToolButton(QStringLiteral("map2dCtxPanBtn"), tr("平移"), tr("拖动平移地图视图"), strip);
  auto *zoomInBtn = makeMiniToolButton(QStringLiteral("map2dCtxZoomInBtn"), QStringLiteral("+"), tr("放大"), strip);
  auto *zoomOutBtn = makeMiniToolButton(QStringLiteral("map2dCtxZoomOutBtn"), QStringLiteral("−"), tr("缩小"), strip);
  auto *fullBtn = makeMiniToolButton(QStringLiteral("map2dCtxFullBtn"), tr("全图"), tr("缩放至全图范围"), strip);
  auto *layersBtn = makeMiniToolButton(QStringLiteral("map2dCtxLayersBtn"), tr("图层"),
                                       tr("展开或折叠当前二维地图的图层列表"), strip, true);
  layersBtn->setChecked(m_layerPanelVisible);
  m_ctxLayersBtn = layersBtn;
  auto *syncBtn = makeMiniToolButton(QStringLiteral("map2dCtxSyncBtn"), tr("同步视野"), tr("与同频道二维地图同步显示范围"), strip, true);
  syncBtn->setChecked(m_syncViewport);
  m_ctxSyncBtn = syncBtn;

  row->addWidget(panBtn);
  row->addWidget(zoomInBtn);
  row->addWidget(zoomOutBtn);
  row->addWidget(fullBtn);
  row->addWidget(layersBtn);
  row->addWidget(syncBtn);

  connect(panBtn, &QToolButton::clicked, this, [this] { if (m_host) m_host->activatePanTool(); });
  connect(zoomInBtn, &QToolButton::clicked, this, [this] { if (m_host) m_host->zoomIn(); });
  connect(zoomOutBtn, &QToolButton::clicked, this, [this] { if (m_host) m_host->zoomOut(); });
  connect(fullBtn, &QToolButton::clicked, this, [this] { if (m_host) m_host->zoomToFullExtent(); });
  connect(layersBtn, &QToolButton::toggled, this, &Map2DView::setLayerPanelVisible);
  connect(syncBtn, &QToolButton::toggled, this, [this](bool on) { setSyncViewport(on); });
  return strip;
}

void Map2DView::setLinkageChannel(LinkageChannel channel) {
  m_channel = channel;
  if (m_hooks.linkageHub) {
    m_hooks.linkageHub->setViewChannel(m_instanceId, channel);
  }
}

void Map2DView::onLinkageEvent(const ViewLinkageEvent &event) {
  if (!m_host || event.originViewId == m_instanceId || m_channel == LinkageChannel::None) {
    return;
  }
  switch (event.kind) {
  case LinkageEventKind::SpatialCursor:
    if (event.cursorVisible && std::isfinite(event.worldX) && std::isfinite(event.worldY)) {
      m_host->showRemoteCursor(event.worldX, event.worldY, event.crsAuthId);
      m_statusReadout.cursorText = m_host->formatCursorReadout(event.worldX, event.worldY);
      emit statusReadoutChanged(m_statusReadout);
    } else {
      m_host->clearRemoteCursor();
    }
    break;
  case LinkageEventKind::ViewportSync:
    if (m_syncViewport && event.maxX > event.minX && event.maxY > event.minY) {
      QScopedValueRollback<bool> guard(m_applyingRemoteViewport, true);
      m_host->setExtentRect(event.minX, event.minY, event.maxX, event.maxY, event.crsAuthId);
      refreshMetricsReadout();
    }
    break;
  case LinkageEventKind::LocationFocus:
    if (std::isfinite(event.worldX) && std::isfinite(event.worldY) &&
        (!event.crsAuthId.isEmpty() || std::abs(event.worldX) > 0.0 || std::abs(event.worldY) > 0.0)) {
      m_host->showRemoteCursor(event.worldX, event.worldY, event.crsAuthId);
      if (m_syncViewport) {
        QScopedValueRollback<bool> guard(m_applyingRemoteViewport, true);
        m_host->centerOnPoint(event.worldX, event.worldY, event.crsAuthId);
      }
      m_statusReadout.cursorText = m_host->formatCursorReadout(event.worldX, event.worldY);
      emit statusReadoutChanged(m_statusReadout);
    }
    break;
  default:
    break;
  }
}

QVariantMap Map2DView::saveViewState() const {
  QVariantMap state;
  state.insert(QStringLiteral("syncViewport"), m_syncViewport);
  state.insert(QStringLiteral("layerPanelVisible"), m_layerPanelVisible);
  if (!m_host) {
    return state;
  }
  double minX = 0.0;
  double minY = 0.0;
  double maxX = 0.0;
  double maxY = 0.0;
  const bool hasExtent = m_host->currentExtent(&minX, &minY, &maxX, &maxY);
  state.insert(QStringLiteral("hasExtent"), hasExtent);
  if (hasExtent) {
    state.insert(QStringLiteral("minX"), minX);
    state.insert(QStringLiteral("minY"), minY);
    state.insert(QStringLiteral("maxX"), maxX);
    state.insert(QStringLiteral("maxY"), maxY);
  }
  state.insert(QStringLiteral("crsAuthId"), m_host->crsAuthId());
  state.insert(QStringLiteral("mapTheme"), m_host->activeMapTheme());
  return state;
}

paleo::VoidResult Map2DView::restoreViewState(const QVariantMap &state) {
  if (state.contains(QStringLiteral("syncViewport"))) {
    setSyncViewport(state.value(QStringLiteral("syncViewport")).toBool());
  }
  if (state.contains(QStringLiteral("layerPanelVisible"))) {
    setLayerPanelVisible(state.value(QStringLiteral("layerPanelVisible")).toBool());
  }
  if (m_host && state.contains(QStringLiteral("mapTheme"))) {
    const QString theme = state.value(QStringLiteral("mapTheme")).toString();
    if (!theme.isEmpty()) (void)m_host->setMapTheme(theme);
  }
  if (m_host && state.value(QStringLiteral("hasExtent")).toBool()) {
    const double minX = state.value(QStringLiteral("minX")).toDouble();
    const double minY = state.value(QStringLiteral("minY")).toDouble();
    const double maxX = state.value(QStringLiteral("maxX")).toDouble();
    const double maxY = state.value(QStringLiteral("maxY")).toDouble();
    const QString crs = state.value(QStringLiteral("crsAuthId")).toString();
    QScopedValueRollback<bool> guard(m_applyingRemoteViewport, true);
    m_host->setExtentRect(minX, minY, maxX, maxY, crs);
    refreshMetricsReadout();
  }
  return paleo::VoidResult::ok({});
}

void Map2DView::wireHostSignals() {
  if (!m_host) {
    return;
  }
  connect(m_host, &Map2DViewHost::cursorMoved, this,
          [this](double worldX, double worldY, const QString &crsAuthId, double scale) {
            m_statusReadout.cursorText = m_host->formatCursorReadout(worldX, worldY);
            emit statusReadoutChanged(m_statusReadout);
            if (!m_hooks.linkageHub || m_channel == LinkageChannel::None) {
              return;
            }
            ViewLinkageEvent ev;
            ev.kind = LinkageEventKind::SpatialCursor;
            ev.channel = m_channel;
            ev.originViewId = m_instanceId;
            ev.cursorVisible = true;
            ev.worldX = worldX;
            ev.worldY = worldY;
            ev.crsAuthId = crsAuthId;
            ev.scale = scale;
            m_hooks.linkageHub->publish(std::move(ev));
          });
  connect(m_host, &Map2DViewHost::extentChanged, this,
          [this](double minX, double minY, double maxX, double maxY,
                 const QString &crsAuthId, double scale) {
            refreshMetricsReadout();
            if (!m_syncViewport || m_applyingRemoteViewport || !m_hooks.linkageHub ||
                m_channel == LinkageChannel::None) {
              return;
            }
            ViewLinkageEvent ev;
            ev.kind = LinkageEventKind::ViewportSync;
            ev.channel = m_channel;
            ev.originViewId = m_instanceId;
            ev.minX = minX;
            ev.minY = minY;
            ev.maxX = maxX;
            ev.maxY = maxY;
            ev.crsAuthId = crsAuthId;
            ev.scale = scale;
            m_hooks.linkageHub->publish(std::move(ev));
          });
  connect(m_host, &Map2DViewHost::stateChanged, this, [this] { refreshMetricsReadout(); });
  connect(m_host, &Map2DViewHost::layerListChanged, this, [this] {
    if (m_layerPanelVisible)
      refreshLayerList();
  });
  connect(m_host, &Map2DViewHost::mapThemeChanged, this, [this](const QString &) {
    syncThemeButtonText();
    if (m_layerPanelVisible)
      refreshLayerList();
  });
  connect(m_host, &Map2DViewHost::availableMapThemesChanged, this, [this] {
    syncThemeButtonText();
  });
  syncThemeButtonText();
  connect(m_host, &Map2DViewHost::companionObjectClicked, this,
          [this](const DataItemRef &ref) {
            emit companionObjectClicked(ref);
            if (m_hooks.onCompanionObjectClicked) m_hooks.onCompanionObjectClicked(ref);
          });
  connect(m_host, &Map2DViewHost::companionObjectDoubleClicked, this,
          [this](const DataItemRef &ref) {
            emit companionObjectDoubleClicked(ref);
            if (m_hooks.onCompanionObjectDoubleClicked) m_hooks.onCompanionObjectDoubleClicked(ref);
          });
  refreshLayerList();
  connect(m_host, &Map2DViewHost::overlayDropped, this,
          [this](const QStringList &assetIds,
                 const QStringList &declaredLayerIds,
                 const QStringList &localFiles) {
            if (m_hooks.onOverlayDropped) {
              m_hooks.onOverlayDropped(assetIds, declaredLayerIds, localFiles);
            }
          });
}

void Map2DView::refreshMetricsReadout() {
  if (!m_host) {
    return;
  }
  const double s = m_host->scale();
  const QString crs = m_host->crsAuthId();
  const QString scaleText = (std::isfinite(s) && s > 0.0)
                                ? QStringLiteral("1:%1").arg(qRound64(s))
                                : QString();
  const QString layersText = tr("%1 层").arg(m_host->layerCount());
  QStringList parts;
  if (!scaleText.isEmpty()) parts.append(scaleText);
  if (!crs.isEmpty()) parts.append(crs);
  parts.append(layersText);
  m_statusReadout.primaryMetrics = parts.join(QStringLiteral(" · "));
  emit statusReadoutChanged(m_statusReadout);
}

void Map2DView::syncThemeButtonText() {
  if (!m_themeBtn || !m_host) {
    return;
  }
  const QString active = m_host->activeMapTheme();
  m_themeBtn->setText(active.isEmpty() ? tr("图层：跟随主树") : tr("图层：%1").arg(active));
}

void Map2DView::rebuildThemeMenu() {
  if (!m_themeMenu || !m_host) {
    return;
  }
  m_themeMenu->clear();
  const QString active = m_host->activeMapTheme();
  QAction *followAct = m_themeMenu->addAction(tr("跟随主图层树"));
  followAct->setCheckable(true);
  followAct->setChecked(active.isEmpty());
  connect(followAct, &QAction::triggered, this, [this] {
    if (m_host) (void)m_host->setMapTheme(QString());
  });
  const QStringList themes = m_host->availableMapThemes();
  if (!themes.isEmpty()) {
    m_themeMenu->addSeparator();
    for (const QString &name : themes) {
      QAction *act = m_themeMenu->addAction(name);
      act->setCheckable(true);
      act->setChecked(name == active);
      connect(act, &QAction::triggered, this, [this, name] {
        if (m_host) (void)m_host->setMapTheme(name);
      });
    }
  }
  m_themeMenu->addSeparator();
  QAction *captureAct = m_themeMenu->addAction(tr("锁定当前可见图层组合"));
  connect(captureAct, &QAction::triggered, this, [this] {
    if (m_host) (void)m_host->captureCurrentVisibilityAsTheme();
  });
}

std::shared_ptr<IPaleoViewFactory> createMap2DViewFactory(Map2DViewHooks hooks) {
  return std::make_shared<Map2DViewFactory>(std::move(hooks));
}

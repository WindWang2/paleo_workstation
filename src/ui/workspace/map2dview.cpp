// 层：视图
#include "ui/workspace/map2dview.h"
#include "ui/common/layouthelpers.h"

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
#include <QTimer>
#include <QToolButton>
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
    const QStringList overlayAssetTypes = {
        QStringLiteral("paleogeographic_map"),  QStringLiteral("existing_paleomap"),
        QStringLiteral("facies_polygons"),      QStringLiteral("edited_facies"),
        QStringLiteral("composed_facies"),      QStringLiteral("single_factor_raster"),
        QStringLiteral("contour_lines"),        QStringLiteral("seismic_prediction"),
        QStringLiteral("facies_fusion_raster"), QStringLiteral("horizon"),
        QStringLiteral("horizon_grid"),         QStringLiteral("boundary"),
        QStringLiteral("fault_set"),            QStringLiteral("fault"),
        QStringLiteral("fault_polygons"),       QStringLiteral("well_head"),
        QStringLiteral("geojson"),              QStringLiteral("vector"),
        QStringLiteral("raster"),               QStringLiteral("shapefile")};
    for (const QString &t : overlayAssetTypes) {
      m_desc.bindings.append({kAsset, t, ViewBindingRole::Overlay, 10});
    }
    m_desc.bindings.append({kQgisLayer, {}, ViewBindingRole::Primary, 10});
    m_desc.bindings.append({kMapVersion, {}, ViewBindingRole::Primary, 10});
    m_desc.bindings.append({kAsset, QStringLiteral("well_head"), ViewBindingRole::Secondary, 5});
    m_desc.bindings.append({kSectionObj, {}, ViewBindingRole::Overlay, 10});
    m_desc.bindings.append({kSectionObj, {}, ViewBindingRole::Secondary, 5});
    m_desc.bindings.append({QString::fromLatin1(DataItemKinds::kModelWell), {}, ViewBindingRole::Overlay, 10});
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

  m_host = new Map2DViewHost(m_hooks.projectSvc, m_hooks.referenceCanvasCtl, m_splitter);
  m_layerDrawer = buildLayerDrawer(m_splitter);
  m_layerDrawer->setVisible(m_layerPanelVisible);
  m_styleDrawer = new QWidget(m_splitter);
  m_styleDrawer->setObjectName(QStringLiteral("map2dStyleDrawer"));
  m_styleDrawer->setMinimumWidth(260);
  m_styleDrawer->setMaximumWidth(420);
  PaleoTheme::styleSurfaceContainer(m_styleDrawer, PaleoTheme::SurfaceRole::Surface);
  auto *styleLay = new QVBoxLayout(m_styleDrawer);
  styleLay->setContentsMargins(0, 0, 0, 0);
  m_liveStylingWidget = m_host->createLiveStylingWidget(m_styleDrawer);
  if (m_liveStylingWidget)
    styleLay->addWidget(m_liveStylingWidget, 1);
  m_styleDrawer->setVisible(m_stylePanelVisible);
  m_splitter->addWidget(m_layerDrawer);
  m_splitter->addWidget(m_host);
  m_splitter->addWidget(m_styleDrawer);
  m_splitter->setStretchFactor(0, 0);
  m_splitter->setStretchFactor(1, 1);
  m_splitter->setStretchFactor(2, 0);
  m_splitter->setSizes({200, 680, 300});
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
      QStringLiteral("map2dPanBtn"), tr("平移"), tr("拖动平移地图视图"), bar, true);
  panBtn->setChecked(true);
  auto *boxZoomBtn = makeMiniToolButton(
      QStringLiteral("map2dBoxZoomInBtn"), tr("框选"), tr("框选放大地图区域"), bar, true);
  auto *identifyBtn = makeMiniToolButton(
      QStringLiteral("map2dIdentifyBtn"), tr("识别"), tr("点选或框选识别要素"), bar, true);
  auto *measureLineBtn = makeMiniToolButton(
      QStringLiteral("map2dMeasureLineBtn"), tr("测距"), tr("距离测量"), bar, true);
  auto *measureAreaBtn = makeMiniToolButton(
      QStringLiteral("map2dMeasureAreaBtn"), tr("测面"), tr("面积测量"), bar, true);
  m_miniToolBtns = {
      {QStringLiteral("pan"), panBtn},
      {QStringLiteral("zoomIn"), boxZoomBtn},
      {QStringLiteral("identify"), identifyBtn},
      {QStringLiteral("measureLine"), measureLineBtn},
      {QStringLiteral("measureArea"), measureAreaBtn},
  };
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
  m_styleBtn = makeMiniToolButton(
      QStringLiteral("map2dStyleToggleBtn"), tr("样式"),
      tr("展开或折叠当前二维地图的实时样式面板"), bar, true);
  m_styleBtn->setChecked(m_stylePanelVisible);
  m_syncBtn = makeMiniToolButton(
      QStringLiteral("map2dSyncViewportBtn"), tr("同步视野"),
      tr("与同频道二维地图同步显示范围"), bar, true);
  m_syncBtn->setChecked(m_syncViewport);

  row->addWidget(panBtn);
  row->addWidget(boxZoomBtn);
  row->addWidget(identifyBtn);
  row->addWidget(measureLineBtn);
  row->addWidget(measureAreaBtn);
  row->addWidget(zoomInBtn);
  row->addWidget(zoomOutBtn);
  row->addWidget(fullBtn);
  row->addStretch(1);
  row->addWidget(m_layersBtn);
  row->addWidget(m_styleBtn);
  row->addWidget(m_themeBtn);
  row->addWidget(m_syncBtn);

  connect(m_layersBtn, &QToolButton::toggled, this, &Map2DView::setLayerPanelVisible);
  connect(m_styleBtn, &QToolButton::toggled, this, &Map2DView::setStylePanelVisible);

  for (auto it = m_miniToolBtns.cbegin(); it != m_miniToolBtns.cend(); ++it) {
    const QString &toolId = it.key();
    connect(it.value(), &QToolButton::clicked, this, [this, toolId] {
      if (!m_host)
        return;
      m_host->activateTool(toolId);
      // 点击当前已激活工具：按钮已自行翻成未勾选，而 activate 幂等早退
      // 不发 activeToolChanged——按权威激活态回写，避免 checked 与真实
      // 工具漂移。
      syncActiveToolButtons(m_host->activeToolId());
    });
  }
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
  QList<DataItemRef> items;
  if (m_primaryItem.isValid()) items.append(m_primaryItem);
  for (const DataItemRef &ov : m_overlayItems) items.append(ov);
  return items;
}

paleo::VoidResult Map2DView::bindPrimary(const DataItemRef &item) {
  m_primaryItem = item;
  emit titleChanged(title());
  return paleo::VoidResult::ok({});
}

paleo::VoidResult Map2DView::addOverlayItem(const DataItemRef &item) {
  if (!item.isValid()) {
    return paleo::VoidResult::error(QStringLiteral("view.invalid_overlay"), tr("无效的叠加对象"));
  }
  if (!m_overlayItems.contains(item)) {
    m_overlayItems.append(item);
  }
  if (item.kind == QLatin1String(DataItemKinds::kCatalogAsset) && m_hooks.onOverlayDropped) {
    m_hooks.onOverlayDropped({item.id}, {}, {});
  }
  refreshLayerList();
  return paleo::VoidResult::ok({});
}

bool Map2DView::removeOverlayItem(const DataItemRef &item) {
  return m_overlayItems.removeAll(item) > 0;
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
  drawer->setMinimumWidth(180);
  drawer->setMaximumWidth(320);
  PaleoTheme::styleSurfaceContainer(drawer, PaleoTheme::SurfaceRole::Surface);
  auto *vl = new QVBoxLayout(drawer);
  vl->setContentsMargins(0, 0, 0, 0);
  vl->setSpacing(0);

  auto *header = new QWidget(drawer);
  header->setObjectName(QStringLiteral("map2dLayerDrawerHeader"));
  header->setFixedHeight(kMiniToolbarHeight);
  PaleoTheme::styleSurfaceContainer(header, PaleoTheme::SurfaceRole::Surface);
  auto *hl = new QHBoxLayout(header);
  hl->setContentsMargins(t.spacingSm, 0, t.spacingXs, 0);
  hl->setSpacing(t.spacingXs);
  auto *title = new QLabel(tr("图层"), header);
  QFont titleFont = PaleoTheme::bodyFont(t.titlePt);
  titleFont.setWeight(QFont::DemiBold);
  title->setFont(titleFont);
  hl->addWidget(title);
  m_layerDrawerMode = new QLabel(header);
  m_layerDrawerMode->setObjectName(QStringLiteral("map2dLayerDrawerMode"));
  m_layerDrawerMode->setFont(PaleoTheme::bodyFont(t.labelPt));
  m_layerDrawerMode->setForegroundRole(QPalette::PlaceholderText);
  hl->addWidget(m_layerDrawerMode, 1);
  auto *hideBtn = makeMiniToolButton(QStringLiteral("map2dLayerDrawerCloseBtn"), tr("收起"),
                                     tr("折叠当前地图的图层列表"), header);
  connect(hideBtn, &QToolButton::clicked, this, [this] { setLayerPanelVisible(false); });
  hl->addWidget(hideBtn);
  vl->addWidget(header);

  m_layerTreeWidget = m_host ? m_host->createLayerTreeWidget(drawer) : nullptr;
  if (m_layerTreeWidget)
    vl->addWidget(m_layerTreeWidget, 1);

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
  paleo::ui::compactButton(followBtn);
  paleo::ui::compactButton(lockBtn);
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

void Map2DView::setStylePanelVisible(bool visible) {
  m_stylePanelVisible = visible;
  if (m_styleDrawer)
    m_styleDrawer->setVisible(visible);
  if (m_styleBtn) {
    QSignalBlocker block(m_styleBtn);
    m_styleBtn->setChecked(visible);
  }
  if (m_ctxStyleBtn) {
    QSignalBlocker block(m_ctxStyleBtn);
    m_ctxStyleBtn->setChecked(visible);
  }
}

bool Map2DView::isStylePanelVisible() const {
  return m_stylePanelVisible;
}

void Map2DView::refreshLayerList() {
  if (!m_host || !m_layerDrawerMode)
    return;
  const QString active = m_host->activeMapTheme();
  m_layerDrawerMode->setText(active.isEmpty() ? tr("主树") : active);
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

  auto *panBtn = makeMiniToolButton(QStringLiteral("map2dCtxPanBtn"), tr("平移"), tr("拖动平移地图视图"), strip, true);
  auto *boxZoomBtn = makeMiniToolButton(QStringLiteral("map2dCtxBoxZoomInBtn"), tr("框选"), tr("框选放大地图区域"), strip, true);
  auto *identifyBtn = makeMiniToolButton(QStringLiteral("map2dCtxIdentifyBtn"), tr("识别"), tr("点选或框选识别要素"), strip, true);
  auto *measureLineBtn = makeMiniToolButton(QStringLiteral("map2dCtxMeasureLineBtn"), tr("测距"), tr("距离测量"), strip, true);
  auto *measureAreaBtn = makeMiniToolButton(QStringLiteral("map2dCtxMeasureAreaBtn"), tr("测面"), tr("面积测量"), strip, true);
  m_ctxToolBtns = {
      {QStringLiteral("pan"), panBtn},
      {QStringLiteral("zoomIn"), boxZoomBtn},
      {QStringLiteral("identify"), identifyBtn},
      {QStringLiteral("measureLine"), measureLineBtn},
      {QStringLiteral("measureArea"), measureAreaBtn},
  };
  auto *zoomInBtn = makeMiniToolButton(QStringLiteral("map2dCtxZoomInBtn"), QStringLiteral("+"), tr("放大"), strip);
  auto *zoomOutBtn = makeMiniToolButton(QStringLiteral("map2dCtxZoomOutBtn"), QStringLiteral("−"), tr("缩小"), strip);
  auto *fullBtn = makeMiniToolButton(QStringLiteral("map2dCtxFullBtn"), tr("全图"), tr("缩放至全图范围"), strip);
  auto *layersBtn = makeMiniToolButton(QStringLiteral("map2dCtxLayersBtn"), tr("图层"),
                                       tr("展开或折叠当前二维地图的图层列表"), strip, true);
  layersBtn->setChecked(m_layerPanelVisible);
  m_ctxLayersBtn = layersBtn;
  auto *styleBtn = makeMiniToolButton(QStringLiteral("map2dCtxStyleBtn"), tr("样式"),
                                      tr("展开或折叠当前二维地图的实时样式面板"), strip, true);
  styleBtn->setChecked(m_stylePanelVisible);
  m_ctxStyleBtn = styleBtn;
  auto *syncBtn = makeMiniToolButton(QStringLiteral("map2dCtxSyncBtn"), tr("同步视野"), tr("与同频道二维地图同步显示范围"), strip, true);
  syncBtn->setChecked(m_syncViewport);
  m_ctxSyncBtn = syncBtn;

  row->addWidget(panBtn);
  row->addWidget(boxZoomBtn);
  row->addWidget(identifyBtn);
  row->addWidget(measureLineBtn);
  row->addWidget(measureAreaBtn);
  row->addWidget(zoomInBtn);
  row->addWidget(zoomOutBtn);
  row->addWidget(fullBtn);
  row->addWidget(layersBtn);
  row->addWidget(styleBtn);
  row->addWidget(syncBtn);

  for (auto it = m_ctxToolBtns.cbegin(); it != m_ctxToolBtns.cend(); ++it) {
    const QString &toolId = it.key();
    connect(it.value(), &QToolButton::clicked, this, [this, toolId] {
      if (!m_host)
        return;
      m_host->activateTool(toolId);
      // 同迷你工具条：已激活工具重复点击后按权威态回写勾选。
      syncActiveToolButtons(m_host->activeToolId());
    });
  }
  syncActiveToolButtons(m_host ? m_host->activeToolId() : QStringLiteral("pan"));
  connect(zoomInBtn, &QToolButton::clicked, this, [this] { if (m_host) m_host->zoomIn(); });
  connect(zoomOutBtn, &QToolButton::clicked, this, [this] { if (m_host) m_host->zoomOut(); });
  connect(fullBtn, &QToolButton::clicked, this, [this] { if (m_host) m_host->zoomToFullExtent(); });
  connect(layersBtn, &QToolButton::toggled, this, &Map2DView::setLayerPanelVisible);
  connect(styleBtn, &QToolButton::toggled, this, &Map2DView::setStylePanelVisible);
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

void Map2DView::prepareForReparent(bool toFloating) {
  Q_UNUSED(toFloating);
  m_reparenting = true;
  if (!m_host)
    return;
  m_reparentToolId = m_host->activeToolId();
  m_reparentCrsAuthId = m_host->crsAuthId();
  m_reparentHasExtent = m_host->currentExtent(
      &m_reparentMinX, &m_reparentMinY, &m_reparentMaxX, &m_reparentMaxY);
  m_host->setUpdatesEnabled(false);
}

void Map2DView::finishReparent(bool isFloating) {
  Q_UNUSED(isFloating);
  m_reparenting = false;
  if (!m_host)
    return;
  m_host->setUpdatesEnabled(true);
  if (!m_reparentToolId.isEmpty()) {
    m_host->activateTool(m_reparentToolId);
    syncActiveToolButtons(m_reparentToolId);
  }
  const bool restoreExtent = m_reparentHasExtent;
  const double minX = m_reparentMinX;
  const double minY = m_reparentMinY;
  const double maxX = m_reparentMaxX;
  const double maxY = m_reparentMaxY;
  const QString crs = m_reparentCrsAuthId;
  m_reparentHasExtent = false;
  m_reparentToolId.clear();
  m_reparentCrsAuthId.clear();
  QTimer::singleShot(0, this, [this, restoreExtent, minX, minY, maxX, maxY, crs] {
    if (!m_host || m_reparenting)
      return;
    if (restoreExtent) {
      QScopedValueRollback<bool> guard(m_applyingRemoteViewport, true);
      m_host->setExtentRect(minX, minY, maxX, maxY, crs);
    }
    m_host->update();
  });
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
  connect(m_host, &Map2DViewHost::activeToolChanged, this, &Map2DView::syncActiveToolButtons);
  connect(m_host, &Map2DViewHost::measurementTextChanged, this, [this](const QString &text) {
    m_measureText = text;
    refreshMetricsReadout();
  });
  connect(m_host, &Map2DViewHost::layerPropertiesRequested, this, [this](const QString &layerId) {
    if (m_hooks.onLayerPropertiesRequested)
      m_hooks.onLayerPropertiesRequested(layerId);
    else if (m_host)
      m_host->openNativeLayerProperties(layerId);
  });
  connect(m_host, &Map2DViewHost::liveStylingRequested, this, [this] {
    setStylePanelVisible(true);
  });
  connect(m_host, &Map2DViewHost::liveStylingCloseRequested, this, [this] {
    setStylePanelVisible(false);
  });
  connect(m_host, &Map2DViewHost::attributeTableRequested, this, [this](const QString &layerId) {
    if (m_hooks.onAttributeTableRequested)
      m_hooks.onAttributeTableRequested(layerId);
  });
  connect(m_host, &Map2DViewHost::newSourceSinkLayerRequested, this, [this](const QString &kind) {
    if (m_hooks.onNewSourceSinkLayerRequested)
      m_hooks.onNewSourceSinkLayerRequested(kind);
  });
  syncActiveToolButtons(m_host->activeToolId());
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

void Map2DView::syncActiveToolButtons(const QString &toolId) {
  const QString active = toolId.isEmpty() ? QStringLiteral("pan") : toolId;
  for (const auto *map : {&m_miniToolBtns, &m_ctxToolBtns}) {
    for (auto it = map->cbegin(); it != map->cend(); ++it) {
      if (QToolButton *btn = it.value()) {
        QSignalBlocker block(btn);
        btn->setChecked(it.key() == active);
      }
    }
  }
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
  if (!m_measureText.isEmpty()) parts.append(m_measureText);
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

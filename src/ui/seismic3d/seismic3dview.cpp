// 层：视图
#include "ui/seismic3d/seismic3dview.h"

#include "domain/seismic/sgycoordinatemapper.h"
#include "linkage/viewlinkagehub.h"
#include "services/seismictaskservice.h"
#include "ui/common/layouthelpers.h"
#include "ui/paleotheme.h"
#include "ui/paleotheme_tokens.h"
#include "ui/seismic3d/seismic3dviewpanel.h"

#include <QComboBox>
#include <QCoreApplication>
#include <QEvent>
#include <QHBoxLayout>
#include <QLabel>
#include <QMenu>
#include <QScopedValueRollback>
#include <QSignalBlocker>
#include <QToolButton>
#include <QUuid>
#include <QVBoxLayout>

#include <cmath>

namespace seismic {
namespace {

using namespace paleo::workspace;

// 情境行色标下拉与面板源下拉同一份模型与当前档。面板在屏蔽信号下也会改档（编辑器、
// Agent），但每次生效都写 paleo.cmapApplied，故以该动态属性为同步时机。
class ColorMapFollow final : public QObject {
public:
  ColorMapFollow(QComboBox *src, QComboBox *dst) : QObject(dst), m_src(src), m_dst(dst) {
    dst->setModel(src->model());
    src->installEventFilter(this);
    connect(dst, &QComboBox::activated, this, [this](int index) {
      if (m_src) m_src->setCurrentIndex(index);
      sync(); // 「自定义…」被取消时源下拉已退回上一档
    });
    sync();
  }

protected:
  bool eventFilter(QObject *obj, QEvent *ev) override {
    if (ev->type() == QEvent::DynamicPropertyChange) sync();
    return QObject::eventFilter(obj, ev);
  }

private:
  void sync() {
    if (!m_src) return;
    const QSignalBlocker block(m_dst);
    m_dst->setCurrentIndex(m_src->currentIndex());
  }

  QPointer<QComboBox> m_src;
  QComboBox *m_dst = nullptr;
};

class Seismic3DViewFactory final : public IPaleoViewFactory {
public:
  explicit Seismic3DViewFactory(Seismic3DViewHooks hooks)
      : m_hooks(std::move(hooks)) {
    m_desc.viewTypeId = QString::fromLatin1(ViewTypeIds::kSeismic3D);
    m_desc.displayName = QCoreApplication::translate("BuiltinViewFactories", "三维地震视口");
    m_desc.iconName = QStringLiteral("mIconRasterLayer.svg");
    m_desc.maxActiveInstances = 2;
    m_desc.capabilities = ViewCapability::MultiInstance | ViewCapability::SupportsOverlayDrop |
                          ViewCapability::SupportsCursorSync | ViewCapability::SupportsDepthTimeSync |
                          ViewCapability::SupportsStratigraphicContext;
    m_desc.bindings = {
        {QString::fromLatin1(DataItemKinds::kSeismicVolume), {}, ViewBindingRole::Primary, 20},
        {QString::fromLatin1(DataItemKinds::kCatalogAsset), QStringLiteral("seismic"), ViewBindingRole::Primary, 20},
        {QString::fromLatin1(DataItemKinds::kCatalogAsset), QStringLiteral("horizon"), ViewBindingRole::Overlay, 10},
        {QString::fromLatin1(DataItemKinds::kCatalogAsset), QStringLiteral("fault_set"), ViewBindingRole::Overlay, 10},
        {QString::fromLatin1(DataItemKinds::kCatalogAsset), QStringLiteral("fault"), ViewBindingRole::Overlay, 10},
        {QString::fromLatin1(DataItemKinds::kModelWell), {}, ViewBindingRole::Overlay, 10},
        {QString::fromLatin1(DataItemKinds::kSeismicSectionObject), {}, ViewBindingRole::Overlay, 10},
    };
  }

  const ViewTypeDescriptor &descriptor() const override { return m_desc; }

  paleo::Result<IPaleoView *> createView(const ViewOpenRequest &request,
                                         QWidget *parent) override {
    const QString instanceId =
        QStringLiteral("seismic3d:") + QUuid::createUuid().toString(QUuid::WithoutBraces);
    auto *view = new Seismic3DView(instanceId, m_hooks, parent);
    view->setLinkageChannel(request.linkageChannel);
    if (request.primaryItem.isValid()) {
      (void)view->bindPrimary(request.primaryItem);
    }
    if (m_hooks.onViewCreated) {
      m_hooks.onViewCreated(view);
    }
    return paleo::Result<IPaleoView *>::ok(view);
  }

private:
  ViewTypeDescriptor m_desc;
  Seismic3DViewHooks m_hooks;
};

} // namespace

Seismic3DView::Seismic3DView(const QString &instanceId,
                             Seismic3DViewHooks hooks,
                             QWidget *parent)
    : QWidget(parent),
      m_instanceId(instanceId),
      m_hooks(std::move(hooks)) {
  setObjectName(QStringLiteral("seismic3dView.") + m_instanceId);
  setProperty("paleo.viewInstanceId", m_instanceId);
  setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
  setMinimumSize(0, 0);

  auto *lay = new QVBoxLayout(this);
  lay->setContentsMargins(0, 0, 0, 0);
  lay->setSpacing(0);
  m_panel = new Seismic3DViewPanel(this);
  m_panel->setMinimumSize(0, 0);
  if (m_hooks.taskService) {
    m_panel->setTaskService(m_hooks.taskService);
  }
  lay->addWidget(m_panel, 1);

  if (m_hooks.linkageHub) {
    m_hooks.linkageHub->registerView(
        m_instanceId,
        m_channel,
        ViewCapability::SupportsCursorSync | ViewCapability::SupportsDepthTimeSync |
            ViewCapability::SupportsStratigraphicContext,
        [this](const ViewLinkageEvent &ev) { onLinkageEvent(ev); });
  }
  wirePanelSignals();
  publishSliceReadout();
}

Seismic3DView::~Seismic3DView() {
  if (m_hooks.linkageHub) {
    m_hooks.linkageHub->unregisterView(m_instanceId);
  }
}

QString Seismic3DView::viewTypeId() const {
  return QString::fromLatin1(ViewTypeIds::kSeismic3D);
}

QList<DataItemRef> Seismic3DView::boundItems() const {
  QList<DataItemRef> items;
  if (m_primaryItem.isValid()) items.append(m_primaryItem);
  for (const DataItemRef &ov : m_overlayItems) items.append(ov);
  return items;
}

paleo::VoidResult Seismic3DView::bindPrimary(const DataItemRef &item) {
  m_primaryItem = item;
  publishCompanionFootprints();
  emit titleChanged(title());
  return paleo::VoidResult::ok({});
}

paleo::VoidResult Seismic3DView::addOverlayItem(const DataItemRef &item) {
  if (!item.isValid()) {
    return paleo::VoidResult::error(QStringLiteral("view.invalid_overlay"), tr("无效的叠加对象"));
  }
  if (!m_overlayItems.contains(item)) {
    m_overlayItems.append(item);
  }
  publishCompanionFootprints();
  return paleo::VoidResult::ok({});
}

bool Seismic3DView::removeOverlayItem(const DataItemRef &item) {
  const bool removed = m_overlayItems.removeAll(item) > 0;
  if (removed) publishCompanionFootprints();
  return removed;
}

QString Seismic3DView::title() const {
  return tr("三维地震视口");
}

void Seismic3DView::setEmbeddedChromeVisible(bool visible) {
  if (m_panel)
    m_panel->setEmbeddedToolbarVisible(visible);
}

bool Seismic3DView::isEmbeddedChromeVisible() const {
  return m_panel && m_panel->isEmbeddedToolbarVisible();
}

QWidget *Seismic3DView::createContextToolWidget(QWidget *parent) {
  if (!m_panel)
    return nullptr;
  auto *host = new QWidget(parent);
  host->setObjectName(QStringLiteral("seismic3dContextTools.") + m_instanceId);
  auto *lay = new QHBoxLayout(host);
  lay->setContentsMargins(0, 0, 0, 0);
  lay->setSpacing(PaleoTheme::tokens().spacingXs);
  auto addBtn = [host, lay](const QString &name, const QString &text,
                            const QString &tip, bool checkable = false,
                            bool checked = false) {
    auto *b = new QToolButton(host);
    b->setObjectName(name);
    b->setText(text);
    b->setToolTip(tip);
    b->setAutoRaise(true);
    b->setCheckable(checkable);
    b->setChecked(checked);
    b->setFixedHeight(24);
    b->setFocusPolicy(Qt::TabFocus);
    paleo::ui::compactButton(b);
    lay->addWidget(b);
    return b;
  };
  QPointer<Seismic3DViewPanel> panel(m_panel);
  using Preset = SeismicCameraController::PresetView;
  connect(addBtn(QStringLiteral("s3dCtxIso"), tr("等轴"), tr("等轴测视角")),
          &QToolButton::clicked, host, [panel] {
            if (panel) panel->triggerPresetView(Preset::Isometric);
          });
  connect(addBtn(QStringLiteral("s3dCtxTop"), tr("俯视"), tr("俯视平面视角")),
          &QToolButton::clicked, host, [panel] {
            if (panel) panel->triggerPresetView(Preset::Top);
          });
  connect(addBtn(QStringLiteral("s3dCtxFront"), tr("正视"), tr("正视视角")),
          &QToolButton::clicked, host, [panel] {
            if (panel) panel->triggerPresetView(Preset::Front);
          });
  connect(addBtn(QStringLiteral("s3dCtxSide"), tr("侧视"), tr("侧视视角")),
          &QToolButton::clicked, host, [panel] {
            if (panel) panel->triggerPresetView(Preset::Side);
          });
  connect(addBtn(QStringLiteral("s3dCtxFit"), tr("复位"), tr("居中并重置相机视角")),
          &QToolButton::clicked, host, [panel] {
            if (panel) panel->triggerFitToBounds();
          });
  connect(addBtn(QStringLiteral("s3dCtxFrame"), tr("包围盒"), tr("显示/隐藏包围线框"),
                 true, m_panel->isFrameVisibleFromHost()),
          &QToolButton::toggled, host, [panel](bool on) {
            if (panel) panel->setFrameVisibleFromHost(on);
          });
  connect(addBtn(QStringLiteral("s3dCtxIl"), QStringLiteral("IL"), tr("显示/隐藏纵测线切片"),
                 true, m_panel->isSliceVisibleFromHost(SeismicSliceSlot::Inline)),
          &QToolButton::toggled, host, [panel](bool on) {
            if (panel) panel->setSliceVisibleFromHost(SeismicSliceSlot::Inline, on);
          });
  connect(addBtn(QStringLiteral("s3dCtxXl"), QStringLiteral("XL"), tr("显示/隐藏横测线切片"),
                 true, m_panel->isSliceVisibleFromHost(SeismicSliceSlot::Crossline)),
          &QToolButton::toggled, host, [panel](bool on) {
            if (panel) panel->setSliceVisibleFromHost(SeismicSliceSlot::Crossline, on);
          });
  connect(addBtn(QStringLiteral("s3dCtxZ"), QStringLiteral("Z"), tr("显示/隐藏时间切片"),
                 true, m_panel->isSliceVisibleFromHost(SeismicSliceSlot::Time)),
          &QToolButton::toggled, host, [panel](bool on) {
            if (panel) panel->setSliceVisibleFromHost(SeismicSliceSlot::Time, on);
          });
  if (auto *src = m_panel->findChild<QComboBox *>(QStringLiteral("cbo3dColorMap"))) {
    auto *colorMap = new QComboBox(host);
    colorMap->setObjectName(QStringLiteral("s3dCtxColorMap"));
    colorMap->setToolTip(src->toolTip());
    colorMap->setFixedHeight(24);
    new ColorMapFollow(src, colorMap);
    lay->addWidget(colorMap);
  }
  const auto mirrorBtn = [this, &addBtn](const char *srcName, const char *ctxName) {
    auto *src = m_panel->findChild<QToolButton *>(QLatin1String(srcName));
    if (!src) return;
    auto *b = addBtn(QLatin1String(ctxName), src->text(), src->toolTip());
    if (QMenu *menu = src->menu()) {
      b->setMenu(menu);
      b->setPopupMode(src->popupMode());
      connect(src, &QObject::destroyed, b, [b] { b->setMenu(nullptr); });
    } else {
      connect(b, &QToolButton::clicked, src, &QToolButton::click);
    }
  };
  mirrorBtn("btn3dOverlayMenu", "s3dCtxOverlay");
  mirrorBtn("btn3dScreenshot", "s3dCtxShot");
  mirrorBtn("btn3dToolsMenu", "s3dCtxTools");
  if (auto *src = m_panel->findChild<QLabel *>(QStringLiteral("seismic3DLodLabel"))) {
    auto *lod = new QLabel(host);
    lod->setObjectName(QStringLiteral("s3dCtxLod"));
    PaleoTheme::styleTextRole(lod, PaleoTheme::TextRole::Muted);
    lay->addWidget(lod);
    const auto syncLod = [src, lod] {
      lod->setText(src->text());
      lod->setToolTip(src->toolTip());
      lod->setVisible(!src->text().isEmpty());
    };
    connect(m_panel, &Seismic3DViewPanel::lodChanged, lod, syncLod);
    syncLod();
  }
  return host;
}

void Seismic3DView::setLinkageChannel(LinkageChannel channel) {
  m_channel = channel;
  if (m_hooks.linkageHub) {
    m_hooks.linkageHub->setViewChannel(m_instanceId, channel);
  }
}

void Seismic3DView::onLinkageEvent(const ViewLinkageEvent &event) {
  if (!m_panel || event.originViewId == m_instanceId) {
    return;
  }
  QScopedValueRollback<bool> guard(m_applyingRemoteLinkage, true);
  if (event.kind == LinkageEventKind::StratigraphicContext) {
    if (!event.activeHorizon.trimmed().isEmpty() &&
        m_panel->horizonNames().contains(event.activeHorizon.trimmed())) {
      m_panel->setHorizonVisible(event.activeHorizon.trimmed(), true);
    }
    return;
  }
  if (m_channel == LinkageChannel::None || event.channel != m_channel) {
    return;
  }
  if (event.kind == LinkageEventKind::LocationFocus) {
    auto vol = m_panel->volume();
    if (vol && vol->Index()) {
      const auto *idx = vol->Index().get();
      if (std::isfinite(event.worldX) && std::isfinite(event.worldY)) {
        const auto mapper = SgyCoordinateMapper::Fit(*idx);
        double il = 0.0, xl = 0.0;
        if (mapper.valid() && mapper.MapXY(event.worldX, event.worldY, il, xl) &&
            mapper.InCoverage(event.worldX, event.worldY, 1.0)) {
          m_panel->setInline(qRound(il));
          m_panel->setCrossline(qRound(xl));
        }
      }
      if (event.hasTwtMs && std::isfinite(event.twtMs) && idx->sampleIntervalUs > 0) {
        const double dtMs = double(idx->sampleIntervalUs) / 1000.0;
        const int sample = std::clamp(qRound(event.twtMs / dtMs), 0, std::max(0, idx->sampleCount - 1));
        m_panel->setTimeSample(sample);
      }
    }
    if (event.hasTwtMs && std::isfinite(event.twtMs)) {
      m_statusReadout.cursorText = tr("TWT %1 ms").arg(QString::number(event.twtMs, 'f', 1));
      emit statusReadoutChanged(m_statusReadout);
    }
    publishCompanionFootprints();
  }
}

QVariantMap Seismic3DView::saveViewState() const {
  QVariantMap state;
  if (!m_panel) {
    return state;
  }
  state.insert(QStringLiteral("inlineNo"), m_panel->currentInline());
  state.insert(QStringLiteral("crosslineNo"), m_panel->currentCrossline());
  state.insert(QStringLiteral("timeSample"), m_panel->currentTimeSample());
  state.insert(QStringLiteral("stackMode"), m_panel->isStackModeEnabled());
  state.insert(QStringLiteral("tfEnabled"), m_panel->isTransferFunctionEnabled());
  state.insert(QStringLiteral("wellLabelsVisible"), m_panel->wellLabelsVisible());
  return state;
}

paleo::VoidResult Seismic3DView::restoreViewState(const QVariantMap &state) {
  if (!m_panel) {
    return paleo::VoidResult::ok({});
  }
  if (state.contains(QStringLiteral("stackMode"))) {
    m_panel->setStackModeEnabled(state.value(QStringLiteral("stackMode")).toBool());
  }
  if (state.contains(QStringLiteral("tfEnabled"))) {
    m_panel->setTransferFunctionEnabled(state.value(QStringLiteral("tfEnabled")).toBool());
  }
  if (state.contains(QStringLiteral("wellLabelsVisible"))) {
    m_panel->setWellLabelsVisible(state.value(QStringLiteral("wellLabelsVisible")).toBool());
  }
  if (m_panel->volume()) {
    if (state.contains(QStringLiteral("inlineNo"))) {
      m_panel->setInline(state.value(QStringLiteral("inlineNo")).toInt());
    }
    if (state.contains(QStringLiteral("crosslineNo"))) {
      m_panel->setCrossline(state.value(QStringLiteral("crosslineNo")).toInt());
    }
    if (state.contains(QStringLiteral("timeSample"))) {
      m_panel->setTimeSample(state.value(QStringLiteral("timeSample")).toInt());
    }
  }
  publishSliceReadout();
  publishCompanionFootprints();
  return paleo::VoidResult::ok({});
}

void Seismic3DView::setCustomSurveyFootprint(const QVector<QPointF> &corners,
                                             const QString &label) {
  m_customCorners = corners;
  m_customSurveyLabel = label;
  publishCompanionFootprints();
}

void Seismic3DView::publishCompanionFootprints() {
  if (!m_hooks.linkageHub || !m_panel) {
    return;
  }
  auto vol = m_panel->volume();
  if (vol && vol->Index()) {
    const auto *idx = vol->Index().get();
    const auto mapper = SgyCoordinateMapper::Fit(*idx);
    if (mapper.valid()) {
      const double ilMin = idx->inlineValues.empty() ? idx->inlineMin : idx->inlineValues.front();
      const double ilMax = idx->inlineValues.empty() ? idx->inlineMax : idx->inlineValues.back();
      const double xlMin = idx->xlineValues.empty() ? idx->xlineMin : idx->xlineValues.front();
      const double xlMax = idx->xlineValues.empty() ? idx->xlineMax : idx->xlineValues.back();
      auto mapPt = [&mapper](double il, double xl, QPointF *out) -> bool {
        double x = 0.0, y = 0.0;
        if (!mapper.MapInlineXline(il, xl, x, y) || !std::isfinite(x) || !std::isfinite(y)) {
          return false;
        }
        *out = QPointF(x, y);
        return true;
      };
      QPointF c0, c1, c2, c3;
      if (mapPt(ilMin, xlMin, &c0) && mapPt(ilMax, xlMin, &c1) &&
          mapPt(ilMax, xlMax, &c2) && mapPt(ilMin, xlMax, &c3)) {
        SpatialCompanionFootprint bboxFp;
        bboxFp.viewInstanceId = m_instanceId;
        bboxFp.footprintId = QStringLiteral("survey_bbox");
        bboxFp.title = tr("三维地震工区");
        bboxFp.sourceViewType = QString::fromLatin1(ViewTypeIds::kSeismic3D);
        bboxFp.channel = m_channel;
        bboxFp.geometryKind = CompanionGeometryKind::Polygon;
        bboxFp.strokeWidthMm = 0.65;
        bboxFp.snappable = true;
        bboxFp.features.append({m_instanceId, bboxFp.title, {c0, c1, c2, c3},
                                QStringLiteral("seismic_3d_bbox"), {}});
        m_hooks.linkageHub->publishFootprint(bboxFp);
      }
      const int curIl = m_panel->currentInline();
      const int curXl = m_panel->currentCrossline();
      QVector<CompanionFeature> slices;
      QPointF s0, s1;
      if (mapPt(curIl, xlMin, &s0) && mapPt(curIl, xlMax, &s1)) {
        slices.append({QStringLiteral("il"), QStringLiteral("IL %1").arg(curIl), {s0, s1},
                       QStringLiteral("seismic_3d_inline"), {}});
      }
      if (mapPt(ilMin, curXl, &s0) && mapPt(ilMax, curXl, &s1)) {
        slices.append({QStringLiteral("xl"), QStringLiteral("XL %1").arg(curXl), {s0, s1},
                       QStringLiteral("seismic_3d_crossline"), {}});
      }
      if (!slices.isEmpty()) {
        SpatialCompanionFootprint sliceFp;
        sliceFp.viewInstanceId = m_instanceId;
        sliceFp.footprintId = QStringLiteral("active_slices");
        sliceFp.title = tr("三维切片线 · IL %1 / XL %2").arg(curIl).arg(curXl);
        sliceFp.sourceViewType = QString::fromLatin1(ViewTypeIds::kSeismic3D);
        sliceFp.channel = m_channel;
        sliceFp.geometryKind = CompanionGeometryKind::Polyline;
        sliceFp.strokeWidthMm = 0.55;
        sliceFp.dashed = true;
        sliceFp.snappable = true;
        sliceFp.features = std::move(slices);
        m_hooks.linkageHub->publishFootprint(sliceFp);
      }
      return;
    }
  }
  if (m_customCorners.size() >= 3) {
    SpatialCompanionFootprint bboxFp;
    bboxFp.viewInstanceId = m_instanceId;
    bboxFp.footprintId = QStringLiteral("survey_bbox");
    bboxFp.title = m_customSurveyLabel.isEmpty() ? tr("三维地震工区") : m_customSurveyLabel;
    bboxFp.sourceViewType = QString::fromLatin1(ViewTypeIds::kSeismic3D);
    bboxFp.channel = m_channel;
    bboxFp.geometryKind = CompanionGeometryKind::Polygon;
    bboxFp.strokeWidthMm = 0.65;
    bboxFp.snappable = true;
    bboxFp.features.append({m_instanceId, bboxFp.title, m_customCorners,
                            QStringLiteral("seismic_3d_bbox"), {}});
    m_hooks.linkageHub->publishFootprint(bboxFp);
    m_hooks.linkageHub->removeFootprint(m_instanceId, QStringLiteral("active_slices"));
    return;
  }
  m_hooks.linkageHub->removeFootprint(m_instanceId, QStringLiteral("survey_bbox"));
  m_hooks.linkageHub->removeFootprint(m_instanceId, QStringLiteral("active_slices"));
}

void Seismic3DView::wirePanelSignals() {
  if (!m_panel) {
    return;
  }
  connect(m_panel, &Seismic3DViewPanel::inlineChanged, this, [this](int) {
    publishSliceReadout();
    publishCompanionFootprints();
    publishSliceFocus();
  });
  connect(m_panel, &Seismic3DViewPanel::crosslineChanged, this, [this](int) {
    publishSliceReadout();
    publishCompanionFootprints();
    publishSliceFocus();
  });
  connect(m_panel, &Seismic3DViewPanel::timeChanged, this, [this](int) {
    publishSliceReadout();
    publishSliceFocus();
  });
  connect(m_panel, &Seismic3DViewPanel::lodChanged, this, [this](const QString &quality) {
    m_statusReadout.primaryMetrics = quality;
    emit statusReadoutChanged(m_statusReadout);
  });
}

void Seismic3DView::publishSliceFocus() {
  if (m_applyingRemoteLinkage || !m_panel || !m_hooks.linkageHub ||
      m_channel == LinkageChannel::None) {
    return;
  }
  auto vol = m_panel->volume();
  if (!vol || !vol->Index()) {
    return;
  }
  const auto *idx = vol->Index().get();
  ViewLinkageEvent ev;
  ev.kind = LinkageEventKind::LocationFocus;
  ev.channel = m_channel;
  ev.originViewId = m_instanceId;
  ev.cursorVisible = true;
  const auto mapper = SgyCoordinateMapper::Fit(*idx);
  if (mapper.valid()) {
    double wx = 0.0, wy = 0.0;
    if (mapper.MapInlineXline(m_panel->currentInline(), m_panel->currentCrossline(), wx, wy) &&
        std::isfinite(wx) && std::isfinite(wy)) {
      ev.worldX = wx;
      ev.worldY = wy;
    }
  }
  if (idx->sampleIntervalUs > 0) {
    ev.twtMs = double(m_panel->currentTimeSample()) * (double(idx->sampleIntervalUs) / 1000.0);
    ev.hasTwtMs = true;
  }
  m_hooks.linkageHub->publishThrottled(ev, 16);
}

void Seismic3DView::publishSliceReadout() {
  if (!m_panel) {
    return;
  }
  m_statusReadout.cursorText = tr("IL %1 · XL %2 · Z %3")
                                   .arg(m_panel->currentInline())
                                   .arg(m_panel->currentCrossline())
                                   .arg(m_panel->currentTimeSample());
  if (m_statusReadout.primaryMetrics.isEmpty()) {
    m_statusReadout.primaryMetrics = m_panel->isFallbackActive() ? tr("2D 回退") : tr("三维地震");
  }
  emit statusReadoutChanged(m_statusReadout);
}

void Seismic3DView::prepareForReparent(bool toFloating) {
  Q_UNUSED(toFloating);
  if (m_panel && m_panel->viewport()) {
    m_panel->viewport()->prepareForReparent();
  }
}

void Seismic3DView::finishReparent(bool isFloating) {
  Q_UNUSED(isFloating);
  if (m_panel && m_panel->viewport()) {
    m_panel->viewport()->finishReparent();
  }
}

std::shared_ptr<IPaleoViewFactory> createSeismic3DViewFactory(Seismic3DViewHooks hooks) {
  return std::make_shared<Seismic3DViewFactory>(std::move(hooks));
}

} // namespace seismic

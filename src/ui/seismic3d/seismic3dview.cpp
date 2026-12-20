// 层：视图
#include "ui/seismic3d/seismic3dview.h"

#include "linkage/viewlinkagehub.h"
#include "services/seismictaskservice.h"
#include "ui/seismic3d/seismic3dviewpanel.h"

#include <QCoreApplication>
#include <QUuid>
#include <QVBoxLayout>

#include <cmath>

namespace seismic {
namespace {

using namespace paleo::workspace;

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
        {QString::fromLatin1(DataItemKinds::kModelWell), {}, ViewBindingRole::Overlay, 10},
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
  return m_primaryItem.isValid() ? QList<DataItemRef>{m_primaryItem} : QList<DataItemRef>{};
}

paleo::VoidResult Seismic3DView::bindPrimary(const DataItemRef &item) {
  m_primaryItem = item;
  emit titleChanged(title());
  return paleo::VoidResult::ok({});
}

QString Seismic3DView::title() const {
  return tr("三维地震视口");
}

void Seismic3DView::setLinkageChannel(LinkageChannel channel) {
  m_channel = channel;
  if (m_hooks.linkageHub) {
    m_hooks.linkageHub->setViewChannel(m_instanceId, channel);
  }
}

void Seismic3DView::onLinkageEvent(const ViewLinkageEvent &event) {
  if (!m_panel || event.originViewId == m_instanceId || m_channel == LinkageChannel::None) {
    return;
  }
  if (event.kind == LinkageEventKind::LocationFocus && event.hasTwtMs &&
      std::isfinite(event.twtMs)) {
    m_statusReadout.cursorText = tr("TWT %1 ms").arg(QString::number(event.twtMs, 'f', 1));
    emit statusReadoutChanged(m_statusReadout);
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
  return paleo::VoidResult::ok({});
}

void Seismic3DView::wirePanelSignals() {
  if (!m_panel) {
    return;
  }
  connect(m_panel, &Seismic3DViewPanel::inlineChanged, this, [this](int) { publishSliceReadout(); });
  connect(m_panel, &Seismic3DViewPanel::crosslineChanged, this, [this](int) { publishSliceReadout(); });
  connect(m_panel, &Seismic3DViewPanel::timeChanged, this, [this](int) { publishSliceReadout(); });
  connect(m_panel, &Seismic3DViewPanel::lodChanged, this, [this](const QString &quality) {
    m_statusReadout.primaryMetrics = quality;
    emit statusReadoutChanged(m_statusReadout);
  });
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

std::shared_ptr<IPaleoViewFactory> createSeismic3DViewFactory(Seismic3DViewHooks hooks) {
  return std::make_shared<Seismic3DViewFactory>(std::move(hooks));
}

} // namespace seismic

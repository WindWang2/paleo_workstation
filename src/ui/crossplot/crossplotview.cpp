// 层：视图
#include "ui/crossplot/crossplotview.h"

#include "linkage/viewlinkagehub.h"
#include "ui/crossplot/crossplotpanel.h"

#include <QCoreApplication>
#include <QUuid>
#include <QVBoxLayout>

namespace paleo::crossplot {
namespace {

using namespace paleo::workspace;

class CrossplotViewFactory final : public IPaleoViewFactory {
public:
  explicit CrossplotViewFactory(CrossplotViewHooks hooks) : m_hooks(std::move(hooks)) {
    m_desc.viewTypeId = QString::fromLatin1(ViewTypeIds::kCrossplot);
    m_desc.displayName = QCoreApplication::translate("BuiltinViewFactories", "交会图与分类");
    m_desc.iconName = QStringLiteral("mIconPointLayer.svg");
    m_desc.capabilities = ViewCapability::MultiInstance | ViewCapability::SupportsSelectionSync;
    m_desc.bindings = {
        {QString::fromLatin1(DataItemKinds::kCatalogAsset), QStringLiteral("well_log"), ViewBindingRole::Secondary, 5},
    };
  }

  const ViewTypeDescriptor &descriptor() const override { return m_desc; }

  paleo::Result<IPaleoView *> createView(const ViewOpenRequest &request,
                                         QWidget *parent) override {
    const QString instanceId =
        QStringLiteral("crossplot:") + QUuid::createUuid().toString(QUuid::WithoutBraces);
    auto *view = new CrossplotView(instanceId, m_hooks, parent);
    view->setLinkageChannel(request.linkageChannel);
    if (request.primaryItem.isValid())
      (void)view->bindPrimary(request.primaryItem);
    return paleo::Result<IPaleoView *>::ok(view);
  }

private:
  ViewTypeDescriptor m_desc;
  CrossplotViewHooks m_hooks;
};

} // namespace

CrossplotView::CrossplotView(const QString &instanceId,
                             CrossplotViewHooks hooks,
                             QWidget *parent)
    : QWidget(parent),
      m_instanceId(instanceId),
      m_hooks(std::move(hooks)) {
  setObjectName(QStringLiteral("crossplotView.") + m_instanceId);
  setProperty("paleo.viewInstanceId", m_instanceId);
  setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
  setMinimumSize(0, 0);

  auto *lay = new QVBoxLayout(this);
  lay->setContentsMargins(0, 0, 0, 0);
  lay->setSpacing(0);
  m_panel = new CrossplotPanel(this);
  m_panel->setMinimumSize(0, 0);
  lay->addWidget(m_panel, 1);

  if (m_hooks.onPanelCreated)
    m_hooks.onPanelCreated(m_panel);

  if (m_hooks.linkageHub) {
    m_hooks.linkageHub->registerView(
        m_instanceId, m_channel,
        ViewCapability::SupportsSelectionSync | ViewCapability::SupportsStratigraphicContext,
        [this](const ViewLinkageEvent &ev) { onLinkageEvent(ev); });
  }
  m_statusReadout.primaryMetrics = tr("交会图与分类");
}

CrossplotView::~CrossplotView() {
  if (m_hooks.linkageHub)
    m_hooks.linkageHub->unregisterView(m_instanceId);
}

QString CrossplotView::viewTypeId() const {
  return QString::fromLatin1(ViewTypeIds::kCrossplot);
}

QList<DataItemRef> CrossplotView::boundItems() const {
  return m_primaryItem.isValid() ? QList<DataItemRef>{m_primaryItem} : QList<DataItemRef>{};
}

paleo::VoidResult CrossplotView::bindPrimary(const DataItemRef &item) {
  m_primaryItem = item;
  emit titleChanged(title());
  return paleo::VoidResult::ok({});
}

QString CrossplotView::title() const {
  return tr("交会图");
}

void CrossplotView::setLinkageChannel(LinkageChannel channel) {
  m_channel = channel;
  if (m_hooks.linkageHub)
    m_hooks.linkageHub->setViewChannel(m_instanceId, channel);
}

void CrossplotView::onLinkageEvent(const ViewLinkageEvent &event) {
  if (event.originViewId == m_instanceId) return;
  if (event.kind == LinkageEventKind::StratigraphicContext) {
    if (!event.activeHorizon.trimmed().isEmpty()) {
      m_statusReadout.modeBadge = event.activeHorizon.trimmed();
      emit statusReadoutChanged(m_statusReadout);
    }
    return;
  }
  if (m_channel == LinkageChannel::None || event.channel != m_channel) return;
  if (event.kind == LinkageEventKind::SelectionSync &&
      ViewLinkageHub::isWellSelectionDomain(event.selectionDomain) &&
      !event.selectedIds.isEmpty()) {
    m_statusReadout.primaryMetrics = tr("联动井：%1").arg(event.selectedIds.join(QStringLiteral(", ")));
    emit statusReadoutChanged(m_statusReadout);
  }
}

QVariantMap CrossplotView::saveViewState() const {
  QVariantMap state;
  if (!m_panel)
    return state;
  const Axes ax = m_panel->axesForState();
  state.insert(QStringLiteral("x"), ax.x);
  state.insert(QStringLiteral("y"), ax.y);
  state.insert(QStringLiteral("z"), ax.z);
  return state;
}

paleo::VoidResult CrossplotView::restoreViewState(const QVariantMap &state) {
  if (!m_panel)
    return paleo::VoidResult::error(QStringLiteral("crossplot.no_panel"),
                                    tr("交会图面板不可用"));
  if (!state.contains(QStringLiteral("x")) && !state.contains(QStringLiteral("y")) &&
      !state.contains(QStringLiteral("z")))
    return paleo::VoidResult::ok({});
  const Axes cur = m_panel->axesForState();
  const int x = state.contains(QStringLiteral("x")) ? state.value(QStringLiteral("x")).toInt()
                                                    : cur.x;
  const int y = state.contains(QStringLiteral("y")) ? state.value(QStringLiteral("y")).toInt()
                                                    : cur.y;
  const int z = state.contains(QStringLiteral("z")) ? state.value(QStringLiteral("z")).toInt()
                                                    : cur.z;
  if (!m_panel->restoreAxes(x, y, z))
    return paleo::VoidResult::error(QStringLiteral("crossplot.axes"),
                                    tr("无法恢复已保存的交会图坐标轴"));
  return paleo::VoidResult::ok({});
}

std::shared_ptr<IPaleoViewFactory> createCrossplotViewFactory(CrossplotViewHooks hooks) {
  return std::make_shared<CrossplotViewFactory>(std::move(hooks));
}

} // namespace paleo::crossplot

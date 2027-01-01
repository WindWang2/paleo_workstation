// 层：视图
#include "ui/workspace/stratigraphycorrview.h"

#include "linkage/viewlinkagehub.h"
#include "ui/pages/stratigraphypage.h"
#include "ui/paleotheme.h"
#include "workflow/stratigraphyworkflow.h"

#include <QCoreApplication>
#include <QDebug>
#include <QLabel>
#include <QUuid>
#include <QStringList>
#include <QVBoxLayout>
#include <cmath>

namespace {

using namespace paleo::workspace;

class StratigraphyCorrViewFactory final : public IPaleoViewFactory {
public:
  explicit StratigraphyCorrViewFactory(StratigraphyCorrViewHooks hooks)
      : m_hooks(std::move(hooks)) {
    m_desc.viewTypeId = QString::fromLatin1(ViewTypeIds::kStratigraphyCorr);
    m_desc.displayName = QCoreApplication::translate("BuiltinViewFactories", "地层对比");
    m_desc.iconName = QStringLiteral("mActionSplitParts.svg");
    m_desc.capabilities = ViewCapability::Editable | ViewCapability::SupportsUndoRedo |
                          ViewCapability::SupportsExport | ViewCapability::SupportsStratigraphicContext;
    m_desc.bindings = {
        {QString::fromLatin1(DataItemKinds::kStratigraphyProject), {}, ViewBindingRole::Primary, 20},
    };
  }

  const ViewTypeDescriptor &descriptor() const override { return m_desc; }

  paleo::Result<IPaleoView *> createView(const ViewOpenRequest &request,
                                         QWidget *parent) override {
    const QString instanceId =
        QStringLiteral("stratigraphy_corr:") + QUuid::createUuid().toString(QUuid::WithoutBraces);
    auto *view = new StratigraphyCorrView(instanceId, m_hooks, parent);
    view->setLinkageChannel(request.linkageChannel);
    if (request.primaryItem.isValid()) {
      (void)view->bindPrimary(request.primaryItem);
    }
    return paleo::Result<IPaleoView *>::ok(view);
  }

private:
  ViewTypeDescriptor m_desc;
  StratigraphyCorrViewHooks m_hooks;
};

} // namespace

StratigraphyCorrView::StratigraphyCorrView(const QString &instanceId,
                                           StratigraphyCorrViewHooks hooks,
                                           QWidget *parent)
    : QWidget(parent),
      m_instanceId(instanceId),
      m_hooks(std::move(hooks)) {
  setObjectName(QStringLiteral("stratigraphyCorrView.") + m_instanceId);
  setProperty("paleo.viewInstanceId", m_instanceId);
  setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
  setMinimumSize(0, 0);
  PaleoTheme::styleSurfaceContainer(this, PaleoTheme::SurfaceRole::Surface);

  auto *lay = new QVBoxLayout(this);
  lay->setContentsMargins(0, 0, 0, 0);
  lay->setSpacing(0);

  if (m_hooks.workflow) {
    m_page = new StratigraphyPage(m_hooks.workflow, this);
    // Avoid colliding with the main window singleton objectName ("stratigraphyPage").
    m_page->setObjectName(QStringLiteral("stratigraphyCorrInnerPage"));
    m_page->setMinimumSize(0, 0);
    lay->addWidget(m_page, 1);
    m_statusReadout.primaryMetrics = tr("地层对比已就绪");
  } else {
    auto *empty = new QLabel(tr("地层对比工作流未初始化"), this);
    empty->setObjectName(QStringLiteral("stratigraphyCorrEmptyLabel"));
    empty->setAlignment(Qt::AlignCenter);
    PaleoTheme::styleMutedCaption(empty);
    lay->addWidget(empty, 1);
    m_statusReadout.primaryMetrics = tr("工作流未就绪");
  }

  if (m_hooks.linkageHub) {
    m_hooks.linkageHub->registerView(
        m_instanceId, m_channel,
        ViewCapability::SupportsStratigraphicContext | ViewCapability::SupportsSelectionSync |
            ViewCapability::SupportsCursorSync,
        [this](const ViewLinkageEvent &ev) { onLinkageEvent(ev); });
  }
  if (m_hooks.workflow) {
    connect(m_hooks.workflow, &StratigraphyWorkflow::changed, this,
            &StratigraphyCorrView::publishCompanionFootprint);
    connect(m_hooks.workflow, &StratigraphyWorkflow::documentReplaced, this,
            &StratigraphyCorrView::publishCompanionFootprint);
  }
  publishCompanionFootprint();
}

StratigraphyCorrView::~StratigraphyCorrView() {
  if (m_hooks.linkageHub) {
    m_hooks.linkageHub->unregisterView(m_instanceId);
  }
}

QString StratigraphyCorrView::viewTypeId() const {
  return QString::fromLatin1(ViewTypeIds::kStratigraphyCorr);
}

QList<DataItemRef> StratigraphyCorrView::boundItems() const {
  return m_primaryItem.isValid() ? QList<DataItemRef>{m_primaryItem} : QList<DataItemRef>{};
}

paleo::VoidResult StratigraphyCorrView::bindPrimary(const DataItemRef &item) {
  m_primaryItem = item;
  publishCompanionFootprint();
  emit titleChanged(title());
  return paleo::VoidResult::ok({});
}

QString StratigraphyCorrView::title() const {
  return tr("地层对比");
}

void StratigraphyCorrView::setLinkageChannel(LinkageChannel channel) {
  m_channel = channel;
  if (m_hooks.linkageHub) {
    m_hooks.linkageHub->setViewChannel(m_instanceId, channel);
  }
  publishCompanionFootprint();
}

void StratigraphyCorrView::onLinkageEvent(const ViewLinkageEvent &event) {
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
  } else if (event.kind == LinkageEventKind::LocationFocus && !event.wellId.isEmpty()) {
    m_statusReadout.cursorText = tr("聚焦井 %1").arg(event.wellId);
    emit statusReadoutChanged(m_statusReadout);
  }
}

void StratigraphyCorrView::setCompanionVisualState(CompanionVisualState state) {
  if (m_visualState == state) return;
  m_visualState = state;
  publishCompanionFootprint();
}

void StratigraphyCorrView::publishCompanionFootprint() {
  if (!m_hooks.linkageHub) return;
  const QString fpId = QStringLiteral("stratigraphy_corr_line");
  const QVector<StratigraphyWellPoint> wellPts =
      m_hooks.resolveWellPoints
          ? m_hooks.resolveWellPoints()
          : (m_hooks.workflow ? m_hooks.workflow->orderedWellCoordinates()
                              : QVector<StratigraphyWellPoint>{});
  QVector<QPointF> vertices;
  QStringList wellIds;
  QString crsSpec;
  bool haveCrsSpec = false;
  bool mixedCrs = false;
  for (const auto &pt : wellPts) {
    if (!pt.hasCoordinates()) continue;
    // 井位 CRS 是自由文本，同一坐标系常有多种写法（EPSG:4490 / epsg:4490 / 4490 /
    // 完整 WKT）；按原文比较会把同系误判为混合，整条对比线从地图上消失。
    const QString crs = canonicalizeCrsSpec(pt.crs);
    if (!haveCrsSpec) {
      crsSpec = crs;
      haveCrsSpec = true;
    } else if (crs != crsSpec) {
      mixedCrs = true;
    }
    vertices.append(QPointF(pt.x, pt.y));
    wellIds.append(QString::number(pt.wellId));
  }
  if (vertices.isEmpty()) {
    m_hooks.linkageHub->removeFootprint(m_instanceId, fpId);
    return;
  }

  // 一个 footprint 只能声明一个 CRS。当前视图没有可靠的逐点坐标变换
  // 上下文，因此混合 CRS（含空/非空混合）必须 fail-closed，不能把后续
  // 井坐标静默按第一口井的 CRS 错置，也不能按 CRS 重连并伪造井间邻接。
  if (mixedCrs) {
    m_hooks.linkageHub->removeFootprint(m_instanceId, fpId);
    qWarning() << "StratigraphyCorrView: refusing companion footprint with mixed well CRS";
    return;
  }

  const DataItemRef objRef =
      m_primaryItem.isValid()
          ? m_primaryItem
          : DataItemRef{QString::fromLatin1(DataItemKinds::kStratigraphyProject),
                        QStringLiteral("active"), {}, {}};
  SpatialCompanionFootprint fp;
  fp.viewInstanceId = m_instanceId;
  fp.footprintId = fpId;
  fp.title = title();
  fp.sourceViewType = QString::fromLatin1(ViewTypeIds::kStratigraphyCorr);
  fp.objectRef = objRef;
  fp.objectKey = objRef.toCanonicalKey();
  fp.visualState = m_visualState;
  fp.channel = m_channel;
  fp.geometryKind = (vertices.size() >= 2) ? CompanionGeometryKind::Polyline
                                           : CompanionGeometryKind::Point;
  fp.crsWktOrAuthId = crsSpec;
  fp.strokeWidthMm = (m_visualState == CompanionVisualState::Active) ? 0.9 : 0.6;
  fp.dashed = (m_visualState == CompanionVisualState::ReferenceVisible);
  fp.snappable = true;
  CompanionFeature feat;
  feat.featureKey = objRef.id;
  feat.label = title();
  feat.vertices = std::move(vertices);
  feat.role = fpId;
  feat.attributes.insert(QStringLiteral("wellIds"), wellIds.join(QLatin1Char(',')));
  feat.attributes.insert(QStringLiteral("paleo_object_kind"), objRef.kind);
  feat.attributes.insert(QStringLiteral("paleo_object_id"), objRef.id);
  fp.features.append(std::move(feat));
  m_hooks.linkageHub->publishFootprint(fp);
}

std::shared_ptr<IPaleoViewFactory> createStratigraphyCorrViewFactory(StratigraphyCorrViewHooks hooks) {
  return std::make_shared<StratigraphyCorrViewFactory>(std::move(hooks));
}

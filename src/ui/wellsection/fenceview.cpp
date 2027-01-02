// 层：视图
#include "ui/wellsection/fenceview.h"

#include "linkage/viewlinkagehub.h"
#include "ui/paleotheme.h"
#include "ui/wellsection/fencewidget.h"

#include <QCoreApplication>
#include <QHBoxLayout>
#include <QLabel>
#include <QToolButton>
#include <QUuid>
#include <QVBoxLayout>

namespace {

using namespace paleo::workspace;

class FenceViewFactory final : public IPaleoViewFactory {
public:
  explicit FenceViewFactory(FenceViewHooks hooks) : m_hooks(std::move(hooks)) {
    m_desc.viewTypeId = QString::fromLatin1(ViewTypeIds::kFence);
    m_desc.displayName = QCoreApplication::translate("BuiltinViewFactories", "栅状图");
    m_desc.iconName = QStringLiteral("mActionAddMap.svg");
    m_desc.capabilities = ViewCapability::Editable | ViewCapability::MultiInstance |
                          ViewCapability::SupportsSelectionSync |
                          ViewCapability::SupportsStratigraphicContext;
    m_desc.bindings = {
        {QString::fromLatin1(DataItemKinds::kWellSection), {}, ViewBindingRole::Secondary, 10},
    };
  }

  const ViewTypeDescriptor &descriptor() const override { return m_desc; }

  paleo::Result<IPaleoView *> createView(const ViewOpenRequest &request,
                                         QWidget *parent) override {
    const QString instanceId =
        QStringLiteral("fence:") + QUuid::createUuid().toString(QUuid::WithoutBraces);
    auto *view = new FenceView(instanceId, m_hooks, parent);
    view->setLinkageChannel(request.linkageChannel);
    if (request.primaryItem.isValid())
      (void)view->bindPrimary(request.primaryItem);
    return paleo::Result<IPaleoView *>::ok(view);
  }

private:
  ViewTypeDescriptor m_desc;
  FenceViewHooks m_hooks;
};

} // namespace

FenceView::FenceView(const QString &instanceId, FenceViewHooks hooks, QWidget *parent)
    : QWidget(parent),
      m_instanceId(instanceId),
      m_hooks(std::move(hooks)) {
  setObjectName(QStringLiteral("fenceView.") + m_instanceId);
  setProperty("paleo.viewInstanceId", m_instanceId);
  setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
  setMinimumSize(0, 0);

  auto *lay = new QVBoxLayout(this);
  lay->setContentsMargins(0, 0, 0, 0);
  lay->setSpacing(0);

  if (m_hooks.createFence)
    m_fence = m_hooks.createFence(this);
  if (m_fence) {
    m_fence->setMinimumSize(0, 0);
    lay->addWidget(m_fence, 1);
    connect(m_fence, &WellSectionFenceWidget::sectionsChanged, this, [this] {
      refreshReadout();
      publishCompanionFootprint();
      emit titleChanged(title());
    });
  } else {
    auto *empty = new QLabel(tr("栅状图工作流未初始化：请先打开工程并加载井位数据"), this);
    empty->setObjectName(QStringLiteral("fenceEmptyLabel"));
    empty->setAlignment(Qt::AlignCenter);
    PaleoTheme::styleMutedCaption(empty);
    lay->addWidget(empty, 1);
  }

  if (m_hooks.linkageHub) {
    m_hooks.linkageHub->registerView(
        m_instanceId, m_channel,
        ViewCapability::SupportsSelectionSync | ViewCapability::SupportsStratigraphicContext, {});
  }
  refreshReadout();
  publishCompanionFootprint();
}

FenceView::~FenceView() {
  if (m_hooks.linkageHub)
    m_hooks.linkageHub->unregisterView(m_instanceId);
}

QString FenceView::viewTypeId() const {
  return QString::fromLatin1(ViewTypeIds::kFence);
}

QWidget *FenceView::createContextToolWidget(QWidget *parent) {
  if (!m_fence)
    return nullptr;
  auto *host = new QWidget(parent);
  host->setObjectName(QStringLiteral("fenceContextTools.") + m_instanceId);
  auto *lay = new QHBoxLayout(host);
  lay->setContentsMargins(0, 0, 0, 0);
  lay->setSpacing(PaleoTheme::tokens().spacingXs);
  QPointer<WellSectionFenceWidget> fence(m_fence);
  auto addBtn = [host, lay](const QString &name, const QString &text, const QString &tip) {
    auto *b = new QToolButton(host);
    b->setObjectName(name);
    b->setText(text);
    b->setToolTip(tip);
    b->setAutoRaise(true);
    b->setFixedHeight(24);
    b->setFocusPolicy(Qt::TabFocus);
    lay->addWidget(b);
    return b;
  };
  connect(addBtn(QStringLiteral("fenceCtxAuto"), tr("自动布点"), tr("按井位自动规划栅状剖面")),
          &QToolButton::clicked, host, [fence] { if (fence) fence->autoPlan(3); });
  connect(addBtn(QStringLiteral("fenceCtxMd"), QStringLiteral("MD"), tr("切换为测深域 (MD)")),
          &QToolButton::clicked, host, [fence] {
            if (fence) fence->applyDepthDomain(wellsection::DepthDomain::MD);
          });
  connect(addBtn(QStringLiteral("fenceCtxTvd"), QStringLiteral("TVD"), tr("切换为垂深域 (TVD)")),
          &QToolButton::clicked, host, [fence] {
            if (fence) fence->applyDepthDomain(wellsection::DepthDomain::TVD);
          });
  connect(addBtn(QStringLiteral("fenceCtxEqual"), tr("等距"), tr("等距井距模式")),
          &QToolButton::clicked, host, [fence] {
            if (fence) fence->applySpacingMode(wellsection::SpacingMode::Equal);
          });
  connect(addBtn(QStringLiteral("fenceCtxProp"), tr("比例"), tr("按井口距离比例排布")),
          &QToolButton::clicked, host, [fence] {
            if (fence) fence->applySpacingMode(wellsection::SpacingMode::Proportional);
          });
  return host;
}

QList<DataItemRef> FenceView::boundItems() const {
  return m_primaryItem.isValid() ? QList<DataItemRef>{m_primaryItem} : QList<DataItemRef>{};
}

paleo::VoidResult FenceView::bindPrimary(const DataItemRef &item) {
  m_primaryItem = item;
  publishCompanionFootprint();
  emit titleChanged(title());
  return paleo::VoidResult::ok({});
}

QString FenceView::title() const {
  if (m_fence && m_fence->sectionCount() > 0)
    return tr("栅状图 (%1 条)").arg(m_fence->sectionCount());
  return tr("栅状图");
}

void FenceView::setLinkageChannel(LinkageChannel channel) {
  m_channel = channel;
  if (m_hooks.linkageHub)
    m_hooks.linkageHub->setViewChannel(m_instanceId, channel);
  publishCompanionFootprint();
}

void FenceView::setCompanionVisualState(CompanionVisualState state) {
  if (m_visualState == state) return;
  m_visualState = state;
  publishCompanionFootprint();
}

void FenceView::setChoices(const QVector<WellSectionPanel::WellChoice> &choices) {
  if (m_fence) m_fence->setChoices(choices);
}

void FenceView::publishCompanionFootprint() {
  if (!m_hooks.linkageHub) return;
  const QString fpId = QStringLiteral("fence_lines");
  if (!m_fence) {
    m_hooks.linkageHub->removeFootprint(m_instanceId, fpId);
    return;
  }
  const auto paths = m_fence->sectionPaths();
  const DataItemRef objRef =
      m_primaryItem.isValid()
          ? m_primaryItem
          : DataItemRef{QString::fromLatin1(DataItemKinds::kWellSection),
                        QStringLiteral("fence"), {}, {}};
  SpatialCompanionFootprint fp;
  fp.viewInstanceId = m_instanceId;
  fp.footprintId = fpId;
  fp.title = title();
  fp.sourceViewType = QString::fromLatin1(ViewTypeIds::kFence);
  fp.objectRef = objRef;
  fp.objectKey = objRef.toCanonicalKey();
  fp.visualState = m_visualState;
  fp.channel = m_channel;
  fp.geometryKind = CompanionGeometryKind::Polyline;
  fp.strokeWidthMm = (m_visualState == CompanionVisualState::Active) ? 0.9 : 0.6;
  fp.dashed = (m_visualState == CompanionVisualState::ReferenceVisible);
  fp.snappable = true;
  QString crsSpec;
  for (const auto &path : paths) {
    if (path.points.size() < 2 || path.hasMixedCrs) {
      if (path.hasMixedCrs)
        qWarning("FenceView::publishCompanionFootprint: mixed well CRS in path %s, skipping",
                 qPrintable(path.sectionId));
      continue;
    }
    const QString pCrs = path.crs.trimmed();
    if (!pCrs.isEmpty()) {
      if (crsSpec.isEmpty()) {
        crsSpec = pCrs;
      } else if (crsSpec.compare(pCrs, Qt::CaseInsensitive) != 0) {
        qWarning("FenceView::publishCompanionFootprint: path %s CRS %s differs from %s, skipping",
                 qPrintable(path.sectionId), qPrintable(pCrs), qPrintable(crsSpec));
        continue;
      }
    }
    CompanionFeature feat;
    feat.featureKey = path.sectionId;
    feat.label = path.title;
    feat.vertices = path.points;
    feat.role = QStringLiteral("fence_line");
    feat.attributes.insert(QStringLiteral("sectionId"), path.sectionId);
    feat.attributes.insert(QStringLiteral("wellIds"), path.wellIds.join(QLatin1Char(',')));
    feat.attributes.insert(QStringLiteral("paleo_object_kind"), objRef.kind);
    feat.attributes.insert(QStringLiteral("paleo_object_id"), objRef.id);
    fp.features.append(std::move(feat));
  }
  if (fp.features.isEmpty()) {
    m_hooks.linkageHub->removeFootprint(m_instanceId, fpId);
    return;
  }
  fp.crsWktOrAuthId = crsSpec;
  m_hooks.linkageHub->publishFootprint(fp);
}

QVariantMap FenceView::saveViewState() const {
  QVariantMap state;
  if (!m_fence)
    return state;
  QVariantList sections;
  for (int i = 0; i < m_fence->sectionCount(); ++i)
    sections.append(m_fence->sectionWellIds(i));
  state.insert(QStringLiteral("sections"), sections);
  return state;
}

paleo::VoidResult FenceView::restoreViewState(const QVariantMap &state) {
  if (!m_fence)
    return paleo::VoidResult::ok({});
  const QVariantList raw = state.value(QStringLiteral("sections")).toList();
  if (!raw.isEmpty()) {
    QVector<QStringList> sections;
    sections.reserve(raw.size());
    for (const QVariant &v : raw)
      sections.append(v.toStringList());
    m_fence->setSections(sections);
  }
  refreshReadout();
  publishCompanionFootprint();
  return paleo::VoidResult::ok({});
}

void FenceView::refreshReadout() {
  const int n = m_fence ? m_fence->sectionCount() : 0;
  m_statusReadout.primaryMetrics = n > 0 ? tr("栅状图 · %1 条剖面").arg(n) : tr("栅状图");
  emit statusReadoutChanged(m_statusReadout);
}

std::shared_ptr<IPaleoViewFactory> createFenceViewFactory(FenceViewHooks hooks) {
  return std::make_shared<FenceViewFactory>(std::move(hooks));
}

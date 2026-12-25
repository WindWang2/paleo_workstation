// 层：视图
#include "ui/workspace/stratigraphycorrview.h"

#include "linkage/viewlinkagehub.h"
#include "ui/pages/stratigraphypage.h"
#include "ui/paleotheme.h"
#include "workflow/stratigraphyworkflow.h"

#include <QCoreApplication>
#include <QLabel>
#include <QUuid>
#include <QVBoxLayout>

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
        m_instanceId, m_channel, ViewCapability::SupportsStratigraphicContext, {});
  }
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
}

std::shared_ptr<IPaleoViewFactory> createStratigraphyCorrViewFactory(StratigraphyCorrViewHooks hooks) {
  return std::make_shared<StratigraphyCorrViewFactory>(std::move(hooks));
}

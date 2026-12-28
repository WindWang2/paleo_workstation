// 层：视图
#include "ui/pages/datagraphview.h"
#include "ui/paleotheme_tokens.h"

#include "services/previewdoc.h"
#include "ui/pages/datagraphpage.h"
#include "workflow/datagraphworkflow.h"

#include <QCoreApplication>
#include <QHBoxLayout>
#include <QToolButton>
#include <QUuid>
#include <QVBoxLayout>

namespace {

using namespace paleo::workspace;

class DataGraphViewFactory final : public IPaleoViewFactory {
public:
  explicit DataGraphViewFactory(DataGraphViewHooks hooks) : m_hooks(std::move(hooks)) {
    m_desc.viewTypeId = QString::fromLatin1(ViewTypeIds::kDataGraph);
    m_desc.displayName = QCoreApplication::translate("BuiltinViewFactories", "资料图谱");
    m_desc.iconName = QStringLiteral("mActionDiagramProperties.svg");
    m_desc.capabilities = ViewCapability::MultiInstance;
    m_desc.bindings = {
        {QString::fromLatin1(DataItemKinds::kCatalogAsset), {}, ViewBindingRole::Secondary, 5},
    };
  }

  const ViewTypeDescriptor &descriptor() const override { return m_desc; }

  paleo::Result<IPaleoView *> createView(const ViewOpenRequest &request,
                                         QWidget *parent) override {
    const QString instanceId =
        QStringLiteral("datagraph:") + QUuid::createUuid().toString(QUuid::WithoutBraces);
    auto *view = new DataGraphView(instanceId, m_hooks, parent);
    view->setLinkageChannel(request.linkageChannel);
    if (request.primaryItem.isValid())
      (void)view->bindPrimary(request.primaryItem);
    return paleo::Result<IPaleoView *>::ok(view);
  }

private:
  ViewTypeDescriptor m_desc;
  DataGraphViewHooks m_hooks;
};

} // namespace

DataGraphView::DataGraphView(const QString &instanceId,
                             DataGraphViewHooks hooks,
                             QWidget *parent)
    : QWidget(parent),
      m_instanceId(instanceId),
      m_hooks(std::move(hooks)) {
  setObjectName(QStringLiteral("dataGraphView.") + m_instanceId);
  setProperty("paleo.viewInstanceId", m_instanceId);
  setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
  setMinimumSize(0, 0);

  auto *lay = new QVBoxLayout(this);
  lay->setContentsMargins(0, 0, 0, 0);
  lay->setSpacing(0);
  m_page = new DataGraphPage(this);
  m_page->setMinimumSize(0, 0);
  if (m_hooks.workflow)
    m_page->setWorkflow(m_hooks.workflow.data());
  if (m_hooks.docService)
    m_page->setDocService(m_hooks.docService.data());
  lay->addWidget(m_page, 1);

  if (m_hooks.onPageCreated)
    m_hooks.onPageCreated(m_page);
  m_statusReadout.primaryMetrics = tr("资料图谱");
}

QString DataGraphView::viewTypeId() const {
  return QString::fromLatin1(ViewTypeIds::kDataGraph);
}

QWidget *DataGraphView::createContextToolWidget(QWidget *parent) {
  if (!m_page)
    return nullptr;
  auto *host = new QWidget(parent);
  host->setObjectName(QStringLiteral("dataGraphContextTools.") + m_instanceId);
  auto *lay = new QHBoxLayout(host);
  lay->setContentsMargins(0, 0, 0, 0);
  lay->setSpacing(PaleoTheme::tokens().spacingXs);
  auto *btn = new QToolButton(host);
  btn->setObjectName(QStringLiteral("dataGraphCtxRefresh"));
  btn->setText(tr("刷新"));
  btn->setToolTip(tr("刷新资料关联与血缘图谱"));
  btn->setAutoRaise(true);
  btn->setFixedHeight(24);
  btn->setFocusPolicy(Qt::TabFocus);
  QPointer<DataGraphPage> page(m_page);
  connect(btn, &QToolButton::clicked, host, [page] {
    if (page) page->refresh();
  });
  lay->addWidget(btn);
  return host;
}

QList<DataItemRef> DataGraphView::boundItems() const {
  return m_primaryItem.isValid() ? QList<DataItemRef>{m_primaryItem} : QList<DataItemRef>{};
}

paleo::VoidResult DataGraphView::bindPrimary(const DataItemRef &item) {
  m_primaryItem = item;
  if (m_page && item.isValid()) {
    if (item.kind == QLatin1String(DataItemKinds::kCatalogAsset))
      m_page->openRelations(item.id, {}, {});
    else if (item.kind == QLatin1String(DataItemKinds::kModelWell))
      m_page->openRelations({}, {}, item.id);
    else
      m_page->refresh();
  }
  emit titleChanged(title());
  return paleo::VoidResult::ok({});
}

QString DataGraphView::title() const {
  return tr("资料图谱");
}

std::shared_ptr<IPaleoViewFactory> createDataGraphViewFactory(DataGraphViewHooks hooks) {
  return std::make_shared<DataGraphViewFactory>(std::move(hooks));
}

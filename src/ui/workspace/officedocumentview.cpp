// 层：视图
#include "ui/workspace/officedocumentview.h"

#include "linkage/viewlinkagehub.h"
#include "services/paleotaskservice.h"
#include "ui/datapreview/officepreviewwidget.h"
#include "ui/workspace/documentpreviewfactory.h"
#include "ui/paleotheme.h"

#include <QCoreApplication>
#include <QLabel>
#include <QUuid>
#include <QVBoxLayout>

namespace {

using namespace paleo::workspace;

class OfficeDocumentViewFactory final : public IPaleoViewFactory {
public:
  explicit OfficeDocumentViewFactory(OfficeDocumentViewHooks hooks)
      : m_hooks(std::move(hooks)) {
    m_desc.viewTypeId = QString::fromLatin1(ViewTypeIds::kOffice);
    m_desc.displayName = QCoreApplication::translate("BuiltinViewFactories", "Office 与文档视图");
    m_desc.iconName = QStringLiteral("mActionFileNew.svg");
    m_desc.capabilities = ViewCapability::Editable | ViewCapability::MultiInstance |
                          ViewCapability::SupportsExport;
    const QString kAsset = QString::fromLatin1(DataItemKinds::kCatalogAsset);
    m_desc.bindings = {
        {QString::fromLatin1(DataItemKinds::kDocument), {}, ViewBindingRole::Primary, 20},
        {kAsset, QStringLiteral("document"), ViewBindingRole::Primary, 20},
        {kAsset, QStringLiteral("outsource_workbook"), ViewBindingRole::Primary, 20},
    };
  }

  const ViewTypeDescriptor &descriptor() const override { return m_desc; }

  paleo::Result<IPaleoView *> createView(const ViewOpenRequest &request,
                                         QWidget *parent) override {
    const QString instanceId =
        QStringLiteral("office:") + QUuid::createUuid().toString(QUuid::WithoutBraces);
    auto *view = new OfficeDocumentView(instanceId, m_hooks, parent);
    view->setLinkageChannel(request.linkageChannel);
    if (request.primaryItem.isValid()) {
      (void)view->bindPrimary(request.primaryItem);
    }
    return paleo::Result<IPaleoView *>::ok(view);
  }

private:
  ViewTypeDescriptor m_desc;
  OfficeDocumentViewHooks m_hooks;
};

} // namespace

OfficeDocumentView::OfficeDocumentView(const QString &instanceId,
                                       OfficeDocumentViewHooks hooks,
                                       QWidget *parent)
    : QWidget(parent),
      m_instanceId(instanceId),
      m_hooks(std::move(hooks)) {
  setObjectName(QStringLiteral("officeDocumentView.") + m_instanceId);
  setProperty("paleo.viewInstanceId", m_instanceId);
  setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
  setMinimumSize(0, 0);

  m_layout = new QVBoxLayout(this);
  m_layout->setContentsMargins(0, 0, 0, 0);
  m_layout->setSpacing(0);

  m_emptyLabel = new QLabel(tr("请从资料树选择文档以预览"), this);
  m_emptyLabel->setObjectName(QStringLiteral("officeDocumentEmptyLabel"));
  m_emptyLabel->setAlignment(Qt::AlignCenter);
  m_emptyLabel->setWordWrap(true);
  PaleoTheme::styleMutedCaption(m_emptyLabel);
  m_layout->addWidget(m_emptyLabel, 1);

  if (m_hooks.linkageHub) {
    m_hooks.linkageHub->registerView(m_instanceId, m_channel, ViewCapability::None, {});
  }
  m_statusReadout.primaryMetrics = tr("未打开文档");
}

OfficeDocumentView::~OfficeDocumentView() {
  if (m_hooks.linkageHub) {
    m_hooks.linkageHub->unregisterView(m_instanceId);
  }
}

QString OfficeDocumentView::viewTypeId() const {
  return QString::fromLatin1(ViewTypeIds::kOffice);
}

QList<DataItemRef> OfficeDocumentView::boundItems() const {
  return m_primaryItem.isValid() ? QList<DataItemRef>{m_primaryItem} : QList<DataItemRef>{};
}

paleo::VoidResult OfficeDocumentView::bindPrimary(const DataItemRef &item) {
  m_primaryItem = item;
  if (!m_hooks.resolveDocument) {
    emit titleChanged(title());
    return paleo::VoidResult::ok({});
  }
  const OfficeDocumentPayload doc = m_hooks.resolveDocument(item);
  m_title = doc.title.trimmed();
  if (!doc.ok || doc.absPath.isEmpty()) {
    showEmptyMessage(doc.error.isEmpty() ? tr("未能定位文档文件") : doc.error);
    emit titleChanged(title());
    return paleo::VoidResult::ok({});
  }
  if (m_preview) {
    m_layout->removeWidget(m_preview);
    m_preview->deleteLater();
    m_preview = nullptr;
  }
  m_emptyLabel->hide();
  // PR-3.3：与 datapreview 页签共用文档预览渲染器工厂入口。
  OfficePreviewRendererRequest rendererReq;
  rendererReq.absPath = doc.absPath;
  rendererReq.expectedSha = doc.sha256;
  rendererReq.taskService = m_hooks.taskService;
  rendererReq.projectDir = doc.projectDir;
  m_preview = createOfficePreviewRenderer(rendererReq, this);
  m_preview->setMinimumSize(0, 0);
  m_layout->addWidget(m_preview, 1);
  m_statusReadout.primaryMetrics = title();
  emit statusReadoutChanged(m_statusReadout);
  emit titleChanged(title());
  return paleo::VoidResult::ok({});
}

QString OfficeDocumentView::title() const {
  return m_title.isEmpty() ? tr("Office 与文档视图") : m_title;
}

void OfficeDocumentView::setLinkageChannel(LinkageChannel channel) {
  m_channel = channel;
  if (m_hooks.linkageHub) {
    m_hooks.linkageHub->setViewChannel(m_instanceId, channel);
  }
}

void OfficeDocumentView::showEmptyMessage(const QString &message) {
  if (m_preview) {
    m_layout->removeWidget(m_preview);
    m_preview->deleteLater();
    m_preview = nullptr;
  }
  m_emptyLabel->setText(message);
  m_emptyLabel->show();
  m_statusReadout.primaryMetrics = message;
  emit statusReadoutChanged(m_statusReadout);
}

std::shared_ptr<IPaleoViewFactory> createOfficeDocumentViewFactory(OfficeDocumentViewHooks hooks) {
  return std::make_shared<OfficeDocumentViewFactory>(std::move(hooks));
}

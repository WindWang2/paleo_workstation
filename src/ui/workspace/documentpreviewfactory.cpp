// 层：视图
#include "ui/workspace/documentpreviewfactory.h"

#include "ui/datapreview/officepreviewwidget.h"
#include "ui/host/viewregistry.h"

namespace paleo::workspace {

bool documentPreviewSupportsOffice(const QString &path) {
  return OfficePreviewWidget::supports(path);
}

OfficePreviewWidget *createOfficePreviewRenderer(const OfficePreviewRendererRequest &request,
                                                QWidget *parent) {
  return new OfficePreviewWidget(request.absPath, request.expectedSha, parent,
                                 request.taskService, request.projectDir);
}

bool isDocumentPreviewViewType(const QString &viewTypeId) {
  return viewTypeId == QLatin1String(ViewTypeIds::kOffice) ||
         viewTypeId == QLatin1String(ViewTypeIds::kTable) ||
         viewTypeId == QLatin1String(ViewTypeIds::kImageGeoref);
}

paleo::Result<IPaleoView *> createDocumentPreviewView(const ViewRegistry &registry,
                                                     const ViewOpenRequest &request,
                                                     QWidget *parent) {
  QString viewTypeId = request.preferredViewTypeId;
  if (viewTypeId.isEmpty()) {
    const auto primary = registry.primaryDescriptorFor(request.primaryItem);
    if (primary) {
      viewTypeId = primary->viewTypeId;
    }
  }
  if (viewTypeId.isEmpty() || !isDocumentPreviewViewType(viewTypeId)) {
    return paleo::Result<IPaleoView *>::error(
        QStringLiteral("view.not_document_preview"),
        QStringLiteral("Not a document preview view type: %1").arg(viewTypeId));
  }
  const auto factory = registry.factory(viewTypeId);
  if (!factory) {
    return paleo::Result<IPaleoView *>::error(
        QStringLiteral("view.factory_missing"),
        QStringLiteral("No document preview factory registered: %1").arg(viewTypeId));
  }
  ViewOpenRequest routed = request;
  routed.preferredViewTypeId = viewTypeId;
  return factory->createView(routed, parent);
}

} // namespace paleo::workspace

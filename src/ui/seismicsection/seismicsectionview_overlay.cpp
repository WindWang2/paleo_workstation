// 层：视图
#include "seismicsectionview.h"

#include "seismicsectioncanvas.h"

namespace seismic {

namespace DataItemKinds = paleo::workspace::DataItemKinds;
using paleo::workspace::DataItemRef;

QList<DataItemRef> SeismicSectionView::boundItems() const {
  QList<DataItemRef> out;
  if (const auto p = primaryItem(); p.isValid()) out.append(p);
  for (const DataItemRef &ov : m_overlayItems) out.append(ov);
  return out;
}

paleo::VoidResult SeismicSectionView::addOverlayItem(const DataItemRef &item) {
  if (!item.isValid()) {
    return paleo::VoidResult::error(QStringLiteral("view.invalid_overlay"), tr("无效的叠加对象"));
  }
  if (!m_overlayItems.contains(item)) {
    m_overlayItems.append(item);
  }
  if (m_canvas) {
    if (item.kind == QLatin1String(DataItemKinds::kModelWell)) {
      m_canvas->setShowWells(true);
      m_canvas->setShowFormationTops(true);
    } else if (item.kind == QLatin1String(DataItemKinds::kCatalogAsset)) {
      m_canvas->setHorizonOverlaysVisible(true);
    }
    m_canvas->update();
  }
  syncFromController();
  return paleo::VoidResult::ok({});
}

bool SeismicSectionView::removeOverlayItem(const DataItemRef &item) {
  return m_overlayItems.removeAll(item) > 0;
}

} // namespace seismic

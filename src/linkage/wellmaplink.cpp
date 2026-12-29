// 层：功能
#include "wellmaplink.h"

#include "qgis/mapselectionlink.h"
#include "selectioncontext.h"

// §31 well–map linkage.
// All QgsVectorLayer / ID->FID index / QSignalBlocker plumbing lives in
// src/qgis/maplinkops.h (paleo::maplink::LayerSelectionLink).

WellMapLink::WellMapLink(QObject *canvas, SelectionContext *ctx, QObject *parent)
  : QObject(parent), m_canvas(canvas), m_ctx(ctx)
{
  paleo::maplink::LayerSelectionLink::Callbacks cb;
  cb.isBroadcasting = [this] { return m_ctx && m_ctx->broadcasting(); };
  cb.layerSelectionChanged = [this](const QStringList &ids) {
    if (!m_ctx)
      return;
    if (ids.isEmpty())
      m_ctx->clear(QStringLiteral("well_map"));
    else
      m_ctx->setSelection(ids, QStringLiteral("well_map"));
  };
  cb.dataReloaded = [this] {
    if (m_ctx)
      onContextSelection(m_ctx->selectedIds(), QStringLiteral("rebind"));
  };
  m_layerLink = std::make_unique<paleo::maplink::LayerSelectionLink>(this, std::move(cb));
  if (m_ctx)
    connect(m_ctx, &SelectionContext::selectionChanged,
            this, &WellMapLink::onContextSelection);
}

WellMapLink::~WellMapLink() = default;

namespace
{
// 只有井域来源才应驱动地图井层选中；地震/标注点等外域选择不得清空井层。
bool isWellSelectionOrigin(const QString &origin)
{
  static const QStringList origins{
      QStringLiteral("well"), QStringLiteral("well_map"), QStringLiteral("wellpanel"),
      QStringLiteral("wellsection"), QStringLiteral("wellcomposite"), QStringLiteral("well_log"),
      QStringLiteral("stratigraphy"), QStringLiteral("datatree"), QStringLiteral("datapreview"),
      QStringLiteral("agent_navigation"), QStringLiteral("rebind"),
      QStringLiteral("evidence_well"), QStringLiteral("crossplot"), QStringLiteral("tree")};
  return origins.contains(origin);
}
} // namespace

void WellMapLink::setWellLayer(QObject *layer, const QString &idField)
{
  m_layerLink->setLayer(layer, idField);
}

void WellMapLink::onContextSelection(const QStringList &ids, const QString &origin)
{
  if (!m_layerLink->layer() || !isWellSelectionOrigin(origin))
    return; // nothing to sync, non-well domain, or our own broadcast coming back around
  m_layerLink->applyBusinessSelection(ids);
}

QObject *WellMapLink::wellLayer() const
{
  return m_layerLink->layer();
}

int WellMapLink::selectedWellFeatureCount() const
{
  return m_layerLink->selectedFeatureCount();
}

// 层：视图
#include "ui/workspace/mapcanvaslinkageadapter.h"

#include "linkage/viewlinkagehub.h"

#include <QScopedValueRollback>
#include <cmath>

using namespace paleo::workspace;

MapCanvasLinkageAdapter::MapCanvasLinkageAdapter(ViewLinkageHub *hub,
                                                 const QString &endpointId,
                                                 LinkageChannel defaultChannel,
                                                 Hooks hooks,
                                                 QObject *parent)
    : QObject(parent),
      m_hub(hub),
      m_endpointId(endpointId),
      m_hooks(std::move(hooks)) {
  if (!m_hub || m_endpointId.isEmpty()) return;
  const QPointer<MapCanvasLinkageAdapter> self(this);
  m_hub->registerView(
      m_endpointId, defaultChannel,
      ViewCapability::SupportsCursorSync | ViewCapability::SupportsViewportSync |
          ViewCapability::SupportsSelectionSync | ViewCapability::SupportsStratigraphicContext,
      [self](const ViewLinkageEvent &ev) {
        if (self) self->handleEvent(ev);
      });
}

MapCanvasLinkageAdapter::~MapCanvasLinkageAdapter() {
  if (m_hub && !m_endpointId.isEmpty()) {
    m_hub->unregisterView(m_endpointId);
  }
}

void MapCanvasLinkageAdapter::handleEvent(const ViewLinkageEvent &event) {
  if (m_applyingRemote || event.originViewId == m_endpointId) return;
  QScopedValueRollback<bool> guard(m_applyingRemote, true);
  switch (event.kind) {
  case LinkageEventKind::LocationFocus:
    if (m_hooks.onHighlightPoint && std::isfinite(event.worldX) && std::isfinite(event.worldY)) {
      m_hooks.onHighlightPoint(event.worldX, event.worldY, event.crsAuthId, true);
    }
    break;
  case LinkageEventKind::SelectionSync:
    if (m_hooks.onSelectWells && ViewLinkageHub::isWellSelectionDomain(event.selectionDomain)) {
      m_hooks.onSelectWells(event.selectedIds);
    }
    break;
  case LinkageEventKind::StratigraphicContext:
    if (m_hooks.onActiveHorizonChanged && !event.activeHorizon.trimmed().isEmpty()) {
      m_hooks.onActiveHorizonChanged(event.activeHorizon.trimmed());
    }
    break;
  case LinkageEventKind::ViewportSync:
    if (m_hooks.onSyncExtent && std::isfinite(event.minX) && std::isfinite(event.maxX) &&
        event.maxX > event.minX && event.maxY > event.minY) {
      m_hooks.onSyncExtent(event.minX, event.minY, event.maxX, event.maxY, event.crsAuthId);
    }
    break;
  case LinkageEventKind::SpatialCursor:
  case LinkageEventKind::DataMutation:
    break;
  }
}

void MapCanvasLinkageAdapter::publishPointFocus(double worldX, double worldY, const QString &crs) {
  if (m_applyingRemote || !m_hub || !std::isfinite(worldX) || !std::isfinite(worldY)) return;
  const LinkageChannel ch = m_hub->viewChannel(m_endpointId);
  if (ch == LinkageChannel::None) return;
  ViewLinkageEvent ev;
  ev.kind = LinkageEventKind::LocationFocus;
  ev.channel = ch;
  ev.originViewId = m_endpointId;
  ev.cursorVisible = true;
  ev.worldX = worldX;
  ev.worldY = worldY;
  ev.crsAuthId = crs;
  m_hub->publish(ev);
}

void MapCanvasLinkageAdapter::publishWellSelection(const QStringList &wellIds) {
  if (m_applyingRemote || !m_hub) return;
  const LinkageChannel ch = m_hub->viewChannel(m_endpointId);
  if (ch == LinkageChannel::None) return;
  ViewLinkageEvent ev;
  ev.kind = LinkageEventKind::SelectionSync;
  ev.channel = ch;
  ev.originViewId = m_endpointId;
  ev.selectionDomain = QStringLiteral("well");
  ev.selectedIds = wellIds;
  m_hub->publish(ev);
}

void MapCanvasLinkageAdapter::publishActiveHorizon(const QString &horizon) {
  if (m_applyingRemote || !m_hub || horizon.trimmed().isEmpty()) return;
  ViewLinkageEvent ev;
  ev.kind = LinkageEventKind::StratigraphicContext;
  ev.channel = m_hub->viewChannel(m_endpointId);
  ev.originViewId = m_endpointId;
  ev.activeHorizon = horizon.trimmed();
  m_hub->publish(ev);
}

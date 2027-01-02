// 层：功能
#include "linkage/viewlinkagehub.h"

#include "linkage/selectioncontext.h"

#include <QDateTime>
#include <QScopedValueRollback>
#include <QScopeGuard>

#include <algorithm>
#include <utility>

namespace paleo::workspace {

namespace {
constexpr const char *kSelectionBridgeOrigin = "shell.selection";
} // namespace

ViewLinkageHub::ViewLinkageHub(QObject *parent) : QObject(parent) {}

bool ViewLinkageHub::registerView(const QString &viewInstanceId,
                                  LinkageChannel channel,
                                  ViewCapabilities capabilities,
                                  EventCallback onEvent) {
  if (viewInstanceId.trimmed().isEmpty()) {
    return false;
  }
  const bool existed = m_endpoints.contains(viewInstanceId);
  const LinkageChannel prev = existed ? m_endpoints.value(viewInstanceId).channel : channel;
  m_endpoints.insert(viewInstanceId, {channel, capabilities, std::move(onEvent)});
  if (existed && prev != channel) {
    emit viewChannelChanged(viewInstanceId, channel);
    QVector<SpatialCompanionFootprint> updated;
    auto fpIt = m_footprints.find(viewInstanceId);
    if (fpIt != m_footprints.end()) {
      for (SpatialCompanionFootprint &fp : fpIt.value()) {
        if (fp.channel != channel) {
          fp.channel = channel;
          updated.append(fp);
        }
      }
    }
    for (const SpatialCompanionFootprint &fp : std::as_const(updated)) {
      emit footprintUpserted(fp);
    }
  }
  return true;
}

bool ViewLinkageHub::unregisterView(const QString &viewInstanceId) {
  const bool removed = m_endpoints.remove(viewInstanceId) > 0;
  clearViewFootprints(viewInstanceId);
  return removed;
}

bool ViewLinkageHub::setViewChannel(const QString &viewInstanceId, LinkageChannel channel) {
  auto it = m_endpoints.find(viewInstanceId);
  if (it == m_endpoints.end()) {
    return false;
  }
  if (it->channel == channel) {
    return true;
  }
  it->channel = channel;
  emit viewChannelChanged(viewInstanceId, channel);
  QVector<SpatialCompanionFootprint> updated;
  auto fpIt = m_footprints.find(viewInstanceId);
  if (fpIt != m_footprints.end()) {
    for (SpatialCompanionFootprint &fp : fpIt.value()) {
      if (fp.channel != channel) {
        fp.channel = channel;
        updated.append(fp);
      }
    }
  }
  for (const SpatialCompanionFootprint &fp : std::as_const(updated)) {
    emit footprintUpserted(fp);
  }
  return true;
}

LinkageChannel ViewLinkageHub::viewChannel(const QString &viewInstanceId) const {
  return m_endpoints.value(viewInstanceId).channel;
}

QStringList ViewLinkageHub::viewsInChannel(LinkageChannel channel) const {
  QStringList ids;
  for (auto it = m_endpoints.constBegin(); it != m_endpoints.constEnd(); ++it) {
    if (it.value().channel == channel) {
      ids.append(it.key());
    }
  }
  std::sort(ids.begin(), ids.end());
  return ids;
}

QStringList ViewLinkageHub::peerViewsInChannel(const QString &viewInstanceId) const {
  const auto it = m_endpoints.constFind(viewInstanceId);
  if (it == m_endpoints.cend() || it.value().channel == LinkageChannel::None) {
    return {};
  }
  QStringList peers = viewsInChannel(it.value().channel);
  peers.removeAll(viewInstanceId);
  return peers;
}

int ViewLinkageHub::publishThrottled(ViewLinkageEvent event, int minIntervalMs) {
  const bool throttleEligible =
      (event.kind == LinkageEventKind::SpatialCursor && event.cursorVisible) ||
      event.kind == LinkageEventKind::ViewportSync;
  const QString key = QStringLiteral("%1|%2").arg(event.originViewId).arg(int(event.kind));
  const qint64 nowMs = QDateTime::currentMSecsSinceEpoch();
  if (throttleEligible && minIntervalMs > 0) {
    const auto prev = m_lastThrottleMs.constFind(key);
    if (prev != m_lastThrottleMs.cend() && (nowMs - prev.value()) < minIntervalMs) {
      return 0;
    }
  }
  m_lastThrottleMs.insert(key, nowMs);
  return publish(std::move(event));
}

int ViewLinkageHub::registeredCount() const {
  return static_cast<int>(m_endpoints.size());
}

bool ViewLinkageHub::isWellSelectionDomain(const QString &domain) {
  const QString d = domain.trimmed().toLower();
  // 井域 origin 的唯一词表：WellMapLink / SeismicMapLink 均复用本函数（AI-01-F01）。
  static const QStringList wellOrigins{
      QStringLiteral("well"), QStringLiteral("well_map"), QStringLiteral("wellpanel"),
      QStringLiteral("wellsection"), QStringLiteral("wellcomposite"), QStringLiteral("well_log"),
      QStringLiteral("stratigraphy"), QStringLiteral("datatree"), QStringLiteral("datapreview"),
      QStringLiteral("tree"), QStringLiteral("crossplot"), QStringLiteral("agent_navigation"),
      QStringLiteral("evidence_well"), QStringLiteral("linkage"), QStringLiteral("rebind")};
  return wellOrigins.contains(d);
}

bool ViewLinkageHub::acceptsEvent(const Endpoint &ep, const ViewLinkageEvent &event) const {
  switch (event.kind) {
  case LinkageEventKind::DataMutation:
    return true;
  case LinkageEventKind::StratigraphicContext:
    return ep.capabilities.testFlag(ViewCapability::SupportsStratigraphicContext);
  case LinkageEventKind::SpatialCursor:
    return ep.channel != LinkageChannel::None && ep.channel == event.channel &&
           ep.capabilities.testFlag(ViewCapability::SupportsCursorSync);
  case LinkageEventKind::ViewportSync:
    return ep.channel != LinkageChannel::None && ep.channel == event.channel &&
           ep.capabilities.testFlag(ViewCapability::SupportsViewportSync);
  case LinkageEventKind::LocationFocus:
    return ep.channel != LinkageChannel::None && ep.channel == event.channel &&
           (ep.capabilities.testFlag(ViewCapability::SupportsCursorSync) ||
            ep.capabilities.testFlag(ViewCapability::SupportsDepthTimeSync));
  case LinkageEventKind::SelectionSync:
    return ep.channel != LinkageChannel::None && ep.channel == event.channel &&
           ep.capabilities.testFlag(ViewCapability::SupportsSelectionSync);
  }
  return false;
}

int ViewLinkageHub::publish(ViewLinkageEvent event) {
  if (event.broadcastDepth >= kMaxBroadcastDepth) {
    return 0;
  }
  const bool globalEvent = event.kind == LinkageEventKind::DataMutation ||
                           event.kind == LinkageEventKind::StratigraphicContext;
  if (!globalEvent && event.channel == LinkageChannel::None) {
    return 0;
  }
  if (!event.originViewId.isEmpty() && m_activeOrigins.contains(event.originViewId)) {
    return 0;
  }

  ViewLinkageEvent outgoing = event;
  outgoing.broadcastDepth = event.broadcastDepth + 1;

  QStringList targets;
  for (auto it = m_endpoints.constBegin(); it != m_endpoints.constEnd(); ++it) {
    if (!event.originViewId.isEmpty() &&
        (it.key() == event.originViewId || m_activeOrigins.contains(it.key()))) {
      continue;
    }
    if (acceptsEvent(it.value(), outgoing)) {
      targets.append(it.key());
    }
  }
  std::sort(targets.begin(), targets.end());

  if (!event.originViewId.isEmpty()) {
    m_activeOrigins.insert(event.originViewId);
  }
  // RAII：回调抛异常或提前返回时也必须移除 origin，避免该视图通道被永久静默。
  const auto originGuard = qScopeGuard([this, &event] {
    if (!event.originViewId.isEmpty()) {
      m_activeOrigins.remove(event.originViewId);
    }
  });

  int delivered = 0;
  for (const QString &id : targets) {
    const auto it = m_endpoints.constFind(id);
    if (it == m_endpoints.cend()) {
      continue;
    }
    // 先复制回调：回调内注销/注册视图可能销毁或搬移 Endpoint 及其 std::function。
    const EventCallback callback = it.value().onEvent;
    if (callback) {
      callback(outgoing);
    }
    ++delivered;
  }

  if (m_selection && !m_bridgingSelection &&
      event.kind == LinkageEventKind::SelectionSync &&
      event.channel == m_bridgeChannel &&
      event.originViewId != QLatin1String(kSelectionBridgeOrigin)) {
    QScopedValueRollback<bool> guard(m_bridgingSelection, true);
    const QString origin = event.selectionDomain.isEmpty() ? event.originViewId : event.selectionDomain;
    m_selection->setSelection(event.selectedIds, origin);
  }

  emit eventBroadcast(outgoing);
  return delivered;
}

bool ViewLinkageHub::publishFootprint(const SpatialCompanionFootprint &footprint) {
  if (!footprint.isValid()) {
    return false;
  }
  SpatialCompanionFootprint stored = footprint;
  stored.viewInstanceId = stored.viewInstanceId.trimmed();
  stored.footprintId = stored.footprintId.trimmed();
  stored.objectKey = stored.objectKey.trimmed();
  if (stored.viewInstanceId.isEmpty()) {
    const QString objKey = stored.resolvedObjectKey();
    if (!objKey.isEmpty()) {
      stored.viewInstanceId = QStringLiteral("object:") + objKey;
    }
  }
  const auto epIt = m_endpoints.constFind(stored.viewInstanceId);
  if (epIt != m_endpoints.cend()) {
    stored.channel = epIt.value().channel;
  }
  QVector<SpatialCompanionFootprint> &list = m_footprints[stored.viewInstanceId];
  bool replaced = false;
  for (SpatialCompanionFootprint &entry : list) {
    if (entry.footprintId == stored.footprintId) {
      entry = stored;
      replaced = true;
      break;
    }
  }
  if (!replaced) {
    list.append(stored);
  }
  emit footprintUpserted(stored);
  return true;
}

bool ViewLinkageHub::removeFootprint(const QString &viewInstanceId, const QString &footprintId) {
  const QString viewId = viewInstanceId.trimmed();
  const QString fpId = footprintId.trimmed();
  auto it = m_footprints.find(viewId);
  if (it == m_footprints.end()) {
    return false;
  }
  auto &list = it.value();
  for (int i = 0; i < list.size(); ++i) {
    if (list.at(i).footprintId == fpId) {
      list.removeAt(i);
      if (list.isEmpty()) {
        m_footprints.erase(it);
      }
      emit footprintRemoved(viewId, fpId);
      return true;
    }
  }
  return false;
}

int ViewLinkageHub::clearViewFootprints(const QString &viewInstanceId) {
  const QString viewId = viewInstanceId.trimmed();
  const QVector<SpatialCompanionFootprint> removed = m_footprints.take(viewId);
  for (const SpatialCompanionFootprint &fp : removed) {
    emit footprintRemoved(viewId, fp.footprintId);
  }
  return static_cast<int>(removed.size());
}

QVector<SpatialCompanionFootprint> ViewLinkageHub::footprintsForChannel(LinkageChannel channel) const {
  if (channel == LinkageChannel::None) {
    return {};
  }
  QVector<SpatialCompanionFootprint> out;
  for (auto it = m_footprints.constBegin(); it != m_footprints.constEnd(); ++it) {
    for (const SpatialCompanionFootprint &fp : it.value()) {
      if (fp.channel == channel) {
        out.append(fp);
      }
    }
  }
  std::sort(out.begin(), out.end(), [](const SpatialCompanionFootprint &a,
                                       const SpatialCompanionFootprint &b) {
    if (a.viewInstanceId != b.viewInstanceId) {
      return a.viewInstanceId < b.viewInstanceId;
    }
    return a.footprintId < b.footprintId;
  });
  return out;
}

QVector<SpatialCompanionFootprint> ViewLinkageHub::allFootprints() const {
  QVector<SpatialCompanionFootprint> out;
  for (auto it = m_footprints.constBegin(); it != m_footprints.constEnd(); ++it) {
    for (const SpatialCompanionFootprint &fp : it.value()) {
      out.append(fp);
    }
  }
  std::sort(out.begin(), out.end(), [](const SpatialCompanionFootprint &a,
                                       const SpatialCompanionFootprint &b) {
    if (a.viewInstanceId != b.viewInstanceId) {
      return a.viewInstanceId < b.viewInstanceId;
    }
    return a.footprintId < b.footprintId;
  });
  return out;
}

void ViewLinkageHub::attachSelectionContext(SelectionContext *selection,
                                            LinkageChannel bridgeChannel) {
  if (m_selection == selection && m_bridgeChannel == bridgeChannel) {
    return;
  }
  if (m_selection) {
    disconnect(m_selection, nullptr, this, nullptr);
  }
  m_selection = selection;
  m_bridgeChannel = bridgeChannel;
  if (!m_selection) {
    return;
  }

  connect(m_selection, &SelectionContext::activeHorizonChanged, this, [this](const QString &horizon) {
    ViewLinkageEvent ev;
    ev.kind = LinkageEventKind::StratigraphicContext;
    ev.originViewId = QString::fromLatin1(kSelectionBridgeOrigin);
    ev.activeHorizon = horizon;
    publish(ev);
  });

  connect(m_selection, &SelectionContext::activeUnitChanged, this,
          [this](const paleo::strat::UnitSelection &unit) {
            ViewLinkageEvent ev;
            ev.kind = LinkageEventKind::StratigraphicContext;
            ev.originViewId = QString::fromLatin1(kSelectionBridgeOrigin);
            ev.unitId = unit.intervalId;
            ev.unitDisplayName = unit.displayName;
            publish(ev);
          });

  connect(m_selection, &SelectionContext::selectionChanged, this,
          [this](const QStringList &ids, const QString &origin) {
            if (m_bridgingSelection) {
              return;
            }
            QScopedValueRollback<bool> guard(m_bridgingSelection, true);
            ViewLinkageEvent ev;
            ev.kind = LinkageEventKind::SelectionSync;
            ev.channel = m_bridgeChannel;
            ev.originViewId = QString::fromLatin1(kSelectionBridgeOrigin);
            ev.selectionDomain = origin;
            ev.spatialDomain = isWellSelectionDomain(origin) ? QStringLiteral("well")
                                                             : QStringLiteral("map");
            ev.selectedIds = ids;
            publish(ev);
          });
}

} // namespace paleo::workspace

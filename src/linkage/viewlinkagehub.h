// 层：功能
#pragma once

#include "domain/paleoexport.h"
#include "domain/workspace/spatialcompanionfootprint.h"
#include "domain/workspace/viewlinkageevent.h"
#include "services/workspace/viewdescriptor.h"

#include <QHash>
#include <QObject>
#include <QPointer>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QVector>

#include <functional>

class SelectionContext;

namespace paleo::workspace {

// Unified multi-view linkage event bus with channel filtering, capability gating,
// domain isolation (well IDs vs seismic IDs), echo suppression, and SelectionContext bridging.
class PALEO_DOMAIN_SERVICES_EXPORT ViewLinkageHub final : public QObject {
  Q_OBJECT
public:
  static constexpr int kMaxBroadcastDepth = 2;
  using EventCallback = std::function<void(const ViewLinkageEvent &)>;

  explicit ViewLinkageHub(QObject *parent = nullptr);
  ~ViewLinkageHub() override = default;

  bool registerView(const QString &viewInstanceId,
                    LinkageChannel channel,
                    ViewCapabilities capabilities,
                    EventCallback onEvent);
  bool unregisterView(const QString &viewInstanceId);
  bool setViewChannel(const QString &viewInstanceId, LinkageChannel channel);

  LinkageChannel viewChannel(const QString &viewInstanceId) const;
  QStringList viewsInChannel(LinkageChannel channel) const;
  QStringList peerViewsInChannel(const QString &viewInstanceId) const;
  int registeredCount() const;

  int publish(ViewLinkageEvent event);
  int publishThrottled(ViewLinkageEvent event, int minIntervalMs = 16);

  bool publishFootprint(const SpatialCompanionFootprint &footprint);
  bool removeFootprint(const QString &viewInstanceId, const QString &footprintId);
  int clearViewFootprints(const QString &viewInstanceId);
  QVector<SpatialCompanionFootprint> footprintsForChannel(LinkageChannel channel) const;
  QVector<SpatialCompanionFootprint> allFootprints() const;

  static bool isWellSelectionDomain(const QString &domain);

  void attachSelectionContext(SelectionContext *selection,
                              LinkageChannel bridgeChannel = LinkageChannel::A);

signals:
  void viewChannelChanged(const QString &viewInstanceId,
                          paleo::workspace::LinkageChannel channel);
  void eventBroadcast(const paleo::workspace::ViewLinkageEvent &event);
  void footprintUpserted(const paleo::workspace::SpatialCompanionFootprint &footprint);
  void footprintRemoved(const QString &viewInstanceId, const QString &footprintId);

private:
  struct Endpoint {
    LinkageChannel channel = LinkageChannel::None;
    ViewCapabilities capabilities = ViewCapability::None;
    EventCallback onEvent;
  };

  bool acceptsEvent(const Endpoint &ep, const ViewLinkageEvent &event) const;

  QHash<QString, Endpoint> m_endpoints;
  QHash<QString, QVector<SpatialCompanionFootprint>> m_footprints;
  QHash<QString, qint64> m_lastThrottleMs;
  QSet<QString> m_activeOrigins;
  QPointer<SelectionContext> m_selection;
  LinkageChannel m_bridgeChannel = LinkageChannel::A;
  bool m_bridgingSelection = false;
};

} // namespace paleo::workspace

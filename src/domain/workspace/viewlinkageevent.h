// 层：数据
#pragma once

#include "domain/paleoexport.h"
#include "domain/workspace/dataitemref.h"

#include <QString>
#include <QStringList>

namespace paleo::workspace {

enum class LinkageChannel : int {
  None = 0,
  A = 1,
  B = 2,
  C = 3,
};

PALEO_CORE_SDK_EXPORT QString linkageChannelId(LinkageChannel ch);
PALEO_CORE_SDK_EXPORT LinkageChannel linkageChannelFromId(const QString &id);

enum class LinkageEventKind {
  SpatialCursor,
  ViewportSync,
  LocationFocus,
  SelectionSync,
  StratigraphicContext,
  DataMutation,
};

enum class DataMutationKind {
  Created,
  Updated,
  VersionAdded,
  Removed,
};

// Pure value payload exchanged across ViewLinkageHub without leaking QgsFeatureId or QWidget*.
struct ViewLinkageEvent {
  LinkageEventKind kind = LinkageEventKind::SpatialCursor;
  LinkageChannel channel = LinkageChannel::None;
  QString originViewId;
  int broadcastDepth = 0;

  // Spatial cursor and viewport fields.
  bool cursorVisible = false;
  double worldX = 0.0;
  double worldY = 0.0;
  double worldZ = 0.0;
  bool hasWorldZ = false;
  QString crsAuthId;
  QString spatialDomain;
  double minX = 0.0;
  double minY = 0.0;
  double maxX = 0.0;
  double maxY = 0.0;
  double scale = 0.0;

  // Location focus fields.
  QString wellId;
  QString sectionId;
  double traceFraction = -1.0;
  double twtMs = 0.0;
  bool hasTwtMs = false;
  double mdMeters = 0.0;
  bool hasMdMeters = false;
  QString markerId;

  // Selection sync fields.
  QString selectionDomain;
  QStringList selectedIds;

  // Stratigraphic context fields.
  QString activeHorizon;
  QString unitId;
  QString unitDisplayName;

  // Data mutation fields.
  DataItemRef mutatedItem;
  DataMutationKind mutationKind = DataMutationKind::Updated;
};

} // namespace paleo::workspace

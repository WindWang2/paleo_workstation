// 层：数据
#pragma once

#include "domain/paleoexport.h"
#include "domain/workspace/viewlinkageevent.h"

#include <QMetaType>
#include <QPointF>
#include <QString>
#include <QVariantMap>
#include <QVector>

namespace paleo::workspace {

enum class CompanionGeometryKind : int {
  Point = 0,
  Polyline = 1,
  Polygon = 2,
};

PALEO_CORE_SDK_EXPORT QString companionGeometryKindName(CompanionGeometryKind kind);

// Pure value feature carried by a spatial companion footprint (no Qgs* / QtWidgets types).
struct CompanionFeature {
  QString featureKey;
  QString label;
  QVector<QPointF> vertices;
  QString role;
  QVariantMap attributes;
};

// Pure value contract describing the spatial geometry a free view contributes
// as a real manageable/snappable companion layer on same-channel 2D maps.
struct SpatialCompanionFootprint {
  QString viewInstanceId;
  QString footprintId;
  QString title;
  QString sourceViewType;
  LinkageChannel channel = LinkageChannel::A;
  CompanionGeometryKind geometryKind = CompanionGeometryKind::Polyline;
  QString crsWktOrAuthId;
  QString strokeColorHex;
  QString fillColorHex;
  double strokeWidthMm = 0.6;
  bool dashed = false;
  bool snappable = true;
  bool visibleByDefault = true;
  QVector<CompanionFeature> features;

  PALEO_CORE_SDK_EXPORT bool isValid() const;
  PALEO_CORE_SDK_EXPORT QString canonicalKey() const;
};

} // namespace paleo::workspace

Q_DECLARE_METATYPE(paleo::workspace::SpatialCompanionFootprint)

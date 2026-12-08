// 层：功能
#pragma once

#include <paleo_stratigraphy/core.h> // #970: sanctioned SDK entry, carries paleo_data types

#include <QString>

#include <limits>
#include <vector>

namespace paleo::stratigraphy_web {

// Persistent crosswell link resolved to display geometry for one well pair.
// Depths are MD in the respective wells; metadata carries the lifecycle and
// routing semantics of stratigraphy-web/crosswell-links/v1 verbatim so the
// view does not need to know the document model.
struct SectionLink {
  double leftMd = 0.0;
  double rightMd = 0.0;
  QString name;          // display identity (link name or endpoint object name)
  QString status;        // review | confirmed
  QString source;        // algorithm | manual
  QString level;         // L3 | L4 | local | horizon
  double controlOffset = 0.0; // manual routing bend, fraction of gap width
  bool dangling = false;
  QString linkId;        // persistent object id (edit back-reference)
  double leftBottomMd = std::numeric_limits<double>::quiet_NaN();
  double rightBottomMd = std::numeric_limits<double>::quiet_NaN();
  int direction = 0;     // cycle polarity (+1/-1/0) for ribbon tint
  double score = 0.0;    // matching similarity score in [0, 1]
  bool conflict = false; // ordered-corridor crossing detected by planRoutes
  QString reviewReason;
};

// Resolve the persistent links spanning (leftWellId, rightWellId) in either
// orientation into display geometry. Endpoint resolution:
//   boundaries → the boundary's current md (dangling links keep their last
//     resolvable depth only when the object still exists; missing objects
//     mark the link dangling and skip the endpoint),
//   cycles     → the cycle's top boundary depth,
//   depth      → the free depth verbatim.
// Ordering: by leftMd ascending; manual links sort before algorithm links at
// equal depth (manual priority in routing and hit-testing). Links whose
// endpoints cannot be resolved at all are dropped; partially resolvable
// dangling links are returned with dangling=true so the view can warn.
std::vector<SectionLink> resolveSectionLinks(
    const data::InterpretationDocument &document,
    long long leftWellId, long long rightWellId);

} // namespace paleo::stratigraphy_web

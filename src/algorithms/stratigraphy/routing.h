// 层：数据
#pragma once

#include <string>
#include <vector>

namespace paleo::stratigraphy_web {

struct RouteRequest {
  std::string id;
  int leftTrack = 0;
  int rightTrack = 0;
  double yLeft = 0.0;
  double yRight = 0.0;
  double exit = 0.0;
  double entry = 0.0;
  int priority = 0;
  double requestedControlOffset = 0.0;
};

struct Route {
  RouteRequest request;
  double appliedControlOffset = 0.0;
};

struct RouteConflict {
  std::string id;
  std::vector<std::string> conflictsWith;
  std::string reason;
};

struct RouteAdjustment {
  std::string id;
  double requested = 0.0;
  double applied = 0.0;
  std::string reason;
};

struct RoutingResult {
  std::vector<Route> routes;
  std::vector<RouteConflict> conflicts;
  std::vector<RouteAdjustment> adjustments;
};

bool routesCross(const Route &left, const Route &right);

// Web correlation_routing.plan: accept noncrossing ties by priority, report
// impossible reversed ties, and bound manual bends without moving endpoints.
RoutingResult planRoutes(const std::vector<RouteRequest> &requests);

} // namespace paleo::stratigraphy_web

// 层：数据
#include "routing.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace paleo::stratigraphy_web {
namespace {

constexpr double kInf = std::numeric_limits<double>::infinity();

double atX(const Route &route, double x) {
  const auto &request = route.request;
  if (x <= request.exit)
    return request.yLeft;
  if (x >= request.entry)
    return request.yRight;
  const double target = (x - request.exit) / (request.entry - request.exit);
  double low = 0.0, high = 1.0;
  for (int i = 0; i < 32; ++i) {
    const double t = .5 * (low + high);
    const double u = 1.0 - t;
    const double bx = 3.0 * u * u * t * .4 + 3.0 * u * t * t * .6 + t * t * t;
    if (bx < target)
      low = t;
    else
      high = t;
  }
  const double t = .5 * (low + high);
  const double blend = t * t * (3.0 - 2.0 * t);
  return (1.0 - blend) * request.yLeft + blend * request.yRight +
         3.0 * t * (1.0 - t) * route.appliedControlOffset;
}

} // namespace

bool routesCross(const Route &left, const Route &right) {
  const auto &a = left.request;
  const auto &b = right.request;
  if (a.leftTrack == b.leftTrack && a.rightTrack == b.rightTrack) {
    const double dl = a.yLeft - b.yLeft;
    const double dr = a.yRight - b.yRight;
    if (dl * dr < -1e-9)
      return true;
    if (left.appliedControlOffset == 0.0 && right.appliedControlOffset == 0.0)
      return false;
  } else if (a.rightTrack <= b.leftTrack || b.rightTrack <= a.leftTrack) {
    return false;
  }
  const double low = std::max(a.exit, b.exit);
  const double high = std::min(a.entry, b.entry);
  if (high <= low)
    return false;
  std::vector<double> breaks{low, high};
  for (double value : {a.exit, a.entry, b.exit, b.entry})
    if (low < value && value < high)
      breaks.push_back(value);
  std::sort(breaks.begin(), breaks.end());
  breaks.erase(std::unique(breaks.begin(), breaks.end()), breaks.end());
  double minimum = kInf;
  double maximum = -kInf;
  for (std::size_t i = 0; i + 1 < breaks.size(); ++i)
    for (int sample = 0; sample <= 128; ++sample) {
      const double x = breaks[i] + (breaks[i + 1] - breaks[i]) * sample / 128.0;
      const double difference = atX(left, x) - atX(right, x);
      minimum = std::min(minimum, difference);
      maximum = std::max(maximum, difference);
    }
  return minimum < -1e-7 && maximum > 1e-7;
}

RoutingResult planRoutes(const std::vector<RouteRequest> &requests) {
  std::vector<Route> ordered;
  for (const auto &request : requests)
    ordered.push_back({request, 0.0});
  std::stable_sort(ordered.begin(), ordered.end(), [](const Route &left, const Route &right) {
    const auto &a = left.request;
    const auto &b = right.request;
    if (a.priority != b.priority)
      return a.priority < b.priority;
    if (a.leftTrack != b.leftTrack)
      return a.leftTrack < b.leftTrack;
    if (a.yLeft != b.yLeft)
      return a.yLeft < b.yLeft;
    if (a.yRight != b.yRight)
      return a.yRight < b.yRight;
    return a.id < b.id;
  });

  RoutingResult result;
  std::vector<Route> accepted;
  for (const auto &route : ordered) {
    std::vector<std::string> blocked;
    for (const auto &other : accepted)
      if (routesCross(route, other))
        blocked.push_back(other.request.id);
    if (blocked.empty()) {
      accepted.push_back(route);
      continue;
    }
    result.conflicts.push_back({route.request.id, std::move(blocked),
        "端点对应顺序冲突，连线留待复核；解释点未移动"});
  }

  for (auto &route : accepted) {
    const double requested = route.request.requestedControlOffset;
    if (requested == 0.0)
      continue;
    double low = -kInf;
    double high = kInf;
    for (const auto &other : accepted) {
      if (&other == &route)
        continue;
      const auto &a = route.request;
      const auto &b = other.request;
      if (a.leftTrack != b.leftTrack || a.rightTrack != b.rightTrack)
        continue;
      const double dl = a.yLeft - b.yLeft;
      const double dr = a.yRight - b.yRight;
      const double bound = std::min(std::abs(dl), std::abs(dr)) * 4.0 / 3.0 * .98;
      if (dl >= 0.0 && dr >= 0.0)
        low = std::max(low, other.appliedControlOffset - bound);
      if (dl <= 0.0 && dr <= 0.0)
        high = std::min(high, other.appliedControlOffset + bound);
    }
    route.appliedControlOffset = std::max(low, std::min(high, requested));
    for (const auto &other : accepted)
      if (&other != &route && routesCross(route, other)) {
        route.appliedControlOffset = 0.0;
        break;
      }
    if (std::abs(route.appliedControlOffset - requested) > 1e-6)
      result.adjustments.push_back({route.request.id, requested, route.appliedControlOffset,
          "外观弯曲受相邻连线顺序约束；保存的解释和端点不变"});
  }
  result.routes = std::move(accepted);
  return result;
}

} // namespace paleo::stratigraphy_web

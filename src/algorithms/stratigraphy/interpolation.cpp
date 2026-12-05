// 层：数据
#include "interpolation.h"
#include "internal.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>

namespace paleo::stratigraphy_web {
namespace {

int sign(double value) {
  if (value > 0.0)
    return 1;
  if (value < 0.0)
    return -1;
  return 0;
}

double endpointSlope(double h0, double h1, double d0, double d1) {
  double slope = ((2.0 * h0 + h1) * d0 - h0 * d1) / (h0 + h1);
  if (sign(slope) != sign(d0))
    slope = 0.0;
  else if (sign(d0) != sign(d1) && std::abs(slope) > 3.0 * std::abs(d0))
    slope = 3.0 * d0;
  return slope;
}

} // namespace

std::vector<double> pchipInterpolate(const std::vector<double> &x,
                                     const std::vector<double> &y,
                                     const std::vector<double> &query) {
  if (x.size() != y.size() || x.size() < 2)
    throw std::invalid_argument("PCHIP requires matching x/y arrays with at least two points");
  for (std::size_t i = 1; i < x.size(); ++i)
    if (!(x[i] > x[i - 1]))
      throw std::invalid_argument("PCHIP x values must be strictly increasing");

  const std::size_t count = x.size();
  std::vector<double> h(count - 1);
  std::vector<double> delta(count - 1);
  for (std::size_t i = 0; i + 1 < count; ++i) {
    h[i] = x[i + 1] - x[i];
    delta[i] = (y[i + 1] - y[i]) / h[i];
  }
  std::vector<double> slope(count, 0.0);
  if (count == 2) {
    slope[0] = slope[1] = delta[0];
  } else {
    slope[0] = endpointSlope(h[0], h[1], delta[0], delta[1]);
    slope[count - 1] = endpointSlope(h[count - 2], h[count - 3],
                                     delta[count - 2], delta[count - 3]);
    for (std::size_t i = 1; i + 1 < count; ++i) {
      if (sign(delta[i - 1]) != sign(delta[i]) || delta[i - 1] == 0.0 ||
          delta[i] == 0.0) {
        slope[i] = 0.0;
        continue;
      }
      const double w1 = 2.0 * h[i] + h[i - 1];
      const double w2 = h[i] + 2.0 * h[i - 1];
      slope[i] = (w1 + w2) / (w1 / delta[i - 1] + w2 / delta[i]);
    }
  }

  std::vector<double> result(query.size(), std::numeric_limits<double>::quiet_NaN());
  for (std::size_t i = 0; i < query.size(); ++i) {
    const double value = query[i];
    if (!detail::finite(value) || value < x.front() || value > x.back())
      continue;
    auto upper = std::lower_bound(x.begin(), x.end(), value);
    std::size_t right = static_cast<std::size_t>(upper - x.begin());
    right = std::min(right, count - 1);
    const std::size_t left = right == 0 ? 0 : right - 1;
    const double width = h[left];
    const double t = (value - x[left]) / width;
    const double t2 = t * t;
    const double t3 = t2 * t;
    const double h00 = 2.0 * t3 - 3.0 * t2 + 1.0;
    const double h10 = t3 - 2.0 * t2 + t;
    const double h01 = -2.0 * t3 + 3.0 * t2;
    const double h11 = t3 - t2;
    result[i] = h00 * y[left] + h10 * width * slope[left] +
                h01 * y[right] + h11 * width * slope[right];
  }
  return result;
}

} // namespace paleo::stratigraphy_web

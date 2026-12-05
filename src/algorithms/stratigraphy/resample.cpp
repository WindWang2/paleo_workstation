// 层：数据
#include "resample.h"
#include "internal.h"

#include <algorithm>
#include <limits>
#include <stdexcept>

namespace paleo::stratigraphy_web {

std::vector<double> sampleOnGrid(const std::vector<double> &depth,
                                 const std::vector<double> &values,
                                 const std::vector<double> &grid,
                                 double maxGap) {
  if (depth.size() != values.size())
    throw std::invalid_argument("depth and values size mismatch");
  if (!(maxGap > 0.0) || !std::isfinite(maxGap))
    throw std::invalid_argument("maxGap must be positive and finite");

  std::vector<double> z;
  std::vector<double> v;
  z.reserve(depth.size());
  v.reserve(values.size());
  for (std::size_t i = 0; i < depth.size(); ++i) {
    if (detail::finite(depth[i]) && detail::finite(values[i])) {
      z.push_back(depth[i]);
      v.push_back(values[i]);
    }
  }

  std::vector<double> result(grid.size(), std::numeric_limits<double>::quiet_NaN());
  if (z.size() < 8)
    return result;

  for (std::size_t i = 0; i < grid.size(); ++i) {
    const double query = grid[i];
    if (!detail::finite(query) || query < z.front() || query > z.back())
      continue;
    auto right = std::lower_bound(z.begin(), z.end(), query);
    std::size_t rightIndex = static_cast<std::size_t>(right - z.begin());
    const std::size_t leftIndex = rightIndex == 0 ? 0 : rightIndex - 1;
    rightIndex = std::min(rightIndex, z.size() - 1);
    if (z[rightIndex] - z[leftIndex] > maxGap)
      continue;
    if (std::abs(z[rightIndex] - query) <= 1e-12) {
      result[i] = v[rightIndex];
      continue;
    }
    const double fraction = (query - z[leftIndex]) / (z[rightIndex] - z[leftIndex]);
    result[i] = v[leftIndex] * (1.0 - fraction) + v[rightIndex] * fraction;
  }
  return result;
}

std::vector<double> robustZScore(const std::vector<double> &values) {
  const auto finite = detail::finiteValues(values);
  std::vector<double> result(values.size(), std::numeric_limits<double>::quiet_NaN());
  if (finite.size() < 3)
    return result;

  const double center = detail::median(finite);
  std::vector<double> deviations;
  deviations.reserve(finite.size());
  for (double value : finite)
    deviations.push_back(std::abs(value - center));
  double scale = 1.4826 * detail::median(deviations);
  if (scale < 1e-5)
    scale = std::max(detail::populationStd(finite), 1e-5);
  scale = std::max(scale, 1e-8);
  for (std::size_t i = 0; i < values.size(); ++i)
    if (detail::finite(values[i]))
      result[i] = detail::clamp((values[i] - center) / scale, -6.0, 6.0);
  return result;
}

} // namespace paleo::stratigraphy_web

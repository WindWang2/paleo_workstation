// 层：数据
#include "normalize.h"

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace paleo::stratigraphy_web {

bool isVendorSentinel(double value) {
  static constexpr double sentinels[] = {-999.0, -999.25, -9999.0, -99999.0};
  for (double sentinel : sentinels)
    if (std::abs(value - sentinel) < 1e-6)
      return true;
  return false;
}

int roundHalfEvenIndex(double value) {
  return static_cast<int>(std::nearbyint(value));
}

NormalizedCurve normalizeLogCurve(const std::vector<double> &depth,
                                  const std::vector<double> &values,
                                  double validLower, double validUpper,
                                  int maxPoints) {
  if (depth.size() != values.size())
    throw std::invalid_argument("depth and values length mismatch");
  if (maxPoints <= 1)
    throw std::invalid_argument("maxPoints must be greater than one");
  std::vector<std::pair<double, double>> samples;
  samples.reserve(depth.size());
  for (std::size_t i = 0; i < depth.size(); ++i) {
    const double d = depth[i];
    const double v = values[i];
    if (!std::isfinite(d) || !std::isfinite(v) || d < 0.0)
      continue;
    if (isVendorSentinel(d) || isVendorSentinel(v))
      continue;
    if (!(v > validLower && v <= validUpper))
      continue;
    samples.emplace_back(d, v);
  }
  std::stable_sort(samples.begin(), samples.end(),
      [](const auto &left, const auto &right) { return left.first < right.first; });
  std::vector<std::pair<double, double>> deduplicated;
  deduplicated.reserve(samples.size());
  for (const auto &sample : samples) {
    if (!deduplicated.empty() && std::abs(sample.first - deduplicated.back().first) < 1e-8)
      deduplicated.back() = sample;
    else
      deduplicated.push_back(sample);
  }
  if (deduplicated.size() < 2) {
    NormalizedCurve result;
    result.originalSampleCount = static_cast<int>(deduplicated.size());
    return result;
  }

  NormalizedCurve result;
  result.originalSampleCount = static_cast<int>(deduplicated.size());
  const int count = static_cast<int>(deduplicated.size());
  if (count <= maxPoints) {
    for (const auto &sample : deduplicated) {
      result.depth.push_back(sample.first);
      result.values.push_back(sample.second);
    }
    return result;
  }
  const double step = static_cast<double>(count - 1) / static_cast<double>(maxPoints - 1);
  std::vector<int> indices;
  indices.reserve(static_cast<std::size_t>(maxPoints));
  for (int i = 0; i < maxPoints; ++i) {
    const int index = roundHalfEvenIndex(i * step);
    if (indices.empty() || indices.back() != index)
      indices.push_back(index);
  }
  for (int index : indices) {
    result.depth.push_back(deduplicated[static_cast<std::size_t>(index)].first);
    result.values.push_back(deduplicated[static_cast<std::size_t>(index)].second);
  }
  return result;
}

} // namespace paleo::stratigraphy_web

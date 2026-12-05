// 层：数据
#pragma once

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <limits>
#include <vector>

namespace paleo::stratigraphy_web::detail {

inline bool finite(double value) { return std::isfinite(value); }

inline double clamp(double value, double low, double high) {
  return std::max(low, std::min(high, value));
}

inline double median(const std::vector<double> &values) {
  if (values.empty())
    return std::numeric_limits<double>::quiet_NaN();
  auto sorted = values;
  std::sort(sorted.begin(), sorted.end());
  const std::size_t middle = sorted.size() / 2;
  if (sorted.size() % 2)
    return sorted[middle];
  return 0.5 * (sorted[middle - 1] + sorted[middle]);
}

inline double mean(const std::vector<double> &values) {
  if (values.empty())
    return std::numeric_limits<double>::quiet_NaN();
  double sum = 0.0;
  for (double value : values)
    sum += value;
  return sum / static_cast<double>(values.size());
}

inline double populationStd(const std::vector<double> &values) {
  if (values.empty())
    return std::numeric_limits<double>::quiet_NaN();
  const double center = mean(values);
  double sum = 0.0;
  for (double value : values)
    sum += (value - center) * (value - center);
  return std::sqrt(sum / static_cast<double>(values.size()));
}

inline double quantile(std::vector<double> values, double fraction) {
  if (values.empty())
    return std::numeric_limits<double>::quiet_NaN();
  std::sort(values.begin(), values.end());
  const double position = clamp(fraction, 0.0, 1.0) *
                          static_cast<double>(values.size() - 1);
  const std::size_t lower = static_cast<std::size_t>(std::floor(position));
  const std::size_t upper = static_cast<std::size_t>(std::ceil(position));
  if (lower == upper)
    return values[lower];
  const double weight = position - static_cast<double>(lower);
  return values[lower] * (1.0 - weight) + values[upper] * weight;
}

inline std::vector<double> finiteValues(const std::vector<double> &values) {
  std::vector<double> result;
  result.reserve(values.size());
  for (double value : values)
    if (finite(value))
      result.push_back(value);
  return result;
}

} // namespace paleo::stratigraphy_web::detail

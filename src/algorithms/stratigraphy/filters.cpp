// 层：数据
#include "filters.h"
#include "internal.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>
#include <utility>

namespace paleo::stratigraphy_web {

std::vector<double> gaussianSmoothSegmented(const std::vector<double> &values,
                                            double sigma) {
  if (!std::isfinite(sigma) || sigma <= 0.0)
    throw std::invalid_argument("sigma must be positive and finite");
  sigma = std::max(0.5, sigma);
  const int radius = static_cast<int>(4.0 * sigma + 0.5);
  std::vector<double> weights(static_cast<std::size_t>(2 * radius + 1));
  double total = 0.0;
  for (int offset = -radius; offset <= radius; ++offset) {
    const double weight = std::exp(-0.5 * std::pow(offset / sigma, 2));
    weights[static_cast<std::size_t>(offset + radius)] = weight;
    total += weight;
  }
  for (double &weight : weights)
    weight /= total;

  std::vector<double> result(values.size(), std::numeric_limits<double>::quiet_NaN());
  std::size_t begin = 0;
  while (begin < values.size()) {
    while (begin < values.size() && !detail::finite(values[begin]))
      ++begin;
    if (begin == values.size())
      break;
    std::size_t end = begin + 1;
    while (end < values.size() && detail::finite(values[end]))
      ++end;
    for (std::size_t i = begin; i < end; ++i) {
      double sum = 0.0;
      for (int offset = -radius; offset <= radius; ++offset) {
        const long long requested = static_cast<long long>(i) + offset;
        const std::size_t index = static_cast<std::size_t>(std::clamp<long long>(
            requested, static_cast<long long>(begin), static_cast<long long>(end - 1)));
        sum += values[index] * weights[static_cast<std::size_t>(offset + radius)];
      }
      result[i] = sum;
    }
    begin = end;
  }
  return result;
}

namespace {

struct Candidate {
  int index = -1;
  double height = 0.0;
  double prominence = 0.0;
};

double peakProminence(const std::vector<double> &values, int peak) {
  const double height = values[static_cast<std::size_t>(peak)];
  double leftMinimum = values.front();
  for (int i = peak - 1; i >= 0; --i) {
    const double value = values[static_cast<std::size_t>(i)];
    if (value > height)
      break;
    leftMinimum = std::min(leftMinimum, value);
  }
  double rightMinimum = values.back();
  for (int i = peak + 1; i < static_cast<int>(values.size()); ++i) {
    const double value = values[static_cast<std::size_t>(i)];
    if (value > height)
      break;
    rightMinimum = std::min(rightMinimum, value);
  }
  return height - std::max(leftMinimum, rightMinimum);
}

} // namespace

std::vector<Peak> findPeaks(const std::vector<double> &input, int distance,
                            double prominence) {
  if (distance < 1)
    throw std::invalid_argument("distance must be at least one");
  if (!std::isfinite(prominence) || prominence < 0.0)
    throw std::invalid_argument("prominence must be nonnegative and finite");
  if (input.size() < 3)
    return {};

  std::vector<double> values = input;
  for (double &value : values)
    if (!detail::finite(value))
      value = -std::numeric_limits<double>::infinity();

  std::vector<Candidate> candidates;
  for (int i = 1; i + 1 < static_cast<int>(values.size()); ++i) {
    if (!(values[static_cast<std::size_t>(i)] > values[static_cast<std::size_t>(i - 1)]))
      continue;
    int end = i;
    while (end + 1 < static_cast<int>(values.size()) &&
           values[static_cast<std::size_t>(end + 1)] == values[static_cast<std::size_t>(i)])
      ++end;
    if (end + 1 >= static_cast<int>(values.size()) ||
        values[static_cast<std::size_t>(end)] < values[static_cast<std::size_t>(end + 1)])
      continue;
    const int index = i + (end - i) / 2;
    candidates.push_back({index, values[static_cast<std::size_t>(index)], 0.0});
  }

  std::stable_sort(candidates.begin(), candidates.end(), [](const Candidate &left,
                                                            const Candidate &right) {
    if (left.height != right.height)
      return left.height > right.height;
    return left.index < right.index;
  });
  std::vector<Candidate> kept;
  for (const auto &candidate : candidates) {
    const bool separated = std::all_of(kept.begin(), kept.end(), [&](const Candidate &other) {
      return std::abs(candidate.index - other.index) >= distance;
    });
    if (!separated)
      continue;
    Candidate accepted = candidate;
    accepted.prominence = peakProminence(values, candidate.index);
    if (accepted.prominence + 1e-15 >= prominence)
      kept.push_back(accepted);
  }
  std::sort(kept.begin(), kept.end(), [](const Candidate &left, const Candidate &right) {
    return left.index < right.index;
  });

  std::vector<Peak> result;
  result.reserve(kept.size());
  for (const auto &candidate : kept)
    result.push_back({candidate.index, candidate.prominence});
  return result;
}

std::vector<double> percentileFilterSegmented(const std::vector<double> &values,
                                              int radius, double percentile) {
  if (radius < 0)
    throw std::invalid_argument("radius must be nonnegative");
  if (percentile < 0.0 || percentile > 100.0 || !std::isfinite(percentile))
    throw std::invalid_argument("percentile must be in [0, 100]");
  std::vector<double> result(values.size(), std::numeric_limits<double>::quiet_NaN());
  std::size_t begin = 0;
  while (begin < values.size()) {
    while (begin < values.size() && !detail::finite(values[begin]))
      ++begin;
    if (begin == values.size())
      break;
    std::size_t end = begin + 1;
    while (end < values.size() && detail::finite(values[end]))
      ++end;
    for (std::size_t i = begin; i < end; ++i) {
      const std::size_t low = i - std::min<std::size_t>(radius, i - begin);
      const std::size_t high = std::min(end - 1, i + static_cast<std::size_t>(radius));
      std::vector<double> window;
      window.reserve(high - low + 1);
      for (std::size_t j = low; j <= high; ++j)
        window.push_back(values[j]);
      result[i] = detail::quantile(window, percentile / 100.0);
    }
    begin = end;
  }
  return result;
}

} // namespace paleo::stratigraphy_web

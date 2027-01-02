// 层：数据
#include "crosswell.h"
#include "dtw.h"
#include "internal.h"
#include "resample.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <map>
#include <numeric>
#include <stdexcept>

namespace paleo::stratigraphy_web {

FeatureBank::FeatureBank(const CurveSeries &curve, double stepM, double maximumGapM) {
  if (curve.depth.empty() || !detail::finite(stepM) || !(stepM > 0.0) ||
      !detail::finite(maximumGapM) || !(maximumGapM > 0.0))
    throw std::invalid_argument("invalid FeatureBank input");
  const auto found = curve.channels.find("GR");
  if (found == curve.channels.end() || found->second.size() != curve.depth.size())
    throw std::invalid_argument("FeatureBank requires GR");
  std::vector<double> z;
  std::vector<double> v;
  for (std::size_t i = 0; i < curve.depth.size(); ++i)
    if (detail::finite(curve.depth[i]) && detail::finite(found->second[i])) {
      if (!z.empty() && curve.depth[i] < z.back())
        throw std::invalid_argument("FeatureBank depth must be non-decreasing");
      z.push_back(curve.depth[i]);
      v.push_back(found->second[i]);
    }
  if (z.size() < 8)
    throw std::invalid_argument("insufficient finite GR");
  const double startDepth = z.front();
  const double endDepth = z.back();
  // 异常大跨度（单位错误/损坏数据）会按 stepM 物化数十亿点：构造前按点数上限拒绝。
  constexpr double kMaxDepthGridPoints = 1.0e6;
  const double depthSpan = endDepth - startDepth;
  if (!detail::finite(depthSpan) || depthSpan < 0.0 ||
      depthSpan > (kMaxDepthGridPoints - 2.0) * stepM)
    throw std::invalid_argument("FeatureBank depth span exceeds grid budget");
  for (double queryDepth = startDepth; queryDepth <= endDepth; ) {
    this->depth.push_back(queryDepth);
    const double nextDepth = queryDepth + stepM;
    if (!(nextDepth > queryDepth))
      break;
    queryDepth = nextDepth;
  }
  if (this->depth.empty() || this->depth.back() < endDepth)
    this->depth.push_back(endDepth);
  std::vector<double> raw(this->depth.size(), std::numeric_limits<double>::quiet_NaN());
  for (std::size_t i = 0; i < this->depth.size(); ++i) {
    const double query = this->depth[i];
    const auto upper = std::lower_bound(z.begin(), z.end(), query);
    const std::size_t right = static_cast<std::size_t>(upper - z.begin());
    const std::size_t clippedRight = std::min(right, z.size() - 1);
    if (std::abs(z[clippedRight] - query) <= 1e-12) {
      raw[i] = v[clippedRight];
      continue;
    }
    if (right == 0 || right >= z.size())
      continue;
    const std::size_t left = right - 1;
    const double span = z[right] - z[left];
    if (span > maximumGapM)
      continue;
    if (!(span > 0.0)) {
      raw[i] = v[clippedRight];
      continue;
    }
    const double fraction = (query - z[left]) / span;
    raw[i] = v[left] * (1.0 - fraction) + v[right] * fraction;
  }
  std::size_t validCount = 0;
  for (double value : raw)
    if (detail::finite(value))
      ++validCount;
  if (validCount < 8)
    throw std::invalid_argument("insufficient finite GR after gap masking");
  std::vector<double> validDepth;
  std::vector<double> validValues;
  for (std::size_t i = 0; i < raw.size(); ++i)
    if (detail::finite(raw[i])) {
      validDepth.push_back(this->depth[i]);
      validValues.push_back(raw[i]);
    }
  std::vector<double> filled(raw.size(), 0.0);
  for (std::size_t i = 0; i < raw.size(); ++i) {
    const auto upper = std::lower_bound(validDepth.begin(), validDepth.end(), this->depth[i]);
    const std::size_t right = static_cast<std::size_t>(upper - validDepth.begin());
    if (right < validDepth.size() && std::abs(validDepth[right] - this->depth[i]) <= 1e-12) {
      filled[i] = validValues[right];
    } else if (right > 0 && right < validDepth.size()) {
      const double fraction = (this->depth[i] - validDepth[right - 1]) /
                              (validDepth[right] - validDepth[right - 1]);
      filled[i] = validValues[right - 1] * (1.0 - fraction) + validValues[right] * fraction;
    }
  }
  normalizedGr = robustZScore(filled);
  for (std::size_t i = 0; i < raw.size(); ++i)
    if (!detail::finite(raw[i]))
      normalizedGr[i] = std::numeric_limits<double>::quiet_NaN();
}

std::vector<double> FeatureBank::interval(double top, double bottom, int points) const {
  std::vector<double> result(static_cast<std::size_t>(points),
                             std::numeric_limits<double>::quiet_NaN());
  for (int i = 0; i < points; ++i) {
    const double fraction = points <= 1 ? 0.0 : static_cast<double>(i) /
                                                  static_cast<double>(points - 1);
    const double query = top + (bottom - top) * fraction;
    if (query < depth.front() || query > depth.back())
      continue;
    const auto upper = std::lower_bound(depth.begin(), depth.end(), query);
    const std::size_t right = static_cast<std::size_t>(upper - depth.begin());
    if (right < depth.size() && std::abs(depth[right] - query) <= 1e-12) {
      result[static_cast<std::size_t>(i)] = normalizedGr[right];
    } else if (right > 0 && right < depth.size()) {
      const double local = (query - depth[right - 1]) / (depth[right] - depth[right - 1]);
      result[static_cast<std::size_t>(i)] = normalizedGr[right - 1] * (1.0 - local) +
                                           normalizedGr[right] * local;
    }
  }
  return result;
}

double intervalSimilarity(const std::vector<double> &left,
                          const std::vector<double> &right) {
  if (left.size() != right.size())
    return 0.0;
  std::vector<double> a;
  std::vector<double> b;
  for (std::size_t i = 0; i < left.size(); ++i)
    if (detail::finite(left[i]) && detail::finite(right[i])) {
      a.push_back(left[i]);
      b.push_back(right[i]);
    }
  if (a.size() < std::max<std::size_t>(5, left.size() / 2))
    return 0.0;
  const double meanA = detail::mean(a);
  const double meanB = detail::mean(b);
  double dot = 0.0, normA = 0.0, normB = 0.0;
  for (std::size_t i = 0; i < a.size(); ++i) {
    const double x = a[i] - meanA;
    const double y = b[i] - meanB;
    dot += x * y;
    normA += x * x;
    normB += y * y;
  }
  const double norm = std::sqrt(normA * normB);
  if (norm < 1e-9)
    return 0.0;
  return detail::clamp((dot / norm + 1.0) / 2.0, 0.0, 1.0);
}

CrosswellAlignment orderedIntervalMatches(const std::vector<CrosswellInterval> &left,
                                          const std::vector<CrosswellInterval> &right,
                                          const FeatureBank &leftBank,
                                          const FeatureBank &rightBank,
                                          double minimumScore) {
  const std::size_t n = left.size();
  const std::size_t m = right.size();
  if (n == 0 || m == 0)
    return {{}, std::vector<int>(n), std::vector<int>(m)};
  std::vector<std::vector<double>> scores(n, std::vector<double>(m,
      -std::numeric_limits<double>::infinity()));
  for (std::size_t i = 0; i < n; ++i)
    for (std::size_t j = 0; j < m; ++j) {
      if (left[i].bottomIsObservedLimit || right[j].bottomIsObservedLimit)
        continue;
      const double shape = intervalSimilarity(
          leftBank.interval(left[i].topMd, left[i].bottomMd),
          rightBank.interval(right[j].topMd, right[j].bottomMd));
      const double relative = std::exp(-3.0 * std::abs(
          (static_cast<double>(i) + .5) / static_cast<double>(n) -
          (static_cast<double>(j) + .5) / static_cast<double>(m)));
      scores[i][j] = .85 * shape + .15 * relative;
    }
  const auto alignment = needlemanWunsch(scores, .08, minimumScore, -.5);
  CrosswellAlignment result;
  result.matches.reserve(alignment.matches.size());
  for (const auto &match : alignment.matches)
    result.matches.push_back({match.left, match.right, match.score});
  result.skippedLeft = alignment.skippedLeft;
  result.skippedRight = alignment.skippedRight;
  return result;
}

std::vector<SpatialPair> spatialPairs(const std::vector<SpatialWell> &wells) {
  std::vector<std::pair<double, std::pair<std::string, std::string>>> pairs;
  for (std::size_t i = 0; i < wells.size(); ++i)
    for (std::size_t j = i + 1; j < wells.size(); ++j) {
      const double distance = std::hypot(wells[i].x - wells[j].x, wells[i].y - wells[j].y);
      const auto names = std::minmax(wells[i].id, wells[j].id);
      pairs.push_back({distance, {names.first, names.second}});
    }
  std::sort(pairs.begin(), pairs.end(), [](const auto &left, const auto &right) {
    if (left.first != right.first)
      return left.first < right.first;
    return left.second < right.second;
  });
  std::map<std::string, std::string> parent;
  for (const auto &well : wells)
    parent[well.id] = well.id;
  const auto root = [&](std::string value) {
    while (parent[value] != value) {
      parent[value] = parent[parent[value]];
      value = parent[value];
    }
    return value;
  };
  std::vector<SpatialPair> result;
  for (const auto &[distance, names] : pairs) {
    const auto a = root(names.first);
    const auto b = root(names.second);
    if (a == b)
      continue;
    parent[b] = a;
    result.push_back({names.first, names.second, distance});
  }
  return result;
}

} // namespace paleo::stratigraphy_web

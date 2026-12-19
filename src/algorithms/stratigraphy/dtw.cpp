// 层：数据
#include "dtw.h"
#include "internal.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>

namespace paleo::stratigraphy_web {
namespace {

std::vector<double> fillAndStandardize(const std::vector<double> &input) {
  std::vector<double> values = input;
  std::vector<std::size_t> valid;
  for (std::size_t i = 0; i < values.size(); ++i)
    if (detail::finite(values[i]))
      valid.push_back(i);
  if (valid.empty()) {
    std::fill(values.begin(), values.end(), 0.0);
  } else if (valid.size() == 1) {
    std::fill(values.begin(), values.end(), values[valid.front()]);
  } else {
    std::size_t segment = 0;
    for (std::size_t i = 0; i < values.size(); ++i) {
      if (detail::finite(values[i]))
        continue;
      // #1374：两端空样钉在端点上（与 sequence_features 的 fillByIndex 同口径）——
      // 否则末有效样之后 valid[segment + 1] 越界读，越界值进稳健缩放与带状 DTW。
      if (i <= valid.front()) {
        values[i] = values[valid.front()];
        continue;
      }
      if (i >= valid.back()) {
        values[i] = values[valid.back()];
        continue;
      }
      while (segment + 1 < valid.size() && valid[segment + 1] < i)
        ++segment;
      const std::size_t left = valid[segment];
      const std::size_t right = valid[segment + 1];
      const double fraction = (static_cast<double>(i) - static_cast<double>(left)) /
                              (static_cast<double>(right) - static_cast<double>(left));
      values[i] = values[left] * (1.0 - fraction) + values[right] * fraction;
    }
  }

  const double center = detail::median(values);
  std::vector<double> deviations;
  deviations.reserve(values.size());
  for (double value : values)
    deviations.push_back(std::abs(value - center));
  double scale = 1.4826 * detail::median(deviations);
  if (scale <= 1e-8)
    scale = detail::populationStd(values);
  if (scale <= 1e-8)
    scale = 1.0;
  for (double &value : values)
    value = detail::clamp((value - center) / scale, -4.0, 4.0);
  const double average = detail::mean(values);
  double norm = 0.0;
  for (double &value : values) {
    value -= average;
    norm += value * value;
  }
  norm = std::sqrt(norm);
  if (norm > 1e-10)
    for (double &value : values)
      value /= norm;
  else
    std::fill(values.begin(), values.end(), 0.0);
  return values;
}

} // namespace

double dtwSimilarity(const std::vector<double> &left,
                     const std::vector<double> &right, double bandFraction) {
  if (left.empty() || right.empty())
    return std::numeric_limits<double>::quiet_NaN();
  if (bandFraction < 0.0 || !std::isfinite(bandFraction))
    throw std::invalid_argument("bandFraction must be nonnegative and finite");
  auto a = fillAndStandardize(left);
  auto b = fillAndStandardize(right);
  const double aScale = std::sqrt(static_cast<double>(a.size()));
  const double bScale = std::sqrt(static_cast<double>(b.size()));
  for (double &value : a)
    value *= aScale;
  for (double &value : b)
    value *= bScale;

  const int n = static_cast<int>(a.size());
  const int m = static_cast<int>(b.size());
  const int band = std::max(std::abs(n - m),
                            static_cast<int>(std::ceil(std::max(n, m) * bandFraction)));
  std::vector<double> previous(static_cast<std::size_t>(m + 1),
                               std::numeric_limits<double>::infinity());
  previous[0] = 0.0;
  for (int i = 1; i <= n; ++i) {
    std::vector<double> current(static_cast<std::size_t>(m + 1),
                                std::numeric_limits<double>::infinity());
    const int start = std::max(1, i - band);
    const int stop = std::min(m, i + band);
    for (int j = start; j <= stop; ++j) {
      const double cost = std::abs(a[static_cast<std::size_t>(i - 1)] -
                                   b[static_cast<std::size_t>(j - 1)]);
      current[static_cast<std::size_t>(j)] =
          cost + std::min({current[static_cast<std::size_t>(j - 1)],
                           previous[static_cast<std::size_t>(j)],
                           previous[static_cast<std::size_t>(j - 1)]});
    }
    previous = std::move(current);
  }
  const double normalized = previous[static_cast<std::size_t>(m)] /
                            static_cast<double>(std::max(n, m));
  return std::exp(-std::max(0.0, normalized));
}

AlignmentResult needlemanWunsch(const std::vector<std::vector<double>> &scores,
                                double skipPenalty, double minimumScore,
                                double matchOffset) {
  if (scores.empty())
    return {};
  const std::size_t columns = scores.front().size();
  for (const auto &row : scores)
    if (row.size() != columns)
      throw std::invalid_argument("score matrix must be rectangular");
  if (skipPenalty < 0.0 || !std::isfinite(skipPenalty))
    throw std::invalid_argument("skipPenalty must be nonnegative and finite");
  if (!std::isfinite(minimumScore) || !std::isfinite(matchOffset))
    throw std::invalid_argument("score thresholds must be finite");

  const int n = static_cast<int>(scores.size());
  const int m = static_cast<int>(columns);
  if (n == 0 || m == 0)
    return {};

  const double negative = -std::numeric_limits<double>::infinity();
  std::vector<std::vector<double>> dp(static_cast<std::size_t>(n + 1),
                                      std::vector<double>(static_cast<std::size_t>(m + 1), negative));
  std::vector<std::vector<int>> moves(static_cast<std::size_t>(n + 1),
                                      std::vector<int>(static_cast<std::size_t>(m + 1), 0));
  dp[0][0] = 0.0;
  for (int i = 0; i <= n; ++i) {
    for (int j = 0; j <= m; ++j) {
      if (i == 0 && j == 0)
        continue;
      double best = negative;
      int move = 0;
      const auto consider = [&](double value, int candidate) {
        if (value > best || (value == best && candidate > move)) {
          best = value;
          move = candidate;
        }
      };
      if (i > 0)
        consider(dp[static_cast<std::size_t>(i - 1)][static_cast<std::size_t>(j)] - skipPenalty, 1);
      if (j > 0)
        consider(dp[static_cast<std::size_t>(i)][static_cast<std::size_t>(j - 1)] - skipPenalty, 2);
      if (i > 0 && j > 0 &&
          scores[static_cast<std::size_t>(i - 1)][static_cast<std::size_t>(j - 1)] >= minimumScore)
        consider(dp[static_cast<std::size_t>(i - 1)][static_cast<std::size_t>(j - 1)] +
                     scores[static_cast<std::size_t>(i - 1)][static_cast<std::size_t>(j - 1)] +
                     matchOffset,
                 3);
      dp[static_cast<std::size_t>(i)][static_cast<std::size_t>(j)] = best;
      moves[static_cast<std::size_t>(i)][static_cast<std::size_t>(j)] = move;
    }
  }

  AlignmentResult result;
  int i = n;
  int j = m;
  while (i > 0 || j > 0) {
    const int move = moves[static_cast<std::size_t>(i)][static_cast<std::size_t>(j)];
    if (move == 3) {
      result.matches.push_back({i - 1, j - 1,
          scores[static_cast<std::size_t>(i - 1)][static_cast<std::size_t>(j - 1)]});
      --i;
      --j;
    } else if (move == 1) {
      result.skippedLeft.push_back(i - 1);
      --i;
    } else if (move == 2) {
      result.skippedRight.push_back(j - 1);
      --j;
    } else {
      throw std::runtime_error("Needleman-Wunsch traceback reached an unreachable cell");
    }
  }
  std::reverse(result.matches.begin(), result.matches.end());
  std::reverse(result.skippedLeft.begin(), result.skippedLeft.end());
  std::reverse(result.skippedRight.begin(), result.skippedRight.end());
  return result;
}

} // namespace paleo::stratigraphy_web

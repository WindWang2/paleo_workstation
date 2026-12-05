// 层：数据
#include "clustering.h"
#include "internal.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <map>
#include <numeric>
#include <set>
#include <stdexcept>

namespace paleo::stratigraphy_web {
namespace {

constexpr double kNaN = std::numeric_limits<double>::quiet_NaN();

void validateMatrix(const std::vector<std::vector<double>> &matrix) {
  if (matrix.empty())
    throw std::invalid_argument("distance matrix must not be empty");
  const std::size_t n = matrix.size();
  for (const auto &row : matrix)
    if (row.size() != n)
      throw std::invalid_argument("distance matrix must be square");
  for (std::size_t i = 0; i < n; ++i) {
    if (!detail::finite(matrix[i][i]) || std::abs(matrix[i][i]) > 1e-12)
      throw std::invalid_argument("distance matrix diagonal must be zero");
    for (std::size_t j = 0; j < i; ++j) {
      if (!detail::finite(matrix[i][j]) || !detail::finite(matrix[j][i]) ||
          std::abs(matrix[i][j] - matrix[j][i]) > 1e-10)
        throw std::invalid_argument("distance matrix must be finite and symmetric");
    }
  }
}

double averageLinkage(const std::vector<std::vector<double>> &matrix,
                      const std::vector<int> &left,
                      const std::vector<int> &right) {
  double sum = 0.0;
  for (int a : left)
    for (int b : right)
      sum += matrix[static_cast<std::size_t>(a)][static_cast<std::size_t>(b)];
  return sum / static_cast<double>(left.size() * right.size());
}

std::vector<int> renumber(const std::vector<int> &labels) {
  std::map<int, std::pair<int, int>> order;
  for (std::size_t i = 0; i < labels.size(); ++i) {
    auto &entry = order[labels[i]];
    ++entry.first;
    if (entry.first == 1)
      entry.second = static_cast<int>(i);
  }
  std::vector<int> groups;
  for (const auto &[label, entry] : order)
    groups.push_back(label);
  std::stable_sort(groups.begin(), groups.end(), [&](int left, int right) {
    const auto a = order[left];
    const auto b = order[right];
    if (a.first != b.first)
      return a.first > b.first;
    return a.second < b.second;
  });
  std::map<int, int> mapped;
  for (std::size_t i = 0; i < groups.size(); ++i)
    mapped[groups[i]] = static_cast<int>(i);
  std::vector<int> result;
  result.reserve(labels.size());
  for (int label : labels)
    result.push_back(mapped[label]);
  return result;
}

struct Merge {
  int left = -1;
  int right = -1;
  double height = 0.0;
};

std::vector<int> cutTree(const std::vector<Merge> &merges, int n, int count,
                         double threshold, bool useThreshold) {
  std::vector<int> parent(static_cast<std::size_t>(n));
  std::iota(parent.begin(), parent.end(), 0);
  const auto root = [&](int value) {
    int current = value;
    while (parent[static_cast<std::size_t>(current)] != current)
      current = parent[static_cast<std::size_t>(current)];
    return current;
  };
  const auto unite = [&](int left, int right) {
    const int a = root(left);
    const int b = root(right);
    if (a != b)
      parent[static_cast<std::size_t>(b)] = a;
  };

  int applied = 0;
  if (useThreshold) {
    for (const auto &merge : merges) {
      if (merge.height > threshold + 1e-12)
        break;
      unite(merge.left, merge.right);
      ++applied;
    }
    int groups = n - applied;
    if (groups > 8) {
      for (std::size_t i = 0; i < merges.size() && n - static_cast<int>(i) - 1 > 8; ++i)
        unite(merges[i].left, merges[i].right);
    }
  } else {
    const int wanted = std::max(1, std::min(count, n));
    for (int i = 0; i < n - wanted; ++i)
      unite(merges[static_cast<std::size_t>(i)].left,
            merges[static_cast<std::size_t>(i)].right);
  }

  std::vector<int> labels(static_cast<std::size_t>(n));
  std::map<int, int> ids;
  for (int i = 0; i < n; ++i) {
    const int value = root(i);
    auto [it, inserted] = ids.emplace(value, static_cast<int>(ids.size()));
    (void)inserted;
    labels[static_cast<std::size_t>(i)] = it->second;
  }
  return renumber(labels);
}

double adjustedRand(const std::vector<int> &left, const std::vector<int> &right) {
  if (left.size() != right.size() || left.empty())
    return 1.0;
  std::map<std::pair<int, int>, int> cells;
  std::map<int, int> leftCounts;
  std::map<int, int> rightCounts;
  for (std::size_t i = 0; i < left.size(); ++i) {
    ++cells[{left[i], right[i]}];
    ++leftCounts[left[i]];
    ++rightCounts[right[i]];
  }
  const auto choose2 = [](int value) {
    return static_cast<double>(value) * static_cast<double>(value - 1) / 2.0;
  };
  double index = 0.0;
  for (const auto &[key, value] : cells)
    index += choose2(value);
  double leftSum = 0.0;
  double rightSum = 0.0;
  for (const auto &[key, value] : leftCounts)
    leftSum += choose2(value);
  for (const auto &[key, value] : rightCounts)
    rightSum += choose2(value);
  const double total = choose2(static_cast<int>(left.size()));
  const double expected = leftSum * rightSum / total;
  const double maximum = 0.5 * (leftSum + rightSum);
  if (std::abs(maximum - expected) <= 1e-15)
    return 1.0;
  return (index - expected) / (maximum - expected);
}

} // namespace

std::optional<std::vector<double>> profile(const std::vector<double> &depth,
                                           const std::vector<double> &values,
                                           double top, double bottom,
                                           std::size_t bins) {
  if (depth.size() != values.size() || bins == 0 || !(bottom > top))
    throw std::invalid_argument("invalid profile input");
  std::vector<std::pair<double, double>> rows;
  for (std::size_t i = 0; i < depth.size(); ++i)
    if (detail::finite(depth[i]) && detail::finite(values[i]))
      rows.emplace_back(depth[i], values[i]);
  std::stable_sort(rows.begin(), rows.end(), [](const auto &left, const auto &right) {
    return left.first < right.first;
  });
  std::vector<double> z;
  std::vector<double> v;
  for (const auto &[position, value] : rows)
    if (z.empty() || position != z.back()) {
      z.push_back(position);
      v.push_back(value);
    }
  if (z.size() < 8)
    return std::nullopt;

  std::vector<double> result(static_cast<std::size_t>(bins), kNaN);
  for (std::size_t i = 0; i < bins; ++i) {
    const double a = top + (bottom - top) * static_cast<double>(i) /
                              static_cast<double>(bins);
    const double b = top + (bottom - top) * static_cast<double>(i + 1) /
                              static_cast<double>(bins);
    std::vector<double> observed;
    for (std::size_t j = 0; j < z.size(); ++j) {
      const bool inside = z[j] >= a && (i + 1 == bins ? z[j] <= b : z[j] < b);
      if (inside)
        observed.push_back(v[j]);
    }
    if (!observed.empty()) {
      result[i] = detail::median(observed);
      continue;
    }
    const double middle = 0.5 * (a + b);
    const auto upper = std::upper_bound(z.begin(), z.end(), middle);
    const std::size_t right = static_cast<std::size_t>(upper - z.begin());
    if (right > 0 && right < z.size() && z[right] - z[right - 1] <= 5.0) {
      const double fraction = (middle - z[right - 1]) / (z[right] - z[right - 1]);
      result[i] = v[right - 1] * (1.0 - fraction) + v[right] * fraction;
    }
  }
  const auto finite = detail::finiteValues(result);
  if (finite.size() < 0.6 * static_cast<double>(bins))
    return std::nullopt;
  const double q10 = detail::quantile(finite, 0.10);
  const double q50 = detail::quantile(finite, 0.50);
  const double q90 = detail::quantile(finite, 0.90);
  const double scale = std::max(q90 - q10, 1e-8);
  for (double &value : result)
    if (detail::finite(value))
      value = detail::clamp((value - q50) / scale, -3.0, 3.0);
  return result;
}

std::optional<double> shapeDistance(const std::vector<double> &left,
                                    const std::vector<double> &right) {
  if (left.size() != right.size() || left.empty())
    return std::nullopt;
  double sum = 0.0;
  std::size_t good = 0;
  for (std::size_t i = 0; i < left.size(); ++i)
    if (detail::finite(left[i]) && detail::finite(right[i])) {
      sum += std::min(3.0, std::abs(left[i] - right[i]));
      ++good;
    }
  if (good < 0.5 * static_cast<double>(left.size()))
    return std::nullopt;
  double value = sum / static_cast<double>(good);
  double derivative = 0.0;
  std::size_t changes = 0;
  for (std::size_t i = 1; i < left.size(); ++i)
    if (detail::finite(left[i]) && detail::finite(left[i - 1]) &&
        detail::finite(right[i]) && detail::finite(right[i - 1])) {
      derivative += std::abs((left[i] - left[i - 1]) - (right[i] - right[i - 1]));
      ++changes;
    }
  if (changes)
    value = 0.8 * value + 0.2 * derivative / static_cast<double>(changes);
  return value;
}

std::optional<double> manualDistance(const ManualSequence &left,
                                     const ManualSequence &right) {
  if (left.sequence.empty() || right.sequence.empty() ||
      !(left.formationThicknessM > 0.0) || !(right.formationThicknessM > 0.0))
    return std::nullopt;
  const std::size_t n = left.sequence.size();
  const std::size_t m = right.sequence.size();
  std::vector<std::vector<double>> dp(n + 1, std::vector<double>(m + 1,
      std::numeric_limits<double>::infinity()));
  dp[0][0] = 0.0;
  for (std::size_t i = 1; i <= n; ++i) {
    const auto &a = left.sequence[i - 1];
    for (std::size_t j = 1; j <= m; ++j) {
      const auto &b = right.sequence[j - 1];
      const double cost = 0.5 * std::abs(a.relativeThickness - b.relativeThickness) +
          0.3 * std::min(1.5, std::abs(std::log(std::max(0.1, a.thicknessM) /
                                                std::max(0.1, b.thicknessM)))) +
          0.15 * (a.sign != b.sign ? 1.0 : 0.0) +
          0.05 * std::abs(a.topRel - b.topRel);
      dp[i][j] = cost + std::min({dp[i - 1][j], dp[i][j - 1], dp[i - 1][j - 1]});
    }
  }
  const auto stats = [](const ManualSequence &sequence) {
    std::vector<double> thickness;
    double positive = 0.0;
    for (const auto &cycle : sequence.sequence) {
      thickness.push_back(cycle.relativeThickness);
      if (cycle.sign > 0)
        positive += 1.0;
    }
    return std::make_pair(detail::populationStd(thickness),
                          positive / static_cast<double>(thickness.size()));
  };
  const auto [leftStd, leftPositive] = stats(left);
  const auto [rightStd, rightPositive] = stats(right);
  const double maximum = static_cast<double>(std::max(n, m));
  return 0.78 * dp[n][m] / maximum +
         0.10 * std::abs(static_cast<double>(n) - static_cast<double>(m)) / maximum +
         0.04 * (std::abs(leftStd - rightStd) + std::abs(leftPositive - rightPositive)) +
         0.08 * std::abs(std::log(left.formationThicknessM / right.formationThicknessM));
}

PairMatrix pairMatrix(const std::vector<WellEvidence> &wells, ClusterMethod method) {
  const std::size_t n = wells.size();
  std::vector<std::vector<double>> manual(n, std::vector<double>(n, kNaN));
  std::vector<std::vector<double>> gr(n, std::vector<double>(n, kNaN));
  std::vector<std::vector<double>> pace(n, std::vector<double>(n, kNaN));
  for (std::size_t i = 0; i < n; ++i) {
    manual[i][i] = gr[i][i] = pace[i][i] = 0.0;
    for (std::size_t j = 0; j < i; ++j) {
      if (wells[i].manual && wells[j].manual)
        manual[i][j] = manual[j][i] = manualDistance(*wells[i].manual, *wells[j].manual).value_or(kNaN);
      if (wells[i].gr && wells[j].gr)
        gr[i][j] = gr[j][i] = shapeDistance(*wells[i].gr, *wells[j].gr).value_or(kNaN);
      std::vector<double> paceDistances;
      const std::size_t orders = std::min(wells[i].pace.size(), wells[j].pace.size());
      for (std::size_t order = 0; order < orders; ++order)
        if (const auto value = shapeDistance(wells[i].pace[order], wells[j].pace[order]))
          paceDistances.push_back(*value);
      if (!paceDistances.empty()) {
        pace[i][j] = pace[j][i] = detail::mean(paceDistances);
      }
    }
  }
  const auto normalize = [](std::vector<std::vector<double>> &matrix) {
    std::vector<double> values;
    for (const auto &row : matrix)
      for (double value : row)
        if (detail::finite(value) && value > 1e-8)
          values.push_back(value);
    const double divisor = values.empty() ? 1.0 : detail::median(values);
    for (auto &row : matrix)
      for (double &value : row)
        if (detail::finite(value))
          value /= divisor;
  };
  normalize(manual);
  normalize(gr);
  normalize(pace);

  std::map<ClusterMethod, std::pair<std::vector<std::vector<double>> *, double>> components;
  if (method == ClusterMethod::Hybrid) {
    components[ClusterMethod::Manual] = {&manual, 0.6};
    components[ClusterMethod::Gr] = {&gr, 0.2};
    components[ClusterMethod::Pace] = {&pace, 0.2};
  } else if (method == ClusterMethod::Manual) {
    components[method] = {&manual, 1.0};
  } else if (method == ClusterMethod::Gr) {
    components[method] = {&gr, 1.0};
  } else {
    components[method] = {&pace, 1.0};
  }

  PairMatrix result;
  result.distances.assign(n, std::vector<double>(n, 0.0));
  result.pairCount = static_cast<int>(n * (n - 1) / 2);
  for (std::size_t i = 0; i < n; ++i) {
    for (std::size_t j = 0; j < i; ++j) {
      double weighted = 0.0;
      double totalWeight = 0.0;
      int available = 0;
      for (const auto &[kind, entry] : components) {
        const double value = (*entry.first)[i][j];
        if (!detail::finite(value))
          continue;
        weighted += entry.second * value;
        totalWeight += entry.second;
        ++available;
      }
      if (!available) {
        result.distances[i][j] = result.distances[j][i] = 3.0;
        ++result.missingPairCount;
      } else {
        result.distances[i][j] = result.distances[j][i] = weighted / totalWeight;
      }
      if (available < static_cast<int>(components.size()))
        ++result.partialEvidencePairCount;
    }
  }
  return result;
}

std::vector<int> cluster(const std::vector<std::vector<double>> &matrix,
                         int count, double sensitivity) {
  validateMatrix(matrix);
  if (count < 0 || count > 8)
    throw std::invalid_argument("count must be in [0, 8]");
  if (sensitivity < 0.0 || sensitivity > 100.0 || !detail::finite(sensitivity))
    throw std::invalid_argument("sensitivity must be in [0, 100]");
  const int n = static_cast<int>(matrix.size());
  if (n <= 1)
    return std::vector<int>(static_cast<std::size_t>(n), 0);
  double maximum = 0.0;
  std::vector<double> distances;
  for (int i = 0; i < n; ++i)
    for (int j = 0; j < i; ++j) {
      maximum = std::max(maximum, matrix[static_cast<std::size_t>(i)][static_cast<std::size_t>(j)]);
      distances.push_back(matrix[static_cast<std::size_t>(i)][static_cast<std::size_t>(j)]);
    }
  if (maximum < 1e-8)
    return std::vector<int>(static_cast<std::size_t>(n), 0);

  std::vector<std::vector<int>> groups;
  for (int i = 0; i < n; ++i)
    groups.push_back({i});
  std::vector<bool> active(static_cast<std::size_t>(n), true);
  std::vector<Merge> merges;
  for (int step = 0; step < n - 1; ++step) {
    double best = std::numeric_limits<double>::infinity();
    int left = -1;
    int right = -1;
    for (int i = 0; i < n; ++i) {
      if (!active[static_cast<std::size_t>(i)])
        continue;
      for (int j = i + 1; j < n; ++j) {
        if (!active[static_cast<std::size_t>(j)])
          continue;
        const double value = averageLinkage(matrix, groups[static_cast<std::size_t>(i)],
                                             groups[static_cast<std::size_t>(j)]);
        if (value < best) {
          best = value;
          left = i;
          right = j;
        }
      }
    }
    if (left < 0 || right < 0)
      throw std::runtime_error("hierarchical clustering failed to find a merge");
    merges.push_back({left, right, best});
    auto merged = groups[static_cast<std::size_t>(left)];
    merged.insert(merged.end(), groups[static_cast<std::size_t>(right)].begin(),
                  groups[static_cast<std::size_t>(right)].end());
    groups[static_cast<std::size_t>(left)] = std::move(merged);
    active[static_cast<std::size_t>(right)] = false;
  }

  if (count > 0)
    return cutTree(merges, n, count, 0.0, false);
  const double fraction = 0.78 - 0.72 * sensitivity / 100.0;
  const double threshold = detail::quantile(distances, fraction);
  return cutTree(merges, n, 0, threshold, true);
}

ClusterDiagnostics diagnostics(const std::vector<std::vector<double>> &matrix,
                               const std::vector<int> &labels) {
  validateMatrix(matrix);
  if (labels.size() != matrix.size())
    throw std::invalid_argument("labels size does not match distance matrix");
  const int n = static_cast<int>(labels.size());
  std::map<int, int> counts;
  for (int label : labels)
    ++counts[label];
  ClusterDiagnostics result;
  for (const auto &[label, count] : counts) {
    result.clusterSizes.push_back(count);
    if (count == 1)
      ++result.singletons;
  }
  const int k = static_cast<int>(counts.size());
  if (k > 1 && k < n) {
    double total = 0.0;
    for (int i = 0; i < n; ++i) {
      double within = 0.0;
      int withinCount = 0;
      double bestOther = std::numeric_limits<double>::infinity();
      for (const auto &[other, count] : counts) {
        if (other == labels[static_cast<std::size_t>(i)])
          continue;
        double sum = 0.0;
        for (int j = 0; j < n; ++j)
          if (labels[static_cast<std::size_t>(j)] == other)
            sum += matrix[static_cast<std::size_t>(i)][static_cast<std::size_t>(j)];
        bestOther = std::min(bestOther, sum / static_cast<double>(count));
      }
      for (int j = 0; j < n; ++j)
        if (i != j && labels[static_cast<std::size_t>(j)] == labels[static_cast<std::size_t>(i)]) {
          within += matrix[static_cast<std::size_t>(i)][static_cast<std::size_t>(j)];
          ++withinCount;
        }
      if (withinCount == 0)
        continue;
      within /= static_cast<double>(withinCount);
      const double denominator = std::max(within, bestOther);
      total += denominator > 0.0 ? (bestOther - within) / denominator : 0.0;
    }
    result.silhouette = total / static_cast<double>(n);
  }
  if (n >= 5) {
    double sum = 0.0;
    for (int omitted = 0; omitted < n; ++omitted) {
      std::vector<int> keep;
      for (int i = 0; i < n; ++i)
        if (i != omitted)
          keep.push_back(i);
      std::vector<std::vector<double>> sub(static_cast<std::size_t>(n - 1),
          std::vector<double>(static_cast<std::size_t>(n - 1), 0.0));
      std::vector<int> original;
      for (std::size_t i = 0; i < keep.size(); ++i) {
        original.push_back(labels[static_cast<std::size_t>(keep[i])]);
        for (std::size_t j = 0; j < keep.size(); ++j)
          sub[i][j] = matrix[static_cast<std::size_t>(keep[i])][static_cast<std::size_t>(keep[j])];
      }
      const auto other = cluster(sub, std::min(k, n - 1));
      sum += adjustedRand(original, other);
    }
    result.leaveOneWellOutAri = sum / static_cast<double>(n);
  }
  return result;
}

} // namespace paleo::stratigraphy_web

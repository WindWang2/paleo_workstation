// 层：数据
#include "sequence_internal.h"
#include "dtw.h"
#include "filters.h"
#include "internal.h"
#include "resample.h"

#include <paleo_stratigraphy/core.h>

#include <algorithm>
#include <cmath>
#include <map>
#include <numeric>
#include <optional>
#include <stdexcept>
#include <tuple>

namespace paleo::stratigraphy_web::detail {

std::optional<std::pair<Vector, Vector>> finiteCurve(const CurveSeries &curve,
                                                     const std::string &channel) {
  const auto found = curve.channels.find(channel);
  if (found == curve.channels.end() || found->second.size() != curve.depth.size())
    return std::nullopt;
  Vector depth;
  Vector values;
  for (std::size_t i = 0; i < curve.depth.size(); ++i)
    if (detail::finite(curve.depth[i]) && detail::finite(found->second[i])) {
      depth.push_back(curve.depth[i]);
      values.push_back(found->second[i]);
    }
  if (depth.size() < 8)
    return std::nullopt;
  return std::make_pair(std::move(depth), std::move(values));
}

Vector fillByIndex(Vector values) {
  std::vector<std::size_t> valid;
  for (std::size_t i = 0; i < values.size(); ++i)
    if (detail::finite(values[i]))
      valid.push_back(i);
  if (valid.empty())
    return Vector(values.size(), 0.0);
  if (valid.size() == 1)
    return Vector(values.size(), values[valid.front()]);
  std::size_t segment = 0;
  for (std::size_t i = 0; i < values.size(); ++i) {
    if (detail::finite(values[i]))
      continue;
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
    const double fraction = (static_cast<double>(i) - static_cast<double>(valid[segment])) /
        (static_cast<double>(valid[segment + 1]) - static_cast<double>(valid[segment]));
    values[i] = values[valid[segment]] * (1.0 - fraction) + values[valid[segment + 1]] * fraction;
  }
  return values;
}

Vector standardizedProfile(Vector values) {
  values = fillByIndex(std::move(values));
  const double center = detail::median(values);
  Vector deviations;
  for (double value : values)
    deviations.push_back(std::abs(value - center));
  double scale = 1.4826 * detail::median(deviations);
  if (scale <= 1e-8)
    scale = detail::populationStd(values);
  if (scale <= 1e-8)
    scale = 1.0;
  for (double &value : values)
    value = detail::clamp((value - center) / scale, -4.0, 4.0);
  return values;
}

Vector robustStandardizedRow(Vector values) {
  values = fillByIndex(std::move(values));
  const double center = detail::median(values);
  Vector deviations;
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

std::optional<Vector> curveOnGrid(const CurveSeries &curve, const std::string &channel,
                                  const Vector &grid) {
  const auto pair = finiteCurve(curve, channel);
  if (!pair || grid.empty())
    return std::nullopt;
  const auto &depth = pair->first;
  const auto &values = pair->second;
  if (grid.front() < depth.front() - 1e-6 || grid.back() > depth.back() + 1e-6)
    return std::nullopt;
  Vector result(grid.size(), kNaN);
  std::size_t validCount = 0;
  for (std::size_t i = 0; i < grid.size(); ++i) {
    if (grid[i] < depth.front() || grid[i] > depth.back())
      continue;
    const auto upper = std::lower_bound(depth.begin(), depth.end(), grid[i]);
    const std::size_t right = static_cast<std::size_t>(upper - depth.begin());
    if (right < depth.size() && std::abs(depth[right] - grid[i]) <= 1e-12) {
      result[i] = values[right];
    } else if (right > 0 && right < depth.size()) {
      const double fraction = (grid[i] - depth[right - 1]) / (depth[right] - depth[right - 1]);
      result[i] = values[right - 1] * (1.0 - fraction) + values[right] * fraction;
    }
    if (detail::finite(result[i]))
      ++validCount;
  }
  if (validCount < std::max<std::size_t>(8, grid.size() / 3))
    return std::nullopt;
  result = fillByIndex(std::move(result));
  const double center = detail::median(result);
  Vector deviations;
  for (double value : result)
    deviations.push_back(std::abs(value - center));
  double scale = 1.4826 * detail::median(deviations);
  if (scale <= 1e-8)
    scale = detail::populationStd(result);
  if (scale <= 1e-8)
    scale = 1.0;
  for (double &value : result)
    value = detail::clamp((value - center) / scale, -4.0, 4.0);
  return result;
}

Vector gradient(const Vector &values) {
  Vector result(values.size(), 0.0);
  if (values.size() < 2)
    return result;
  result.front() = values[1] - values[0];
  result.back() = values.back() - values[values.size() - 2];
  for (std::size_t i = 1; i + 1 < values.size(); ++i)
    result[i] = 0.5 * (values[i + 1] - values[i - 1]);
  return result;
}

Vector windowMean(const Vector &values, int radius, bool left) {
  const int count = static_cast<int>(values.size());
  Vector result(values.size(), 0.0);
  for (int i = 0; i < count; ++i) {
    const int start = left ? std::max(0, i - radius) : std::min(count, i + 1);
    const int stop = left ? i : std::min(count, i + 1 + radius);
    double sum = 0.0;
    for (int j = start; j < stop; ++j)
      sum += values[static_cast<std::size_t>(j)];
    result[static_cast<std::size_t>(i)] = sum / static_cast<double>(std::max(1, stop - start));
  }
  return result;
}

Vector rollingExtreme(const Vector &values, int radius, bool maximum) {
  Vector result(values.size(), 0.0);
  for (std::size_t i = 0; i < values.size(); ++i) {
    const std::size_t low = i - std::min<std::size_t>(radius, i);
    const std::size_t high = std::min(values.size() - 1, i + static_cast<std::size_t>(radius));
    result[i] = maximum ? *std::max_element(values.begin() + low, values.begin() + high + 1)
                        : *std::min_element(values.begin() + low, values.begin() + high + 1);
  }
  return result;
}

Vector normalizeUnit(const Vector &input) {
  const auto finite = detail::finiteValues(input);
  if (finite.empty())
    return Vector(input.size(), 0.0);
  const double low = detail::quantile(finite, 0.10);
  const double high = detail::quantile(finite, 0.90);
  if (high <= low + 1e-10)
    return Vector(input.size(), 0.0);
  Vector result(input.size(), 0.0);
  for (std::size_t i = 0; i < input.size(); ++i)
    if (detail::finite(input[i]))
      result[i] = detail::clamp((input[i] - low) / (high - low), 0.0, 1.0);
  return result;
}

Vector gaussianFilter(const Vector &values, double sigma, int order) {
  sigma = std::max(1.0, sigma);
  const int radius = static_cast<int>(4.0 * sigma + 0.5);
  Vector weights(static_cast<std::size_t>(2 * radius + 1), 0.0);
  double total = 0.0;
  for (int offset = -radius; offset <= radius; ++offset) {
    const double x = static_cast<double>(offset);
    const double base = std::exp(-0.5 * x * x / (sigma * sigma));
    double weight = base;
    if (order == 1)
      weight *= -x / (sigma * sigma);
    else if (order == 2)
      weight *= x * x / std::pow(sigma, 4) - 1.0 / (sigma * sigma);
    weights[static_cast<std::size_t>(offset + radius)] = weight;
    total += weight;
  }
  if (std::abs(total) > 1e-15)
    for (double &weight : weights)
      weight /= total;
  Vector result(values.size(), 0.0);
  for (std::size_t i = 0; i < values.size(); ++i) {
    double sum = 0.0;
    for (int offset = -radius; offset <= radius; ++offset) {
      const long long requested = static_cast<long long>(i) + offset;
      const std::size_t index = static_cast<std::size_t>(std::clamp<long long>(
          requested, 0, static_cast<long long>(values.size() - 1)));
      sum += values[index] * weights[static_cast<std::size_t>(offset + radius)];
    }
    result[i] = sum;
  }
  return result;
}

Features boundaryFeatures(const Vector &gr, double step,
                          const std::vector<double> &scales) {
  std::vector<Vector> changes;
  for (double scale : scales) {
    const int radius = std::max(2, static_cast<int>(std::round(scale / step)));
    changes.push_back([&] {
      const auto left = windowMean(gr, radius, true);
      const auto right = windowMean(gr, radius, false);
      Vector out(gr.size());
      for (std::size_t i = 0; i < gr.size(); ++i)
        out[i] = std::abs(right[i] - left[i]);
      return out;
    }());
  }
  Vector change(gr.size(), 0.0);
  for (const auto &item : changes)
    for (std::size_t i = 0; i < gr.size(); ++i)
      change[i] += normalizeUnit(item)[i] / static_cast<double>(changes.size());
  const auto grad = normalizeUnit([&] { auto v = gradient(gr); for (double &x : v) x = std::abs(x); return v; }());
  const auto curvature = normalizeUnit([&] { auto v = gradient(gradient(gr)); for (double &x : v) x = std::abs(x); return v; }());
  const int radius = std::max(3, static_cast<int>(std::round(18.0 / step)));
  const auto localMin = rollingExtreme(gr, radius, false);
  const auto localMax = rollingExtreme(gr, radius, true);
  Vector peak(gr.size()), valley(gr.size());
  for (std::size_t i = 0; i < gr.size(); ++i) {
    const double spread = std::max(1e-8, localMax[i] - localMin[i]);
    peak[i] = detail::clamp((gr[i] - localMin[i]) / spread, 0.0, 1.0);
    valley[i] = detail::clamp((localMax[i] - gr[i]) / spread, 0.0, 1.0);
  }
  Features result;
  result.values = {{"change", std::move(change)}, {"gradient", grad},
                   {"curvature", curvature}, {"peak", std::move(peak)},
                   {"valley", std::move(valley)}};
  return result;
}

Vector medianColumns(const Matrix &rows) {
  if (rows.empty())
    return {};
  Vector result(rows.front().size(), 0.0);
  for (std::size_t i = 0; i < result.size(); ++i) {
    Vector column;
    for (const auto &row : rows)
      column.push_back(row[i]);
    result[i] = detail::median(column);
  }
  return result;
}

Vector meanColumns(const Matrix &rows) {
  if (rows.empty())
    return {};
  Vector result(rows.front().size(), 0.0);
  for (std::size_t i = 0; i < result.size(); ++i) {
    double sum = 0.0;
    for (const auto &row : rows)
      sum += row[i];
    result[i] = sum / static_cast<double>(rows.size());
  }
  return result;
}

Matrix sampleIntervals(const CurveSeries &curve, const std::string &channel,
                       const Vector &tops, const Vector &bottoms, int points) {
  const auto pair = finiteCurve(curve, channel);
  if (!pair)
    return {};
  const auto &depth = pair->first;
  const auto &values = pair->second;
  Matrix result(tops.size(), Vector(static_cast<std::size_t>(points), kNaN));
  for (std::size_t i = 0; i < tops.size(); ++i)
    for (int j = 0; j < points; ++j) {
      const double fraction = points <= 1 ? 0.0 : static_cast<double>(j) /
                                                    static_cast<double>(points - 1);
      const double query = tops[i] + (bottoms[i] - tops[i]) * fraction;
      if (query < depth.front() || query > depth.back())
        continue;
      const auto upper = std::lower_bound(depth.begin(), depth.end(), query);
      const std::size_t right = static_cast<std::size_t>(upper - depth.begin());
      if (right < depth.size() && std::abs(depth[right] - query) <= 1e-12) {
        result[i][static_cast<std::size_t>(j)] = values[right];
      } else if (right > 0 && right < depth.size()) {
        const double local = (query - depth[right - 1]) / (depth[right] - depth[right - 1]);
        result[i][static_cast<std::size_t>(j)] =
            values[right - 1] * (1.0 - local) + values[right] * local;
      }
    }
  return result;
}

std::optional<Vector> referenceProfile(const ReferenceWell &reference,
                                       const std::string &channel,
                                       double top, double bottom, int points) {
  const auto rows = sampleIntervals(reference.curve, channel, {top}, {bottom}, points);
  if (rows.empty())
    return std::nullopt;
  std::size_t valid = 0;
  for (double value : rows.front())
    if (detail::finite(value))
      ++valid;
  if (valid < 0.65 * static_cast<double>(points))
    return std::nullopt;
  return fillByIndex(rows.front());
}

Vector movingAverage(const Vector &values, int width) {
  if (width <= 1)
    return values;
  const int left = width / 2;
  const int right = width - 1 - left;
  Vector result(values.size(), 0.0);
  for (std::size_t i = 0; i < values.size(); ++i) {
    double sum = 0.0;
    for (int offset = -left; offset <= right; ++offset) {
      const long long requested = static_cast<long long>(i) + offset;
      const std::size_t index = static_cast<std::size_t>(std::clamp<long long>(
          requested, 0, static_cast<long long>(values.size() - 1)));
      sum += values[index];
    }
    result[i] = sum / static_cast<double>(width);
  }
  return result;
}

Vector rowSimilarity(const Matrix &leftRows, const Vector &rightRow) {
  Matrix left;
  for (const auto &row : leftRows)
    left.push_back(robustStandardizedRow(row));
  const Vector right = robustStandardizedRow(rightRow);
  Vector result(left.size(), 0.0);
  for (std::size_t i = 0; i < left.size(); ++i) {
    double correlation = 0.0;
    for (std::size_t j = 0; j < right.size(); ++j)
      correlation += left[i][j] * right[j];
    result[i] = detail::clamp((correlation + 1.0) / 2.0, 0.0, 1.0);
  }
  return result;
}

Vector profileSimilarity(const Matrix &candidates, const Vector &reference) {
  Vector result(candidates.size(), 0.0);
  for (const auto &[width, weight] : std::vector<std::pair<int, double>>{{1, .5}, {5, .3}, {11, .2}}) {
    Matrix left;
    for (const auto &row : candidates)
      left.push_back(movingAverage(row, width));
    const auto scores = rowSimilarity(left, movingAverage(reference, width));
    for (std::size_t i = 0; i < scores.size(); ++i)
      result[i] += weight * scores[i];
  }
  return result;
}

std::vector<int> penalizedChangePoints(const Matrix &matrix, int minimumPoints,
                                       double penaltyFactor) {
  const int count = static_cast<int>(matrix.size());
  if (count == 0)
    return {};
  const int features = static_cast<int>(matrix.front().size());
  const int minimum = std::max(2, minimumPoints);
  if (count < 2 * minimum)
    return {};
  Matrix cumulative(static_cast<std::size_t>(count + 1), Vector(static_cast<std::size_t>(features), 0.0));
  Matrix squared(static_cast<std::size_t>(count + 1), Vector(static_cast<std::size_t>(features), 0.0));
  for (int i = 0; i < count; ++i)
    for (int j = 0; j < features; ++j) {
      cumulative[static_cast<std::size_t>(i + 1)][static_cast<std::size_t>(j)] =
          cumulative[static_cast<std::size_t>(i)][static_cast<std::size_t>(j)] + matrix[static_cast<std::size_t>(i)][static_cast<std::size_t>(j)];
      squared[static_cast<std::size_t>(i + 1)][static_cast<std::size_t>(j)] =
          squared[static_cast<std::size_t>(i)][static_cast<std::size_t>(j)] +
          matrix[static_cast<std::size_t>(i)][static_cast<std::size_t>(j)] * matrix[static_cast<std::size_t>(i)][static_cast<std::size_t>(j)];
    }
  const double penalty = penaltyFactor * features * std::log(std::max(3, count));
  Vector optimum(static_cast<std::size_t>(count + 1), kInf);
  std::vector<int> predecessor(static_cast<std::size_t>(count + 1), -1);
  optimum[0] = -penalty;
  for (int stop = minimum; stop <= count; ++stop) {
    double best = kInf;
    int bestStart = -1;
    for (int start = 0; start <= stop - minimum; ++start) {
      if (!std::isfinite(optimum[static_cast<std::size_t>(start)]))
        continue;
      const double length = static_cast<double>(stop - start);
      double cost = 0.0;
      for (int feature = 0; feature < features; ++feature) {
        const double total = cumulative[static_cast<std::size_t>(stop)][static_cast<std::size_t>(feature)] -
                             cumulative[static_cast<std::size_t>(start)][static_cast<std::size_t>(feature)];
        const double sumSquares = squared[static_cast<std::size_t>(stop)][static_cast<std::size_t>(feature)] -
                                   squared[static_cast<std::size_t>(start)][static_cast<std::size_t>(feature)];
        cost += std::max(0.0, sumSquares - total * total / length);
      }
      const double value = optimum[static_cast<std::size_t>(start)] + cost + penalty;
      if (value < best) {
        best = value;
        bestStart = start;
      }
    }
    optimum[static_cast<std::size_t>(stop)] = best;
    predecessor[static_cast<std::size_t>(stop)] = bestStart;
  }
  std::vector<int> points;
  int stop = count;
  while (stop > 0 && predecessor[static_cast<std::size_t>(stop)] > 0) {
    stop = predecessor[static_cast<std::size_t>(stop)];
    points.push_back(stop);
  }
  std::sort(points.begin(), points.end());
  return points;
}

Features derivedFeatures(const Vector &gr, double step, const SequenceConfig &config) {
  if (gr.size() < 20)
    return {};
  std::vector<Vector> paceCurves;
  for (int requested : config.paceArOrders) {
    const int order = std::min(requested, static_cast<int>(gr.size()) - 2);
    if (order < 2)
      continue;
    paceCurves.push_back(standardizedProfile(paleo::stratigraphy::burgPace(gr, order, "reverse")));
  }
  if (paceCurves.empty())
    return {};
  const Vector pace = medianColumns(paceCurves);
  Vector residual(gr.size());
  const double average = detail::mean(gr);
  for (std::size_t i = 0; i < gr.size(); ++i)
    residual[i] = average - gr[i];
  Vector cumulative(residual.size(), 0.0);
  double sum = 0.0;
  for (std::size_t i = residual.size(); i-- > 0;) {
    sum += residual[i];
    cumulative[i] = -sum;
  }
  const Vector fischer = standardizedProfile(cumulative);
  const int radius = std::max(3, static_cast<int>(std::round(18.0 / step)));
  const auto extrema = [&](const Vector &signal) {
    const auto low = rollingExtreme(signal, radius, false);
    const auto high = rollingExtreme(signal, radius, true);
    Vector peak(signal.size()), valley(signal.size());
    for (std::size_t i = 0; i < signal.size(); ++i) {
      const double spread = std::max(1e-8, high[i] - low[i]);
      peak[i] = detail::clamp((signal[i] - low[i]) / spread, 0.0, 1.0);
      valley[i] = detail::clamp((high[i] - signal[i]) / spread, 0.0, 1.0);
    }
    return std::make_pair(peak, valley);
  };
  const auto [pacePeak, paceValley] = extrema(pace);
  const auto [fischerPeak, fischerValley] = extrema(fischer);
  Matrix paceTurns;
  for (const auto &curve : paceCurves)
    paceTurns.push_back(normalizeUnit([&] { auto v = gradient(gradient(curve)); for (double &x : v) x = std::abs(x); return v; }()));
  const Vector paceTurn = medianColumns(paceTurns);
  Vector paceStability(gr.size(), 0.0);
  for (const auto &row : paceTurns)
    for (std::size_t i = 0; i < row.size(); ++i)
      paceStability[i] += row[i] >= .55 ? 1.0 : 0.0;
  for (double &value : paceStability)
    value /= static_cast<double>(paceTurns.size());
  const Vector fischerTurn = normalizeUnit([&] { auto v = gradient(gradient(fischer)); for (double &x : v) x = std::abs(x); return v; }());

  Features result;
  result.values["PACE"] = pace;
  result.values["FISCHER"] = fischer;
  result.values["pace_turn"] = paceTurn;
  result.values["pace_stability"] = paceStability;
  result.values["fischer_turn"] = fischerTurn;
  result.values["pace_peak"] = pacePeak;
  result.values["pace_valley"] = paceValley;
  result.values["fischer_peak"] = fischerPeak;
  result.values["fischer_valley"] = fischerValley;
  if (!config.useAdvancedCandidateFeatures)
    return result;

  Matrix scaleResponses;
  for (double width : config.scaleSpaceWidthsM) {
    const double sigma = std::max(1.0, width / step / 3.0);
    const auto smooth = gaussianFilter(gr, sigma, 0);
    const auto edge = normalizeUnit([&] { auto v = gradient(smooth); for (double &x : v) x = std::abs(x); return v; }());
    const auto curvature = normalizeUnit([&] { auto v = gaussianFilter(gr, sigma, 2); for (double &x : v) x = std::abs(x); return v; }());
    Vector response(gr.size());
    for (std::size_t i = 0; i < gr.size(); ++i)
      response[i] = std::max(edge[i], .70 * curvature[i]);
    scaleResponses.push_back(std::move(response));
  }
  const Vector scaleSpace = medianColumns(scaleResponses);
  Vector scaleStability(gr.size(), 0.0);
  for (const auto &row : scaleResponses)
    for (std::size_t i = 0; i < row.size(); ++i)
      scaleStability[i] += row[i] >= .55 ? 1.0 : 0.0;
  for (double &value : scaleStability)
    value /= static_cast<double>(scaleResponses.size());

  Matrix incosinTurns;
  for (const auto &curve : paceCurves) {
    const auto incosin = paleo::stratigraphy::cosinePhase(curve, true);
    const auto turn = normalizeUnit([&] { auto v = gradient(incosin); for (double &x : v) x = std::abs(x); return v; }());
    Vector response(gr.size());
    for (std::size_t i = 0; i < gr.size(); ++i) {
      const double zero = std::exp(-std::abs(incosin[i]) / .22);
      response[i] = detail::clamp(.68 * turn[i] + .32 * zero * turn[i], 0.0, 1.0);
    }
    incosinTurns.push_back(std::move(response));
  }
  const Vector incosinPhase = medianColumns(incosinTurns);
  Vector incosinStability(gr.size(), 0.0);
  for (const auto &row : incosinTurns)
    for (std::size_t i = 0; i < row.size(); ++i)
      incosinStability[i] += row[i] >= .55 ? 1.0 : 0.0;
  for (double &value : incosinStability)
    value /= static_cast<double>(incosinTurns.size());

  Matrix signals;
  signals.push_back(standardizedProfile(gr));
  signals.push_back(standardizedProfile(pace));
  signals.push_back(standardizedProfile(fischer));
  Matrix featureMatrix(gr.size(), Vector(signals.size()));
  for (std::size_t i = 0; i < gr.size(); ++i)
    for (std::size_t j = 0; j < signals.size(); ++j)
      featureMatrix[i][j] = signals[j][i];
  const int minimum = std::max(2, static_cast<int>(std::round(config.changePointMinimumSegmentM / step)));
  Matrix changeStacks;
  for (double factor : config.changePointPenaltyFactors) {
    Vector impulses(gr.size(), 0.0);
    for (int point : penalizedChangePoints(featureMatrix, minimum, factor))
      impulses[static_cast<std::size_t>(point)] = 1.0;
    if (std::any_of(impulses.begin(), impulses.end(), [](double value) { return value != 0.0; }))
      impulses = normalizeUnit(gaussianFilter(impulses, std::max(1.0, minimum / 3.0), 0));
    changeStacks.push_back(std::move(impulses));
  }
  Vector changePoint(gr.size(), 0.0);
  Vector changeStability(gr.size(), 0.0);
  for (const auto &row : changeStacks)
    for (std::size_t i = 0; i < row.size(); ++i) {
      changePoint[i] = std::max(changePoint[i], row[i]);
      changeStability[i] += row[i] >= .55 ? 1.0 : 0.0;
    }
  for (double &value : changeStability)
    value /= static_cast<double>(changeStacks.size());
  result.values["scale_space"] = scaleSpace;
  result.values["scale_stability"] = scaleStability;
  result.values["incosin_phase"] = incosinPhase;
  result.values["incosin_stability"] = incosinStability;
  result.values["change_point"] = std::move(changePoint);
  result.values["change_stability"] = std::move(changeStability);
  return result;
}

std::string expectedBoundaryType(const SequenceCycle &shallow, const SequenceCycle &deep) {
  const std::string shallowBottom = shallow.sign > 0 ? "SB" : shallow.sign < 0 ? "MFS" : "";
  const std::string deepTop = deep.sign > 0 ? "MFS" : deep.sign < 0 ? "SB" : "";
  return !shallowBottom.empty() && shallowBottom == deepTop ? shallowBottom : "";
}

Vector evidenceForType(const Features &features, const std::string &expectedType,
                       const SequenceConfig &config) {
  const auto &peak = features.values.at("peak");
  const auto &valley = features.values.at("valley");
  Vector extreme(peak.size());
  for (std::size_t i = 0; i < peak.size(); ++i)
    extreme[i] = expectedType == "MFS" ? peak[i] : expectedType == "SB" ? valley[i]
                                                                      : std::max(peak[i], valley[i]);
  Vector base(peak.size());
  for (std::size_t i = 0; i < peak.size(); ++i)
    base[i] = detail::clamp(.46 * features.values.at("change")[i] +
                            .22 * features.values.at("gradient")[i] +
                            .12 * features.values.at("curvature")[i] +
                            .20 * extreme[i], 0.0, 1.0);
  if (!features.values.contains("pace_turn"))
    return base;
  Vector paceType(peak.size()), fischerType(peak.size());
  for (std::size_t i = 0; i < peak.size(); ++i) {
    paceType[i] = expectedType == "SB" ? features.values.at("pace_peak")[i]
        : expectedType == "MFS" ? features.values.at("pace_valley")[i]
        : std::max(features.values.at("pace_peak")[i], features.values.at("pace_valley")[i]);
    fischerType[i] = expectedType == "MFS" ? features.values.at("fischer_peak")[i]
        : expectedType == "SB" ? features.values.at("fischer_valley")[i]
        : std::max(features.values.at("fischer_peak")[i], features.values.at("fischer_valley")[i]);
  }
  const double weight = detail::clamp(config.derivedCandidateWeight, 0.0, .45);
  Vector result(base.size());
  for (std::size_t i = 0; i < base.size(); ++i) {
    const double derived = detail::clamp(
        .34 * features.values.at("pace_turn")[i] +
        .24 * features.values.at("pace_stability")[i] +
        .22 * features.values.at("fischer_turn")[i] +
        .10 * paceType[i] + .10 * fischerType[i], 0.0, 1.0);
    result[i] = (1.0 - weight) * base[i] + weight * derived;
  }
  return result;
}

std::optional<Vector> advancedEvidence(const Features &features) {
  if (!features.values.contains("scale_space"))
    return std::nullopt;
  Vector result(features.values.at("scale_space").size());
  for (std::size_t i = 0; i < result.size(); ++i)
    result[i] = detail::clamp(
        .28 * features.values.at("scale_space")[i] +
        .17 * features.values.at("scale_stability")[i] +
        .20 * features.values.at("incosin_phase")[i] +
        .10 * features.values.at("incosin_stability")[i] +
        .17 * features.values.at("change_point")[i] +
        .08 * features.values.at("change_stability")[i], 0.0, 1.0);
  return result;
}

double round3(double value) {
  return std::nearbyint(value * 1000.0) / 1000.0;
}

std::vector<BoundaryCandidate> uniqueCandidates(std::vector<BoundaryCandidate> candidates,
                                                int maximum) {
  std::map<double, BoundaryCandidate> byDepth;
  for (const auto &candidate : candidates) {
    const double key = round3(candidate.depth);
    auto found = byDepth.find(key);
    if (found == byDepth.end()) {
      byDepth[key] = candidate;
    } else if (candidate.boundaryScore > found->second.boundaryScore) {
      found->second = candidate;
    }
  }
  std::vector<BoundaryCandidate> retained;
  for (const auto &[key, candidate] : byDepth)
    retained.push_back(candidate);
  std::stable_sort(retained.begin(), retained.end(), [](const auto &left, const auto &right) {
    return left.boundaryScore > right.boundaryScore;
  });
  if (retained.size() > static_cast<std::size_t>(maximum))
    retained.resize(static_cast<std::size_t>(maximum));
  std::sort(retained.begin(), retained.end(), [](const auto &left, const auto &right) {
    return left.depth < right.depth;
  });
  return retained;
}

std::vector<int> topIndices(const Vector &values, const std::vector<int> &valid, int count) {
  std::vector<int> selected = valid;
  std::stable_sort(selected.begin(), selected.end(), [&](int left, int right) {
    return values[static_cast<std::size_t>(left)] > values[static_cast<std::size_t>(right)];
  });
  if (selected.size() > static_cast<std::size_t>(count))
    selected.resize(static_cast<std::size_t>(count));
  std::sort(selected.begin(), selected.end());
  return selected;
}

std::optional<Vector> globalWarp(const SequenceInput &input, const SequenceConfig &config) {
  const auto &target = input.target;
  const auto &reference = input.reference;
  std::vector<Vector> leftFeatures;
  std::vector<Vector> rightFeatures;
  const std::vector<std::string> channels{"GR", "DT", "RHOB", "NPHI", "RES_DEEP", "RES_SHALLOW"};
  for (const auto &channel : channels) {
    if (!target.channels.contains(channel) || !reference.curve.channels.contains(channel))
      continue;
    const auto referenceRow = referenceProfile(reference, channel, reference.formationTop,
                                               reference.formationBottom, config.globalWarpPoints);
    const auto targetRows = sampleIntervals(target, channel, {input.topMd}, {input.bottomMd},
                                            config.globalWarpPoints);
    if (!referenceRow || targetRows.empty())
      continue;
    std::size_t valid = 0;
    for (double value : targetRows.front())
      if (detail::finite(value))
        ++valid;
    if (valid < .85 * static_cast<double>(config.globalWarpPoints))
      continue;
    auto left = standardizedProfile(*referenceRow);
    auto right = standardizedProfile(fillByIndex(targetRows.front()));
    const auto leftGradient = gradient(left);
    const auto rightGradient = gradient(right);
    const double weight = channel == "GR" ? 1.6 : .8;
    for (std::size_t i = 0; i < left.size(); ++i) {
      leftFeatures.push_back({weight * left[i], .65 * weight * leftGradient[i]});
      rightFeatures.push_back({weight * right[i], .65 * weight * rightGradient[i]});
    }
  }
  if (leftFeatures.empty() || leftFeatures.size() != rightFeatures.size())
    return std::nullopt;
  const int n = static_cast<int>(leftFeatures.size());
  const int m = static_cast<int>(rightFeatures.size());
  const int band = std::max(std::abs(n - m),
      static_cast<int>(std::ceil(std::max(n, m) * config.globalWarpBandFraction)));
  Matrix cost(static_cast<std::size_t>(n + 1), Vector(static_cast<std::size_t>(m + 1), kInf));
  std::vector<std::vector<int>> predecessor(static_cast<std::size_t>(n + 1),
                                            std::vector<int>(static_cast<std::size_t>(m + 1), 0));
  cost[0][0] = 0.0;
  for (int i = 1; i <= n; ++i) {
    const int start = std::max(1, i - band);
    const int stop = std::min(m, i + band);
    for (int j = start; j <= stop; ++j) {
      double local = 0.0;
      for (std::size_t k = 0; k < leftFeatures.front().size(); ++k)
        local += std::abs(leftFeatures[static_cast<std::size_t>(i - 1)][k] -
                          rightFeatures[static_cast<std::size_t>(j - 1)][k]);
      local /= static_cast<double>(leftFeatures.front().size());
      const double choices[3]{cost[static_cast<std::size_t>(i - 1)][static_cast<std::size_t>(j - 1)],
          cost[static_cast<std::size_t>(i - 1)][static_cast<std::size_t>(j)] + .035,
          cost[static_cast<std::size_t>(i)][static_cast<std::size_t>(j - 1)] + .035};
      const int move = static_cast<int>(std::min_element(choices, choices + 3) - choices);
      cost[static_cast<std::size_t>(i)][static_cast<std::size_t>(j)] = local + choices[move];
      predecessor[static_cast<std::size_t>(i)][static_cast<std::size_t>(j)] = move;
    }
  }
  if (!std::isfinite(cost[static_cast<std::size_t>(n)][static_cast<std::size_t>(m)]))
    return std::nullopt;
  std::vector<std::pair<int, int>> path;
  int i = n, j = m;
  while (i > 0 && j > 0) {
    path.emplace_back(i - 1, j - 1);
    const int move = predecessor[static_cast<std::size_t>(i)][static_cast<std::size_t>(j)];
    if (move == 0) { --i; --j; }
    else if (move == 1) { --i; }
    else { --j; }
  }
  std::reverse(path.begin(), path.end());
  auto cycles = input.reference.cycles;
  std::sort(cycles.begin(), cycles.end(), [](const auto &left, const auto &right) {
    return left.top < right.top;
  });
  Vector mapped{input.topMd};
  const double referenceThickness = reference.formationBottom - reference.formationTop;
  for (std::size_t index = 1; index < cycles.size(); ++index) {
    const double relative = detail::clamp((cycles[index].top - reference.formationTop) /
                                          referenceThickness, 0.0, 1.0);
    const int referenceIndex = static_cast<int>(std::nearbyint(relative * (n - 1)));
    std::vector<int> exact;
    for (const auto &[left, right] : path)
      if (left == referenceIndex)
        exact.push_back(right);
    int targetIndex = 0;
    if (!exact.empty()) {
      std::sort(exact.begin(), exact.end());
      targetIndex = static_cast<int>(std::nearbyint(detail::median([&] {
        Vector values; for (int value : exact) values.push_back(value); return values;
      }())));
    } else {
      targetIndex = std::min_element(path.begin(), path.end(), [&](const auto &left, const auto &right) {
        return std::abs(left.first - referenceIndex) < std::abs(right.first - referenceIndex);
      })->second;
    }
    const double fraction = static_cast<double>(targetIndex) / static_cast<double>(m - 1);
    mapped.push_back(input.topMd + fraction * (input.bottomMd - input.topMd));
  }
  mapped.push_back(input.bottomMd);
  for (std::size_t index = 1; index < mapped.size(); ++index)
    if (mapped[index] <= mapped[index - 1])
      return std::nullopt;
  return mapped;
}

std::vector<std::vector<BoundaryCandidate>> candidateGroups(
    const Vector &grid, const Features &features, const std::vector<SequenceCycle> &cycles,
    double referenceTop, double referenceBottom, double targetTop, double targetBottom,
    const std::optional<Vector> &warped, bool conservative, const SequenceConfig &config,
    std::vector<int> *advancedCounts) {
  std::vector<std::vector<BoundaryCandidate>> groups;
  groups.push_back({{targetTop, 1.0, 1.0, 1.0}});
  const double targetThickness = targetBottom - targetTop;
  const double referenceThickness = referenceBottom - referenceTop;
  const auto advanced = advancedEvidence(features);
  for (std::size_t boundary = 1; boundary < cycles.size(); ++boundary) {
    const double relative = detail::clamp((cycles[boundary].top - referenceTop) / referenceThickness,
                                          0.0, 1.0);
    const double projected = targetTop + relative * targetThickness;
    const double warp = warped ? (*warped)[boundary] : projected;
    const auto expectedType = expectedBoundaryType(cycles[boundary - 1], cycles[boundary]);
    const auto evidence = evidenceForType(features, expectedType, config);
    const double halfWindow = std::max(config.minimumCandidateWindowM,
                                       targetThickness * config.candidateWindowRatio);
    const double roomTop = targetTop + boundary * config.minimumSequenceThicknessM;
    const double roomBottom = targetBottom - (cycles.size() - boundary) * config.minimumSequenceThicknessM;
    std::vector<int> valid;
    for (std::size_t i = 0; i < grid.size(); ++i)
      if (grid[i] >= roomTop && grid[i] <= roomBottom)
        valid.push_back(static_cast<int>(i));
    Vector joint(grid.size()), globalJoint(grid.size());
    const double evidenceWeight = conservative ? .60 : .76;
    for (std::size_t i = 0; i < grid.size(); ++i) {
      const double position = std::exp(-std::abs(grid[i] - projected) /
                                        std::max(20.0, halfWindow * .75));
      joint[i] = evidenceWeight * evidence[i] + (1.0 - evidenceWeight) * position;
      globalJoint[i] = conservative ? .74 * evidence[i] + .26 * position
                                    : .88 * evidence[i] + .12 * position;
    }
    std::vector<BoundaryCandidate> candidates;
    std::vector<int> local;
    for (int index : valid)
      if (std::abs(grid[static_cast<std::size_t>(index)] - projected) <= halfWindow)
        local.push_back(index);
    for (int index : topIndices(joint, local, config.localCandidateCount))
      candidates.push_back({grid[static_cast<std::size_t>(index)], evidence[static_cast<std::size_t>(index)],
          std::exp(-std::abs(grid[static_cast<std::size_t>(index)] - projected) / std::max(20.0, halfWindow * .75)),
          joint[static_cast<std::size_t>(index)]});
    for (int index : topIndices(globalJoint, valid, config.globalCandidateCount))
      candidates.push_back({grid[static_cast<std::size_t>(index)], evidence[static_cast<std::size_t>(index)],
          std::exp(-std::abs(grid[static_cast<std::size_t>(index)] - projected) / std::max(20.0, halfWindow * .75)),
          globalJoint[static_cast<std::size_t>(index)]});
    const auto addAnchor = [&](double depth) {
      const auto it = std::min_element(grid.begin(), grid.end(), [&](double left, double right) {
        return std::abs(left - depth) < std::abs(right - depth);
      });
      const std::size_t index = static_cast<std::size_t>(it - grid.begin());
      if (grid[index] >= roomTop && grid[index] <= roomBottom)
        candidates.push_back({grid[index], evidence[index],
            std::exp(-std::abs(grid[index] - projected) / std::max(20.0, halfWindow * .75)),
            joint[index]});
    };
    addAnchor(projected);
    addAnchor(warp);
    if (candidates.empty())
      throw std::runtime_error("no usable internal boundary candidate");
    auto retained = uniqueCandidates(std::move(candidates), config.maximumCandidatesPerBoundary);
    int advancedAdded = 0;
    if (advanced && config.advancedCandidateCount > 0) {
      std::vector<double> depths;
      for (const auto &candidate : retained)
        depths.push_back(round3(candidate.depth));
      auto ranked = valid;
      std::stable_sort(ranked.begin(), ranked.end(), [&](int left, int right) {
        return (*advanced)[static_cast<std::size_t>(left)] > (*advanced)[static_cast<std::size_t>(right)];
      });
      for (int index : ranked) {
        const double key = round3(grid[static_cast<std::size_t>(index)]);
        if (std::find(depths.begin(), depths.end(), key) != depths.end())
          continue;
        const double weight = detail::clamp(config.advancedCandidateWeight, 0.0, .25);
        retained.push_back({grid[static_cast<std::size_t>(index)],
            (1.0 - weight) * evidence[static_cast<std::size_t>(index)] + weight * (*advanced)[static_cast<std::size_t>(index)],
            std::exp(-std::abs(grid[static_cast<std::size_t>(index)] - projected) / std::max(20.0, halfWindow * .75)),
            (1.0 - weight) * joint[static_cast<std::size_t>(index)] + weight * (*advanced)[static_cast<std::size_t>(index)]});
        depths.push_back(key);
        ++advancedAdded;
        if (retained.size() >= static_cast<std::size_t>(
                config.maximumCandidatesPerBoundary + config.advancedCandidateCount))
          break;
      }
    }
    if (advancedCounts)
      advancedCounts->push_back(advancedAdded);
    if (warped) {
      const double weight = detail::clamp(config.globalWarpPositionWeight, 0.0, .45);
      const double scale = std::max(15.0, halfWindow * .55);
      for (auto &candidate : retained)
        candidate.boundaryScore = (1.0 - weight) * candidate.boundaryScore +
            weight * std::exp(-std::abs(candidate.depth - warp) / scale);
    }
    std::sort(retained.begin(), retained.end(), [](const auto &left, const auto &right) {
      return left.depth < right.depth;
    });
    groups.push_back(std::move(retained));
  }
  groups.push_back({{targetBottom, 1.0, 1.0, 1.0}});
  return groups;
}


} // namespace paleo::stratigraphy_web::detail

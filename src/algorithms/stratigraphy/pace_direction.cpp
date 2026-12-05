// 层：数据
#include "pace_direction.h"
#include "internal.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>
#include <tuple>

namespace paleo::stratigraphy_web {
namespace {

constexpr double kNaN = std::numeric_limits<double>::quiet_NaN();

void finiteSorted(const std::vector<double> &depth, const std::vector<double> &values,
                  std::vector<double> &outDepth, std::vector<double> &outValues) {
  std::vector<std::tuple<double, double>> rows;
  for (std::size_t i = 0; i < depth.size(); ++i)
    if (detail::finite(depth[i]) && detail::finite(values[i]))
      rows.emplace_back(depth[i], values[i]);
  std::stable_sort(rows.begin(), rows.end(), [](const auto &left, const auto &right) {
    return std::get<0>(left) < std::get<0>(right);
  });
  outDepth.clear();
  outValues.clear();
  for (const auto &[z, value] : rows)
    if (outDepth.empty() || z - outDepth.back() > 1e-9) {
      outDepth.push_back(z);
      outValues.push_back(value);
    }
}

std::tuple<double, double, int> rawCoverageAndGap(const std::vector<double> &rawDepth,
                                                   double top, double bottom,
                                                   double maximumGap) {
  std::vector<double> raw;
  bool sorted = !rawDepth.empty() && std::all_of(rawDepth.begin(), rawDepth.end(),
                                                       [](double value) { return detail::finite(value); });
  if (sorted) {
    for (std::size_t i = 1; i < rawDepth.size(); ++i)
      if (!(rawDepth[i] > rawDepth[i - 1]))
        sorted = false;
  }
  if (sorted) {
    const auto left = std::lower_bound(rawDepth.begin(), rawDepth.end(), top);
    const auto right = std::upper_bound(rawDepth.begin(), rawDepth.end(), bottom);
    raw.assign(left, right);
  } else {
    for (double value : rawDepth)
      if (detail::finite(value) && value >= top && value <= bottom)
        raw.push_back(value);
    std::sort(raw.begin(), raw.end());
    raw.erase(std::unique(raw.begin(), raw.end()), raw.end());
  }
  if (raw.empty())
    return {0.0, bottom - top, 0};

  std::vector<double> gaps;
  gaps.reserve(raw.size() + 1);
  gaps.push_back(raw.front() - top);
  for (std::size_t i = 1; i < raw.size(); ++i)
    gaps.push_back(raw[i] - raw[i - 1]);
  gaps.push_back(bottom - raw.back());
  const double observedMaximumGap = *std::max_element(gaps.begin(), gaps.end());
  std::vector<double> positive;
  for (std::size_t i = 1; i < raw.size(); ++i)
    if (raw[i] - raw[i - 1] <= maximumGap)
      positive.push_back(raw[i] - raw[i - 1]);
  const double nominal = positive.empty() ? maximumGap : detail::median(positive);
  double missing = 0.0;
  for (double gap : gaps)
    missing += std::max(0.0, gap - std::max(1e-6, nominal));
  const double coverage = detail::clamp(
      1.0 - missing / std::max(1e-6, bottom - top), 0.0, 1.0);
  return {coverage, observedMaximumGap, static_cast<int>(raw.size())};
}

double robustLinearSlope(const std::vector<double> &depth,
                         const std::vector<double> &values) {
  if (depth.size() < 4 || depth.back() <= depth.front())
    return kNaN;
  const int bins = std::min<int>(9, static_cast<int>(depth.size() + 1));
  std::vector<double> centers;
  std::vector<double> medians;
  for (int i = 0; i + 1 < bins; ++i) {
    const double edge0 = depth.front() + (depth.back() - depth.front()) * i / (bins - 1);
    const double edge1 = depth.front() + (depth.back() - depth.front()) * (i + 1) / (bins - 1);
    std::vector<double> selectedDepth;
    std::vector<double> selectedValues;
    for (std::size_t j = 0; j < depth.size(); ++j) {
      const bool inside = depth[j] >= edge0 &&
                          (i + 2 == bins ? depth[j] <= edge1 : depth[j] < edge1);
      if (inside) {
        selectedDepth.push_back(depth[j]);
        selectedValues.push_back(values[j]);
      }
    }
    if (!selectedValues.empty()) {
      centers.push_back(detail::median(selectedDepth));
      medians.push_back(detail::median(selectedValues));
    }
  }
  if (centers.size() < 3)
    return kNaN;
  const double center = detail::mean(centers);
  const double average = detail::mean(medians);
  double numerator = 0.0;
  double denominator = 0.0;
  for (std::size_t i = 0; i < centers.size(); ++i) {
    numerator += (centers[i] - center) * (medians[i] - average);
    denominator += (centers[i] - center) * (centers[i] - center);
  }
  return denominator > 0.0 ? numerator / denominator : kNaN;
}

double medianAbsoluteDeviation(const std::vector<double> &input) {
  const auto finite = detail::finiteValues(input);
  if (finite.empty())
    return kNaN;
  const double center = detail::median(finite);
  std::vector<double> deviations;
  deviations.reserve(finite.size());
  for (double value : finite)
    deviations.push_back(std::abs(value - center));
  return 1.4826 * detail::median(deviations);
}

PaceIntervalDirection emptyResult(double coverage, double maximumGap, int rawCount) {
  PaceIntervalDirection result;
  result.lowerMedian = kNaN;
  result.upperMedian = kNaN;
  result.topMinusBottomDelta = kNaN;
  result.slopeVersusMd = kNaN;
  result.monotonicDirectionFraction = kNaN;
  result.noiseMad = kNaN;
  result.rawCoverage = coverage;
  result.maximumRawGapM = maximumGap;
  result.rawPointCount = rawCount;
  return result;
}

} // namespace

PaceIntervalDirection paceIntervalDirection(const std::vector<double> &depth,
                                            const std::vector<double> &values,
                                            double topMd, double bottomMd,
                                            const std::vector<double> &rawDepth,
                                            double maximumGapM,
                                            double edgeFraction) {
  if (depth.size() != values.size())
    throw std::invalid_argument("depth and values size mismatch");
  if (!detail::finite(topMd) || !detail::finite(bottomMd) || bottomMd <= topMd)
    throw std::invalid_argument("bottomMd must be deeper than topMd");
  if (!(maximumGapM > 0.0) || !detail::finite(maximumGapM))
    throw std::invalid_argument("maximumGapM must be positive and finite");

  std::vector<double> localDepth;
  std::vector<double> local;
  bool sorted = !depth.empty() && std::all_of(depth.begin(), depth.end(),
                                                   [](double value) { return detail::finite(value); });
  if (sorted) {
    for (std::size_t i = 1; i < depth.size(); ++i)
      if (!(depth[i] > depth[i - 1]))
        sorted = false;
  }
  if (sorted) {
    const auto left = std::lower_bound(depth.begin(), depth.end(), topMd);
    const auto right = std::upper_bound(depth.begin(), depth.end(), bottomMd);
    for (auto it = left; it != right; ++it) {
      const std::size_t index = static_cast<std::size_t>(it - depth.begin());
      if (detail::finite(values[index])) {
        localDepth.push_back(*it);
        local.push_back(values[index]);
      }
    }
  } else {
    std::vector<double> sortedDepth;
    std::vector<double> sortedValues;
    finiteSorted(depth, values, sortedDepth, sortedValues);
    for (std::size_t i = 0; i < sortedDepth.size(); ++i)
      if (sortedDepth[i] >= topMd && sortedDepth[i] <= bottomMd) {
        localDepth.push_back(sortedDepth[i]);
        local.push_back(sortedValues[i]);
      }
  }

  const auto &rawAxis = rawDepth.empty() ? depth : rawDepth;
  const auto [coverage, maximumGap, rawCount] =
      rawCoverageAndGap(rawAxis, topMd, bottomMd, maximumGapM);
  if (local.size() < 8)
    return emptyResult(coverage, maximumGap, rawCount);

  const double span = bottomMd - topMd;
  const double edge = std::max(1e-6, span * detail::clamp(edgeFraction, 0.10, 0.35));
  std::vector<double> upper;
  std::vector<double> lower;
  for (std::size_t i = 0; i < local.size(); ++i) {
    if (localDepth[i] >= topMd && localDepth[i] <= topMd + edge)
      upper.push_back(local[i]);
    if (localDepth[i] >= bottomMd - edge && localDepth[i] <= bottomMd)
      lower.push_back(local[i]);
  }
  if (upper.size() < 3 || lower.size() < 3)
    return emptyResult(coverage, maximumGap, rawCount);

  const double upperMedian = detail::median(upper);
  const double lowerMedian = detail::median(lower);
  const double delta = upperMedian - lowerMedian;
  const double slope = robustLinearSlope(localDepth, local);
  const double localMedian = detail::median(local);
  const double localDepthMedian = detail::median(localDepth);
  std::vector<double> residual;
  residual.reserve(local.size());
  for (std::size_t i = 0; i < local.size(); ++i)
    residual.push_back(local[i] - (detail::finite(slope)
        ? localMedian + slope * (localDepth[i] - localDepthMedian)
        : localMedian));
  double noise = medianAbsoluteDeviation(residual);
  if (!detail::finite(noise) || noise < 1e-8) {
    std::vector<double> differences;
    for (std::size_t i = 1; i < local.size(); ++i)
      differences.push_back(local[i] - local[i - 1]);
    noise = std::max(1e-8, medianAbsoluteDeviation(differences));
  }
  const double snr = std::abs(delta) / std::max(1e-8, noise);
  const int rawDirection = delta > 0.0 ? 1 : delta < 0.0 ? -1 : 0;
  const int slopeDirection = slope < 0.0 ? 1 : slope > 0.0 ? -1 : 0;
  std::vector<double> differences;
  for (std::size_t i = 1; i < local.size(); ++i)
    differences.push_back(local[i] - local[i - 1]);
  const double differenceTolerance =
      std::max(1e-10, 0.10 * medianAbsoluteDeviation(differences));
  std::vector<double> informative;
  for (double difference : differences)
    if (std::abs(difference) > differenceTolerance)
      informative.push_back(difference);
  double monotonicFraction = 0.5;
  if (rawDirection != 0 && !informative.empty()) {
    int positive = 0;
    for (double value : informative)
      if (-value * rawDirection > 0.0)
        ++positive;
    monotonicFraction = static_cast<double>(positive) / static_cast<double>(informative.size());
  }
  const double signAgreement = rawDirection != 0 && rawDirection == slopeDirection ? 1.0 : 0.45;
  const double coverageQuality = detail::clamp((coverage - 0.60) / 0.35, 0.0, 1.0);
  const double gapQuality = maximumGap <= maximumGapM + 1e-9 ? 1.0 : 0.0;
  const double signalQuality = detail::clamp((snr - 0.50) / 1.50, 0.0, 1.0);
  const double monotonicQuality = detail::clamp((monotonicFraction - 0.50) / 0.35, 0.0, 1.0);
  const double reliability = gapQuality * coverageQuality * signalQuality *
                             (0.55 * signAgreement + 0.45 * monotonicQuality);

  PaceIntervalDirection result;
  result.direction = reliability > 0.0 ? rawDirection : 0;
  result.lowerMedian = lowerMedian;
  result.upperMedian = upperMedian;
  result.topMinusBottomDelta = delta;
  result.slopeVersusMd = slope;
  result.monotonicDirectionFraction = monotonicFraction;
  result.noiseMad = noise;
  result.directionSignalToNoise = snr;
  result.directionStrength = std::tanh(snr / 2.0);
  result.directionReliability = detail::clamp(reliability, 0.0, 1.0);
  result.rawCoverage = coverage;
  result.maximumRawGapM = maximumGap;
  result.rawPointCount = rawCount;
  return result;
}

} // namespace paleo::stratigraphy_web

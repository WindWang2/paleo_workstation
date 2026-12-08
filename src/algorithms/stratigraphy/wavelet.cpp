// 层：数据
#include "wavelet.h"
#include "filters.h"
#include "internal.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>

namespace paleo::stratigraphy_web {
namespace {

constexpr double kNaN = std::numeric_limits<double>::quiet_NaN();
constexpr int kWavefunPoints = 4096;  // PyWavelets cwt precision=12

// PyWavelets ContinuousWavelet('mexh').wavefun(12): analytic Mexican hat on the
// inclusive linspace grid over the support [-8, 8].
const std::vector<double> &mexhGridX() {
  static const std::vector<double> grid = [] {
    std::vector<double> x(kWavefunPoints);
    const double step = 16.0 / static_cast<double>(kWavefunPoints - 1);
    for (int i = 0; i < kWavefunPoints; ++i)
      x[static_cast<std::size_t>(i)] = -8.0 + step * static_cast<double>(i);
    x.back() = 8.0;
    return x;
  }();
  return grid;
}

// integrate_wavelet('mexh', precision=12): rectangle-rule cumulative integral.
const std::vector<double> &mexhIntPsi() {
  static const std::vector<double> values = [] {
    const auto &x = mexhGridX();
    const double step = x[1] - x[0];
    std::vector<double> psi(x.size());
    for (std::size_t i = 0; i < x.size(); ++i) {
      const double v = x[i];
      psi[i] = (2.0 / (std::sqrt(3.0) * std::pow(3.14159265358979323846, 0.25))) *
               (1.0 - v * v) * std::exp(-v * v / 2.0);
    }
    std::vector<double> integrated(x.size());
    double cumulative = 0.0;
    for (std::size_t i = 0; i < psi.size(); ++i) {
      cumulative += psi[i];
      integrated[i] = cumulative * step;
    }
    return integrated;
  }();
  return values;
}

// Numpy pad mode='reflect' index mapping: mirrored about the edge samples without
// repeating them, repeated as needed for pads longer than the signal.
std::size_t reflectIndex(long long index, std::size_t size) {
  const long long n = static_cast<long long>(size);
  if (n == 1)
    return 0;
  const long long period = 2 * (n - 1);
  long long k = index % period;
  if (k < 0)
    k += period;
  return static_cast<std::size_t>(k < n ? k : period - k);
}

} // namespace

std::vector<std::vector<double>> cwtMexhConv(const std::vector<double> &signal,
                                             const std::vector<double> &scales) {
  if (signal.empty())
    return {};
  const auto &x = mexhGridX();
  const auto &intPsi = mexhIntPsi();
  const double step = x[1] - x[0];
  const double span = x.back() - x.front();
  const int waveletSize = static_cast<int>(intPsi.size());
  std::vector<std::vector<double>> out;
  out.reserve(scales.size());
  for (double scale : scales) {
    if (!std::isfinite(scale) || scale <= 0.0)
      throw std::invalid_argument("cwt scales must be positive and finite");
    // j = floor(arange(scale*span+1) / (scale*step)), clipped to the wavelet grid.
    std::vector<int> indices;
    const double stop = scale * span + 1.0;
    const double denominator = scale * step;
    for (double i = 0.0; i < stop; i += 1.0) {
      const int index = static_cast<int>(i / denominator);
      if (index < waveletSize)
        indices.push_back(index);
    }
    if (indices.empty())
      throw std::invalid_argument("cwt scale too small for the wavelet grid");
    // int_psi[j][::-1]
    std::vector<double> kernel(indices.size());
    for (std::size_t i = 0; i < indices.size(); ++i)
      kernel[i] = intPsi[static_cast<std::size_t>(indices[indices.size() - 1 - i])];
    // numpy full convolution of signal and kernel.
    const std::size_t n = signal.size();
    const std::size_t m = kernel.size();
    std::vector<double> conv(n + m - 1, 0.0);
    for (std::size_t i = 0; i < n; ++i)
      for (std::size_t k = 0; k < m; ++k)
        conv[i + k] += signal[i] * kernel[k];
    // coef = -sqrt(scale) * diff(conv)
    std::vector<double> coef(n + m - 2);
    const double factor = -std::sqrt(scale);
    for (std::size_t i = 0; i + 1 < conv.size(); ++i)
      coef[i] = factor * (conv[i + 1] - conv[i]);
    // Centered crop to the input length: d=(len(coef)-n)/2, floor/ceil edges.
    const double d = (static_cast<double>(coef.size()) - static_cast<double>(n)) / 2.0;
    if (d < 0.0)
      throw std::invalid_argument("cwt scale too small for the input length");
    const std::size_t left = static_cast<std::size_t>(std::floor(d));
    const std::size_t rightTrim = static_cast<std::size_t>(std::ceil(d));
    std::vector<double> row(n);
    for (std::size_t i = 0; i < n; ++i)
      row[i] = coef[left + i];
    (void)rightTrim;
    out.push_back(std::move(row));
  }
  return out;
}

double interpLinear(const std::vector<double> &x, const std::vector<double> &y,
                    double query) {
  if (x.empty() || x.size() != y.size())
    throw std::invalid_argument("interp requires equally sized nonempty axes");
  if (query <= x.front())
    return y.front();
  if (query >= x.back())
    return y.back();
  const auto upper = std::lower_bound(x.begin(), x.end(), query);
  std::size_t right = static_cast<std::size_t>(upper - x.begin());
  if (right < x.size() && x[right] == query)
    return y[right];
  const std::size_t leftIndex = right - 1;
  const double slope = (y[right] - y[leftIndex]) / (x[right] - x[leftIndex]);
  return y[leftIndex] + slope * (query - x[leftIndex]);
}

MultiscaleEvidence multiscaleWaveletEvidence(const std::vector<double> &depth,
                                             const std::vector<double> &gr,
                                             double top, double bottom) {
  if (depth.size() != gr.size())
    throw std::invalid_argument("depth and GR must have the same length");
  if (!std::isfinite(top) || !std::isfinite(bottom) || !(bottom > top))
    throw std::invalid_argument("multiscale requires a finite ordered interval");

  // uniform_runs: 0.5 m grid, interpolation inside contiguous observations only,
  // gaps wider than 2 m break interpolation segments.
  constexpr double step = 0.5;
  constexpr double maxGap = 2.0;
  const int gridCount = static_cast<int>(std::floor((bottom - top) / step)) + 1;
  std::vector<double> grid(static_cast<std::size_t>(gridCount));
  for (int i = 0; i < gridCount; ++i)
    grid[static_cast<std::size_t>(i)] = top + static_cast<double>(i) * step;
  std::vector<double> signal(grid.size(), kNaN);
  std::vector<std::pair<std::size_t, std::size_t>> segments;
  std::size_t begin = 0;
  while (begin < depth.size()) {
    std::size_t end = begin;
    while (end + 1 < depth.size() && depth[end + 1] - depth[end] <= maxGap)
      ++end;
    segments.push_back({begin, end});
    begin = end + 1;
  }
  for (const auto &[first, last] : segments) {
    if (last <= first)
      continue;
    std::vector<double> xs, ys;
    for (std::size_t i = first; i <= last; ++i) {
      xs.push_back(depth[i]);
      ys.push_back(gr[i]);
    }
    for (std::size_t g = 0; g < grid.size(); ++g)
      if (grid[g] >= depth[first] && grid[g] <= depth[last])
        signal[g] = interpLinear(xs, ys, grid[g]);
  }
  std::vector<std::vector<std::size_t>> runs;
  for (std::size_t g = 0; g < grid.size();) {
    if (!detail::finite(signal[g])) {
      ++g;
      continue;
    }
    std::size_t end = g;
    while (end + 1 < grid.size() && detail::finite(signal[end + 1]))
      ++end;
    if (end - g + 1 >= 3) {
      std::vector<std::size_t> run;
      for (std::size_t i = g; i <= end; ++i)
        run.push_back(i);
      runs.push_back(std::move(run));
    }
    g = end + 1;
  }

  // z normalization over finite grid samples.
  const auto finiteValues = detail::finiteValues(signal);
  std::vector<double> z(signal.size(), kNaN);
  if (!finiteValues.empty()) {
    const double med = detail::median(finiteValues);
    const double span = detail::quantile(finiteValues, 0.95) -
                        detail::quantile(finiteValues, 0.05);
    for (std::size_t i = 0; i < signal.size(); ++i)
      z[i] = span > 1e-15 ? (signal[i] - med) / span : 0.0;
  }

  const std::vector<double> scales{2.0, 4.0, 8.0, 16.0};
  const std::size_t scaleCount = scales.size();
  const std::size_t n = grid.size();
  std::vector<std::vector<double>> signedCoeff(scaleCount, std::vector<double>(n, kNaN));
  std::vector<std::vector<char>> validity(scaleCount, std::vector<char>(n, 0));
  std::vector<std::vector<double>> persistence(scaleCount, std::vector<double>(n, 0.0));
  std::vector<std::vector<double>> amplitude(scaleCount, std::vector<double>(n, 0.0));

  const int pad = static_cast<int>(std::ceil(8.0 * scales.back()));
  for (const auto &run : runs) {
    const std::size_t runLength = run.size();
    std::vector<double> padded(runLength + 2 * static_cast<std::size_t>(pad));
    for (std::size_t i = 0; i < padded.size(); ++i) {
      const long long source = static_cast<long long>(i) - pad;
      padded[i] = z[run[reflectIndex(source, runLength)]];
    }
    const auto coeff = cwtMexhConv(padded, scales);
    for (std::size_t s = 0; s < scaleCount; ++s) {
      std::vector<double> cropped(runLength);
      for (std::size_t i = 0; i < runLength; ++i)
        cropped[i] = coeff[s][static_cast<std::size_t>(pad) + i];
      std::vector<double> magnitudes(runLength);
      for (std::size_t i = 0; i < runLength; ++i) {
        signedCoeff[s][run[i]] = cropped[i];
        magnitudes[i] = std::abs(cropped[i]);
        const double distance = static_cast<double>(std::min(i, runLength - 1 - i)) * step;
        validity[s][run[i]] = distance >= 5.0 * scales[s] * step ? 1 : 0;
      }
      // Peak persistence: scipy find_peaks local maxima, then a size-9 constant
      // maximum filter over the indicator vector.
      std::vector<char> indicator(runLength, 0);
      for (const auto &peak : findPeaks(magnitudes, 1, 0.0))
        if (peak.index >= 0 && static_cast<std::size_t>(peak.index) < runLength)
          indicator[static_cast<std::size_t>(peak.index)] = 1;
      constexpr int filterRadius = 4;  // scipy maximum_filter1d size=9, mode='constant'
      for (std::size_t i = 0; i < runLength; ++i) {
        double maximum = 0.0;
        for (int offset = -filterRadius; offset <= filterRadius; ++offset) {
          const long long position = static_cast<long long>(i) + offset;
          if (position < 0 || position >= static_cast<long long>(runLength))
            continue;
          maximum = std::max(maximum, static_cast<double>(indicator[static_cast<std::size_t>(position)]));
        }
        persistence[s][run[i]] = maximum;
      }
    }
  }

  // Amplitude normalization per scale across every valid grid sample.
  for (std::size_t s = 0; s < scaleCount; ++s) {
    std::vector<double> validMagnitudes;
    for (std::size_t i = 0; i < n; ++i)
      if (validity[s][i])
        validMagnitudes.push_back(std::abs(signedCoeff[s][i]));
    const double q = validMagnitudes.empty() ? 0.0 : detail::quantile(validMagnitudes, 0.90);
    if (q > 1e-15)
      for (std::size_t i = 0; i < n; ++i)
        if (validity[s][i])
          amplitude[s][i] = detail::clamp(std::abs(signedCoeff[s][i]) / q, 0.0, 3.0) / 3.0;
  }

  MultiscaleEvidence result;
  result.depth = grid;
  result.rawGrid = signal;
  result.feature.assign(n, 0.0);
  result.validScaleCount.assign(n, 0);
  result.contiguousRuns = static_cast<int>(runs.size());
  result.totalSamples = static_cast<int>(n);
  result.finiteRawSamples = static_cast<int>(finiteValues.size());
  result.scales = scales;
  for (std::size_t i = 0; i < n; ++i) {
    int valid = 0;
    double amplitudeSum = 0.0;
    double persistenceSum = 0.0;
    for (std::size_t s = 0; s < scaleCount; ++s) {
      if (!validity[s][i])
        continue;
      ++valid;
      amplitudeSum += amplitude[s][i];
      persistenceSum += persistence[s][i];
    }
    result.validScaleCount[i] = valid;
    const double count = static_cast<double>(std::max(valid, 1));
    result.feature[i] = 0.5 * amplitudeSum / count + 0.5 * persistenceSum / count;
    if (valid < 2)
      result.feature[i] = 0.0;
    else
      ++result.validTwoScaleSamples;
  }
  return result;
}

} // namespace paleo::stratigraphy_web

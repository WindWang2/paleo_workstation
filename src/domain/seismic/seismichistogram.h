// 层：数据
#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <limits>
#include <utility>
#include <vector>

namespace seismic {

enum class AmplitudeClipMode {
  P99 = 0,
  P98,
  P95,
  Rms3,
  PerSliceMax,
  Manual
};

struct SeismicAmplitudeStats {
  bool valid = false;
  bool bipolar = true;
  float minVal = -1.0f;
  float maxVal = 1.0f;
  float rms = 1.0f;
  float absP95 = 1.0f;
  float absP98 = 1.0f;
  float absP99 = 1.0f;
  float p01 = 0.0f;
  float p02 = 0.0f;
  float p05 = 0.0f;
  float p95 = 1.0f;
  float p98 = 1.0f;
  float p99 = 1.0f;
  float domMin = -1.0f;
  float domMax = 1.0f;
  std::array<float, 64> bins{};

  static float quantileSorted(const std::vector<float> &sorted, float q) {
    if (sorted.empty())
      return 0.0f;
    const float clamped = std::clamp(q, 0.0f, 1.0f);
    const std::size_t idx =
        static_cast<std::size_t>(clamped * static_cast<float>(sorted.size() - 1));
    return sorted[std::min(idx, sorted.size() - 1)];
  }

  static SeismicAmplitudeStats compute(const std::vector<const std::vector<float> *> &planes,
                                       bool bipolar = true,
                                       std::size_t maxSamples = 131072) {
    SeismicAmplitudeStats st;
    st.bipolar = bipolar;
    st.bins.fill(0.0f);

    std::size_t totalCount = 0;
    for (const auto *plane : planes) {
      if (plane)
        totalCount += plane->size();
    }
    if (totalCount == 0)
      return st;

    const std::size_t stride = std::max<std::size_t>(1, totalCount / std::max<std::size_t>(1, maxSamples));
    std::vector<float> samples;
    std::vector<float> absSamples;
    samples.reserve(std::min(totalCount, maxSamples + 64));
    if (bipolar)
      absSamples.reserve(std::min(totalCount, maxSamples + 64));

    float minV = std::numeric_limits<float>::max();
    float maxV = std::numeric_limits<float>::lowest();
    double sumSq = 0.0;
    std::size_t seen = 0;

    for (const auto *plane : planes) {
      if (!plane)
        continue;
      const auto &vals = *plane;
      for (std::size_t i = 0; i < vals.size(); ++i, ++seen) {
        if ((seen % stride) != 0)
          continue;
        const float v = vals[i];
        if (!std::isfinite(v))
          continue;
        minV = std::min(minV, v);
        maxV = std::max(maxV, v);
        sumSq += double(v) * double(v);
        samples.push_back(v);
        if (bipolar)
          absSamples.push_back(std::abs(v));
      }
    }
    if (samples.empty())
      return st;

    st.valid = true;
    st.minVal = minV;
    st.maxVal = maxV;
    st.rms = static_cast<float>(std::sqrt(sumSq / static_cast<double>(samples.size())));

    std::sort(samples.begin(), samples.end());
    st.p01 = quantileSorted(samples, 0.01f);
    st.p02 = quantileSorted(samples, 0.02f);
    st.p05 = quantileSorted(samples, 0.05f);
    st.p95 = quantileSorted(samples, 0.95f);
    st.p98 = quantileSorted(samples, 0.98f);
    st.p99 = quantileSorted(samples, 0.99f);

    const float absExtreme = std::max(std::abs(minV), std::abs(maxV));
    if (bipolar) {
      std::sort(absSamples.begin(), absSamples.end());
      st.absP95 = quantileSorted(absSamples, 0.95f);
      st.absP98 = quantileSorted(absSamples, 0.98f);
      st.absP99 = quantileSorted(absSamples, 0.99f);
      if (st.absP99 <= 1e-8f)
        st.absP99 = absExtreme > 1e-8f ? absExtreme : 1.0f;
      if (st.absP98 <= 1e-8f)
        st.absP98 = st.absP99;
      if (st.absP95 <= 1e-8f)
        st.absP95 = st.absP98;
      float half = std::max(st.absP99 * 1.35f, st.rms * 3.5f);
      if (half <= 1e-8f)
        half = absExtreme > 1e-8f ? absExtreme : 1.0f;
      st.domMin = -half;
      st.domMax = half;
    } else {
      st.absP95 = absExtreme;
      st.absP98 = absExtreme;
      st.absP99 = absExtreme;
      st.domMin = minV;
      st.domMax = (maxV > minV) ? maxV : minV + 1.0f;
    }

    const float span = std::max(1e-8f, st.domMax - st.domMin);
    float maxBin = 0.0f;
    for (float v : samples) {
      const float norm = (v - st.domMin) / span;
      const int idx = std::clamp(static_cast<int>(norm * 64.0f), 0, 63);
      st.bins[static_cast<std::size_t>(idx)] += 1.0f;
      maxBin = std::max(maxBin, st.bins[static_cast<std::size_t>(idx)]);
    }
    if (maxBin > 0.0f) {
      for (float &b : st.bins)
        b /= maxBin;
    }
    return st;
  }

  std::pair<float, float> rangeForMode(AmplitudeClipMode mode) const {
    float lo = -1.0f;
    float hi = 1.0f;
    if (bipolar) {
      float half = absP99;
      switch (mode) {
      case AmplitudeClipMode::P98:
        half = absP98;
        break;
      case AmplitudeClipMode::P95:
        half = absP95;
        break;
      case AmplitudeClipMode::Rms3:
        half = std::max(rms * 3.0f, 1e-6f);
        break;
      case AmplitudeClipMode::P99:
      case AmplitudeClipMode::PerSliceMax:
      case AmplitudeClipMode::Manual:
      default:
        half = absP99;
        break;
      }
      if (half < 1e-7f)
        half = 1.0f;
      lo = -half;
      hi = half;
    } else {
      switch (mode) {
      case AmplitudeClipMode::P98:
        lo = p02;
        hi = p98;
        break;
      case AmplitudeClipMode::P95:
        lo = p05;
        hi = p95;
        break;
      case AmplitudeClipMode::Rms3:
        lo = minVal;
        hi = maxVal;
        break;
      case AmplitudeClipMode::P99:
      case AmplitudeClipMode::PerSliceMax:
      case AmplitudeClipMode::Manual:
      default:
        lo = p01;
        hi = p99;
        break;
      }
      if (hi - lo < 1e-7f) {
        lo = minVal;
        hi = (maxVal - minVal >= 1e-7f) ? maxVal : minVal + 1.0f;
      }
    }
    return {lo, hi};
  }
};

} // namespace seismic

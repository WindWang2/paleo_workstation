// 层：数据
#include "sequence_refinement.h"
#include "wavelet.h"
#include "internal.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <stdexcept>

namespace paleo::stratigraphy_web {

double roundHalfEven12(double value) {
  if (!std::isfinite(value))
    return value;
  char buffer[64];
  std::snprintf(buffer, sizeof(buffer), "%.12f", value);
  return std::strtod(buffer, nullptr);
}

namespace {

struct FusedPath {
  std::vector<double> depths;
  std::vector<int> indices;
  double baseNormalized = 0.0;
  double finalScore = 0.0;
};

// dev0accuracy_wavelet_core.minmax
std::vector<double> minmax(const std::vector<double> &values) {
  std::vector<double> result(values.size(), 0.0);
  if (values.empty())
    return result;
  const auto [lowest, highest] = std::minmax_element(values.begin(), values.end());
  const double span = *highest - *lowest;
  if (span <= 1e-15)
    return result;
  for (std::size_t i = 0; i < values.size(); ++i)
    result[i] = (values[i] - *lowest) / span;
  return result;
}

} // namespace

SequenceRefinement refineSequencePath(const SequencePrediction &prediction,
                                      const CurveSeries &target,
                                      double waveletWeight) {
  SequenceRefinement result;
  result.weight = waveletWeight;
  std::vector<double> baseline;
  baseline.reserve(prediction.boundaries.size());
  for (const auto &boundary : prediction.boundaries)
    baseline.push_back(boundary.depth);
  result.depths = baseline;

  if (baseline.size() < 3 || prediction.censoringActive)
    return result;

  std::vector<const SequencePathHypothesis *> candidates;
  for (const auto &hypothesis : prediction.pathHypotheses)
    if (hypothesis.depths.size() == baseline.size() && std::isfinite(hypothesis.finalScore))
      candidates.push_back(&hypothesis);
  if (candidates.empty()) {
    result.reason = "no_path_alternatives";
    return result;
  }

  const auto gr = target.channels.find("GR");
  if (gr == target.channels.end())
    throw std::invalid_argument("refineSequencePath requires a GR channel");
  const auto evidence = multiscaleWaveletEvidence(target.depth, gr->second,
                                                  baseline.front(), baseline.back());
  result.contiguousRuns = evidence.contiguousRuns;
  result.validTwoScaleSamples = evidence.validTwoScaleSamples;
  result.totalSamples = evidence.totalSamples;
  result.finiteRawSamples = evidence.finiteRawSamples;

  std::vector<double> pool;
  for (const auto *hypothesis : candidates)
    for (std::size_t i = 1; i + 1 < hypothesis->depths.size(); ++i)
      pool.push_back(hypothesis->depths[i]);
  std::sort(pool.begin(), pool.end());
  pool.erase(std::unique(pool.begin(), pool.end()), pool.end());
  std::map<double, int> index;
  for (std::size_t i = 0; i < pool.size(); ++i)
    index[pool[i]] = static_cast<int>(i);
  std::vector<double> wavelet(pool.size());
  for (std::size_t i = 0; i < pool.size(); ++i)
    wavelet[i] = interpLinear(evidence.depth, evidence.feature, pool[i]);

  std::vector<double> scores;
  scores.reserve(candidates.size());
  for (const auto *hypothesis : candidates)
    scores.push_back(hypothesis->finalScore);
  const auto normalized = minmax(scores);

  std::vector<FusedPath> paths;
  paths.reserve(candidates.size());
  for (std::size_t i = 0; i < candidates.size(); ++i) {
    FusedPath path;
    path.depths = candidates[i]->depths;
    for (std::size_t j = 1; j + 1 < candidates[i]->depths.size(); ++j)
      path.indices.push_back(index.at(candidates[i]->depths[j]));
    path.baseNormalized = normalized[i];
    path.finalScore = candidates[i]->finalScore;
    paths.push_back(std::move(path));
  }

  // select_fused: auxiliary wavelet mean per path, then min over the fused key.
  const FusedPath *selected = nullptr;
  double selectedCombined = 0.0;
  double selectedRoundedScore = 0.0;
  for (const auto &path : paths) {
    double sum = 0.0;
    for (int i : path.indices)
      sum += wavelet[static_cast<std::size_t>(i)];
    const double auxiliary = path.indices.empty() ? 0.0
        : sum / static_cast<double>(path.indices.size());
    const double combined = roundHalfEven12(path.baseNormalized + waveletWeight * auxiliary);
    const double roundedScore = roundHalfEven12(path.finalScore);
    if (!selected) {
      selected = &path;
      selectedCombined = combined;
      selectedRoundedScore = roundedScore;
      continue;
    }
    // min key: (-combined, (-finalScore, depths)) — larger combined wins, then
    // larger final score, then lexicographically smaller depths.
    if (combined != selectedCombined) {
      if (combined > selectedCombined) {
        selected = &path;
        selectedCombined = combined;
        selectedRoundedScore = roundedScore;
      }
      continue;
    }
    if (roundedScore != selectedRoundedScore) {
      if (roundedScore > selectedRoundedScore) {
        selected = &path;
        selectedCombined = combined;
        selectedRoundedScore = roundedScore;
      }
      continue;
    }
    if (path.depths < selected->depths) {
      selected = &path;
      selectedCombined = combined;
      selectedRoundedScore = roundedScore;
    }
  }

  result.depths = selected->depths;
  result.changed = result.depths != baseline;
  result.selected = "current_runtime_paths_with_W1_wavelet_selector_primitives";
  result.pathCount = static_cast<int>(paths.size());
  return result;
}

} // namespace paleo::stratigraphy_web

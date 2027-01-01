// 层：数据
#include "sequence_internal.h"
#include "dtw.h"
#include "internal.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <numeric>
#include <optional>
#include <stdexcept>

namespace paleo::stratigraphy_web::detail {

Matrix sampleArrayIntervals(const Vector &depth, const Vector &values,
                            const Vector &tops, const Vector &bottoms, int points) {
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

double safeScale(const Matrix &values) {
  Vector finite;
  for (const auto &row : values)
    for (double value : row)
      if (detail::finite(value))
        finite.push_back(value);
  if (finite.size() < 2)
    return 1.0;
  return std::max(1e-8, detail::quantile(finite, .90) - detail::quantile(finite, .10));
}

std::vector<std::vector<Transition>> transitionMatrix(
    const std::vector<BoundaryCandidate> &previous,
    const std::vector<BoundaryCandidate> &current,
    const CurveSeries &targetCurve, const ReferenceWell &reference,
    const SequenceCycle &cycle, double expectedThickness,
    const Vector &targetGrid, const Features &targetFeatures,
    const Vector &referenceGrid, const Features &referenceFeatures,
    const SequenceConfig &config) {
  const std::size_t pairs = previous.size() * current.size();
  Vector tops(pairs), bottoms(pairs);
  for (std::size_t i = 0; i < previous.size(); ++i)
    for (std::size_t j = 0; j < current.size(); ++j) {
      const std::size_t index = i * current.size() + j;
      tops[index] = previous[i].depth;
      bottoms[index] = current[j].depth;
    }
  const auto referenceGr = referenceProfile(reference, "GR", cycle.top, cycle.bottom,
                                            config.profilePoints);
  const auto targetGr = sampleIntervals(targetCurve, "GR", tops, bottoms, config.profilePoints);
  if (!referenceGr || targetGr.empty())
    throw std::runtime_error("no usable GR profile for sequence transition");
  Vector coverage(targetGr.size(), 0.0);
  for (std::size_t i = 0; i < targetGr.size(); ++i) {
    std::size_t valid = 0;
    for (double value : targetGr[i])
      if (detail::finite(value))
        ++valid;
    coverage[i] = static_cast<double>(valid) / static_cast<double>(config.profilePoints);
  }
  auto segment = profileSimilarity(targetGr, *referenceGr);
  for (std::size_t i = 0; i < segment.size(); ++i)
    if (coverage[i] < .70)
      segment[i] = 0.0;

  std::vector<Vector> channelScores{segment};
  std::vector<double> channelWeights{2.0};
  if (targetFeatures.values.contains("PACE") && referenceFeatures.values.contains("PACE")) {
    for (const std::string &channel : {"PACE", "FISCHER"}) {
      const auto referenceDerived = sampleArrayIntervals(referenceGrid,
          referenceFeatures.values.at(channel), {cycle.top}, {cycle.bottom}, config.profilePoints);
      const auto targetDerived = sampleArrayIntervals(targetGrid,
          targetFeatures.values.at(channel), tops, bottoms, config.profilePoints);
      if (referenceDerived.empty() || targetDerived.empty())
        continue;
      Vector derivedCoverage(targetDerived.size(), 0.0);
      for (std::size_t i = 0; i < targetDerived.size(); ++i) {
        std::size_t valid = 0;
        for (double value : targetDerived[i])
          if (detail::finite(value))
            ++valid;
        derivedCoverage[i] = static_cast<double>(valid) / static_cast<double>(config.profilePoints);
      }
      auto score = profileSimilarity(targetDerived, fillByIndex(referenceDerived.front()));
      for (std::size_t i = 0; i < score.size(); ++i)
        if (derivedCoverage[i] < .70)
          score[i] = 0.0;
      channelScores.push_back(std::move(score));
      channelWeights.push_back(detail::clamp(config.derivedIntervalWeight, 0.0, .75));
    }
  }
  Vector weightedSegment(pairs, 0.0);
  double totalWeight = 0.0;
  for (std::size_t channel = 0; channel < channelScores.size(); ++channel) {
    totalWeight += channelWeights[channel];
    for (std::size_t i = 0; i < pairs; ++i)
      weightedSegment[i] += channelWeights[channel] * channelScores[channel][i];
  }
  for (double &value : weightedSegment)
    value /= std::max(1e-12, totalWeight);

  Vector dtw(pairs, 0.0);
  for (std::size_t i = 0; i < pairs; ++i)
    if (bottoms[i] - tops[i] >= config.minimumSequenceThicknessM)
      dtw[i] = dtwSimilarity(targetGr[i], *referenceGr, config.dtwBandFraction);
  const int edgeCount = std::max(2, config.profilePoints / 5);
  const double scale = safeScale(targetGr);
  Vector polarity(pairs, .5), duration(pairs, 0.0), boundary(pairs, 0.0), stretch(pairs, 0.0);
  for (std::size_t i = 0; i < previous.size(); ++i)
    for (std::size_t j = 0; j < current.size(); ++j) {
      const std::size_t index = i * current.size() + j;
      Vector topEdge, bottomEdge;
      for (int k = 0; k < edgeCount; ++k) {
        topEdge.push_back(targetGr[index][static_cast<std::size_t>(k)]);
        bottomEdge.push_back(targetGr[index][static_cast<std::size_t>(config.profilePoints - 1 - k)]);
      }
      const double delta = detail::median(fillByIndex(topEdge)) -
                           detail::median(fillByIndex(bottomEdge));
      const int observed = std::abs(delta) < .08 * scale ? 0 : delta > 0.0 ? 1 : -1;
      const int expected = cycle.sign > 0 ? 1 : cycle.sign < 0 ? -1 : 0;
      polarity[index] = observed == 0 ? .5 : expected == 0 ? .5 : observed == expected ? 1.0 : 0.0;
      stretch[index] = (bottoms[index] - tops[index]) /
                       std::max(config.minimumSequenceThicknessM, expectedThickness);
      duration[index] = std::exp(-std::abs(std::log(std::max(1e-8, stretch[index]))) / 1.15);
      boundary[index] = current[j].boundaryScore;
    }

  std::vector<std::vector<Transition>> result(previous.size(),
                                               std::vector<Transition>(current.size()));
  for (std::size_t i = 0; i < previous.size(); ++i)
    for (std::size_t j = 0; j < current.size(); ++j) {
      const std::size_t index = i * current.size() + j;
      if (bottoms[index] - tops[index] < config.minimumSequenceThicknessM)
        continue;
      const double total = config.segmentScoreWeight * weightedSegment[index] +
          config.dtwScoreWeight * dtw[index] +
          config.polarityScoreWeight * polarity[index] +
          config.durationScoreWeight * duration[index] +
          config.boundaryScoreWeight * boundary[index] +
          config.boundaryContextWeight * .5;
      result[i][j] = {true, total, weightedSegment[index], dtw[index], polarity[index],
                      duration[index], boundary[index], stretch[index]};
    }
  return result;
}

std::vector<Path> beamDynamicProgram(
    const std::vector<std::vector<BoundaryCandidate>> &groups,
    const std::vector<std::vector<std::vector<Transition>>> &matrices,
    const SequenceConfig &config,
    const std::vector<std::vector<std::vector<Transition>>> &terminalMatrices,
    double censorPenalty, double censoredBottom,
    std::vector<int> *retainedCounts) {
  std::vector<Path> paths{{0.0, {0}, {}, 0.0, -1, kNaN}};
  std::vector<Path> censoredFinished;
  for (std::size_t level = 0; level < matrices.size(); ++level) {
    std::vector<Path> proposals;
    for (const auto &path : paths) {
      const int previousIndex = path.indices.back();
      const double previousStretch = path.transitions.empty() ? 0.0 : path.transitions.back().stretchRatio;
      if (!terminalMatrices.empty() && level < terminalMatrices.size() &&
          !terminalMatrices[level].empty() && level + 1 < matrices.size()) {
        const auto &terminal = terminalMatrices[level][static_cast<std::size_t>(previousIndex)][0];
        if (terminal.valid) {
          double smooth = 0.0;
          if (!path.transitions.empty())
            smooth = config.stretchSmoothnessWeight *
                std::abs(std::log(std::max(1e-8, terminal.stretchRatio / previousStretch)));
          const int unmatched = static_cast<int>(matrices.size()) - static_cast<int>(level + 1);
          Path stopped = path;
          stopped.score += terminal.total - smooth +
              (1.0 - config.censorPenaltyScale) * censorPenalty * unmatched;
          stopped.indices.push_back(0);
          stopped.transitions.push_back(terminal);
          stopped.smoothPenaltyTotal += smooth;
          stopped.matchedSequenceCount = static_cast<int>(level + 1);
          stopped.censoredBottom = censoredBottom;
          censoredFinished.push_back(std::move(stopped));
        }
      }
      for (std::size_t currentIndex = 0; currentIndex < groups[level + 1].size(); ++currentIndex) {
        const auto &transition = matrices[level][static_cast<std::size_t>(previousIndex)][currentIndex];
        if (!transition.valid)
          continue;
        double smooth = 0.0;
        if (!path.transitions.empty())
          smooth = config.stretchSmoothnessWeight *
              std::abs(std::log(std::max(1e-8, transition.stretchRatio / previousStretch)));
        Path proposal = path;
        proposal.score += transition.total - smooth;
        proposal.indices.push_back(static_cast<int>(currentIndex));
        proposal.transitions.push_back(transition);
        proposal.smoothPenaltyTotal += smooth;
        proposals.push_back(std::move(proposal));
      }
    }
    if (proposals.empty()) {
      if (!censoredFinished.empty()) {
        // 当前层无可延续转移：上一 level 的 paths 缺层且无 censored 标记，
        // 不能作为完整路径返回，只保留已封口的 censoredFinished。
        paths.clear();
        break;
      }
      throw std::runtime_error("no ordered sequence path survived");
    }
    std::stable_sort(proposals.begin(), proposals.end(), [](const auto &left, const auto &right) {
      return left.score > right.score;
    });
    std::map<int, int> perTerminal;
    std::vector<Path> retained;
    const int limit = level + 1 == matrices.size() ? config.beamWidth
                                                    : config.pathsPerTerminalCandidate;
    for (const auto &proposal : proposals) {
      const int terminal = proposal.indices.back();
      if (perTerminal[terminal] >= limit)
        continue;
      ++perTerminal[terminal];
      retained.push_back(proposal);
      if (retained.size() >= static_cast<std::size_t>(config.beamWidth))
        break;
    }
    if (retainedCounts)
      retainedCounts->push_back(static_cast<int>(retained.size()));
    paths = std::move(retained);
  }
  paths.insert(paths.end(), censoredFinished.begin(), censoredFinished.end());
  std::stable_sort(paths.begin(), paths.end(), [](const auto &left, const auto &right) {
    return left.score > right.score;
  });
  return paths;
}

std::optional<Path> scoreFixedPath(
    const std::vector<int> &indices,
    const std::vector<std::vector<std::vector<Transition>>> &matrices,
    const SequenceConfig &config) {
  if (indices.size() != matrices.size() + 1)
    return std::nullopt;
  Path path{0.0, {indices.front()}, {}, 0.0, -1, kNaN};
  double previousStretch = 0.0;
  for (std::size_t level = 0; level < matrices.size(); ++level) {
    const auto &transition = matrices[level][static_cast<std::size_t>(indices[level])]
                                      [static_cast<std::size_t>(indices[level + 1])];
    if (!transition.valid)
      return std::nullopt;
    const double smooth = path.transitions.empty() ? 0.0
        : config.stretchSmoothnessWeight *
          std::abs(std::log(std::max(1e-8, transition.stretchRatio / previousStretch)));
    path.score += transition.total - smooth;
    path.indices.push_back(indices[level + 1]);
    path.transitions.push_back(transition);
    path.smoothPenaltyTotal += smooth;
    previousStretch = transition.stretchRatio;
  }
  return path;
}

void applyConservativeProjection(
    std::vector<Path> &paths,
    const std::vector<std::vector<BoundaryCandidate>> &groups,
    const std::vector<std::vector<std::vector<Transition>>> &matrices,
    const SequenceConfig &config) {
  std::vector<int> projectionIndices{0};
  for (std::size_t level = 1; level + 1 < groups.size(); ++level) {
    const auto &group = groups[level];
    std::size_t selected = 0;
    for (std::size_t i = 1; i < group.size(); ++i)
      if (group[i].positionScore > group[selected].positionScore)
        selected = i;
    projectionIndices.push_back(static_cast<int>(selected));
  }
  projectionIndices.push_back(0);
  if (auto projection = scoreFixedPath(projectionIndices, matrices, config)) {
    std::vector<Path> others;
    others.reserve(paths.size());
    for (auto &path : paths)
      if (path.indices != projection->indices)
        others.push_back(std::move(path));
    if (config.conservativeProjectionForcedTop) {
      const double baseline = std::max(paths.front().score, projection->score);
      projection->score = baseline;
      paths.clear();
      paths.push_back(std::move(*projection));
      paths.insert(paths.end(), std::make_move_iterator(others.begin()),
                   std::make_move_iterator(others.end()));
    } else {
      others.push_back(std::move(*projection));
      std::stable_sort(others.begin(), others.end(), [](const Path &left, const Path &right) {
        return left.score > right.score;
      });
      paths = std::move(others);
    }
  }
}

Vector pathProbabilities(const std::vector<Path> &paths, double temperature) {
  if (paths.empty())
    return {};
  const double maximum = paths.front().score;
  Vector weights(paths.size());
  double total = 0.0;
  for (std::size_t i = 0; i < paths.size(); ++i) {
    weights[i] = std::exp(detail::clamp((paths[i].score - maximum) /
                                       std::max(1e-6, temperature), -50.0, 0.0));
    total += weights[i];
  }
  for (double &weight : weights)
    weight /= total;
  return weights;
}


} // namespace paleo::stratigraphy_web::detail

namespace paleo::stratigraphy_web {

using namespace detail;

SequencePrediction predictInternalSequence(const SequenceInput &input,
                                           const SequenceConfig &config) {
  if (input.target.depth.empty() || input.reference.curve.depth.empty() ||
      input.reference.cycles.empty() || !(input.bottomMd > input.topMd))
    throw std::invalid_argument("invalid internal sequence input");
  auto cycles = input.reference.cycles;
  std::sort(cycles.begin(), cycles.end(), [](const auto &left, const auto &right) {
    return left.top < right.top;
  });
  Vector grid;
  for (double depth = input.topMd; depth < input.bottomMd; depth += config.gridStepM)
    grid.push_back(depth);
  grid.push_back(input.bottomMd);
  const auto targetGr = curveOnGrid(input.target, "GR", grid);
  if (!targetGr)
    throw std::runtime_error("insufficient target GR inside hard bounds");
  auto features = boundaryFeatures(*targetGr, config.gridStepM, config.boundaryScalesM);
  const auto targetDerived = derivedFeatures(*targetGr, config.gridStepM, config);
  for (const auto &[name, values] : targetDerived.values)
    features.values[name] = values;

  Vector referenceGrid;
  for (double depth = input.reference.formationTop; depth < input.reference.formationBottom;
       depth += config.gridStepM)
    referenceGrid.push_back(depth);
  referenceGrid.push_back(input.reference.formationBottom);
  const auto referenceGr = curveOnGrid(input.reference.curve, "GR", referenceGrid);
  const auto referenceDerived = referenceGr
      ? derivedFeatures(*referenceGr, config.gridStepM, config)
      : Features{};

  auto warped = globalWarp(input, config);
  const auto rawWarped = warped;
  bool conservative = false;
  if (warped) {
    Vector projected{input.topMd};
    const double referenceThickness = input.reference.formationBottom - input.reference.formationTop;
    for (std::size_t i = 1; i < cycles.size(); ++i)
      projected.push_back(input.topMd +
          (cycles[i].top - input.reference.formationTop) / referenceThickness *
          (input.bottomMd - input.topMd));
    projected.push_back(input.bottomMd);
    double deviation = 0.0;
    for (std::size_t i = 1; i + 1 < projected.size(); ++i)
      deviation += std::abs((*warped)[i] - projected[i]);
    deviation /= static_cast<double>(projected.size() > 2 ? projected.size() - 2 : 1) *
                  (input.bottomMd - input.topMd);
    if (deviation > config.globalWarpMaxMeanDeviationRatio)
      warped.reset();
    conservative = deviation > config.conservativePositionDeviationRatio;
  }

  std::vector<int> resultAdvancedCounts;
  const auto groups = candidateGroups(grid, features, cycles,
      input.reference.formationTop, input.reference.formationBottom,
      input.topMd, input.bottomMd, warped, conservative, config,
      &resultAdvancedCounts);
  std::vector<std::vector<std::vector<Transition>>> matrices;
  const double referenceThickness = input.reference.formationBottom - input.reference.formationTop;
  for (std::size_t i = 0; i < cycles.size(); ++i) {
    const double expected = (input.bottomMd - input.topMd) *
        (cycles[i].bottom - cycles[i].top) / referenceThickness;
    matrices.push_back(transitionMatrix(groups[i], groups[i + 1], input.target, input.reference,
        cycles[i], expected, grid, features, referenceGrid, referenceDerived, config));
  }
  std::vector<int> resultBeamRetainedCounts;
  auto fullPaths = beamDynamicProgram(groups, matrices, config, {}, 0.0, kNaN,
                                      &resultBeamRetainedCounts);
  const double censorPenalty = fullPaths.empty() ? 0.0 : fullPaths.front().score /
      static_cast<double>(cycles.size());
  std::vector<std::vector<std::vector<Transition>>> terminalMatrices;
  const int minimumMatched = std::max(1, config.censorMinimumMatchedSequences);
  if (input.bottomIsObservedLimit && config.allowPartialSequence &&
      cycles.size() > static_cast<std::size_t>(minimumMatched)) {
    terminalMatrices.resize(matrices.size());
    const std::vector<BoundaryCandidate> terminal{{input.bottomMd, 1.0, 1.0, 1.0}};
    for (std::size_t i = 0; i < cycles.size(); ++i) {
      if (static_cast<int>(i) < minimumMatched - 1 || i + 1 >= groups.size())
        continue;
      const double expected = (input.bottomMd - input.topMd) *
          (cycles[i].bottom - cycles[i].top) / referenceThickness;
      terminalMatrices[i] = transitionMatrix(groups[i], terminal, input.target,
          input.reference, cycles[i], expected, grid, features, referenceGrid,
          referenceDerived, config);
    }
  }
  auto paths = terminalMatrices.empty() ? std::move(fullPaths)
      : beamDynamicProgram(groups, matrices, config, terminalMatrices,
                           censorPenalty, input.bottomMd);
  if (conservative)
    applyConservativeProjection(paths, groups, matrices, config);
  const bool censoringActive = !terminalMatrices.empty();
  std::vector<SequencePathHypothesis> hypotheses;
  hypotheses.reserve(paths.size());
  for (const auto &path : paths) {
    SequencePathHypothesis hypothesis;
    for (std::size_t level = 0; level + 1 < path.indices.size(); ++level)
      hypothesis.depths.push_back(groups[level][static_cast<std::size_t>(path.indices[level])].depth);
    if (!path.indices.empty()) {
      if (path.matchedSequenceCount >= 0)
        hypothesis.depths.push_back(path.censoredBottom);
      else
        hypothesis.depths.push_back(groups[path.indices.size() - 1]
            [static_cast<std::size_t>(path.indices.back())].depth);
    }
    hypothesis.finalScore = path.score;
    hypotheses.push_back(std::move(hypothesis));
  }
  const std::size_t consideredCount = std::min(paths.size(),
      static_cast<std::size_t>(config.alternativePathCount));
  std::vector<Path> considered(paths.begin(), paths.begin() + consideredCount);
  const auto probabilities = pathProbabilities(considered, config.confidenceTemperature);
  const auto &best = considered.front();
  std::vector<double> depths;
  for (std::size_t level = 0; level + 1 < best.indices.size(); ++level)
    depths.push_back(groups[level][static_cast<std::size_t>(best.indices[level])].depth);
  if (best.matchedSequenceCount >= 0)
    depths.push_back(best.censoredBottom);
  else
    depths.push_back(groups[best.indices.size() - 1]
        [static_cast<std::size_t>(best.indices.back())].depth);

  SequencePrediction result;
  result.advancedEvidenceAvailable = features.values.contains("scale_space");
  result.globalWarpAccepted = warped.has_value();
  result.conservativePositionMode = conservative;
  if (rawWarped)
    result.globalWarpDepths = *rawWarped;
  for (std::size_t i = 0; i < best.transitions.size(); ++i) {
    const auto &transition = best.transitions[i];
    const double smooth = i == 0 ? 0.0 : config.stretchSmoothnessWeight *
        std::abs(std::log(std::max(1e-8, transition.stretchRatio /
                                      best.transitions[i - 1].stretchRatio)));
    result.transitionDiagnostics.push_back({depths[i], depths[i + 1],
        transition.segmentScore, transition.dtwScore, transition.polarityScore,
        transition.durationScore, transition.boundaryScore, transition.stretchRatio,
        transition.total, smooth});
  }
  std::vector<double> internalConfidences;
  for (std::size_t boundary = 0; boundary < depths.size(); ++boundary) {
    BoundaryPrediction prediction;
    prediction.index = static_cast<int>(boundary);
    prediction.depth = depths[boundary];
    prediction.fixed = boundary == 0 || boundary + 1 == depths.size();
    if (prediction.fixed) {
      prediction.confidence = 1.0;
    } else {
      std::map<double, double> distribution;
      for (std::size_t pathIndex = 0; pathIndex < considered.size(); ++pathIndex) {
        if (boundary + 1 >= considered[pathIndex].indices.size())
          continue;
        const int candidateIndex = considered[pathIndex].indices[boundary];
        const double key = round3(groups[boundary][static_cast<std::size_t>(candidateIndex)].depth);
        distribution[key] += probabilities[pathIndex];
      }
      double total = 0.0;
      for (const auto &[key, value] : distribution)
        total += value;
      const double selectedKey = round3(depths[boundary]);
      prediction.confidence = total > 0.0 ? distribution[selectedKey] / total : 0.0;
      const auto &candidate = groups[boundary][static_cast<std::size_t>(best.indices[boundary])];
      const double evidenceCap = detail::clamp(config.confidenceEvidenceFloor +
          (1.0 - config.confidenceEvidenceFloor) * candidate.evidence, 0.0, 1.0);
      prediction.confidence = std::min(prediction.confidence, evidenceCap);
      prediction.confidence = std::min(prediction.confidence, config.singleReferenceConfidenceCap);
      if (conservative)
        prediction.confidence = std::min(prediction.confidence, config.conservativeConfidenceCap);
      std::vector<std::pair<double, double>> ordered(distribution.begin(), distribution.end());
      std::stable_sort(ordered.begin(), ordered.end(), [](const auto &left, const auto &right) {
        return left.second > right.second;
      });
      for (std::size_t i = 0; i < ordered.size() && i < 4; ++i)
        prediction.alternatives.push_back({ordered[i].first, ordered[i].second / total});
      internalConfidences.push_back(prediction.confidence);
    }
    result.boundaries.push_back(std::move(prediction));
  }
  for (std::size_t i = 0; i + 1 < depths.size(); ++i) {
    const double confidence = i == 0 ? result.boundaries[i + 1].confidence
        : i + 2 == depths.size() ? result.boundaries[i].confidence
        : std::min(result.boundaries[i].confidence, result.boundaries[i + 1].confidence);
    result.sequences.push_back({cycles[i].sequenceId, depths[i], depths[i + 1], confidence});
  }
  const double meanConfidence = internalConfidences.empty() ? 1.0 : detail::mean(internalConfidences);
  const double margin = considered.size() > 1 ? best.score - considered[1].score : best.score;
  result.confidence = detail::clamp(.65 * meanConfidence +
      .35 * std::min(1.0, std::max(0.0, margin) / .8), 0.0, 1.0);
  result.censoringActive = censoringActive;
  result.pathHypotheses = std::move(hypotheses);
  result.bestPathScore = best.score;
  result.runnerUpMargin = margin;
  result.beamPathCount = static_cast<int>(paths.size());
  result.beamRetainedCounts = resultBeamRetainedCounts;
  result.advancedCandidateCounts = resultAdvancedCounts;
  for (std::size_t i = 1; i + 1 < groups.size(); ++i)
    result.candidateGroupSizes.push_back(static_cast<int>(groups[i].size()));
  if (conservative)
    result.confidence = std::min(result.confidence, config.conservativeConfidenceCap);
  result.confidence = std::min(result.confidence, config.singleReferenceConfidenceCap);
  return result;
}


} // namespace paleo::stratigraphy_web

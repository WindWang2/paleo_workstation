// 层：数据
#include "sequence_orchestration.h"

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace paleo::stratigraphy_web {

OrchestratedSequence predictAnchoredSegments(
    const CurveSeries &target,
    const ReferenceWell &reference,
    const std::vector<SequenceAnchor> &anchors,
    bool bottomIsObservedLimit,
    const SequenceConfig &config,
    double waveletWeight) {
  const int templateCount = static_cast<int>(reference.cycles.size());
  if (templateCount == 0)
    throw std::invalid_argument("reference has no cycle templates");
  std::vector<SequenceAnchor> ordered = anchors;
  std::sort(ordered.begin(), ordered.end(),
      [](const auto &left, const auto &right) { return left.templateIndex < right.templateIndex; });
  if (ordered.size() < 2 || ordered.front().templateIndex != 0 ||
      ordered.back().templateIndex != templateCount)
    throw std::invalid_argument("anchors must cover template positions 0 and the cycle count");
  for (std::size_t i = 0; i + 1 < ordered.size(); ++i)
    if (ordered[i + 1].templateIndex <= ordered[i].templateIndex)
      throw std::invalid_argument("anchor template positions must be strictly increasing");

  OrchestratedSequence result;
  for (std::size_t segment = 0; segment + 1 < ordered.size(); ++segment) {
    const auto &left = ordered[segment];
    const auto &right = ordered[segment + 1];
    const int first = left.templateIndex;
    const int last = right.templateIndex;
    if (last <= first)
      throw std::invalid_argument("anchor pair spans no template cycle");
    ReferenceWell subref = reference;
    subref.cycles.assign(reference.cycles.begin() + first, reference.cycles.begin() + last);
    subref.formationTop = first == 0 ? reference.formationTop : subref.cycles.front().top;
    subref.formationBottom = last == templateCount ? reference.formationBottom
                                                   : subref.cycles.back().bottom;
    SequenceInput input;
    input.target = target;
    input.reference = subref;
    input.topMd = left.depth;
    input.bottomMd = right.depth;
    input.bottomIsObservedLimit = bottomIsObservedLimit && last == templateCount;
    const auto prediction = predictInternalSequence(input, config);
    const auto refinement = refineSequencePath(prediction, target, waveletWeight);

    const double tolerance = 1e-9;
    if (!bottomIsObservedLimit &&
        (std::abs(refinement.depths.front() - left.depth) > tolerance ||
         std::abs(refinement.depths.back() - right.depth) > tolerance))
      throw std::runtime_error("engine did not hold the manual segment endpoints");

    if (result.depths.empty())
      result.depths.insert(result.depths.end(), refinement.depths.begin(), refinement.depths.end());
    else
      result.depths.insert(result.depths.end(), refinement.depths.begin() + 1, refinement.depths.end());
    const int boundaryCount = static_cast<int>(refinement.depths.size()) - 1;
    for (int i = 0; i < boundaryCount && i < static_cast<int>(subref.cycles.size()); ++i)
      result.signs.push_back(subref.cycles[static_cast<std::size_t>(i)].sign);

    SegmentDiagnostic diagnostic;
    diagnostic.top = left.depth;
    diagnostic.bottom = right.depth;
    diagnostic.referenceCycles = static_cast<int>(subref.cycles.size());
    diagnostic.method = prediction.method;
    diagnostic.refinement = refinement;
    diagnostic.prediction = prediction;
    result.segments.push_back(std::move(diagnostic));
  }
  return result;
}

} // namespace paleo::stratigraphy_web

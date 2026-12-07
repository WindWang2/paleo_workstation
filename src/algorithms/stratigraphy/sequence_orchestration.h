// 层：数据
#pragma once

#include "sequence_engine.h"
#include "sequence_refinement.h"

#include <vector>

namespace paleo::stratigraphy_web {

// One hard anchor of the workspace framework: the boundary at template chain
// position templateIndex (0 = reference first top, cycle count = last bottom)
// is pinned at depth in the target well.
struct SequenceAnchor {
  int templateIndex = 0;
  double depth = 0.0;
};

struct SegmentDiagnostic {
  double top = 0.0;
  double bottom = 0.0;
  int referenceCycles = 0;
  std::string method;
  SequenceRefinement refinement;
  // Baseline semi-Markov prediction of the segment; boundary confidences and
  // alternatives are annotated against the un-refined path positions.
  SequencePrediction prediction;
};

struct OrchestratedSequence {
  std::vector<double> depths;
  std::vector<int> signs;
  std::vector<SegmentDiagnostic> segments;
};

// interpretation_workspace/adapters.internal_cycles orchestration: for every
// adjacent anchor pair, predict the sub-template as its own hard-constrained
// segment with allow_partial_sequence, refine the segment path with the default
// runtime wavelet fusion selector, then concatenate paths deduplicating shared
// anchor depths. Throws std::invalid_argument when an anchor pair spans no
// template cycle or std::runtime_error when the engine fails to hold a
// non-open endpoint.
OrchestratedSequence predictAnchoredSegments(
    const CurveSeries &target,
    const ReferenceWell &reference,
    const std::vector<SequenceAnchor> &anchors,
    bool bottomIsObservedLimit,
    const SequenceConfig &config = SequenceConfig{},
    double waveletWeight = 0.25);

} // namespace paleo::stratigraphy_web

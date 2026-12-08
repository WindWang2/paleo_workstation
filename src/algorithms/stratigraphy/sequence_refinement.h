// 层：数据
#pragma once

#include "sequence_engine.h"

#include <string>
#include <vector>

namespace paleo::stratigraphy_web {

struct SequenceRefinement {
  std::vector<double> depths;
  bool changed = false;
  std::string selected = "semi_markov";
  std::string reason;
  int pathCount = 0;
  double weight = 0.25;
  int contiguousRuns = 0;
  int validTwoScaleSamples = 0;
  int totalSamples = 0;
  int finiteRawSamples = 0;
};

// Web blind_correlation/workflow/regional.refine_internal_path with the default
// PredictionConfig (internal_selector="runtime_wavelet_fusion", wavelet_weight=.25):
// re-selects among the retained beam paths using fused mexh wavelet evidence.
// Falls back to the semi-Markov baseline unchanged when the baseline has fewer
// than three boundaries, censoring is active, or no same-length finite-scored
// path hypothesis exists.
SequenceRefinement refineSequencePath(const SequencePrediction &prediction,
                                      const CurveSeries &target,
                                      double waveletWeight = 0.25);

// Python round(x, 12): decimal round-half-even, reproduced through a correctly
// rounded decimal conversion.
double roundHalfEven12(double value);

} // namespace paleo::stratigraphy_web

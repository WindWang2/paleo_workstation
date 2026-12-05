// 层：数据
#pragma once

#include <vector>

namespace paleo::stratigraphy_web {

// Web formation_locator._dtw_similarity: robust row standardization, banded DTW,
// and exp(-normalized absolute cost).
double dtwSimilarity(const std::vector<double> &left,
                     const std::vector<double> &right, double bandFraction);

struct AlignmentMatch {
  int left = -1;
  int right = -1;
  double score = 0.0;
};

struct AlignmentResult {
  std::vector<AlignmentMatch> matches;
  std::vector<int> skippedLeft;
  std::vector<int> skippedRight;
};

// Web crosswell.ordered_interval_matches dynamic program over a precomputed score
// matrix. Ties prefer match, then skip-right, then skip-left, matching Python max().
AlignmentResult needlemanWunsch(const std::vector<std::vector<double>> &scores,
                                double skipPenalty = 0.08,
                                double minimumScore = 0.55,
                                double matchOffset = -0.5);

} // namespace paleo::stratigraphy_web

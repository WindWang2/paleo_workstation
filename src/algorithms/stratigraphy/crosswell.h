// 层：数据
#pragma once

#include "sequence_engine.h"

#include <string>
#include <vector>

namespace paleo::stratigraphy_web {

struct FeatureBank {
  std::vector<double> depth;
  std::vector<double> normalizedGr;

  FeatureBank(const CurveSeries &curve, double stepM = 1.0,
              double maximumGapM = 5.0);
  std::vector<double> interval(double top, double bottom, int points = 64) const;
};

double intervalSimilarity(const std::vector<double> &left,
                          const std::vector<double> &right);

struct CrosswellInterval {
  double topMd = 0.0;
  double bottomMd = 0.0;
  bool bottomIsObservedLimit = false;
};

struct CrosswellMatch {
  int left = -1;
  int right = -1;
  double score = 0.0;
};

struct CrosswellAlignment {
  std::vector<CrosswellMatch> matches;
  std::vector<int> skippedLeft;
  std::vector<int> skippedRight;
};

CrosswellAlignment orderedIntervalMatches(const std::vector<CrosswellInterval> &left,
                                          const std::vector<CrosswellInterval> &right,
                                          const FeatureBank &leftBank,
                                          const FeatureBank &rightBank,
                                          double minimumScore = 0.55);

struct SpatialWell {
  std::string id;
  double x = 0.0;
  double y = 0.0;
};

struct SpatialPair {
  std::string left;
  std::string right;
  double distanceM = 0.0;
};

// Deterministic minimum spanning tree over all well pairs.
std::vector<SpatialPair> spatialPairs(const std::vector<SpatialWell> &wells);

} // namespace paleo::stratigraphy_web

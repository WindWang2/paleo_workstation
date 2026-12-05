// 层：数据
#pragma once

#include <vector>

namespace paleo::stratigraphy_web {

struct PaceIntervalDirection {
  int direction = 0;
  double lowerMedian = 0.0;
  double upperMedian = 0.0;
  double topMinusBottomDelta = 0.0;
  double slopeVersusMd = 0.0;
  double monotonicDirectionFraction = 0.0;
  double noiseMad = 0.0;
  double directionSignalToNoise = 0.0;
  double directionStrength = 0.0;
  double directionReliability = 0.0;
  double rawCoverage = 0.0;
  double maximumRawGapM = 0.0;
  int rawPointCount = 0;
};

// Web pace_direction.pace_interval_direction. Nullable Python values are represented
// by NaN; rawDepth may be empty to use values' own depth axis.
PaceIntervalDirection paceIntervalDirection(const std::vector<double> &depth,
                                            const std::vector<double> &values,
                                            double topMd, double bottomMd,
                                            const std::vector<double> &rawDepth = {},
                                            double maximumGapM = 5.0,
                                            double edgeFraction = 0.20);

} // namespace paleo::stratigraphy_web

// 层：数据
#pragma once

#include <vector>

namespace paleo::stratigraphy_web {

struct Peak {
  int index = -1;
  double prominence = 0.0;
};

// Web internal_events.smooth: Gaussian filtering is applied independently to each
// contiguous finite run, with nearest-edge extension and no smoothing across gaps.
std::vector<double> gaussianSmoothSegmented(const std::vector<double> &values, double sigma);

// SciPy find_peaks-compatible subset used by the Web event bank: local maxima,
// distance suppression by descending height, and topographic prominence.
std::vector<Peak> findPeaks(const std::vector<double> &values, int distance = 1,
                            double prominence = 0.0);

// Percentile filter over contiguous finite runs; gaps remain gaps.
std::vector<double> percentileFilterSegmented(const std::vector<double> &values,
                                              int radius, double percentile);

} // namespace paleo::stratigraphy_web

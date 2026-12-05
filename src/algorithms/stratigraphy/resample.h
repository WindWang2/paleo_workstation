// 层：数据
#pragma once

#include <vector>

namespace paleo::stratigraphy_web {

// Web internal_events.sample: finite sorted observations, at least eight samples,
// linear interpolation only inside the observed range, and no bridge across maxGap.
std::vector<double> sampleOnGrid(const std::vector<double> &depth,
                                 const std::vector<double> &values,
                                 const std::vector<double> &grid,
                                 double maxGap);

// Web workflow.features.zscore: robust median/MAD scaling with a standard-deviation
// fallback and clipping to [-6, 6]. Fewer than three finite samples return NaN.
std::vector<double> robustZScore(const std::vector<double> &values);

} // namespace paleo::stratigraphy_web

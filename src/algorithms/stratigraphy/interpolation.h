// 层：数据
#pragma once

#include <vector>

namespace paleo::stratigraphy_web {

// SciPy PchipInterpolator-compatible shape-preserving cubic interpolation.
std::vector<double> pchipInterpolate(const std::vector<double> &x,
                                     const std::vector<double> &y,
                                     const std::vector<double> &query);

} // namespace paleo::stratigraphy_web

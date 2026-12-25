// 层：数据
#pragma once

#include <cstddef>
#include <vector>

namespace paleo::stratigraphy_web {

struct NormalizedCurve {
  std::vector<double> depth;
  std::vector<double> values;
  int originalSampleCount = 0;
};

// Web blind_correlation/data.py load_whole_log_curve row semantics for one
// channel: drop samples whose depth or value is non-finite, negative-depth, an
// exact vendor sentinel (-999/-999.25/-9999/-99999 within 1e-6) or outside the
// channel validity range; sort by depth; later rows replace earlier duplicates
// within 1e-8 m; uniformly decimate to at most maxPoints using the Python
// round-half-even index selection. Fewer than two valid samples return an empty
// curve (originalSampleCount kept) instead of throwing; throws
// std::invalid_argument only for argument contract violations (length mismatch
// or maxPoints <= 1).
NormalizedCurve normalizeLogCurve(const std::vector<double> &depth,
                                  const std::vector<double> &values,
                                  double validLower, double validUpper,
                                  int maxPoints = 8000);

// Conventional exact nulls rejected by the Web input loader.
bool isVendorSentinel(double value);

// Python round() integer semantics (IEEE round-half-even).
int roundHalfEvenIndex(double value);

} // namespace paleo::stratigraphy_web

// 层：数据
#pragma once

#include <cstddef>
#include <optional>
#include <vector>

#include "domain/stratigraphywebtypes.h"

namespace paleo::stratigraphy_web {

struct ManualCycle {
  double relativeThickness = 0.0;
  double thicknessM = 0.0;
  double topRel = 0.0;
  int sign = 0;
};

struct ManualSequence {
  std::vector<ManualCycle> sequence;
  double formationThicknessM = 0.0;
};

struct WellEvidence {
  // Adapter-populated identity of the source well; the algorithm core ignores it.
  long long wellId = -1;
  std::optional<ManualSequence> manual;
  std::optional<std::vector<double>> gr;
  std::vector<std::vector<double>> pace;
};

struct PairMatrix {
  std::vector<std::vector<double>> distances;
  int missingPairCount = 0;
  int partialEvidencePairCount = 0;
  int pairCount = 0;
};

struct ClusterDiagnostics {
  std::vector<int> clusterSizes;
  std::optional<double> silhouette;
  int singletons = 0;
  std::optional<double> leaveOneWellOutAri;
};

// Web partition.profile: 96 relative-depth bins, median observed values, local
// interpolation only across <=5 m gaps, robust q10/q50/q90 scaling and [-3,3] clip.
std::optional<std::vector<double>> profile(const std::vector<double> &depth,
                                           const std::vector<double> &values,
                                           double top, double bottom,
                                           std::size_t bins = 96);

std::optional<double> shapeDistance(const std::vector<double> &left,
                                    const std::vector<double> &right);

std::optional<double> manualDistance(const ManualSequence &left,
                                     const ManualSequence &right);

PairMatrix pairMatrix(const std::vector<WellEvidence> &wells, ClusterMethod method);

// Average-linkage hierarchical clustering with Web group renumbering. count==0
// uses the sensitivity quantile; otherwise the requested count is forced.
std::vector<int> cluster(const std::vector<std::vector<double>> &matrix,
                         int count = 0, double sensitivity = 55.0);

ClusterDiagnostics diagnostics(const std::vector<std::vector<double>> &matrix,
                               const std::vector<int> &labels);

} // namespace paleo::stratigraphy_web

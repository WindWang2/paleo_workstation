// 层：数据
#pragma once

#include "sequence_engine.h"

#include <limits>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace paleo::stratigraphy_web::detail {

using Vector = std::vector<double>;
using Matrix = std::vector<Vector>;

inline constexpr double kNaN = std::numeric_limits<double>::quiet_NaN();
inline constexpr double kInf = std::numeric_limits<double>::infinity();

struct Features {
  std::map<std::string, Vector> values;
};

struct BoundaryCandidate {
  double depth = 0.0;
  double evidence = 0.0;
  double positionScore = 0.0;
  double boundaryScore = 0.0;
};

struct Transition {
  bool valid = false;
  double total = 0.0;
  double segmentScore = 0.0;
  double dtwScore = 0.0;
  double polarityScore = 0.0;
  double durationScore = 0.0;
  double boundaryScore = 0.0;
  double stretchRatio = 1.0;
};

struct Path {
  double score = 0.0;
  std::vector<int> indices;
  std::vector<Transition> transitions;
  double smoothPenaltyTotal = 0.0;
  int matchedSequenceCount = -1;
  double censoredBottom = kNaN;
};

std::optional<std::pair<Vector, Vector>> finiteCurve(const CurveSeries &curve,
                                                     const std::string &channel);
Vector fillByIndex(Vector values);
Vector standardizedProfile(Vector values);
Vector robustStandardizedRow(Vector values);
std::optional<Vector> curveOnGrid(const CurveSeries &curve, const std::string &channel,
                                  const Vector &grid);
Vector gradient(const Vector &values);
Vector windowMean(const Vector &values, int radius, bool left);
Vector rollingExtreme(const Vector &values, int radius, bool maximum);
Vector normalizeUnit(const Vector &input);
Vector gaussianFilter(const Vector &values, double sigma, int order = 0);
Features boundaryFeatures(const Vector &gr, double step,
                          const std::vector<double> &scales);
Vector medianColumns(const Matrix &rows);
Vector meanColumns(const Matrix &rows);
Matrix sampleIntervals(const CurveSeries &curve, const std::string &channel,
                       const Vector &tops, const Vector &bottoms, int points);
std::optional<Vector> referenceProfile(const ReferenceWell &reference,
                                       const std::string &channel,
                                       double top, double bottom, int points);
Vector movingAverage(const Vector &values, int width);
Vector rowSimilarity(const Matrix &leftRows, const Vector &rightRow);
Vector profileSimilarity(const Matrix &candidates, const Vector &reference);
std::vector<int> penalizedChangePoints(const Matrix &matrix, int minimumPoints,
                                       double penaltyFactor);
Features derivedFeatures(const Vector &gr, double step, const SequenceConfig &config);
std::string expectedBoundaryType(const SequenceCycle &shallow, const SequenceCycle &deep);
Vector evidenceForType(const Features &features, const std::string &expectedType,
                       const SequenceConfig &config);
std::optional<Vector> advancedEvidence(const Features &features);
double round3(double value);
std::vector<BoundaryCandidate> uniqueCandidates(std::vector<BoundaryCandidate> candidates,
                                                int maximum);
std::vector<int> topIndices(const Vector &values, const std::vector<int> &valid, int count);
std::optional<Vector> globalWarp(const SequenceInput &input, const SequenceConfig &config);
std::vector<std::vector<BoundaryCandidate>> candidateGroups(
    const Vector &grid, const Features &features, const std::vector<SequenceCycle> &cycles,
    double referenceTop, double referenceBottom, double targetTop, double targetBottom,
    const std::optional<Vector> &warped, bool conservative, const SequenceConfig &config,
    std::vector<int> *advancedCounts = nullptr);

Matrix sampleArrayIntervals(const Vector &depth, const Vector &values,
                            const Vector &tops, const Vector &bottoms, int points);
double safeScale(const Matrix &values);
std::vector<std::vector<Transition>> transitionMatrix(
    const std::vector<BoundaryCandidate> &previous,
    const std::vector<BoundaryCandidate> &current,
    const CurveSeries &targetCurve, const ReferenceWell &reference,
    const SequenceCycle &cycle, double expectedThickness,
    const Vector &targetGrid, const Features &targetFeatures,
    const Vector &referenceGrid, const Features &referenceFeatures,
    const SequenceConfig &config);
std::vector<Path> beamDynamicProgram(
    const std::vector<std::vector<BoundaryCandidate>> &groups,
    const std::vector<std::vector<std::vector<Transition>>> &matrices,
    const SequenceConfig &config,
    const std::vector<std::vector<std::vector<Transition>>> &terminalMatrices = {},
    double censorPenalty = 0.0, double censoredBottom = kNaN,
    std::vector<int> *retainedCounts = nullptr);
Vector pathProbabilities(const std::vector<Path> &paths, double temperature);

} // namespace paleo::stratigraphy_web::detail

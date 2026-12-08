// 层：数据
#pragma once

#include <map>
#include <string>
#include <vector>

namespace paleo::stratigraphy_web {

struct CurveSeries {
  std::vector<double> depth;
  std::map<std::string, std::vector<double>> channels;
};

struct SequenceCycle {
  std::string sequenceId;
  double top = 0.0;
  double bottom = 0.0;
  int sign = 0;
};

struct ReferenceWell {
  CurveSeries curve;
  double formationTop = 0.0;
  double formationBottom = 0.0;
  std::vector<SequenceCycle> cycles;
};

struct SequenceInput {
  CurveSeries target;
  ReferenceWell reference;
  double topMd = 0.0;
  double bottomMd = 0.0;
  bool bottomIsObservedLimit = false;
};

struct SequenceConfig {
  double gridStepM = 1.5;
  std::vector<double> boundaryScalesM{6.0, 14.0, 30.0};
  double candidateWindowRatio = 0.22;
  double minimumCandidateWindowM = 45.0;
  int localCandidateCount = 16;
  int globalCandidateCount = 5;
  int maximumCandidatesPerBoundary = 22;
  int profilePoints = 40;
  int globalWarpPoints = 220;
  double globalWarpBandFraction = 0.24;
  double globalWarpMaxMeanDeviationRatio = 0.045;
  double globalWarpPositionWeight = 0.10;
  double conservativePositionDeviationRatio = 0.055;
  double conservativeConfidenceCap = 0.35;
  double dtwBandFraction = 0.18;
  double segmentScoreWeight = 2.15;
  double dtwScoreWeight = 0.55;
  double polarityScoreWeight = 0.48;
  double durationScoreWeight = 0.32;
  double boundaryScoreWeight = 0.72;
  double boundaryContextWeight = 0.55;
  double stretchSmoothnessWeight = 0.24;
  double minimumSequenceThicknessM = 2.0;
  int beamWidth = 96;
  int pathsPerTerminalCandidate = 5;
  int alternativePathCount = 40;
  double confidenceTemperature = 0.28;
  std::vector<int> paceArOrders{24, 60, 120};
  double derivedCandidateWeight = 0.18;
  double derivedIntervalWeight = 0.35;
  bool useAdvancedCandidateFeatures = true;
  std::vector<double> scaleSpaceWidthsM{6.0, 12.0, 24.0, 48.0};
  std::vector<double> changePointPenaltyFactors{1.2, 2.0};
  double changePointMinimumSegmentM = 8.0;
  double advancedCandidateWeight = 0.12;
  int advancedCandidateCount = 4;
  double confidenceEvidenceFloor = 0.15;
  double singleReferenceConfidenceCap = 0.74;
  bool allowPartialSequence = true;
  double censorPenaltyScale = 1.0;
  int censorMinimumMatchedSequences = 2;
  bool useDiverseCyclePaths = true;
  bool conservativeProjectionForcedTop = true;
};

struct BoundaryAlternative {
  double depth = 0.0;
  double probability = 0.0;
};

struct BoundaryPrediction {
  int index = 0;
  double depth = 0.0;
  double confidence = 0.0;
  bool fixed = false;
  std::vector<BoundaryAlternative> alternatives;
};

struct SequenceIntervalPrediction {
  std::string sequenceId;
  double top = 0.0;
  double bottom = 0.0;
  double confidence = 0.0;
};

struct SequenceTransitionDiagnostic {
  double top = 0.0;
  double bottom = 0.0;
  double segmentScore = 0.0;
  double dtwScore = 0.0;
  double polarityScore = 0.0;
  double durationScore = 0.0;
  double boundaryScore = 0.0;
  double stretchRatio = 0.0;
  double total = 0.0;
  double smoothPenalty = 0.0;
};

struct SequencePathHypothesis {
  std::vector<double> depths;
  double finalScore = 0.0;
};

struct SequencePrediction {
  std::vector<BoundaryPrediction> boundaries;
  std::vector<SequenceIntervalPrediction> sequences;
  std::vector<SequenceTransitionDiagnostic> transitionDiagnostics;
  double confidence = 0.0;
  double bestPathScore = 0.0;
  double runnerUpMargin = 0.0;
  int beamPathCount = 0;
  std::vector<int> candidateGroupSizes;
  std::vector<int> beamRetainedCounts;
  std::vector<int> advancedCandidateCounts;
  bool advancedEvidenceAvailable = false;
  bool globalWarpAccepted = false;
  bool conservativePositionMode = false;
  bool censoringActive = false;
  std::vector<SequencePathHypothesis> pathHypotheses;
  std::vector<double> globalWarpDepths;
  std::string method = "multiscale_pace_fischer_warp_prior_semimarkov_dtw_v4";
};

// C++ port of the Web project's default InternalSequenceCorrelator path.
// Experimental landmark/texture/cycle-consistency branches are not accepted.
SequencePrediction predictInternalSequence(const SequenceInput &input,
                                           const SequenceConfig &config = {});

} // namespace paleo::stratigraphy_web

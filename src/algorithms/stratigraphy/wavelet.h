// 层：数据
#pragma once

#include <vector>

namespace paleo::stratigraphy_web {

// PyWavelets `cwt(..., 'mexh', method='conv')` reproduction: analytic Mexican hat
// integrated by the rectangle rule on the 2^12-point linspace grid over [-8, 8],
// per-scale subsampling, full convolution, and centered cropping. Returns one row
// per scale, each the same length as the input signal.
std::vector<std::vector<double>> cwtMexhConv(const std::vector<double> &signal,
                                             const std::vector<double> &scales);

struct MultiscaleEvidence {
  std::vector<double> depth;          // uniform 0.5 m grid
  std::vector<double> rawGrid;        // interpolated signal with gaps
  std::vector<double> feature;        // fused boundary evidence in [0, 1]
  std::vector<int> validScaleCount;   // usable scale count per grid sample
  int contiguousRuns = 0;
  int validTwoScaleSamples = 0;
  int totalSamples = 0;
  int finiteRawSamples = 0;
  std::vector<double> scales;
};

// Web validation/dev0accuracy_wavelet_core.multiscale: uniform 0.5 m grid with
// gap splitting at >2 m, median/(p95-p5) z-scoring, reflect-padded mexh CWT at
// scales scale2frequency('mexh',1)*[4,8,16,32]/0.5 = [2,4,8,16], edge-distance
// validity, peak-persistence and amplitude fusion. Samples with fewer than two
// valid scales are zeroed.
MultiscaleEvidence multiscaleWaveletEvidence(const std::vector<double> &depth,
                                             const std::vector<double> &gr,
                                             double top, double bottom);

// NumPy interp semantics: piecewise linear with endpoint clamping outside the
// observed range. x must be sorted ascending.
double interpLinear(const std::vector<double> &x, const std::vector<double> &y,
                    double query);

} // namespace paleo::stratigraphy_web

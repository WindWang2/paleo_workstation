// 层：数据
// algorithms/synthetictrace.h — 提取自 SeismicTaskService 的共用井曲线合成地震记录纯数值核。
//
// 保留既有公式与顺序（公共深度合并、线性插值、Z=ρ·V、层间反射系数与中点时深、
// 2 ms 步长零相位 Ricker 褶积、float32 累加与 maxAbs>=1e-12f 归一化），并新增严格
// 支持域校验、可取消点、资源预检上限与只读诊断计数。本模块零 QtWidgets / UI 依赖。
#pragma once

#include <cstdint>
#include <functional>
#include <vector>

namespace paleo::algorithms::synthetic
{

inline constexpr double kOutputSampleIntervalMs = 2.0;
inline constexpr double kWaveletPadMs = 100.0;
inline constexpr double kMinStrictRickerHz = 0.0;
inline constexpr double kMaxStrictRickerHz = 250.0; // 2 ms 采样 (500 Hz) Nyquist

enum class SyntheticError
{
  None = 0,
  InvalidAc,
  InvalidDen,
  InvalidTd,
  InvalidFrequency,
  EmptyReflectivity,
  Cancelled,
  OutputCountExceeded,
  WorkBudgetExceeded,
  GridStalled,
  NonFiniteNumeric,
  ZeroAmplitude,
  TooFewSamples
};

struct SyntheticTraceOptions
{
  double rickerHz = 25.0;
  bool strictValidation = false;
  std::function<bool()> cancelled;
  std::int64_t maxOutputSamples = 0; // <=0 表示不限（兼容旧调用）
  std::int64_t maxWorkOps = 0;       // <=0 表示不限（retainedInterfaces * expectedSamples）
};

struct SyntheticTraceDiagnostics
{
  std::int64_t mergedDepthCount = 0;
  std::int64_t totalIntervals = 0;
  std::int64_t skippedSmallDenom = 0;
  std::int64_t skippedInvalidImpedance = 0;
  std::int64_t skippedSmallReflectivity = 0;
  std::int64_t skippedInvalidTwt = 0;
  std::int64_t retainedInterfaces = 0;
  double minRetainedTwtMs = 0.0;
  double maxRetainedTwtMs = 0.0;
  double tStartMs = 0.0;
  double tEndMs = 0.0;
  std::int64_t estimatedSamples = 0;
  std::int64_t workOps = 0;
  float rawMaxAbsBeforeNorm = 0.0f;
  float normDivisor = 0.0f;
  bool flooredByNormMin = false;
};

struct SyntheticTraceOutput
{
  bool ok = false;
  SyntheticError error = SyntheticError::None;
  std::vector<double> twtMs;
  std::vector<float> amplitude;
  SyntheticTraceDiagnostics diag;
};

// 严格线性插值（表外返回 NaN，不外推；与既有逐井时深重载同义）。
double interpTimeDepthLinear( const std::vector<double> &tdDepthM, const std::vector<double> &tdTwtMs,
                              double depthM );

// O(N) 预检：复用与核完全一致的阻抗/反射系数/TWT 中点逻辑，返回预计输出点数与工作量。
SyntheticTraceOutput preflightSyntheticTrace( const std::vector<double> &acDepthsM,
                                              const std::vector<float> &acUsPerM,
                                              const std::vector<double> &denDepthsM,
                                              const std::vector<float> &denValues,
                                              const std::function<double( double )> &twtAt,
                                              const SyntheticTraceOptions &options );

// 唯一共用合成记录数值核。旧 UI 包装器传 strictValidation=false，L1 原子传 true。
SyntheticTraceOutput computeSyntheticTraceCore( const std::vector<double> &acDepthsM,
                                                const std::vector<float> &acUsPerM,
                                                const std::vector<double> &denDepthsM,
                                                const std::vector<float> &denValues,
                                                const std::function<double( double )> &twtAt,
                                                const SyntheticTraceOptions &options );

} // namespace paleo::algorithms::synthetic

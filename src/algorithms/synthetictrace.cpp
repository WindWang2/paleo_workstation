// 层：数据
// algorithms/synthetictrace.cpp — 见 synthetictrace.h。
#include "synthetictrace.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <utility>

namespace paleo::algorithms::synthetic
{
namespace
{

void mergeCurveDepths( const std::vector<double> &acDepthsM, const std::vector<double> &denDepthsM,
                       std::vector<double> *depths )
{
  depths->reserve( acDepthsM.size() + denDepthsM.size() );
  depths->insert( depths->end(), acDepthsM.begin(), acDepthsM.end() );
  depths->insert( depths->end(), denDepthsM.begin(), denDepthsM.end() );
  std::sort( depths->begin(), depths->end() );
  depths->erase( std::unique( depths->begin(), depths->end() ), depths->end() );
}

// 深度轴预处理：过滤非有限深度、按深度稳定排序并合并同深点（LAS 允许递减 DEPT）。
bool prepareCurveAxis( const std::vector<double> &depths, const std::vector<float> &values,
                       std::vector<double> *xs, std::vector<float> *ys )
{
  std::vector<std::pair<double, float>> pairs;
  pairs.reserve( depths.size() );
  for( std::size_t i = 0; i < depths.size(); ++i )
  {
    if( !std::isfinite( depths[i] ) )
      continue;
    pairs.emplace_back( depths[i], values[i] );
  }
  std::stable_sort( pairs.begin(), pairs.end(),
                    []( const auto &a, const auto &b ) { return a.first < b.first; } );
  xs->clear();
  ys->clear();
  for( const auto &p : pairs )
  {
    if( !xs->empty() && !( p.first > xs->back() ) )
      continue;
    xs->push_back( p.first );
    ys->push_back( p.second );
  }
  return xs->size() >= 2;
}

float curveInterp( const std::vector<double> &xs, const std::vector<float> &ys, double x )
{
  if( x <= xs.front() )
    return ys.front();
  if( x >= xs.back() )
    return ys.back();
  const auto it = std::lower_bound( xs.begin(), xs.end(), x );
  const std::size_t hi = std::size_t( it - xs.begin() );
  const std::size_t lo = hi - 1;
  const double span = xs[hi] - xs[lo];
  if( !( span > 0.0 ) )
    return ys[lo];
  const double t = ( x - xs[lo] ) / span;
  return float( ys[lo] + t * ( ys[hi] - ys[lo] ) );
}

struct PreparedReflectivity
{
  bool ok = false;
  SyntheticError error = SyntheticError::None;
  SyntheticTraceDiagnostics diag;
  std::vector<double> rcTwt;
  std::vector<float> rc;
};

PreparedReflectivity prepareReflectivity( const std::vector<double> &acDepthsM,
                                          const std::vector<float> &acUsPerM,
                                          const std::vector<double> &denDepthsM,
                                          const std::vector<float> &denValues,
                                          const std::function<double( double )> &twtAt,
                                          const SyntheticTraceOptions &options )
{
  PreparedReflectivity out;
  const auto fail = [&out]( SyntheticError err ) {
    out.ok = false;
    out.error = err;
    return out;
  };
  if( acDepthsM.size() < 2 || acDepthsM.size() != acUsPerM.size() )
    return fail( SyntheticError::InvalidAc );
  if( denDepthsM.size() < 2 || denDepthsM.size() != denValues.size() )
    return fail( SyntheticError::InvalidDen );
  if( !twtAt )
    return fail( SyntheticError::InvalidTd );
  std::vector<double> acDepth, denDepth;
  std::vector<float> acVal, denVal;
  if( !prepareCurveAxis( acDepthsM, acUsPerM, &acDepth, &acVal ) )
    return fail( SyntheticError::InvalidAc );
  if( !prepareCurveAxis( denDepthsM, denValues, &denDepth, &denVal ) )
    return fail( SyntheticError::InvalidDen );

  if( options.strictValidation )
  {
    const double hz = options.rickerHz;
    const double piSq = std::acos( -1.0 ) * std::acos( -1.0 );
    const double f2 = hz * hz;
    if( !std::isfinite( hz ) || !( hz > kMinStrictRickerHz ) || !( hz < kMaxStrictRickerHz ) ||
        !std::isfinite( f2 ) || !( f2 > 0.0 ) || !std::isfinite( piSq * f2 ) || !( piSq * f2 > 0.0 ) )
      return fail( SyntheticError::InvalidFrequency );
  }

  std::vector<double> depths;
  mergeCurveDepths( acDepth, denDepth, &depths );
  out.diag.mergedDepthCount = static_cast<std::int64_t>( depths.size() );
  if( depths.size() < 2 )
    return fail( SyntheticError::EmptyReflectivity );

  // #1375：声波/密度缺测（NaN、LAS 空值 -999.25 等非正值）不得按阻抗 0 参与——
  // 否则界面反射系数成 ±1 满幅尖峰，整道归一后地质信号被压没。
  std::vector<double> z;
  std::vector<bool> zValid;
  z.reserve( depths.size() );
  zValid.reserve( depths.size() );
  for( std::size_t idx = 0; idx < depths.size(); ++idx )
  {
    if( ( idx & 4095U ) == 0U && options.cancelled && options.cancelled() )
      return fail( SyntheticError::Cancelled );
    const double d = depths[idx];
    const float dtUs = curveInterp( acDepth, acVal, d );
    const float rho = curveInterp( denDepth, denVal, d );
    const bool sampleValid =
        std::isfinite( dtUs ) && dtUs > 1e-6f && std::isfinite( rho ) && rho > 0.0f;
    const double v = sampleValid ? 1e6 / double( dtUs ) : 0.0;
    const double impedance = sampleValid ? double( rho ) * v : 0.0;
    if( options.strictValidation && !std::isfinite( impedance ) )
      return fail( SyntheticError::NonFiniteNumeric );
    z.push_back( impedance );
    zValid.push_back( sampleValid );
  }

  out.diag.totalIntervals = static_cast<std::int64_t>( z.size() - 1 );
  for( std::size_t i = 1; i < z.size(); ++i )
  {
    if( ( i & 4095U ) == 0U && options.cancelled && options.cancelled() )
      return fail( SyntheticError::Cancelled );
    if( !zValid[i] || !zValid[i - 1] )
    {
      ++out.diag.skippedInvalidImpedance;
      continue;
    }
    const double denom = z[i] + z[i - 1];
    if( denom < 1e-9 )
    {
      ++out.diag.skippedSmallDenom;
      continue;
    }
    const double r = ( z[i] - z[i - 1] ) / denom;
    if( std::abs( r ) < 1e-10 )
    {
      ++out.diag.skippedSmallReflectivity;
      continue;
    }
    const double twt = twtAt( ( depths[i] + depths[i - 1] ) * 0.5 );
    if( !std::isfinite( twt ) || twt <= 0.0 )
    {
      ++out.diag.skippedInvalidTwt;
      continue;
    }
    out.rcTwt.push_back( twt );
    out.rc.push_back( float( r ) );
  }
  out.diag.retainedInterfaces = static_cast<std::int64_t>( out.rcTwt.size() );
  if( out.rcTwt.empty() )
    return fail( SyntheticError::EmptyReflectivity );

  const auto minIt = std::min_element( out.rcTwt.begin(), out.rcTwt.end() );
  const auto maxIt = std::max_element( out.rcTwt.begin(), out.rcTwt.end() );
  out.diag.minRetainedTwtMs = *minIt;
  out.diag.maxRetainedTwtMs = *maxIt;
  out.diag.tStartMs = std::max( 0.0, out.diag.minRetainedTwtMs - kWaveletPadMs );
  out.diag.tEndMs = out.diag.maxRetainedTwtMs + kWaveletPadMs;

  if( options.strictValidation )
  {
    if( !std::isfinite( out.diag.tStartMs ) || !std::isfinite( out.diag.tEndMs ) ||
        !( out.diag.tStartMs + kOutputSampleIntervalMs > out.diag.tStartMs ) ||
        !( out.diag.tEndMs + kOutputSampleIntervalMs > out.diag.tEndMs ) )
      return fail( SyntheticError::GridStalled );
    const double span = out.diag.tEndMs - out.diag.tStartMs;
    if( !std::isfinite( span ) || span < 0.0 )
      return fail( SyntheticError::GridStalled );
    const double rawCount = std::floor( span / kOutputSampleIntervalMs ) + 1.0;
    if( !std::isfinite( rawCount ) || rawCount > double( std::numeric_limits<std::int64_t>::max() / 2 ) )
      return fail( SyntheticError::OutputCountExceeded );
    const std::int64_t count = static_cast<std::int64_t>( rawCount );
    out.diag.estimatedSamples = count;
    if( count <= 4 )
      return fail( SyntheticError::TooFewSamples );
    if( options.maxOutputSamples > 0 && count > options.maxOutputSamples )
      return fail( SyntheticError::OutputCountExceeded );
    if( out.diag.retainedInterfaces > 0 &&
        count > std::numeric_limits<std::int64_t>::max() / out.diag.retainedInterfaces )
      return fail( SyntheticError::WorkBudgetExceeded );
    out.diag.workOps = out.diag.retainedInterfaces * count;
    if( options.maxWorkOps > 0 && out.diag.workOps > options.maxWorkOps )
      return fail( SyntheticError::WorkBudgetExceeded );
  }

  out.ok = true;
  return out;
}

} // namespace

double interpTimeDepthLinear( const std::vector<double> &tdDepthM, const std::vector<double> &tdTwtMs, double depthM )
{
  if( tdDepthM.empty() || tdDepthM.size() != tdTwtMs.size() )
    return std::numeric_limits<double>::quiet_NaN();
  if( depthM < tdDepthM.front() || depthM > tdDepthM.back() )
    return std::numeric_limits<double>::quiet_NaN();
  const auto it = std::lower_bound( tdDepthM.begin(), tdDepthM.end(), depthM );
  const std::size_t hi = std::size_t( it - tdDepthM.begin() );
  if( hi == 0 )
    return tdTwtMs.front();
  const std::size_t lo = hi - 1;
  if( lo + 1 >= tdTwtMs.size() || !( tdDepthM[hi] > tdDepthM[lo] ) )
    return tdTwtMs[lo];
  const double f = ( depthM - tdDepthM[lo] ) / ( tdDepthM[hi] - tdDepthM[lo] );
  return tdTwtMs[lo] + f * ( tdTwtMs[hi] - tdTwtMs[lo] );
}

SyntheticTraceOutput preflightSyntheticTrace( const std::vector<double> &acDepthsM,
                                              const std::vector<float> &acUsPerM,
                                              const std::vector<double> &denDepthsM,
                                              const std::vector<float> &denValues,
                                              const std::function<double( double )> &twtAt,
                                              const SyntheticTraceOptions &options )
{
  SyntheticTraceOutput result;
  const PreparedReflectivity prep =
      prepareReflectivity( acDepthsM, acUsPerM, denDepthsM, denValues, twtAt, options );
  result.diag = prep.diag;
  result.ok = prep.ok;
  result.error = prep.error;
  return result;
}

SyntheticTraceOutput computeSyntheticTraceCore( const std::vector<double> &acDepthsM,
                                                const std::vector<float> &acUsPerM,
                                                const std::vector<double> &denDepthsM,
                                                const std::vector<float> &denValues,
                                                const std::function<double( double )> &twtAt,
                                                const SyntheticTraceOptions &options )
{
  SyntheticTraceOutput result;
  const PreparedReflectivity prep =
      prepareReflectivity( acDepthsM, acUsPerM, denDepthsM, denValues, twtAt, options );
  result.diag = prep.diag;
  if( !prep.ok )
  {
    result.error = prep.error;
    return result;
  }

  const double dtMs = kOutputSampleIntervalMs;
  const double tStart = prep.diag.tStartMs;
  const double tEnd = prep.diag.tEndMs;
  const double piSq = std::acos( -1.0 ) * std::acos( -1.0 );
  const double f2 = options.rickerHz * options.rickerHz;

  if( options.strictValidation && prep.diag.estimatedSamples > 0 )
  {
    result.twtMs.reserve( static_cast<std::size_t>( prep.diag.estimatedSamples ) );
    result.amplitude.reserve( static_cast<std::size_t>( prep.diag.estimatedSamples ) );
  }

  std::int64_t sampleIdx = 0;
  float rawMaxAbs = 0.0f;
  for( double t = tStart; t <= tEnd; t += dtMs )
  {
    if( ( sampleIdx & 63 ) == 0 && options.cancelled && options.cancelled() )
    {
      result.error = SyntheticError::Cancelled;
      return result;
    }
    if( options.strictValidation )
    {
      if( options.maxOutputSamples > 0 && sampleIdx >= options.maxOutputSamples )
      {
        result.error = SyntheticError::OutputCountExceeded;
        return result;
      }
      if( !( t + dtMs > t ) )
      {
        result.error = SyntheticError::GridStalled;
        return result;
      }
    }
    double amp = 0.0;
    for( std::size_t k = 0; k < prep.rcTwt.size(); ++k )
    {
      const double tau = t - prep.rcTwt[k];
      const double arg = piSq * f2 * ( tau / 1000.0 ) * ( tau / 1000.0 );
      amp += double( prep.rc[k] ) * ( 1.0 - 2.0 * arg ) * std::exp( -arg );
    }
    const float fAmp = float( amp );
    if( options.strictValidation && ( !std::isfinite( amp ) || !std::isfinite( fAmp ) ) )
    {
      result.error = SyntheticError::NonFiniteNumeric;
      return result;
    }
    rawMaxAbs = std::max( rawMaxAbs, std::abs( fAmp ) );
    result.twtMs.push_back( t );
    result.amplitude.push_back( fAmp );
    ++sampleIdx;
  }

  result.diag.rawMaxAbsBeforeNorm = rawMaxAbs;
  result.diag.estimatedSamples = static_cast<std::int64_t>( result.amplitude.size() );
  result.diag.workOps = prep.diag.retainedInterfaces * result.diag.estimatedSamples;

  if( options.strictValidation && ( !std::isfinite( rawMaxAbs ) || !( rawMaxAbs > 0.0f ) ) )
  {
    result.error = SyntheticError::ZeroAmplitude;
    return result;
  }

  const float maxAbs = std::max( 1e-12f, rawMaxAbs );
  result.diag.normDivisor = maxAbs;
  result.diag.flooredByNormMin = ( rawMaxAbs > 0.0f && rawMaxAbs < 1e-12f );

  for( float &v : result.amplitude )
  {
    v /= maxAbs;
    if( options.strictValidation && !std::isfinite( v ) )
    {
      result.error = SyntheticError::NonFiniteNumeric;
      return result;
    }
  }

  if( result.amplitude.size() <= 4 )
  {
    result.error = SyntheticError::TooFewSamples;
    return result;
  }

  result.ok = true;
  result.error = SyntheticError::None;
  return result;
}

} // namespace paleo::algorithms::synthetic

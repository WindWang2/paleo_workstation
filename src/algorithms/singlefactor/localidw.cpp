// 层：数据
#include "localidw.h"

#include "../geostat/kriging.h"
#include "../geostat/linsolve.h"
#include "../geostat/neighborhood.h"
#include "../geostat/variogram.h"

#include "curvekernel.h"
#include "faultpath.h"
#include "partition.h"
#include "support.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <limits>
#include <memory>
#include <optional>
#include <utility>

// 层：数据
namespace paleo::singlefactor
{
namespace
{

constexpr int kBatch = 512;

void clampKrigingParams( geostat::KrigingParams *params )
{
  if ( params->maxPoints > 0 )
  {
    params->maxPoints = std::clamp( params->maxPoints, 1, 64 );
    params->minPoints = std::clamp( params->minPoints, 1, params->maxPoints );
  }
  else
  {
    params->minPoints = std::max( params->minPoints, 1 );
  }
  if ( params->searchRadius < 0 )
    params->searchRadius = 0;
}

// P2 诚实回执：克里金邻域 K 在引擎内钳到 [1,64]（clampKrigingParams 同一规则），数值行为不变——只在请求值 != 钳后值时把「请求->生效」如实写进 issues。QC parameters 侧另记 kriging_max_points_effective（localdirectionalgorithm.cpp）。
// K=0（全样本）+ 搜索半径且样本数超矩阵预算上限 2895 时，每格邻域实际封顶 2895（evaluateBatch）。
void appendKrigingNeighbourhoodClampReceipt( const ResolvedParameters &params,
                                             std::size_t sampleCount,
                                             std::vector<std::string> &issues )
{
  if ( params.methodActual != "kriging" )
    return;
  const int maxRequested = params.krigingMaxPoints; const int minRequested = params.krigingMinPoints;
  if ( maxRequested > 0 )
  {
    const int maxEffective = std::clamp( maxRequested, 1, 64 ); const int minEffective = std::clamp( minRequested, 1, maxEffective );
    if ( maxEffective == maxRequested && minEffective == minRequested ) return;
    issues.push_back( "kriging_neighbourhood_clamped max_points " +
                      std::to_string( maxRequested ) + "->" + std::to_string( maxEffective ) +
                      " min_points " + std::to_string( minRequested ) + "->" + std::to_string( minEffective ) + "（邻域 K 上限 64）" );
  }
  else if ( minRequested < 1 )
  {
    issues.push_back( "kriging_neighbourhood_clamped max_points " + std::to_string( maxRequested ) +
                      "->" + std::to_string( maxRequested ) + " min_points " + std::to_string( minRequested ) + "->1（K=0 全样本，minPoints 钳到 1）" );
  }
  if ( maxRequested <= 0 && params.searchRadius && *params.searchRadius > 0.0 && sampleCount > static_cast<std::size_t>( geostat::kMaxGlobalFactorSamples ) )
    issues.push_back( "kriging_neighbourhood_clamped max_points 0->" + std::to_string( geostat::kMaxGlobalFactorSamples ) +
                      "（K=0 全样本邻域受矩阵预算上限封顶：样本数 " + std::to_string( sampleCount ) + "）" );
}

bool isVariogramUsable( const geostat::VariogramModel &model )
{
  return model.range > 0 && std::isfinite( model.range ) && model.nugget >= 0 &&
         model.sill >= 0 && std::isfinite( model.nugget ) && std::isfinite( model.sill );
}

struct DirTerm
{
  CurveKernel kernel;
  double reduction = 0;
  std::vector<double> wellGate;
  std::vector<std::array<double, 3>> wellTensor;
  bool anyWellGate = false;
};

struct SoftTerm
{
  CurveKernel kernel;
  double strength = 0;
  double radius = 1;
  double length = 0;
  std::vector<Point2> points;
  std::vector<double> station;
  std::vector<double> wellSides;
  std::vector<double> krigingSides;
};

struct Engine
{
  std::vector<Sample> wells;
  std::vector<DirTerm> directions;
  std::vector<SoftTerm> soft;
  ClusterModel clusters;
  ResolvedParameters params;
  // 方向41：methodActual=="kriging" 时 krigingValid 为真——evaluateBatch 用 krigingSamples/krigingIndex 自组 OK 方程组（含 MLA/软边界改造），不经过
  // geostat::KrigingSolver（其内部 dedupe+建索引对每分量引擎是纯重复计算，方向04 D12 移除了该从未被消费的构造）。

  std::vector<geostat::Sample> krigingSamples;
  geostat::detail::NeighborIndex krigingIndex;
  geostat::VariogramModel variogramModel;
  geostat::KrigingParams krigingParams;
  bool krigingValid = false;
  // PW-079：全样本模式（maxPoints<=0 且无半径）下、无方向线改造度量的格子方程组矩阵与待估点无关——构造时一次分解，逐格只回代。
  bool krigingGlobal = false;
  bool krigingGlobalOk = false;
  geostat::LuWorkspace krigingGlobalLu;
  double krigingGlobalScale = 0.0; // #720：全局分解的行归一化尺度（回代缩放右端/方差）
  // D2-01：有硬屏障时用 FaultPathMetric 绕行距离，避免同分量内直线穿过屏障。
  std::optional<FaultPathMetric> pathMetric;
  std::optional<FaultPathMetric> krigingPathMetric;
};

  // 变差函数参数 → geostat 模型（各向异性 ratio<1 = 主轴给反，PW-037；不设方位/ratio 即各向同性）。
  geostat::VariogramModel variogramModelOf( const ResolvedParameters &params )
  {
    geostat::VariogramModel model;
    if ( params.variogramModel == "exponential" )
      model.type = geostat::VariogramModelType::Exponential;
    else if ( params.variogramModel == "gaussian" )
      model.type = geostat::VariogramModelType::Gaussian;
    else
      model.type = geostat::VariogramModelType::Spherical;
    model.nugget = params.nugget;
    model.sill = params.sill;
    model.range = params.range;
    // ratio<1 透传（VariogramModel 内部按 1/ratio + 方位 +90° 处理）：旧式一律钳到 1，把 krigingsurface R3-8 拟合出的各向异性静默丢成各向同性。
    const double ratio = params.variogramAnisotropyRatio;
    model.anisotropyRatio = ( ratio > 0.0 && std::isfinite( ratio ) ) ? ratio : 1.0;
    model.azimuthDeg = params.variogramAzimuthDeg >= 0.0 ? params.variogramAzimuthDeg : 0.0;
    return geostat::regularizedForKriging( model ); // PW-018：高斯零块金下限
  }

bool badSamples( const std::vector<Sample> &samples, std::string *message )
{
  for ( const Sample &sample : samples )
  {
    if ( !std::isfinite( sample.x ) || !std::isfinite( sample.y ) || !std::isfinite( sample.value ) )
    {
      if ( message )
        *message = "样本含非有限坐标或数值";
      return true;
    }
  }
  return false;
}

Point2 interpolateLine( const SoftTerm &soft, double station )
{
  const double s = std::clamp( station, 0.0, soft.length );
  if ( soft.points.empty() )
    return {};
  if ( soft.points.size() == 1 || !( soft.length > 0.0 ) )
    return soft.points.front();
  for ( std::size_t i = 1; i < soft.points.size(); ++i )
  {
    if ( soft.station[i] + 1e-15 < s && i + 1 < soft.points.size() )
      continue;
    const double seg = soft.station[i] - soft.station[i - 1];
    if ( !( seg > 1e-12 ) )
      return soft.points[i];
    const double t = std::clamp( ( s - soft.station[i - 1] ) / seg, 0.0, 1.0 );
    return Point2{ soft.points[i - 1].x + t * ( soft.points[i].x - soft.points[i - 1].x ),
                   soft.points[i - 1].y + t * ( soft.points[i].y - soft.points[i - 1].y ) };
  }
  return soft.points.back();
}

double sideOf( const SoftTerm &soft, Point2 point )
{
  double best = std::numeric_limits<double>::infinity();
  double station = 0;
  for ( std::size_t i = 1; i < soft.points.size(); ++i )
  {
    const Point2 a = soft.points[i - 1];
    const Point2 b = soft.points[i];
    const double vx = b.x - a.x;
    const double vy = b.y - a.y;
    const double len2 = vx * vx + vy * vy;
    if ( !( len2 > 1e-24 ) )
      continue;
    const double len = std::sqrt( len2 );
    const double t = std::clamp( ( ( point.x - a.x ) * vx + ( point.y - a.y ) * vy ) / len2, 0.0, 1.0 );
    const double dist = std::hypot( point.x - ( a.x + t * vx ), point.y - ( a.y + t * vy ) );
    if ( dist < best )
    {
      best = dist;
      station = soft.station[i - 1] + t * len;
    }
  }
  const Point2 foot = interpolateLine( soft, station );
  const double h = std::max( soft.radius * 0.1, 1e-9 );
  const Point2 a = interpolateLine( soft, std::max( 0.0, station - h ) );
  const Point2 b = interpolateLine( soft, std::min( soft.length, station + h ) );
  const double norm = std::max( std::hypot( b.x - a.x, b.y - a.y ), 1e-12 );
  const double tx = ( b.x - a.x ) / norm;
  const double ty = ( b.y - a.y ) / norm;
  const double signedCross = tx * ( point.y - foot.y ) - ty * ( point.x - foot.x );
  return std::tanh( signedCross / std::max( soft.radius * 0.25, 1e-9 ) );
}

std::vector<FaultLine> hardBarrierLines( const std::vector<ConstraintLine> &constraints )
{
  std::vector<FaultLine> lines;
  for ( const ConstraintLine &line : constraints )
  {
    if ( !line.enabled || line.semantic != Semantic::HardBarrier || line.points.size() < 2 )
      continue;
    FaultLine fl;
    fl.points = line.points;
    lines.push_back( std::move( fl ) );
  }
  return lines;
}

// 按硬屏障几何预构建共享绕行图，供所有连通分量与克里金/IDW 引擎复用。
std::shared_ptr<const FaultPathMetric::SharedBarrierGraph>
buildSharedBarrierGraphForSamples( const std::vector<Sample> &samples, const std::vector<FaultLine> &lines )
{
  if ( lines.empty() ) return {};
  std::vector<Point2> ref;
  ref.reserve( samples.size() );
  for ( const Sample &s : samples ) ref.push_back( Point2{ s.x, s.y } );
  return FaultPathMetric::buildSharedBarrierGraph( lines, ref, 1.0, 0.0 );
}

bool attachPathMetrics( Engine *engine, const std::shared_ptr<const FaultPathMetric::SharedBarrierGraph> &g,
                        std::string *message )
{
  if ( !engine || !g || g->segments.empty() ) return true;
  if ( g->budgetExceeded ) { if ( message ) *message = "断层折线节点/段数超绕行图预算（请简化硬屏障几何）"; return false; }
  auto build = [&]( const auto &src, std::optional<FaultPathMetric> *out ) {
    if ( src.empty() ) return;
    std::vector<Point2> xy; xy.reserve( src.size() );
    for ( const auto &s : src ) xy.push_back( Point2{ s.x, s.y } );
    out->emplace( xy, g );
  };
  build( engine->wells, &engine->pathMetric );
  if ( engine->krigingValid ) build( engine->krigingSamples, &engine->krigingPathMetric );
  return true;
}

double combineDistance2( double metricD2, double euclid2, double pathDistance )
{
  if ( !std::isfinite( pathDistance ) )
    return std::numeric_limits<double>::infinity();
  const double path2 = pathDistance * pathDistance;
  if ( euclid2 > 0.0 && path2 > euclid2 * ( 1.0 + 1e-12 ) )
    return metricD2 * ( path2 / euclid2 );
  return metricD2;
}

template <typename Result>
bool rejectKrigingOverBudget( const Engine &engine, Result *result )
{
  if ( !engine.krigingValid || engine.krigingGlobal || engine.krigingParams.maxPoints > 0 ||
       engine.krigingParams.searchRadius > 0 )
    return false;
  result->status = Status::BudgetExceeded;
  result->message = "全样本克里金井数超分解预算（请设置 KRIGING_MAX_POINTS 或搜索半径）";
  return true;
}

Engine makeEngine( const std::vector<Sample> &wells, const ResolvedParameters &params )
{
  Engine engine;
  engine.wells = wells;
  engine.params = params;
  std::vector<Point2> wellXy;
  wellXy.reserve( wells.size() );
  for ( const Sample &sample : wells )
    wellXy.push_back( Point2{ sample.x, sample.y } );
  for ( const ResolvedDirection &direction : params.directions )
  {
    if ( !( direction.ratio > 1.0 ) || !( direction.influence > 0.0 ) || direction.points.size() < 2 )
      continue;
    const double core = std::min( std::max( direction.core, 0.0 ), direction.influence * 0.95 );
    DirTerm term{ CurveKernel( direction.points, direction.influence, core ),
                  1.0 - std::pow( direction.ratio, -2.0 ), {}, {}, false };
    term.kernel.evaluateInto( wellXy.data(), static_cast<int>( wellXy.size() ), term.wellGate, term.wellTensor );
    term.anyWellGate = std::any_of( term.wellGate.begin(), term.wellGate.end(), []( double g ) { return g > 0.0; } );
    engine.directions.push_back( std::move( term ) );
  }
  for ( const ResolvedSoft &boundary : params.soft )
  {
    if ( !( boundary.strength > 0.0 ) || !( boundary.radius > 0.0 ) || boundary.points.size() < 2 )
      continue;
    SoftTerm term{ CurveKernel( boundary.points, boundary.radius, boundary.radius * 0.25 ),
                   std::clamp( boundary.strength, 0.0, 0.8 ),
                   boundary.radius,
                   0,
                   boundary.points,
                   {},
                   {} };
    term.station.resize( term.points.size(), 0 );
    for ( std::size_t i = 1; i < term.points.size(); ++i )
    {
      const double seg = std::hypot( term.points[i].x - term.points[i - 1].x,
                                      term.points[i].y - term.points[i - 1].y );
      term.station[i] = term.station[i - 1] + ( seg > 1e-12 ? seg : 0 );
    }
    term.length = term.station.empty() ? 0 : term.station.back();
    term.wellSides.reserve( wellXy.size() );
    for ( const Point2 &xy : wellXy )
      term.wellSides.push_back( sideOf( term, xy ) );
    engine.soft.push_back( std::move( term ) );
  }
  engine.clusters = buildClusters( wells, params.clusterSpan );
  if ( params.methodActual == "kriging" && !wells.empty() )
  {
    std::vector<geostat::Sample> geostatSamples;
    geostatSamples.reserve( wells.size() );
    for ( const Sample &sample : wells )
    {
      if ( std::isfinite( sample.x ) && std::isfinite( sample.y ) && std::isfinite( sample.value ) )
        geostatSamples.push_back( geostat::Sample{ sample.x, sample.y, sample.value } );
    }
    engine.variogramModel = variogramModelOf( params );
    engine.krigingParams.maxPoints = params.krigingMaxPoints;
    engine.krigingParams.minPoints = params.krigingMinPoints;
    if ( params.searchRadius )
      engine.krigingParams.searchRadius = *params.searchRadius;
    clampKrigingParams( &engine.krigingParams );

    int merged = 0;
    engine.krigingSamples = geostat::detail::dedupeSamples( geostatSamples, &merged );
    if ( !engine.krigingSamples.empty() && isVariogramUsable( engine.variogramModel ) )
    {
      engine.krigingIndex = geostat::detail::NeighborIndex::build( engine.krigingSamples );
      engine.krigingValid = true;
      // #802：上限按矩阵内存预算推导（geostat/kriging.h：kMaxGlobalFactorSamples），与 geostat 侧同一数量级口径（旧魔数 4000 → 峰值 ≈256 MiB）。
      if ( engine.krigingParams.maxPoints <= 0 && !( engine.krigingParams.searchRadius > 0 ) &&
           engine.krigingSamples.size() <=
               static_cast<std::size_t>( geostat::kMaxGlobalFactorSamples ) )
      {
        engine.krigingGlobal = true;
        const int n = static_cast<int>( engine.krigingSamples.size() );
        const int n1 = n + 1;
        std::vector<double> a( static_cast<std::size_t>( n1 ) * n1, 0.0 );
        for ( int i = 0; i < n; ++i )
        {
          const geostat::Sample &si = engine.krigingSamples[static_cast<std::size_t>( i )];
          for ( int j = i + 1; j < n; ++j )
          {
            const geostat::Sample &sj = engine.krigingSamples[static_cast<std::size_t>( j )];
            const double gamma = engine.variogramModel.semivariance( si.x - sj.x, si.y - sj.y );
            a[static_cast<std::size_t>( i ) * n1 + j] = gamma;
            a[static_cast<std::size_t>( j ) * n1 + i] = gamma;
          }
          a[static_cast<std::size_t>( i ) * n1 + n] = 1.0;
          a[static_cast<std::size_t>( n ) * n1 + i] = 1.0;
        }
        // #720：分解前按物理块尺度归一化（Lagrange 边不动）——Γ 块随基台值缩放而 Lagrange 边固定为 1，LU 末主元 ~n/sill 会掉到列主元下限被误判奇异（整幅 NumericalFailure）。尺度记进 engine，回代时右端按同尺度缩放、方差乘回（λ 与 estimate 不变）。
        engine.krigingGlobalScale =
            geostat::scaleKrigingSystemRows( a, n1, n );
        engine.krigingGlobalOk = geostat::luFactor( a, n1, engine.krigingGlobalLu );
      }
    }

    for ( SoftTerm &term : engine.soft )
    {
      term.krigingSides.reserve( engine.krigingSamples.size() );
      for ( const geostat::Sample &s : engine.krigingSamples )
        term.krigingSides.push_back( sideOf( term, Point2{ s.x, s.y } ) );
    }
  }
  return engine;
}

void evaluateBatch( const Engine &engine, const std::vector<Point2> &queries, std::vector<double> &values,
                    std::vector<double> &influence, int *krigingCells = nullptr,
                    int *idwFallbackCells = nullptr, const Control *control = nullptr )
{
  const int nQuery = static_cast<int>( queries.size() );
  const int nWell = static_cast<int>( engine.wells.size() );
  values.assign( static_cast<std::size_t>( nQuery ), std::numeric_limits<double>::quiet_NaN() );
  influence.assign( static_cast<std::size_t>( nQuery ), 0 );
  if ( nQuery == 0 || nWell == 0 )
    return;
  std::vector<std::vector<double>> dirGate( engine.directions.size() );
  std::vector<std::vector<std::array<double, 3>>> dirTensor( engine.directions.size() );
  for ( std::size_t d = 0; d < engine.directions.size(); ++d )
  {
    engine.directions[d].kernel.evaluateInto( queries.data(), nQuery, dirGate[d], dirTensor[d] );
  }
  std::vector<std::vector<double>> softGate( engine.soft.size() );
  std::vector<std::vector<double>> softSide( engine.soft.size() );
  for ( std::size_t s = 0; s < engine.soft.size(); ++s )
  {
    std::vector<std::array<double, 3>> unused;
    engine.soft[s].kernel.evaluateInto( queries.data(), nQuery, softGate[s], unused );
    softSide[s].resize( static_cast<std::size_t>( nQuery ) );
    for ( int q = 0; q < nQuery; ++q )
      softSide[s][static_cast<std::size_t>( q )] = sideOf( engine.soft[s], queries[static_cast<std::size_t>( q )] );
  }
  const std::vector<double> clusterW = engine.clusters.weights( queries, nWell );
  const double exponent = -engine.params.power / 2.0;
  const bool inverseSquare = engine.params.power == 2.0;
  const int minPoints = engine.params.minPoints;
  const int maxPoints = engine.params.maxPoints;
  const bool useSearch = engine.params.searchRadius.has_value();
  const double search2 = useSearch ? ( *engine.params.searchRadius ) * ( *engine.params.searchRadius ) : 0;
  std::vector<double> distance2( static_cast<std::size_t>( nWell ) );
  std::vector<double> weights( static_cast<std::size_t>( nWell ) );
  const std::vector<double> batchPathD = ( !engine.krigingValid && engine.pathMetric ) ? engine.pathMetric->distances( queries, control ) : std::vector<double>{};
  if ( !engine.krigingValid && engine.pathMetric && batchPathD.empty() && nQuery > 0 && nWell > 0 ) return;
  for ( int q = 0; q < nQuery; ++q )
  {
    if ( control && control->cancelled && control->cancelled() )
      break;
    const Point2 query = queries[static_cast<std::size_t>( q )];
    for ( std::size_t d = 0; d < engine.directions.size(); ++d )
    {
      if ( engine.directions[d].anyWellGate )
        influence[static_cast<std::size_t>( q )] =
            std::max( influence[static_cast<std::size_t>( q )], dirGate[d][static_cast<std::size_t>( q )] );
    }

    bool krigingUnavailable = false;
    if ( engine.krigingValid )
    {
      // 1. 采样点精确内插：如果查询点在某样本坐标容差内，直接返回精确真值
      bool exactSampleFound = false;
      for ( const geostat::Sample &sample : engine.krigingSamples )
      {
        if ( geostat::detail::samePoint( query.x, query.y, sample.x, sample.y ) )
        {
          values[static_cast<std::size_t>( q )] = sample.value;
          if ( krigingCells )
            ++( *krigingCells );
          exactSampleFound = true;
          break;
        }
      }
      if ( exactSampleFound )
        continue;

      // 2. 邻域搜索
      std::vector<std::uint32_t> neighborhood;
      // K=0（全样本）且井数大时每格 (n+1)^2 矩阵可达数 GB（20000 井 =
      // 3.2GB，bad_alloc 直接打穿任务线程）——按 512MiB 矩阵预算封顶邻域
      // 数（超预算取最近 K 点；全样本语义在大井数下本就不可行）。显式
      // maxPoints 同闸：UI 旋钮限 4–64，但脚本/批处理参数无上界校验。
      const std::size_t kMatrixBudgetElems = ( 512u << 20 ) / sizeof( double );
      const int kMaxByMatrixBudget = static_cast<int>( std::min(
          std::sqrt( static_cast<double>( kMatrixBudgetElems ) ), static_cast<double>( geostat::kMaxGlobalFactorSamples ) ) );
      const int k = std::min( engine.krigingParams.maxPoints > 0
                                  ? engine.krigingParams.maxPoints
                                  : static_cast<int>( engine.krigingIndex.size() ),
                              kMaxByMatrixBudget );
      double totalGateEarly = 0.0;
      for ( std::size_t d = 0; d < engine.directions.size(); ++d )
        totalGateEarly += dirGate[d][static_cast<std::size_t>( q )];
      const bool useGlobalFactor =
          engine.krigingGlobal && ( engine.directions.empty() || !( totalGateEarly > 0.0 ) );
      if ( useGlobalFactor )
      {
        neighborhood.resize( engine.krigingSamples.size() );
        for ( std::size_t i = 0; i < neighborhood.size(); ++i )
          neighborhood[i] = static_cast<std::uint32_t>( i );
      }
      else
      {
        // D2-03：邻域在变差/MLA 度量下检索；有硬屏障时再叠加绕行距离（D2-01）。
        auto metricDistance2ForSearch = [&]( double dx, double dy ) -> double {
          const double euc2 = dx * dx + dy * dy;
          if ( engine.directions.empty() || !( totalGateEarly > 0.0 ) )
            return geostat::AnisotropyMetric::from( engine.variogramModel ).distance2( dx, dy );
          double adj = 0.0;
          for ( std::size_t d = 0; d < engine.directions.size(); ++d )
          {
            const double g = dirGate[d][static_cast<std::size_t>( q )];
            if ( !( g > 0.0 ) )
              continue;
            const double r = engine.directions[d].reduction;
            const auto &T = dirTensor[d][static_cast<std::size_t>( q )];
            adj += g * r * tangentEnergy( dx, dy, T );
          }
          adj /= std::max( totalGateEarly, 1.0 );
          return std::max( euc2 - adj, 0.01 * euc2 );
        };
        const double minScale =
            ( !engine.directions.empty() && totalGateEarly > 0.0 ) ? 0.1 : 1.0;
        if ( engine.krigingPathMetric )
        {
          const std::vector<double> pathD = engine.krigingPathMetric->distances( { &query, 1 }, control );
          if ( pathD.empty() && !engine.krigingSamples.empty() ) break;
          std::vector<std::pair<double, std::uint32_t>> candidates;
          candidates.reserve( engine.krigingSamples.size() );
          const double cutoff = engine.krigingParams.searchRadius;
          for ( std::size_t i = 0; i < engine.krigingSamples.size(); ++i )
          {
            const geostat::Sample &sample = engine.krigingSamples[i];
            const double dx = sample.x - query.x, dy = sample.y - query.y;
            const double d2 = combineDistance2( metricDistance2ForSearch( dx, dy ), dx * dx + dy * dy, pathD[i] );
            if ( !std::isfinite( d2 ) )
              continue;
            if ( cutoff > 0 && d2 > cutoff * cutoff )
              continue;
            candidates.push_back( { d2, static_cast<std::uint32_t>( i ) } );
          }
          const int take = std::min( k, static_cast<int>( candidates.size() ) );
          if ( take > 0 )
            std::partial_sort( candidates.begin(), candidates.begin() + take, candidates.end(),
                               []( const auto &a, const auto &b ) { return a.first != b.first ? a.first < b.first : a.second < b.second; } );
          neighborhood.resize( static_cast<std::size_t>( take ) );
          for ( int i = 0; i < take; ++i )
            neighborhood[static_cast<std::size_t>( i )] = candidates[static_cast<std::size_t>( i )].second;
        }
        else
        {
          engine.krigingIndex.queryNearestMeasured( query.x, query.y, k,
                                                     engine.krigingParams.searchRadius,
                                                     metricDistance2ForSearch, minScale,
                                                     &neighborhood );
        }
      }

      // 覆盖闸口径（krigingsurface.h：克里金侧 = 半径闸 + krigingMinPoints）。
      // DomainExtrapolation 下 resolveParameters 把 searchRadius reset 成空值
      // （support.cpp），纯最近 K 模式——此时 minPoints 闸不能再挂在半径分支上
      // （否则恒假、只剩 empty()，配置的 krigingMinPoints 被无声绕过）。最少 1
      // 口井才建方程；krigingMinPoints<=0（钳后）时与 empty() 等价。
      const int krigingMinPoints = std::max( engine.krigingParams.minPoints, 1 );
      if ( static_cast<int>( neighborhood.size() ) < krigingMinPoints )
      {
        krigingUnavailable = true;
      }
      else
      {
        const int n = static_cast<int>( neighborhood.size() );
        const int n1 = n + 1;
        std::vector<double> a( useGlobalFactor ? 0 : static_cast<std::size_t>( n1 ) * n1, 0.0 );
        std::vector<double> b( static_cast<std::size_t>( n1 ), 0.0 );

        // 方向引导线：局部张量场改造距离度量 (MLA)
        double totalGate = 0.0;
        for ( std::size_t d = 0; d < engine.directions.size(); ++d )
          totalGate += dirGate[d][static_cast<std::size_t>( q )];

        auto metricDistance2 = [&]( double dx, double dy ) -> double {
          const double euc2 = dx * dx + dy * dy;
          if ( engine.directions.empty() || !( totalGate > 0.0 ) )
            return euc2;
          double adj = 0.0;
          for ( std::size_t d = 0; d < engine.directions.size(); ++d )
          {
            const double g = dirGate[d][static_cast<std::size_t>( q )];
            if ( !( g > 0.0 ) )
              continue;
            const double r = engine.directions[d].reduction;
            const auto &T = dirTensor[d][static_cast<std::size_t>( q )];
            adj += g * r * tangentEnergy( dx, dy, T );
          }
          adj /= std::max( totalGate, 1.0 );
          return std::max( euc2 - adj, 0.01 * euc2 );
        };

        for ( int i = 0; i < n; ++i )
        {
          const geostat::Sample &si = engine.krigingSamples[neighborhood[static_cast<std::size_t>( i )]];
          for ( int j = useGlobalFactor ? n : i + 1; j < n; ++j )
          {
            const geostat::Sample &sj = engine.krigingSamples[neighborhood[static_cast<std::size_t>( j )]];
            double gamma = 0.0;
            if ( !engine.directions.empty() && totalGate > 0.0 )
            {
              const double d2 = metricDistance2( si.x - sj.x, si.y - sj.y );
              gamma = engine.variogramModel.semivariance( std::sqrt( d2 ) );
            }
            else
            {
              gamma = engine.variogramModel.semivariance( si.x - sj.x, si.y - sj.y );
            }
            a[static_cast<std::size_t>( i ) * n1 + j] = gamma;
            a[static_cast<std::size_t>( j ) * n1 + i] = gamma;
          }
          if ( !useGlobalFactor )
          {
            a[static_cast<std::size_t>( i ) * n1 + n] = 1.0;
            a[static_cast<std::size_t>( n ) * n1 + i] = 1.0;
          }

          // 软边界：跨界样本有效距离膨胀衰减
          const std::uint32_t sampleIdx = neighborhood[static_cast<std::size_t>( i )];
          double penalty = 0.0;
          for ( std::size_t s = 0; s < engine.soft.size(); ++s )
          {
            const double qSide = softSide[s][static_cast<std::size_t>( q )];
            const double wSide = engine.soft[s].krigingSides[sampleIdx];
            const double opposite = ( 1.0 - qSide * wSide ) * 0.5;
            penalty = std::max( penalty, engine.soft[s].strength * softGate[s][static_cast<std::size_t>( q )] * opposite );
          }
          penalty = std::clamp( penalty, 0.0, 0.99 );

          const double dx = si.x - query.x;
          const double dy = si.y - query.y;
          double gamma_i = 0.0;
          if ( !engine.directions.empty() && totalGate > 0.0 )
          {
            const double d2 = metricDistance2( dx, dy );
            const double hEff = std::sqrt( d2 ) / std::sqrt( 1.0 - penalty );
            gamma_i = engine.variogramModel.semivariance( hEff );
          }
          else
          {
            const double factor = 1.0 / std::sqrt( 1.0 - penalty );
            gamma_i = engine.variogramModel.semivariance( dx * factor, dy * factor );
          }
          b[static_cast<std::size_t>( i )] = gamma_i;
        }
        b[static_cast<std::size_t>( n )] = 1.0;

        std::vector<double> solution;
        bool solved = false;
        // #720：Γ 块与 Lagrange 边量级悬殊时 LU 末主元 ~n/sill 掉到列主元下限
        // （按 Lagrange 列=1 取 1e-12）被误判 singular——按物理块尺度归一化前
        // n 行与 b 再解；解出的 μ 与由 b 算出的方差小一个 systemScale 因子
        // （λ 与 estimate 不变），后面乘回。
        double systemScale = 0.0;
        if ( useGlobalFactor )
        {
          if ( engine.krigingGlobalScale > 0.0 )
          {
            systemScale = engine.krigingGlobalScale;
            for ( int i = 0; i < n; ++i )
              b[static_cast<std::size_t>( i )] /= systemScale;
          }
          solved = engine.krigingGlobalOk;
          if ( solved )
            geostat::luSolve( engine.krigingGlobalLu, n1, b, solution );
        }
        else
        {
          systemScale = geostat::scaleKrigingSystemRows( a, n1, n, &b );
          solved = geostat::solveDenseLu( a, n1, b, solution );
        }
        if ( !solved )
        {
          krigingUnavailable = true;
        }
        else
        {
          double estimate = 0.0;
          double lambdaB = 0.0; // Σλᵢ·bᵢ（b 可能已按 systemScale 归一化）
          double absWeightSum = 0.0;
          for ( int i = 0; i < n; ++i )
          {
            const double weight = solution[static_cast<std::size_t>( i )];
            absWeightSum += std::fabs( weight );
            estimate += weight * engine.krigingSamples[neighborhood[static_cast<std::size_t>( i )]].value;
            lambdaB += weight * b[static_cast<std::size_t>( i )];
          }
          // #720：行归一化（矩阵与右端同步）不改变解——μ 不缩放，只有缩放后
          // b 算出的 λᵀb 项小一个 systemScale 因子，方差按 scale·(λᵀb) + μ 拼回。
          double variance = ( systemScale > 0.0 ? systemScale * lambdaB : lambdaB ) +
                            solution[static_cast<std::size_t>( n )]; // + μ

          // #802：病态闸与 geostat 侧共用同一口径（krigingWeightsAdmissible）——
          // 旧样式只查非有限，大幅正负相消的权重静默写进面。不过关即该格落 IDW。
          if ( !std::isfinite( estimate ) || !std::isfinite( variance ) ||
               !geostat::krigingWeightsAdmissible( absWeightSum ) )
          {
            krigingUnavailable = true;
          }
          else
          {
            const double varianceScale = std::max( 1.0, engine.variogramModel.nugget + engine.variogramModel.sill );
            if ( variance < 0.0 )
            {
              if ( variance < -1e-9 * varianceScale )
                krigingUnavailable = true;
              else
                variance = 0.0;
            }
            if ( !krigingUnavailable )
            {
              values[static_cast<std::size_t>( q )] = estimate;
              if ( krigingCells )
                ++( *krigingCells );
              continue;
            }
          }
        }
      }
    }
    std::vector<double> singlePathD;
    const double *pathRow = !batchPathD.empty() ? batchPathD.data() + static_cast<std::size_t>( q ) * nWell : nullptr;
    if ( !pathRow && engine.pathMetric ) {
      singlePathD = engine.pathMetric->distances( { &query, 1 }, control );
      if ( singlePathD.empty() && nWell > 0 ) break;
      pathRow = singlePathD.data();
    }
    double nearest = std::numeric_limits<double>::infinity();
    for ( int w = 0; w < nWell; ++w )
    {
      const double dx = query.x - engine.wells[static_cast<std::size_t>( w )].x;
      const double dy = query.y - engine.wells[static_cast<std::size_t>( w )].y;
      const double euclidean2 = dx * dx + dy * dy;
      double adjustment = 0;
      double total = 0;
      for ( std::size_t d = 0; d < engine.directions.size(); ++d )
      {
        const double activation = dirGate[d][static_cast<std::size_t>( q )] *
                                  engine.directions[d].wellGate[static_cast<std::size_t>( w )];
        const std::array<double, 3> tensor{
            0.5 * ( dirTensor[d][static_cast<std::size_t>( q )][0] +
                    engine.directions[d].wellTensor[static_cast<std::size_t>( w )][0] ),
            0.5 * ( dirTensor[d][static_cast<std::size_t>( q )][1] +
                    engine.directions[d].wellTensor[static_cast<std::size_t>( w )][1] ),
            0.5 * ( dirTensor[d][static_cast<std::size_t>( q )][2] +
                    engine.directions[d].wellTensor[static_cast<std::size_t>( w )][2] ) };
        adjustment += activation * engine.directions[d].reduction * tangentEnergy( dx, dy, tensor );
        total += activation;
        if ( engine.directions[d].anyWellGate )
          influence[static_cast<std::size_t>( q )] =
              std::max( influence[static_cast<std::size_t>( q )], dirGate[d][static_cast<std::size_t>( q )] );
      }
      double d2 = std::max( euclidean2 - adjustment / std::max( total, 1.0 ), 0.0 );
      // 仅真正绕障时按 (path/euclid)^2 等比放大各向异性度量，可见井对保留方向线压缩。
      if ( pathRow ) d2 = combineDistance2( d2, euclidean2, pathRow[static_cast<std::size_t>( w )] );
      distance2[static_cast<std::size_t>( w )] = d2;
      nearest = std::min( nearest, d2 );
    }
    if ( !std::isfinite( nearest ) )
      nearest = 1;
    nearest = std::max( nearest, 1e-20 );
    for ( int w = 0; w < nWell; ++w )
    {
      const double base = std::max( distance2[static_cast<std::size_t>( w )], 1e-20 ) / nearest;
      // distance2 已平方：默认 power=2 的指数为 -1，倒数与通用 pow 等价。
      // 保留相同 base 归一化/舍入顺序，其他（含非整数）幂仍走通用路径。
      weights[static_cast<std::size_t>( w )] = inverseSquare ? 1.0 / base : std::pow( base, exponent );
    }
    if ( !clusterW.empty() )
    {
      for ( int w = 0; w < nWell; ++w )
        weights[static_cast<std::size_t>( w )] *= clusterW[static_cast<std::size_t>( q ) * static_cast<std::size_t>( nWell ) +
                                                            static_cast<std::size_t>( w )];
    }
    if ( !engine.soft.empty() )
    {
      for ( int w = 0; w < nWell; ++w )
      {
        double penalty = 0;
        for ( std::size_t s = 0; s < engine.soft.size(); ++s )
        {
          const double opposite =
              ( 1.0 - softSide[s][static_cast<std::size_t>( q )] * engine.soft[s].wellSides[static_cast<std::size_t>( w )] ) *
              0.5;
          penalty = std::max( penalty, engine.soft[s].strength * softGate[s][static_cast<std::size_t>( q )] * opposite );
        }
        weights[static_cast<std::size_t>( w )] *= 1.0 - penalty;
      }
    }
    if ( useSearch && search2 > 0.0 )
    {
      // D2-05：搜索半径与权重使用同一度量（各向异性 / 绕障路径），不再按欧氏截断。
      for ( int w = 0; w < nWell; ++w )
      {
        const double taper = std::max( 1.0 - distance2[static_cast<std::size_t>( w )] / search2, 0.0 );
        weights[static_cast<std::size_t>( w )] *= taper * taper;
      }
    }
    if ( maxPoints > 0 && maxPoints < nWell )
    {
      std::vector<double> order = distance2;
      std::nth_element( order.begin(), order.begin() + maxPoints, order.end() );
      double limit = std::max( order[static_cast<std::size_t>( maxPoints )], 1e-20 );
      // PW-087：第 k 近与第 k+1 近等距（中垂线上 maxPoints=1、规则井网中心）时
      // taper(1−d²/limit) 把入选井权重全部置 0 → NaN 格。并列时把界放到并列
      // 距离之上，等距井分得相同（极小）权重，不再全灭。
      const double kth = *std::max_element( order.begin(), order.begin() + maxPoints );
      if ( kth >= limit * ( 1.0 - 1e-12 ) )
        limit = std::max( kth, 1e-20 ) * ( 1.0 + 1e-6 );
      for ( int w = 0; w < nWell; ++w )
      {
        const double taper = std::max( 1.0 - distance2[static_cast<std::size_t>( w )] / limit, 0.0 );
        weights[static_cast<std::size_t>( w )] *= taper * taper;
      }
    }
    double sum = 0;
    double valueSum = 0;
    int positive = 0;
    for ( int w = 0; w < nWell; ++w )
    {
      const double weight = weights[static_cast<std::size_t>( w )];
      if ( !( weight > 0.0 ) || !std::isfinite( weight ) )
        continue;
      ++positive;
      sum += weight;
      valueSum += weight * engine.wells[static_cast<std::size_t>( w )].value;
    }
    double value = std::numeric_limits<double>::quiet_NaN();
    if ( positive >= minPoints && sum != 0.0 && std::isfinite( sum ) && std::isfinite( valueSum ) )
      value = valueSum / std::max( sum, 1e-30 );
    double exactSum = 0;
    int exactCount = 0;
    for ( int w = 0; w < nWell; ++w )
    {
      if ( geostat::detail::samePoint( query.x, query.y, engine.wells[static_cast<std::size_t>( w )].x,
                                       engine.wells[static_cast<std::size_t>( w )].y ) )
      {
        exactSum += engine.wells[static_cast<std::size_t>( w )].value;
        ++exactCount;
      }
    }
    if ( exactCount > 0 )
      value = exactSum / static_cast<double>( exactCount );
    if ( krigingUnavailable && idwFallbackCells && std::isfinite( value ) )
      ++( *idwFallbackCells );
    values[static_cast<std::size_t>( q )] = value;
  }
}

void appendIssues( const PreparedInput &input, std::vector<std::string> &issues )
{
  issues.insert( issues.end(), input.ignored.begin(), input.ignored.end() );
  for ( const ConstraintLine &line : input.constraints )
  {
    if ( !line.enabled )
      issues.push_back( line.stableId + " disabled" );
    else if ( line.semantic == Semantic::ContourStop )
      issues.push_back( line.stableId + " contour_stop_does_not_change_analysis" );
    else if ( line.semantic == Semantic::CartographicDetour )
      issues.push_back( line.stableId + " cartographic_detour_not_analysis_constraint" );
    else if ( line.semantic == Semantic::Ignored )
      issues.push_back( line.stableId + " ignored" );
  }
}

bool stopped( const Control &control )
{
  return control.cancelled && control.cancelled();
}

void report( const Control &control, double value )
{
  if ( control.progress )
    control.progress( std::clamp( value, 0.0, 1.0 ) );
}

} // namespace

QueryResult evaluateAt( const PreparedInput &input, std::span<const Point2> queryPoints,
                        const ResolvedParameters &parameters, const Control &control )
{
  QueryResult result;
  result.resolved = parameters;
  appendIssues( input, result.issues );
  appendKrigingNeighbourhoodClampReceipt( parameters, input.samples.size(), result.issues );
  if ( stopped( control ) )
  {
    result.status = Status::Cancelled;
    result.message = "已取消";
    return result;
  }
  if ( !parameters.autosApplied )
  {
    result.status = Status::InvalidInput;
    result.message = "参数尚未解析";
    return result;
  }
  if ( !( parameters.power > 0.0 ) || !std::isfinite( parameters.power ) )
  {
    result.status = Status::InvalidInput;
    result.message = "power 必须为有限正数";
    return result;
  }
  std::string sampleError;
  if ( badSamples( input.samples, &sampleError ) )
  {
    result.status = Status::InvalidInput;
    result.message = sampleError;
    return result;
  }
  if ( input.samples.empty() )
  {
    result.status = Status::InvalidInput;
    result.message = "没有可用井点";
    return result;
  }
  for ( const Point2 &query : queryPoints )
  {
    if ( !std::isfinite( query.x ) || !std::isfinite( query.y ) )
    {
      result.status = Status::InvalidInput;
      result.message = "查询点含非有限坐标";
      return result;
    }
  }
  ResolvedParameters effectiveParams = parameters;
  for ( const ConstraintLine &line : input.constraints )
  {
    if ( !line.enabled )
      continue;
    if ( line.semantic == Semantic::DirectionGuide && line.ratio > 1.0 && line.points.size() >= 2 )
    {
      bool found = false;
      for ( const auto &d : effectiveParams.directions )
      {
        if ( d.id == line.stableId )
        {
          found = true;
          break;
        }
      }
      if ( !found )
      {
        ResolvedDirection resolved;
        resolved.id = line.stableId;
        resolved.ratio = line.ratio;
        resolved.influence = line.influenceRadius > 0.0 ? line.influenceRadius : 50.0;
        resolved.core = line.coreRadius > 0.0 ? line.coreRadius : 0.0;
        resolved.points = line.points;
        effectiveParams.directions.push_back( std::move( resolved ) );
      }
    }
    else if ( line.semantic == Semantic::InterpretiveBoundary && line.softStrength > 0.0 && line.points.size() >= 2 )
    {
      bool found = false;
      for ( const auto &s : effectiveParams.soft )
      {
        if ( s.id == line.stableId )
        {
          found = true;
          break;
        }
      }
      if ( !found )
      {
        ResolvedSoft resolved;
        resolved.id = line.stableId;
        resolved.radius = line.softRadius > 0.0 ? line.softRadius : 25.0;
        resolved.strength = std::clamp( line.softStrength, 0.0, 0.8 );
        resolved.points = line.points;
        effectiveParams.soft.push_back( std::move( resolved ) );
      }
    }
  }
  Engine engine = makeEngine( input.samples, effectiveParams );
  if ( rejectKrigingOverBudget( engine, &result ) )
    return result;
  std::string pathError;
  const auto sharedGraph = buildSharedBarrierGraphForSamples( input.samples, hardBarrierLines( input.constraints ) );
  if ( !attachPathMetrics( &engine, sharedGraph, &pathError ) )
  {
    result.status = Status::BudgetExceeded;
    result.message = pathError;
    return result;
  }
  result.values.assign( queryPoints.size(), std::numeric_limits<double>::quiet_NaN() );
  result.influence.assign( queryPoints.size(), 0 );
  const int total = static_cast<int>( queryPoints.size() );
  int done = 0;
  const auto cancelQuery = [&]() {
    result.status = Status::Cancelled; result.message = "已取消";
    result.values.clear(); result.influence.clear(); return result;
  };
  for ( std::size_t start = 0; start < queryPoints.size(); start += static_cast<std::size_t>( kBatch ) )
  {
    if ( stopped( control ) ) return cancelQuery();
    const std::size_t count = std::min( static_cast<std::size_t>( kBatch ), queryPoints.size() - start );
    std::vector<Point2> batch( queryPoints.begin() + static_cast<std::ptrdiff_t>( start ), queryPoints.begin() + static_cast<std::ptrdiff_t>( start + count ) );
    std::vector<double> values;
    std::vector<double> influence;
    // 点查询面也给克里金回落计数：QueryResult 没有专门字段，落进 issues 如实说明（否则带 kriging 标签的调用方拿到「部分克里金 + 部分 IDW」的混合值而无标记）。
    int krigingCells = 0;
    int idwFallbackCells = 0;
    evaluateBatch( engine, batch, values, influence, &krigingCells, &idwFallbackCells, &control );
    if ( stopped( control ) ) return cancelQuery();
    result.krigingCells += krigingCells;
    result.idwFallbackCells += idwFallbackCells;
    for ( std::size_t i = 0; i < count; ++i )
    {
      result.values[start + i] = values[i];
      result.influence[start + i] = influence[i];
    }
    done += static_cast<int>( count );
    report( control, total ? static_cast<double>( done ) / static_cast<double>( total ) : 1 );
  }
  if ( result.idwFallbackCells > 0 )
  {
    result.issues.push_back( "kriging_point_fallback " + std::to_string( result.idwFallbackCells ) +
                             "（这些查询点没解出克里金值，用同参数 IDW 权重给出）" );
  }
  result.status = Status::Ok;
  return result;
}

SurfaceResult evaluateLocalIdw( const PreparedInput &input, const GridSpec &grid,
                                const ResolvedParameters &parameters, const Control &control )
{
  SurfaceResult result;
  result.resolved = parameters;
  appendIssues( input, result.issues );
  appendKrigingNeighbourhoodClampReceipt( parameters, input.samples.size(), result.issues );
  if ( stopped( control ) )
  {
    result.status = Status::Cancelled;
    result.message = "已取消";
    return result;
  }
  if ( !parameters.autosApplied )
  {
    result.status = Status::InvalidInput;
    result.message = "参数尚未解析";
    return result;
  }
  if ( input.domain.empty() )
  {
    result.status = Status::InvalidInput;
    result.message = "成图域为空";
    return result;
  }
  std::string budgetError;
  if ( !gridBudgetOk( grid, static_cast<int>( input.samples.size() ), &budgetError ) )
  {
    result.status = Status::BudgetExceeded;
    result.message = budgetError;
    return result;
  }
  std::string sampleError;
  if ( badSamples( input.samples, &sampleError ) )
  {
    result.status = Status::InvalidInput;
    result.message = sampleError;
    return result;
  }
  if ( input.samples.empty() )
  {
    result.status = Status::InvalidInput;
    result.message = "没有可用井点";
    return result;
  }
  const std::size_t cells = static_cast<std::size_t>( grid.cols ) * static_cast<std::size_t>( grid.rows );
  result.values.assign( cells, std::numeric_limits<double>::quiet_NaN() );
  result.marks.assign( cells, 0 );
  result.components.assign( cells, -1 );
  bool useBarriers = false;
  for ( const ConstraintLine &line : input.constraints )
  {
    if ( line.enabled && line.semantic == Semantic::HardBarrier && line.points.size() >= 2 )
      useBarriers = true;
  }
  BarrierGrid barriers;
  if ( useBarriers )
  {
    // 屏障模型分派：grid_connectivity_v1（默认，有限端可绕行）或 interpretation_partition_v1（自由端延界 + node-safe 洪泛，两侧不共享井）。
    barriers = parameters.hardBarrierModel == "interpretation_partition_v1"
                   ? labelInterpretationPartition( grid, input.constraints, input.samples,
                                                   parameters.tolerance, &control )
                   : labelHardBarriers( grid, input.constraints, input.samples,
                                        parameters.tolerance, &control );
    if ( !barriers.error.empty() )
    {
      // #417：栅格化/预算失败——如实报输入错误，不再把空 component 当成功结果逐格下标（越界）。
      result.status = Status::InvalidInput;
      result.message = barriers.error;
      result.values.clear();
      result.marks.clear();
      result.components.clear();
      return result;
    }
    if ( barriers.barrierCells < 0 )
    {
      result.status = Status::Cancelled;
      result.message = "已取消";
      result.values.clear();
      result.marks.clear();
      result.components.clear();
      return result;
    }
    if ( !barriers.ambiguous.empty() )
    {
      result.status = Status::InvalidInput;
      result.message = "硬屏障上的井点归属不明确";
      result.ambiguous = barriers.ambiguous;
      result.values.clear();
      result.marks.clear();
      result.components.clear();
      return result;
    }
    result.components = barriers.component;
    result.consumedBarrierIds = barriers.consumedIds;
  }
  report( control, 0.05 );
  const int componentCount = useBarriers ? std::max( barriers.componentCount, 0 ) : 1;
  std::vector<std::vector<int>> wellsOf( static_cast<std::size_t>( componentCount ) );
  if ( !useBarriers )
  {
    wellsOf[0].resize( input.samples.size() );
    for ( int i = 0; i < static_cast<int>( input.samples.size() ); ++i )
      wellsOf[0][static_cast<std::size_t>( i )] = i;
  }
  else
  {
    for ( int i = 0; i < static_cast<int>( barriers.sampleComponent.size() ); ++i )
    {
      const int comp = barriers.sampleComponent[static_cast<std::size_t>( i )];
      if ( comp >= 0 && comp < componentCount )
        wellsOf[static_cast<std::size_t>( comp )].push_back( i );
    }
  }
  std::vector<Engine> engines;
  engines.reserve( static_cast<std::size_t>( componentCount ) );
  for ( int comp = 0; comp < componentCount; ++comp )
  {
    std::vector<Sample> subset;
    subset.reserve( wellsOf[static_cast<std::size_t>( comp )].size() );
    for ( int index : wellsOf[static_cast<std::size_t>( comp )] )
      subset.push_back( input.samples[static_cast<std::size_t>( index )] );
    engines.push_back( makeEngine( subset, parameters ) );
    if ( rejectKrigingOverBudget( engines.back(), &result ) )
      return result;
  }
  if ( const std::vector<FaultLine> barrierLines = hardBarrierLines( input.constraints ); !barrierLines.empty() )
  {
    const auto sharedGraph = buildSharedBarrierGraphForSamples( input.samples, barrierLines );
    std::string pathError;
    for ( Engine &engine : engines )
    {
      if ( !attachPathMetrics( &engine, sharedGraph, &pathError ) )
      {
        result.status = Status::BudgetExceeded;
        result.message = pathError;
        result.values.clear();
        result.marks.clear();
        result.components.clear();
        return result;
      }
    }
  }
  std::vector<std::vector<int>> cellsOf( static_cast<std::size_t>( componentCount ) );
  std::vector<int> regionCells( static_cast<std::size_t>( std::max( componentCount, 1 ) ), 0 );
  for ( int row = 0; row < grid.rows; ++row )
  {
    if ( stopped( control ) )
    {
      result.status = Status::Cancelled;
      result.message = "已取消";
      result.values.clear();
      result.marks.clear();
      result.components.clear();
      return result;
    }
    for ( int column = 0; column < grid.cols; ++column )
    {
      const std::size_t index = static_cast<std::size_t>( row ) * static_cast<std::size_t>( grid.cols ) +
                                static_cast<std::size_t>( column );
      const Point2 center = cellCenter( grid, column, row );
      if ( !pointInDomain( input.domain, center, parameters.tolerance ) )
      {
        result.components[index] = -1;
        continue;
      }
      if ( useBarriers && barriers.component[index] == -2 )
      {
        result.marks[index] = 3;
        continue;
      }
      const int comp = useBarriers ? barriers.component[index] : 0;
      if ( comp < 0 )
        continue;
      cellsOf[static_cast<std::size_t>( comp )].push_back( static_cast<int>( index ) );
      ++regionCells[static_cast<std::size_t>( comp )];
    }
  }
  const double cellArea = std::abs( grid.pixelWidth * grid.pixelHeight );
  for ( int comp = 0; comp < componentCount; ++comp )
  {
    if ( wellsOf[static_cast<std::size_t>( comp )].empty() && regionCells[static_cast<std::size_t>( comp )] > 0 )
    {
      UnsupportedRegion region;
      region.id = comp;
      region.area = cellArea * static_cast<double>( regionCells[static_cast<std::size_t>( comp )] );
      region.reason = "硬隔断无井闭合区";
      result.unsupported.push_back( region );
    }
  }
  int filledBatches = 0;
  int totalBatches = 0;
  for ( const std::vector<int> &indices : cellsOf )
    totalBatches += static_cast<int>( ( indices.size() + static_cast<std::size_t>( kBatch ) - 1 ) / static_cast<std::size_t>( kBatch ) );
  const double supportR = parameters.supportedRadius;
  const int supportMin = std::max( parameters.supportedMinPoints, 1 );
  const bool extrapolation = parameters.coverage == CoverageMode::DomainExtrapolation;
  for ( int comp = 0; comp < componentCount; ++comp )
  {
    const std::vector<int> &indices = cellsOf[static_cast<std::size_t>( comp )];
    const Engine &engine = engines[static_cast<std::size_t>( comp )];
    const auto cancelSurface = [&]() {
      result.status = Status::Cancelled; result.message = "已取消";
      result.values.clear(); result.marks.clear(); result.components.clear(); return result;
    };
    for ( std::size_t start = 0; start < indices.size(); start += static_cast<std::size_t>( kBatch ) )
    {
      if ( stopped( control ) ) return cancelSurface();
      const std::size_t count = std::min( static_cast<std::size_t>( kBatch ), indices.size() - start );
      std::vector<Point2> batch;
      batch.reserve( count );
      for ( std::size_t i = 0; i < count; ++i )
      {
        const int index = indices[start + i];
        const int column = index % grid.cols;
        const int row = index / grid.cols;
        batch.push_back( cellCenter( grid, column, row ) );
      }
      std::vector<double> values;
      std::vector<double> influence;
      evaluateBatch( engine, batch, values, influence, &result.krigingCells, &result.idwFallbackCells, &control );
      if ( stopped( control ) ) return cancelSurface();
      for ( std::size_t i = 0; i < count; ++i )
      {
        const std::size_t index = static_cast<std::size_t>( indices[start + i] );
        const double value = values[i];
        result.values[index] = value;
        if ( !std::isfinite( value ) )
        {
          result.marks[index] = 0;
          continue;
        }
        if ( !extrapolation )
        {
          result.marks[index] = 1;
          continue;
        }
        int near = 0;
        bool exact = false;
        for ( const Sample &sample : engine.wells )
        {
          const double dx = batch[i].x - sample.x;
          const double dy = batch[i].y - sample.y;
          const double d2 = dx * dx + dy * dy;
          if ( geostat::detail::samePoint( batch[i].x, batch[i].y, sample.x, sample.y ) )
            exact = true;
          if ( supportR > 0.0 && d2 < supportR * supportR )
            ++near;
        }
        result.marks[index] = ( exact || near >= supportMin ) ? 1 : 2;
      }
      ++filledBatches;
      const double frac = totalBatches ? static_cast<double>( filledBatches ) / static_cast<double>( totalBatches ) : 1;
      report( control, 0.05 + 0.95 * frac );
    }
  }
  for ( std::uint8_t mark : result.marks )
  {
    if ( mark == 0 )
      ++result.nodataCells;
    else if ( mark == 1 )
      ++result.finiteCells;
    else if ( mark == 2 )
    {
      ++result.finiteCells;
      ++result.extrapolatedCells;
    }
    else if ( mark == 3 )
      ++result.barrierCells;
  }
  if ( result.unsupported.empty() )
    report( control, 1 );
  if ( !result.unsupported.empty() && parameters.requireFullCoverage )
  {
    result.status = Status::InvalidInput;
    result.message = "存在无井硬隔断区，已按 requireFullCoverage 拒绝";
    return result;
  }
  // 外推模式不得用全局均值填无井硬区：无样本连通区保持 NaN。
  for ( const UnsupportedRegion &region : result.unsupported )
  {
    for ( std::size_t index = 0; index < cells; ++index )
    {
      if ( result.components[index] == region.id && std::isfinite( result.values[index] ) )
      {
        result.status = Status::NumericalFailure;
        result.message = "无井硬隔断区出现了数值";
        return result;
      }
    }
  }
  result.status = Status::Ok;
  if ( totalBatches == 0 )
    report( control, 1 );
  return result;
}

} // namespace paleo::singlefactor

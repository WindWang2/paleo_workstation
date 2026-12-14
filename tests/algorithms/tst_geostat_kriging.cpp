// 层：数据（测试壳位于 tests/，被测对象为普通克里金核）
#include <QtTest/QtTest>
#include "../support/paleo_qtest_batch.h"

#include "algorithms/geostat/kriging.h"

#include <cmath>
#include <limits>
#include <vector>

using namespace paleo::geostat;

namespace
{

VariogramModel sphericalModel()
{
  VariogramModel model;
  model.type = VariogramModelType::Spherical;
  model.nugget = 1;
  model.sill = 3;
  model.range = 30;
  return model;
}

GridSpec makeGrid( int cols, int rows, double x0, double y0, double cell )
{
  GridSpec grid;
  grid.cols = cols;
  grid.rows = rows;
  grid.originX = x0;
  grid.originY = y0;
  grid.pixelWidth = cell;
  grid.pixelHeight = -cell;
  return grid;
}

std::vector<Sample> samplesPastFactorCap()
{
  std::vector<Sample> samples;
  const int n = kMaxGlobalFactorSamples + 1;
  samples.reserve( static_cast<std::size_t>( n ) );
  for ( int i = 0; i < n; ++i )
    samples.push_back( Sample{ static_cast<double>( i ), 0.0, static_cast<double>( i % 5 ) } );
  return samples;
}

} // namespace

class GeostatKrigingTests : public QObject
{
  Q_OBJECT
private slots:
    void globalModeFactorsOnceMatchesLocal();
    void overCapNeighborhoodReturnsInvalidInput();
    void neighborhoodWithinFactorCapStillSolves();
    void gaussianZeroNuggetStaysInDataRange();
  void exactAtSamplePoints();
  void gridPipelineMatchesPointQueries();
  void singleSampleIsConstantWithAsymptoticVariance();
  void twoEqualDistanceMidpointIsMean();
  void pureNuggetHandCheckFourByFour();
  void asymmetricTwoSampleHandCheck();
  void varianceGrowsWithDistance();
  void radiusModeLeavesFarCellsNodata();
  void duplicatesMergeToMean();
  void cancelledAndInvalid();
  void zeroSignalAndNonFiniteModelRejected();
  void neighborhoodPrefersAnisotropyMetric();
};

void GeostatKrigingTests::exactAtSamplePoints()
{
  // 克里金固有性质：样本点处估值 = 样本值（精确断言），估计方差 = 0
  std::vector<Sample> samples;
  const double coords[] = { 0, 17, 33, 51, 68 };
  int index = 0;
  for ( double y : coords )
    for ( double x : coords )
    {
      const double value = std::sin( 0.11 * x ) + 0.7 * std::cos( 0.05 * y ) + 10;
      samples.push_back( Sample{ x, y, value } );
      ++index;
    }
  const VariogramModel model = sphericalModel();
  KrigingParams params;
  double scale = 1;
  for ( const Sample &sample : samples )
  {
    const KrigingPointResult result = ordinaryKrigingAt( sample.x, sample.y, samples, model, params );
    QVERIFY2( result.ok, qPrintable( QStringLiteral( "sample %1" ).arg( sample.x ) ) );
    scale = std::max( scale, std::fabs( sample.value ) );
    QVERIFY2( std::fabs( result.estimate - sample.value ) <= 1e-9 * scale,
              qPrintable( QStringLiteral( "est=%1 z=%2" ).arg( result.estimate ).arg( sample.value ) ) );
    QVERIFY2( result.variance <= 1e-8 * ( model.nugget + model.sill ),
              qPrintable( QStringLiteral( "var=%1" ).arg( result.variance ) ) );
  }
  ( void )index;
}

void GeostatKrigingTests::gridPipelineMatchesPointQueries()
{
  std::vector<Sample> samples;
  for ( int row = 0; row < 5; ++row )
    for ( int column = 0; column < 5; ++column )
      samples.push_back( Sample{ column * 20.0, row * 20.0,
                                 std::sin( 0.2 * column ) + 0.3 * row + 5 } );
  const VariogramModel model = sphericalModel();
  KrigingParams params;
  // 网格像元中心对准样本点：整场走一遍核路径，与单点 API 对拍
  const GridSpec grid = makeGrid( 5, 5, -10, 90, 20 );
  const KrigingResult result = ordinaryKriging( samples, grid, model, params );
  QCOMPARE( result.status, Status::Ok );
  QCOMPARE( result.finiteCells, 25 );
  QCOMPARE( result.nodataCells, 0 );
  QCOMPARE( result.solverFailures, 0 );
  for ( int row = 0; row < 5; ++row )
    for ( int column = 0; column < 5; ++column )
    {
      // 网格行 0 = 最大 y（north-up），样本按 y 升序生成 → 行反转映射
      const std::size_t cell = static_cast<std::size_t>( row ) * 5 + column;
      const Sample &sample = samples[static_cast<std::size_t>( 4 - row ) * 5 + column];
      QVERIFY2( std::fabs( result.estimate[cell] - sample.value ) <= 1e-9 * 10,
                qPrintable( QStringLiteral( "cell %1 est=%2 z=%3" )
                                .arg( static_cast<double>( cell ) )
                                .arg( result.estimate[cell] )
                                .arg( sample.value ) ) );
    }
}

void GeostatKrigingTests::singleSampleIsConstantWithAsymptoticVariance()
{
  const std::vector<Sample> samples = { Sample{ 0, 0, 3.25 } };
  const VariogramModel model = sphericalModel();
  KrigingParams params;
  const GridSpec grid = makeGrid( 40, 40, -1000, 1000, 50 );
  const KrigingResult result = ordinaryKriging( samples, grid, model, params );
  QCOMPARE( result.status, Status::Ok );
  QCOMPARE( result.finiteCells, 1600 );
  for ( double value : result.estimate )
    QVERIFY( std::fabs( value - 3.25 ) <= 1e-9 );

  // 单样本远点：σ² = 2γ(h) → 趋近 2×(块金+拱高)。均值未知的代价，
  // 严格 OK 下的渐近（提示词「块金+拱高」是简单克里金口径，见 progress 文档）。
  // 递增断言用变程内距离（变程外 γ 饱和，方差持平是数学事实不是 bug）。
  const KrigingPointResult nearPoint = ordinaryKrigingAt( 3, 0, samples, model, params );
  const KrigingPointResult midPoint = ordinaryKrigingAt( 15, 0, samples, model, params );
  const KrigingPointResult farPoint = ordinaryKrigingAt( 5000, 0, samples, model, params );
  const double totalSill = model.nugget + model.sill;
  QVERIFY( nearPoint.variance < midPoint.variance && midPoint.variance < farPoint.variance );
  QVERIFY2( std::fabs( farPoint.variance - 2 * totalSill ) <= 1e-6 * totalSill,
            qPrintable( QStringLiteral( "far var=%1 expect=%2" )
                            .arg( farPoint.variance ).arg( 2 * totalSill ) ) );
  QVERIFY( std::fabs( nearPoint.estimate - 3.25 ) <= 1e-9 );
}

void GeostatKrigingTests::twoEqualDistanceMidpointIsMean()
{
  const std::vector<Sample> samples = { Sample{ -10, 0, 1 }, Sample{ 10, 0, 5 } };
  const VariogramModel model = sphericalModel();
  KrigingParams params;
  const KrigingPointResult result = ordinaryKrigingAt( 0, 0, samples, model, params );
  QVERIFY( result.ok );
  QVERIFY2( std::fabs( result.estimate - 3.0 ) <= 1e-9,
            qPrintable( QStringLiteral( "est=%1" ).arg( result.estimate ) ) );
  // 对称闭式：λ=1/2，μ = γ(d) − γ(2d)/2，σ² = 2γ(d) − γ(2d)/2（d=10）
  const double expectedVariance = 2 * model.semivariance( 10 ) - 0.5 * model.semivariance( 20 );
  QVERIFY2( std::fabs( result.variance - expectedVariance ) <= 1e-9 * ( model.nugget + model.sill ),
            qPrintable( QStringLiteral( "var=%1 expect=%2" )
                            .arg( result.variance ).arg( expectedVariance ) ) );
}

void GeostatKrigingTests::pureNuggetHandCheckFourByFour()
{
  // 3 样本 + Lagrange = 4×4 克氏方程组。纯块金闭式解：
  // λᵢ = 1/n，μ = C(n−1)/n，估值 = 样本均值，σ² = C(1 + 1/n)。
  const std::vector<Sample> samples = {
    Sample{ 0, 0, 1 }, Sample{ 40, 5, 2 }, Sample{ 7, 33, 6 },
  };
  VariogramModel model;
  model.type = VariogramModelType::Spherical;
  model.nugget = 2;
  model.sill = 0;
  model.range = 1;
  KrigingParams params;
  const KrigingPointResult result = ordinaryKrigingAt( 13, 21, samples, model, params );
  QVERIFY( result.ok );
  QVERIFY2( std::fabs( result.estimate - 3.0 ) <= 1e-12 * 6,
            qPrintable( QStringLiteral( "est=%1" ).arg( result.estimate ) ) );
  const double expectedVariance = 2.0 * ( 1.0 + 1.0 / 3.0 );
  QVERIFY2( std::fabs( result.variance - expectedVariance ) <= 1e-9,
            qPrintable( QStringLiteral( "var=%1 expect=%2" )
                            .arg( result.variance ).arg( expectedVariance ) ) );
}

void GeostatKrigingTests::asymmetricTwoSampleHandCheck()
{
  // 2 样本 3×3 加边方程组的手工代数解（与核内 LU 独立推导对拍）：
  // [0 g10 1][λ1]   [g2]      λ2 = 1−λ1；g10(1−2λ1) = g2−g8
  // [g10 0 1][λ2] = [g8]  →   μ = g8 − g10·λ1
  // [1  1 0][μ ]    [1 ]
  const std::vector<Sample> samples = { Sample{ 0, 0, 2 }, Sample{ 10, 0, 6 } };
  const VariogramModel model = sphericalModel();
  const double g2 = model.semivariance( 2 );
  const double g8 = model.semivariance( 8 );
  const double g10 = model.semivariance( 10 );
  const double lambda1 = 0.5 * ( 1 - ( g2 - g8 ) / g10 );
  const double lambda2 = 1 - lambda1;
  const double mu = g8 - g10 * lambda1;
  const double expectedEstimate = lambda1 * 2 + lambda2 * 6;
  const double expectedVariance = lambda1 * g2 + lambda2 * g8 + mu;

  KrigingParams params;
  const KrigingPointResult result = ordinaryKrigingAt( 2, 0, samples, model, params );
  QVERIFY( result.ok );
  QVERIFY2( std::fabs( result.estimate - expectedEstimate ) <= 1e-10 * 6,
            qPrintable( QStringLiteral( "est=%1 expect=%2" )
                            .arg( result.estimate ).arg( expectedEstimate ) ) );
  QVERIFY2( std::fabs( result.variance - expectedVariance ) <= 1e-10 * 8,
            qPrintable( QStringLiteral( "var=%1 expect=%2" )
                            .arg( result.variance ).arg( expectedVariance ) ) );
}

void GeostatKrigingTests::varianceGrowsWithDistance()
{
  const std::vector<Sample> samples = { Sample{ 0, 0, 5 }, Sample{ 30, 0, 7 }, Sample{ 0, 30, 9 } };
  const VariogramModel model = sphericalModel();
  KrigingParams params;
  const KrigingPointResult nearResult = ordinaryKrigingAt( 5, 5, samples, model, params );
  const KrigingPointResult midResult = ordinaryKrigingAt( 15, 15, samples, model, params );
  const KrigingPointResult farResult = ordinaryKrigingAt( 300, 300, samples, model, params );
  QVERIFY( nearResult.ok && midResult.ok && farResult.ok );
  QVERIFY( nearResult.variance < midResult.variance );
  QVERIFY( midResult.variance < farResult.variance );
  // 远点趋近总基台量级（簇状样本外推渐近，上界 2×总基台）
  QVERIFY( farResult.variance > 0.9 * ( model.nugget + model.sill ) );
  QVERIFY( farResult.variance <= 2 * ( model.nugget + model.sill ) * ( 1 + 1e-6 ) );
}

void GeostatKrigingTests::radiusModeLeavesFarCellsNodata()
{
  std::vector<Sample> samples;
  for ( int i = 0; i < 10; ++i )
    samples.push_back( Sample{ 10.0 * i, 0, std::sin( 0.3 * i ) } );
  const VariogramModel model = sphericalModel();
  KrigingParams params;
  params.searchRadius = 15;
  params.minPoints = 2;
  const GridSpec grid = makeGrid( 30, 15, -10, 40, 5 );
  const KrigingResult result = ordinaryKriging( samples, grid, model, params );
  QCOMPARE( result.status, Status::Ok );
  QVERIFY( result.finiteCells > 0 );
  QVERIFY( result.nodataCells > 0 );
  QVERIFY( result.solverFailures == 0 );
}

void GeostatKrigingTests::duplicatesMergeToMean()
{
  std::vector<Sample> samples = {
    Sample{ 0, 0, 2 }, Sample{ 0, 0, 4 }, Sample{ 50, 0, 8 },
  };
  const VariogramModel model = sphericalModel();
  KrigingParams params;
  const KrigingPointResult atDuplicate = ordinaryKrigingAt( 0, 0, samples, model, params );
  QVERIFY( atDuplicate.ok );
  QVERIFY2( std::fabs( atDuplicate.estimate - 3.0 ) <= 1e-9,
            qPrintable( QStringLiteral( "est=%1（重合均值 3）" ).arg( atDuplicate.estimate ) ) );
  const GridSpec grid = makeGrid( 5, 5, -5, 5, 2.5 );
  const KrigingResult result = ordinaryKriging( samples, grid, model, params );
  QCOMPARE( result.status, Status::Ok );
  QCOMPARE( result.mergedDuplicates, 1 );
}

void GeostatKrigingTests::cancelledAndInvalid()
{
  std::vector<Sample> samples;
  for ( int row = 0; row < 8; ++row )
    for ( int column = 0; column < 8; ++column )
      samples.push_back( Sample{ column * 10.0, row * 10.0, double( row + column ) } );
  const VariogramModel model = sphericalModel();
  KrigingParams params;
  const GridSpec grid = makeGrid( 120, 120, -5, 85, 0.7 ); // 14400 格 > 2048 检查间隔
  Control control;
  control.cancelled = [] { return true; };
  const KrigingResult cancelled = ordinaryKriging( samples, grid, model, params, control );
  QCOMPARE( cancelled.status, Status::Cancelled );

  const KrigingResult invalid = ordinaryKriging( {}, grid, model, params );
  QVERIFY( invalid.status == Status::InvalidInput );
  VariogramModel broken = model;
  broken.range = 0;
  QVERIFY( ordinaryKriging( samples, grid, broken, params ).status == Status::InvalidInput );
}

void GeostatKrigingTests::zeroSignalAndNonFiniteModelRejected()
{
  // D2：零信号模型（nugget=sill=0，γ≡0）修复前穿过 modelUsable → Γ 全零、
  // 加边矩阵 LU 判奇异 → 每格失败而 Status 仍 Ok（全场 nodata 冒充成功）。
  std::vector<Sample> samples;
  for ( int row = 0; row < 6; ++row )
    for ( int column = 0; column < 6; ++column )
      samples.push_back( Sample{ column * 10.0, row * 10.0, double( row + column ) } );
  const GridSpec grid = makeGrid( 20, 20, -5, 55, 2.5 );
  KrigingParams params;

  VariogramModel zeroSignal = sphericalModel();
  zeroSignal.nugget = 0;
  zeroSignal.sill = 0;
  const KrigingResult gridRejected = ordinaryKriging( samples, grid, zeroSignal, params );
  QCOMPARE( gridRejected.status, Status::InvalidInput );
  QVERIFY( gridRejected.message.find( "total sill" ) != std::string::npos );
  const KrigingSolver pointRejected( samples, zeroSignal, params );
  QVERIFY( !pointRejected.valid() );

  // D4：azimuthDeg/anisotropyRatio 非有限时 semivariance(dx,dy) 静默塌缩
  // （γ≡0 → 矩阵奇异），与零信号同型——入口一并拒绝。
  VariogramModel nanAzimuth = sphericalModel();
  nanAzimuth.anisotropyRatio = 2;
  nanAzimuth.azimuthDeg = std::numeric_limits<double>::quiet_NaN();
  QCOMPARE( ordinaryKriging( samples, grid, nanAzimuth, params ).status, Status::InvalidInput );

  VariogramModel nanRatio = sphericalModel();
  nanRatio.anisotropyRatio = std::numeric_limits<double>::quiet_NaN();
  QCOMPARE( ordinaryKriging( samples, grid, nanRatio, params ).status, Status::InvalidInput );

  // 参照：各向异性有限参数（合法组合）不受影响。
  VariogramModel anisotropic = sphericalModel();
  anisotropic.anisotropyRatio = 2;
  anisotropic.azimuthDeg = 45;
  const KrigingResult ok = ordinaryKriging( samples, grid, anisotropic, params );
  QCOMPARE( ok.status, Status::Ok );
  QCOMPARE( ok.estimate.size(), std::size_t( 400 ) );
}

void GeostatKrigingTests::gaussianZeroNuggetStaysInDataRange()
{
  // PW-018：高斯 + nugget=0 + 近距井——修复前估值 2227（数据 [10,30]）且 ok=true。
  VariogramModel model;
  model.type = VariogramModelType::Gaussian;
  model.nugget = 0;
  model.sill = 100;
  model.range = 1000;
  KrigingParams params;
  params.maxPoints = 16;
  for ( double sep : { 50.0, 10.0, 5.0, 1.0 } )
  {
    const std::vector<Sample> samples = { { 0, 0, 10 }, { sep, 0, 30 }, { 0, 500, 20 }, { 500, 500, 15 }, { 500, 0, 12 } };
    const KrigingPointResult r = ordinaryKrigingAt( 250, -100, samples, model, params );
    if ( !r.ok )
      continue; // 病态闸判失败也可接受——不允许的是 ok=true 的离谱值
    QVERIFY2( r.estimate > 0 && r.estimate < 40,
              qPrintable( QStringLiteral( "sep=%1 est=%2" ).arg( sep ).arg( r.estimate ) ) );
  }
  QVERIFY( regularizedForKriging( model ).nugget >= kGaussianNuggetFloor * model.sill );

}

void GeostatKrigingTests::globalModeFactorsOnceMatchesLocal()
{
  // PW-079：maxPoints<=0（全局）走一次分解 + 逐格回代，结果须与 K=全部 的邻域路径一致。
  std::vector<Sample> samples;
  for ( int i = 0; i < 40; ++i )
    samples.push_back( Sample{ std::fmod( i * 37.0, 100.0 ), std::fmod( i * 53.0, 90.0 ), std::sin( i * 0.7 ) * 5 + 10 } );
  const VariogramModel model = sphericalModel();
  KrigingParams global;
  global.maxPoints = 0;
  KrigingParams local;
  local.maxPoints = 64; // ≥ 样本数 → 同一组样本
  const KrigingSolver a( samples, model, global );
  const KrigingSolver b( samples, model, local );
  for ( double x : { -10.0, 13.0, 55.5, 120.0 } )
    for ( double y : { -5.0, 44.0, 95.0 } )
    {
      const KrigingPointResult ra = a.solveAt( x, y );
      const KrigingPointResult rb = b.solveAt( x, y );
      QCOMPARE( ra.ok, rb.ok );
      QVERIFY( std::fabs( ra.estimate - rb.estimate ) < 1e-8 );
      QVERIFY( std::fabs( ra.variance - rb.variance ) < 1e-8 );
    }
  const KrigingResult grid = ordinaryKriging( samples, makeGrid( 30, 30, -10, 100, 4 ), model, global );
  QCOMPARE( grid.status, Status::Ok );
  QCOMPARE( grid.finiteCells, 900 );

}

void GeostatKrigingTests::overCapNeighborhoodReturnsInvalidInput()
{
  // C-01：n > kMaxGlobalFactorSamples 时不逐格分解 (n+1)^2。maxPoints<=0 仍是
  // 「全部样本」，但求解时拒绝，状态是 InvalidInput，不是半幅 Ok。
  const std::vector<Sample> samples = samplesPastFactorCap();
  const VariogramModel model = sphericalModel();
  const GridSpec grid = makeGrid( 1, 1, -0.5, 0.5, 1.0 );
  KrigingParams global;
  global.maxPoints = 0;
  const KrigingResult refused = ordinaryKriging( samples, grid, model, global );
  QCOMPARE( refused.status, Status::InvalidInput );
  QCOMPARE( refused.message, std::string( "kriging neighborhood exceeds factorization budget" ) );
  QVERIFY( refused.estimate.empty() );
  QVERIFY( refused.variance.empty() );

  const KrigingSolver point( samples, model, global );
  QVERIFY( point.valid() );
  QVERIFY( !point.solveAt( 0.0, 0.0 ).ok );

  KrigingParams wide;
  wide.maxPoints = 0;
  wide.searchRadius = 100000.0;
  wide.minPoints = 1;
  const KrigingResult radius = ordinaryKriging( samples, grid, model, wide );
  QCOMPARE( radius.status, Status::InvalidInput );
  QCOMPARE( radius.message, std::string( "kriging neighborhood exceeds factorization budget" ) );
  QVERIFY( radius.estimate.empty() );
}

void GeostatKrigingTests::neighborhoodWithinFactorCapStillSolves()
{
  // 样本册超过上限，但实际邻域不超过：半径只盖住近处几口，以及 K=16，都照常解。
  std::vector<Sample> samples = samplesPastFactorCap();
  for ( int i = 6; i < static_cast<int>( samples.size() ); ++i )
    samples[static_cast<std::size_t>( i )].x = 1000000.0 + i;
  const VariogramModel model = sphericalModel();
  const GridSpec grid = makeGrid( 1, 1, -0.5, 0.5, 1.0 );
  KrigingParams radius;
  radius.maxPoints = 0;
  radius.searchRadius = 20.0;
  radius.minPoints = 1;
  const KrigingResult near = ordinaryKriging( samples, grid, model, radius );
  QCOMPARE( near.status, Status::Ok );
  QCOMPARE( near.finiteCells, 1 );

  KrigingParams capped;
  capped.maxPoints = 16;
  const KrigingResult local =
      ordinaryKriging( samplesPastFactorCap(), makeGrid( 2, 2, -1.0, 1.0, 1.0 ), model, capped );
  QCOMPARE( local.status, Status::Ok );
  QCOMPARE( local.finiteCells, 4 );
}


void GeostatKrigingTests::neighborhoodPrefersAnisotropyMetric()
{
  // 走向东西（azimuth=90°），ratio=5：查询原点时 A(10,0) 度量=10，B(0,3) 度量=15。
  // 欧氏会选更近的 B。K=1 时估值必须等于沿轴井，而不是横切近井。
  const std::vector<Sample> samples = { { 10.0, 0.0, 1.0 }, { 0.0, 3.0, 100.0 } };
  VariogramModel model = sphericalModel();
  model.anisotropyRatio = 5.0;
  model.azimuthDeg = 90.0;
  model.range = 100.0;
  KrigingParams params;
  params.maxPoints = 1;
  params.minPoints = 1;
  const KrigingPointResult result = ordinaryKrigingAt( 0.0, 0.0, samples, model, params );
  QVERIFY2( result.ok, "anisotropic neighborhood must still solve" );
  QCOMPARE( result.estimate, 1.0 );
}

PALEO_QTEST_MAIN( GeostatKrigingTests )
#include "tst_geostat_kriging.moc"

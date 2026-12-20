// 层：测试壳
// M1 模型测试：独立数值 oracle 验证 k=1 中心/经验均值、两簇按中心可分、APPLY 复用训练 mean/sd、
// GMM 后验与 full/chunked 一致、常量/退化、模型字节合同严格解码、四端口与行记录往返。
#include "../support/paleo_qtest_batch.h"
#include "algorithms/cluster/cluster.h"
#include "io/lasparser.h"
#include "services/faciesclassificationservice.h"
#include "services/wellclustercapabilityspec.h"
#include "services/wellclustercontract.h"
#include "services/wellclusterinputs.h"
#include "services/wellclustermodel.h"
#include "services/wellclusterresult.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QTemporaryDir>
#include <QtTest>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#include <numeric>
#include <random>

using namespace paleo::well_cluster;

namespace
{

BudgetCallbacks bigBudget()
{
  BudgetCallbacks cb;
  cb.limit = []() { return qint64( 1 ) << 30; };
  cb.tryReserve = []( qint64 ) { return true; };
  cb.release = []( qint64 ) {};
  return cb;
}

QJsonObject hexRef( const QString &documentId )
{
  return { { QStringLiteral( "documentId" ), documentId }, { QStringLiteral( "modelStoreId" ), QStringLiteral( "area-model" ) },
           { QStringLiteral( "sourceId" ), QStringLiteral( "101" ) }, { QStringLiteral( "fileRevisionId" ), QString( 64, 'a' ) } };
}

QJsonObject curveRef( qlonglong curveId, const QString &unit )
{
  return { { QStringLiteral( "source_ref" ), hexRef( QStringLiteral( "doc-1" ) ) }, { QStringLiteral( "source_version_id" ), QStringLiteral( "ver-1" ) },
           { QStringLiteral( "well_id" ), QStringLiteral( "7" ) }, { QStringLiteral( "log_set_id" ), QStringLiteral( "30" ) },
           { QStringLiteral( "curve_id" ), QString::number( curveId ) }, { QStringLiteral( "unit" ), unit },
           { QStringLiteral( "depth_type" ), QStringLiteral( "MD" ) }, { QStringLiteral( "depth_unit" ), QStringLiteral( "M" ) },
           { QStringLiteral( "depth_reference" ), QStringLiteral( "KB" ) }, { QStringLiteral( "total_samples" ), QStringLiteral( "1000" ) } };
}

// 生成 n 行 d 列的确定性数值：两簇可分（前半低/后半高），可按需整体平移。
FrozenClusterSnapshot makeSnapshot( int rows, const QVector<double> &shift, const QList<int> &invalidRows = {}, int constantColumn = -1 )
{
  FrozenClusterSnapshot snap;
  const int d = shift.size();
  snap.mdM.resize( size_t( rows ) );
  snap.values.resize( size_t( d ) );
  snap.quality.resize( size_t( d ) );
  snap.valid.assign( size_t( rows ), 0 );
  std::mt19937_64 rng( 20261201 );
  std::normal_distribution<double> noise( 0.0, 0.5 );
  for( int f = 0; f < d; ++f )
  {
    snap.values[size_t( f )].resize( size_t( rows ) );
    snap.quality[size_t( f )].assign( size_t( rows ), 0 );
  }
  for( int i = 0; i < rows; ++i )
  {
    snap.mdM[size_t( i )] = 1000.0 + 0.125 * i;
    const bool upper = i < rows / 2;
    for( int f = 0; f < d; ++f )
    {
      double v = upper ? 20.0 + 5.0 * f : 80.0 - 5.0 * f;
      if( f == constantColumn )
        v = 3.25; // 常量列：不加噪声
      else
        v += noise( rng );
      v += shift.value( f, 0.0 );
      snap.values[size_t( f )][size_t( i )] = v;
    }
    snap.valid[size_t( i )] = 1;
  }
  for( int row : invalidRows )
  {
    // 首个特征：源 NULL 位；第二个特征：NaN；再其它：约定 null 哨兵。
    const int kind = row % 3;
    if( kind == 0 )
      snap.quality[0][size_t( row )] = 1;
    else if( d > 1 && kind == 1 )
      snap.values[size_t( d - 1 )][size_t( row )] = std::numeric_limits<double>::quiet_NaN();
    else if( d > 2 )
      snap.values[2][size_t( row )] = -999.25;
    else
      snap.values[0][size_t( row )] = std::numeric_limits<double>::infinity();
    snap.valid[size_t( row )] = 0;
  }
  return snap;
}

WellClusterPlan makePlan( const QString &mode, const QStringList &names, const QStringList &units, int rows, int validRows,
                          int k = 2, const QString &seed = QStringLiteral( "42" ), int iterations = 100,
                          const QString &method = QStringLiteral( "kmeans" ), const QString &fitOperationId = {} )
{
  QJsonArray features;
  for( int i = 0; i < names.size(); ++i )
    features.append( QJsonObject{ { QStringLiteral( "slot" ), i }, { QStringLiteral( "curve_name" ), names[i] },
                                  { QStringLiteral( "window" ),
                                    QJsonObject{ { QStringLiteral( "input_ref" ), curveRef( 500 + i, units[i] ) },
                                                 { QStringLiteral( "first_sample" ), 0 }, { QStringLiteral( "sample_count" ), rows } } } } );
  QJsonObject inputs{ { QStringLiteral( "mode" ), mode },
                      { QStringLiteral( "well_ref" ),
                        QJsonObject{ { QStringLiteral( "document_id" ), QStringLiteral( "doc-1" ) },
                                     { QStringLiteral( "catalog_entity_id" ), QStringLiteral( "ent-w1" ) },
                                     { QStringLiteral( "contract_version" ), 1 },
                                     { QStringLiteral( "model_store_id" ), QStringLiteral( "area-model" ) },
                                     { QStringLiteral( "model_store_identity" ), QStringLiteral( "area-model:abc" ) },
                                     { QStringLiteral( "model_generation" ), QStringLiteral( "gen-1" ) },
                                     { QStringLiteral( "model_well_id" ), QStringLiteral( "7" ) },
                                     { QStringLiteral( "model_head" ), QStringLiteral( "3" ) },
                                     { QStringLiteral( "model_available" ), true } } },
                      { QStringLiteral( "features" ), features },
                      { QStringLiteral( "processed" ), true } };
  QJsonObject args{ { QStringLiteral( "client_request_id" ), QStringLiteral( "r" ) },
                    { QStringLiteral( "publish_intent" ), QStringLiteral( "prepare" ) },
                    { QStringLiteral( "inputs" ), inputs } };
  if( mode == QLatin1String( kModeFit ) )
    args.insert( QStringLiteral( "parameters" ), QJsonObject{ { QStringLiteral( "method" ), method }, { QStringLiteral( "k" ), k },
                                                             { QStringLiteral( "seed" ), seed }, { QStringLiteral( "max_iterations" ), iterations } } );
  else
  {
    inputs.insert( QStringLiteral( "model_ref" ),
                    QJsonObject{ { QStringLiteral( "contract_version" ), 1 }, { QStringLiteral( "implementation_version" ), QStringLiteral( "1" ) },
                                 { QStringLiteral( "operation_id" ), fitOperationId }, { QStringLiteral( "port_id" ), QStringLiteral( "MODEL" ) },
                                 { QStringLiteral( "sha256" ), QString( 64, 'b' ) }, { QStringLiteral( "byte_size" ), QStringLiteral( "2048" ) } } );
    args.insert( QStringLiteral( "inputs" ), inputs );
  }
  WellClusterRequest req;
  QString code = decodeWellClusterRequest( args, &req );
  WellClusterPlan plan;
  code = finalizeWellClusterPlan( req, &plan );
  plan.materialized = true;
  plan.rows = rows;
  plan.validRows = validRows;
  plan.firstMdM = 1000.0;
  plan.lastMdM = 1000.0 + 0.125 * ( rows - 1 );
  plan.minStepM = 0.125;
  plan.maxStepM = 0.125;
  plan.sampleMatrixSha256 = QString( 64, 'c' );
  plan.maskSha256 = QString( 64, 'd' );
  plan.snapshotSha256 = QString( 64, 'e' );
  plan.snapshotPath = wellClusterSnapshotRelativePath( plan.snapshotSha256 );
  plan.snapshotBytes = 4096;
  return plan;
}

double populationSd( const std::vector<double> &v )
{
  const double mean = std::accumulate( v.begin(), v.end(), 0.0 ) / double( v.size() );
  double m2 = 0.0;
  for( double x : v )
    m2 += ( x - mean ) * ( x - mean );
  return std::sqrt( m2 / double( v.size() ) );
}

double sq( const std::vector<double> &a, const std::vector<double> &b )
{
  double s = 0.0;
  for( size_t j = 0; j < a.size(); ++j )
    s += ( a[j] - b[j] ) * ( a[j] - b[j] );
  return s;
}

std::vector<double> centerOf( const ClusterModel &m, int c )
{
  const size_t d = size_t( m.dimensions );
  return std::vector<double>( m.centers.begin() + std::ptrdiff_t( c * m.dimensions ),
                              m.centers.begin() + std::ptrdiff_t( ( c + 1 ) * m.dimensions ) );
}

} // namespace

class TestM1ClusterModel : public QObject
{
  Q_OBJECT

private slots:
  void kOneCenterEqualsEmpiricalMeanAndSavedTransform()
  {
    const QVector<double> noShift{ 0.0, 0.0 };
    const FrozenClusterSnapshot snap = makeSnapshot( 40, noShift );
    const WellClusterPlan plan = makePlan( kModeFit, { "GR", "RHOB" }, { "GAPI", "G/CC" }, 40, 40, 1, "42", 50, "kmeans", "op-fit-1" );
    const CompactMatrix compact = compactValidRows( snap );
    ClusterPredictions pred;
    QCOMPARE( fitClusterModel( plan, compact, QStringLiteral( "op-fit-1" ), bigBudget(), {}, &pred ), QString() );
    QCOMPARE( pred.model.k, 1 );
    QCOMPARE( pred.model.dimensions, 2 );
    QCOMPARE( pred.model.populationN, qint64( 40 ) );
    QCOMPARE( pred.model.trainingOperationId, QStringLiteral( "op-fit-1" ) );
    // 独立 oracle：标准化后的总体均值恒为 0，k=1 的中心即原点；sd 等于独立计算的总体标准差。
    for( double c : pred.model.centers )
      QVERIFY( std::abs( c ) < 1e-12 );
    std::vector<double> col0, col1;
    for( int i = 0; i < 40; ++i )
    {
      col0.push_back( snap.values[0][size_t( i )] );
      col1.push_back( snap.values[1][size_t( i )] );
    }
    QVERIFY( std::abs( pred.model.mean[0] - std::accumulate( col0.begin(), col0.end(), 0.0 ) / 40.0 ) < 1e-12 );
    QVERIFY( std::abs( pred.model.mean[1] - std::accumulate( col1.begin(), col1.end(), 0.0 ) / 40.0 ) < 1e-12 );
    QVERIFY( std::abs( pred.model.sd[0] - populationSd( col0 ) ) < 1e-12 );
    QVERIFY( std::abs( pred.model.sd[1] - populationSd( col1 ) ) < 1e-12 );
    QVERIFY( !pred.model.constantColumns[0] && !pred.model.constantColumns[1] );
    QCOMPARE( pred.model.weights.size(), size_t( 1 ) );
    QCOMPARE( pred.model.weights[0], 1.0 );
    // k=1 的 KMeans confidence 恒为 1（不是地质确信）。
    for( int i = 0; i < 40; ++i )
    {
      QCOMPARE( pred.labels[size_t( i )], 0 );
      QCOMPARE( pred.confidence[size_t( i )], 1.0 );
      const double z0 = ( snap.values[0][size_t( i )] - pred.model.mean[0] ) / pred.model.sd[0];
      const double z1 = ( snap.values[1][size_t( i )] - pred.model.mean[1] ) / pred.model.sd[1];
      QVERIFY( std::abs( pred.squaredDistance[size_t( i )] - ( z0 * z0 + z1 * z1 ) ) < 1e-9 ); // 到原点（均值）的平方距离
    }
    const QByteArray bytes = encodeClusterModel( pred.model, nullptr );
    QVERIFY( !bytes.isEmpty() && bytes.size() <= kMaxModelBytes );
    ClusterModel back;
    QString code;
    QVERIFY2( decodeClusterModel( bytes, &back, &code ), qPrintable( code ) );
    QCOMPARE( back.k, 1 );
    QCOMPARE( back.centers, pred.model.centers );
    QCOMPARE( back.mean, pred.model.mean );
    QCOMPARE( back.sd, pred.model.sd );
    QCOMPARE( back.trainingOperationId, QStringLiteral( "op-fit-1" ) );
    QVERIFY( !back.hasBic );
    QCOMPARE( back.objectiveHistory.size(), size_t( pred.iterations + 1 ) );
    const QJsonObject modelJson = QJsonDocument::fromJson( bytes ).object();
    for( const QString &selfHash : { QStringLiteral( "sha256" ), QStringLiteral( "self_sha256" ), QStringLiteral( "model_sha256" ), QStringLiteral( "hash" ) } )
      QVERIFY( !modelJson.contains( selfHash ) ); // 模型身份以外部 manifest 摘要为准，不写自身 hash
  }

  void twoClustersFollowCentersAndLabelPermutationIsAllowed()
  {
    const QVector<double> noShift{ 0.0, 0.0 };
    const FrozenClusterSnapshot snap = makeSnapshot( 60, noShift );
    const WellClusterPlan planA = makePlan( kModeFit, { "GR", "RHOB" }, { "GAPI", "G/CC" }, 60, 60, 2, "42", 100, "kmeans", "op-a" );
    const CompactMatrix compact = compactValidRows( snap );
    ClusterPredictions a, b;
    QCOMPARE( fitClusterModel( planA, compact, QStringLiteral( "op-a" ), bigBudget(), {}, &a ), QString() );
    const WellClusterPlan planB = makePlan( kModeFit, { "GR", "RHOB" }, { "GAPI", "G/CC" }, 60, 60, 2, "7", 100, "kmeans", "op-b" );
    QCOMPARE( fitClusterModel( planB, compact, QStringLiteral( "op-b" ), bigBudget(), {}, &b ), QString() );
    QCOMPARE( a.model.k, 2 );
    QCOMPARE( b.model.k, 2 );
    // 独立 oracle：每行标签 = 最近中心（按中心而非假定标签号）。
    const auto zOf = [&]( const ClusterModel &m, size_t i ) {
      return std::vector<double>{ ( compact.matrix.values[i * 2] - m.mean[0] ) / m.sd[0],
                                  ( compact.matrix.values[i * 2 + 1] - m.mean[1] ) / m.sd[1] };
    };
    const auto nearest = [&]( const ClusterPredictions &p, size_t i ) {
      const double d0 = sq( zOf( p.model, i ), centerOf( p.model, 0 ) );
      const double d1 = sq( zOf( p.model, i ), centerOf( p.model, 1 ) );
      return d0 <= d1 ? 0 : 1;
    };
    for( size_t i = 0; i < 60; ++i )
    {
      QCOMPARE( a.labels[i], nearest( a, i ) );
      QCOMPARE( b.labels[i], nearest( b, i ) );
      // confidence = 1 - best/second（相对平方距离 margin），独立重算。
      const double d0 = sq( zOf( a.model, i ), centerOf( a.model, 0 ) );
      const double d1 = sq( zOf( a.model, i ), centerOf( a.model, 1 ) );
      const double best = std::min( d0, d1 ), second = std::max( d0, d1 );
      QVERIFY( std::abs( a.confidence[i] - std::clamp( 1.0 - best / second, 0.0, 1.0 ) ) < 1e-12 );
      QVERIFY( std::abs( a.squaredDistance[i] - best ) < 1e-9 );
    }
    // 不同 seed 的独立 FIT：中心集合相同（容差），标签编号允许置换。
    const bool sameOrder = sq( centerOf( a.model, 0 ), centerOf( b.model, 0 ) ) < 1e-18;
    const std::vector<double> &b0 = sameOrder ? centerOf( b.model, 0 ) : centerOf( b.model, 1 );
    const std::vector<double> &b1 = sameOrder ? centerOf( b.model, 1 ) : centerOf( b.model, 0 );
    QVERIFY( sq( centerOf( a.model, 0 ), b0 ) < 1e-9 );
    QVERIFY( sq( centerOf( a.model, 1 ), b1 ) < 1e-9 );
    for( size_t i = 0; i < 60; ++i )
      QCOMPARE( a.labels[i], sameOrder ? b.labels[i] : 1 - b.labels[i] );
    // 两簇可分：前半/后半落不同簇。
    QVERIFY( a.labels[0] != a.labels[59] );
    for( int i = 0; i < 30; ++i )
      QCOMPARE( a.labels[size_t( i )], a.labels[0] );
    for( int i = 30; i < 60; ++i )
      QCOMPARE( a.labels[size_t( i )], a.labels[59] );
  }

  void applyReusesTrainingTransformInsteadOfNewWellStatistics()
  {
    const QVector<double> noShift{ 0.0, 0.0 };
    const FrozenClusterSnapshot train = makeSnapshot( 60, noShift );
    const WellClusterPlan fitPlan = makePlan( kModeFit, { "GR", "RHOB" }, { "GAPI", "G/CC" }, 60, 60, 2, "42", 100, "kmeans", "op-fit" );
    ClusterPredictions fit;
    QCOMPARE( fitClusterModel( fitPlan, compactValidRows( train ), QStringLiteral( "op-fit" ), bigBudget(), {}, &fit ), QString() );
    const QByteArray modelBytes = encodeClusterModel( fit.model, nullptr );
    ClusterModel model;
    QString code;
    QVERIFY( decodeClusterModel( modelBytes, &model, &code ) );

    // 新井：两特征整体平移（均值偏移）；MD 范围不同（更深），模型不以 MD 为特征故不受影响。
    // GR +200（≈+6.7 sd）、RHOB +50（≈+2 sd）：上半簇整体越过下半中心 → 训练变换下约半数行换簇；
    // 若错误地按新井重标准化，z 分数与训练井相同、标签不会变化。
    const QVector<double> shift{ 200.0, 50.0 };
    FrozenClusterSnapshot applySnap = makeSnapshot( 60, shift, { 5, 17 } );
    for( size_t i = 0; i < applySnap.mdM.size(); ++i )
      applySnap.mdM[i] += 2500.0;
    const WellClusterPlan applyPlan = makePlan( kModeApply, { "GR", "RHOB" }, { "GAPI", "G/CC" }, 60, 58, 2, "42", 100, "kmeans", "op-fit" );
    QCOMPARE( applyPlan.sourceModel.fitOperationId, QStringLiteral( "op-fit" ) );
    const CompactMatrix compact = compactValidRows( applySnap );
    QCOMPARE( compact.matrix.rows(), size_t( 58 ) );
    QCOMPARE( compact.sourceRow[5], quint64( 6 ) ); // 原始行 5 无效 → compact 行 5 来自原始行 6
    ClusterPredictions applied;
    QCOMPARE( applyClusterModel( model, applyPlan, compact, bigBudget(), {}, &applied ), QString() );
    QCOMPARE( applied.model.trainingOperationId, QStringLiteral( "op-fit" ) );
    // 独立 oracle：用训练 mean/sd 手工仿射变换后取最近中心（不重估新井均值）。
    for( size_t c = 0; c < compact.matrix.rows(); ++c )
    {
      const double z0 = ( compact.matrix.values[c * 2] - model.mean[0] ) / model.sd[0];
      const double z1 = ( compact.matrix.values[c * 2 + 1] - model.mean[1] ) / model.sd[1];
      const double d0 = sq( { z0, z1 }, centerOf( model, 0 ) ), d1 = sq( { z0, z1 }, centerOf( model, 1 ) );
      QCOMPARE( applied.labels[c], d0 <= d1 ? 0 : 1 );
      QVERIFY( std::abs( applied.squaredDistance[c] - std::min( d0, d1 ) ) < 1e-9 );
    }
    // 对照：若按新井自身统计量重标准化，结果等于训练井标签（z 分数平移不变）；
    // 实际 APPLY 用训练变换，整体 +50 的 GR 偏移改变了大多数行的归属 → 证明没有重估。
    int differsFromRescaled = 0, rescaledEqualsTraining = 0;
    std::vector<double> gr, rhob;
    for( size_t c = 0; c < compact.matrix.rows(); ++c )
    {
      gr.push_back( compact.matrix.values[c * 2] );
      rhob.push_back( compact.matrix.values[c * 2 + 1] );
    }
    const double gm = std::accumulate( gr.begin(), gr.end(), 0.0 ) / double( gr.size() );
    const double rm = std::accumulate( rhob.begin(), rhob.end(), 0.0 ) / double( rhob.size() );
    const double gs = populationSd( gr ), rs = populationSd( rhob );
    for( size_t c = 0; c < compact.matrix.rows(); ++c )
    {
      const double d0 = sq( { ( gr[c] - gm ) / gs, ( rhob[c] - rm ) / rs }, centerOf( model, 0 ) );
      const double d1 = sq( { ( gr[c] - gm ) / gs, ( rhob[c] - rm ) / rs }, centerOf( model, 1 ) );
      const int rescaled = d0 <= d1 ? 0 : 1;
      if( rescaled != applied.labels[c] )
        ++differsFromRescaled;
      if( rescaled == fit.labels[compact.sourceRow[c]] )
        ++rescaledEqualsTraining;
    }
    QCOMPARE( rescaledEqualsTraining, 58 );
    QVERIFY( differsFromRescaled > 20 );
    // 训练常量列在新井变化：仍按已存 sd=1 计算（不暗改模型）。
    FrozenClusterSnapshot constantTrain = makeSnapshot( 40, noShift, {}, 1 );
    const WellClusterPlan constPlan = makePlan( kModeFit, { "GR", "RHOB" }, { "GAPI", "G/CC" }, 40, 40, 2, "42", 100, "kmeans", "op-c" );
    ClusterPredictions constFit;
    QCOMPARE( fitClusterModel( constPlan, compactValidRows( constantTrain ), QStringLiteral( "op-c" ), bigBudget(), {}, &constFit ), QString() );
    QVERIFY( constFit.model.constantColumns[1] );
    QCOMPARE( constFit.model.sd[1], 1.0 );
    QCOMPARE( constFit.model.mean[1], 3.25 );
    ClusterPredictions constApplied;
    const WellClusterPlan constApplyPlan = makePlan( kModeApply, { "GR", "RHOB" }, { "GAPI", "G/CC" }, 60, 58, 2, "42", 100, "kmeans", "op-c" );
    QCOMPARE( applyClusterModel( constFit.model, constApplyPlan, compact, bigBudget(), {}, &constApplied ), QString() );
    QCOMPARE( constApplied.model.sd[1], 1.0 );
  }

  void gmmFitGivesPosteriorConfidenceAndChunkedParity()
  {
    const QVector<double> noShift{ 0.0, 0.0 };
    const FrozenClusterSnapshot snap = makeSnapshot( 80, noShift );
    const WellClusterPlan plan = makePlan( kModeFit, { "GR", "RHOB" }, { "GAPI", "G/CC" }, 80, 80, 2, "42", 100, "diag_gmm", "op-g" );
    const CompactMatrix compact = compactValidRows( snap );
    ClusterPredictions fit;
    QCOMPARE( fitClusterModel( plan, compact, QStringLiteral( "op-g" ), bigBudget(), {}, &fit ), QString() );
    QCOMPARE( fit.model.method, QStringLiteral( "diag_gmm" ) );
    QVERIFY( fit.model.hasBic );
    QVERIFY( fit.model.isGmm() );
    QCOMPARE( fit.model.variances.size(), size_t( 4 ) );
    QCOMPARE( fit.model.weights.size(), size_t( 2 ) );
    for( double w : fit.model.weights )
      QVERIFY( w > 0.0 );
    QVERIFY( std::abs( fit.model.weights[0] + fit.model.weights[1] - 1.0 ) < kWeightSumTolerance );
    for( double v : fit.model.variances )
      QVERIFY( v >= kVarianceFloor );
    // 独立 oracle：对角高斯 posterior 最大值（log-sum-exp 手工计算）。
    for( size_t c = 0; c < compact.matrix.rows(); ++c )
    {
      std::vector<double> logp( 2 );
      for( int k = 0; k < 2; ++k )
      {
        double lp = std::log( fit.model.weights[size_t( k )] );
        for( int j = 0; j < 2; ++j )
        {
          const double var = fit.model.variances[size_t( k ) * 2 + size_t( j )];
          const double z = ( compact.matrix.values[c * 2 + size_t( j )] - fit.model.mean[size_t( j )] ) / fit.model.sd[size_t( j )];
          const double delta = z - fit.model.centers[size_t( k ) * 2 + size_t( j )];
          lp -= 0.5 * ( std::log( 2.0 * 3.14159265358979323846 * var ) + delta * delta / var );
        }
        logp[size_t( k )] = lp;
      }
      const double mx = *std::max_element( logp.begin(), logp.end() );
      double sum = 0.0;
      for( double &lp : logp )
      {
        lp = std::exp( lp - mx );
        sum += lp;
      }
      const int winner = int( std::max_element( logp.begin(), logp.end() ) - logp.begin() );
      QCOMPARE( fit.labels[c], winner );
      QVERIFY( std::abs( fit.confidence[c] - logp[size_t( winner )] / sum ) < 1e-12 );
    }
    QVERIFY( !fit.chunkedEm ); // 本例 n×k×8 = 1280 B 小于额度 → 全量路径
    QCOMPARE( fit.objectiveHistory.size(), size_t( fit.iterations + ( fit.likelihoodDecreased ? 0 : 1 ) ) );
    // GMM full / chunked 数值一致：同一标准化矩阵直接调核，emChunkBudgetBytes=0（全量）与 256 B（分块）对照。
    paleo::cluster::Matrix matrix{ compact.matrix.dimensions, compact.matrix.values };
    std::vector<double> mean, sd;
    QVERIFY( paleo::crossplot::FaciesClassificationService::standardizeMatrix( matrix, {}, mean, sd, nullptr ) );
    paleo::cluster::Options options;
    options.k = 2;
    options.maxIterations = 100;
    options.seed = 42;
    paleo::cluster::Options chunkedOptions = options;
    chunkedOptions.emChunkBudgetBytes = 256;
    const paleo::cluster::Result full = paleo::cluster::gmm( matrix, options, {} );
    const paleo::cluster::Result chunk = paleo::cluster::gmm( matrix, chunkedOptions, {} );
    QVERIFY( full.ok && chunk.ok );
    QVERIFY( !full.chunkedEm && chunk.chunkedEm );
    QCOMPARE( full.model.centers.values.size(), chunk.model.centers.values.size() );
    for( size_t i = 0; i < full.model.centers.values.size(); ++i )
      QVERIFY( std::abs( full.model.centers.values[i] - chunk.model.centers.values[i] ) < 1e-9 );
    QCOMPARE( full.labels, chunk.labels );
    // 模型字节往返后 APPLY 与原生 predict 对照。
    ClusterModel model;
    QString code;
    QVERIFY( decodeClusterModel( encodeClusterModel( fit.model, nullptr ), &model, &code ) );
    FrozenClusterSnapshot applySnap = makeSnapshot( 50, QVector<double>{ 5.0, 0.0 } );
    const WellClusterPlan applyPlan = makePlan( kModeApply, { "GR", "RHOB" }, { "GAPI", "G/CC" }, 50, 50, 2, "42", 100, "diag_gmm", "op-g" );
    const CompactMatrix applyCompact = compactValidRows( applySnap );
    ClusterPredictions applied;
    QCOMPARE( applyClusterModel( model, applyPlan, applyCompact, bigBudget(), {}, &applied ), QString() );
    paleo::cluster::Matrix manual;
    manual.dimensions = 2;
    manual.values.assign( applyCompact.matrix.rows() * 2, 0.0 );
    for( size_t i = 0; i < applyCompact.matrix.rows(); ++i )
      for( int j = 0; j < 2; ++j )
        manual.values[i * 2 + size_t( j )] = ( applyCompact.matrix.values[i * 2 + size_t( j )] - model.mean[size_t( j )] ) / model.sd[size_t( j )];
    paleo::cluster::Model cm;
    cm.method = paleo::cluster::Method::Gmm;
    cm.centers = { 2, model.centers };
    cm.variances = model.variances;
    cm.weights = model.weights;
    const paleo::cluster::Result native = paleo::cluster::predict( manual, cm, {} );
    QVERIFY( native.ok );
    QCOMPARE( native.labels, applied.labels );
    for( size_t i = 0; i < native.confidence.size(); ++i )
      QVERIFY( std::abs( native.confidence[i] - applied.confidence[i] ) < 1e-15 );
  }

  void constantAndDegenerateInputsYieldEffectiveKWithoutFakeCenters()
  {
    const QVector<double> noShift{ 0.0, 0.0 };
    // 全常量数据：请求 k=3，实际有效簇数为 1（不同值数不足），不补假中心。
    FrozenClusterSnapshot constant;
    constant.mdM.assign( 10, 0.0 );
    constant.values.assign( 2, std::vector<double>( 10, 2.0 ) );
    constant.quality.assign( 2, std::vector<quint8>( 10, 0 ) );
    constant.valid.assign( 10, 1 );
    for( size_t i = 0; i < 10; ++i )
      constant.mdM[i] = 1000.0 + double( i );
    const WellClusterPlan plan = makePlan( kModeFit, { "GR", "RHOB" }, { "GAPI", "G/CC" }, 10, 10, 3, "42", 100, "kmeans", "op-k" );
    const CompactMatrix compact = compactValidRows( constant );
    ClusterPredictions pred;
    QCOMPARE( fitClusterModel( plan, compact, QStringLiteral( "op-k" ), bigBudget(), {}, &pred ), QString() );
    QCOMPARE( pred.model.k, 1 );
    QCOMPARE( pred.model.kRequested, QStringLiteral( "3" ) );
    QVERIFY( pred.model.constantColumns[0] && pred.model.constantColumns[1] );
    QCOMPARE( pred.model.sd[0], 1.0 );
    QCOMPARE( pred.model.weights.size(), size_t( 1 ) );
    for( int l : pred.labels )
      QCOMPARE( l, 0 );
    for( double c : pred.confidence )
      QCOMPARE( c, 1.0 );
    // 无有效行：拒绝（不生成空模型）。
    FrozenClusterSnapshot none = makeSnapshot( 10, noShift, { 0, 1, 2, 3, 4, 5, 6, 7, 8, 9 } );
    QCOMPARE( compactValidRows( none ).matrix.rows(), size_t( 0 ) );
    QCOMPARE( fitClusterModel( plan, compactValidRows( none ), QStringLiteral( "op-k" ), bigBudget(), {}, &pred ),
              QStringLiteral( "cluster_invalid_matrix" ) );
    // 内存预留在拟合前拒绝（账本拒绝即 budget_exceeded，不进入核）。
    BudgetCallbacks denied;
    denied.limit = []() { return qint64( 1 ) << 30; };
    denied.tryReserve = []( qint64 ) { return false; };
    denied.release = []( qint64 ) {};
    QCOMPARE( fitClusterModel( plan, compact, QStringLiteral( "op-k" ), denied, {}, &pred ), QStringLiteral( "budget_exceeded" ) );
    // 取消：真实边界上返回 cancelled。
    int checks = 0;
    const auto cancelNow = [&checks]() {
      ++checks;
      return true;
    };
    QCOMPARE( fitClusterModel( plan, compact, QStringLiteral( "op-k" ), bigBudget(), cancelNow, &pred ), QStringLiteral( "cancelled" ) );
    QVERIFY( checks >= 1 );
  }

  void modelCodecRejectsCorruptAndTamperedBytes()
  {
    const QVector<double> noShift{ 0.0, 0.0 };
    const FrozenClusterSnapshot snap = makeSnapshot( 40, noShift );
    const WellClusterPlan plan = makePlan( kModeFit, { "GR", "RHOB" }, { "GAPI", "G/CC" }, 40, 40, 2, "42", 50, "kmeans", "op-x" );
    ClusterPredictions pred;
    QCOMPARE( fitClusterModel( plan, compactValidRows( snap ), QStringLiteral( "op-x" ), bigBudget(), {}, &pred ), QString() );
    const QByteArray good = encodeClusterModel( pred.model, nullptr );
    ClusterModel model;
    QString code;
    QVERIFY( decodeClusterModel( good, &model, &code ) );
    // QVERIFY 在 lambda 内会展开成 void return，故用显式 expectRejected 助手。
    const auto expectRejected = [&]( const std::function<void( QJsonObject & )> &mutate, const QString &expected ) {
      QJsonObject obj = QJsonDocument::fromJson( good ).object();
      mutate( obj );
      const QByteArray bytes = QJsonDocument( obj ).toJson( QJsonDocument::Compact );
      ClusterModel m;
      QString c;
      const bool ok = decodeClusterModel( bytes, &m, &c );
      QVERIFY2( !ok, "tampered model must be rejected" );
      QCOMPARE( c, expected );
    };
    expectRejected( []( QJsonObject &o ) { o.insert( QStringLiteral( "schema" ), QStringLiteral( "paleo.well-cluster-model.v2" ) ); },
              QStringLiteral( "cluster_model_invalid" ) );
    expectRejected( []( QJsonObject &o ) { o.insert( QStringLiteral( "implementation_version" ), QStringLiteral( "2" ) ); },
              QStringLiteral( "unsupported_version" ) );
    expectRejected( []( QJsonObject &o ) { o.insert( QStringLiteral( "contract_version" ), 2 ); }, QStringLiteral( "unsupported_version" ) );
    expectRejected( []( QJsonObject &o ) { o.insert( QStringLiteral( "method" ), QStringLiteral( "som" ) ); },
              QStringLiteral( "cluster_model_invalid" ) );
    expectRejected( []( QJsonObject &o ) { o.insert( QStringLiteral( "executable" ), QStringLiteral( "rm -rf" ) ); },
              QStringLiteral( "cluster_model_invalid" ) );
    expectRejected( []( QJsonObject &o ) { o.insert( QStringLiteral( "k" ), 3 ); }, QStringLiteral( "cluster_model_invalid" ) );
    expectRejected( []( QJsonObject &o ) { o.insert( QStringLiteral( "dimensions" ), 3 ); }, QStringLiteral( "cluster_model_invalid" ) );
    expectRejected( []( QJsonObject &o ) { QJsonArray c = o.value( QStringLiteral( "centers" ) ).toArray(); c.removeLast(); o.insert( QStringLiteral( "centers" ), c ); },
              QStringLiteral( "cluster_model_invalid" ) );
    expectRejected( []( QJsonObject &o ) { o.insert( QStringLiteral( "weights" ), QJsonArray{ 0.5 } ); }, QStringLiteral( "cluster_model_invalid" ) );
    expectRejected( []( QJsonObject &o ) { o.insert( QStringLiteral( "weights" ), QJsonArray{ 0.5, 0.4 } ); }, QStringLiteral( "cluster_model_invalid" ) );
    expectRejected( []( QJsonObject &o ) { o.insert( QStringLiteral( "weights" ), QJsonArray{ 1.5, -0.5 } ); }, QStringLiteral( "cluster_model_invalid" ) );
    expectRejected( []( QJsonObject &o ) { QJsonArray c = o.value( QStringLiteral( "centers" ) ).toArray(); c.append( QJsonArray{ 0.0, 0.0 } ); o.insert( QStringLiteral( "centers" ), c ); },
              QStringLiteral( "cluster_model_invalid" ) );
    expectRejected( []( QJsonObject &o ) { QJsonArray c = o.value( QStringLiteral( "centers" ) ).toArray(); QJsonArray r = c.at( 0 ).toArray(); r.append( 0.0 ); c.replace( 0, r ); o.insert( QStringLiteral( "centers" ), c ); },
              QStringLiteral( "cluster_model_invalid" ) );
    expectRejected( []( QJsonObject &o ) {
                QJsonArray c = o.value( QStringLiteral( "centers" ) ).toArray();
                QJsonArray r = c.at( 0 ).toArray();
                r.replace( 0, QJsonValue( QJsonValue::Null ) );
                c.replace( 0, r );
                o.insert( QStringLiteral( "centers" ), c );
              },
              QStringLiteral( "cluster_model_invalid" ) );
    expectRejected( []( QJsonObject &o ) {
                QJsonArray c = o.value( QStringLiteral( "centers" ) ).toArray();
                QJsonArray r = c.at( 0 ).toArray();
                r.replace( 0, QStringLiteral( "0" ) );
                c.replace( 0, r );
                o.insert( QStringLiteral( "centers" ), c );
              },
              QStringLiteral( "cluster_model_invalid" ) );
    expectRejected( []( QJsonObject &o ) { o.insert( QStringLiteral( "variances" ), QJsonArray{} ); }, QStringLiteral( "cluster_model_invalid" ) );
    expectRejected( []( QJsonObject &o ) {
                QJsonObject n = o.value( QStringLiteral( "normalization" ) ).toObject();
                n.insert( QStringLiteral( "sd" ), QJsonArray{ 0.0, 1.0 } );
                o.insert( QStringLiteral( "normalization" ), n );
              },
              QStringLiteral( "cluster_model_invalid" ) );
    expectRejected( []( QJsonObject &o ) {
                QJsonObject n = o.value( QStringLiteral( "normalization" ) ).toObject();
                n.insert( QStringLiteral( "kind" ), QStringLiteral( "zscore_sample_v9" ) );
                o.insert( QStringLiteral( "normalization" ), n );
              },
              QStringLiteral( "cluster_model_invalid" ) );
    expectRejected( []( QJsonObject &o ) {
                QJsonArray f = o.value( QStringLiteral( "features" ) ).toArray();
                QJsonObject one = f.at( 1 ).toObject();
                one.insert( QStringLiteral( "slot" ), 0 );
                f.replace( 1, one );
                o.insert( QStringLiteral( "features" ), f );
              },
              QStringLiteral( "cluster_model_invalid" ) );
    expectRejected( []( QJsonObject &o ) {
                QJsonArray f = o.value( QStringLiteral( "features" ) ).toArray();
                f.removeLast();
                o.insert( QStringLiteral( "features" ), f );
              },
              QStringLiteral( "cluster_model_invalid" ) );
    expectRejected( []( QJsonObject &o ) {
                QJsonObject d = o.value( QStringLiteral( "diagnostics" ) ).toObject();
                d.insert( QStringLiteral( "convergence" ), QStringLiteral( "converged" ) );
                o.insert( QStringLiteral( "diagnostics" ), d );
              },
              QStringLiteral( "cluster_model_invalid" ) );
    expectRejected( []( QJsonObject &o ) {
                QJsonObject d = o.value( QStringLiteral( "diagnostics" ) ).toObject();
                d.insert( QStringLiteral( "bic" ), 1.0 );
                o.insert( QStringLiteral( "diagnostics" ), d );
              },
              QStringLiteral( "cluster_model_invalid" ) ); // KMeans 不带 BIC
    expectRejected( []( QJsonObject &o ) {
                QJsonObject d = o.value( QStringLiteral( "diagnostics" ) ).toObject();
                d.insert( QStringLiteral( "objective_history" ), QJsonArray{ 1.0 } );
                o.insert( QStringLiteral( "diagnostics" ), d );
              },
              QStringLiteral( "cluster_model_invalid" ) );
    expectRejected( []( QJsonObject &o ) { o.insert( QStringLiteral( "confidence_semantics" ), QStringLiteral( "geological_probability" ) ); },
              QStringLiteral( "cluster_model_invalid" ) );
    expectRejected( []( QJsonObject &o ) {
                QJsonObject t = o.value( QStringLiteral( "training" ) ).toObject();
                t.insert( QStringLiteral( "seed" ), QStringLiteral( "042" ) );
                o.insert( QStringLiteral( "training" ), t );
              },
              QStringLiteral( "cluster_model_invalid" ) );
    // KMeans 经验权重可为 0（重复中心）不被误拒；GMM 零权重/非正方差拒绝。
    ClusterModel zeroWeight = pred.model;
    zeroWeight.weights = { 1.0, 0.0 };
    QVERIFY( !encodeClusterModel( zeroWeight, nullptr ).isEmpty() );
    QString encCode;
    QVERIFY( !encodeClusterModel( zeroWeight, &encCode ).isEmpty() );
    QCOMPARE( encCode, QString() );
    ClusterModel gmm = pred.model;
    gmm.method = QStringLiteral( "diag_gmm" );
    gmm.variances.assign( size_t( gmm.k * gmm.dimensions ), 0.5 );
    gmm.weights = { 1.0, 0.0 };
    QVERIFY2( encodeClusterModel( gmm, &encCode ).isEmpty(), "GMM zero weight must be rejected" );
    QCOMPARE( encCode, QStringLiteral( "cluster_model_invalid" ) );
    gmm.weights = { 0.6, 0.4 };
    gmm.variances[0] = 0.0;
    QVERIFY( encodeClusterModel( gmm, &encCode ).isEmpty() );
    QCOMPARE( encCode, QStringLiteral( "cluster_model_invalid" ) );
    gmm.variances.assign( size_t( gmm.k * gmm.dimensions ), 0.25 );
    gmm.hasBic = true;
    gmm.bic = -12.5;
    QVERIFY( !encodeClusterModel( gmm, &encCode ).isEmpty() );
    // 非有限值拒绝。
    ClusterModel nonFinite = pred.model;
    nonFinite.centers[0] = std::numeric_limits<double>::quiet_NaN();
    QVERIFY( encodeClusterModel( nonFinite, &encCode ).isEmpty() );
    // 空输入/超限输入拒绝。
    QVERIFY( !decodeClusterModel( QByteArray(), &model, &code ) );
    QVERIFY( !decodeClusterModel( QByteArray( kMaxModelBytes + 1, ' ' ), &model, &code ) );
    QVERIFY( !decodeClusterModel( QByteArrayLiteral( "{}" ), &model, &code ) );
    QVERIFY( !decodeClusterModel( QByteArrayLiteral( "not json" ), &model, &code ) );
  }

  void lasDepthRoundingOntoNullValueIsRejectedBeforeWriting()
  {
    QTemporaryDir dir;
    QVERIFY( dir.isValid() );
    const QVector<double> noShift{ 0.0, 0.0 };
    FrozenClusterSnapshot snap = makeSnapshot( 4, noShift );
    snap.mdM = { -1000.0, -999.25, -998.5, -997.75 }; // 第 2 行 MD 舍入后恰等于 LAS NULL 数值
    const WellClusterPlan plan = makePlan( kModeFit, { "GR", "RHOB" }, { "GAPI", "G/CC" }, 4, 4, 1, "42", 50, "kmeans", "op-null" );
    ClusterComputeResult result;
    QCOMPARE( computeWellClusterOutputs( plan, snap, dir.path(), QStringLiteral( "op-null" ), bigBudget(), {}, &result ),
              QStringLiteral( "cluster_las_null_conflict" ) );
    QVERIFY( QDir( dir.path() ).entryList( QDir::Files | QDir::NoDotAndDotDot ).isEmpty() ); // 预检在写任何端口之前
  }

  void featureContractRejectsSlotUnitProcessedMismatch()
  {
    const QVector<double> noShift{ 0.0, 0.0 };
    const FrozenClusterSnapshot snap = makeSnapshot( 40, noShift );
    const WellClusterPlan fitPlan = makePlan( kModeFit, { "GR", "RHOB" }, { "GAPI", "G/CC" }, 40, 40, 2, "42", 50, "kmeans", "op-fc" );
    ClusterPredictions fit;
    QCOMPARE( fitClusterModel( fitPlan, compactValidRows( snap ), QStringLiteral( "op-fc" ), bigBudget(), {}, &fit ), QString() );
    QCOMPARE( checkFeatureContract( fit.model, fitPlan ), QString() );
    WellClusterPlan apply = makePlan( kModeApply, { "GR", "RHOB" }, { "GAPI", "G/CC" }, 40, 40, 2, "42", 50, "kmeans", "op-fc" );
    QCOMPARE( checkFeatureContract( fit.model, apply ), QString() );
    WellClusterPlan swapped = makePlan( kModeApply, { "RHOB", "GR" }, { "G/CC", "GAPI" }, 40, 40, 2, "42", 50, "kmeans", "op-fc" );
    QCOMPARE( checkFeatureContract( fit.model, swapped ), QStringLiteral( "cluster_feature_contract_mismatch" ) );
    WellClusterPlan unit = makePlan( kModeApply, { "GR", "RHOB" }, { "GAPI", "KG/M3" }, 40, 40, 2, "42", 50, "kmeans", "op-fc" );
    QCOMPARE( checkFeatureContract( fit.model, unit ), QStringLiteral( "cluster_feature_contract_mismatch" ) );
    WellClusterPlan processed = apply;
    processed.processed = false;
    QCOMPARE( checkFeatureContract( fit.model, processed ), QStringLiteral( "cluster_feature_contract_mismatch" ) );
    WellClusterPlan alias = apply;
    alias.features[0].curveName = QStringLiteral( "GRX" );
    QCOMPARE( checkFeatureContract( fit.model, alias ), QStringLiteral( "cluster_feature_contract_mismatch" ) );
    // 认证模型自述 FIT 身份 ≠ 宿主解析的 FIT 身份 → 拒绝（不得用 APPLY 冒充 FIT）。
    WellClusterPlan forged = apply;
    forged.sourceModel.fitOperationId = QStringLiteral( "op-other" );
    QCOMPARE( checkFeatureContract( fit.model, forged ), QStringLiteral( "cluster_model_mismatch" ) );
    QCOMPARE( applyClusterModel( fit.model, swapped, compactValidRows( snap ), bigBudget(), {}, &fit ), QStringLiteral( "cluster_feature_contract_mismatch" ) );
  }

  void fourPortsRoundTripRowRecordsLasAndPaging()
  {
    QTemporaryDir dir;
    QVERIFY( dir.isValid() );
    const QVector<double> noShift{ 0.0, 0.0 };
    const FrozenClusterSnapshot snap = makeSnapshot( 21, noShift, { 0, 10, 20 } );
    QCOMPARE( std::accumulate( snap.valid.begin(), snap.valid.end(), 0 ), 18 );
    WellClusterPlan fitPlan = makePlan( kModeFit, { "GR", "RHOB" }, { "GAPI", "G/CC" }, 21, 18, 2, "42", 50, "kmeans", "op-ports" );
    ClusterComputeResult result;
    QCOMPARE( computeWellClusterOutputs( fitPlan, snap, dir.path(), QStringLiteral( "op-ports" ), bigBudget(), {}, &result ), QString() );
    QCOMPARE( result.rowsBytes, qint64( 21 ) * kRowRecordBytes );
    QCOMPARE( result.modelBytes <= kMaxModelBytes, true );
    QVERIFY( result.labelsBytes > 0 && result.qcBytes > 0 && result.qcBytes <= kMaxQcJsonBytes );
    // rows.bin：首/中/末无效行保留原行位置、有限 MD、cluster=-1、canonical NaN、validity=0。
    QFile rowsFile( result.rowsPath );
    QVERIFY( rowsFile.open( QIODevice::ReadOnly ) );
    const QByteArray rowsBytes = rowsFile.readAll();
    QCOMPARE( QString::fromLatin1( QCryptographicHash::hash( rowsBytes, QCryptographicHash::Sha256 ).toHex() ), result.rowsSha256 );
    for( int i = 0; i < 21; ++i )
    {
      QJsonObject row;
      QCOMPARE( decodeRowRecord( rowsBytes, i, &row ), QString() );
      QCOMPARE( row.value( QStringLiteral( "row" ) ).toInt(), i );
      QCOMPARE( row.value( QStringLiteral( "md_m" ) ).toDouble(), 1000.0 + 0.125 * i );
      const bool valid = i != 0 && i != 10 && i != 20;
      QCOMPARE( row.value( QStringLiteral( "valid" ) ).toBool(), valid );
      if( valid )
      {
        QVERIFY( row.value( QStringLiteral( "cluster" ) ).toInt() >= 0 );
        QVERIFY( row.value( QStringLiteral( "confidence" ) ).isDouble() );
        QVERIFY( row.value( QStringLiteral( "dist2" ) ).isDouble() );
      }
      else
      {
        QCOMPARE( row.value( QStringLiteral( "cluster" ) ).toInt(), -1 );
        QVERIFY( row.value( QStringLiteral( "confidence" ) ).isNull() );
        QVERIFY( row.value( QStringLiteral( "dist2" ) ).isNull() );
      }
    }
    // 篡改 rows.bin（无效行改成簇 0）即被行记录解码拒绝。
    QByteArray tampered = rowsBytes;
    tampered[16] = 0; // 原始行 0 的 cluster 高位清零 → -1 变成 0x00FFFFFF 之外的非 -1 值
    QJsonObject row;
    QVERIFY( decodeRowRecord( tampered, 0, &row ) != QString() );
    // LABELS.las：无效行仅三预测列写 NULL，DEPT/VALID 保留。
    QFile lasFile( result.labelsPath );
    QVERIFY( lasFile.open( QIODevice::ReadOnly ) );
    const QString las = QString::fromUtf8( lasFile.readAll() );
    QVERIFY( las.contains( QStringLiteral( "-999.2500" ) ) );
    lasFile.close();
    QStringList lasNames;
    QList<LasCurve> lasCurvesRead;
    QString lasError;
    QVERIFY2( LasParser::parse( result.labelsPath, lasNames, lasCurvesRead, &lasError ), qPrintable( lasError ) );
    QCOMPARE( lasNames, ( QStringList{ QStringLiteral( "DEPT" ), QStringLiteral( "CLUSTER" ), QStringLiteral( "CONFIDENCE" ),
                                      QStringLiteral( "DIST2" ), QStringLiteral( "VALID" ) } ) );
    QCOMPARE( lasCurvesRead.size(), 5 );
    for( const LasCurve &curve : lasCurvesRead )
      QCOMPARE( curve.values.size(), 21 );
    const auto lasRow = [&]( int i, bool valid ) {
      QCOMPARE( lasCurvesRead.at( 0 ).values.at( i ), 1000.0 + 0.125 * i );
      QCOMPARE( lasCurvesRead.at( 4 ).values.at( i ), valid ? 1.0 : 0.0 );
      for( int column = 1; column <= 3; ++column )
        QCOMPARE( std::isnan( lasCurvesRead.at( column ).values.at( i ) ), !valid );
    };
    lasRow( 0, false ); // 首行缺测：DEPT/VALID 保留，三预测列 NULL
    lasRow( 10, false ); // 中间缺测
    lasRow( 20, false ); // 末行缺测
    lasRow( 1, true );
    lasRow( 19, true );
    // QC 不含自身 hash，三端口摘要与 manifest 一致；经 parseWellClusterQc 认证。
    QFile qcFile( result.qcPath );
    QVERIFY( qcFile.open( QIODevice::ReadOnly ) );
    const QByteArray qcBytes = qcFile.readAll();
    const QJsonObject qc = QJsonDocument::fromJson( qcBytes ).object();
    QVERIFY( !qc.contains( QStringLiteral( "qc_sha256" ) ) && !qc.contains( QStringLiteral( "self_sha256" ) ) );
    QVERIFY( !qcBytes.contains( result.qcSha256.toLatin1() ) );
    ParsedWellClusterQc parsed;
    QCOMPARE( parseWellClusterQc( qcBytes, QStringLiteral( "op-ports" ), {}, fitPlan,
                                  ManifestPortDigest{ result.modelBytes, result.modelSha256 },
                                  ManifestPortDigest{ result.labelsBytes, result.labelsSha256 },
                                  ManifestPortDigest{ result.rowsBytes, result.rowsSha256 }, &parsed ),
              QString() );
    QCOMPARE( parsed.validRows, 18 );
    QCOMPARE( parsed.rowsRequested, 21 );
    QVERIFY( parseWellClusterQc( qcBytes, QStringLiteral( "op-other" ), {}, fitPlan, ManifestPortDigest{ result.modelBytes, result.modelSha256 },
                                 ManifestPortDigest{ result.labelsBytes, result.labelsSha256 },
                                 ManifestPortDigest{ result.rowsBytes, result.rowsSha256 }, &parsed ) != QString() );
    QVERIFY( parseWellClusterQc( qcBytes, QStringLiteral( "op-ports" ), {}, fitPlan, ManifestPortDigest{ result.modelBytes, QString( 64, 'f' ) },
                                 ManifestPortDigest{ result.labelsBytes, result.labelsSha256 },
                                 ManifestPortDigest{ result.rowsBytes, result.rowsSha256 }, &parsed ) != QString() );
    // 分页拼接：samples 全部页无重复/无缺行，cursor 绑定视图/摘要。
    QJsonObject all;
    int rowIndex = 0;
    int pages = 0;
    QString code;
    const QJsonObject summaryJson = QJsonObject::fromVariantMap( result.summary );
    do
    {
      const QByteArray slice = rowsBytes.mid( rowIndex * kRowRecordBytes, 7 * kRowRecordBytes );
      const QJsonObject page = buildWellClusterSamplesPage( summaryJson, slice, 21, rowIndex, 7, QStringLiteral( "op-ports" ),
                                                            QStringLiteral( "op-ports" ), QStringLiteral( "scope" ), result.rowsSha256,
                                                            operationJson(), 65536, &code );
      QVERIFY2( !page.isEmpty(), qPrintable( code ) );
      const QJsonArray rows = page.value( QStringLiteral( "rows" ) ).toArray();
      for( int index = 0; index < rows.size(); ++index )
      {
        const QJsonObject r = rows.at( index ).toObject();
        QCOMPARE( r.value( QStringLiteral( "row" ) ).toInt(), rowIndex + index );
        all.insert( QString::number( r.value( QStringLiteral( "row" ) ).toInt() ), r );
      }
      rowIndex += rows.size();
      ++pages;
      const QJsonObject pg = page.value( QStringLiteral( "page" ) ).toObject();
      if( !pg.value( QStringLiteral( "has_more" ) ).toBool() )
        break;
      WellClusterReadCursor cur;
      QVERIFY( decodeWellClusterCursor( pg.value( QStringLiteral( "next_cursor" ) ).toString(), QStringLiteral( "op-ports" ),
                                        QStringLiteral( "scope" ), result.rowsSha256, QStringLiteral( "samples" ), &cur, &code ) );
      QCOMPARE( cur.nextIndex, rowIndex );
      QVERIFY( !decodeWellClusterCursor( pg.value( QStringLiteral( "next_cursor" ) ).toString(), QStringLiteral( "op-ports" ),
                                         QStringLiteral( "other" ), result.rowsSha256, QStringLiteral( "samples" ), &cur, &code ) );
      QVERIFY( !decodeWellClusterCursor( pg.value( QStringLiteral( "next_cursor" ) ).toString(), QStringLiteral( "op-ports" ),
                                         QStringLiteral( "scope" ), QString( 64, '0' ), QStringLiteral( "samples" ), &cur, &code ) );
      QVERIFY( !decodeWellClusterCursor( pg.value( QStringLiteral( "next_cursor" ) ).toString(), QStringLiteral( "op-ports" ),
                                         QStringLiteral( "scope" ), result.rowsSha256, QStringLiteral( "model" ), &cur, &code ) );
    } while( pages < 10 );
    QCOMPARE( all.size(), 21 );
    QCOMPARE( pages, 3 );
    QVERIFY( all.value( QStringLiteral( "0" ) ).toObject().value( QStringLiteral( "cluster" ) ).toInt() == -1 );
    // 极小预算明确报 page_budget_too_small，不截 JSON。
    QVERIFY( buildWellClusterSamplesPage( summaryJson, rowsBytes.mid( 0, 7 * kRowRecordBytes ), 21, 0, 7, QStringLiteral( "op-ports" ),
                                          QStringLiteral( "op-ports" ), QStringLiteral( "scope" ), result.rowsSha256, operationJson(), 200, &code )
              .isEmpty() );
    QCOMPARE( code, QStringLiteral( "page_budget_too_small" ) );
    // model 视图按中心分页。
    ClusterModel model;
    QVERIFY( decodeClusterModel( modelBytesOfFile( result.modelPath ), &model, &code ) );
    const QJsonObject modelPage = buildWellClusterModelPage( model, 0, 1, QStringLiteral( "op-ports" ), QStringLiteral( "scope" ), result.modelSha256,
                                                             operationJson(), modelRefFromManifest( QStringLiteral( "op-ports" ), { result.modelBytes, result.modelSha256 } ),
                                                             65536, &code );
    QVERIFY2( !modelPage.isEmpty(), qPrintable( code ) );
    QCOMPARE( modelPage.value( QStringLiteral( "rows" ) ).toArray().size(), 1 );
    QVERIFY( modelPage.value( QStringLiteral( "page" ) ).toObject().value( QStringLiteral( "has_more" ) ).toBool() );
    QVERIFY( buildWellClusterModelPage( model, 5, 1, QStringLiteral( "op-ports" ), QStringLiteral( "scope" ), result.modelSha256, operationJson(), {}, 65536, &code )
              .isEmpty() );
    // summary 视图。
    const QJsonObject summary = buildWellClusterSummaryPage( parsed, QStringLiteral( "op-ports" ), QStringLiteral( "op-ports" ), operationJson(),
                                                             modelRefFromManifest( QStringLiteral( "op-ports" ), { result.modelBytes, result.modelSha256 } ),
                                                             65536, &code );
    QVERIFY2( !summary.isEmpty(), qPrintable( code ) );
    QCOMPARE( summary.value( QStringLiteral( "view" ) ).toString(), QStringLiteral( "summary" ) );
    QCOMPARE( summary.value( QStringLiteral( "rows" ) ).toObject().value( QStringLiteral( "valid" ) ).toInt(), 18 );
    QVERIFY( summary.value( QStringLiteral( "model_ref" ) ).toObject().value( QStringLiteral( "operation_id" ) ).toString() == QLatin1String( "op-ports" ) );
    QVERIFY( buildWellClusterSummaryPage( parsed, QStringLiteral( "op-ports" ), {}, operationJson(), {}, 100, &code ).isEmpty() );
    QCOMPARE( code, QStringLiteral( "page_budget_too_small" ) );
    // APPLY 输出：MODEL 与原 FIT 逐字节一致，QC 记录 apply 来源。
    FrozenClusterSnapshot applySnap = snap;
    applySnap.modelBytes = modelBytesOfFile( result.modelPath );
    WellClusterPlan applyPlan = makePlan( kModeApply, { "GR", "RHOB" }, { "GAPI", "G/CC" }, 21, 18, 2, "42", 50, "kmeans", "op-ports" );
    applyPlan.sourceModel.sha256 = result.modelSha256;
    applyPlan.sourceModel.byteSize = result.modelBytes;
    applyPlan.modelRef.sha256 = result.modelSha256;
    applyPlan.modelRef.byteSize = result.modelBytes;
    ClusterComputeResult applied;
    QCOMPARE( computeWellClusterOutputs( applyPlan, applySnap, dir.filePath( "apply" ), QStringLiteral( "op-apply" ), bigBudget(), {}, &applied ),
              QString() );
    QCOMPARE( applied.modelSha256, result.modelSha256 );
    QCOMPARE( applied.modelBytes, result.modelBytes );
    QCOMPARE( applied.summary.value( QStringLiteral( "source_fit_operation_id" ) ).toString(), QStringLiteral( "op-ports" ) );
    QCOMPARE( applied.summary.value( QStringLiteral( "model_ref" ) ).toJsonObject().value( QStringLiteral( "operation_id" ) ).toString(),
              QStringLiteral( "op-ports" ) );
    const QJsonObject applyQc = QJsonDocument::fromJson( fileBytes( applied.qcPath ) ).object();
    QCOMPARE( applyQc.value( QStringLiteral( "apply_source" ) ).toObject().value( QStringLiteral( "fit_operation_id" ) ).toString(),
              QStringLiteral( "op-ports" ) );
    // 破坏快照内模型字节 → APPLY 拒绝（不静默修复）。
    FrozenClusterSnapshot broken = applySnap;
    broken.modelBytes[10] = char( broken.modelBytes[10] ^ 0x01 );
    QCOMPARE( computeWellClusterOutputs( applyPlan, broken, dir.filePath( "broken" ), QStringLiteral( "op-apply" ), bigBudget(), {}, &applied ) != QString(),
              true );
  }

private:
  static QByteArray modelBytesOfFile( const QString &path )
  {
    return fileBytes( path );
  }
  static QByteArray fileBytes( const QString &path )
  {
    QFile f( path );
    if( !f.open( QIODevice::ReadOnly ) )
      return {};
    return f.readAll();
  }
  static QJsonObject operationJson()
  {
    return { { QStringLiteral( "execution" ), QStringLiteral( "succeeded" ) }, { QStringLiteral( "commitState" ), QStringLiteral( "not_requested" ) } };
  }
};

PALEO_QTEST_MAIN( TestM1ClusterModel )
#include "tst_m1_cluster_model.moc"

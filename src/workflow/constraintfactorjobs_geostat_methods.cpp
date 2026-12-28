// 层：功能
// PR-2.4：自 constraintfactorjobs_geostat.cpp 析出——cokriging / SGS 屏障物化 /
// SGS / QC 落盘 / 成果暂存段。函数体逐字搬迁。
// 方向57：从原 constraintfactorjobs.cpp 按函数族析出。方法定义逐字搬迁，
// 类契约仍在 workflows.h（公共 API 零改动）；族间共享辅助经
// constraintfactorjobs_internal.h。
#include "../algorithms/ensemblestats.h" // StatsRequest（方向47 集合统计派生）
#include "../algorithms/geostat/cokriging.h"
#include "../algorithms/geostat/crossvalidation.h" // P2 LOO（P4 抽出） // CoKrigingModel / ordinaryCoKriging
#include "../algorithms/geostat/kriging.h" // KrigingParams / KrigingResult（方向18）
#include "../algorithms/geostat/sgs.h"       // SgsParams / SgsResult（方向18）
#include "../algorithms/geostat/variogram.h" // 变差函数模型（方向18）
#include "../algorithms/rasterout.h" // PaleoRasterOut / createFloatRaster
#include "../algorithms/singlefactor/cartographicworkfile.h"
#include "../algorithms/singlefactor/sgsbarrier.h" // P3：BarrierGrid → SgsBarrierInput
#include "../algorithms/singlefactor/support.h"    // P3：labelHardBarriers（grid_connectivity_v1）
#include "../catalog/datacatalog.h"
#include "../domain/arearules.h"
#include "../domain/singlefactorrequest.h" // 制图工作场不进融合/分相
#include "../metadata/constraintstore.h"
#include "../metadata/paleoprojectstore.h"
#include "../qgis/factorcontour.h"
#include "../qgis/factorstylewriter.h"
#include "../qgis/geostatjobops.h"
#include "../qgis/qgiseditingservice.h" // 拓扑提交门（geometryCommitError）
#include "../qgis/qgislayerservice.h"
#include "../qgis/qgisprocessingservice.h"
#include "../services/jobrunner_types.h"
#include "../services/paleotaskservice.h"
#include "../domain/singlefactordef.h"
#include "boundarysemantics.h" // 相界地质语义类型词表
#include "constraintfactorjobs_internal.h"
#include "constraintanalysisidentity.h"
#include "factorevidenceconfirmation.h"
#include "constraintworkflow_internal.h"
#include "constraintuseplan.h"
#include "derivedassets.h"
#include "algorithmpublish.h"
#include "algorithmadapters.h"
#include "nativecppadapter.h"
#include "nativeinputs_geostat.h"
#include "mappingworkflow.h"
#include "realizationworkflow.h"
#include "workflows.h"
#include "constraintjobs.h" // #558：job 族完整定义（原内嵌 workflows.h）
#include "workflows_internal.h"
#include "../io/atomicwrite.h"
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPointer>
#include <QSet>
#include <QUuid>
#include <QVariantList>
#include <algorithm>
#include <array>
#include <cmath>
#include <cpl_conv.h>
#include <cstring>
#include <gdal.h>
#include <ogr_spatialref.h>

#include "constraintfactorjobs_geostat_internal.h"

using namespace paleo::constraint_detail;
using paleo::geostat::CvPrediction;
using paleo::geostat::leaveOneOut;

namespace paleo::geostat_job_detail
{


// 方法执行段（cokriging）：协变量取样、ρ 估计/钳制、协克里金 + LOO。
bool runGeostatCokriging( const GeostatRunContext &ctx, const std::vector<paleo::geostat::Sample> &samples,
                          GeostatQcParts *parts, QVariantMap &qcParameters )
{
  ConstraintWorkflow::GeostatJob *job = ctx.job;
  const paleo::geostat::GridSpec &grid = ctx.grid;
  const paleo::geostat::VariogramModel &model = ctx.model;
  const paleo::geostat::Control &control = ctx.control;
  const QString &tempDir = ctx.tempDir;
  const double *const geoTransform = ctx.geoTransform.data();
  const QString &crsWkt = ctx.crsWkt;
  const int maxPoints = ctx.maxPoints;
  const double searchRadius = ctx.searchRadius;
  QVariantMap &counts = parts->counts;
  QVariantMap &cvNode = parts->cvNode;
  QVariantMap &cokrigingNode = parts->cokrigingNode;
  const std::function<bool()> &cancelled = control.cancelled;
  const QString covariateLayerId = job->params.value( QStringLiteral( "covariateLayerId" ) ).toString();
  const auto samplingNode = []( const paleo::qgis::CovariateSampleDiag &diag ) {
    QVariantMap node;
    node.insert( QStringLiteral( "requested" ), diag.requested );
    node.insert( QStringLiteral( "sampled" ), diag.sampled );
    node.insert( QStringLiteral( "nodata" ), diag.nodata );
    node.insert( QStringLiteral( "out_of_extent" ), diag.outOfExtent );
    node.insert( QStringLiteral( "non_finite" ), diag.nonFinite );
    node.insert( QStringLiteral( "transform_failed" ), diag.transformFailed );
    node.insert( QStringLiteral( "crs_compute" ), diag.computeCrs );
    node.insert( QStringLiteral( "crs_raster" ), diag.rasterCrs );
    node.insert( QStringLiteral( "transform_mode" ), diag.transformMode );
    return node;
  };
  QVector<QPointF> wellPoints;
  wellPoints.reserve( static_cast<qsizetype>( samples.size() ) );
  for ( const paleo::geostat::Sample &s : samples )
    wellPoints.push_back( QPointF( s.x, s.y ) );
  const int totalCells = grid.cols * grid.rows;
  const int maxSec = job->params.value( QStringLiteral( "covariateMaxSamples" ), 2048 ).toInt();
  const int step = std::max( 1, static_cast<int>( std::ceil( std::sqrt( static_cast<double>( totalCells ) / std::max( 64, maxSec ) ) ) ) );
  QVector<QPointF> gridPoints;
  for ( int r = 0; r < grid.rows; r += step )
    for ( int c = 0; c < grid.cols; c += step )
      gridPoints.push_back( QPointF( grid.cellCenterX( c ), grid.cellCenterY( r ) ) );
  std::vector<double> wellValues;
  std::vector<double> gridValues;
  paleo::qgis::CovariateSampleDiag wellDiag;
  paleo::qgis::CovariateSampleDiag gridDiag;
  bool invalidRaster = false;
  const auto covResult = paleo::qgis::sampleCovariateWellAndGrid(
      job->parentPaths.last(), crsWkt, wellPoints, gridPoints, cancelled,
      &wellValues, &wellDiag, &gridValues, &gridDiag, &invalidRaster );
  if ( !covResult )
  {
    job->error = invalidRaster
                     ? ConstraintWorkflow::tr( "协克里金方法需要有效的次级协变量图层 (covariateLayerId)" )
                     : covResult.message();
    return false;
  }
  std::vector<double> primaryZ;
  std::vector<double> secondaryZ;
  primaryZ.reserve( samples.size() );
  secondaryZ.reserve( samples.size() );
  for ( std::size_t i = 0; i < samples.size(); ++i )
  {
    if ( std::isfinite( wellValues[i] ) )
    {
      primaryZ.push_back( samples[i].value );
      secondaryZ.push_back( wellValues[i] );
    }
  }

  double rho = 0.0;
  QString rhoSource = QStringLiteral( "default_zero" );
  if ( job->params.contains( QStringLiteral( "crossCorrelation" ) ) )
  {
    rho = job->params.value( QStringLiteral( "crossCorrelation" ) ).toDouble();
    rhoSource = QStringLiteral( "explicit" );
  }
  else if ( job->params.contains( QStringLiteral( "cross_correlation" ) ) )
  {
    rho = job->params.value( QStringLiteral( "cross_correlation" ) ).toDouble();
    rhoSource = QStringLiteral( "explicit" );
  }
  else if ( primaryZ.size() >= 3 )
  {
    rhoSource = QStringLiteral( "estimated_colocated" );
    const std::size_t n = primaryZ.size();
    double sum1 = 0, sum2 = 0;
    for ( std::size_t i = 0; i < n; ++i )
    {
      sum1 += primaryZ[i];
      sum2 += secondaryZ[i];
    }
    const double mean1 = sum1 / static_cast<double>( n );
    const double mean2 = sum2 / static_cast<double>( n );
    double cov = 0, var1 = 0, var2 = 0;
    for ( std::size_t i = 0; i < n; ++i )
    {
      const double d1 = primaryZ[i] - mean1;
      const double d2 = secondaryZ[i] - mean2;
      cov += d1 * d2;
      var1 += d1 * d1;
      var2 += d2 * d2;
    }
    if ( var1 > 1e-12 && var2 > 1e-12 )
      rho = cov / std::sqrt( var1 * var2 );
    else
    {
      rho = 0.0;
      rhoSource = QStringLiteral( "estimated_degenerate_zero" );
    }
  }
  if ( !std::isfinite( rho ) )
  {
    job->error = ConstraintWorkflow::tr( "协克里金交叉相关系数无效" );
    return false;
  }
  const double rhoRequested = rho;
  rho = std::clamp( rho, -0.99, 0.99 );
  // ρ=0 时交叉协方差为零、次级权重恒为零：结果等同只用主变量的普通克里金。
  // 方法名不改（仍是 cokriging 方程组），但如实标注协变量未生效。
  cokrigingNode.insert( QStringLiteral( "rho_source" ), rhoSource );
  cokrigingNode.insert( QStringLiteral( "rho_requested" ), rhoRequested );
  cokrigingNode.insert( QStringLiteral( "rho_effective" ), rho );
  cokrigingNode.insert( QStringLiteral( "rho_clamped" ), rho != rhoRequested );
  cokrigingNode.insert( QStringLiteral( "colocated_samples" ), static_cast<int>( primaryZ.size() ) );
  cokrigingNode.insert( QStringLiteral( "covariate_effective" ), rho != 0.0 );
  cokrigingNode.insert( QStringLiteral( "secondary_model" ),
                        QStringLiteral( "primary_variogram_nugget_zero" ) );

  std::vector<paleo::geostat::Sample> secondarySamples;
  // secondary 坐标保留计算 CRS（变换只用于采样定位，核内不换坐标域）。
  for ( std::size_t i = 0; i < static_cast<std::size_t>( gridPoints.size() ); ++i )
    if ( std::isfinite( gridValues[i] ) )
      secondarySamples.push_back(
          paleo::geostat::Sample{ gridPoints[static_cast<qsizetype>( i )].x(),
                                  gridPoints[static_cast<qsizetype>( i )].y(),
                                  gridValues[i] } );
  if ( secondarySamples.empty() )
  {
    job->error = ConstraintWorkflow::tr( "协变量栅格在计算网格范围内无有效数据" );
    return false;
  }
  // PW-019：模型假设协变量处于主变量单位/方差（γ12=ρ·γ1、γ22 取主基台），
  // 原始协变量值必须先按配置点统计线性标定，否则估值随协变量单位缩放。
  bool covariateRescaled = false;
  secondarySamples = paleo::geostat::rescaleSecondaryToPrimary( secondarySamples, primaryZ, secondaryZ,
                                                                &covariateRescaled );
  cokrigingNode.insert( QStringLiteral( "secondary_rescaled_to_primary" ), covariateRescaled );
  // P3：协变量采样两类位置（井位/格点）的实际 CRS 与成功/失败分类计数——
  // 「有图层」不等于「协变量有效」，数量对得上才算数。
  cokrigingNode.insert( QStringLiteral( "covariate_sampling" ),
                        QVariantMap{ { QStringLiteral( "wells" ), samplingNode( wellDiag ) },
                                     { QStringLiteral( "grid" ), samplingNode( gridDiag ) } } );

  paleo::geostat::CoKrigingModel coModel;
  coModel.primary = model;
  // #326：次级自变差必须与交叉项同单位。交叉项是 ρ·γ1（主变量单位，
  // cokriging.h crossSemivariance），所以 γ22 也要落在主变量基台上——
  // 即 scaled MM1 的两基台相等那种退化。原实现把 γ22 的拱高换成协变量
  // 井点原始方差，地震属性与孔隙度/厚度差几个数量级时，方程组里混了两
  // 种单位：Pearson ρ 不再是那个 ρ，次级块还会主导条件数。测得的协变量
  // 方差只进 QC 参数，不改模型。
  coModel.secondary = model;
  coModel.secondary.nugget = 0.0;
  // 纯块金主变差（sill=0，方差全在 nugget）时不能把 secondary.nugget 也归零：
  // 那会让 γ22≡0、次级块秩亏（LU 奇异→整幅 nodata 而 Status 仍 Ok，正是
  // C.5 总基台闸要拒的退化）。总基台守恒到 secondary.sill，单位口径不变
  // （γ22 仍落在主变量基台上，同 #326）。
  if (coModel.secondary.sill <= 0.0)
    coModel.secondary.sill = model.nugget + model.sill;
  if ( !secondaryZ.empty() )
  {
    double secMean = 0;
    for ( double val : secondaryZ )
      secMean += val;
    secMean /= secondaryZ.size();
    double secVar = 0;
    for ( double val : secondaryZ )
      secVar += ( val - secMean ) * ( val - secMean );
    secVar /= secondaryZ.size();
    job->params.insert( QStringLiteral( "covariate_sample_variance" ),
                        QString::number( secVar, 'g', 10 ) );
  }
  coModel.crossCorrelation = rho;

  // algo-atom P2：ordinary_cokriging 经 NativeCppAdapter
  job->supportPath = QDir( tempDir ).filePath( QStringLiteral( "variance.tif" ) );
  paleo::OrdinaryCoKrigingInputs coIn;
  coIn.primary = samples;
  coIn.secondary = secondarySamples;
  coIn.grid = grid;
  coIn.model = coModel;
  coIn.params.maxPrimary = maxPoints;
  coIn.params.maxSecondary = maxPoints;
  coIn.params.searchRadius = searchRadius;
  coIn.control = control;
  coIn.estimatePath = job->outputPath;
  coIn.variancePath = job->supportPath;
  for ( int i = 0; i < 6; ++i )
    coIn.geoTransform[static_cast<std::size_t>( i )] = geoTransform[i];
  coIn.crs = paleo::qgis::rasterCrsFromWkt( crsWkt );
  coIn.canonicalCrsWkt = DataCatalog::localGridCrsWkt();
  paleo::NativeCppAdapter native;
  QString nativeErr;
  const AlgorithmRunResult coRun = native.runOrdinaryCoKriging( coIn, &nativeErr );
  if ( !coRun.ok )
  {
    job->error = nativeErr.isEmpty() ? ConstraintWorkflow::tr( "协克里金失败" ) : nativeErr;
    return false;
  }
  counts.insert( QStringLiteral( "finite" ), coRun.diagnostics.value( QStringLiteral( "finite_cells" ) ) );
  counts.insert( QStringLiteral( "nodata" ), coRun.diagnostics.value( QStringLiteral( "nodata_cells" ) ) );
  counts.insert( QStringLiteral( "solver_failures" ),
                 coRun.diagnostics.value( QStringLiteral( "solver_failures" ) ) );
  counts.insert( QStringLiteral( "secondary_samples" ), static_cast<int>( secondarySamples.size() ) );
  {
    paleo::geostat::CoKrigingParams coParams;
    coParams.maxPrimary = maxPoints;
    coParams.maxSecondary = maxPoints;
    coParams.searchRadius = searchRadius;
    bool cvCancelled = false;
    cvNode = leaveOneOut(
        samples, QStringLiteral( "ordinary_cokriging" ),
        [&]( double x, double y, const std::vector<paleo::geostat::Sample> &rest ) {
          const paleo::geostat::CoKrigingPointResult point =
              paleo::geostat::coKrigingAt( x, y, rest, secondarySamples, coModel, coParams );
          return CvPrediction{ point.ok, point.estimate, point.variance };
        },
        cancelled, &cvCancelled );
    if ( cvCancelled )
    {
      job->error = ConstraintWorkflow::tr( "已取消" );
      return false;
    }
  }
  qcParameters.insert( QStringLiteral( "cross_correlation" ), rho );
  qcParameters.insert( QStringLiteral( "covariate_layer_id" ), covariateLayerId );
  return true;
}

// P3：SGS 硬屏障物化段——把 prepare 冻结的屏障部件（store CRS）变换到
// 计算/井域并经既有分区核（grid_connectivity_v1：supercover 栅格化 + 4 连通，
// 有限端点可绕行）产生格/样本分量归属。consumed 以引擎实际落格为准
//（BarrierGrid.consumedIds），计划 consumed 但未落格的线如实转 unused。
// 返回 true 且 *active=false 表示「计划有线但无一落格/无屏障线」——沿原
// 数值路径执行（golden anchor 契约），不绕一遍新流程。失败返回 false 并写
// job->error（运行前明确拒绝，不留被标记成功的输出）。
bool materializeSgsBarrier( ConstraintWorkflow::GeostatJob *job,
                            const std::vector<paleo::geostat::Sample> &samples,
                            const paleo::geostat::GridSpec &grid,
                            const QString &sampleCrsWkt,
                            const std::function<bool()> &cancelled,
                            paleo::geostat::SgsBarrierInput *barrierInput, bool *active )
{
  *active = false;
  if ( job->barrierLines.empty() )
    return true;
  if ( cancelled && cancelled() )
  {
    job->error = ConstraintWorkflow::tr( "已取消" );
    return false;
  }
  // 幂等防御：同一 job 重复物化时不重复累计引擎回执（此前追加的
  // planned 相关条目先清掉，prepare 侧的 unused 原因保留）。
  if ( !job->constraintsConsumed.isEmpty() )
  {
    job->constraintsConsumed.clear();
    QVariantList kept;
    for ( const QVariant &item : job->constraintsUnused )
      if ( !job->plannedBarrierIds.contains(
               item.toMap().value( QStringLiteral( "id" ) ).toString() ) )
        kept << item;
    job->constraintsUnused = kept;
    job->barrierStats.clear();
  }

  // store CRS（本地工程网格约定）→ 计算 CRS：栅格化必须与井样本同域。
  std::vector<paleo::singlefactor::ConstraintLine> lines = job->barrierLines;
  QString barrierId, sampleId, failedLineId;
  const auto txErr = paleo::qgis::transformConstraintLinesCrs(
      job->barrierCrsWkt, sampleCrsWkt, &lines, &barrierId, &sampleId, &failedLineId );
  if ( txErr == paleo::qgis::TransformLinesError::BadBarrierCrs )
  {
    job->error = ConstraintWorkflow::tr( "约束库 CRS 无法解析，不能栅格化硬屏障" );
    return false;
  }
  if ( txErr == paleo::qgis::TransformLinesError::NoTransform )
  {
    job->error = ConstraintWorkflow::tr( "硬屏障 CRS（%1）无法变换到井点坐标系（%2）——"
                                         "请先完成工程网格配准或统一坐标系" )
                     .arg( barrierId, sampleId );
    return false;
  }
  if ( txErr == paleo::qgis::TransformLinesError::TransformFailed )
  {
    job->error = ConstraintWorkflow::tr( "硬屏障 %1 的几何无法变换到井点坐标系" )
                     .arg( failedLineId );
    return false;
  }

  std::vector<paleo::singlefactor::Sample> barrierSamples;
  barrierSamples.reserve( samples.size() );
  for ( const paleo::geostat::Sample &sample : samples )
  {
    paleo::singlefactor::Sample mapped;
    mapped.x = sample.x;
    mapped.y = sample.y;
    mapped.value = sample.value;
    barrierSamples.push_back( mapped );
  }
  const double span =
      std::max( grid.cols * grid.pixelWidth, -grid.pixelHeight * grid.rows );
  paleo::singlefactor::Control barrierControl;
  barrierControl.cancelled = cancelled;
  const paleo::singlefactor::BarrierGrid labeled = paleo::singlefactor::labelHardBarriers(
      paleo::singlefactor::toSinglefactorGrid( grid ), lines, barrierSamples, span * 1e-9,
      &barrierControl );
  if ( !labeled.error.empty() )
  {
    job->error = ConstraintWorkflow::tr( "硬屏障栅格化失败：%1" )
                     .arg( QString::fromStdString( labeled.error ) );
    return false;
  }
  if ( labeled.barrierCells < 0 )
  {
    job->error = ConstraintWorkflow::tr( "已取消" ); // #417 取消哨兵（barrierCells<0）
    return false;
  }
  if ( !labeled.ambiguous.empty() )
  {
    job->error = ConstraintWorkflow::tr( "有 %1 口井落在硬屏障线上，两侧归属不明确——"
                                         "请移动井位或调整屏障几何" )
                     .arg( labeled.ambiguous.size() );
    return false;
  }

  *barrierInput =
      paleo::singlefactor::toSgsBarrierInput( labeled, barrierSamples, "grid_connectivity_v1" );

  // 引擎回执对账：实际落格的屏障才进 consumed；计划侧 consumed 但未落格的
  // 部件如实转 unused（线在计算域外/对网格未生效——不冒充已消费）。
  // consumed 结构与 localdirection 血缘同口径 {id, role}。
  QStringList consumedIds;
  for ( const std::string &id : labeled.consumedIds )
    consumedIds << QString::fromStdString( id );
  QVariantList consumed;
  for ( const QString &id : consumedIds )
    consumed << QVariantMap{ { QStringLiteral( "id" ), id },
                             { QStringLiteral( "role" ), QStringLiteral( "hard_barrier" ) } };
  job->constraintsConsumed = consumed;
  for ( const QString &planned : job->plannedBarrierIds )
    if ( !consumedIds.contains( planned ) )
      job->constraintsUnused << QVariantMap{ { QStringLiteral( "id" ), planned },
                                             { QStringLiteral( "reason" ),
                                               QStringLiteral( "rasterized_no_cells" ) } };

  // 分量统计 + 无样本分量预检（数值核在分配大数组前还有兜底拒绝；此处
  // 先给中文事实——与 localidw「硬隔断无井闭合区」同口径）。
  QVariantList componentSamples;
  QVariantList componentCells;
  std::vector<int> sampleCount( static_cast<std::size_t>( barrierInput->componentCount ), 0 );
  for ( int label : barrierInput->sampleComponent )
    if ( label >= 0 )
      ++sampleCount[static_cast<std::size_t>( label )];
  for ( int component = 0; component < barrierInput->componentCount; ++component )
  {
    if ( sampleCount[static_cast<std::size_t>( component )] == 0 )
    {
      job->error = ConstraintWorkflow::tr( "硬屏障把计算网格分成了 %1 个区，其中第 %2 个区"
                                           "没有井样本（硬隔断无井闭合区，与局部 IDW 同口径拒绝）" )
                       .arg( barrierInput->componentCount )
                       .arg( component + 1 );
      return false;
    }
    componentSamples << sampleCount[static_cast<std::size_t>( component )];
  }
  std::vector<int> cellCount( static_cast<std::size_t>( barrierInput->componentCount ), 0 );
  for ( int label : barrierInput->cellComponent )
    if ( label >= 0 )
      ++cellCount[static_cast<std::size_t>( label )];
  for ( int count : cellCount )
    componentCells << count;

  QVariantMap stats;
  stats.insert( QStringLiteral( "model" ), QStringLiteral( "grid_connectivity_v1" ) );
  stats.insert( QStringLiteral( "components" ), barrierInput->componentCount );
  stats.insert( QStringLiteral( "barrier_cells" ), labeled.barrierCells );
  stats.insert( QStringLiteral( "component_samples" ), componentSamples );
  stats.insert( QStringLiteral( "component_cells" ), componentCells );
  // W4 口径：分量内去重样本各自的正态得分表；变差模型全场共享（显式或
  // 自动拟合），不冒充每断块独立拟合。
  stats.insert( QStringLiteral( "normal_scores" ), QStringLiteral( "per_component" ) );
  stats.insert( QStringLiteral( "variogram_shared_across_components" ), true );
  job->barrierStats = stats;

  *active = !consumedIds.isEmpty();
  if ( !*active )
  {
    // 计划有线但无一落格：已逐条转 unused（rasterized_no_cells），沿原
    // 数值路径执行，不把空分量配置送进核。
    job->barrierStats.clear();
    job->constraintsConsumed.clear();
  }
  return true;
}

// 方法执行段（sgs）：顺序高斯模拟 + 均值/标准差栅格 + 成员栅格持久化。
bool runGeostatSgs( const GeostatRunContext &ctx, const std::vector<paleo::geostat::Sample> &samples,
                    GeostatQcParts *parts )
{
  ConstraintWorkflow::GeostatJob *job = ctx.job;
  const paleo::geostat::GridSpec &grid = ctx.grid;
  const paleo::geostat::VariogramModel &model = ctx.model;
  const paleo::geostat::Control &control = ctx.control;
  const QString &tempDir = ctx.tempDir;
  const double *const geoTransform = ctx.geoTransform.data();
  const QString &crsWkt = ctx.crsWkt;
  const int maxPoints = ctx.maxPoints;
  const double searchRadius = ctx.searchRadius;
  QVariantMap &counts = parts->counts;
  QVariantMap &cvNode = parts->cvNode;
  QVariantMap &sgsNode = parts->sgsNode;
  // algo-atom P2：sgs 经 NativeCppAdapter（均值/标准差/成员写盘）
  paleo::geostat::SgsParams sgsParams;
  sgsParams.nRealizations = job->params.value( QStringLiteral( "realizations" ), 4 ).toInt();
  sgsParams.seed = static_cast<std::uint64_t>( job->params.value( QStringLiteral( "seed" ), 42 ).toLongLong() );
  sgsParams.maxPoints = maxPoints;
  sgsParams.searchRadius = searchRadius;
  // P3：实际落格的硬屏障进数值核（静态井 + 已模拟格邻域同时隔断；无屏障
  // 时 barrier 为空 → 原数值路径，golden anchor 契约不变）。
  if ( ctx.barrierActive )
    sgsParams.barrier = ctx.barrier;
  job->supportPath = QDir( tempDir ).filePath( QStringLiteral( "std.tif" ) );
  paleo::SgsInputs sgsIn;
  sgsIn.samples = samples;
  sgsIn.grid = grid;
  sgsIn.model = model;
  sgsIn.params = sgsParams;
  sgsIn.control = control;
  sgsIn.meanPath = job->outputPath;
  sgsIn.stdPath = job->supportPath;
  sgsIn.persistRealizations =
      job->params.value( QStringLiteral( "persistRealizations" ), true ).toBool();
  sgsIn.memberPathPrefix = QDir( tempDir ).filePath( QStringLiteral( "member_r" ) );
  for ( int i = 0; i < 6; ++i )
    sgsIn.geoTransform[static_cast<std::size_t>( i )] = geoTransform[i];
  sgsIn.crs = paleo::qgis::rasterCrsFromWkt( crsWkt );
  sgsIn.canonicalCrsWkt = DataCatalog::localGridCrsWkt();
  paleo::NativeCppAdapter native;
  QString nativeErr;
  const AlgorithmRunResult sgsRun = native.runSgs( sgsIn, &nativeErr );
  if ( !sgsRun.ok )
  {
    job->error = nativeErr.isEmpty() ? ConstraintWorkflow::tr( "SGS 失败" ) : nativeErr;
    return false;
  }
  job->memberPaths = sgsRun.diagnostics.value( QStringLiteral( "member_paths" ) ).toStringList();
  if ( sgsIn.persistRealizations )
    job->memberSeed = sgsParams.seed;
  counts.insert( QStringLiteral( "finite" ), sgsRun.diagnostics.value( QStringLiteral( "finite_cells" ) ) );
  counts.insert( QStringLiteral( "nodata" ), sgsRun.diagnostics.value( QStringLiteral( "nodata_cells" ) ) );
  counts.insert( QStringLiteral( "solver_failures" ),
                 sgsRun.diagnostics.value( QStringLiteral( "solver_failures" ) ) );
  sgsNode.insert( QStringLiteral( "realizations" ), sgsParams.nRealizations );
  sgsNode.insert( QStringLiteral( "seed" ), static_cast<qulonglong>( sgsParams.seed ) );
  sgsNode.insert( QStringLiteral( "sample_mean" ),
                  sgsRun.diagnostics.value( QStringLiteral( "sample_mean" ) ) );
  sgsNode.insert( QStringLiteral( "sample_std" ),
                  sgsRun.diagnostics.value( QStringLiteral( "sample_std" ) ) );
  if ( !job->barrierStats.isEmpty() )
    sgsNode.insert( QStringLiteral( "barrier" ), job->barrierStats );
  // 随机模拟成果是实现集合的均值/标准差，不是最优估值：不做 LOO，也不冒充。
  cvNode.insert( QStringLiteral( "status" ), QStringLiteral( "not_computed" ) );
  cvNode.insert( QStringLiteral( "reason" ), QStringLiteral( "stochastic_simulation_use_realization_spread" ) );
  return true;
}

// QC 落盘段：组装 paleo_geostat_qc_v1 并写盘。
bool writeGeostatQc( const GeostatRunContext &ctx, const std::vector<paleo::geostat::Sample> &samples,
                     const QVariantList &supportingWells, const QVariantList &skippedWells,
                     const QVariantMap &qcParameters, const GeostatQcParts &parts )
{
  ConstraintWorkflow::GeostatJob *job = ctx.job;
  const paleo::geostat::GridSpec &grid = ctx.grid;
  const paleo::geostat::VariogramModel &model = ctx.model;
  const bool autoFit = parts.autoFit;
  const double fitR2 = parts.fitR2;
  const double fitRmse = parts.fitRmse;
  const QVariantMap &modelProvenance = parts.modelProvenance;
  const QVariantList &ignoredInputs = parts.ignoredInputs;
  const QVariantMap &searchNode = parts.searchNode;
  const QVariantMap &counts = parts.counts;
  const QVariantMap &cvNode = parts.cvNode;
  const QVariantMap &cokrigingNode = parts.cokrigingNode;
  const QVariantMap &sgsNode = parts.sgsNode;
  QVariantMap qc;
  qc.insert( QStringLiteral( "schema" ), QStringLiteral( "paleo_geostat_qc_v1" ) );
  qc.insert( QStringLiteral( "method" ), job->method );
  qc.insert( QStringLiteral( "method_actual" ), job->method );
  // P3：SGS 的硬屏障 consumed 以引擎实际落格回执为准（物化段对账后写入
  // job->constraintsConsumed）；kriging/cokriging/降级 IDW 保持空列表。
  qc.insert( QStringLiteral( "constraints_consumed" ), job->constraintsConsumed );
  qc.insert( QStringLiteral( "constraints_unused" ), job->constraintsUnused );
  qc.insert( QStringLiteral( "samples" ), static_cast<int>( samples.size() ) );
  qc.insert("supporting_wells", supportingWells); qc.insert("skipped_wells", skippedWells);
  qc.insert( QStringLiteral( "auto_fit" ), autoFit );
  qc.insert( QStringLiteral( "model" ), variogramExtra( model, fitR2, fitRmse ) );
  QVariantMap gridNode;
  gridNode.insert( QStringLiteral( "cols" ), grid.cols );
  gridNode.insert( QStringLiteral( "rows" ), grid.rows );
  gridNode.insert( QStringLiteral( "cell_size" ), job->cellSize );
  qc.insert( QStringLiteral( "grid" ), gridNode );
  qc.insert( QStringLiteral( "counts" ), counts );
  if ( !sgsNode.isEmpty() )
    qc.insert( QStringLiteral( "sgs" ), sgsNode );
  qc.insert( QStringLiteral( "model_provenance" ), modelProvenance );
  qc.insert( QStringLiteral( "ignored_inputs" ), ignoredInputs );
  qc.insert( QStringLiteral( "search" ), searchNode );
  qc.insert( QStringLiteral( "cross_validation" ), cvNode );
  if ( !cokrigingNode.isEmpty() )
    qc.insert( QStringLiteral( "cokriging" ), cokrigingNode );
  qc.insert( QStringLiteral( "parameters" ), qcParameters );
  if ( !writeJsonFile( job->qcPath, qc ) )
  {
    job->error = ConstraintWorkflow::tr( "QC 写盘失败" );
    return false;
  }
  return true;
}

// 暂存段：计算成果拷入暂存位并落 SHA（失败不回收临时目录——与原路径一致，
// 成果可能已部分拷出，回收交给上层清理）。
bool stageGeostatOutputs( ConstraintWorkflow::GeostatJob *job,
                          const std::function<bool()> &cancelled )
{
  if (job->staging.isValid()) {
    if (cancelled && cancelled()) {
      job->error = ConstraintWorkflow::tr("已取消");
      return false;
    }
    const QString output = job->staging.absolutePath;
    const QString qc = fileStem(output) + ".qc.json";
    const QString support = job->supportPath.isEmpty()
                                ? QString()
                                : fileStem(output) + ".support.tif";
    if (!QFile::copy(job->outputPath, output) ||
        !QFile::copy(job->qcPath, qc) ||
        (!support.isEmpty() && !QFile::copy(job->supportPath, support))) {
      job->error = ConstraintWorkflow::tr("无法暂存计算成果");
      return false;
    }
    job->fingerprint =
        DerivedFileFingerprint::read(output, cancelled, &job->error);
    job->stagedQcSha = DataCatalog::sha256FileHex(qc, &job->error, cancelled);
    if (!support.isEmpty())
      job->stagedSupportSha =
          DataCatalog::sha256FileHex(support, &job->error, cancelled);
    if (job->fingerprint.sha256.isEmpty() || job->stagedQcSha.isEmpty() ||
        (!support.isEmpty() && job->stagedSupportSha.isEmpty()))
      return false;
  }
  return true;
}

} // namespace paleo::geostat_job_detail

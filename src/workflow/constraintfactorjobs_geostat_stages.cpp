// 层：功能
// PR-2.4：自 constraintfactorjobs_geostat.cpp 析出——采样 / 降级 IDW / 网格 /
// 变差函数 / QC 输入面 / kriging 段。函数体逐字搬迁。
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

paleo::geostat::VariogramModelType variogramTypeFor( const QString &name )
{
  if ( name == QLatin1String( "exponential" ) )
    return paleo::geostat::VariogramModelType::Exponential;
  if ( name == QLatin1String( "gaussian" ) )
    return paleo::geostat::VariogramModelType::Gaussian;
  return paleo::geostat::VariogramModelType::Spherical;
}

QString variogramTypeName( paleo::geostat::VariogramModelType type )
{
  switch ( type )
  {
    case paleo::geostat::VariogramModelType::Spherical:
      return QStringLiteral( "spherical" );
    case paleo::geostat::VariogramModelType::Exponential:
      return QStringLiteral( "exponential" );
    case paleo::geostat::VariogramModelType::Gaussian:
      return QStringLiteral( "gaussian" );
  }
  return QStringLiteral( "spherical" );
}

QVariantMap variogramExtra( const paleo::geostat::VariogramModel &model, double fitR2, double fitRmse )
{
  QVariantMap map;
  map.insert( QStringLiteral( "model_type" ), variogramTypeName( model.type ) );
  map.insert( QStringLiteral( "nugget" ), model.nugget );
  map.insert( QStringLiteral( "sill" ), model.sill );
  map.insert( QStringLiteral( "range" ), model.range );
  map.insert( QStringLiteral( "anisotropy_ratio" ), model.anisotropyRatio );
  map.insert( QStringLiteral( "azimuth" ), model.azimuthDeg );
  map.insert( QStringLiteral( "fit_r2" ), fitR2 );
  map.insert( QStringLiteral( "fit_rmse" ), fitRmse );
  return map;
}


// 原子整写 + 校验 write()==size：旧实现无视 write() 结果恒返回 true，磁盘满时
// 半截 qc.json 会随临时目录一起发布。
bool writeJsonFile( const QString &path, const QVariantMap &payload )
{
  return paleo::writeJsonAtomic( path, QJsonDocument( QJsonObject::fromVariantMap( payload ) ),
                                 nullptr, QJsonDocument::Compact );
}

// ---- #554：computeGeostatJobWithService 按段拆分 ----
// 段序：采样 →（样本不足早退降级 IDW）→ 网格 → 变差函数 → QC 输入面 →
// 方法执行（kriging/cokriging/sgs 三选一）→ QC 落盘 → 暂存。各段可独立
// 调用；除「采样」（临时目录尚未建立）与「暂存」（成果已拷出，原路径失败
// 即不回收临时目录）外，段失败统一由编排层 cleanupTemp()——与原内联路径
// 的清理时机一一对应。函数体自原函数逐字搬迁，tr 显式限定
// ConstraintWorkflow::tr（与原静态成员内裸 tr 同一翻译上下文）。

// 建模段共享上下文：网格/变差函数/网格变换/进度控制/邻域参数（字段与原
// 局部变量同名）。P3：barrier 非空时 sgs 走分量隔断路径（物化段产出）。

bool sampleGeostatWells( ConstraintWorkflow::GeostatJob *job,
                         const std::function<bool()> &cancelled,
                         std::vector<paleo::geostat::Sample> &samples, QVariantList &supportingWells,
                         QVariantList &skippedWells, QString &crsWkt )
{
  const auto r = paleo::qgis::sampleGeostatWellsFromUri(
      job->wellUri, job->wellCrsFallbackWkt, job->field, job->horizon,
      job->params.value( QStringLiteral( "well_input_version_ids" ) ), cancelled, &samples, &supportingWells, &skippedWells, &crsWkt );
  if ( !r ) job->error = r.message(); return static_cast<bool>( r );
}

// 降级段：样本不足阈值 → 约束 IDW，method_actual 如实标注（成功即任务完成，
// 编排层直接返回 true）。
bool runDegradedGeostatIdw( QgisProcessingService *proc, ConstraintWorkflow::GeostatJob *job,
                            const std::vector<paleo::geostat::Sample> &samples,
                            const QString &crsWkt, const QVariantList &supportingWells,
                            const QVariantList &skippedWells, const QVariantMap &qcParameters,
                            const std::function<bool()> &cancelled,
                            const std::function<void( double )> &progress )
{
  const auto idwResult = paleo::qgis::runDegradedGeostatIdwWithSamples(
      proc, samples, crsWkt, job->field, job->cellSize, job->outputPath,
      cancelled, progress );
  if ( !idwResult )
  {
    job->outputPath.clear();
    job->error = idwResult.message().isEmpty() ? ConstraintWorkflow::tr( "降级 IDW 未返回输出" ) : idwResult.message();
    return false;
  }
  job->degraded = true;
  QVariantMap qc;
  QVariantMap parameters = qcParameters;
  parameters.insert( QStringLiteral( "method_actual" ), QStringLiteral( "idw" ) );
  parameters.insert( QStringLiteral( "degraded_reason" ),
                     QStringLiteral( "samples %1 < %2" ).arg( samples.size() ).arg( kGeostatMinSamples ) );
  qc.insert( QStringLiteral( "schema" ), QStringLiteral( "paleo_geostat_qc_v1" ) );
  qc.insert( QStringLiteral( "method" ), job->method );
  qc.insert( QStringLiteral( "method_actual" ), QStringLiteral( "idw" ) );
  qc.insert( QStringLiteral( "cross_validation" ),
             QVariantMap{ { QStringLiteral( "status" ), QStringLiteral( "not_computed" ) },
                          { QStringLiteral( "reason" ), QStringLiteral( "degraded_to_idw_insufficient_samples" ) } } );
  // 降级 IDW 不传 CONSTRAINTS：约束同样一条未用——计划侧 consumed 的硬屏障
  // 也如实转 unused（降级引擎不读约束），不留「既不在 consumed 也不在 unused」
  // 的黑洞行（P3 回执完整性）。
  QVariantList degradedUnused = job->constraintsUnused;
  for ( const QString &planned : job->plannedBarrierIds )
    degradedUnused << QVariantMap{ { QStringLiteral( "id" ), planned },
                                   { QStringLiteral( "reason" ),
                                     QStringLiteral( "degraded_idw_does_not_read_constraints" ) } };
  job->constraintsUnused = degradedUnused; // 发布段 extra 与 QC 同源
  qc.insert( QStringLiteral( "constraints_consumed" ), QVariantList() );
  qc.insert( QStringLiteral( "constraints_unused" ), job->constraintsUnused );
  qc.insert( QStringLiteral( "samples" ), static_cast<int>( samples.size() ) );
  qc.insert("supporting_wells", supportingWells); qc.insert("skipped_wells", skippedWells);
  qc.insert( QStringLiteral( "parameters" ), parameters );
  if ( !writeJsonFile( job->qcPath, qc ) )
  {
    job->error = ConstraintWorkflow::tr( "QC 写盘失败" );
    return false;
  }
  job->ok = true;
  return true;
}


GeostatSampleGrid buildGeostatGrid( const std::vector<paleo::geostat::Sample> &samples, double cellSize,
                                    const QString &crsWkt )
{
  double minX = std::numeric_limits<double>::max();
  double minY = std::numeric_limits<double>::max();
  double maxX = std::numeric_limits<double>::lowest();
  double maxY = std::numeric_limits<double>::lowest();
  for ( const paleo::geostat::Sample &sample : samples )
  {
    minX = std::min( minX, sample.x );
    minY = std::min( minY, sample.y );
    maxX = std::max( maxX, sample.x );
    maxY = std::max( maxY, sample.y );
  }
  const double margin = 2.0 * cellSize;
  GeostatSampleGrid run;
  run.spanX = std::max( maxX - minX, cellSize );
  run.spanY = std::max( maxY - minY, cellSize );
  run.spec.pixelWidth = cellSize;
  run.spec.pixelHeight = -cellSize;
  // PW-128 同族防线：极小 cellSize 使 ceil 结果超出 int 表示域时，
  // static_cast<int> 是 UB，且溢出后的负积会绕过调用方 4M 预算闸——
  // 先在 double 域夹紧（1e5/边，平方 1e10 远超 4M 闸），让预算闸按
  // 真实超限如实拒绝。
  run.spec.cols = static_cast<int>( qBound( 1.0, std::ceil( ( run.spanX + 2 * margin ) / cellSize ), 1.0e5 ) );
  run.spec.rows = static_cast<int>( qBound( 1.0, std::ceil( ( run.spanY + 2 * margin ) / cellSize ), 1.0e5 ) );
  run.spec.originX = ( minX + maxX ) / 2.0 - run.spec.cols * cellSize / 2.0;
  run.spec.originY = ( minY + maxY ) / 2.0 + run.spec.rows * cellSize / 2.0;
  run.spec.crs = crsWkt.toStdString();
  return run;
}

// 变差函数段：显式参数或自动拟合（可选方向各向异性）+ 模型有效性校验。
bool fitGeostatVariogram( ConstraintWorkflow::GeostatJob *job,
                          const std::vector<paleo::geostat::Sample> &samples, double spanX, double spanY,
                          paleo::geostat::VariogramModel *model, GeostatQcParts *parts )
{
  const QString modelName = job->params.value( QStringLiteral( "variogramModel" ), QStringLiteral( "spherical" ) ).toString();
  const paleo::geostat::VariogramModelType modelType = variogramTypeFor( modelName );
  const double explicitNugget = job->params.value( QStringLiteral( "nugget" ), 0.0 ).toDouble();
  const double explicitSill = job->params.value( QStringLiteral( "sill" ), 0.0 ).toDouble();
  const double explicitRange = job->params.value( QStringLiteral( "range" ), 0.0 ).toDouble();
  const double azimuthParam = job->params.value( QStringLiteral( "azimuth" ), -1.0 ).toDouble();
  const bool hasAzimuth = azimuthParam >= 0.0 && azimuthParam <= 360.0;

  model->type = modelType;
  double &fitR2 = parts->fitR2;
  double &fitRmse = parts->fitRmse;
  bool &autoFit = parts->autoFit;
  QVariantMap &modelProvenance = parts->modelProvenance;
  if ( explicitRange > 0 && explicitSill > 0 )
  {
    const double anisotropyRequested =
        job->params.value( QStringLiteral( "anisotropyRatio" ), 1.0 ).toDouble();
    model->nugget = std::max( 0.0, explicitNugget );
    model->sill = explicitSill;
    model->range = explicitRange;
    model->anisotropyRatio = std::max( 1.0, anisotropyRequested );
    if ( hasAzimuth )
      model->azimuthDeg = azimuthParam;
    autoFit = false;
    // P2 诚实面：负块金→0、比率<1→1 是静默钳制，留痕（同 rho_clamped 与
    // auto-fit anisotropy_ratio_clamped 口径）——仅发生钳制时插入，正常值无新键。
    if ( model->nugget != explicitNugget )
    {
      modelProvenance.insert( QStringLiteral( "nugget_clamped" ), true );
      modelProvenance.insert( QStringLiteral( "nugget_effective" ), model->nugget );
    }
    if ( model->anisotropyRatio != anisotropyRequested )
    {
      modelProvenance.insert( QStringLiteral( "anisotropy_clamped" ), true );
      modelProvenance.insert( QStringLiteral( "anisotropy_effective" ), model->anisotropyRatio );
    }
  }
  else
  {
    const double area = spanX * spanY;
    const int nLags = 12;
    // PW-036：滞后距按半对角线分 nLags 份，保证实验变差函数覆盖到半个工区；
    // 原「sqrt(area/n)」随样本加密而缩短，密集数据的变程被窗口截断。
    // 采样间距只作下限（不让滞后小于平均点距 / 网格单元）。
    const double halfDiag = 0.5 * std::hypot( spanX, spanY );
    const double spacing = std::max( job->cellSize, std::sqrt( area / samples.size() ) );
    const double lag = std::max( spacing, halfDiag / nLags );
    modelProvenance.insert( QStringLiteral( "variogram_lag" ), lag );
    modelProvenance.insert( QStringLiteral( "variogram_nlags" ), nLags );
    if ( hasAzimuth )
    {
      paleo::geostat::VariogramDirection along;
      along.omnidirectional = false;
      along.azimuthDeg = azimuthParam;
      along.toleranceDeg = 22.5;
      paleo::geostat::VariogramDirection across = along;
      across.azimuthDeg = std::fmod( azimuthParam + 90.0, 360.0 );
      const paleo::geostat::VariogramFit fitAlong =
          paleo::geostat::fitVariogram( paleo::geostat::experimentalVariogram( samples, lag, nLags, along ), modelType );
      const paleo::geostat::VariogramFit fitAcross =
          paleo::geostat::fitVariogram( paleo::geostat::experimentalVariogram( samples, lag, nLags, across ), modelType );
      if ( fitAlong.status != paleo::geostat::Status::Ok || fitAcross.status != paleo::geostat::Status::Ok )
      {
        job->error = ConstraintWorkflow::tr( "方向变差函数拟合失败：%1 / %2" )
                         .arg( QString::fromStdString( fitAlong.message ), QString::fromStdString( fitAcross.message ) );
        return false;
      }
      const double rawRatio = fitAcross.model.range > 0 ? fitAlong.model.range / fitAcross.model.range : 1.0;
      // PW-037：横向变程更大（rawRatio<1）时不夹成各向同性——主轴转 90°，
      // 比值取倒数，块金/基台取主轴（横向）拟合；如实记录换轴。
      const bool swapAxes = rawRatio > 0.0 && rawRatio < 1.0;
      const paleo::geostat::VariogramFit &major = swapAxes ? fitAcross : fitAlong;
      *model = major.model;
      model->azimuthDeg = swapAxes ? std::fmod( azimuthParam + 90.0, 360.0 ) : azimuthParam;
      model->anisotropyRatio = std::clamp( swapAxes ? 1.0 / rawRatio : rawRatio, 1.0, 8.0 );
      fitR2 = major.r2;
      fitRmse = major.rmse;
      modelProvenance.insert( QStringLiteral( "anisotropy_axis_swapped" ), swapAxes );
      modelProvenance.insert( QStringLiteral( "azimuth_effective" ), model->azimuthDeg );
      // 块金/基台取主轴拟合；另一向只贡献变程比。两向都如实记录。
      modelProvenance.insert( QStringLiteral( "across_range" ), fitAcross.model.range );
      modelProvenance.insert( QStringLiteral( "across_fit_r2" ), fitAcross.r2 );
      modelProvenance.insert( QStringLiteral( "across_fit_rmse" ), fitAcross.rmse );
      modelProvenance.insert( QStringLiteral( "anisotropy_ratio_raw" ), rawRatio );
      modelProvenance.insert( QStringLiteral( "anisotropy_ratio_clamped" ),
                              ( swapAxes ? 1.0 / rawRatio : rawRatio ) != model->anisotropyRatio );
    }
    else
    {
      const paleo::geostat::VariogramFit fit =
          paleo::geostat::fitVariogram( paleo::geostat::experimentalVariogram( samples, lag, nLags ), modelType );
      if ( fit.status != paleo::geostat::Status::Ok )
      {
        job->error = ConstraintWorkflow::tr( "变差函数拟合失败：%1" ).arg( QString::fromStdString( fit.message ) );
        return false;
      }
      *model = fit.model;
      fitR2 = fit.r2;
      fitRmse = fit.rmse;
    }
  }
  if ( !( model->range > 0 ) || model->nugget < 0 || model->sill < 0 )
  {
    job->error = ConstraintWorkflow::tr( "变差函数模型参数无效" );
    return false;
  }
  if ( model->nugget + model->sill <= 0 )
  {
    // 恒定场：零基台 → 克氏方程组全零无解。如实拒绝，不产空栅格。
    job->error = ConstraintWorkflow::tr( "字段 %1 在井点上是常量（零基台），克里金无空间结构可解" ).arg( job->field );
    return false;
  }
  return true;
}

// QC 输入面段：给了但引擎没读/被覆盖的参数逐条留因 + 检索邻域节点。
void collectGeostatQcInputs( const ConstraintWorkflow::GeostatJob *job,
                             const paleo::geostat::VariogramModel &model, const GeostatRunContext &ctx,
                             GeostatQcParts *parts )
{
  const double explicitSill = job->params.value( QStringLiteral( "sill" ), 0.0 ).toDouble();
  const double explicitRange = job->params.value( QStringLiteral( "range" ), 0.0 ).toDouble();
  const double azimuthParam = job->params.value( QStringLiteral( "azimuth" ), -1.0 ).toDouble();
  const bool hasAzimuth = azimuthParam >= 0.0 && azimuthParam <= 360.0;
  const bool autoFit = parts->autoFit;
  const int maxPoints = ctx.maxPoints;
  const double searchRadius = ctx.searchRadius;
  const int minPoints = ctx.minPoints;
  QVariantList &ignoredInputs = parts->ignoredInputs;
  QVariantMap &modelProvenance = parts->modelProvenance;
  const auto ignore = [&]( const QString &key, const QString &reason ) {
    if ( job->params.contains( key ) )
      ignoredInputs << QVariantMap{ { QStringLiteral( "key" ), key }, { QStringLiteral( "reason" ), reason } };
  };
  for ( const QString &key : { QStringLiteral( "power" ), QStringLiteral( "coverage" ), QStringLiteral( "wellClusterLocality" ),
                               QStringLiteral( "anisotropyAngle" ), QStringLiteral( "krigingMaxPoints" ) } )
    ignore( key, QStringLiteral( "not_read_by_geostat_engine" ) );
  if ( autoFit )
  {
    const bool partial = ( explicitRange > 0 ) != ( explicitSill > 0 );
    const QString why = partial ? QStringLiteral( "explicit_model_requires_range_and_sill" )
                                : QStringLiteral( "auto_fit_estimates_model" );
    ignore( QStringLiteral( "nugget" ), why );
    ignore( QStringLiteral( "sill" ), why );
    ignore( QStringLiteral( "range" ), why );
    ignore( QStringLiteral( "anisotropyRatio" ), hasAzimuth ? QStringLiteral( "directional_auto_fit_derives_ratio" )
                                                            : QStringLiteral( "omnidirectional_auto_fit" ) );
  }
  else if ( !hasAzimuth && model.anisotropyRatio > 1.0 )
  {
    modelProvenance.insert( QStringLiteral( "azimuth_defaulted" ), model.azimuthDeg );
  }
  if ( job->params.contains( QStringLiteral( "azimuth" ) ) && !hasAzimuth )
    ignore( QStringLiteral( "azimuth" ), QStringLiteral( "outside_0_360" ) );
  if ( job->method != QLatin1String( "cokriging" ) )
    for ( const QString &key : { QStringLiteral( "covariateLayerId" ), QStringLiteral( "crossCorrelation" ),
                                 QStringLiteral( "cross_correlation" ), QStringLiteral( "covariateMaxSamples" ) } )
      ignore( key, QStringLiteral( "method_has_no_covariate" ) );
  if ( job->method != QLatin1String( "sgs" ) )
    for ( const QString &key : { QStringLiteral( "realizations" ), QStringLiteral( "seed" ), QStringLiteral( "persistRealizations" ) } )
      ignore( key, QStringLiteral( "deterministic_method" ) );
  if ( job->method != QLatin1String( "kriging" ) )
    ignore( QStringLiteral( "minPoints" ), QStringLiteral( "method_neighbourhood_has_no_min_points" ) );
  else if ( !( searchRadius > 0 ) )
    ignore( QStringLiteral( "minPoints" ), QStringLiteral( "used_only_with_search_radius" ) );
  modelProvenance.insert( QStringLiteral( "variogram_source" ),
                          !autoFit ? QStringLiteral( "explicit" )
                                   : hasAzimuth ? QStringLiteral( "auto_fit_directional" )
                                                : QStringLiteral( "auto_fit_omnidirectional" ) );
  QVariantMap &searchNode = parts->searchNode;
  searchNode.insert( QStringLiteral( "max_points_requested" ), maxPoints );
  // 各内核口径：克里金/协克里金 ≤0 = 全部样本；SGS 一律钳到 [1,64]。0 表示「全部」。
  searchNode.insert( QStringLiteral( "max_points_effective" ),
                     job->method == QLatin1String( "sgs" ) || maxPoints > 0 ? std::clamp( maxPoints, 1, 64 ) : 0 );
  searchNode.insert( QStringLiteral( "search_radius" ), searchRadius );
  if ( job->method == QLatin1String( "kriging" ) && searchRadius > 0 )
    searchNode.insert( QStringLiteral( "min_points" ), minPoints );
}

// 方法执行段（kriging）：普通克里金 + 方差栅格 + LOO 交叉验证。
bool runGeostatKriging( const GeostatRunContext &ctx, const std::vector<paleo::geostat::Sample> &samples,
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
  const int minPoints = ctx.minPoints;
  QVariantMap &counts = parts->counts;
  QVariantMap &cvNode = parts->cvNode;
  const std::function<bool()> &cancelled = control.cancelled;
  paleo::geostat::KrigingParams krigingParams;
  krigingParams.maxPoints = maxPoints;
  krigingParams.searchRadius = searchRadius;
  if ( searchRadius > 0 )
    krigingParams.minPoints = minPoints;
  // algo-atom P2：ordinary_kriging 经 NativeCppAdapter
  job->supportPath = QDir( tempDir ).filePath( QStringLiteral( "variance.tif" ) );
  paleo::OrdinaryKrigingInputs okIn;
  okIn.samples = samples;
  okIn.grid = grid;
  okIn.model = model;
  okIn.params = krigingParams;
  okIn.control = control;
  okIn.estimatePath = job->outputPath;
  okIn.variancePath = job->supportPath;
  for ( int i = 0; i < 6; ++i )
    okIn.geoTransform[static_cast<std::size_t>( i )] = geoTransform[i];
  okIn.crs = paleo::qgis::rasterCrsFromWkt( crsWkt );
  okIn.canonicalCrsWkt = DataCatalog::localGridCrsWkt();
  paleo::NativeCppAdapter native;
  QString nativeErr;
  const AlgorithmRunResult okRun = native.runOrdinaryKriging( okIn, &nativeErr );
  if ( !okRun.ok )
  {
    job->error = nativeErr.isEmpty() ? ConstraintWorkflow::tr( "克里金失败" ) : nativeErr;
    return false;
  }
  counts.insert( QStringLiteral( "finite" ), okRun.diagnostics.value( QStringLiteral( "finite_cells" ) ) );
  counts.insert( QStringLiteral( "nodata" ), okRun.diagnostics.value( QStringLiteral( "nodata_cells" ) ) );
  counts.insert( QStringLiteral( "solver_failures" ),
                 okRun.diagnostics.value( QStringLiteral( "solver_failures" ) ) );
  bool cvCancelled = false;
  cvNode = leaveOneOut(
      samples, QStringLiteral( "ordinary_kriging" ),
      [&]( double x, double y, const std::vector<paleo::geostat::Sample> &rest ) {
        const paleo::geostat::KrigingPointResult point = paleo::geostat::ordinaryKrigingAt( x, y, rest, model, krigingParams );
        return CvPrediction{ point.ok, point.estimate, point.variance };
      },
      cancelled, &cvCancelled );
  if ( cvCancelled )
  {
    job->error = ConstraintWorkflow::tr( "已取消" );
    return false;
  }
  return true;
}

} // namespace paleo::geostat_job_detail

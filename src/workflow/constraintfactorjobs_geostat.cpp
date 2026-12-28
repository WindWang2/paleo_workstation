// 层：功能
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
using namespace paleo::geostat_job_detail;

bool ConstraintWorkflow::prepareGeostatJob( const QString &horizon, const QString &factorId,
                                            const QString &method, const QVariantMap &inputParams,
                                            GeostatJob *job, QString *error )
{
  QVariantMap params = inputParams;
  if ( !job )
  {
    paleo::workflow_detail::setError( error, tr( "缺少地质统计任务" ) );
    return false;
  }
  // P3/W1：地统准备入口统一解析稳定分析单元（直接调用方/测试同样过闸）；
  // 正式成图使用完整地震层段。成果键=layerToken、
  // 约束/井点键=父单元上界面；调用方自带的同名键被冻结结果覆盖。
  paleo::constraint_identity::FrozenAnalysisIdentity identity;
  if ( !paleo::constraint_identity::resolveAnalysisIdentity(
           projectDir(), horizon, params,
           identity, error ) )
    return false;
  identity.enrichParams( params );
  // P3/W3：调用方携带的父版本必须是真实存在的 catalog 版本（伪造 id 数值前拒绝）。
  if ( !paleo::constraint_identity::callerParentVersionsExist(
           catalog(), params.value( QStringLiteral( "parentVersionIds" ) ).toStringList(), error ) )
    return false;
  if ( method != QLatin1String( "kriging" ) && method != QLatin1String( "sgs" ) &&
       method != QLatin1String( "cokriging" ) )
  {
    paleo::workflow_detail::setError( error, tr( "未知地质统计方法：%1" ).arg( method ) );
    return false;
  }
  if (!prepareFactorInputs(factorConstraintHorizonKey(horizon, params), factorId, params, error))
    return false;
  *job = GeostatJob();
  job->generation = ++m_publishGeneration;
  // P3/W2：job.horizon 承载分析成果键（factor.<key>.<fid>）；约束/井点查找
  // 一律走 params["constraintHorizon"]（factorConstraintHorizonKey）。
  job->projectDir = m_projectDir;
  job->horizon = identity.analysisLayerKey;
  job->factorId = factorId;
  job->method = method;
  job->params = params;
  if ( ConstraintStore *store = constraintStore() )
  {
    paleo::singlefactor::ConstraintMethodContext useContext;
    useContext.methodId = method;
    useContext.horizon = factorConstraintHorizonKey( horizon, params );
    const paleo::singlefactor::ConstraintUsePlan plan =
        paleo::singlefactor::planConstraintUse( store->load( factorConstraintHorizonKey( horizon, params ) ), useContext );
    job->constraintsUnused = plan.summary.value( QStringLiteral( "unused" ) ).toList();
    job->constraintCapability = plan.capabilityNote;
    // P3：SGS 冻结计划判定消费的硬屏障部件几何（store CRS 值对象——主线程
    // 物化一次，compute 不再向 live store 取几何；kriging/cokriging 计划侧
    // 仍逐条 unused，不冻结任何线）。
    if ( method == QLatin1String( "sgs" ) )
    {
      for ( int i = 0; i < plan.decisions.size() && i < plan.partPolylines.size(); ++i )
      {
        const paleo::singlefactor::ConstraintUseDecision &decision = plan.decisions.at( i );
        if ( !decision.consumed || decision.role != QLatin1String( "hard_barrier" ) )
          continue;
        const QVector<QPointF> &part = plan.partPolylines.at( i );
        if ( part.isEmpty() )
          continue;
        paleo::singlefactor::ConstraintLine line;
        line.stableId = decision.id.toStdString();
        line.semantic = paleo::singlefactor::Semantic::HardBarrier;
        line.enabled = true;
        for ( const QPointF &point : part )
          line.points.push_back( paleo::singlefactor::Point2{ point.x(), point.y() } );
        if ( line.points.size() < 2 )
          continue; // 计划已过滤短/零长部件；防御保持（不静默进核）
        job->barrierLines.push_back( line );
        job->plannedBarrierIds << decision.id;
      }
      if ( !job->barrierLines.empty() )
      {
        // 部件几何的坐标系：约束 store GPKG 的约定 SRS（本地工程网格）。
        // compute 时变换到井/计算域后再栅格化——CRS 缺失即明确失败，不猜。
        job->barrierCrsWkt = paleo::qgis::readVectorLayerCrsWkt(
            store->gpkgPath() + QStringLiteral( "|layername=constraints" ),
            QStringLiteral( "constraints" ) );
        if ( job->barrierCrsWkt.isEmpty() )
        {
          paleo::workflow_detail::setError( error, tr( "约束库缺少坐标系：无法把硬屏障变换到计算域栅格化" ) );
          return false;
        }
        job->parentPaths << store->gpkgPath();
      }
    }
  }

  QgisProcessingService *proc = m_proc.data();
  QgisLayerService *layers = m_layers.data();
  if ( !proc || !layers )
  {
    paleo::workflow_detail::setError( error, tr( "constraint workflow is not bound to services" ) );
    return false;
  }
  bool known = false;
  const SingleFactorDefinition def = SingleFactorRegistry::byId( factorId, &known );
  if ( !known )
  {
    paleo::workflow_detail::setError( error, tr( "未知单因素 id：%1" ).arg( factorId ) );
    return false;
  }
  job->field = params.value( QStringLiteral( "field" ), def.defaultParams.value( QStringLiteral( "field" ) ) ).toString();
  job->cellSize = params.value( QStringLiteral( "cellSize" ), def.defaultParams.value( QStringLiteral( "cellSize" ), 1.0 ) )
                      .toDouble();
  if ( job->field.isEmpty() )
  {
    paleo::workflow_detail::setError( error, tr( "插值字段为空" ) );
    return false;
  }
  if ( !( job->cellSize > 0.0 ) )
  {
    paleo::workflow_detail::setError( error, tr( "像元大小必须是正数" ) );
    return false;
  }
  const QString overridePoints = params.value( QStringLiteral( "pointsLayerId" ) ).toString();
  const QString pointsId = overridePoints.isEmpty()
                               ? wellsLayerIdFor( layers, factorConstraintHorizonKey( horizon, params ) )
                               : overridePoints;
  if ( pointsId.isEmpty() )
  {
    paleo::workflow_detail::setError(
        error, tr( "层位 %1 没有井点图层" ).arg( factorConstraintHorizonKey( horizon, params ) ) );
    return false;
  }
  QVector<LayerDeclaration> declared;
  QString manifestErr;
  if ( !layers->tryDeclared( &declared, &manifestErr ) )
  {
    paleo::workflow_detail::setError( error, manifestErr.isEmpty() ? tr( "无法读取图层清单" ) : manifestErr );
    return false;
  }
  for ( const LayerDeclaration &d : declared )
  {
    if ( d.layerId == pointsId )
    {
      job->wellUri = d.source;
      break;
    }
  }
  if ( job->wellUri.isEmpty() )
  {
    paleo::workflow_detail::setError( error, tr( "井点图层 %1 没有数据源" ).arg( pointsId ) );
    return false;
  }
  job->wellCrsFallbackWkt = paleo::qgis::layerOrInstantiatedCrsWkt( layers, pointsId );
  job->parentPaths << job->wellUri.section( QLatin1Char( '|' ), 0, 0 );
  job->params.insert("well_input_version_ids", DerivedAssetRegistrar(m_catalog, m_projectDir).parentVersionIdsFor(job->parentPaths));
  if ( method == QLatin1String( "cokriging" ) )
  {
    const QString covariateLayerId = params.value( QStringLiteral( "covariateLayerId" ) ).toString();
    if ( covariateLayerId.trimmed().isEmpty() )
    {
      paleo::workflow_detail::setError( error, tr( "协克里金方法需要有效的次级协变量图层 (covariateLayerId)" ) );
      return false;
    }
    QString covPath;
    if ( !paleo::qgis::resolveCovariateRasterPath( layers, covariateLayerId, &covPath ) )
    {
      paleo::workflow_detail::setError( error, tr( "协克里金方法需要有效的次级协变量图层 (covariateLayerId)" ) );
      return false;
    }
    job->parentPaths << covPath;
  }
  QString stageError;
  auto registrar =
      paleo::workflow_detail::derivedRegistrarOf(this, &stageError);
  if (m_factorTasks && registrar.isBound()) {
    bool known = false;
    const auto definition = SingleFactorRegistry::byId(factorId, &known);
    job->staging = registrar.stage(
        "single_factor_raster", tr("%1·%2").arg(definition.title, identity.analysisLayerKey),
        QStringLiteral("FACTOR_%1_%2.tif").arg(factorId, identity.analysisLayerKey), &stageError);
    if (!job->staging.isValid()) {
      paleo::workflow_detail::setError(error, stageError);
      return false;
    }
  }
  job->prepared = true;
  return true;
}

bool ConstraintWorkflow::computeGeostatJob(
    GeostatJob *job, const std::function<bool()> &cancelled,
    const std::function<void(double)> &progress) {
  return computeGeostatJobWithService(m_proc.data(), job, cancelled, progress);
}

bool ConstraintWorkflow::computeGeostatJobWithService(
    QgisProcessingService *proc, GeostatJob *job,
    const std::function<bool()> &cancelled,
    const std::function<void(double)> &progress) {
  if ( !job || !job->prepared )
  {
    if ( job )
      job->error = tr( "地质统计任务尚未准备" );
    return false;
  }
  if ( !proc )
  {
    job->error = tr( "constraint workflow is not bound to services" );
    return false;
  }
  if ( cancelled && cancelled() )
  {
    job->error = tr( "已取消" );
    return false;
  }

  // ---- 采样：井点图层 → 有效样本 + 参证/跳过清单 + CRS ----
  std::vector<paleo::geostat::Sample> samples;
  QVariantList supportingWells, skippedWells;
  QString sampleCrsWkt;
  if ( !sampleGeostatWells( job, cancelled, samples, supportingWells, skippedWells, sampleCrsWkt ) )
    return false;

  job->scratch = paleo::managedpath::temporaryDirectory(job->projectDir, QStringLiteral("paleo-gs"));
  const QString tempDir = job->scratch ? job->scratch->path() : QString();
  if (!job->scratch)
  {
    job->error = tr( "无法创建临时计算目录" );
    return false;
  }
  const auto cleanupTemp = [tempDir]() { QDir( tempDir ).removeRecursively(); };
  job->outputPath = QDir( tempDir ).filePath( QStringLiteral( "factor.tif" ) );
  job->qcPath = QDir( tempDir ).filePath( QStringLiteral( "qc.json" ) );

  QVariantMap qcParameters = job->params;
  qcParameters.insert( QStringLiteral( "field" ), job->field );
  qcParameters.insert( QStringLiteral( "cell_size" ), job->cellSize );

  // ---- 降级：样本不足阈值 → 约束 IDW，method_actual 如实标注 ----
  if ( static_cast<int>( samples.size() ) < kGeostatMinSamples )
  {
    if ( !runDegradedGeostatIdw( proc, job, samples, sampleCrsWkt, supportingWells, skippedWells,
                                 qcParameters, cancelled, progress ) )
    {
      cleanupTemp();
      return false;
    }
    // 与正常路径等价：降级成果也要暂存进 staging。异步栈下 prepareGeostatJob
    // 已把 staging 置有效，publishGeostatJob 的拷贝以 !staging.isValid() 为条件
    // ——漏了这次暂存，staging 里什么都没有，发布必然失败且报「缺少参数指纹
    // 输入」之类误导性错误（#184）。
    if ( !stageGeostatOutputs( job, cancelled ) )
      return false;
    return true;
  }

  // ---- 网格：样本包围盒 + 2 像元边距（超工作流预算即拒） ----
  const GeostatSampleGrid gridRun = buildGeostatGrid( samples, job->cellSize, sampleCrsWkt );
  const paleo::geostat::GridSpec &grid = gridRun.spec;
  if ( static_cast<qint64>( grid.rows ) * grid.cols > kGeostatMaxWorkflowCells )
  {
    cleanupTemp();
    job->error = tr( "地质统计栅格 %1×%2 超过工作流预算 %3 格——像元过细或井域过大" )
                     .arg( grid.cols )
                     .arg( grid.rows )
                     .arg( static_cast<int>( kGeostatMaxWorkflowCells ) );
    return false;
  }

  // ---- P3：SGS 硬屏障物化（计划 consumed 部件 → 引擎落格 → 分量归属）----
  paleo::geostat::SgsBarrierInput barrierInput;
  bool barrierActive = false;
  if ( job->method == QLatin1String( "sgs" ) )
  {
    if ( !materializeSgsBarrier( job, samples, grid, sampleCrsWkt, cancelled, &barrierInput,
                                 &barrierActive ) )
    {
      cleanupTemp();
      return false;
    }
  }

  // ---- 变差函数：显式参数或自动拟合（可选方向各向异性） ----
  paleo::geostat::VariogramModel model;
  GeostatQcParts parts;
  if ( !fitGeostatVariogram( job, samples, gridRun.spanX, gridRun.spanY, &model, &parts ) )
  {
    cleanupTemp();
    return false;
  }

  // ---- P2：输入取用诚实面 + 检索邻域节点（建模上下文就绪后收集） ----
  GeostatRunContext ctx;
  ctx.job = job;
  ctx.tempDir = tempDir;
  ctx.grid = grid;
  ctx.model = model;
  ctx.geoTransform = { grid.originX, grid.pixelWidth, 0.0, grid.originY, 0.0, grid.pixelHeight };
  ctx.crsWkt = sampleCrsWkt;
  ctx.control.cancelled = cancelled;
  ctx.control.progress = progress;
  ctx.maxPoints = job->params.value( QStringLiteral( "maxPoints" ), 16 ).toInt();
  ctx.searchRadius = std::max( 0.0, job->params.value( QStringLiteral( "searchRadius" ), 0.0 ).toDouble() );
  ctx.minPoints = job->params.value( QStringLiteral( "minPoints" ), 4 ).toInt();
  ctx.barrier = barrierInput;
  ctx.barrierActive = barrierActive;
  collectGeostatQcInputs( job, model, ctx, &parts );

  // ---- 方法执行：kriging / cokriging / sgs 三选一 ----
  bool ran = false;
  if ( job->method == QLatin1String( "kriging" ) )
    ran = runGeostatKriging( ctx, samples, &parts );
  else if ( job->method == QLatin1String( "cokriging" ) )
    ran = runGeostatCokriging( ctx, samples, &parts, qcParameters );
  else
    ran = runGeostatSgs( ctx, samples, &parts );
  if ( !ran )
  {
    cleanupTemp();
    return false;
  }

  // ---- QC 落盘 ----
  if ( !writeGeostatQc( ctx, samples, supportingWells, skippedWells, qcParameters, parts ) )
  {
    cleanupTemp();
    return false;
  }

  // ---- 暂存：成果拷入暂存位并落 SHA（失败不回收临时目录，与原路径一致） ----
  if ( !stageGeostatOutputs( job, cancelled ) )
    return false;
  job->ok = true;
  return true;
}


bool ConstraintWorkflow::publishGeostatJob( GeostatJob &job, QString *error )
{
  const auto discardTemp = [&job]() {
    if ( job.outputPath.contains( QStringLiteral( "paleo-gs-" ) ) )
      QDir( QFileInfo( job.outputPath ).absolutePath() ).removeRecursively();
  };
  if ( !job.ok || job.outputPath.isEmpty() )
  {
    discardTemp();
    paleo::workflow_detail::setError( error, job.error.isEmpty() ? tr( "地质统计计算未返回输出路径" ) : job.error );
    return false;
  }
  if ( job.generation != m_publishGeneration )
  {
    discardTemp();
    paleo::workflow_detail::setError( error, tr( "发布代次已变，丢弃这次地质统计成果" ) );
    return false;
  }
  bool known = false;
  const SingleFactorDefinition def = SingleFactorRegistry::byId( job.factorId, &known );
  if ( !known )
  {
    discardTemp();
    paleo::workflow_detail::setError( error, tr( "未知单因素 id：%1" ).arg( job.factorId ) );
    return false;
  }
  QgisLayerService *layers = m_layers.data();
  if ( !layers )
  {
    discardTemp();
    paleo::workflow_detail::setError( error, tr( "constraint workflow is not bound to a layer service" ) );
    return false;
  }
  QString regErr;
  DerivedAssetRegistrar registrar = paleo::workflow_detail::derivedRegistrarOf( this, &regErr );
  if ( !registrar.isBound() )
  {
    discardTemp();
    paleo::workflow_detail::setError( error, regErr );
    return false;
  }
  const DerivedStaging st =
      job.staging.isValid()
          ? job.staging
          : registrar.stage(QStringLiteral("single_factor_raster"),
                            tr("%1·%2").arg(def.title, job.horizon),
                            QStringLiteral("FACTOR_%1_%2.tif")
                                .arg(job.factorId, job.horizon),
                            &regErr);
  if ( !st.isValid() )
  {
    discardTemp();
    paleo::workflow_detail::setError( error, regErr );
    return false;
  }
  const QString stagedSupport = job.supportPath.isEmpty() ? QString()
                                    : fileStem( st.absolutePath ) + QStringLiteral( ".support.tif" );
  const QString stagedQc = fileStem( st.absolutePath ) + QStringLiteral( ".qc.json" );
  auto discard = [&]() {
    removeIfPresent( st.absolutePath );
    removeIfPresent( stagedSupport );
    removeIfPresent( stagedQc );
    discardTemp();
  };
  if ( job.generation != m_publishGeneration )
  {
    discard();
    paleo::workflow_detail::setError( error, tr( "发布代次已变，丢弃这次地质统计成果" ) );
    return false;
  }
  if (!job.staging.isValid() && !QFile::copy(job.qcPath, stagedQc)) {
    discard();
    paleo::workflow_detail::setError( error, tr( "地质统计 QC 无法写入成果目录" ) );
    return false;
  }
  if (!job.staging.isValid() && !stagedSupport.isEmpty() &&
      !QFile::copy(job.supportPath, stagedSupport)) {
    discard();
    paleo::workflow_detail::setError( error, tr( "地质统计旁路文件无法写入成果目录" ) );
    return false;
  }
  QString jsonErr;
  const QVariantMap qc = readJsonObject( stagedQc, &jsonErr );
  QVariantMap hashParams = qc.value( QStringLiteral( "parameters" ) ).toMap();
  if ( hashParams.isEmpty() )
  {
    discard();
    paleo::workflow_detail::setError( error, jsonErr.isEmpty() ? tr( "地质统计成果缺少参数指纹输入" ) : jsonErr );
    return false;
  }
  QStringList parentIds = registrar.parentVersionIdsFor( job.parentPaths );
  parentIds.append( job.params.value( QStringLiteral( "parentVersionIds" ) ).toStringList() );
  parentIds.removeDuplicates();
  parentIds.sort();
  QVariantList parentList;
  for ( const QString &id : parentIds )
    parentList << id;
  hashParams.insert( QStringLiteral( "horizon" ), job.horizon );
  hashParams.insert( QStringLiteral( "factor_id" ), job.factorId );
  hashParams.insert( QStringLiteral( "parent_version_ids" ), parentList );
  const paleo::singlefactor::ParameterHash hash = paleo::singlefactor::parameterHash( hashParams );
  if ( !hash.ok )
  {
    discard();
    paleo::workflow_detail::setError( error, hash.error.isEmpty() ? tr( "参数指纹计算失败" ) : hash.error );
    return false;
  }
  QString shaErr;
  const QString qcSha = job.staging.isValid()
                            ? job.stagedQcSha
                            : DataCatalog::sha256FileHex(stagedQc, &shaErr);
  QString supportSha;
  if ( !stagedSupport.isEmpty() )
  {
    supportSha = job.staging.isValid()
                     ? job.stagedSupportSha
                     : DataCatalog::sha256FileHex(stagedSupport, &shaErr);
    if ( supportSha.isEmpty() )
    {
      discard();
      paleo::workflow_detail::setError( error, shaErr.isEmpty() ? tr( "旁路文件 sha256 计算失败" ) : shaErr );
      return false;
    }
  }
  if ( qcSha.isEmpty() )
  {
    discard();
    paleo::workflow_detail::setError( error, shaErr.isEmpty() ? tr( "QC sha256 计算失败" ) : shaErr );
    return false;
  }
  if ( job.generation != m_publishGeneration )
  {
    discard();
    paleo::workflow_detail::setError( error, tr( "发布代次已变，丢弃这次地质统计成果" ) );
    return false;
  }
  const QDir projectDir( registrar.projectDir() );
  const QVariantMap counts = qc.value( QStringLiteral( "counts" ) ).toMap();
  const QString methodActual = job.degraded ? QStringLiteral( "idw" ) : job.method;
  const QString algorithmId = job.degraded
                                  ? QStringLiteral( "paleo:paleo_constraint_idw" )
                                  : QStringLiteral( "paleo:geostat_%1" ).arg( job.method );
  QVariantMap extra;
  extra.insert( QStringLiteral( "mapping_product" ), true );
  extra.insert( QStringLiteral( "layer_id" ), QStringLiteral( "product." ) + st.versionId );
  extra.insert( QStringLiteral( "manifest_layer_id" ),
                QStringLiteral( "factor.%1.%2" ).arg( job.horizon, job.factorId ) );
  extra.insert( QStringLiteral( "layer_type" ), QStringLiteral( "raster" ) );
  extra.insert( QStringLiteral( "title" ), tr( "%1·%2" ).arg( def.title, job.horizon ) );
  extra.insert( QStringLiteral( "group" ), QStringLiteral( "04_SingleFactor" ) );
  extra.insert( QStringLiteral( "factor_id" ), job.factorId );
  extra.insert( QStringLiteral( "field" ), job.field );
  extra.insert( QStringLiteral( "cell_size" ), job.cellSize );
  extra.insert( QStringLiteral( "horizon" ), job.horizon );
  extra.insert( QStringLiteral( "kind" ), QStringLiteral( "single_factor_raster" ) );
  extra.insert( QStringLiteral( "value_source" ), QStringLiteral( "analysis" ) );
  extra.insert( QStringLiteral( "parameter_hash" ), hash.sha256 );
  extra.insert( QStringLiteral( "provenance_schema_version" ), 1 );
  extra.insert( QStringLiteral( "method" ), job.method );
  extra.insert( QStringLiteral( "method_actual" ), methodActual );
  extra.insert( QStringLiteral( "algorithm_id" ), algorithmId );
  extra.insert( QStringLiteral( "constraints_consumed" ), job.constraintsConsumed );
  extra.insert( QStringLiteral( "constraints_unused" ), job.constraintsUnused );
  if ( !job.constraintCapability.isEmpty() )
    extra.insert( QStringLiteral( "constraint_capability" ), job.constraintCapability );
  extra.insert( QStringLiteral( "samples" ), qc.value( QStringLiteral( "samples" ) ) );
  extra.insert("supporting_wells", qc.value("supporting_wells"));
  extra.insert("skipped_wells", qc.value("skipped_wells"));
  extra.insert("participation_scope", QStringLiteral("accepted_geostat_observations; neighbourhood_per_cell"));
  extra.insert( QStringLiteral( "variogram" ), qc.value( QStringLiteral( "model" ) ) );
  if ( qc.contains( QStringLiteral( "sgs" ) ) )
    extra.insert( QStringLiteral( "sgs" ), qc.value( QStringLiteral( "sgs" ) ) );
  // P2：结果血缘带上模型来源、被忽略输入、邻域、交叉验证与协克里金 ρ 来源。
  for ( const QString &key : { QStringLiteral( "model_provenance" ), QStringLiteral( "ignored_inputs" ),
                               QStringLiteral( "search" ), QStringLiteral( "cross_validation" ),
                               QStringLiteral( "cokriging" ) } )
    if ( qc.contains( key ) )
      extra.insert( key, qc.value( key ) );
  extra.insert( QStringLiteral( "finite_cells" ), counts.value( QStringLiteral( "finite" ) ) );
  extra.insert( QStringLiteral( "nodata_cells" ), counts.value( QStringLiteral( "nodata" ) ) );
  extra.insert( QStringLiteral( "solver_failures" ), counts.value( QStringLiteral( "solver_failures" ) ) );
  if ( qc.contains( QStringLiteral( "parameters" ) ) )
  {
    const QVariantMap qcP = qc.value( QStringLiteral( "parameters" ) ).toMap();
    if ( qcP.contains( QStringLiteral( "cross_correlation" ) ) )
      extra.insert( QStringLiteral( "cross_correlation" ), qcP.value( QStringLiteral( "cross_correlation" ) ) );
  }
  if ( !stagedSupport.isEmpty() )
  {
    extra.insert( QStringLiteral( "support_path" ), projectDir.relativeFilePath( stagedSupport ) );
    extra.insert( QStringLiteral( "support_sha256" ), supportSha );
  }
  extra.insert( QStringLiteral( "qc_path" ), projectDir.relativeFilePath( stagedQc ) );
  extra.insert( QStringLiteral( "qc_sha256" ), qcSha );
  inheritMockFlag( PaleoWorkflowDerivedCatalog( this ), parentIds, extra );
  insertStrategyId( job.params, extra ); // 方向67：策略包 id 进血缘（kriging 词表项）
  // algo-atom P1-extend：geostat 经 publishArtifacts
  const QString publishPath =
      job.staging.isValid() ? st.absolutePath : job.outputPath;
  const AlgorithmRunResult runResult = paleo::runResultFromOutputPath( publishPath );
  QString commitErr;
  if ( !paleo::publishArtifacts(
           registrar, st, runResult, parentIds, algorithmId, extra, &commitErr,
           job.staging.isValid() ? &job.fingerprint : nullptr ) )
  {
    discard();
    paleo::workflow_detail::setError( error, commitErr );
    return false;
  }
  job.catalogPublished = true; // 已只读入册——后续 declare/集合/统计失败不回删
  // P3/W6：受管版本已提交——立即核验权威证据绑定并持久化未完成步骤。
  finalizeFactorEvidence( st.versionId, job.params );
  if ( !declareFactorResult( layers, job.horizon, job.factorId, def, st.absolutePath, registrar.projectDir(),
                             st.assetId, error ) )
  {
    discardTemp();
    return false;
  }
  // 方向 47：SGS 成员集合入库——成员栅格由计算段写进同一临时目录，
  // 这里收编为 realization_set 成员版本，并派生均值/总体标准差/P10/P90
  // 统计面（成员 ≥2 才派生——单成员集合如实无不确定性）。
  if ( !job.memberPaths.isEmpty() )
  {
    RealizationWorkflow realizationWf;
    realizationWf.bind( m_catalog.data(), m_projectDir, layers );
    QVector<RealizationWorkflow::MemberInput> memberInputs;
    memberInputs.reserve( job.memberPaths.size() );
    for ( const QString &path : job.memberPaths )
      memberInputs.push_back( { path, job.memberSeed } );
    QVariantMap setExtra;
    setExtra.insert( QStringLiteral( "method" ), job.method );
    setExtra.insert( QStringLiteral( "method_actual" ), methodActual );
    setExtra.insert( QStringLiteral( "algorithm_id" ), algorithmId );
    setExtra.insert( QStringLiteral( "factor_id" ), job.factorId );
    setExtra.insert( QStringLiteral( "field" ), job.field );
    setExtra.insert( QStringLiteral( "cell_size" ), job.cellSize );
    setExtra.insert( QStringLiteral( "parameter_hash" ), hash.sha256 );
    setExtra.insert( QStringLiteral( "variogram" ), qc.value( QStringLiteral( "model" ) ) );
    setExtra.insert( QStringLiteral( "group" ), QStringLiteral( "04_SingleFactor/Realizations" ) );
    QString setErr;
    const QString setId = realizationWf.publishSet(
        tr( "%1·%2" ).arg( def.title, job.horizon ), job.horizon, memberInputs,
        parentIds, setExtra, &setErr );
    if ( setId.isEmpty() )
    {
      discardTemp();
      // 单因素图+图层已登记成功——集合是增量产物，如实报告两半段状态。
      paleo::workflow_detail::setError( error,
          tr( "单因素图已登记；realization 集合入库失败：%1" ).arg( setErr ) );
      return false;
    }
    if ( job.memberPaths.size() >= 2 )
    {
      paleo::ensemble::StatsRequest want;
      want.mean = want.stddev = want.p10 = want.p90 = true;
      if ( !realizationWf.deriveStatistics( setId, want, &setErr ) )
      {
        discardTemp();
        paleo::workflow_detail::setError( error,
            tr( "realization 集合 %1 已入库；统计派生失败：%2" ).arg( setId, setErr ) );
        return false;
      }
    }
  }
  discardTemp();
  return true;
}

bool ConstraintWorkflow::generateGeostatFactor( const QString &horizon, const QString &factorId,
                                                const QString &method, const SingleFactorDefinition &def,
                                                const QVariantMap &params, QString *error )
{
  Q_UNUSED( def );
  GeostatJob job;
  if ( !prepareGeostatJob( horizon, factorId, method, params, &job, error ) )
    return false;
  if (m_factorTasks) {
    auto shared = std::make_shared<GeostatJob>(job);
    return runFactorWork(
        tr("%1 单因素计算").arg(horizon),
        // review L3（同 PW-031 / factor / localdirection）：不捕获裸 m_proc.data()
        // ——QPointer 兜底，服务已拆则 computeGeostatJobWithService 入口判空报错。
        [procGuard = QPointer<QgisProcessingService>(m_proc), shared](const FactorWorkCancelFn &cancelled, const FactorWorkProgressFn &progress) {
          const bool ok = computeGeostatJobWithService(
              procGuard.data(), shared.get(), cancelled, [progress](double p) {
                if (progress) progress(qBound(0, qRound(p), 95), QStringLiteral("build"));
              });
          return ok ? QString() : shared->error;
        },
        [this, shared](QString *error) {
          return publishGeostatJob(*shared, error);
        },
        [shared] {
          // 临时目录前缀是 paleo-gs-<uuid>（computeGeostatJob:1164 建），
          // 不是 paleo-sf-——判错前缀等于永不命中，不走 publish 的收尾
          // 路径会把整棵临时树（factor.tif + variance/std.tif + SGS 的
          // R 个 member_r*.tif，按 4M 格预算每件约 16MB）永久留在系统
          // temp（#588 B.10）。
          if (shared->outputPath.contains("paleo-gs-"))
            QDir(QFileInfo(shared->outputPath).absolutePath())
                .removeRecursively();
          if (shared->catalogPublished)
            return; // 已入库（只读在册）：删除即悬垂版本——临时树已由
                    // publish 内 discardTemp 收尾，这里不再动 staging。
          if (shared->staging.isValid()) {
            const auto path = shared->staging.absolutePath;
            for (const auto &file :
                 QStringList{path, fileStem(path) + ".qc.json",
                             fileStem(path) + ".support.tif"})
              QFile::remove(file);
          }
        },
        error);
  }
  if ( !computeGeostatJob( &job ) )
  {
    paleo::workflow_detail::setError( error, job.error );
    return false;
  }
  return publishGeostatJob( job, error );
}


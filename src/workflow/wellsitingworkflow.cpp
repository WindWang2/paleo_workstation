// 层：功能
#include "wellsitingworkflow.h"
#include "algorithmadapters.h"
#include "nativecppadapter.h"
#include "nativeinputs_wellsiting.h"
#include "../algorithms/wellsiting/wellsiting.h"
#include "workflowerrors_internal.h" // raiseToErrorHub：#556 吞错路径收口

#include "../catalog/datacatalog_write.h"
#include "../domain/wellsitingplan.h"
#include "../io/wellsitinglayerstore.h"
#include "../metadata/paleoprojectstore.h"
#include "../metadata/wellsitingstore.h"
#include "../qgis/qgislayerservice.h"
#include "../qgis/wktlineparts.h"
#include "../qgis/workflowlayerops.h"
#include "../services/projectdata.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QHash>
#include <QImage>
#include <QPainter>
#include <QSaveFile>
#include <QSet>
#include <QTextStream>
#include <QThreadPool>
#include <QtConcurrent>
#include "../services/futuretask.h"
#include "../services/jobrunner_types.h"

#include <algorithm>
#include <cmath>
#include "wellsitingworkflow_internal.h"

WellSitingParams WellSitingParams::fromMap( const QVariantMap &map )
{
  WellSitingParams params;
  params.controlRadius = map.value( QStringLiteral( "control_radius" ), 2500.0 ).toDouble();
  params.cellSize = map.value( QStringLiteral( "cell_size" ), 100.0 ).toDouble();
  params.gridSpacing = map.value( QStringLiteral( "grid_spacing" ), 0.0 ).toDouble();
  params.lineBuffer = map.value( QStringLiteral( "line_buffer" ), 300.0 ).toDouble();
  params.boundaryMargin = map.value( QStringLiteral( "boundary_margin" ), 200.0 ).toDouble();
  params.minWellDistance = map.value( QStringLiteral( "min_well_distance" ), 0.0 ).toDouble();
  params.perHoleLimit = map.value( QStringLiteral( "per_hole_limit" ), 0 ).toInt();
  return params;
}

QVariantMap WellSitingParams::toMap() const
{
  QVariantMap map;
  map.insert( QStringLiteral( "control_radius" ), controlRadius ); map.insert( QStringLiteral( "cell_size" ), cellSize );
  map.insert( QStringLiteral( "grid_spacing" ), gridSpacing ); map.insert( QStringLiteral( "line_buffer" ), lineBuffer );
  map.insert( QStringLiteral( "boundary_margin" ), boundaryMargin ); map.insert( QStringLiteral( "min_well_distance" ), minWellDistance );
  map.insert( QStringLiteral( "per_hole_limit" ), perHoleLimit );
  return map;
}

WellSitingWorkflow::WellSitingWorkflow( QgisLayerService *layers, PaleoProjectStore *store,
                                        QObject *parent )
  : QObject( parent ), d( new Impl )
{
  d->layers = layers;
  d->store = store;
}

WellSitingWorkflow::~WellSitingWorkflow()
{
  // D.3：拆对象前停掉在飞评估（worker 阶段边界自查退出，结果无人接收）。
  cancelScenarioEvaluation();
  cancelSitingCompute(); // #820
  delete d;
}

void WellSitingWorkflow::setProjectData( ProjectDataFacade *projectData ) { d->projectData = projectData; }

void WellSitingWorkflow::setCatalog( DataCatalog *catalog, const QString &projectDir )
{
  // WF-11：换工程/关工程必须作废在飞诊断、候选与评估，禁止把工程 A 的
  // 覆盖空洞写入工程 B。先升世代再改目录，回调按世代丢弃陈旧结果。
  cancelSitingCompute(); cancelScenarioEvaluation();
  d->catalog = catalog;
  if ( !projectDir.isEmpty() ) d->projectDir = projectDir;
  else if ( !catalog ) d->projectDir.clear();
  d->scenariosLoaded = false; d->scenariosLoadError.clear(); // 换工程重载
  if ( !catalog ) { d->sitingStore = nullptr; d->scenarios = {}; }
  m_lastDiagnosis.clear(); m_lastHoles.clear(); m_lastCandidates.clear(); m_lastEvaluation.clear();
}

void WellSitingWorkflow::setSitingStore( WellSitingStore *store )
{
  d->sitingStore = store; d->scenariosLoaded = false; d->scenarios = {}; d->scenariosLoadError.clear();
}

void WellSitingWorkflow::setConstraintProvider( std::function<QList<SitingConstraintGeometry>()> provider )
{
  d->constraintProvider = std::move( provider );
}

void WellSitingWorkflow::setFaultCutsProvider( std::function<QStringList()> wktProvider ) { d->faultCutsProvider = std::move( wktProvider ); }

// ---------------------------------------------------------------------------
// 输入归集与域解析
// ---------------------------------------------------------------------------

QList<QVariantMap> WellSitingWorkflow::realWellsForSiting() const
{
  QList<QVariantMap> out;
  // planned 隔离红线：实井只认 entityType=="well"。catalog 直查按
  // writeWellsGeoJson 同口径过滤（hasSurface 且坐标有限）；catalog 缺席时
  // 走 ProjectDataFacade::wells()（内部同样只查 "well"）——谓词与 catalog
  // 分支同口径：只认坐标状态 ok/untransformed（缺 surface 的井不进），
  // "unknown" 一并归入不可用（否则无坐标井会以 (0,0) 实井参与布井，#212）。
  if ( d->catalog )
  {
    for ( const CatalogEntity &e : d->catalog->entities( QStringLiteral( "well" ) ) )
    {
      if ( !e.hasSurface || !std::isfinite( e.surfaceX ) || !std::isfinite( e.surfaceY ) )
        continue;
      QVariantMap m;
      m.insert( QStringLiteral( "id" ), e.id );
      m.insert( QStringLiteral( "name" ), e.name );
      m.insert( QStringLiteral( "x" ), e.surfaceX );
      m.insert( QStringLiteral( "y" ), e.surfaceY );
      out.append( m );
    }
    return out;
  }
  if ( d->projectData )
  {
    for ( const ProjectWell &w : d->projectData->wells() )
    {
      // 与 catalog 分支同一谓词：白名单只放已定位坐标的状态（invalid /
      // missing / unknown 全不可用——unknown 并非「有坐标」的别名）。
      if ( w.coordinateStatus != QLatin1String( "ok" ) &&
           w.coordinateStatus != QLatin1String( "untransformed" ) )
        continue;
      if ( !std::isfinite( w.surfaceX ) || !std::isfinite( w.surfaceY ) )
        continue;
      QVariantMap m;
      m.insert( QStringLiteral( "id" ), w.id );
      m.insert( QStringLiteral( "name" ), w.name );
      m.insert( QStringLiteral( "x" ), w.surfaceX );
      m.insert( QStringLiteral( "y" ), w.surfaceY );
      out.append( m );
    }
  }
  return out;
}

std::vector<paleo::wellsiting::Polygon>
WellSitingWorkflow::resolveDomain( const WellSitingParams &params,
                                   const QList<QVariantMap> &wells, QString *source ) const
{
  std::vector<paleo::wellsiting::Polygon> domain;
  if ( d->constraintProvider )
  {
    for ( const SitingConstraintGeometry &constraint : d->constraintProvider() )
    {
      if ( constraint.type != QLatin1String( "polygon" ) )
        continue;
      domain = polygonsFromWkt( constraint.wkt );
      if ( !domain.empty() )
      {
        if ( source )
          *source = tr( "工区边界约束" );
        return domain; // 第一个 polygon 约束即工区域
      }
    }
  }
  if ( d->catalog )
  {
    for ( const CatalogEntity &e : d->catalog->entities( QStringLiteral( "seismic_survey" ) ) )
    {
      paleo::wellsiting::Polygon survey;
      for ( const auto &corner : e.corners )
        survey.exterior.points.push_back( Point2{ corner.first, corner.second } );
      if ( survey.exterior.points.size() >= 3 )
      {
        domain.push_back( std::move( survey ) );
        if ( source )
          *source = tr( "地震工区角点（%1）" ).arg( e.name );
        return domain;
      }
    }
  }
  if ( source )
    *source =
        tr( "井位包围盒外扩 %1 m（无边界约束、无地震工区角点）" ).arg( params.controlRadius, 0, 'f', 0 );
  double minX = 1e18, minY = 1e18, maxX = -1e18, maxY = -1e18;
  for ( const QVariantMap &w : wells )
  {
    minX = std::min( minX, w.value( QStringLiteral( "x" ) ).toDouble() );
    minY = std::min( minY, w.value( QStringLiteral( "y" ) ).toDouble() );
    maxX = std::max( maxX, w.value( QStringLiteral( "x" ) ).toDouble() );
    maxY = std::max( maxY, w.value( QStringLiteral( "y" ) ).toDouble() );
  }
  domain.push_back( rectDomain( minX - params.controlRadius, minY - params.controlRadius,
                                maxX + params.controlRadius, maxY + params.controlRadius ) );
  return domain;
}

// ---------------------------------------------------------------------------
// 覆盖诊断
// ---------------------------------------------------------------------------

// #820：诊断拆成 prepare（GUI 线程快照：实井/域）→ compute（纯核，可在工作池
// 执行，不碰 catalog/图层等非线程安全活对象）→ publish（GUI 线程落成员/落图/
// 发信号）。同步入口与异步入口共用同一三段，口径一致。
struct WellSitingWorkflow::DiagJob
{
  int wellCount = 0;
  QString domainSource;
  std::vector<paleo::wellsiting::Polygon> domain;
  std::vector<paleo::wellsiting::Point2> wells;
  paleo::wellsiting::SitingOptions options;
  // compute 输出
  bool ok = false;
  QString error;
  QVariantMap summary;
  QList<QVariantMap> holes;
  paleo::wellsiting::CoverageReport report;
};

std::shared_ptr<WellSitingWorkflow::DiagJob>
WellSitingWorkflow::prepareDiagnosis( const WellSitingParams &params ) const
{
  auto job = std::make_shared<DiagJob>();
  const QList<QVariantMap> wells = realWellsForSiting();
  job->domain = resolveDomain( params, wells, &job->domainSource );
  job->wellCount = wells.size();
  job->wells = wellPoints( wells );
  job->options = kernelOptions( params );
  return job;
}

void WellSitingWorkflow::computeDiagnosis( DiagJob &job )
{
  if ( job.wellCount == 0 )
  {
    job.error = tr( "没有可定位的实井——覆盖诊断需要实井集" );
    return;
  }
  // algo-atom：wellsiting:diagnose_coverage 经 NativeCppAdapter
  paleo::DiagnoseCoverageInputs diagIn;
  diagIn.domain = &job.domain;
  diagIn.wells = &job.wells;
  diagIn.options = job.options;
  paleo::wellsiting::SitingField field;
  paleo::wellsiting::CoverageReport &report = job.report;
  QString diagErr;
  paleo::NativeCppAdapter native;
  const AlgorithmRunResult diagRun =
      native.runDiagnoseCoverage( diagIn, &report, &field, &diagErr );
  if ( !diagRun.ok )
  {
    job.error = diagErr.isEmpty() ? QString::fromStdString( field.message ) : diagErr;
    report = paleo::wellsiting::CoverageReport{};
    return;
  }

  QVariantMap summary;
  summary.insert( QStringLiteral( "ok" ), true );
  summary.insert( QStringLiteral( "well_count" ), job.wellCount );
  summary.insert( QStringLiteral( "hole_count" ), report.holeCount );
  summary.insert( QStringLiteral( "hole_area_total" ), report.holeAreaTotal );
  summary.insert( QStringLiteral( "hole_area_km2" ), report.holeAreaTotal / 1.0e6 );
  summary.insert( QStringLiteral( "coverage_ratio" ), report.coverageRatio );
  summary.insert( QStringLiteral( "domain_area_km2" ), field.domainArea / 1.0e6 );
  const bool finiteMean = std::isfinite( report.domainMeanDistance );
  summary.insert( QStringLiteral( "domain_mean_distance" ),
                  finiteMean ? QVariant( report.domainMeanDistance ) : QVariant() );
  summary.insert( QStringLiteral( "domain_source" ), job.domainSource );
  if ( report.spacing.valid )
  {
    summary.insert( QStringLiteral( "spacing_mean" ), report.spacing.mean );
    summary.insert( QStringLiteral( "spacing_median" ), report.spacing.median );
    summary.insert( QStringLiteral( "spacing_p90" ), report.spacing.p90 );
  }
  summary.insert( QStringLiteral( "note" ), QString::fromStdString( report.note ) );
  job.summary = summary;

  for ( const paleo::wellsiting::HoleRegion &region : report.regions )
  {
    QVariantMap hole;
    hole.insert( QStringLiteral( "id" ), region.id );
    hole.insert( QStringLiteral( "area_m2" ), region.area );
    hole.insert( QStringLiteral( "area_km2" ), region.area / 1.0e6 );
    hole.insert( QStringLiteral( "cell_count" ), region.cellCount );
    hole.insert( QStringLiteral( "max_distance_m" ),
                 std::isfinite( region.maxDistance ) ? QVariant( region.maxDistance )
                                                     : QVariant() );
    hole.insert( QStringLiteral( "deepest_x" ), region.deepest.x );
    hole.insert( QStringLiteral( "deepest_y" ), region.deepest.y );
    hole.insert( QStringLiteral( "wkt" ), boundaryWkt( region.boundaryParts ) );
    job.holes.append( hole );
  }
  job.ok = true;
}

bool WellSitingWorkflow::publishDiagnosis( const DiagJob &job, QString *error )
{
  // 失败也覆写空空洞层：旧参数空洞不残留（声明保留）。
  writeHolesLayer( job.ok ? job.report : paleo::wellsiting::CoverageReport{} );
  if ( !job.ok )
  {
    if ( error )
      *error = job.error;
    return false;
  }
  m_lastDiagnosis = job.summary;
  m_lastHoles = job.holes;
  emit diagnosisDone( job.summary );
  return true;
}

bool WellSitingWorkflow::runDiagnosis( const WellSitingParams &params, QString *error )
{
  const auto job = prepareDiagnosis( params );
  computeDiagnosis( *job );
  return publishDiagnosis( *job, error );
}

void WellSitingWorkflow::writeHolesLayer( const paleo::wellsiting::CoverageReport &report )
{
  if ( d->projectDir.isEmpty() || !d->layers || ( d->catalog && d->catalog->isLockedReadOnly() ) )
    return; // 无工程落图面（纯计算用法）——报告仍有效
  const QString layerId = QStringLiteral( "wellsiting_holes" );
  const QString path = QDir( d->projectDir ).filePath(
      QStringLiteral( "artifacts/layers/wellsiting_holes.gpkg" ) );
  if ( report.regions.empty() && !QFile::exists( path ) && d->layers->declaration( layerId ).layerId.isEmpty() )
    return; // 无空洞且从未声明——不造空图层（wells 层同一约定）

  QString writeError;
  if ( !paleo::wellsiting::writeCoverageHolesLayer( path, report.regions, &writeError ) )
  {
    paleo::workflow_detail::raiseToErrorHub( ErrorHub::Level::Error,
                                             QStringLiteral( "wellsiting" ),
                                             tr( "井网覆盖空洞层写入失败" ), writeError );
    return;
  }

  LayerDeclaration decl;
  decl.layerId = layerId;
  decl.type = QStringLiteral( "vector" );
  decl.source = path + QStringLiteral( "|layername=" ) + layerId;
  decl.group = QStringLiteral( "07_Validation" ); // canonical 组：验证页档案可见
  decl.title = tr( "井网覆盖空洞" );
  QString declareError;
  if ( !d->layers->declare( decl, &declareError ) )
  {
    qWarning() << "WellSitingWorkflow: holes layer declare failed:" << declareError;
    paleo::workflow_detail::raiseToErrorHub( ErrorHub::Level::Error,
                                             QStringLiteral( "wellsiting" ),
                                             tr( "井网覆盖空洞层声明失败" ), declareError );
    return;
  }
  if ( const auto r = paleo::qgis::refreshAndStyleWellSitingLayer(
           d->layers, layerId, paleo::qgis::WellSitingLayerStyle::Holes ); !r )
  {
    qWarning() << "WellSitingWorkflow: holes layer instantiate failed:" << r.message();
    paleo::workflow_detail::raiseToErrorHub( ErrorHub::Level::Error,
                                             QStringLiteral( "wellsiting" ),
                                             tr( "井网覆盖空洞层已声明，但实例化失败" ),
                                             r.message() );
  }
}

// ---------------------------------------------------------------------------
// 候选点位
// ---------------------------------------------------------------------------

struct WellSitingWorkflow::CandJob
{
  int wellCount = 0;
  std::vector<paleo::wellsiting::Polygon> domain;
  std::vector<paleo::wellsiting::Point2> wells;
  paleo::wellsiting::SitingOptions options;
  paleo::wellsiting::AvoidSurfaces avoid;
  paleo::wellsiting::CandidateOptions candidateOptions;
  bool ok = false;
  QString error;
  QList<QVariantMap> candidates;
};

std::shared_ptr<WellSitingWorkflow::CandJob>
WellSitingWorkflow::prepareCandidates( const WellSitingParams &params ) const
{
  auto job = std::make_shared<CandJob>();
  const QList<QVariantMap> wells = realWellsForSiting();
  job->wellCount = wells.size();
  if ( wells.isEmpty() )
    return job;
  job->domain = resolveDomain( params, wells );
  job->wells = wellPoints( wells );
  job->options = kernelOptions( params );
  // 约束/断层提供方读活对象 → 只在 GUI 线程 prepare 阶段调用。
  job->avoid.lineBuffer = params.lineBuffer;
  if ( d->constraintProvider )
    for ( const SitingConstraintGeometry &constraint : d->constraintProvider() )
    {
      if ( constraint.type != QLatin1String( "line" ) )
        continue;
      for ( const std::vector<Point2> &line : linesFromWkt( constraint.wkt ) )
        job->avoid.lines.push_back( line );
    }
  if ( d->faultCutsProvider )
    for ( const QString &wkt : d->faultCutsProvider() )
      for ( const paleo::wellsiting::Polygon &polygon : polygonsFromWkt( wkt ) )
        job->avoid.polygons.push_back( polygon );
  job->candidateOptions.gridSpacing = params.gridSpacing;
  job->candidateOptions.minWellDistance = params.minWellDistance;
  job->candidateOptions.boundaryMargin = params.boundaryMargin;
  job->candidateOptions.perHoleLimit = params.perHoleLimit;
  return job;
}

void WellSitingWorkflow::computeCandidates( CandJob &job,
                                            const std::atomic_bool *stop )
{
  if ( job.wellCount == 0 )
  {
    job.error = tr( "没有可定位的实井——候选生成需要实井集" );
    return;
  }
  const paleo::wellsiting::SitingField field =
      paleo::wellsiting::sampleField( job.domain, job.wells, job.options );
  if ( field.status != paleo::wellsiting::Status::Ok )
  {
    job.error = QString::fromStdString( field.message );
    return;
  }
  if ( stop && stop->load() )
    return;
  const std::vector<paleo::wellsiting::CandidatePoint> candidates =
      paleo::wellsiting::generateCandidates( field, job.avoid, job.candidateOptions,
                                             job.options );
  int index = 0;
  for ( const paleo::wellsiting::CandidatePoint &candidate : candidates )
  {
    if ( stop && stop->load() )
      return;
    QVariantMap m;
    m.insert( QStringLiteral( "index" ), index++ );
    m.insert( QStringLiteral( "x" ), candidate.pos.x );
    m.insert( QStringLiteral( "y" ), candidate.pos.y );
    m.insert( QStringLiteral( "strategy" ), QString::fromStdString( candidate.strategy ) );
    m.insert( QStringLiteral( "hole_id" ), candidate.holeId );
    m.insert( QStringLiteral( "hole_distance_m" ), candidate.holeDistance );
    const paleo::wellsiting::CandidateContribution contribution =
        paleo::wellsiting::contributionOf( field, candidate.pos, job.options );
    m.insert( QStringLiteral( "contribution_hole_area_m2" ), contribution.holeAreaReduction );
    m.insert( QStringLiteral( "contribution_mean_distance_m" ),
              std::isfinite( contribution.meanDistanceReduction )
                  ? QVariant( contribution.meanDistanceReduction )
                  : QVariant() );
    job.candidates.append( m );
  }
  job.ok = true;
}

bool WellSitingWorkflow::publishCandidates( const CandJob &job, QString *error )
{
  if ( !job.ok )
  {
    if ( error )
      *error = job.error;
    return false;
  }
  m_lastCandidates = job.candidates;
  emit candidatesChanged();
  return true;
}

bool WellSitingWorkflow::generateCandidates( const WellSitingParams &params, QString *error )
{
  const auto job = prepareCandidates( params );
  computeCandidates( *job, nullptr );
  return publishCandidates( *job, error );
}

// —— #820 异步入口：GUI 线程 prepare → 任务服务工作池 compute → GUI 线程
// publish。世代号 + 停止标志：新请求/取消/析构后陈旧结果一律丢弃。
void WellSitingWorkflow::runDiagnosisAsync( const WellSitingParams &params )
{
  if ( m_diagStop )
    m_diagStop->store( true );
  auto stop = std::make_shared<std::atomic_bool>( false );
  m_diagStop = stop;
  const quint64 generation = ++m_diagGeneration;
  const auto job = prepareDiagnosis( params );
  auto *watcher = new QFutureWatcher<void>( this );
  connect( watcher, &QFutureWatcherBase::finished, this,
           [this, watcher, generation, job, stop]() {
             watcher->deleteLater();
             if ( generation != m_diagGeneration )
               return; // 已被新请求/取消取代
             if ( stop->load() || watcher->future().isCanceled() )
             {
               emit diagnosisAsyncDone( false, tr( "覆盖诊断已取消" ) );
               return;
             }
             QString error;
             const bool ok = publishDiagnosis( *job, &error );
             emit diagnosisAsyncDone( ok, error );
           } );
  const QFuture<void> future = QtConcurrent::run(
      paleo::tasks::pool( m_taskSvc ), [job, stop]() {
        if ( stop->load() ) return;
        try { computeDiagnosis( *job ); }
        catch ( const std::exception &e ) { job->error = QString::fromUtf8( e.what() ); }
        catch ( ... ) { job->error = WellSitingWorkflow::tr( "布井覆盖诊断后台计算异常" ); }
      } );
  watcher->setFuture( future );
  if ( PaleoTask *task = paleo::tasks::track(
           m_taskSvc.data(), watcher, future, tr( "布井覆盖诊断" ), false,
           [job, stop]() { return stop->load() ? QStringLiteral( "已取消" ) : ( job->ok ? QString() : job->error ); } ) )
    connect( task, &PaleoTask::cancelAsked, watcher, [stop] { stop->store( true ); } );
}

void WellSitingWorkflow::generateCandidatesAsync( const WellSitingParams &params )
{
  if ( m_candStop )
    m_candStop->store( true );
  auto stop = std::make_shared<std::atomic_bool>( false );
  m_candStop = stop;
  const quint64 generation = ++m_candGeneration;
  const auto job = prepareCandidates( params );
  auto *watcher = new QFutureWatcher<void>( this );
  connect( watcher, &QFutureWatcherBase::finished, this,
           [this, watcher, generation, job, stop]() {
             watcher->deleteLater();
             if ( generation != m_candGeneration )
               return;
             if ( stop->load() || watcher->future().isCanceled() )
             {
               emit candidatesAsyncDone( false, tr( "候选生成已取消" ) );
               return;
             }
             QString error;
             const bool ok = publishCandidates( *job, &error );
             emit candidatesAsyncDone( ok, error );
           } );
  const QFuture<void> future = QtConcurrent::run(
      paleo::tasks::pool( m_taskSvc ), [job, stop]() {
        if ( stop->load() ) return;
        try { computeCandidates( *job, stop.get() ); }
        catch ( const std::exception &e ) { job->error = QString::fromUtf8( e.what() ); }
        catch ( ... ) { job->error = WellSitingWorkflow::tr( "布井候选生成后台计算异常" ); }
      } );
  watcher->setFuture( future );
  if ( PaleoTask *task = paleo::tasks::track(
           m_taskSvc.data(), watcher, future, tr( "布井候选生成" ), false,
           [job, stop]() { return stop->load() ? QStringLiteral( "已取消" ) : ( job->ok ? QString() : job->error ); } ) )
    connect( task, &PaleoTask::cancelAsked, watcher, [stop] { stop->store( true ); } );
}

void WellSitingWorkflow::cancelSitingCompute()
{
  // 只取消诊断/候选；方案评估另有 cancelScenarioEvaluation。
  ++m_diagGeneration;
  ++m_candGeneration;
  for ( auto *flag : { &m_diagStop, &m_candStop } )
    if ( *flag )
    {
      ( *flag )->store( true );
      flag->reset();
    }
}

void WellSitingWorkflow::clearCandidates()
{
  m_lastCandidates.clear();
  emit candidatesChanged();
}

// ---------------------------------------------------------------------------
// planned 计划井 CRUD（catalog 实体 + siting 文档可见性面）
// ---------------------------------------------------------------------------

QList<QVariantMap> WellSitingWorkflow::plannedWells() const
{
  QList<QVariantMap> out;
  if ( !d->catalog )
    return out;
  // 方案集读取失败时 retired 面未知：fail-closed 返回空，不把已删除的计划井当有效井展示。
  if ( !ensureScenariosLoaded() )
    return out;
  for ( const CatalogEntity &e : d->catalog->entities( QStringLiteral( "planned" ) ) )
  {
    if ( !e.hasSurface || !std::isfinite( e.surfaceX ) || !std::isfinite( e.surfaceY ) )
      continue;
    if ( e.extra.value( QStringLiteral( "abandoned" ) ).toBool() )
      continue; // 移动失败后弃用的新建实体（catalog 无删除面）
    if ( d->scenarios.isRetired( e.id ) )
      continue;
    QVariantMap m;
    m.insert( QStringLiteral( "id" ), e.id );
    m.insert( QStringLiteral( "name" ), d->scenarios.displayName( e.id, e.name ) );
    m.insert( QStringLiteral( "x" ), e.surfaceX );
    m.insert( QStringLiteral( "y" ), e.surfaceY );
    out.append( m );
  }
  return out;
}

QString WellSitingWorkflow::addPlannedWell( const QString &name, double x, double y,
                                            QString *error )
{
  if ( !d->catalog )
  {
    if ( error )
      *error = tr( "catalog 未绑定——无法创建计划井" );
    return QString();
  }
  if ( name.trimmed().isEmpty() || !std::isfinite( x ) || !std::isfinite( y ) )
  {
    if ( error )
      *error = tr( "计划井需要非空名称与有限坐标" );
    return QString();
  }
  CatalogEntity entity;
  entity.id = d->catalog->nextEntityId( QStringLiteral( "planned" ) );
  entity.entityType = QStringLiteral( "planned" );
  entity.name = name.trimmed();
  entity.hasSurface = true;
  entity.surfaceX = x;
  entity.surfaceY = y;
  // 与实井同口径：坐标是局部测网米原始值，真投影参数出现前一直用它。
  entity.coordinateStatus = QStringLiteral( "untransformed" );
  QString addError;
  if ( !d->catalog->addEntity( entity, &addError ) )
  {
    if ( error )
      *error = addError;
    return QString();
  }
  refreshPlannedLayer();
  emit plannedWellsChanged();
  return entity.id;
}

bool WellSitingWorkflow::movePlannedWell( const QString &entityId, double x, double y,
                                          QString *error )
{
  // catalog 实体不可变（无 update 面）——移动 = 弃旧建新（新 id）。
  // 方案引用按 id 存：旧 id 由 retired 面吸收，重存方案时用新 id。
  const CatalogEntity old = d->catalog ? d->catalog->entityById( entityId ) : CatalogEntity();
  if ( old.id.isEmpty() || old.entityType != QLatin1String( "planned" ) )
  {
    if ( error )
      *error = tr( "计划井 %1 不存在" ).arg( entityId );
    return false;
  }
  if ( !std::isfinite( x ) || !std::isfinite( y ) )
  {
    if ( error )
      *error = tr( "坐标必须有限" );
    return false;
  }
  if ( !ensureScenariosForWrite() ) { if ( error ) *error = scenariosWriteError(); return false; }
  const QString newName = d->scenarios.displayName( entityId, old.name );
  const QString newId = addPlannedWell( newName, x, y, error );
  if ( newId.isEmpty() )
    return false;
  paleo::siting::ScenarioSet next = d->scenarios;
  next.wellRenames.remove( entityId );
  if ( !next.retiredWellIds.contains( entityId ) ) next.retiredWellIds.append( entityId );
  if ( !saveScenarioSet( next, error ) ) {
    // catalog 无删除面：至少把新建实体在内存中标记弃用，避免新旧实体同时可见。
    if ( !d->scenarios.retiredWellIds.contains( newId ) ) d->scenarios.retiredWellIds.append( newId );
    // 弃用标记落 catalog extra：否则重开工程后新建实体不在 retired 面，与旧计划井同名并存。
    if ( CatalogEntity fresh = d->catalog->entityById( newId ); !fresh.id.isEmpty() ) {
      fresh.extra.insert( QStringLiteral( "abandoned" ), true );
      QString markError;
      if ( !d->catalog->updateEntity( fresh, &markError ) ) {
        qWarning() << "WellSitingWorkflow: mark abandoned planned well failed:" << markError;
        if ( error ) *error += QStringLiteral( "；新建计划井弃用标记写入失败：%1" ).arg( markError );
      }
    }
    refreshPlannedLayer(); emit plannedWellsChanged();
    return false;
  }
  refreshPlannedLayer();
  emit plannedWellsChanged();
  return true;
}

bool WellSitingWorkflow::renamePlannedWell( const QString &entityId, const QString &name,
                                            QString *error )
{
  if ( name.trimmed().isEmpty() )
  {
    if ( error )
      *error = tr( "名称不能为空" );
    return false;
  }
  if ( !ensureScenariosForWrite() ) { if ( error ) *error = scenariosWriteError(); return false; }
  if ( !d->catalog || d->catalog->entityById( entityId ).id.isEmpty() )
  {
    if ( error )
      *error = tr( "计划井 %1 不存在" ).arg( entityId );
    return false;
  }
  // 实体名不可变——显示名覆盖落在 siting 文档（catalog 保持审计痕迹）。
  paleo::siting::ScenarioSet next = d->scenarios;
  next.wellRenames.insert( entityId, name.trimmed() );
  if ( !saveScenarioSet( next, error ) )
    return false;
  refreshPlannedLayer(); // 图层 name 属性随显示名走
  emit plannedWellsChanged();
  return true;
}

bool WellSitingWorkflow::removePlannedWell( const QString &entityId, QString *error )
{
  const CatalogEntity entity =
      d->catalog ? d->catalog->entityById( entityId ) : CatalogEntity();
  if ( entity.id.isEmpty() || entity.entityType != QLatin1String( "planned" ) )
  {
    if ( error )
      *error = tr( "计划井 %1 不存在" ).arg( entityId );
    return false;
  }
  if ( !ensureScenariosForWrite() ) { if ( error ) *error = scenariosWriteError(); return false; }
  paleo::siting::ScenarioSet next = d->scenarios;
  if ( !next.retiredWellIds.contains( entityId ) ) next.retiredWellIds.append( entityId );
  if ( !saveScenarioSet( next, error ) )
    return false;
  refreshPlannedLayer();
  emit plannedWellsChanged();
  return true;
}

bool WellSitingWorkflow::isPlannedRetired( const QString &entityId ) const
{
  if ( !ensureScenariosLoaded() )
    return true; // 方案集不可读：展示面按弃用隐藏（fail-closed）
  if ( d->catalog ) {
    const CatalogEntity e = d->catalog->entityById( entityId );
    if ( e.extra.value( QStringLiteral( "abandoned" ) ).toBool() )
      return true;
  }
  return d->scenarios.isRetired( entityId );
}

bool WellSitingWorkflow::ensureScenariosLoaded() const
{
  if ( d->scenariosLoaded ) return true;
  if ( !d->sitingStore ) return false;
  paleo::siting::ScenarioSet set; QString loadError;
  if ( !d->sitingStore->load( set, &loadError ) ) {
    const QString message = loadError.trimmed().isEmpty() ? tr( "方案集读取失败" ) : loadError;
    if ( d->scenariosLoadError != message )
      paleo::workflow_detail::raiseToErrorHub( ErrorHub::Level::Warning,
                                               QStringLiteral( "wellsiting" ),
                                               tr( "方案集读取失败" ), message );
    d->scenarios = {};
    d->scenariosLoadError = message;
    return false;
  }
  d->scenarios = set; d->scenariosLoaded = true; d->scenariosLoadError.clear();
  return true;
}

bool WellSitingWorkflow::ensureScenariosForWrite() const { return ensureScenariosLoaded(); }
QString WellSitingWorkflow::scenariosWriteError() const
{ return d->scenariosLoadError.isEmpty() ? tr( "方案集读取失败，拒绝覆盖原文档" ) : d->scenariosLoadError; }

bool WellSitingWorkflow::saveScenarioSet( const paleo::siting::ScenarioSet &set, QString *error ) const
{
  if ( !d->sitingStore ) {
    if ( error ) *error = tr( "方案存储未绑定（工程未打开？）" );
    return false;
  }
  if ( !d->sitingStore->save( set, error ) ) return false;
  d->scenarios = set; d->scenariosLoaded = true; d->scenariosLoadError.clear();
  return true;
}

void WellSitingWorkflow::refreshPlannedLayer()
{
  if ( d->projectDir.isEmpty() || !d->layers || !d->catalog || d->catalog->isLockedReadOnly() )
    return;
  if ( !ensureScenariosLoaded() )
    return; // retired 面未知：不覆盖图层（避免用空集清掉既有显示）
  const QString layerId = QStringLiteral( "planned_wells" );
  const QString path = QDir( d->projectDir ).filePath(
      QStringLiteral( "artifacts/layers/planned_wells.gpkg" ) );
  const QList<QVariantMap> wells = plannedWells();
  if ( wells.isEmpty() && !QFile::exists( path ) && d->layers->declaration( layerId ).layerId.isEmpty() )
    return;

  QString writeError;
  if ( !paleo::wellsiting::writePlannedWellsLayer( path, wells, &writeError ) )
  {
    paleo::workflow_detail::raiseToErrorHub( ErrorHub::Level::Error,
                                             QStringLiteral( "wellsiting" ),
                                             tr( "计划井层写入失败" ), writeError );
    return;
  }

  LayerDeclaration decl;
  decl.layerId = layerId;
  decl.type = QStringLiteral( "vector" );
  decl.source = path + QStringLiteral( "|layername=" ) + layerId;
  decl.group = QStringLiteral( "00_Data" ); // 与 wells 同组：所有编图页档案可见
  decl.title = tr( "计划井（布井候选）" );
  QString declareError;
  if ( !d->layers->declare( decl, &declareError ) )
  {
    qWarning() << "WellSitingWorkflow: planned wells layer declare failed:" << declareError;
    paleo::workflow_detail::raiseToErrorHub( ErrorHub::Level::Error,
                                             QStringLiteral( "wellsiting" ),
                                             tr( "计划井层声明失败" ), declareError );
    return;
  }
  if ( const auto r = paleo::qgis::refreshAndStyleWellSitingLayer(
           d->layers, layerId, paleo::qgis::WellSitingLayerStyle::PlannedWells ); !r )
  {
    qWarning() << "WellSitingWorkflow: planned wells layer instantiate failed:" << r.message();
    paleo::workflow_detail::raiseToErrorHub( ErrorHub::Level::Error,
                                             QStringLiteral( "wellsiting" ),
                                             tr( "计划井层已声明，但实例化失败" ),
                                             r.message() );
  }
}


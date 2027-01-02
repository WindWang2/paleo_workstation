// 层：功能
// PR-2.4：自 wellsitingworkflow.cpp 析出——方案评估与持久化、导出
//（evaluateScenario / buildEvalSnapshot / 异步评估 / saveScenario /
// exportScenarioCsv / exportComparisonChart 等）。方法体逐字搬迁。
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

// ---------------------------------------------------------------------------
// 方案评估与持久化
// ---------------------------------------------------------------------------

QVariantMap WellSitingWorkflow::evaluateScenario( const WellSitingParams &params,
                                                  const QStringList &plannedIds,
                                                  QString *error )
{
  const QList<QVariantMap> wells = realWellsForSiting();
  if ( wells.isEmpty() )
  {
    if ( error )
      *error = tr( "没有可定位的实井——评估需要实井基线" );
    return QVariantMap();
  }
  const std::vector<paleo::wellsiting::Polygon> domain = resolveDomain( params, wells );
  const paleo::wellsiting::SitingOptions options = kernelOptions( params );
  const std::vector<Point2> wellPts = wellPoints( wells );
  const auto baseField = paleo::wellsiting::sampleField( domain, wellPts, options );
  if ( baseField.status != paleo::wellsiting::Status::Ok ) {
    if ( error ) *error = QString::fromStdString( baseField.message );
    return QVariantMap();
  }

  // 层位井控密度：tops 有分层的层才算被该井控制（无 facade/无 tops → 空）。
  std::vector<paleo::wellsiting::LayerWells> layers;
  if ( d->projectData )
  {
    QHash<QString, std::vector<Point2>> byHorizon;
    for ( const QVariantMap &w : wells )
    {
      const QVector<WellTop> tops =
          d->projectData->topsForMapping( w.value( QStringLiteral( "id" ) ).toString() );
      QSet<QString> seen;
      for ( const WellTop &top : tops )
      {
        if ( top.horizon.isEmpty() || seen.contains( top.horizon ) )
          continue;
        seen.insert( top.horizon );
        byHorizon[top.horizon].push_back(
            Point2{ w.value( QStringLiteral( "x" ) ).toDouble(),
                    w.value( QStringLiteral( "y" ) ).toDouble() } );
      }
    }
    for ( auto it = byHorizon.constBegin(); it != byHorizon.constEnd(); ++it )
    {
      paleo::wellsiting::LayerWells layer;
      layer.horizon = it.key().toStdString();
      layer.points = it.value();
      layers.push_back( std::move( layer ) );
    }
  }

  const paleo::wellsiting::ScenarioMetrics before =
      paleo::wellsiting::scenarioMetrics( domain, wellPts, {}, layers, options );

  // planned 井按 id 解析为候选点；不存在的 id 如实记录（不虚造点位）。
  std::vector<Point2> candidates;
  QStringList resolved, missing;
  const QList<QVariantMap> planned = plannedWells();
  for ( const QString &id : plannedIds )
  {
    const auto it = std::find_if(
        planned.begin(), planned.end(),
        [&id]( const QVariantMap &w ) {
          return w.value( QStringLiteral( "id" ) ).toString() == id;
        } );
    if ( it == planned.end() )
    {
      missing.append( id );
      continue;
    }
    resolved.append( id );
    candidates.push_back( Point2{ it->value( QStringLiteral( "x" ) ).toDouble(),
                                  it->value( QStringLiteral( "y" ) ).toDouble() } );
  }

  const paleo::wellsiting::ScenarioMetrics after =
      paleo::wellsiting::scenarioMetrics( domain, wellPts, candidates, layers, options );

  QVariantMap evaluation;
  evaluation.insert( QStringLiteral( "before" ), metricsToMap( before ) );
  evaluation.insert( QStringLiteral( "after" ), metricsToMap( after ) );
  evaluation.insert( QStringLiteral( "well_count" ), wells.size() );
  evaluation.insert( QStringLiteral( "candidate_count" ), int( candidates.size() ) );
  if ( !missing.isEmpty() )
    evaluation.insert( QStringLiteral( "missing_planned_ids" ), missing );

  // 逐井贡献分（基线场上单候选边际，栅格口径）。
  QVariantMap contributions;
  for ( std::size_t i = 0; i < candidates.size(); ++i )
  {
    const paleo::wellsiting::CandidateContribution contribution =
        paleo::wellsiting::contributionOf( baseField, candidates[i], options );
    QVariantMap c;
    c.insert( QStringLiteral( "hole_area_m2" ), contribution.holeAreaReduction );
    c.insert( QStringLiteral( "mean_distance_m" ),
              std::isfinite( contribution.meanDistanceReduction )
                  ? QVariant( contribution.meanDistanceReduction )
                  : QVariant() );
    contributions.insert( resolved.at( int( i ) ), c );
  }
  evaluation.insert( QStringLiteral( "contributions" ), contributions );
  evaluation.insert( QStringLiteral( "planned_ids" ), plannedIds );
  evaluation.insert( QStringLiteral( "params" ), params.toMap() );

  m_lastEvaluation = evaluation;
  emit evaluationDone( evaluation );
  return evaluation;
}

// ---------------------------------------------------------------------------
// 方案评估（异步，D.3）
// ---------------------------------------------------------------------------

WellSitingWorkflow::EvalSnapshot WellSitingWorkflow::buildEvalSnapshot(
    const WellSitingParams &params, const QStringList &plannedIds ) const
{
  // 与 evaluateScenario 同一入口数据，但全部拷贝出来：worker 线程禁止碰
  // catalog/siting 文档/tops facade（非线程安全）。
  EvalSnapshot snap;
  const QList<QVariantMap> wells = realWellsForSiting();
  snap.wellCount = wells.size();
  if ( wells.isEmpty() )
    return snap; // 调用方据 wellCount==0 报错，不建空域白跑
  snap.domain = resolveDomain( params, wells );
  snap.options = kernelOptions( params );
  snap.wells = wellPoints( wells );

  // 层位井控密度：tops 有分层的层才算被该井控制（无 facade/无 tops → 空）。
  if ( d->projectData )
  {
    QHash<QString, std::vector<Point2>> byHorizon;
    for ( const QVariantMap &w : wells )
    {
      const QVector<WellTop> tops =
          d->projectData->topsForMapping( w.value( QStringLiteral( "id" ) ).toString() );
      QSet<QString> seen;
      for ( const WellTop &top : tops )
      {
        if ( top.horizon.isEmpty() || seen.contains( top.horizon ) )
          continue;
        seen.insert( top.horizon );
        byHorizon[top.horizon].push_back(
            Point2{ w.value( QStringLiteral( "x" ) ).toDouble(),
                    w.value( QStringLiteral( "y" ) ).toDouble() } );
      }
    }
    for ( auto it = byHorizon.constBegin(); it != byHorizon.constEnd(); ++it )
    {
      paleo::wellsiting::LayerWells layer;
      layer.horizon = it.key().toStdString();
      layer.points = it.value();
      snap.layers.push_back( std::move( layer ) );
    }
  }

  // planned 井按 id 解析为候选点；不存在的 id 如实记录（不虚造点位）。
  const QList<QVariantMap> planned = plannedWells();
  for ( const QString &id : plannedIds )
  {
    const auto it = std::find_if(
        planned.begin(), planned.end(),
        [&id]( const QVariantMap &w ) {
          return w.value( QStringLiteral( "id" ) ).toString() == id;
        } );
    if ( it == planned.end() )
    {
      snap.missing.append( id );
      continue;
    }
    snap.resolved.append( id );
    snap.candidates.push_back( Point2{ it->value( QStringLiteral( "x" ) ).toDouble(),
                                       it->value( QStringLiteral( "y" ) ).toDouble() } );
  }
  return snap;
}

void WellSitingWorkflow::evaluateScenarioAsync( const WellSitingParams &params,
                                                const QStringList &plannedIds )
{
  const EvalSnapshot snap = buildEvalSnapshot( params, plannedIds );
  if ( snap.wellCount == 0 )
  {
    emit evaluationAsyncDone( QVariantMap(), tr( "没有可定位的实井——评估需要实井基线" ) );
    return;
  }
  // 上一次在飞评估置停（协作式——worker 在阶段边界自查退出），只保留最后一次意图。
  if ( m_evalStop )
    m_evalStop->store( true );
  auto stop = std::make_shared<std::atomic_bool>( false );
  m_evalStop = stop;
  const quint64 generation = ++m_evalGeneration;

  using Outcome = QPair<QVariantMap, QString>;
  auto *watcher = new QFutureWatcher<Outcome>( this );
  connect( watcher, &QFutureWatcherBase::finished, this,
           [this, watcher, generation]() {
             // 取消/置停的 worker 不产出结果（resultCount 为 0）→ 空 outcome。
             Outcome outcome;
             if ( watcher->future().resultCount() > 0 ) {
               const auto taken = paleo::jobs::takeFutureResult( watcher->future() );
               if ( taken ) outcome = taken.value(); else outcome.second = taken.message();
             } else
               outcome.second = QStringLiteral( "已取消" );
             watcher->deleteLater();
             applyEvaluationOutcome( generation, outcome.first, outcome.second );
           } );
  const QFuture<Outcome> future = QtConcurrent::run(
      paleo::tasks::pool( m_taskSvc ), // PW-034
      [snap, params, plannedIds, stop]() -> Outcome {
        // 纯核：与 evaluateScenario 同口径同次序（before → after → 贡献分），
        // 只读快照；阶段边界自查停止标志（新请求/取消置位）。
        Outcome outcome;
        const auto cancelled = [&outcome]() {
          outcome.first.clear();
          outcome.second = QStringLiteral( "已取消" );
          return outcome;
        };
        try {
          if ( stop->load() ) return cancelled();
          const auto baseField = paleo::wellsiting::sampleField( snap.domain, snap.wells, snap.options );
          if ( baseField.status != paleo::wellsiting::Status::Ok ) {
            outcome.second = QString::fromStdString( baseField.message );
            return outcome;
          }
          const auto before = paleo::wellsiting::scenarioMetrics(
              snap.domain, snap.wells, {}, snap.layers, snap.options );
          if ( stop->load() ) return cancelled();
          const auto after = paleo::wellsiting::scenarioMetrics(
              snap.domain, snap.wells, snap.candidates, snap.layers, snap.options );
          if ( stop->load() ) return cancelled();
          QVariantMap evaluation;
          evaluation.insert( QStringLiteral( "before" ), metricsToMap( before ) );
          evaluation.insert( QStringLiteral( "after" ), metricsToMap( after ) );
          evaluation.insert( QStringLiteral( "well_count" ), snap.wellCount );
          evaluation.insert( QStringLiteral( "candidate_count" ), int( snap.candidates.size() ) );
          if ( !snap.missing.isEmpty() )
            evaluation.insert( QStringLiteral( "missing_planned_ids" ), snap.missing );
          QVariantMap contributions;
          for ( std::size_t i = 0; i < snap.candidates.size(); ++i ) {
            if ( stop->load() ) return cancelled();
            const auto contribution =
                paleo::wellsiting::contributionOf( baseField, snap.candidates[i], snap.options );
            QVariantMap c;
            c.insert( QStringLiteral( "hole_area_m2" ), contribution.holeAreaReduction );
            c.insert( QStringLiteral( "mean_distance_m" ),
                      std::isfinite( contribution.meanDistanceReduction )
                          ? QVariant( contribution.meanDistanceReduction ) : QVariant() );
            contributions.insert( snap.resolved.at( int( i ) ), c );
          }
          evaluation.insert( QStringLiteral( "contributions" ), contributions );
          evaluation.insert( QStringLiteral( "params" ), params.toMap() );
          evaluation.insert( QStringLiteral( "planned_ids" ), plannedIds );
          outcome.first = evaluation;
          return outcome;
        } catch ( const std::exception &e ) {
          outcome.first = QVariantMap();
          outcome.second = QString::fromUtf8( e.what() );
          return outcome;
        } catch ( ... ) {
          outcome.first = QVariantMap();
          outcome.second = WellSitingWorkflow::tr( "布井方案评估后台计算异常" );
          return outcome;
        }
      } );
  watcher->setFuture( future );
  if ( PaleoTask *task = paleo::tasks::track(
           m_taskSvc.data(), watcher, future, tr( "布井方案评估" ), false,
           [future, stop]() {
             if ( stop->load() ) return QStringLiteral( "已取消" );
             if ( future.resultCount() <= 0 ) return QString();
             const auto taken = paleo::jobs::takeFutureResult( future );
             return taken ? taken.value().second : taken.message();
           } ) )
    connect( task, &PaleoTask::cancelAsked, watcher, [stop] { stop->store( true ); } );
}

void WellSitingWorkflow::setTaskService( PaleoTaskService *tasks ) { m_taskSvc = tasks; }

void WellSitingWorkflow::cancelScenarioEvaluation()
{
  // 世代号自增：在飞/后续结果全部丢弃；worker 下一阶段边界退出。
  ++m_evalGeneration;
  if ( m_evalStop ) m_evalStop->store( true );
  m_evalStop.reset();
}

void WellSitingWorkflow::applyEvaluationOutcome( quint64 generation,
                                                 const QVariantMap &evaluation,
                                                 const QString &error )
{
  if ( generation != m_evalGeneration ) return; // 陈旧结果（更新的请求/取消已接管）——丢弃
  if ( !evaluation.isEmpty() )
  {
    m_lastEvaluation = evaluation;
    emit evaluationDone( evaluation );
  }
  emit evaluationAsyncDone( evaluation, error );
}

bool WellSitingWorkflow::hasEvaluationFor( const WellSitingParams &params, const QStringList &plannedIds ) const
{
  if ( m_lastEvaluation.isEmpty() ) return false;
  // 实井集变化（导入/删井）也使缓存失效：用评估时的实井数做廉价校验，计划井集按序比对（贡献分按 id 落盘）。
  return m_lastEvaluation.value( QStringLiteral( "params" ) ).toMap() == params.toMap() &&
         m_lastEvaluation.value( QStringLiteral( "planned_ids" ) ).toStringList() == plannedIds &&
         m_lastEvaluation.value( QStringLiteral( "well_count" ) ).toInt() == realWellsForSiting().size();
}

bool WellSitingWorkflow::saveScenario( const QString &name, const QStringList &plannedIds,
                                       const WellSitingParams &params, QString *error )
{
  if ( !d->sitingStore )
  {
    if ( error )
      *error = tr( "方案存储未绑定（工程未打开？）" );
    return false;
  }
  if ( !ensureScenariosForWrite() ) { if ( error ) *error = scenariosWriteError(); return false; }

  // #820：异步评估刚算过同一（参数, 计划井集）→ 直接复用，不在 GUI 线程
  // 重复全场采样；不匹配才回退同步评估（面板侧会先发起异步评估再保存）。
  const QVariantMap evaluation = hasEvaluationFor( params, plannedIds )
                                     ? m_lastEvaluation
                                     : evaluateScenario( params, plannedIds, error );
  if ( evaluation.isEmpty() )
    return false;

  int maxSeq = 0;
  for ( const paleo::siting::SitingScenario &existing : d->scenarios.scenarios )
  {
    const int seq = existing.id.startsWith( QLatin1String( "scenario-" ) )
                        ? existing.id.mid( QStringLiteral( "scenario-" ).size() ).toInt()
                        : 0;
    maxSeq = std::max( maxSeq, seq );
  }
  paleo::siting::SitingScenario scenario;
  scenario.id = QStringLiteral( "scenario-%1" ).arg( maxSeq + 1 );
  scenario.name =
      name.trimmed().isEmpty() ? tr( "方案 %1" ).arg( maxSeq + 1 ) : name.trimmed();
  scenario.plannedWellIds = plannedIds;
  scenario.params = params.toMap();
  scenario.metricsBefore = evaluation.value( QStringLiteral( "before" ) ).toMap();
  scenario.metricsAfter = evaluation.value( QStringLiteral( "after" ) ).toMap();
  scenario.contributions = evaluation.value( QStringLiteral( "contributions" ) ).toMap();
  scenario.updatedMs = QDateTime::currentMSecsSinceEpoch();

  paleo::siting::ScenarioSet next = d->scenarios;
  next.upsert( scenario );
  if ( !saveScenarioSet( next, error ) )
    return false;
  emit scenariosChanged();
  return true;
}

QList<QVariantMap> WellSitingWorkflow::scenarios() const
{
  ensureScenariosLoaded();
  QList<QVariantMap> out;
  for ( const paleo::siting::SitingScenario &scenario : d->scenarios.scenarios )
  {
    QVariantMap m;
    m.insert( QStringLiteral( "id" ), scenario.id );
    m.insert( QStringLiteral( "name" ), scenario.name );
    m.insert( QStringLiteral( "well_count" ), scenario.plannedWellIds.size() );
    m.insert( QStringLiteral( "updated_ms" ), scenario.updatedMs );
    m.insert( QStringLiteral( "planned_well_ids" ), scenario.plannedWellIds );
    m.insert( QStringLiteral( "metrics_before" ), scenario.metricsBefore );
    m.insert( QStringLiteral( "metrics_after" ), scenario.metricsAfter );
    m.insert( QStringLiteral( "contributions" ), scenario.contributions );
    m.insert( QStringLiteral( "params" ), scenario.params );
    out.append( m );
  }
  return out;
}

bool WellSitingWorkflow::deleteScenario( const QString &scenarioId, QString *error )
{
  if ( !ensureScenariosForWrite() ) { if ( error ) *error = scenariosWriteError(); return false; }
  paleo::siting::ScenarioSet next = d->scenarios;
  if ( !next.remove( scenarioId ) ) {
    if ( error ) *error = tr( "方案 %1 不存在" ).arg( scenarioId );
    return false;
  }
  if ( !saveScenarioSet( next, error ) ) return false;
  emit scenariosChanged();
  return true;
}

// ---------------------------------------------------------------------------
// 导出
// ---------------------------------------------------------------------------

bool WellSitingWorkflow::exportScenarioCsv( const QString &scenarioId, const QString &path,
                                            QString *error )
{
  if ( !ensureScenariosLoaded() ) {
    if ( error ) *error = d->scenariosLoadError.isEmpty() ? tr( "方案集读取失败" ) : d->scenariosLoadError; return false;
  }
  const int at = d->scenarios.indexOf( scenarioId );
  if ( at < 0 )
  {
    if ( error )
      *error = tr( "方案 %1 不存在" ).arg( scenarioId );
    return false;
  }
  const paleo::siting::SitingScenario &scenario = d->scenarios.scenarios.at( at );
  if ( !d->catalog )
  {
    if ( error )
      *error = tr( "catalog 未绑定——无法解析计划井坐标" );
    return false;
  }

  QSaveFile file( path );
  file.setDirectWriteFallback( false );
  if ( !file.open( QIODevice::WriteOnly | QIODevice::Truncate | QIODevice::Text ) )
  {
    if ( error )
      *error = file.errorString();
    return false;
  }
  QTextStream stream( &file );
  stream.setEncoding( QStringConverter::Utf8 );
  stream << QStringLiteral(
      "scenario_name,well_id,well_name,x_m,y_m,contribution_hole_area_m2,contribution_mean_distance_m\n" );
  for ( const QString &wellId : scenario.plannedWellIds )
  {
    const CatalogEntity entity = d->catalog->entityById( wellId );
    if ( entity.id.isEmpty() || entity.entityType != QLatin1String( "planned" ) )
      continue; // 引用悬空如实跳过
    if ( d->scenarios.isRetired( wellId ) )
      continue; // 已弃用（删除/移动换新 id）——不带陈旧坐标出表
    const QVariantMap contribution = scenario.contributions.value( wellId ).toMap();
    stream << QStringLiteral( "%1,%2,%3,%4,%5,%6,%7\n" )
                  .arg( csvField( scenario.name ), csvField( wellId ),
                        csvField( d->scenarios.displayName( wellId, entity.name ) ),
                        coordsText( entity.surfaceX ), coordsText( entity.surfaceY ),
                        QString::number(
                            contribution.value( QStringLiteral( "hole_area_m2" ) ).toDouble(), 'f', 1 ),
                        QString::number(
                            contribution.value( QStringLiteral( "mean_distance_m" ) ).toDouble(), 'f', 1 ) );
  }
  if ( !file.commit() )
  {
    if ( error )
      *error = file.errorString();
    return false;
  }
  return true;
}

bool WellSitingWorkflow::exportComparisonChart( const QString &path, QString *error )
{
  if ( !ensureScenariosLoaded() ) {
    if ( error ) *error = d->scenariosLoadError.isEmpty() ? tr( "方案集读取失败" ) : d->scenariosLoadError; return false;
  }
  if ( d->scenarios.scenarios.isEmpty() )
  {
    if ( error )
      *error = tr( "没有已保存的方案——先保存至少一个方案再导出对比图" );
    return false;
  }

  // 图表是导出文档产物，非 UI 部件：色值与 DESIGN.md token 同源（蓝=
  // 主数据、中性灰=基线），走 QPainter 直绘。
  const QColor kBar( 0x1B, 0x73, 0xD0 );
  const QColor kBaseBar( 0x5D, 0x6E, 0x80 );
  const QColor kText( 0x24, 0x30, 0x3E ); // DESIGN.md colors.text
  const QColor kMuted( 0x5D, 0x6E, 0x80 );

  struct Row
  {
    QString label;
    double holeArea = 0;     // km²
    double coverage = 0;     // 0..1
    double meanDistance = 0; // m
    bool base = false;
  };
  QList<Row> rows;
  {
    const paleo::siting::SitingScenario &first = d->scenarios.scenarios.first();
    Row base;
    base.label = tr( "基线（现状）" );
    base.holeArea =
        first.metricsBefore.value( QStringLiteral( "hole_area_total" ) ).toDouble() / 1e6;
    base.coverage = first.metricsBefore.value( QStringLiteral( "coverage_ratio" ) ).toDouble();
    base.meanDistance =
        first.metricsBefore.value( QStringLiteral( "domain_mean_distance" ) ).toDouble();
    base.base = true;
    rows.append( base );
  }
  double maxArea = rows.first().holeArea;
  for ( const paleo::siting::SitingScenario &scenario : d->scenarios.scenarios )
  {
    Row row;
    row.label = scenario.name;
    row.holeArea = scenario.metricsAfter.value( QStringLiteral( "hole_area_total" ) ).toDouble() / 1e6;
    row.coverage = scenario.metricsAfter.value( QStringLiteral( "coverage_ratio" ) ).toDouble();
    row.meanDistance =
        scenario.metricsAfter.value( QStringLiteral( "domain_mean_distance" ) ).toDouble();
    rows.append( row );
    maxArea = std::max( maxArea, row.holeArea );
  }
  if ( maxArea <= 0 )
    maxArea = 1;

  const int rowH = 64;
  const int left = 190;
  const int width = 920;
  const int height = 96 + rows.size() * rowH + 64;
  QImage image( width, height, QImage::Format_ARGB32_Premultiplied );
  image.fill( Qt::white );
  QPainter painter( &image );
  painter.setRenderHint( QPainter::Antialiasing );

  QFont titleFont = painter.font();
  titleFont.setPointSize( 15 );
  painter.setFont( titleFont );
  painter.setPen( kText );
  painter.drawText( QRect( 24, 16, width - 48, 32 ), Qt::AlignLeft | Qt::AlignVCenter,
                    tr( "井网覆盖方案对比" ) );
  QFont bodyFont = painter.font();
  bodyFont.setPointSize( 9 );
  painter.setFont( bodyFont );

  const int barX = left;
  const int barW = width - left - 260;
  int y = 80;
  for ( const Row &row : rows )
  {
    painter.setPen( kText );
    painter.drawText( QRect( 24, y, left - 32, 22 ), Qt::AlignRight | Qt::AlignVCenter,
                      row.label );
    const QRect bar( barX, y, barW, 22 );
    painter.setPen( QPen( kMuted, 1 ) );
    painter.setBrush( Qt::NoBrush );
    painter.drawRect( bar );
    const int fill = int( barW * row.holeArea / maxArea );
    if ( fill > 0 )
    {
      painter.setPen( Qt::NoPen );
      painter.setBrush( row.base ? kBaseBar : kBar );
      painter.drawRect( barX, y, fill, 22 );
    }
    painter.setPen( kMuted );
    painter.drawText( QRect( barX + barW + 12, y, 250, 22 ), Qt::AlignLeft | Qt::AlignVCenter,
                      tr( "空洞 %1 km² · 覆盖率 %2% · 均距 %3 m" )
                          .arg( row.holeArea, 0, 'f', 2 )
                          .arg( row.coverage * 100.0, 0, 'f', 1 )
                          .arg( row.meanDistance, 0, 'f', 0 ) );
    y += rowH;
  }

  // 口径注记（诚实面）：随首方案基线指标落图。
  painter.setPen( kMuted );
  const QString note =
      d->scenarios.scenarios.first().metricsBefore.value( QStringLiteral( "note" ) ).toString();
  const QString disclosure =
      note.isEmpty()
          ? tr( "空洞面积/覆盖率为采样格口径（欧氏距离近似）；评估只衡量几何"
                "覆盖，不代表地质最优。" )
          : note;
  painter.drawText( QRect( 24, height - 56, width - 48, 44 ),
                    Qt::AlignLeft | Qt::AlignTop | Qt::TextWordWrap,
                    disclosure +
                        tr( " 各方案柱在其保存时参数（井控半径/格宽/域）下计算，"
                            "柱间对比仅供参考。" ) );
  painter.end();

  if ( !image.save( path, "PNG" ) )
  {
    if ( error )
      *error = tr( "对比图写入失败：%1" ).arg( path );
    return false;
  }
  return true;
}

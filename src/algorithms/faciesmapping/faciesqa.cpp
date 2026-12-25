// 层：数据
#include "faciesqa.h"
#include "faciesmapping_internal.h"

#include "../singlefactor/geosutil.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <map>

namespace paleo::faciesmapping
{

using singlefactor::GeosContext;
using singlefactor::GeomPtr;

namespace
{

Point2 pointOnSurface( const GeosContext &ctx, const GEOSGeometry *geometry )
{
  Point2 out{ 0, 0 };
  if ( !geometry )
    return out;
  GeomPtr point( singlefactor::makeGeom( ctx.handle,
                                         GEOSPointOnSurface_r( ctx.handle, geometry ) ) );
  if ( point )
  {
    GEOSGeomGetX_r( ctx.handle, point.get(), &out.x );
    GEOSGeomGetY_r( ctx.handle, point.get(), &out.y );
  }
  return out;
}

// PW-088：GEOS 空指针 ≠ 空几何/无重叠。失败时先 MakeValid 双方重试。
GeomPtr intersectWithRetry( const GeosContext &ctx, const GEOSGeometry *a, const GEOSGeometry *b )
{
  GeomPtr inter = singlefactor::makeGeom( ctx.handle, GEOSIntersection_r( ctx.handle, a, b ) );
  if ( inter )
    return inter;
  GeomPtr validA = singlefactor::makeGeom( ctx.handle, GEOSMakeValid_r( ctx.handle, a ) );
  GeomPtr validB = singlefactor::makeGeom( ctx.handle, GEOSMakeValid_r( ctx.handle, b ) );
  if ( !validA || !validB )
    return GeomPtr();
  return singlefactor::makeGeom( ctx.handle,
                                 GEOSIntersection_r( ctx.handle, validA.get(), validB.get() ) );
}

} // namespace

FaciesQaResult runFaciesQa( const std::vector<FaciesMapUnit> &units,
                            const std::vector<QaWellPoint> &wells,
                            const std::vector<QaConstraintLine> &constraints,
                            const FaciesQaOptions &options,
                            const Control *control )
{
  using singlefactor::makeLineString;
  using singlefactor::makePoint;
  using singlefactor::makePolygon;

  auto cancelled = [control]() { return control && control->cancelled && control->cancelled(); };

  FaciesQaResult result;
  if ( units.empty() )
  {
    result.status = Status::InvalidInput;
    result.message = "no map units supplied";
    return result;
  }

  GeosContext ctx;

  // 单元 GEOS 几何：未闭环先显式补闭合（重叠/孤岛按隐式闭合语义检出；
  // 不闭合本身由 UnclosedRing 单独报告——两个检测器职责分离）。
  auto closedCopy = []( const singlefactor::Ring &ring ) {
    singlefactor::Ring closed = ring;
    if ( closed.points.size() >= 3 && ( closed.points.front().x != closed.points.back().x ||
                                         closed.points.front().y != closed.points.back().y ) )
      closed.points.push_back( closed.points.front() );
    return closed;
  };

  std::vector<GeomPtr> unitGeoms;
  std::vector<std::array<double, 4>> unitEnvelopes; // L-11：[x0,y0,x1,y1]
  std::vector<GeomPtr> unitBoundaries;
  std::vector<double> unitAreas;
  unitGeoms.reserve( units.size() );
  unitBoundaries.reserve( units.size() );
  unitAreas.reserve( units.size() );
  for ( const FaciesMapUnit &unit : units )
  {
    GeomPtr geom;
    if ( unit.geometry.exterior.points.size() >= 3 )
    {
      singlefactor::Polygon closed;
      closed.exterior = closedCopy( unit.geometry.exterior );
      closed.holes.reserve( unit.geometry.holes.size() );
      for ( const singlefactor::Ring &hole : unit.geometry.holes )
        closed.holes.push_back( closedCopy( hole ) );
      geom = makePolygon( ctx.handle, closed );
    }
    unitGeoms.push_back( std::move( geom ) ); // 退化面：空指针，各检测器跳过
    unitBoundaries.push_back( unitGeoms.back() ? singlefactor::makeGeom( ctx.handle, GEOSBoundary_r( ctx.handle, unitGeoms.back().get() ) ) : GeomPtr() );
    unitAreas.push_back( unit.area > 0 ? unit.area : ( unitGeoms.back() ? geosArea( ctx, unitGeoms.back().get() ) : 0.0 ) );
    // L-11：两两检测器的包围盒预筛表——数千单元的全对 GEOS 交集是 QA 交互
    // 路径的最大常数，四次比较先挡掉明显不相交的对（包围盒不相交 = 几何
    // 必不相交，语义不变）。
    double ex0 = 0, ey0 = 0, ex1 = 0, ey1 = 0;
    unitEnvelopes.push_back(
        unitGeoms.back() &&
                GEOSGeom_getExtent_r( ctx.handle, unitGeoms.back().get(), &ex0, &ey0, &ex1, &ey1 ) == 1
            ? std::array<double, 4>{ ex0, ey0, ex1, ey1 }
            : std::array<double, 4>{ 0, 0, -1, -1 } ); // 空/退化：永不相交标记
  }

  std::vector<GeomPtr> wellGeoms;
  wellGeoms.reserve( wells.size() );
  for ( const QaWellPoint &well : wells )
    wellGeoms.push_back( makePoint( ctx.handle, well.x, well.y ) );

  std::vector<GeomPtr> constraintGeoms;
  constraintGeoms.reserve( constraints.size() );
  for ( const QaConstraintLine &constraint : constraints )
  {
    if ( constraint.points.size() < 2 )
    {
      // 保槽：退化约束（点数 <2）也必须占位。检测器 4 用同一个 c 双索引
      // constraintGeoms[c]（几何）与 constraints[c].id（血缘）——少一个槽位
      // 就整体前移，冲突证据会记成另一条约束线的 id（空槽由消费侧跳过）。
      constraintGeoms.push_back( GeomPtr() );
      continue;
    }
    constraintGeoms.push_back( makeLineString( ctx.handle, constraint.points ) );
  }

  // ---- 检测器 1：环闭合 --------------------------------------------------
  // 方向 39：尖灭（pinchout）开放端是合法形态——首尾缺口不算 UnclosedRing
  //（端点落位归检测器 6）；点数不足仍报（退化几何不是语义问题）。
  for ( std::size_t i = 0; i < units.size(); ++i )
  {
    if ( cancelled() )
    {
      result.status = Status::Cancelled;
      result.message = "cancelled";
      result.issues.clear();
      return result;
    }
    const FaciesMapUnit &unit = units[i];
    const bool pinchoutOpenEnd =
        unit.boundaryKind == std::string( "pinchout" ) && unit.geometry.exterior.points.size() >= 4;
    std::vector<const singlefactor::Ring *> rings{ &unit.geometry.exterior };
    for ( const singlefactor::Ring &hole : unit.geometry.holes )
      rings.push_back( &hole );
    for ( const singlefactor::Ring *ring : rings )
    {
      const auto &points = ring->points;
      if ( points.size() < 4 )
      {
        FaciesQaIssue issue;
        issue.type = FaciesQaIssueType::UnclosedRing;
        issue.regionIds = { unit.regionId };
        issue.metric = static_cast<double>( points.size() ); // 点数不足（<4）
        if ( !points.empty() )
          issue.location = points.front();
        result.issues.push_back( std::move( issue ) );
        continue;
      }
      if ( pinchoutOpenEnd )
        continue; // 尖灭：开放端合法
      const singlefactor::Point2 &first = points.front();
      const singlefactor::Point2 &last = points.back();
      const double gap = std::hypot( last.x - first.x, last.y - first.y );
      if ( gap > options.ringClosureTolerance )
      {
        FaciesQaIssue issue;
        issue.type = FaciesQaIssueType::UnclosedRing;
        issue.regionIds = { unit.regionId };
        issue.metric = gap;
        issue.location = singlefactor::Point2{ ( first.x + last.x ) / 2,
                                               ( first.y + last.y ) / 2 };
        result.issues.push_back( std::move( issue ) );
      }
    }
  }

  // ---- 检测器 2：单元两两重叠 --------------------------------------------
  int failedIntersections = 0;
  for ( std::size_t i = 0; i + 1 < units.size(); ++i )
  {
    if ( cancelled() )
    {
      result.status = Status::Cancelled;
      result.message = "cancelled";
      result.issues.clear();
      return result;
    }
    if ( !unitGeoms[i] )
      continue;
    for ( std::size_t j = i + 1; j < units.size(); ++j )
    {
      if ( !unitGeoms[j] )
        continue;
      const auto &bi = unitEnvelopes[i], &bj = unitEnvelopes[j]; // L-11 预筛
      if ( bi[2] < bj[0] || bj[2] < bi[0] || bi[3] < bj[1] || bj[3] < bi[1] )
        continue;
      GeomPtr intersection = intersectWithRetry( ctx, unitGeoms[i].get(), unitGeoms[j].get() );
      if ( !intersection )
      {
        ++failedIntersections;
        continue;
      }
      const double overlapArea = geosArea( ctx, intersection.get() );
      if ( overlapArea <= options.overlapTolerance )
        continue;
      FaciesQaIssue issue;
      issue.type = FaciesQaIssueType::Overlap;
      issue.regionIds = { units[i].regionId, units[j].regionId };
      issue.metric = overlapArea;
      issue.location = pointOnSurface( ctx, intersection.get() );
      result.issues.push_back( std::move( issue ) );
    }
  }

  // ---- 检测器 3：孤岛小面（阈值可配，<=0 关闭） --------------------------
  if ( options.minIslandArea > 0 )
  {
    for ( std::size_t i = 0; i < units.size(); ++i )
    {
      if ( cancelled() )
      {
        result.status = Status::Cancelled;
        result.message = "cancelled";
        result.issues.clear();
        return result;
      }
      if ( !unitGeoms[i] || unitAreas[i] >= options.minIslandArea )
        continue;
      FaciesQaIssue issue;
      issue.type = FaciesQaIssueType::SmallIsland;
      issue.regionIds = { units[i].regionId };
      issue.metric = unitAreas[i];
      issue.location = pointOnSurface( ctx, unitGeoms[i].get() );
      result.issues.push_back( std::move( issue ) );
    }
  }

  // ---- 检测器 4：单元边界穿越硬约束线 ------------------------------------
  for ( std::size_t i = 0; i < units.size(); ++i )
  {
    if ( cancelled() )
    {
      result.status = Status::Cancelled;
      result.message = "cancelled";
      result.issues.clear();
      return result;
    }
    if ( !unitBoundaries[i] )
      continue;
    for ( std::size_t c = 0; c < constraints.size(); ++c )
    {
      if ( c >= constraintGeoms.size() || !constraintGeoms[c] )
        continue;
      if ( GEOSCrosses_r( ctx.handle, unitBoundaries[i].get(),
                          constraintGeoms[c].get() ) != 1 )
        continue;
      GeomPtr crossing = singlefactor::makeGeom(
          ctx.handle, GEOSIntersection_r( ctx.handle, unitBoundaries[i].get(),
                                          constraintGeoms[c].get() ) );
      FaciesQaIssue issue;
      issue.type = FaciesQaIssueType::ConstraintConflict;
      issue.regionIds = { units[i].regionId };
      issue.relatedIds = { constraints[c].id };
      // 度量 = 交叉点数（线×面边界的交是点集；空则记 1——Crosses 已判真）。
      issue.metric = 1;
      if ( crossing && GEOSisEmpty_r( ctx.handle, crossing.get() ) != 1 )
      {
        issue.metric = std::max< double >(
            1, static_cast<double>( GEOSGetNumGeometries_r( ctx.handle,
                                                            crossing.get() ) ) );
        issue.location = pointOnSurface( ctx, crossing.get() );
      }
      result.issues.push_back( std::move( issue ) );
    }
  }

  // ---- 检测器 5：缺井覆盖 -------------------------------------------------
  for ( std::size_t i = 0; i < units.size(); ++i )
  {
    if ( cancelled() )
    {
      result.status = Status::Cancelled;
      result.message = "cancelled";
      result.issues.clear();
      return result;
    }
    if ( !unitGeoms[i] )
      continue;
    // L-11 预筛补齐（检测器 5）：第一遍只用「包围盒扩张 wellCoverageRadius」
    // 判定覆盖/半径内——盒外的井既不可能与单元相交也不可能进半径，四次
    // 比较挡掉全对 GEOSIntersects/geosDistance。metric 只对确定要出报告的
    // 单元有意义，此时再全量精确算 nearest（语义与旧实现逐位一致：预筛
    // 跳过的远井若参与 metric，值只会从真实最近距离漂成 +inf）。
    const auto &env = unitEnvelopes[i];
    const double pad = std::max( 0.0, options.wellCoverageRadius );
    bool covered = false;
    bool withinRadius = false;
    for ( std::size_t w = 0; w < wells.size(); ++w )
    {
      if ( wells[w].x < env[0] - pad || wells[w].x > env[2] + pad ||
           wells[w].y < env[1] - pad || wells[w].y > env[3] + pad )
        continue;
      if ( GEOSIntersects_r( ctx.handle, unitGeoms[i].get(), wellGeoms[w].get() ) == 1 )
      {
        covered = true;
        break;
      }
      if ( options.wellCoverageRadius > 0 &&
           singlefactor::geosDistance( ctx.handle, unitGeoms[i].get(),
                                       wellGeoms[w].get() ) <= options.wellCoverageRadius )
      {
        withinRadius = true;
        break;
      }
    }
    if ( covered )
      continue;
    if ( withinRadius )
      continue; // 缓冲半径内算覆盖
    double nearest = std::numeric_limits<double>::infinity();
    for ( const GeomPtr &well : wellGeoms )
      nearest = std::min( nearest,
                          singlefactor::geosDistance( ctx.handle, unitGeoms[i].get(),
                                                      well.get() ) );
    FaciesQaIssue issue;
    issue.type = FaciesQaIssueType::NoWellCoverage;
    issue.regionIds = { units[i].regionId };
    issue.metric = wellGeoms.empty() ? -1.0 : nearest; // 无井系统 → -1（如实）
    issue.location = pointOnSurface( ctx, unitGeoms[i].get() );
    result.issues.push_back( std::move( issue ) );
  }

  // ---- 检测器 6（方向 39）：按相界类型核查 --------------------------------
  // 尖灭端点落位：开放端（首尾缺口）的端点应贴住可落位边界（他单元边界或
  // 硬约束线）——悬空报 PinchoutTipDangling；容差 <=0 时检测关闭。
  // 相变渐变范围：facies_change 单元无 transition_width（<=0）报缺。
  for ( std::size_t i = 0; i < units.size(); ++i )
  {
    if ( cancelled() )
    {
      result.status = Status::Cancelled;
      result.message = "cancelled";
      result.issues.clear();
      return result;
    }
    const FaciesMapUnit &unit = units[i];
    if ( unit.boundaryKind == std::string( "pinchout" ) )
    {
      const auto &points = unit.geometry.exterior.points;
      if ( points.size() >= 4 && options.pinchoutTipTolerance > 0 )
      {
        const singlefactor::Point2 &first = points.front();
        const singlefactor::Point2 &last = points.back();
        const double gap = std::hypot( last.x - first.x, last.y - first.y );
        if ( gap > options.ringClosureTolerance )
        {
          GeomPtr tipA( makePoint( ctx.handle, first.x, first.y ) );
          GeomPtr tipB( makePoint( ctx.handle, last.x, last.y ) );
          // 首尾两端各自落位：分别累计到全部可落位边界的最小距离，
          // 任一端超容差即报（旧实现取两端共同最小值，单端悬空会漏报）。
          double bestA = std::numeric_limits<double>::infinity();
          double bestB = std::numeric_limits<double>::infinity();
          bool hasLanding = false; // 场内有无任何可落位边界（无 → -1 如实记）
          for ( std::size_t j = 0; j < units.size(); ++j )
          {
            if ( j == i || !unitBoundaries[j] )
              continue;
            hasLanding = true;
            bestA = std::min( bestA, singlefactor::geosDistance( ctx.handle, tipA.get(), unitBoundaries[j].get() ) );
            bestB = std::min( bestB, singlefactor::geosDistance( ctx.handle, tipB.get(), unitBoundaries[j].get() ) );
          }
          for ( const GeomPtr &constraint : constraintGeoms )
          {
            if ( !constraint )
              continue;
            hasLanding = true;
            bestA = std::min( bestA, singlefactor::geosDistance( ctx.handle, tipA.get(), constraint.get() ) );
            bestB = std::min( bestB, singlefactor::geosDistance( ctx.handle, tipB.get(), constraint.get() ) );
          }
          const double worstTip = std::max( bestA, bestB );
          if ( worstTip > options.pinchoutTipTolerance )
          {
            FaciesQaIssue issue;
            issue.type = FaciesQaIssueType::PinchoutTipDangling;
            issue.regionIds = { unit.regionId };
            issue.metric = hasLanding ? worstTip : -1.0; // 无可落位边界 → -1（同 NoWellCoverage 口径）
            issue.location = singlefactor::Point2{ ( first.x + last.x ) / 2,
                                                   ( first.y + last.y ) / 2 };
            result.issues.push_back( std::move( issue ) );
          }
        }
      }
    }
    else if ( unit.boundaryKind == std::string( "facies_change" ) && unit.transitionWidth <= 0 )
    {
      FaciesQaIssue issue;
      issue.type = FaciesQaIssueType::TransitionBandMissing;
      issue.regionIds = { unit.regionId };
      issue.metric = 0;
      if ( unitGeoms[i] )
        issue.location = pointOnSurface( ctx, unitGeoms[i].get() );
      result.issues.push_back( std::move( issue ) );
    }
  }

  // 整合接触切两侧相：任一侧标 conformable 的共享边（交集为线）两侧相代码
  // 已知且不同 → 报 ConformableCutFacies（与编辑门禁同语义——QA 只报告）。
  // 内层从 j=i+1 起：旧式全量内层对同一单元对按 (i,j)/(j,i) 各报一次
  // （regionIds 互换的两条同源问题），诊断计数随之翻倍；conformable 判定改为
  // 「i 或 j 任一侧」保持「任一侧」语义不漏检。
  for ( std::size_t i = 0; i < units.size(); ++i )
  {
    if ( cancelled() )
    {
      result.status = Status::Cancelled;
      result.message = "cancelled";
      result.issues.clear();
      return result;
    }
    if ( !unitGeoms[i] )
      continue;
    for ( std::size_t j = i + 1; j < units.size(); ++j )
    {
      if ( !unitGeoms[j] )
        continue;
      if ( units[i].boundaryKind != std::string( "conformable" ) &&
           units[j].boundaryKind != std::string( "conformable" ) )
        continue;
      if ( units[i].faciesCode < 0 || units[j].faciesCode < 0 ||
           units[i].faciesCode == units[j].faciesCode )
        continue; // 相代码未知不判（诚实中性，同编辑门禁）
      const auto &ci = unitEnvelopes[i], &cj = unitEnvelopes[j]; // L-11 预筛
      if ( ci[2] < cj[0] || cj[2] < ci[0] || ci[3] < cj[1] || cj[3] < ci[1] )
        continue;
      GeomPtr shared = intersectWithRetry( ctx, unitGeoms[i].get(), unitGeoms[j].get() );
      if ( !shared )
      {
        ++failedIntersections;
        continue;
      }
      if ( GEOSisEmpty_r( ctx.handle, shared.get() ) == 1 )
        continue;
      const int dim = GEOSGeom_getDimensions_r( ctx.handle, shared.get() );
      if ( dim != 1 )
        continue; // 面交集（重叠）不算共享边
      double sharedLength = 0;
      GEOSLength_r( ctx.handle, shared.get(), &sharedLength );
      if ( sharedLength <= 0 )
        continue;
      FaciesQaIssue issue;
      issue.type = FaciesQaIssueType::ConformableCutFacies;
      issue.regionIds = { units[i].regionId, units[j].regionId };
      issue.metric = sharedLength;
      issue.location = pointOnSurface( ctx, shared.get() );
      result.issues.push_back( std::move( issue ) );
    }
  }

  // ---- 诊断汇总（各类型计数 + 开关状态，报告可复现） ----------------------
  std::map<std::string, int> counts; // 无 Qt 依赖的临时计数
  for ( const FaciesQaIssue &issue : result.issues )
    counts[faciesQaIssueName( issue.type )]++;
  for ( const auto &[name, count] : counts )
    result.diagnostics.insert( QString::fromStdString( "issue_" + name ), count );
  result.diagnostics.insert( QStringLiteral( "unit_count" ),
                             static_cast<int>( units.size() ) );
  result.diagnostics.insert( QStringLiteral( "well_count" ),
                             static_cast<int>( wells.size() ) );
  result.diagnostics.insert( QStringLiteral( "constraint_count" ),
                             static_cast<int>( constraints.size() ) );
  result.diagnostics.insert( QStringLiteral( "island_detector_on" ),
                             options.minIslandArea > 0 );
  result.diagnostics.insert( QStringLiteral( "pinchout_tip_detector_on" ),
                             options.pinchoutTipTolerance > 0 );
  result.diagnostics.insert( QStringLiteral( "intersection_failed" ), failedIntersections );
  result.diagnostics.insert( QStringLiteral( "well_coverage_radius" ),
                             options.wellCoverageRadius );
  result.status = Status::Ok;
  return result;
}

} // namespace paleo::faciesmapping

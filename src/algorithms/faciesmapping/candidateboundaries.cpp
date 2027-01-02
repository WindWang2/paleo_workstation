// 层：数据
#include "candidateboundaries.h"
#include "faciesmapping_internal.h"

#include "../singlefactor/geosutil.h"

#include <algorithm>
#include <cmath>
#include <sstream>

namespace paleo::faciesmapping
{

using singlefactor::GeomPtr;
using singlefactor::GeosContext;

namespace
{

// 域环 → LineString 列表（polygonize/unaryUnion 输入要线，环按坐标重建）。
std::vector<GeomPtr> domainRingLines( const GeosContext &ctx, const GEOSGeometry *domain )
{
  std::vector<GeomPtr> out;
  if ( !domain )
    return out;
  std::vector<std::vector<Point2>> parts;
  singlefactor::collectLineParts( ctx.handle, domain, &parts );
  for ( const std::vector<Point2> &points : parts )
  {
    if ( points.size() < 2 )
      continue;
    GeomPtr line = singlefactor::makeLineString( ctx.handle, points );
    if ( line )
      out.push_back( std::move( line ) );
  }
  return out;
}

GeomPtr makeValidGeom( const GeosContext &ctx, const GEOSGeometry *geometry )
{
  if ( !geometry )
    return GeomPtr();
  return singlefactor::makeGeom( ctx.handle, GEOSMakeValid_r( ctx.handle, geometry ) );
}

// PW-088 口径：GEOS NULL（拓扑异常）≠ 空几何。并集失败先 MakeValid 逐面片
// 重试，仍失败返回空指针由调用方如实报 NumericalFailure。
GeomPtr unionPolygonsWithRetry( const GeosContext &ctx, const std::vector<Polygon> &polygons )
{
  GeomPtr united = singlefactor::unionPolygons( ctx.handle, polygons );
  if ( united )
    return united;
  std::vector<const GEOSGeometry *> validParts;
  std::vector<GeomPtr> owned;
  for ( const Polygon &polygon : polygons )
  {
    GeomPtr part = singlefactor::makePolygon( ctx.handle, polygon );
    if ( !part )
      continue;
    GeomPtr valid = makeValidGeom( ctx, part.get() );
    if ( valid )
    {
      validParts.push_back( valid.get() );
      owned.push_back( std::move( valid ) );
    }
  }
  if ( validParts.empty() )
    return GeomPtr();
  return singlefactor::unaryUnionOf( ctx.handle, validParts );
}

GeomPtr intersectionWithRetry( const GeosContext &ctx, const GEOSGeometry *a,
                               const GEOSGeometry *b )
{
  GeomPtr inter = singlefactor::makeGeom( ctx.handle, GEOSIntersection_r( ctx.handle, a, b ) );
  if ( inter )
    return inter;
  GeomPtr validA = makeValidGeom( ctx, a );
  GeomPtr validB = makeValidGeom( ctx, b );
  if ( !validA || !validB )
    return GeomPtr();
  return singlefactor::makeGeom( ctx.handle,
                                 GEOSIntersection_r( ctx.handle, validA.get(), validB.get() ) );
}

GeomPtr unaryUnionWithRetry( const GeosContext &ctx, const std::vector<const GEOSGeometry *> &items )
{
  GeomPtr united = singlefactor::unaryUnionOf( ctx.handle, items );
  if ( united )
    return united;
  std::vector<const GEOSGeometry *> validItems;
  std::vector<GeomPtr> owned;
  for ( const GEOSGeometry *item : items )
  {
    GeomPtr valid = makeValidGeom( ctx, item );
    if ( valid )
    {
      validItems.push_back( valid.get() );
      owned.push_back( std::move( valid ) );
    }
  }
  if ( validItems.empty() )
    return GeomPtr();
  return singlefactor::unaryUnionOf( ctx.handle, validItems );
}

struct ClippedContour
{
  std::string tag;
  GeomPtr geometry;
};

struct ZoneUnion
{
  const FaciesZone *zone = nullptr;
  GeomPtr geometry;
};

// 面 → 候选单元（提取自 extractCandidateRegions 步骤 4，控制函数行数预算）。
// 返回 false 表示取消/几何失败，result 已写入状态与诊断。
bool buildFaceRegions( const GeosContext &ctx, const CandidateBoundaryRequest &request,
                       const std::vector<const GEOSGeometry *> &faceGeoms,
                       const std::vector<ClippedContour> &clippedContours,
                       const std::vector<ZoneUnion> &zoneUnions, bool hasDomain,
                       const GEOSGeometry *domainBoundary, const Control *control,
                       CandidateBoundaryResult *result, int *droppedSmallOut,
                       int *zoneConflictFacesOut )
{
  int droppedSmall = 0;
  int zoneConflictFaces = 0;
  int regionIndex = 0;
  const double areaEpsilon = std::max( request.snapTolerance, 0.0 );
  for ( const GEOSGeometry *face : faceGeoms )
  {
    if ( control && control->cancelled && control->cancelled() )
    {
      result->status = Status::Cancelled;
      result->message = "cancelled";
      result->regions.clear();
      return false;
    }
    const double faceArea = geosArea( ctx, face );
    if ( request.minArea > 0 && faceArea < request.minArea )
    {
      droppedSmall++;
      continue;
    }
    GeomPtr faceBoundary = singlefactor::makeGeom( ctx.handle, GEOSBoundary_r( ctx.handle, face ) );
    // 等值线证据：裁剪后线段与本面边界相交（内部悬空段不计入）。
    std::vector<std::string> contourEvidence;
    for ( const ClippedContour &contour : clippedContours )
    {
      for ( const GEOSGeometry *part : singlefactor::directParts( ctx.handle,
                                                                  contour.geometry.get() ) )
      {
        if ( faceBoundary && GEOSIntersects_r( ctx.handle, faceBoundary.get(), part ) == 1 )
        {
          if ( std::find( contourEvidence.begin(), contourEvidence.end(), contour.tag ) ==
               contourEvidence.end() )
            contourEvidence.push_back( contour.tag );
          break; // 同一条线拆成的段共享一个 tag，命中即止
        }
      }
    }
    const bool touchesDomainEdge =
        hasDomain && domainBoundary && faceBoundary &&
        GEOSIntersects_r( ctx.handle, faceBoundary.get(), domainBoundary ) == 1;

    // 约束区归属：交集面积 > 0 的每个区各出一批单元（区重叠 → 双出，
    // 如实计数交 QA 检测器裁决，不在提取阶段静默合并）。
    int coveringZones = 0;
    std::vector<const GEOSGeometry *> coveringGeoms;
    for ( const ZoneUnion &zone : zoneUnions )
    {
      GeomPtr intersection = intersectionWithRetry( ctx, face, zone.geometry.get() );
      if ( !intersection )
      {
        result->status = Status::NumericalFailure;
        result->message = "候选面与约束相区求交失败（几何拓扑异常，MakeValid 后仍失败）";
        result->diagnostics.insert( QStringLiteral( "intersection_failed" ), true );
        result->regions.clear();
        return false;
      }
      if ( geosArea( ctx, intersection.get() ) <= areaEpsilon )
        continue;
      coveringZones++;
      coveringGeoms.push_back( zone.geometry.get() );
      std::vector<const GEOSGeometry *> pieces;
      singlefactor::collectPolygons( ctx.handle, intersection.get(), &pieces );
      for ( const GEOSGeometry *piece : pieces )
      {
        const double pieceArea = geosArea( ctx, piece );
        if ( pieceArea <= areaEpsilon )
          continue;
        CandidateRegion region;
        region.regionId = "r" + std::to_string( regionIndex++ );
        region.faciesCode = zone.zone->faciesCode;
        region.geometry = singlefactor::polygonCoords( ctx.handle, piece );
        region.area = pieceArea;
        region.contourEvidence = contourEvidence;
        region.constraintEvidence = { zone.zone->id };
        region.touchesDomainEdge = touchesDomainEdge;
        result->regions.push_back( std::move( region ) );
      }
    }
    if ( coveringZones > 1 )
      zoneConflictFaces++;

    // 未覆盖残量：面减去全部覆盖区后仍 > 0 → 未定相单元（面积守恒，
    // 约束区之间的空隙不静默丢弃）。
    if ( coveringZones == 0 )
    {
      CandidateRegion region;
      region.regionId = "r" + std::to_string( regionIndex++ );
      region.faciesCode = -1; // 无约束证据 → 未定相，不造归属
      region.geometry = singlefactor::polygonCoords( ctx.handle, face );
      region.area = faceArea;
      region.contourEvidence = std::move( contourEvidence );
      region.touchesDomainEdge = touchesDomainEdge;
      result->regions.push_back( std::move( region ) );
    }
    else
    {
      GeomPtr coveringUnion = unaryUnionWithRetry( ctx, coveringGeoms );
      if ( !coveringUnion )
      {
        result->status = Status::NumericalFailure;
        result->message = "覆盖约束区并集失败（几何拓扑异常，MakeValid 后仍失败）";
        result->diagnostics.insert( QStringLiteral( "covering_union_failed" ), true );
        result->regions.clear();
        return false;
      }
      GeomPtr residual = singlefactor::makeGeom(
          ctx.handle, GEOSDifference_r( ctx.handle, face, coveringUnion.get() ) );
      if ( !residual )
      {
        GeomPtr validFace = makeValidGeom( ctx, face );
        GeomPtr validCovering = makeValidGeom( ctx, coveringUnion.get() );
        if ( validFace && validCovering )
          residual = singlefactor::makeGeom(
              ctx.handle, GEOSDifference_r( ctx.handle, validFace.get(), validCovering.get() ) );
      }
      if ( !residual )
      {
        result->status = Status::NumericalFailure;
        result->message = "候选面残量差集失败（几何拓扑异常，MakeValid 后仍失败）";
        result->diagnostics.insert( QStringLiteral( "residual_difference_failed" ), true );
        result->regions.clear();
        return false;
      }
      if ( geosArea( ctx, residual.get() ) > areaEpsilon )
      {
        std::vector<const GEOSGeometry *> pieces;
        singlefactor::collectPolygons( ctx.handle, residual.get(), &pieces );
        for ( const GEOSGeometry *piece : pieces )
        {
          const double pieceArea = geosArea( ctx, piece );
          if ( pieceArea <= areaEpsilon )
            continue;
          CandidateRegion region;
          region.regionId = "r" + std::to_string( regionIndex++ );
          region.faciesCode = -1;
          region.geometry = singlefactor::polygonCoords( ctx.handle, piece );
          region.area = pieceArea;
          region.contourEvidence = contourEvidence;
          region.touchesDomainEdge = touchesDomainEdge;
          result->regions.push_back( std::move( region ) );
        }
      }
    }
  }
  *droppedSmallOut = droppedSmall;
  *zoneConflictFacesOut = zoneConflictFaces;
  return true;
}

} // namespace

CandidateBoundaryResult extractCandidateRegions( const CandidateBoundaryRequest &request,
                                                 const Control *control )
{
  using singlefactor::makeGeom;
  using singlefactor::makeLineString;
  using singlefactor::polygonizeOf;
  using singlefactor::unaryUnionOf;

  CandidateBoundaryResult result;
  GeosContext ctx;

  // ---- 1) 域并集 + 等值线裁剪 -------------------------------------------
  GeomPtr domainUnion;
  bool domainUnionFailed = false;
  if ( !request.domain.empty() )
  {
    domainUnion = singlefactor::unionPolygons( ctx.handle, request.domain );
    if ( !domainUnion )
    {
      // PW-088 同口径：域并集失败（GEOS 空指针）不得假装「无域」继续算——
      // 那会让等值线不被裁剪、候选面越域仍返回 Ok，失败与未提供无法区分。
      result.status = Status::NumericalFailure;
      result.message = "编图域并集失败（几何拓扑异常）";
      result.diagnostics.insert( QStringLiteral( "domain_union_failed" ), true );
      return result;
    }
  }
  const bool hasDomain = domainUnion != nullptr;

  // 裁剪后的等值线（GeomPtr 持有；directParts 拆段只借指针）。
  std::vector<ClippedContour> clippedContours;
  int droppedContourLines = 0;
  for ( const ContourLevelLines &level : request.contours )
  {
    for ( std::size_t segment = 0; segment < level.lines.size(); ++segment )
    {
      const std::vector<Point2> &points = level.lines[segment];
      if ( points.size() < 2 )
        continue;
      GeomPtr line = makeLineString( ctx.handle, points );
      if ( !line )
        continue;
      if ( hasDomain )
      {
        line = makeGeom( ctx.handle,
                         GEOSIntersection_r( ctx.handle, line.get(), domainUnion.get() ) );
        if ( !line )
        {
          // PW-088 同口径：求交失败（拓扑异常）≠ 裁剪后为空（正常裁掉）。
          result.status = Status::NumericalFailure;
          result.message = "等值线裁剪编图域失败（几何拓扑异常）";
          result.diagnostics.insert( QStringLiteral( "contour_clip_failed" ), true );
          return result;
        }
      }
      if ( GEOSisEmpty_r( ctx.handle, line.get() ) == 1 )
      {
        // 裁剪后为空 = 正常裁掉，仅计入 dropped_contour_lines。
        ++droppedContourLines;
        continue;
      }
      ClippedContour clipped;
      // 级别格式紧凑化（"5" 而非 "5.000000"）：证据标记进属性表，人读友好。
      std::ostringstream levelText;
      levelText << level.level;
      clipped.tag = "level:" + levelText.str() + "#" + std::to_string( segment );
      clipped.geometry = std::move( line );
      clippedContours.push_back( std::move( clipped ) );
    }
  }

  // ---- 2) 节点化 + 面化：域环 + 裁剪后等值线 ----------------------------
  std::vector<const GEOSGeometry *> arrangementInputs;
  GeomPtr domainBoundary; // 边界接触判定用（域环的 boundary）
  std::vector<GeomPtr> domainRings; // 具名持有：指针进 arrangementInputs 后须存活
  if ( hasDomain )
  {
    domainBoundary = makeGeom( ctx.handle, GEOSBoundary_r( ctx.handle, domainUnion.get() ) );
    domainRings = domainRingLines( ctx, domainBoundary.get() );
    for ( const GeomPtr &ring : domainRings )
      arrangementInputs.push_back( ring.get() );
  }
  for ( const ClippedContour &contour : clippedContours )
    for ( const GEOSGeometry *part : singlefactor::directParts( ctx.handle,
                                                                contour.geometry.get() ) )
      arrangementInputs.push_back( part );

  // 面化结果必须具名持有到函数尾：faceGeoms 借的是 faces 内部指针。
  std::vector<const GEOSGeometry *> faceGeoms;
  GeomPtr noded;
  GeomPtr faces;
  if ( !arrangementInputs.empty() )
  {
    noded = unaryUnionWithRetry( ctx, arrangementInputs );
    if ( !noded )
    {
      result.status = Status::NumericalFailure;
      result.message = "等值线/域环节点化失败（几何拓扑异常，MakeValid 后仍失败）";
      result.diagnostics.insert( QStringLiteral( "arrangement_union_failed" ), true );
      return result;
    }
    faces = polygonizeOf( ctx.handle, singlefactor::directParts( ctx.handle, noded.get() ) );
    if ( !faces )
    {
      result.status = Status::NumericalFailure;
      result.message = "节点化结果面化失败（几何拓扑异常）";
      result.diagnostics.insert( QStringLiteral( "polygonize_failed" ), true );
      return result;
    }
    singlefactor::collectPolygons( ctx.handle, faces.get(), &faceGeoms );
  }

  // ---- 3) 约束区并集（一次构建，逐面求交） ------------------------------
  std::vector<ZoneUnion> zoneUnions;
  for ( const FaciesZone &zone : request.zones )
  {
    if ( zone.polygons.empty() )
      continue;
    ZoneUnion entry;
    entry.zone = &zone;
    entry.geometry = unionPolygonsWithRetry( ctx, zone.polygons );
    if ( !entry.geometry )
    {
      result.status = Status::NumericalFailure;
      result.message = "约束相区并集失败（几何拓扑异常，MakeValid 后仍失败，zone " + zone.id + "）";
      result.diagnostics.insert( QStringLiteral( "zone_union_failed" ), true );
      return result;
    }
    zoneUnions.push_back( std::move( entry ) );
  }

  // ---- 4) 面 → 候选单元 --------------------------------------------------
  int droppedSmall = 0;
  int zoneConflictFaces = 0;
  if ( !buildFaceRegions( ctx, request, faceGeoms, clippedContours, zoneUnions, hasDomain,
                          domainBoundary.get(), control, &result, &droppedSmall,
                          &zoneConflictFaces ) )
    return result;

  result.diagnostics.insert( QStringLiteral( "face_count" ),
                             static_cast<int>( faceGeoms.size() ) );
  result.diagnostics.insert( QStringLiteral( "region_count" ),
                             static_cast<int>( result.regions.size() ) );
  result.diagnostics.insert( QStringLiteral( "dropped_small_faces" ), droppedSmall );
  result.diagnostics.insert( QStringLiteral( "zone_conflict_faces" ), zoneConflictFaces );
  result.diagnostics.insert( QStringLiteral( "clipped_contour_lines" ),
                             static_cast<int>( clippedContours.size() ) );
  result.diagnostics.insert( QStringLiteral( "dropped_contour_lines" ), droppedContourLines );
  result.diagnostics.insert( QStringLiteral( "domain_present" ), hasDomain );
  if ( faceGeoms.empty() && !request.contours.empty() )
    result.message = "no closed faces from given contour lines and domain";
  result.status = Status::Ok;
  return result;
}

} // namespace paleo::faciesmapping

// 层：数据
// PR-2.4：自 faciespolygonize.cpp 析出——边界图构建 / 弧段平滑 / 约束贴合 /
// 面重建 / 共享边节点化。函数体逐字搬迁。
#include "paleoalgorithms.h"
#include "faciessliver.h"

#include <qgsabstractgeometry.h>
#include <qgscurve.h>
#include <qgslinestring.h>
#include <qgsexception.h>
#include <qgsfeature.h>
#include <qgsfeatureiterator.h>
#include <qgsfeaturerequest.h>
#include <qgscoordinatetransform.h>
#include <qgsgeometry.h>
#include <qgsgeometrycollection.h>
#include <qgsprocessingcontext.h>
#include <qgsprocessingfeedback.h>
#include <qgsprocessingparameters.h>
#include <qgsrasterlayer.h>
#include <qgswkbtypes.h>

#include <gdal.h>
#include <gdal_alg.h>
#include <cpl_conv.h>
#include <ogr_api.h>
#include <ogr_srs_api.h>

#include <QFile>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSet>
#include <QString>

#include <algorithm>
#include <unordered_map>
#include <cmath>
#include <limits>
#include <memory>
#include <vector>

// §36 — classified raster to an editable facies-polygon coverage.
//
// SMOOTH majority passes (3×3 mode filter, nodata-preserving) remove
// salt-and-pepper noise; parts smaller than MIN_CELLS cells, smaller than
// MIN_FRACTION of the same-class median 4-connected component (not the whole
// raster), or under MIN_AREA map units² are then
// absorbed on the grid (4-connected components are the parts polygonize
// would emit). Shared edges are then simplified once
// via GEOS coverage VW and rebuilt from a boundary graph, so adjacent faces
// cannot drift apart. Conflation replaces an arc only when every vertex lies
#include "faciespolygonize_internal.h"

namespace paleo::facies_polygonize_detail
{


bool arcGoes( const Arc &arc, int u, int v )
{
  for ( int i = 0; i + 1 < arc.ix.size(); ++i )
  {
    if ( arc.ix.at( i ) == u && arc.ix.at( i + 1 ) == v )
      return true;
  }
  return false;
}

Graph buildBoundaryGraph( const QVector<CodedPoly> &polys, double qTol )
{
  struct DirEdge
  {
    int u = -1;
    int v = -1;
    int neighbor = -1;
  };
  struct RingBuild
  {
    QVector<DirEdge> edges;
  };
  struct FaceBuild
  {
    int code = 0;
    QVector<RingBuild> rings;
  };

  Graph g;
  g.qTol = qTol;
  QHash<NKey, int> nodeIndex;
  auto nodeFor = [&]( const QgsPointXY &p ) -> int {
    const NKey key{ std::llround( p.x() / qTol ), std::llround( p.y() / qTol ) };
    const auto it = nodeIndex.constFind( key );
    if ( it != nodeIndex.constEnd() )
      return it.value();
    const int id = g.nodes.size();
    g.nodes.append( Node{ p } );
    nodeIndex.insert( key, id );
    return id;
  };

  QVector<FaceBuild> builds;
  builds.reserve( polys.size() );
  for ( const CodedPoly &poly : polys )
  {
    const QgsPolygonXY rings = poly.geom.asPolygon();
    if ( rings.isEmpty() )
    {
      throw QgsProcessingException(
          QStringLiteral( "facies polygon is not a simple polygon (wkb %1)" )
              .arg( static_cast<int>( poly.geom.wkbType() ) ) );
    }
    FaceBuild face;
    face.code = poly.code;
    for ( const QgsPolylineXY &ring : rings )
    {
      if ( ring.size() < 4 )
        throw QgsProcessingException( QStringLiteral( "facies ring has fewer than 3 vertices" ) );
      RingBuild rb;
      const int n = ring.size();
      for ( int i = 0; i + 1 < n; ++i )
      {
        const int u = nodeFor( ring.at( i ) );
        const int v = nodeFor( ring.at( i + 1 ) );
        if ( u == v )
          continue;
        rb.edges.append( DirEdge{ u, v, -1 } );
      }
      if ( rb.edges.isEmpty() )
        throw QgsProcessingException( QStringLiteral( "facies ring collapsed while noding" ) );
      face.rings.append( rb );
    }
    if ( face.rings.isEmpty() )
      throw QgsProcessingException( QStringLiteral( "facies polygon has no rings" ) );
    builds.append( face );
  }

  struct Use
  {
    int face = -1;
    int ring = -1;
    int edge = -1;
  };
  QHash<EKey, QVector<Use>> uses;
  for ( int f = 0; f < builds.size(); ++f )
  {
    for ( int r = 0; r < builds.at( f ).rings.size(); ++r )
    {
      const QVector<DirEdge> &edges = builds.at( f ).rings.at( r ).edges;
      for ( int e = 0; e < edges.size(); ++e )
        uses[EKey::make( edges.at( e ).u, edges.at( e ).v )].append( Use{ f, r, e } );
    }
  }
  for ( auto it = uses.constBegin(); it != uses.constEnd(); ++it )
  {
    if ( it.value().size() > 2 )
      throw QgsProcessingException( QStringLiteral( "non-manifold facies boundary" ) );
  }
  for ( int f = 0; f < builds.size(); ++f )
  {
    for ( int r = 0; r < builds[f].rings.size(); ++r )
    {
      QVector<DirEdge> &edges = builds[f].rings[r].edges;
      for ( int e = 0; e < edges.size(); ++e )
      {
        const QVector<Use> &u = uses.value( EKey::make( edges.at( e ).u, edges.at( e ).v ) );
        for ( const Use &o : u )
        {
          if ( o.face != f )
          {
            edges[e].neighbor = o.face;
            break;
          }
        }
      }
    }
  }

  QHash<EKey, int> edgeToArc;
  // 两侧环的起点可能落在同一共享链的不同位置。所有环起点及拓扑分叉点
  // 都须切断弧，否则另一侧从弧中途进入时会引用整弧，重建出自交的大背景面。
  QSet<int> junctions;
  QVector<int> degree(g.nodes.size(), 0);
  for (auto it = uses.cbegin(); it != uses.cend(); ++it) {
    ++degree[it.key().a]; ++degree[it.key().b];
  }
  for (int i = 0; i < degree.size(); ++i)
    if (degree[i] != 2) junctions.insert(i);
  for (const auto &face : builds)
    for (const auto &ring : face.rings)
      junctions.insert(ring.edges.first().u);
  for ( const FaceBuild &face : builds )
  {
    FaceGraph fg;
    fg.code = face.code;
    for ( int r = 0; r < face.rings.size(); ++r )
    {
      const QVector<DirEdge> &edges = face.rings.at( r ).edges;
      RingRef ref;
      int i = 0;
      int guard = 0;
      while ( i < edges.size() )
      {
        if ( ++guard > edges.size() + 2 )
          throw QgsProcessingException( QStringLiteral( "boundary ring did not progress" ) );
        const EKey key = EKey::make( edges.at( i ).u, edges.at( i ).v );
        if ( edgeToArc.contains( key ) )
        {
          const int arcId = edgeToArc.value( key );
          const bool rev = !arcGoes( g.arcs.at( arcId ), edges.at( i ).u, edges.at( i ).v );
          int j = i;
          while ( j + 1 < edges.size() &&
                  edgeToArc.value( EKey::make( edges.at( j + 1 ).u, edges.at( j + 1 ).v ), -2 ) == arcId )
            ++j;
          ref.seq.append( OrientedArc{ arcId, rev } );
          i = j + 1;
        }
        else
        {
          const int neigh = edges.at( i ).neighbor;
          int j = i;
          while ( j + 1 < edges.size() && edges.at( j + 1 ).neighbor == neigh &&
                  !junctions.contains(edges.at(j).v) &&
                  !edgeToArc.contains( EKey::make( edges.at( j + 1 ).u, edges.at( j + 1 ).v ) ) )
            ++j;
          Arc arc;
          arc.exterior = neigh == -1;
          arc.ix.append( edges.at( i ).u );
          const int arcId = g.arcs.size();
          for ( int t = i; t <= j; ++t )
          {
            if ( arc.ix.isEmpty() || arc.ix.last() != edges.at( t ).v )
              arc.ix.append( edges.at( t ).v );
            edgeToArc.insert( EKey::make( edges.at( t ).u, edges.at( t ).v ), arcId );
          }
          if ( arc.ix.size() < 2 )
            throw QgsProcessingException( QStringLiteral( "boundary arc has fewer than 2 nodes" ) );
          g.arcs.append( arc );
          ref.seq.append( OrientedArc{ arcId, false } );
          i = j + 1;
        }
      }
      if ( ref.seq.isEmpty() )
        throw QgsProcessingException( QStringLiteral( "boundary ring produced no arcs" ) );
      if ( r == 0 )
        fg.shell = ref;
      else
        fg.holes.append( ref );
    }
    g.faces.append( fg );
  }
  return g;
}

void collectConstraints( const QgsGeometry &g, QVector<QgsGeometry> &lines, QVector<QgsPointXY> &points )
{
  if ( g.isEmpty() )
    return;
  const Qgis::WkbType wkb = g.wkbType();
  if ( QgsWkbTypes::isMultiType( wkb ) || wkb == Qgis::WkbType::GeometryCollection )
  {
    const QVector<QgsGeometry> parts = g.asGeometryCollection();
    for ( const QgsGeometry &part : parts )
      collectConstraints( part, lines, points );
    return;
  }
  const Qgis::GeometryType type = QgsWkbTypes::geometryType( wkb );
  if ( type == Qgis::GeometryType::Point )
  {
    points.append( g.asPoint() );
    return;
  }
  if ( type == Qgis::GeometryType::Line )
  {
    lines.append( g );
    return;
  }
  if ( type == Qgis::GeometryType::Polygon )
  {
    const QgsPolygonXY poly = g.asPolygon();
    for ( const QgsPolylineXY &ring : poly )
    {
      if ( ring.size() >= 2 )
        lines.append( QgsGeometry::fromPolylineXY( ring ) );
    }
  }
}

QgsPolylineXY arcPoints( const Graph &g, const OrientedArc &oa )
{
  QgsPolylineXY pts;
  const Arc &arc = g.arcs.at( oa.arc );
  pts.reserve( arc.ix.size() );
  for ( int id : arc.ix )
    pts.append( g.nodes.at( id ).p );
  if ( oa.rev )
    std::reverse( pts.begin(), pts.end() );
  return pts;
}

// 弧级 Chaikin 切角平滑：共享边界在图里只有一份弧，两邻面重建出同一
// 折线，coverage 天然不破。开放弧端点（图斑连接点）钉死，只切内部顶点；
// 闭合弧（孤岛/孔洞环）按环整体切角。直弧切角位移为零则跳过，不徒增顶点。
// 返回平滑过的弧数。
int smoothArcs( Graph &g, int iterations )
{
  if ( iterations <= 0 )
    return 0;
  const double eps2 = g.qTol * g.qTol;
  int changed = 0;
  for ( Arc &arc : g.arcs )
  {
    if (arc.exterior) continue;
    QgsPolylineXY pts;
    pts.reserve( arc.ix.size() );
    for ( const int id : arc.ix )
      pts.append( g.nodes.at( id ).p );
    const bool closed = arc.ix.size() > 2 && arc.ix.first() == arc.ix.last();
    if ( closed )
      pts.removeLast(); // 环：尾点与首点重合，去掉避免重复切角
    if ( pts.size() < 3 )
      continue;

    QgsPolylineXY cur = pts;
    // PW-091：每个平滑点记来源原始线段号，偏差只对其邻域线段求距（O(m)）。
    QVector<int> origin( cur.size() );
    for ( int i = 0; i < origin.size(); ++i )
      origin[i] = closed ? i : std::min( i, static_cast<int>( pts.size() ) - 2 );
    for ( int it = 0; it < iterations; ++it )
    {
      QgsPolylineXY next;
      QVector<int> nextOrigin;
      nextOrigin.reserve( 2 * cur.size() );
      if ( closed )
      {
        const int m = cur.size();
        next.reserve( 2 * m );
        for ( int i = 0; i < m; ++i )
        {
          const QgsPointXY &a = cur.at( i );
          const QgsPointXY &b = cur.at( ( i + 1 ) % m );
          next.append( QgsPointXY( 0.75 * a.x() + 0.25 * b.x(),
                                   0.75 * a.y() + 0.25 * b.y() ) );
          next.append( QgsPointXY( 0.25 * a.x() + 0.75 * b.x(),
                                   0.25 * a.y() + 0.75 * b.y() ) );
          nextOrigin.append( origin.at( i ) );
          nextOrigin.append( origin.at( i ) );
        }
      }
      else
      {
        next.reserve( 2 * cur.size() - 2 );
        next.append( cur.first() );
        nextOrigin.append( origin.first() );
        for ( int i = 0; i + 1 < cur.size(); ++i )
        {
          const QgsPointXY &a = cur.at( i );
          const QgsPointXY &b = cur.at( i + 1 );
          next.append( QgsPointXY( 0.75 * a.x() + 0.25 * b.x(),
                                   0.75 * a.y() + 0.25 * b.y() ) );
          next.append( QgsPointXY( 0.25 * a.x() + 0.75 * b.x(),
                                   0.25 * a.y() + 0.75 * b.y() ) );
          nextOrigin.append( origin.at( i ) );
          nextOrigin.append( origin.at( i ) );
        }
        next.append( cur.last() );
        nextOrigin.append( origin.last() );
      }
      cur = next;
      origin = nextOrigin;
    }

    // 位移量化阈值以内 = 全直弧，写回只徒增顶点。
    // PW-091：原实现每点对整条弧做 GEOS distance，O(32·m²)。Chaikin 点总落在
    // 来源线段附近，只对来源 ±kWin 段求点-线段距离：子集最小距离 ≥ 真最小距离，
    // 是偏差的上界——误判只会多保留顶点，不会丢形状。
    const int nSeg = closed ? pts.size() : pts.size() - 1;
    constexpr int kWin = 3;
    auto segDist2 = [&]( const QgsPointXY &p, int sIdx ) {
      const QgsPointXY &a = pts.at( sIdx );
      const QgsPointXY &b = pts.at( ( sIdx + 1 ) % pts.size() );
      const double vx = b.x() - a.x(), vy = b.y() - a.y();
      const double len2 = vx * vx + vy * vy;
      double t = len2 > 0.0 ? ( ( p.x() - a.x() ) * vx + ( p.y() - a.y() ) * vy ) / len2 : 0.0;
      t = std::clamp( t, 0.0, 1.0 );
      const double dx = p.x() - ( a.x() + t * vx ), dy = p.y() - ( a.y() + t * vy );
      return dx * dx + dy * dy;
    };
    bool deviates = false;
    for ( int q = 0; q < cur.size() && !deviates; ++q )
    {
      double best = std::numeric_limits<double>::infinity();
      for ( int w = -kWin; w <= kWin; ++w )
      {
        int sIdx = origin.at( q ) + w;
        if ( closed )
          sIdx = ( ( sIdx % nSeg ) + nSeg ) % nSeg;
        else if ( sIdx < 0 || sIdx >= nSeg )
          continue;
        best = std::min( best, segDist2( cur.at( q ), sIdx ) );
      }
      deviates = best > eps2;
    }
    if ( !deviates )
      continue;

    // 平滑后自相交则回退原弧（不写回）。
    {
      QgsPolylineXY test = cur;
      if ( closed )
        test.append( cur.first() );
      if ( !QgsGeometry::fromPolylineXY( test ).isSimple() )
        continue;
    }

    QVector<int> ix;
    if ( closed )
    {
      for ( const QgsPointXY &p : cur )
      {
        g.nodes.append( Node{ p } );
        ix.append( g.nodes.size() - 1 );
      }
      ix.append( ix.first() );
    }
    else
    {
      ix.append( arc.ix.first() );
      for ( int i = 1; i + 1 < cur.size(); ++i )
      {
        g.nodes.append( Node{ cur.at( i ) } );
        ix.append( g.nodes.size() - 1 );
      }
      ix.append( arc.ix.last() );
    }
    arc.ix = ix;
    ++changed;
  }
  if ( changed == 0 )
    return 0;

  // 被替换掉的旧内部节点压缩掉，保持图整洁（conflate 的点吸附遍历全表）。
  QVector<int> remap( g.nodes.size(), -1 );
  QVector<Node> nodes;
  nodes.reserve( g.nodes.size() );
  for ( Arc &arc : g.arcs )
    for ( int &id : arc.ix )
    {
      int &r = remap[id];
      if ( r < 0 )
      {
        r = nodes.size();
        nodes.append( g.nodes.at( id ) );
      }
      id = r;
    }
  g.nodes = nodes;
  return changed;
}

QgsPolylineXY buildRing( const Graph &g, const RingRef &ring )
{
  QgsPolylineXY out;
  const double tol2 = g.qTol * g.qTol;
  for ( const OrientedArc &oa : ring.seq )
  {
    QgsPolylineXY pts = arcPoints( g, oa );
    if ( pts.isEmpty() )
      continue;
    if ( !out.isEmpty() && dist2( out.last(), pts.first() ) <= tol2 )
      pts.removeFirst();
    for ( const QgsPointXY &p : pts )
    {
      if ( !out.isEmpty() && dist2( out.last(), p ) <= tol2 )
        continue;
      out.append( p );
    }
  }
  if ( out.size() >= 2 && dist2( out.first(), out.last() ) > tol2 )
    out.append( out.first() );
  else if ( !out.isEmpty() )
    out.last() = out.first();
  return out;
}

QVector<CodedPoly> rebuildFaces( const Graph &g )
{
  QVector<CodedPoly> out;
  out.reserve( g.faces.size() );
  for ( const FaceGraph &face : g.faces )
  {
    const QgsPolylineXY shell = buildRing( g, face.shell );
    if ( shell.size() < 4 )
      throw QgsProcessingException( QStringLiteral( "rebuilt facies ring collapsed" ) );
    QgsPolygonXY poly;
    poly.append( shell );
    for ( const RingRef &hole : face.holes )
    {
      const QgsPolylineXY h = buildRing( g, hole );
      if ( h.size() >= 4 )
        poly.append( h );
    }
    QgsGeometry geom = QgsGeometry::fromPolygonXY( poly );
    if ( geom.isEmpty() )
      throw QgsProcessingException( QStringLiteral( "rebuilt facies polygon is empty" ) );
    out.append( CodedPoly{ geom, face.code } );
  }
  return out;
}

int conflateArcs( Graph &g, const QVector<QgsGeometry> &lines, const QVector<QgsPointXY> &points,
                  double snapTol, double angleTolDeg )
{
  if ( !( snapTol > 0.0 ) )
    return 0;
  const double snap2 = snapTol * snapTol;
  int changed = 0;

  // M1：外圈/NoData 边界（arc.exterior）承诺固定（见 Arc 注释与 SIMPLIFY 说明），
  // 旧实现吸附时照样替换外圈弧、移动外圈节点，使覆盖范围被切缩/外扩，
  // checkFootprint 随即整次失败。外圈弧不替换；外圈上的节点只允许沿外圈
  // 直线段滑动（两侧外圈邻点与本点共线、目标落在两邻点连线段上）——此时
  // 覆盖范围不变（如栅格外边上的内部分界端点）；否则不动。
  std::vector<std::vector<int>> exteriorNbrs( std::size_t( g.nodes.size() ) );
  for ( const Arc &arc : g.arcs )
  {
    if ( !arc.exterior )
      continue;
    for ( int i = 0; i < arc.ix.size(); ++i )
    {
      auto &nb = exteriorNbrs[std::size_t( arc.ix[i] )];
      for ( int j : { i - 1, i + 1 } )
        if ( j >= 0 && j < arc.ix.size() && arc.ix[j] != arc.ix[i] &&
             std::find( nb.begin(), nb.end(), arc.ix[j] ) == nb.end() )
          nb.push_back( arc.ix[j] );
    }
  }
  const auto isPinned = [&]( int id ) {
    return id >= 0 && std::size_t( id ) < exteriorNbrs.size() && !exteriorNbrs[std::size_t( id )].empty();
  };
  const auto canMove = [&]( int id, const QgsPointXY &target ) {
    if ( !isPinned( id ) )
      return true;
    const auto &nb = exteriorNbrs[std::size_t( id )];
    if ( nb.size() != 2 )
      return false;
    const QgsPointXY &pa = g.nodes[nb[0]].p, &pb = g.nodes[nb[1]].p, &pc = g.nodes[id].p;
    const double ux = pb.x() - pa.x(), uy = pb.y() - pa.y();
    const double len2 = ux * ux + uy * uy;
    if ( !( len2 > 0 ) )
      return false;
    const double eps = 1e-9 * std::sqrt( len2 );
    const auto offLine = [&]( const QgsPointXY &q ) {
      return std::fabs( ux * ( q.y() - pa.y() ) - uy * ( q.x() - pa.x() ) ) / std::sqrt( len2 );
    };
    if ( offLine( pc ) > eps || offLine( target ) > eps )
      return false;
    const double t = ( ( target.x() - pa.x() ) * ux + ( target.y() - pa.y() ) * uy ) / len2;
    return t > 0.0 && t < 1.0;
  };

  auto moveNode = [&]( int id, const QgsPointXY &target ) {
    if ( canMove( id, target ) && dist2( g.nodes[id].p, target ) <= snap2 )
      g.nodes[id].p = target;
  };

  for ( Arc &arc : g.arcs )
  {
    if ( arc.exterior )
      continue;
    if ( arc.ix.size() < 2 )
      continue;
    const int first = arc.ix.first();
    const int last = arc.ix.last();
    if ( first == last )
      continue; // a closed island outline is not a replaceable span
    const QgsPointXY a = g.nodes.at( first ).p;
    const QgsPointXY b = g.nodes.at( last ).p;
    if ( dist2( a, b ) <= 1e-18 )
      continue;
    const double arcAngle = std::atan2( b.y() - a.y(), b.x() - a.x() );

    QgsPolylineXY current;
    current.reserve( arc.ix.size() );
    for ( int id : arc.ix )
      current.append( g.nodes.at( id ).p );
    const QgsGeometry *best = nullptr;
    double bestMax = snapTol;
    for ( const QgsGeometry &line : lines )
    {
      double maxD = 0.0;
      for ( const QgsPointXY &p : current )
        maxD = std::max( maxD, line.distance( QgsGeometry::fromPointXY( p ) ) );
      if ( maxD > snapTol || maxD > bestMax )
        continue;
      const QgsPointXY mid = current.at( current.size() / 2 );
      const double along = line.lineLocatePoint( QgsGeometry::fromPointXY( mid ) );
      if ( along < 0.0 )
        continue;
      // R3-10：切向探针步长相对化（旧式固定 ±1e-3 在地理/大坐标下要么远小于
      // 双精度分辨率、要么跨过折点）。取 snapTol 的 1%，并不超过线长的 1%。
      const double probe = std::max( 1e-12, std::min( 0.01 * snapTol, 0.01 * line.length() ) );
      const QgsGeometry p0 = line.interpolate( std::max( 0.0, along - probe ) );
      const QgsGeometry p1 = line.interpolate( along + probe );
      if ( p0.isEmpty() || p1.isEmpty() )
        continue;
      const QgsPointXY q0 = p0.asPoint();
      const QgsPointXY q1 = p1.asPoint();
      const double cang = std::atan2( q1.y() - q0.y(), q1.x() - q0.x() );
      if ( undirectedDiffDeg( arcAngle, cang ) > angleTolDeg )
        continue;
      best = &line;
      bestMax = maxD;
    }
    if ( !best )
      continue;

    const double da = best->lineLocatePoint( QgsGeometry::fromPointXY( a ) );
    const double db = best->lineLocatePoint( QgsGeometry::fromPointXY( b ) );
    if ( da < 0.0 || db < 0.0 )
      continue;
    const QgsCurve *curve = qgsgeometry_cast<const QgsCurve *>( best->constGet() );
    if ( !curve )
      continue;
    std::unique_ptr<QgsCurve> sub( curve->curveSubstring( std::min( da, db ), std::max( da, db ) ) );
    if ( !sub )
      continue;
    std::unique_ptr<QgsAbstractGeometry> line( sub->curveToLine() );
    QgsGeometry subGeom( std::move( line ) );
    QgsPolylineXY sp = subGeom.asPolyline();
    if ( sp.size() < 2 )
      continue;
    if ( da > db )
      std::reverse( sp.begin(), sp.end() );
    if ( dist2( sp.first(), sp.last() ) <= 1e-18 )
      continue;

    if ( dist2( a, sp.first() ) <= snap2 && canMove( first, sp.first() ) )
      moveNode( first, sp.first() );
    else
      sp.first() = g.nodes.at( first ).p;
    if ( dist2( b, sp.last() ) <= snap2 && canMove( last, sp.last() ) )
      moveNode( last, sp.last() );
    else
      sp.last() = g.nodes.at( last ).p;

    QVector<int> ix;
    ix.append( first );
    for ( int i = 1; i + 1 < sp.size(); ++i )
    {
      g.nodes.append( Node{ sp.at( i ) } );
      ix.append( g.nodes.size() - 1 );
    }
    ix.append( last );
    arc.ix = ix;
    ++changed;
  }

  for ( const QgsPointXY &pt : points )
  {
    int best = -1;
    double bestD = snap2;
    for ( int i = 0; i < g.nodes.size(); ++i )
    {
      const double d = dist2( g.nodes.at( i ).p, pt );
      if ( d <= bestD )
      {
        bestD = d;
        best = i;
      }
    }
    if ( best < 0 || !canMove( best, pt ) )
      continue;
    bool collapses = false;
    for ( const Arc &arc : g.arcs )
    {
      for ( int i = 0; i < arc.ix.size(); ++i )
      {
        if ( arc.ix.at( i ) != best )
          continue;
        if ( i > 0 && dist2( g.nodes.at( arc.ix.at( i - 1 ) ).p, pt ) <= 1e-18 )
          collapses = true;
        if ( i + 1 < arc.ix.size() && dist2( g.nodes.at( arc.ix.at( i + 1 ) ).p, pt ) <= 1e-18 )
          collapses = true;
      }
    }
    if ( collapses )
      continue;
    g.nodes[best].p = pt;
    ++changed;
  }
  return changed;
}

// GEOS coverage checks require identical edge vertices, not merely collinear
// overlap. A T-junction leaves one long edge against two pieces; noding splits
// that edge so both faces share the same arc.
QVector<CodedPoly> nodeSharedEdges( const QVector<CodedPoly> &polys )
{
  QVector<QgsGeometry> lines;
  for ( const CodedPoly &poly : polys )
  {
    if (!poly.geom.isGeosValid())
      throw QgsProcessingException(QStringLiteral("invalid facies %1 before boundary noding; refusing to drop coverage").arg(poly.code));
    const QgsPolygonXY rings = poly.geom.asPolygon();
    if ( rings.isEmpty() )
    {
      throw QgsProcessingException(
          QStringLiteral( "cannot node a non-polygon facies part (wkb %1)" )
              .arg( static_cast<int>( poly.geom.wkbType() ) ) );
    }
    for ( const QgsPolylineXY &ring : rings )
    {
      if ( ring.size() >= 2 )
        lines.append( QgsGeometry::fromPolylineXY( ring ) );
    }
  }
  if ( lines.isEmpty() )
    throw QgsProcessingException( QStringLiteral( "facies polygons have no boundary lines" ) );

  const QgsGeometry noded = QgsGeometry::unaryUnion( lines );
  if ( noded.isEmpty() )
    throw QgsProcessingException( QStringLiteral( "failed to node facies boundaries" ) );
  const QgsGeometry rebuilt = QgsGeometry::polygonize( { noded } );
  if ( rebuilt.isEmpty() )
    throw QgsProcessingException( QStringLiteral( "failed to rebuild polygons from noded boundaries" ) );

  QVector<QgsGeometry> pieces;
  if ( QgsWkbTypes::geometryType( rebuilt.wkbType() ) == Qgis::GeometryType::Polygon &&
       !QgsWkbTypes::isMultiType( rebuilt.wkbType() ) )
  {
    pieces.append( rebuilt );
  }
  else
  {
    pieces = rebuilt.asGeometryCollection();
  }

  QHash<int, QVector<QgsGeometry>> byCode;
  for ( const QgsGeometry &piece : pieces )
  {
    if ( piece.isEmpty() || QgsWkbTypes::geometryType( piece.wkbType() ) != Qgis::GeometryType::Polygon )
      continue;
    int code = 0;
    double bestArea = 0.0;
    bool found = false;
    for ( const CodedPoly &src : polys )
    {
      const double area = piece.intersection( src.geom ).area();
      if ( area > bestArea )
      {
        bestArea = area;
        code = src.code;
        found = true;
      }
    }
    if ( !found || !( bestArea > 0.0 ) )
      continue;
    byCode[code].append( piece );
  }

  QVector<CodedPoly> out;
  // 成果要素序必须确定性：QHash 迭代序随进程哈希种子漂移，同输入两次
  // 转面会得到不同图斑序（fid 归属随之漂移）。
  auto codeOrder = byCode.keys();
  std::sort( codeOrder.begin(), codeOrder.end() );
  for ( const int code : codeOrder )
  {
    const QVector<QgsGeometry> &geoms = byCode[code];
    const QgsGeometry merged = geoms.size() == 1 ? geoms.at( 0 )
                                                  : QgsGeometry::unaryUnion( geoms );
    if ( merged.isEmpty() )
      throw QgsProcessingException( QStringLiteral( "failed to dissolve noded facies %1" ).arg( code ) );
    collectPolygons( merged, code, out );
  }
  if ( out.isEmpty() )
    throw QgsProcessingException( QStringLiteral( "noded boundaries produced no facies polygons" ) );
  return out;
}

} // namespace paleo::facies_polygonize_detail

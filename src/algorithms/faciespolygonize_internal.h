// 层：数据
#pragma once

// PR-2.4：faciespolygonize.cpp（1667 行）拆 TU 的跨 TU 共享声明。
// 原匿名 namespace 内的覆盖图类型（CodedPoly / Graph / 弧段键）与几何小工具
// 移入 paleo::facies_polygonize_detail；边界图构建、弧段平滑、约束贴合与
// 共享边节点化的定义移到 faciespolygonize_graph.cpp。函数体逐字搬迁。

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

namespace paleo::facies_polygonize_detail
{


constexpr int kNodata = -9999;
constexpr double kPi = 3.14159265358979323846;

struct CodedPoly
{
  QgsGeometry geom;
  int code = 0;
};

struct Node
{
  QgsPointXY p;
};

struct Arc
{
  QVector<int> ix;
  bool exterior = false; // 有效区外圈/NoData 边界固定，避免切角缩小覆盖范围
};

struct OrientedArc
{
  int arc = -1;
  bool rev = false;
};

struct RingRef
{
  QVector<OrientedArc> seq;
};

struct FaceGraph
{
  int code = 0;
  RingRef shell;
  QVector<RingRef> holes;
};

struct NKey
{
  qint64 x = 0;
  qint64 y = 0;
  bool operator==( const NKey &o ) const { return x == o.x && y == o.y; }
};

struct EKey
{
  int a = 0;
  int b = 0;
  static EKey make( int u, int v )
  {
    if ( u > v )
      std::swap( u, v );
    return { u, v };
  }
  bool operator==( const EKey &o ) const { return a == o.a && b == o.b; }
};

inline size_t qHash( const NKey &k, size_t seed = 0 ) noexcept
{
  return qHashMulti( seed, k.x, k.y );
}

inline size_t qHash( const EKey &k, size_t seed = 0 ) noexcept
{
  return qHashMulti( seed, k.a, k.b );
}

inline double dist2( const QgsPointXY &a, const QgsPointXY &b )
{
  const double dx = a.x() - b.x();
  const double dy = a.y() - b.y();
  return dx * dx + dy * dy;
}

inline double undirectedDiffDeg( double a, double b )
{
  return std::fabs( std::remainder( a - b, kPi ) ) * 180.0 / kPi;
}

inline void collectPolygons( const QgsGeometry &g, int code, QVector<CodedPoly> &out )
{
  if ( g.isEmpty() )
    return;
  const Qgis::WkbType wkb = g.wkbType();
  if ( QgsWkbTypes::geometryType( wkb ) != Qgis::GeometryType::Polygon )
    return;
  if ( QgsWkbTypes::isMultiType( wkb ) )
  {
    const QVector<QgsGeometry> parts = g.asGeometryCollection();
    for ( const QgsGeometry &part : parts )
      collectPolygons( part, code, out );
    return;
  }
  out.append( CodedPoly{ g, code } );
}

struct Graph
{
  QVector<Node> nodes;
  QVector<Arc> arcs;
  QVector<FaceGraph> faces;
  double qTol = 1e-8;
};
bool arcGoes( const Arc &arc, int u, int v );
Graph buildBoundaryGraph( const QVector<CodedPoly> &polys, double qTol );
void collectConstraints( const QgsGeometry &g, QVector<QgsGeometry> &lines, QVector<QgsPointXY> &points );
QgsPolylineXY arcPoints( const Graph &g, const OrientedArc &oa );
int smoothArcs( Graph &g, int iterations );
QgsPolylineXY buildRing( const Graph &g, const RingRef &ring );
QVector<CodedPoly> rebuildFaces( const Graph &g );
int conflateArcs( Graph &g, const QVector<QgsGeometry> &lines, const QVector<QgsPointXY> &points,
                  double snapTol, double angleTolDeg );
QVector<CodedPoly> nodeSharedEdges( const QVector<CodedPoly> &polys );

} // namespace paleo::facies_polygonize_detail

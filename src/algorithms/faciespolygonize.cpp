// 层：数据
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

using namespace paleo::facies_polygonize_detail;

namespace
{

void canceled( QgsProcessingFeedback *feedback )
{
  if ( feedback && feedback->isCanceled() )
    throw QgsProcessingException( QStringLiteral( "Canceled" ) );
}

// 3×3 majority (mode) filter: each cell adopts the modal code of its 3×3
// neighborhood, self included. Ties keep the current code (no oscillation);
// nodata cells never change and never cast votes, so holes cannot swallow
// facies and facies cannot bleed into holes. Returns changed cells.
int smoothMajority( QVector<int> &grid, int cols, int rows )
{
  QVector<int> next( grid );
  int changed = 0;
  QHash<int, int> counts;
  for ( int y = 0; y < rows; ++y )
  {
    for ( int x = 0; x < cols; ++x )
    {
      const int i = y * cols + x;
      if ( grid.at( i ) == kNodata )
        continue;
      counts.clear();
      for ( int dy = -1; dy <= 1; ++dy )
      {
        for ( int dx = -1; dx <= 1; ++dx )
        {
          const int nx = x + dx, ny = y + dy;
          if ( nx < 0 || ny < 0 || nx >= cols || ny >= rows )
            continue;
          const int v = grid.at( ny * cols + nx );
          if ( v != kNodata )
            ++counts[v];
        }
      }
      // FB-001：并列裁决与 GeologicalSmoothing 同口径——最高计数胜；并列
      // 保持中心码；挑战者之间并列取数值更小的码。原实现的「先遍历到者胜」
      // 由 QHash 迭代序决定（Qt 6.8 每进程随机种子、应用未钉种子），同一
      // 输入栅格跨进程会产出不同图斑/PROVENANCE——与本文件边界图/合链
      // 两处的键排序钉死同一纪律。
      const int center = grid.at( i );
      int best = center;
      int bestCount = counts.value( center, 0 );
      for ( auto it = counts.cbegin(); it != counts.cend(); ++it )
      {
        if ( it.value() > bestCount ||
             ( it.value() == bestCount && best != center && it.key() < best ) )
        {
          best = it.key();
          bestCount = it.value();
        }
      }
      next[i] = best;
      if ( best != grid.at( i ) )
        ++changed;
    }
  }
  std::swap( grid, next );
  return changed;
}


QVector<CodedPoly> simplifyCoverage( const QVector<CodedPoly> &polys, double tolerance )
{
  if ( !( tolerance > 0.0 ) || polys.isEmpty() )
    return polys;
  QVector<QgsGeometry> geoms;
  geoms.reserve( polys.size() );
  for ( const CodedPoly &p : polys )
    geoms.append( p.geom );
  const QgsGeometry coll = QgsGeometry::collectGeometry( geoms );
  QgsGeometry simplified;
  try
  {
    simplified = coll.simplifyCoverageVW( tolerance, true );
  }
  catch ( const QgsException &e )
  {
    throw QgsProcessingException(
        QStringLiteral( "coverage simplify failed: %1" ).arg( e.what() ) );
  }
  if ( simplified.isEmpty() )
    throw QgsProcessingException( QStringLiteral( "coverage simplify returned an empty geometry" ) );

  QVector<QgsGeometry> parts;
  if ( polys.size() == 1 &&
       QgsWkbTypes::geometryType( simplified.wkbType() ) == Qgis::GeometryType::Polygon &&
       !QgsWkbTypes::isMultiType( simplified.wkbType() ) )
  {
    parts.append( simplified );
  }
  else
  {
    parts = simplified.asGeometryCollection();
  }
  if ( parts.size() != polys.size() )
  {
    throw QgsProcessingException(
        QStringLiteral( "coverage simplify changed the polygon count from %1 to %2" )
            .arg( polys.size() )
            .arg( parts.size() ) );
  }

  QVector<bool> used( polys.size(), false );
  QVector<CodedPoly> out;
  out.reserve( parts.size() );
  for ( const QgsGeometry &s : parts )
  {
    int best = -1;
    double bestArea = 0.0;
    for ( int i = 0; i < polys.size(); ++i )
    {
      if ( used.at( i ) )
        continue;
      const double area = s.intersection( polys.at( i ).geom ).area();
      if ( area > bestArea )
      {
        bestArea = area;
        best = i;
      }
    }
    if ( best < 0 )
    {
      throw QgsProcessingException(
          QStringLiteral( "coverage simplify produced a polygon that overlaps no input face" ) );
    }
    used[best] = true;
    out.append( CodedPoly{ s, polys.at( best ).code } );
  }
  return out;
}

QgsGeometry coverageFootprint(const QVector<CodedPoly> &polys)
{
  QVector<QgsGeometry> geometries;
  for (const auto &poly : polys) geometries.append(poly.geom);
  auto footprint = QgsGeometry::unaryUnion(geometries);
  if (footprint.isEmpty() || !footprint.lastError().isEmpty())
    throw QgsProcessingException(QStringLiteral("cannot determine facies coverage footprint: %1").arg(footprint.lastError()));
  return footprint;
}

double checkFootprint(const QgsGeometry &expected, const QgsGeometry &actual, double cellArea)
{
  const auto difference = expected.symDifference(actual);
  if (!difference.lastError().isEmpty())
    throw QgsProcessingException(QStringLiteral("facies footprint comparison failed: %1").arg(difference.lastError()));
  const double changed = difference.area();
  const double tolerance = std::max(cellArea * 1e-6, expected.area() * 1e-10);
  if (!std::isfinite(changed) || changed > tolerance)
    throw QgsProcessingException(QStringLiteral("facies coverage changed by %1 map units squared (expected %2, actual %3); refusing incomplete output")
        .arg(changed, 0, 'g', 12).arg(expected.area(), 0, 'g', 12).arg(actual.area(), 0, 'g', 12));
  return changed;
}

void checkCoverage( const QVector<CodedPoly> &polys, double gapWidth )
{
  if ( polys.isEmpty() )
    throw QgsProcessingException( QStringLiteral( "facies polygonize produced no polygons" ) );
  QVector<QgsGeometry> geoms;
  geoms.reserve( polys.size() );
  for ( const CodedPoly &p : polys )
    geoms.append( p.geom );
  const QgsGeometry coll = QgsGeometry::collectGeometry( geoms );
  QgsGeometry invalid;
  Qgis::CoverageValidityResult validity = Qgis::CoverageValidityResult::Error;
  try
  {
    validity = coll.validateCoverage( gapWidth, &invalid );
  }
  catch ( const QgsException &e )
  {
    throw QgsProcessingException(
        QStringLiteral( "coverage validation failed: %1" ).arg( e.what() ) );
  }
  if ( validity != Qgis::CoverageValidityResult::Valid )
  {
    throw QgsProcessingException(
        QStringLiteral( "facies polygons do not form a gap-free coverage (%1) %2" )
            .arg( static_cast<int>( validity ) )
            .arg( invalid.isEmpty() ? QString() : invalid.asWkt().left( 240 ) ) );
  }
}

QVector<CodedPoly> polygonizeGrid( const QVector<int> &grid, int cols, int rows,
                                   const double gt[6], const QString &wkt )
{
  GDALDriverH memDrv = GDALGetDriverByName( "MEM" );
  if ( !memDrv )
    throw QgsProcessingException( QStringLiteral( "GDAL MEM driver is not available" ) );
  GDALDatasetH mem = GDALCreate( memDrv, "", cols, rows, 1, GDT_Int32, nullptr );
  if ( !mem )
    throw QgsProcessingException( QStringLiteral( "cannot create in-memory classified raster" ) );
  GDALSetGeoTransform( mem, const_cast<double *>( gt ) );
  if ( !wkt.isEmpty() )
    GDALSetProjection( mem, wkt.toUtf8().constData() );
  GDALRasterBandH band = GDALGetRasterBand( mem, 1 );
  GDALSetRasterNoDataValue( band, kNodata );
  if ( GDALRasterIO( band, GF_Write, 0, 0, cols, rows, const_cast<int *>( grid.constData() ),
                     cols, rows, GDT_Int32, 0, 0 ) != CE_None )
  {
    GDALClose( mem );
    throw QgsProcessingException( QStringLiteral( "failed to write classified raster" ) );
  }
  if ( GDALCreateMaskBand( band, 0 ) != CE_None )
  {
    GDALClose( mem );
    throw QgsProcessingException( QStringLiteral( "failed to create polygonize mask" ) );
  }
  GDALRasterBandH mask = GDALGetMaskBand( band );
  QVector<quint8> maskPx( grid.size() );
  bool any = false;
  for ( int i = 0; i < grid.size(); ++i )
  {
    maskPx[i] = grid.at( i ) == kNodata ? 0 : 255;
    any = any || maskPx[i] != 0;
  }
  if ( !any )
  {
    GDALClose( mem );
    throw QgsProcessingException( QStringLiteral( "raster has no classified cells" ) );
  }
  if ( GDALRasterIO( mask, GF_Write, 0, 0, cols, rows, maskPx.data(), cols, rows, GDT_Byte, 0, 0 ) != CE_None )
  {
    GDALClose( mem );
    throw QgsProcessingException( QStringLiteral( "failed to write polygonize mask" ) );
  }

  OGRSpatialReferenceH srs = nullptr;
  if ( !wkt.isEmpty() )
  {
    srs = OSRNewSpatialReference( nullptr );
    QByteArray wkb = wkt.toUtf8();
    char *ptr = wkb.data();
    if ( OSRImportFromWkt( srs, &ptr ) != OGRERR_NONE )
    {
      OSRDestroySpatialReference( srs );
      srs = nullptr;
    }
    else
    {
      OSRSetAxisMappingStrategy( srs, OAMS_TRADITIONAL_GIS_ORDER );
    }
  }
  OGRSFDriverH ogrDrv = OGRGetDriverByName( "Memory" );
  OGRDataSourceH ods = ogrDrv ? OGR_Dr_CreateDataSource( ogrDrv, "mem", nullptr ) : nullptr;
  if ( !ods )
  {
    if ( srs )
      OSRDestroySpatialReference( srs );
    GDALClose( mem );
    throw QgsProcessingException( QStringLiteral( "cannot create memory polygon layer" ) );
  }
  OGRLayerH layer = OGR_DS_CreateLayer( ods, "polygonized", srs, wkbPolygon, nullptr );
  OGRFieldDefnH fld = OGR_Fld_Create( "value", OFTInteger );
  OGR_L_CreateField( layer, fld, TRUE );
  OGR_Fld_Destroy( fld );
  const CPLErr perr = GDALPolygonize( band, mask, layer, 0, nullptr, nullptr, nullptr );
  GDALClose( mem );
  if ( perr != CE_None )
  {
    OGR_DS_Destroy( ods );
    if ( srs )
      OSRDestroySpatialReference( srs );
    throw QgsProcessingException( QStringLiteral( "GDALPolygonize failed: %1" )
                                      .arg( QString::fromUtf8( CPLGetLastErrorMsg() ) ) );
  }

  QHash<int, QVector<QgsGeometry>> byCode;
  OGR_L_ResetReading( layer );
  while ( OGRFeatureH feat = OGR_L_GetNextFeature( layer ) )
  {
    const int code = OGR_F_GetFieldAsInteger( feat, 0 );
    OGRGeometryH og = OGR_F_GetGeometryRef( feat );
    if ( og )
    {
      char *wktPtr = nullptr;
      if ( OGR_G_ExportToWkt( og, &wktPtr ) == OGRERR_NONE && wktPtr )
      {
        QgsGeometry geom = QgsGeometry::fromWkt( QString::fromUtf8( wktPtr ) );
        CPLFree( wktPtr );
        if ( !geom.isEmpty() )
          byCode[code].append( geom );
      }
    }
    OGR_F_Destroy( feat );
  }
  OGR_DS_Destroy( ods );
  if ( srs )
    OSRDestroySpatialReference( srs );

  QVector<CodedPoly> polys;
  // 成果要素序必须确定性：QHash 迭代序随进程哈希种子漂移，同输入两次
  // 转面会得到不同图斑序（fid 归属随之漂移）。
  auto codeOrder = byCode.keys();
  std::sort( codeOrder.begin(), codeOrder.end() );
  for ( const int code : codeOrder )
  {
    const QVector<QgsGeometry> &geoms = byCode[code];
    QgsGeometry merged = geoms.size() == 1 ? geoms.at( 0 )
                                            : QgsGeometry::unaryUnion( geoms );
    if ( merged.isEmpty() )
      throw QgsProcessingException( QStringLiteral( "dissolve failed for facies %1" ).arg( code ) );
    collectPolygons( merged, code, polys );
  }
  if ( polys.isEmpty() )
    throw QgsProcessingException( QStringLiteral( "polygonize produced no facies polygons" ) );
  return polys;
}

// 临时产物清理（含 GPKG 的 -wal/-shm 伴生文件）。
void removeGpkgStaging( const QString &staging )
{
  QFile::remove( staging );
  QFile::remove( staging + QStringLiteral( "-wal" ) );
  QFile::remove( staging + QStringLiteral( "-shm" ) );
}

// 写成功后把临时产物换成正式产物。旧产物先改名 .bak，staging rename 成功后再
// 删 .bak；rename 失败时把 .bak 改回原名——不能先 remove(正式) 再 rename，
// 那个窗口内新旧两失（同 factorcontour #74 / geostatrasterio #73 口径）。
void commitStagingGpkg( const QString &staging, const QString &path )
{
  const QString backup = path + QStringLiteral( ".bak" );
  QFile::remove( backup );
  const bool hadOutput = QFile::exists( path );
  if ( hadOutput && !QFile::rename( path, backup ) )
  {
    removeGpkgStaging( staging );
    throw QgsProcessingException( QStringLiteral( "cannot move existing output aside: %1" )
                                      .arg( path ) );
  }
  if ( !QFile::rename( staging, path ) )
  {
    if ( hadOutput )
      QFile::rename( backup, path ); // 回滚：旧产物还原
    removeGpkgStaging( staging );
    throw QgsProcessingException( QStringLiteral( "cannot move facies polygons into place: %1" )
                                      .arg( path ) );
  }
  QFile::remove( backup );
  removeGpkgStaging( backup );
}

QVector<int> decodeFaciesGrid( const QVector<float> &raw, bool hasNd, double nd )
{
  QVector<int> grid( raw.size() );
  for ( int i = 0; i < raw.size(); ++i )
  {
    const float v = raw.at( i );
    if ( std::isnan( v ) || ( hasNd && v == static_cast<float>( nd ) ) ) // #165：float 口径
      grid[i] = kNodata;
    else if ( !std::isfinite( v ) )
      throw QgsProcessingException( QStringLiteral( "input raster contains non-finite value at cell %1" ).arg( i ) );
    else
    {
      const double rounded = std::lround( static_cast<double>( v ) );
      if ( rounded < static_cast<double>( std::numeric_limits<int>::min() ) ||
           rounded > static_cast<double>( std::numeric_limits<int>::max() ) )
        throw QgsProcessingException( QStringLiteral( "input raster value out of int32 range at cell %1: %2" ).arg( i ).arg( rounded ) );
      const int code = static_cast<int>( rounded );
      grid[i] = code == kNodata ? kNodata : code;
    }
  }
  return grid;
}

void writeGpkg( const QString &path, const QVector<CodedPoly> &polys, const QString &wkt,
                const QString &provenance, const QHash<int, std::pair<double, bool>> valueBounds[2] = nullptr )
{
  // 先写同目录临时路径，全部成功后才替换正式产物。旧式在正式路径上直接
  // GDALCreate（先删旧文件），WKT 编码失败/CreateFeature 失败只 GDALClose 后
  // 抛异常——OUTPUT 留下截断的半成品 GPKG，而此前的旧输出已被删（部分写 +
  // 失败后状态残留）。
  const QString staging = path + QStringLiteral( ".tmp" );
  removeGpkgStaging( staging );
  GDALDriverH drv = GDALGetDriverByName( "GPKG" );
  if ( !drv )
    throw QgsProcessingException( QStringLiteral( "GPKG driver is not available" ) );
  GDALDatasetH ds = GDALCreate( drv, staging.toUtf8().constData(), 0, 0, 0, GDT_Unknown, nullptr );
  if ( !ds )
  {
    removeGpkgStaging( staging );
    throw QgsProcessingException( QStringLiteral( "cannot create %1: %2" )
                                      .arg( path, QString::fromUtf8( CPLGetLastErrorMsg() ) ) );
  }
  OGRSpatialReferenceH srs = nullptr;
  if ( !wkt.isEmpty() )
  {
    srs = OSRNewSpatialReference( nullptr );
    QByteArray bytes = wkt.toUtf8();
    char *ptr = bytes.data();
    if ( OSRImportFromWkt( srs, &ptr ) != OGRERR_NONE )
    {
      OSRDestroySpatialReference( srs );
      srs = nullptr;
    }
    else
    {
      OSRSetAxisMappingStrategy( srs, OAMS_TRADITIONAL_GIS_ORDER );
    }
  }
  OGRLayerH layer = GDALDatasetCreateLayer( ds, "facies_polygons", srs, wkbPolygon, nullptr );
  if ( srs )
    OSRDestroySpatialReference( srs );
  if ( !layer )
  {
    GDALClose( ds );
    removeGpkgStaging( staging );
    throw QgsProcessingException( QStringLiteral( "cannot create facies_polygons layer" ) );
  }
  OGRFieldDefnH codeFld = OGR_Fld_Create( "facies_code", OFTInteger );
  OGR_L_CreateField( layer, codeFld, TRUE );
  OGR_Fld_Destroy( codeFld );
  OGRFieldDefnH areaFld = OGR_Fld_Create( "area", OFTReal );
  OGR_L_CreateField( layer, areaFld, TRUE );
  OGR_Fld_Destroy( areaFld );
  const bool withRanges = valueBounds && ( !valueBounds[0].isEmpty() || !valueBounds[1].isEmpty() );
  if ( withRanges )
    for ( const char *name : { "value_min", "value_max" } )
    {
      OGRFieldDefnH fld = OGR_Fld_Create( name, OFTReal );
      OGR_L_CreateField( layer, fld, TRUE );
      OGR_Fld_Destroy( fld );
    }

  for ( const CodedPoly &poly : polys )
  {
    QByteArray wktBytes = poly.geom.asWkt().toUtf8();
    char *wptr = wktBytes.data();
    OGRGeometryH og = nullptr;
    if ( OGR_G_CreateFromWkt( &wptr, nullptr, &og ) != OGRERR_NONE || !og )
    {
      GDALClose( ds );
      removeGpkgStaging( staging );
      throw QgsProcessingException( QStringLiteral( "cannot encode facies polygon WKT" ) );
    }
    OGRFeatureH feat = OGR_F_Create( OGR_L_GetLayerDefn( layer ) );
    OGR_F_SetFieldInteger( feat, 0, poly.code );
    OGR_F_SetFieldDouble( feat, 1, poly.geom.area() );
    if ( withRanges )
      for ( int i = 0; i < 2; ++i )
      {
        const auto bound = valueBounds[i].value( poly.code );
        if ( bound.second )
          OGR_F_SetFieldDouble( feat, 2 + i, bound.first );
      }
    OGR_F_SetGeometry( feat, og );
    OGR_G_DestroyGeometry( og );
    if ( OGR_L_CreateFeature( layer, feat ) != OGRERR_NONE )
    {
      OGR_F_Destroy( feat );
      GDALClose( ds );
      removeGpkgStaging( staging );
      throw QgsProcessingException( QStringLiteral( "failed to write a facies polygon feature" ) );
    }
    OGR_F_Destroy( feat );
  }
  // GPKG 会把 ENGCRS 降成 LOCAL_CS。原始 WKT 留在元数据里，打开时才能
  // 对回工程网格，显式配准才认这层的坐标。
  if ( !wkt.isEmpty() )
    GDALSetMetadataItem( ds, "PALEO_CRS_WKT", wkt.toUtf8().constData(), nullptr );
  GDALSetMetadataItem( ds, "PALEO_PROVENANCE", provenance.toUtf8().constData(), nullptr );
  // GDALClose 才真正落盘；关失败同样算失败（半成品不得进位）。
  if ( GDALClose( ds ) != CE_None )
  {
    removeGpkgStaging( staging );
    throw QgsProcessingException( QStringLiteral( "failed to finalize %1" ).arg( path ) );
  }
  commitStagingGpkg( staging, path );
}

} // namespace

QString FaciesPolygonizeAlgorithm::shortHelpString() const
{
  return QStringLiteral(
      "Turn a facies raster into an editable polygon coverage. Cells are rounded to "
      "integer facies codes. SMOOTH majority passes (3×3 mode filter) remove "
      "salt-and-pepper noise; parts smaller than MIN_CELLS cells, smaller than "
      "MIN_FRACTION of that facies class's median 4-connected component "
      "(not of the whole raster — a large grid no longer swallows a real small "
      "body just because the image is huge), or under MIN_AREA map "
      "units² are absorbed into the largest adjacent facies, and GDALPolygonize + "
      "dissolve builds one polygon per part. "
      "SIMPLIFY preserves the coverage exterior and runs GEOS coverage simplification so each shared boundary is simplified "
      "once. BOUNDARY_SMOOTH then runs Chaikin corner-cutting passes on every shared "
      "boundary arc in the boundary graph: because each shared edge exists exactly once, "
      "both adjacent faces rebuild onto the identical rounded line and the coverage "
      "stays gap-free. Coverage exterior and NoData boundaries stay fixed. Output footprint is checked against the classified grid. Junction nodes (arc endpoints) stay fixed; straight arcs are "
      "skipped. The polygons are then rebuilt from that boundary graph. When SNAP_TOLERANCE "
      "> 0, an arc whose vertices all lie within that distance of a constraint, and whose "
      "direction is within ANGLE_TOLERANCE degrees of it, is replaced by the constraint "
      "geometry. Point constraints snap the nearest graph node. Provenance is returned "
      "as PROVENANCE and stored on the GeoPackage." );
}

QVariantMap FaciesPolygonizeAlgorithm::processAlgorithm( const QVariantMap &parameters,
                                                        QgsProcessingContext &context,
                                                        QgsProcessingFeedback *feedback )
{
  canceled( feedback );
  QgsRasterLayer *rl = parameterAsRasterLayer( parameters, QStringLiteral( "INPUT" ), context );
  if ( !rl || !rl->isValid() || rl->source().isEmpty() )
    throw QgsProcessingException( QStringLiteral( "Invalid input raster" ) );
  const double minArea = parameterAsDouble( parameters, QStringLiteral( "MIN_AREA" ), context );
  const int smooth = parameterAsInt( parameters, QStringLiteral( "SMOOTH" ), context );
  const int minCells = parameterAsInt( parameters, QStringLiteral( "MIN_CELLS" ), context );
  const double minFraction = parameterAsDouble( parameters, QStringLiteral( "MIN_FRACTION" ), context );
  const double simplify = parameterAsDouble( parameters, QStringLiteral( "SIMPLIFY" ), context );
  const int boundarySmooth =
      parameterAsInt( parameters, QStringLiteral( "BOUNDARY_SMOOTH" ), context );
  const double snapTol = parameterAsDouble( parameters, QStringLiteral( "SNAP_TOLERANCE" ), context );
  const double angleTol = parameterAsDouble( parameters, QStringLiteral( "ANGLE_TOLERANCE" ), context );
  if ( smooth < 0 || minCells < 0 || minArea < 0.0 || simplify < 0.0 || snapTol < 0.0 ||
       boundarySmooth < 0 || minFraction < 0.0 || minFraction > 1.0 )
    throw QgsProcessingException( QStringLiteral( "SMOOTH, MIN_CELLS, MIN_AREA, SIMPLIFY, BOUNDARY_SMOOTH and SNAP_TOLERANCE must be >= 0; MIN_FRACTION must be within [0, 1]" ) );

  const QString outPath = parameterAsOutputLayer( parameters, QStringLiteral( "OUTPUT" ), context );
  if ( outPath.isEmpty() )
    throw QgsProcessingException( QStringLiteral( "Invalid OUTPUT vector destination" ) );

  // 连续单因素分级的值域（{code: [min, max]}，min/max 可为 null）：写入
  // 每个相面的 value_min/value_max，标注与属性表能回答“这块是砂地比多少”。
  QHash<int, std::pair<double, bool>> valueBounds[2];
  const QString rangesJson = parameters.value( QStringLiteral( "VALUE_RANGES" ) ).toString();
  if ( !rangesJson.isEmpty() )
  {
    const auto ranges = QJsonDocument::fromJson( rangesJson.toUtf8() ).object();
    for ( auto it = ranges.begin(); it != ranges.end(); ++it )
    {
      bool okCode = false;
      const int code = it.key().toInt( &okCode );
      const auto pair = it.value().toArray();
      if ( !okCode || pair.size() != 2 )
        throw QgsProcessingException( QStringLiteral( "VALUE_RANGES entries must be {\"code\": [min, max]}" ) );
      for ( int i = 0; i < 2; ++i )
        if ( pair.at( i ).isDouble() )
          valueBounds[i].insert( code, { pair.at( i ).toDouble(), true } );
    }
  }

  QString src = rl->source();
  const int bar = src.indexOf( QLatin1Char( '|' ) );
  if ( bar > 0 )
    src = src.left( bar );
  GDALAllRegister();
  GDALDatasetH inDs = GDALOpen( src.toUtf8().constData(), GA_ReadOnly );
  if ( !inDs )
  {
    throw QgsProcessingException( QStringLiteral( "GDAL cannot open %1: %2" )
                                      .arg( src, QString::fromUtf8( CPLGetLastErrorMsg() ) ) );
  }
  const int cols = GDALGetRasterXSize( inDs );
  const int rows = GDALGetRasterYSize( inDs );
  double gt[6] = { 0, 1, 0, 0, 0, 1 };
  if ( GDALGetGeoTransform( inDs, gt ) != CE_None )
  {
    gt[0] = 0;
    gt[1] = 1;
    gt[2] = 0;
    gt[3] = 0;
    gt[4] = 0;
    gt[5] = 1;
  }
  const double cellArea = std::fabs( gt[1] * gt[5] - gt[2] * gt[4] );
  if ( !( cellArea > 0.0 ) || cols <= 0 || rows <= 0 )
  {
    GDALClose( inDs );
    throw QgsProcessingException( QStringLiteral( "input raster has no usable grid" ) );
  }
  // L-09：像元预算闸（paleoalgorithms/gridsolver 同口径 1 亿）——本算法
  // raw/grid/next/maskPx 平峰 ≈13 字节/像元同时驻留，无闸的超大输入是
  // bad_alloc/OOM 而不是如实报错。
  if ( qint64( cols ) * rows > qint64( 100'000'000 ) )
  {
    GDALClose( inDs );
    throw QgsProcessingException( QStringLiteral( "input raster exceeds the 100M-cell budget" ) );
  }
  GDALRasterBandH inBand = GDALGetRasterBand( inDs, 1 );
  int ndFlag = 0;
  const double nd = GDALGetRasterNoDataValue( inBand, &ndFlag );
  const bool hasNd = ndFlag != 0;
  QVector<float> raw( static_cast<qsizetype>( cols ) * rows );
  if ( GDALRasterIO( inBand, GF_Read, 0, 0, cols, rows, raw.data(), cols, rows, GDT_Float32, 0, 0 ) != CE_None )
  {
    GDALClose( inDs );
    throw QgsProcessingException( QStringLiteral( "failed to read input raster" ) );
  }
  QString wkt = rl->crs().isValid() ? rl->crs().toWkt( Qgis::CrsWktVariant::Wkt1Gdal ) : QString();
  if ( wkt.isEmpty() )
  {
    const char *proj = GDALGetProjectionRef( inDs );
    if ( proj && proj[0] )
      wkt = QString::fromUtf8( proj );
  }
  GDALClose( inDs );

  QVector<int> grid = decodeFaciesGrid( raw, hasNd, nd );
  if ( feedback )
    feedback->setProgress( 15 );

  // 平滑在聚合之前：多数滤波先去掉椒盐噪点，剩余的碎块再按 MIN_CELLS/
  // MIN_AREA 吸收——顺序反过来会把噪声当作图斑保下来。
  int smoothedCells = 0;
  for ( int pass = 0; pass < smooth; ++pass )
  {
    const int changed = smoothMajority( grid, cols, rows );
    smoothedCells += changed;
    canceled( feedback );
    if ( changed == 0 )
      break;
  }
  if ( feedback )
    feedback->setProgress( 22 );

  // D2-04：MIN_FRACTION 改为「同相连通域中位数」的占比，不再按整幅有效像元
  // 比例抬高门限——大栅格上 0.25% 会吃掉真实小相体。MIN_CELLS / MIN_AREA
  // 仍是绝对口径。显式 MIN_FRACTION>0 时按各类中位数分别设门限。
  int validCells = 0;
  for ( const int code : grid )
    if ( code != kNodata )
      ++validCells;
  std::unordered_map<int, int> minCellsByCode;
  int minCellsEffective = minCells;
  if ( minFraction > 0.0 )
  {
    const auto medians = paleo::facies::classMedianComponentCells( grid, cols, rows );
    for ( const auto &entry : medians )
    {
      const int byFraction = static_cast<int>( std::ceil( minFraction * entry.second ) );
      const int codeMin = std::max( minCells, byFraction );
      minCellsByCode[entry.first] = codeMin;
      minCellsEffective = std::max( minCellsEffective, codeMin );
    }
  }
  // A11：吸收步一次标号 + 并查集（旧实现逐斑全图重标号），并可取消。
  static_assert( paleo::facies::kSliverNodata == kNodata, "nodata sentinel must agree" );
  const int slivers = paleo::facies::absorbSmallParts(
      grid, cols, rows, cellArea, minArea, minCells,
      [feedback] { return feedback && feedback->isCanceled(); },
      minCellsByCode.empty() ? nullptr : &minCellsByCode );
  if ( slivers < 0 )
    throw QgsProcessingException( QStringLiteral( "Canceled" ) );
  canceled( feedback );
  if ( feedback )
    feedback->setProgress( 30 );

  QVector<CodedPoly> polys = polygonizeGrid( grid, cols, rows, gt, wkt );
  polys = nodeSharedEdges( polys );
  const auto expectedFootprint = coverageFootprint(polys);
  canceled( feedback );
  if ( feedback )
    feedback->setProgress( 55 );

  if ( simplify > 0.0 )
    polys = simplifyCoverage( polys, simplify );
  canceled( feedback );

  const double qTol = std::max( 1e-8, std::max( std::fabs( gt[1] ), std::fabs( gt[5] ) ) * 1e-9 );
  Graph graph = buildBoundaryGraph( polys, qTol );
  if ( feedback )
    feedback->setProgress( 70 );

  // 边界圆润化在吸附之前：约束线是权威边界，替换弧时平滑结果被丢弃，
  // 约束线仍说了算。
  const int smoothedArcs = boundarySmooth > 0 ? smoothArcs( graph, boundarySmooth ) : 0;
  canceled( feedback );

  int conflated = 0;
  if ( snapTol > 0.0 )
  {
    QVector<QgsGeometry> lines;
    QVector<QgsPointXY> points;
    std::unique_ptr<QgsProcessingFeatureSource> constraints(
        parameterAsSource( parameters, QStringLiteral( "CONSTRAINTS" ), context ) );
    if ( constraints )
    {
      // L-09：约束几何此前按自身 CRS 原始坐标直接与栅格坐标求交——CRS 不
      // 一致时合流静默不生效或在大容差下错误替换弧（distancetransform.cpp
      // 同款变换 + BIZ-10 有效性前置）。
      const QgsCoordinateReferenceSystem from = constraints->sourceCrs();
      const QgsCoordinateReferenceSystem to = rl->crs();
      std::unique_ptr<QgsCoordinateTransform> xform;
      if ( from.isValid() && to.isValid() && from != to )
      {
        try
        {
          xform = std::make_unique<QgsCoordinateTransform>( from, to, context.transformContext() );
        }
        catch ( const QgsCsException &e )
        {
          throw QgsProcessingException(
              QStringLiteral( "Cannot transform constraints into the raster CRS: %1" ).arg( e.what() ) );
        }
        if ( !xform->isValid() )
          throw QgsProcessingException(
              QStringLiteral( "Cannot transform constraints into the %1 CRS: no coordinate operation "
                              "between %2 and %3 (engineering CRS without geodetic datum?)" )
                  .arg( QStringLiteral( "raster" ), from.userFriendlyIdentifier(),
                        to.userFriendlyIdentifier() ) );
      }
      QgsFeatureIterator it = constraints->getFeatures( QgsFeatureRequest() );
      QgsFeature feat;
      while ( it.nextFeature( feat ) )
      {
        if ( feat.hasGeometry() )
        {
          if ( xform )
          {
            QgsGeometry g = feat.geometry();
            Qgis::GeometryOperationResult tr = Qgis::GeometryOperationResult::Success;
            try { tr = g.transform( *xform ); }
            catch ( const QgsCsException &e )
            {
              throw QgsProcessingException(
                  QStringLiteral( "Cannot transform a constraint feature: %1" ).arg( e.what() ) );
            }
            if ( tr != Qgis::GeometryOperationResult::Success )
              throw QgsProcessingException( QStringLiteral( "Constraint geometry failed to transform into the raster CRS" ) );
            collectConstraints( g, lines, points );
          }
          else
            collectConstraints( feat.geometry(), lines, points );
        }
      }
    }
    conflated = conflateArcs( graph, lines, points, snapTol, angleTol );
  }
  polys = nodeSharedEdges( rebuildFaces( graph ) );
  canceled( feedback );
  if ( feedback )
    feedback->setProgress( 85 );

  const double gapWidth = std::max( qTol * 10.0, 1e-7 );
  checkCoverage( polys, gapWidth );
  const auto outputFootprint = coverageFootprint(polys);
  const double footprintDifference = checkFootprint(expectedFootprint, outputFootprint, cellArea);

  QJsonObject prov;
  prov.insert( QStringLiteral( "algorithm" ), QStringLiteral( "paleo:paleo_facies_polygonize" ) );
  prov.insert( QStringLiteral( "min_area" ), minArea );
  prov.insert( QStringLiteral( "simplify" ), simplify );
  prov.insert( QStringLiteral( "boundary_smooth" ), boundarySmooth );
  prov.insert( QStringLiteral( "smoothed_arcs" ), smoothedArcs );
  prov.insert( QStringLiteral( "snap_tolerance" ), snapTol );
  prov.insert( QStringLiteral( "angle_tolerance_deg" ), angleTol );
  prov.insert( QStringLiteral( "smooth_passes" ), smooth );
  prov.insert( QStringLiteral( "smoothed_cells" ), smoothedCells );
  prov.insert( QStringLiteral( "min_cells" ), minCells );
  prov.insert( QStringLiteral( "min_fraction" ), minFraction );
  prov.insert( QStringLiteral( "min_fraction_basis" ),
               QStringLiteral( "per_class_median_component" ) );
  prov.insert( QStringLiteral( "min_cells_effective" ), minCellsEffective );
  prov.insert( QStringLiteral( "slivers_merged" ), slivers );
  prov.insert( QStringLiteral( "faces" ), polys.size() );
  prov.insert( QStringLiteral( "expected_coverage_area" ), expectedFootprint.area() );
  prov.insert( QStringLiteral( "output_coverage_area" ), outputFootprint.area() );
  prov.insert( QStringLiteral( "coverage_difference_area" ), footprintDifference );
  prov.insert( QStringLiteral( "arcs" ), graph.arcs.size() );
  prov.insert( QStringLiteral( "conflated_arcs" ), conflated );
  prov.insert( QStringLiteral( "input" ), src );
  // 方向35：格网口径戳——演化跨期对比用同一格网/坐标域自证同源。
  // gt/cols/rows 是被多边形化栅格的原口径（north-up geotransform）。
  QJsonObject gridStamp;
  gridStamp.insert( QStringLiteral( "cols" ), cols );
  gridStamp.insert( QStringLiteral( "rows" ), rows );
  QJsonArray gtArray;
  for ( const double v : gt )
    gtArray.append( v );
  gridStamp.insert( QStringLiteral( "geotransform" ), gtArray );
  gridStamp.insert( QStringLiteral( "crs_wkt" ), wkt );
  prov.insert( QStringLiteral( "grid" ), gridStamp );
  QJsonArray steps;
  steps.append( QStringLiteral( "recode" ) );
  if ( slivers > 0 )
    steps.append( QStringLiteral( "sliver" ) );
  steps.append( QStringLiteral( "polygonize" ) );
  steps.append( QStringLiteral( "dissolve" ) );
  if ( simplify > 0.0 )
    steps.append( QStringLiteral( "simplify" ) );
  steps.append( QStringLiteral( "boundary-graph" ) );
  if ( smoothedArcs > 0 )
    steps.append( QStringLiteral( "boundary-smooth" ) );
  if ( conflated > 0 )
    steps.append( QStringLiteral( "conflate" ) );
  prov.insert( QStringLiteral( "steps" ), steps );
  const QString provenance = QString::fromUtf8( QJsonDocument( prov ).toJson( QJsonDocument::Compact ) );

  writeGpkg( outPath, polys, wkt, provenance, valueBounds );
  if ( feedback )
    feedback->setProgress( 100 );

  QVariantMap result;
  result.insert( QStringLiteral( "OUTPUT" ), outPath );
  result.insert( QStringLiteral( "PROVENANCE" ), provenance );
  return result;
}


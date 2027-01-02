// 层：数据
#include "sourcesinkstore.h"
#include "sourcesinkstore_internal.h"

#include "../metadata/atomicfile.h"
#include "../metadata/gdalreg_internal.h"
#include "../metadata/localgridcrs.h"

#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <cmath>

namespace SourceSink
{

using paleo::io_detail::ensureGdalRegistered;
using namespace store_detail;

namespace
{
QJsonArray jsonRing( const QPolygonF &poly )
{
  QJsonArray ringArr;
  for ( const QPointF &pt : closedRing( poly ) )
  {
    QJsonArray xy;
    xy.append( pt.x() );
    xy.append( pt.y() );
    ringArr.append( xy );
  }
  return ringArr;
}

paleo::Result<QStringList> exportGeoJson( const SystemDocument &doc, const QString &destPath )
{
  QJsonObject fc;
  fc.insert( QStringLiteral( "type" ), QStringLiteral( "FeatureCollection" ) );
  fc.insert( QStringLiteral( "name" ), doc.title.isEmpty() ? doc.binding.unitPath : doc.title );
  // 坐标是工程局部网格米：与 GPKG/SHP 及 catalog 其它 GeoJSON 同口径写 crs，
  // 否则 RFC 7946 消费方按 EPSG:4326 解读，要素全部错位。
  QJsonObject crsProps;
  crsProps.insert( QStringLiteral( "name" ),
                   doc.crsWkt.trimmed().isEmpty() ? paleo::metadata::localGridCrsWkt()
                                                  : doc.crsWkt.trimmed() );
  fc.insert( QStringLiteral( "crs" ),
             QJsonObject{ { QStringLiteral( "type" ), QStringLiteral( "name" ) },
                          { QStringLiteral( "properties" ), crsProps } } );
  QJsonArray features;

  for ( const SourceFeature &s : doc.sources )
  {
    QJsonObject geom;
    geom.insert( QStringLiteral( "type" ), QStringLiteral( "Point" ) );
    geom.insert( QStringLiteral( "coordinates" ), QJsonArray{ s.point.x(), s.point.y() } );

    QJsonObject props;
    props.insert( QStringLiteral( "kind" ), QStringLiteral( "source" ) );
    props.insert( QStringLiteral( "feature_id" ), s.id );
    props.insert( QStringLiteral( "name" ), s.name );
    props.insert( QStringLiteral( "azimuthDeg" ), normalizeAzimuthDeg( s.azimuthDeg ) );
    props.insert( QStringLiteral( "unitId" ), doc.binding.unitId );
    props.insert( QStringLiteral( "unitPath" ), doc.binding.unitPath );
    if ( !s.linkId.isEmpty() )
      props.insert( QStringLiteral( "link_id" ), s.linkId );
    if ( !s.note.isEmpty() )
      props.insert( QStringLiteral( "note" ), s.note );
    if ( s.origin.hasOrigin() )
    {
      props.insert( QStringLiteral( "originKind" ), originKindToString( s.origin.kind ) );
      if ( !s.origin.sectionId.isEmpty() )
        props.insert( QStringLiteral( "originSectionId" ), s.origin.sectionId );
      if ( !s.origin.sectionTitle.isEmpty() )
        props.insert( QStringLiteral( "originSectionTitle" ), s.origin.sectionTitle );
      if ( !s.origin.markerId.isEmpty() )
        props.insert( QStringLiteral( "originMarkerId" ), s.origin.markerId );
      if ( !s.origin.markerLabel.isEmpty() )
        props.insert( QStringLiteral( "originMarkerLabel" ), s.origin.markerLabel );
      if ( std::isfinite( s.origin.twtMs ) )
        props.insert( QStringLiteral( "originTwtMs" ), s.origin.twtMs );
      if ( std::isfinite( s.origin.depthM ) )
        props.insert( QStringLiteral( "originDepthM" ), s.origin.depthM );
      if ( !s.origin.horizonName.isEmpty() )
        props.insert( QStringLiteral( "originHorizon" ), s.origin.horizonName );
      props.insert( QStringLiteral( "originStale" ), s.origin.originStale );
      if ( !s.origin.staleReason.isEmpty() )
        props.insert( QStringLiteral( "originStaleReason" ), s.origin.staleReason );
    }

    QJsonObject f;
    f.insert( QStringLiteral( "type" ), QStringLiteral( "Feature" ) );
    f.insert( QStringLiteral( "geometry" ), geom );
    f.insert( QStringLiteral( "properties" ), props );
    features.append( f );
  }

  for ( const SinkFeature &k : doc.sinks )
  {
    QJsonObject geom;
    geom.insert( QStringLiteral( "type" ), QStringLiteral( "MultiPolygon" ) );
    QJsonArray multiCoords;
    for ( const SinkPolygonPart &part : effectiveSinkParts( k ) )
    {
      QJsonArray rings;
      rings.append( jsonRing( part.exterior ) );
      for ( const QPolygonF &hole : part.holes )
        rings.append( jsonRing( hole ) );
      multiCoords.append( rings );
    }
    geom.insert( QStringLiteral( "coordinates" ), multiCoords );

    QJsonObject props;
    props.insert( QStringLiteral( "kind" ), QStringLiteral( "sink" ) );
    props.insert( QStringLiteral( "feature_id" ), k.id );
    props.insert( QStringLiteral( "name" ), k.name );
    props.insert( QStringLiteral( "unitId" ), doc.binding.unitId );
    props.insert( QStringLiteral( "unitPath" ), doc.binding.unitPath );
    if ( !k.linkId.isEmpty() )
      props.insert( QStringLiteral( "link_id" ), k.linkId );
    if ( !k.note.isEmpty() )
      props.insert( QStringLiteral( "note" ), k.note );
    if ( k.origin.isPaleogeographicMap() )
    {
      QJsonObject orig;
      orig.insert( QStringLiteral( "kind" ), sinkOriginKindToString( k.origin.kind ) );
      orig.insert( QStringLiteral( "mapAssetId" ), k.origin.mapAssetId );
      if ( !k.origin.mapTitle.isEmpty() ) orig.insert( QStringLiteral( "mapTitle" ), k.origin.mapTitle );
      if ( !k.origin.mapVersionId.isEmpty() )
        orig.insert( QStringLiteral( "mapVersionId" ), k.origin.mapVersionId );
      if ( !k.origin.featureUid.isEmpty() )
        orig.insert( QStringLiteral( "featureUid" ), k.origin.featureUid );
      if ( !k.origin.faciesCode.isEmpty() )
        orig.insert( QStringLiteral( "faciesCode" ), k.origin.faciesCode );
      if ( !k.origin.faciesName.isEmpty() )
        orig.insert( QStringLiteral( "faciesName" ), k.origin.faciesName );
      orig.insert( QStringLiteral( "originStale" ), k.origin.originStale );
      if ( !k.origin.staleReason.isEmpty() )
        orig.insert( QStringLiteral( "staleReason" ), k.origin.staleReason );
      props.insert( QStringLiteral( "origin" ), orig );
    }

    QJsonObject f;
    f.insert( QStringLiteral( "type" ), QStringLiteral( "Feature" ) );
    f.insert( QStringLiteral( "geometry" ), geom );
    f.insert( QStringLiteral( "properties" ), props );
    features.append( f );
  }

  fc.insert( QStringLiteral( "features" ), features );
  QString writeErr;
  if ( !paleoWriteFileAtomic( destPath, QJsonDocument( fc ).toJson( QJsonDocument::Indented ),
                              &writeErr ) )
    return paleo::Result<QStringList>::error(
        QStringLiteral( "sourcesink.geojson_write_failed" ),
        QStringLiteral( "无法写入 GeoJSON：%1（%2）" ).arg( destPath, writeErr ) );
  return paleo::Result<QStringList>::ok( QStringList{ destPath } );
}
} // namespace

paleo::Result<QStringList> SourceSinkStore::exportVector( const SystemDocument &doc,
                                                          const QString &destPath,
                                                          const QString &format )
{
  const paleo::VoidResult v = validateDocument( doc );
  if ( !v )
    return paleo::Result<QStringList>::error( v.code(), v.message() );

  const QString fmt = format.trimmed().toLower();
  if ( fmt == QLatin1String( "gpkg" ) )
  {
    const paleo::VoidResult w = writeGpkg( destPath, doc );
    if ( !w )
      return paleo::Result<QStringList>::error( w.code(), w.message() );
    return paleo::Result<QStringList>::ok( QStringList{ destPath } );
  }

  ensureGdalRegistered();
  const QFileInfo fi( destPath );
  if ( !QDir().mkpath( fi.absolutePath() ) )
    return paleo::Result<QStringList>::error(
        QStringLiteral( "sourcesink.mkdir_failed" ),
        QStringLiteral( "无法创建导出目录：%1" ).arg( fi.absolutePath() ) );

  SrsPtr srs = makeSrsFromWkt( doc.crsWkt );
  if ( !doc.crsWkt.trimmed().isEmpty() && !srs )
    return paleo::Result<QStringList>::error( QStringLiteral( "sourcesink.invalid_crs" ),
                                              QStringLiteral( "源汇文档包含无效的 CRS WKT" ) );

  if ( fmt == QLatin1String( "shp" ) )
  {
    GDALDriverH drv = GDALGetDriverByName( "ESRI Shapefile" );
    if ( !drv )
      return paleo::Result<QStringList>::error( QStringLiteral( "sourcesink.missing_shp_driver" ),
                                                QStringLiteral( "GDAL 缺少 ESRI Shapefile 驱动" ) );
    const QString stem = fi.absolutePath() + QLatin1Char( '/' ) + fi.completeBaseName();
    const QString srcShp = stem + QStringLiteral( "_sources.shp" );
    const QString snkShp = stem + QStringLiteral( "_sinks.shp" );
    QStringList written;
    const auto writeShp = [&]( const QString &shpPath, bool sourcesLayer ) -> paleo::VoidResult {
      const QString tmpShp = uniqueTmpPath( shpPath );
      removeShpFamily( tmpShp );
      DatasetPtr ds( GDALCreate( drv, tmpShp.toUtf8().constData(), 0, 0, 0, GDT_Unknown, nullptr ) );
      if ( !ds )
      {
        removeShpFamily( tmpShp );
        return paleo::VoidResult::error( QStringLiteral( "sourcesink.shp_create_failed" ),
                                         QStringLiteral( "写入 Shapefile 失败" ) );
      }
      const paleo::VoidResult layerWrite = sourcesLayer
          ? writeSourcesLayer( ds.get(), srs.get(), doc.sources, "sources", false )
          : writeSinksLayer( ds.get(), srs.get(), doc.sinks, "sinks", true, true );
      if ( !layerWrite )
      {
        ds.reset();
        removeShpFamily( tmpShp );
        return layerWrite;
      }
      const paleo::VoidResult closeResult = closeDataset( ds );
      if ( !closeResult )
      {
        removeShpFamily( tmpShp );
        return closeResult;
      }
      return commitShpFamily( tmpShp, shpPath );
    };
    const auto shpFailed = []( const paleo::VoidResult &result ) {
      return paleo::Result<QStringList>::error(
          QStringLiteral( "sourcesink.shp_write_failed" ),
          result.message().isEmpty() ? QStringLiteral( "写入 Shapefile 失败" ) : result.message() );
    };

    if ( !doc.sources.isEmpty() )
    {
      const paleo::VoidResult writeResult = writeShp( srcShp, true );
      if ( !writeResult )
        return shpFailed( writeResult );
      written.append( srcShp );
    }
    if ( !doc.sinks.isEmpty() )
    {
      const paleo::VoidResult writeResult = writeShp( snkShp, false );
      if ( !writeResult )
        return shpFailed( writeResult );
      written.append( snkShp );
    }
    if ( written.isEmpty() )
    {
      const paleo::VoidResult writeResult = writeShp( srcShp, true );
      if ( !writeResult )
        return shpFailed( writeResult );
      written.append( srcShp );
    }
    return paleo::Result<QStringList>::ok( std::move( written ) );
  }

  if ( fmt == QLatin1String( "geojson" ) )
    return exportGeoJson( doc, destPath );

  return paleo::Result<QStringList>::error(
      QStringLiteral( "sourcesink.unsupported_format" ),
      QStringLiteral( "不支持的矢量导出格式：%1" ).arg( format ) );
}

} // namespace SourceSink

// 层：数据
#include "sourcesinkstore.h"
#include "sourcesinkstore_internal.h"
#include "datacatalog.h"
#include "frameworkstore.h"

#include "../metadata/atomicfile.h"
#include "../metadata/gdalreg_internal.h"
#include "../metadata/localgridcrs.h"

#include <gdal.h>
#include <ogr_api.h>
#include <ogr_srs_api.h>
#include <cpl_conv.h>
#include <cpl_error.h>

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRandomGenerator>

#include <cmath>
#include <limits>

namespace SourceSink
{

namespace store_detail
{

using paleo::io_detail::ensureGdalRegistered;

// 显式关闭并检查 GDALClose 结果（DatasetPtr 的 deleter 吞掉关闭错误）。
paleo::VoidResult closeDataset( DatasetPtr &ds )
{
  if ( !ds )
    return paleo::VoidResult::ok( {} );
  GDALDatasetH raw = ds.release();
  CPLErrorReset();
  if ( GDALClose( raw ) != CE_None )
    return paleo::VoidResult::error( QStringLiteral( "sourcesink.dataset_close_failed" ),
                                     QString::fromUtf8( CPLGetLastErrorMsg() ) );
  return paleo::VoidResult::ok( {} );
}

SrsPtr makeSrsFromWkt( const QString &wkt )
{
  const QString effective = wkt.trimmed().isEmpty() ? paleo::metadata::localGridCrsWkt() : wkt.trimmed();
  OGRSpatialReferenceH srs = OSRNewSpatialReference( nullptr );
  if ( !srs )
    return nullptr;
  const QByteArray utf8 = effective.toUtf8();
  const char *wktPtr = utf8.constData();
  if ( OSRImportFromWkt( srs, const_cast<char **>( &wktPtr ) ) != OGRERR_NONE )
  {
    OSRDestroySpatialReference( srs );
    return nullptr;
  }
  return SrsPtr( srs );
}

bool createField( OGRLayerH layer, const char *name, OGRFieldType type )
{
  OGRFieldDefnH fld = OGR_Fld_Create( name, type );
  if ( !fld )
    return false;
  const OGRErr err = OGR_L_CreateField( layer, fld, TRUE );
  OGR_Fld_Destroy( fld );
  return err == OGRERR_NONE;
}

QString sha256OfFile( const QString &path )
{
  QFile f( path );
  if ( !f.open( QIODevice::ReadOnly ) )
    return QString();
  QCryptographicHash h( QCryptographicHash::Sha256 );
  while ( !f.atEnd() )
    h.addData( f.read( 65536 ) );
  return QString::fromLatin1( h.result().toHex() );
}

bool removeIfExists( const QString &path )
{
  if ( !QFileInfo::exists( path ) )
    return true;
  return QFile::remove( path );
}

QString uniqueTmpPath( const QString &path )
{
  // 保留扩展名：GDAL Shapefile 驱动按扩展名识别 .shp，临时 stem 需可被
  // commitShpFamily 用 completeBaseName 还原。
  const QFileInfo fi( path );
  const QString suffix = fi.suffix();
  const QString base = suffix.isEmpty() ? fi.fileName() : fi.completeBaseName();
  const QString tmp = fi.dir().filePath(
      base + QStringLiteral( ".tmp.%1" ).arg( QRandomGenerator::global()->generate64(), 0, 16 ) +
      ( suffix.isEmpty() ? QString() : QStringLiteral( "." ) + suffix ) );
  return tmp;
}

void removeShpFamily( const QString &shpPath )
{
  const QFileInfo fi( shpPath );
  const QString stem = fi.dir().filePath( fi.completeBaseName() );
  for ( const char *ext : { ".shp", ".shx", ".dbf", ".prj", ".cpg", ".qix", ".sbn", ".sbx" } )
    QFile::remove( stem + QLatin1String( ext ) );
}

// Shapefile 是多文件数据集：先在唯一临时 stem 写完并关闭，再逐件原子替换
// 目标 stem（替换成功前旧文件保持完好）；临时 stem 多出的旧扩展名一并清掉。
paleo::VoidResult commitShpFamily( const QString &tmpShp, const QString &finalShp )
{
  const QFileInfo tmpInfo( tmpShp );
  const QFileInfo finalInfo( finalShp );
  const QString tmpStem = tmpInfo.dir().filePath( tmpInfo.completeBaseName() );
  const QString finalStem = finalInfo.dir().filePath( finalInfo.completeBaseName() );
  for ( const char *ext : { ".shp", ".shx", ".dbf", ".prj", ".cpg" } )
  {
    const QString src = tmpStem + QLatin1String( ext );
    const QString dst = finalStem + QLatin1String( ext );
    if ( QFileInfo::exists( src ) )
    {
      if ( !paleoReplaceFile( src, dst ) )
      {
        removeShpFamily( tmpShp );
        return paleo::VoidResult::error( QStringLiteral( "sourcesink.shp_replace_failed" ),
                                         QStringLiteral( "替换 %1 失败" ).arg( dst ) );
      }
    }
    else
    {
      QFile::remove( dst );
    }
  }
  removeShpFamily( tmpShp );
  return paleo::VoidResult::ok( {} );
}

QString readStringField( OGRFeatureH f, const char *name )
{
  const int idx = OGR_F_GetFieldIndex( f, name );
  if ( idx < 0 || !OGR_F_IsFieldSetAndNotNull( f, idx ) )
    return QString();
  return QString::fromUtf8( OGR_F_GetFieldAsString( f, idx ) );
}

double readDoubleField( OGRFeatureH f, const char *name, double fallback )
{
  const int idx = OGR_F_GetFieldIndex( f, name );
  if ( idx < 0 || !OGR_F_IsFieldSetAndNotNull( f, idx ) )
    return fallback;
  return OGR_F_GetFieldAsDouble( f, idx );
}

int readIntField( OGRFeatureH f, const char *name, int fallback )
{
  const int idx = OGR_F_GetFieldIndex( f, name );
  if ( idx < 0 || !OGR_F_IsFieldSetAndNotNull( f, idx ) )
    return fallback;
  return OGR_F_GetFieldAsInteger( f, idx );
}

void setOptionalDoubleField( OGRFeatureH f, const char *name, double val )
{
  const int idx = OGR_F_GetFieldIndex( f, name );
  if ( idx >= 0 && std::isfinite( val ) )
    OGR_F_SetFieldDouble( f, idx, val );
}

paleo::VoidResult writeSourcesLayer( GDALDatasetH ds, OGRSpatialReferenceH srs,
                                     const QVector<SourceFeature> &sources,
                                     const char *layerName,
                                     bool includeProvenance )
{
  OGRLayerH layer = GDALDatasetCreateLayer( ds, layerName, srs, wkbPoint, nullptr );
  if ( !layer )
    return paleo::VoidResult::error(
        QStringLiteral( "sourcesink.sources_layer_create_failed" ),
        QStringLiteral( "创建 sources 点图层失败：%1" ).arg( QString::fromUtf8( CPLGetLastErrorMsg() ) ) );
  if ( !createField( layer, "feature_id", OFTString ) ||
       !createField( layer, "name", OFTString ) ||
       !createField( layer, "azimuthDeg", OFTReal ) ||
       !createField( layer, "link_id", OFTString ) ||
       !createField( layer, "note", OFTString ) ||
       !createField( layer, "color_hex", OFTString ) )
    return paleo::VoidResult::error( QStringLiteral( "sourcesink.sources_fields_create_failed" ),
                                     QStringLiteral( "创建 sources 字段失败" ) );
  if ( includeProvenance )
  {
    if ( !createField( layer, "origin_kind", OFTString ) ||
         !createField( layer, "origin_section_id", OFTString ) ||
         !createField( layer, "origin_section_title", OFTString ) ||
         !createField( layer, "origin_marker_id", OFTString ) ||
         !createField( layer, "origin_marker_label", OFTString ) ||
         !createField( layer, "origin_twt_ms", OFTReal ) ||
         !createField( layer, "origin_depth_m", OFTReal ) ||
         !createField( layer, "origin_horizon", OFTString ) ||
         !createField( layer, "origin_stale", OFTInteger ) ||
         !createField( layer, "origin_stale_reason", OFTString ) )
      return paleo::VoidResult::error( QStringLiteral( "sourcesink.sources_provenance_fields_create_failed" ),
                                       QStringLiteral( "创建 sources 溯源字段失败" ) );
  }

  OGRFeatureDefnH defn = OGR_L_GetLayerDefn( layer );
  for ( const SourceFeature &s : sources )
  {
    FeaturePtr feat( OGR_F_Create( defn ) );
    OGR_F_SetFieldString( feat.get(), OGR_F_GetFieldIndex( feat.get(), "feature_id" ), s.id.toUtf8().constData() );
    OGR_F_SetFieldString( feat.get(), OGR_F_GetFieldIndex( feat.get(), "name" ), s.name.toUtf8().constData() );
    OGR_F_SetFieldDouble( feat.get(), OGR_F_GetFieldIndex( feat.get(), "azimuthDeg" ), normalizeAzimuthDeg( s.azimuthDeg ) );
    OGR_F_SetFieldString( feat.get(), OGR_F_GetFieldIndex( feat.get(), "link_id" ), s.linkId.toUtf8().constData() );
    OGR_F_SetFieldString( feat.get(), OGR_F_GetFieldIndex( feat.get(), "note" ), s.note.toUtf8().constData() );
    OGR_F_SetFieldString( feat.get(), OGR_F_GetFieldIndex( feat.get(), "color_hex" ), s.colorHex.toUtf8().constData() );
    if ( includeProvenance )
    {
      const SourceOriginProvenance &o = s.origin;
      OGR_F_SetFieldString( feat.get(), OGR_F_GetFieldIndex( feat.get(), "origin_kind" ),
                            originKindToString( o.kind ).toUtf8().constData() );
      OGR_F_SetFieldString( feat.get(), OGR_F_GetFieldIndex( feat.get(), "origin_section_id" ),
                            o.sectionId.toUtf8().constData() );
      OGR_F_SetFieldString( feat.get(), OGR_F_GetFieldIndex( feat.get(), "origin_section_title" ),
                            o.sectionTitle.toUtf8().constData() );
      OGR_F_SetFieldString( feat.get(), OGR_F_GetFieldIndex( feat.get(), "origin_marker_id" ),
                            o.markerId.toUtf8().constData() );
      OGR_F_SetFieldString( feat.get(), OGR_F_GetFieldIndex( feat.get(), "origin_marker_label" ),
                            o.markerLabel.toUtf8().constData() );
      setOptionalDoubleField( feat.get(), "origin_twt_ms", o.twtMs );
      setOptionalDoubleField( feat.get(), "origin_depth_m", o.depthM );
      OGR_F_SetFieldString( feat.get(), OGR_F_GetFieldIndex( feat.get(), "origin_horizon" ),
                            o.horizonName.toUtf8().constData() );
      OGR_F_SetFieldInteger( feat.get(), OGR_F_GetFieldIndex( feat.get(), "origin_stale" ),
                             o.originStale ? 1 : 0 );
      OGR_F_SetFieldString( feat.get(), OGR_F_GetFieldIndex( feat.get(), "origin_stale_reason" ),
                            o.staleReason.toUtf8().constData() );
    }

    GeomPtr pt( OGR_G_CreateGeometry( wkbPoint ) );
    OGR_G_SetPoint_2D( pt.get(), 0, s.point.x(), s.point.y() );
    OGR_F_SetGeometry( feat.get(), pt.get() );
    if ( OGR_L_CreateFeature( layer, feat.get() ) != OGRERR_NONE )
      return paleo::VoidResult::error( QStringLiteral( "sourcesink.source_feature_write_failed" ),
                                       QStringLiteral( "写入源要素失败：%1" ).arg( s.id ) );
  }
  return paleo::VoidResult::ok( {} );
}

QString readFieldAny( OGRFeatureH f, const char *primary, const char *fallback )
{
  const QString v = readStringField( f, primary );
  return ( !v.isEmpty() || !fallback ) ? v : readStringField( f, fallback );
}

void setFieldStringIfPresent( OGRFeatureH f, const char *name, const QString &val )
{
  const int idx = OGR_F_GetFieldIndex( f, name );
  if ( idx >= 0 )
    OGR_F_SetFieldString( f, idx, val.toUtf8().constData() );
}

void setFieldIntIfPresent( OGRFeatureH f, const char *name, int val )
{
  const int idx = OGR_F_GetFieldIndex( f, name );
  if ( idx >= 0 )
    OGR_F_SetFieldInteger( f, idx, val );
}

QPolygonF ogrRingToQPolygon( OGRGeometryH ring )
{
  QPolygonF out;
  if ( !ring )
    return out;
  const int nPts = OGR_G_GetPointCount( ring );
  out.reserve( nPts );
  for ( int i = 0; i < nPts; ++i )
    out.append( QPointF( OGR_G_GetX( ring, i ), OGR_G_GetY( ring, i ) ) );
  return closedRing( out );
}

QVector<SinkPolygonPart> ogrGeometryToSinkParts( OGRGeometryH geom )
{
  QVector<SinkPolygonPart> out;
  if ( !geom )
    return out;
  const auto flat = wkbFlatten( OGR_G_GetGeometryType( geom ) );
  const auto readSinglePoly = []( OGRGeometryH poly, SinkPolygonPart *dest ) {
    const int ringCount = OGR_G_GetGeometryCount( poly );
    if ( ringCount <= 0 )
      return false;
    dest->exterior = ogrRingToQPolygon( OGR_G_GetGeometryRef( poly, 0 ) );
    if ( dest->exterior.size() < 4 )
      return false;
    for ( int r = 1; r < ringCount; ++r )
    {
      const QPolygonF hole = ogrRingToQPolygon( OGR_G_GetGeometryRef( poly, r ) );
      if ( hole.size() >= 4 )
        dest->holes.append( hole );
    }
    return true;
  };
  if ( flat == wkbPolygon )
  {
    SinkPolygonPart part;
    if ( readSinglePoly( geom, &part ) )
      out.append( std::move( part ) );
  }
  else if ( flat == wkbMultiPolygon )
  {
    const int polyCount = OGR_G_GetGeometryCount( geom );
    out.reserve( polyCount );
    for ( int p = 0; p < polyCount; ++p )
    {
      SinkPolygonPart part;
      if ( readSinglePoly( OGR_G_GetGeometryRef( geom, p ), &part ) )
        out.append( std::move( part ) );
    }
  }
  return out;
}

paleo::VoidResult writeSinksLayer( GDALDatasetH ds, OGRSpatialReferenceH srs,
                                   const QVector<SinkFeature> &sinks,
                                   const char *layerName,
                                   bool includeProvenance, bool shortFieldNames )
{
  OGRLayerH layer = GDALDatasetCreateLayer( ds, layerName, srs, wkbMultiPolygon, nullptr );
  if ( !layer )
    return paleo::VoidResult::error(
        QStringLiteral( "sourcesink.sinks_layer_create_failed" ),
        QStringLiteral( "创建 sinks 面图层失败：%1" ).arg( QString::fromUtf8( CPLGetLastErrorMsg() ) ) );
  if ( !createField( layer, "feature_id", OFTString ) ||
       !createField( layer, "name", OFTString ) ||
       !createField( layer, "link_id", OFTString ) ||
       !createField( layer, "note", OFTString ) ||
       !createField( layer, "fill_hex", OFTString ) ||
       !createField( layer, "stroke_hex", OFTString ) )
    return paleo::VoidResult::error( QStringLiteral( "sourcesink.sinks_fields_create_failed" ),
                                     QStringLiteral( "创建 sinks 字段失败" ) );
  if ( includeProvenance )
  {
    const bool ok = shortFieldNames
                        ? ( createField( layer, "orig_kind", OFTString ) &&
                            createField( layer, "orig_asset", OFTString ) &&
                            createField( layer, "orig_ver", OFTString ) &&
                            createField( layer, "orig_fuid", OFTString ) &&
                            createField( layer, "fac_code", OFTString ) &&
                            createField( layer, "fac_name", OFTString ) &&
                            createField( layer, "orig_stale", OFTInteger ) )
                        : ( createField( layer, "origin_kind", OFTString ) &&
                            createField( layer, "origin_asset_id", OFTString ) &&
                            createField( layer, "origin_map_title", OFTString ) &&
                            createField( layer, "origin_version_id", OFTString ) &&
                            createField( layer, "origin_feature_uid", OFTString ) &&
                            createField( layer, "origin_facies_code", OFTString ) &&
                            createField( layer, "origin_facies_name", OFTString ) &&
                            createField( layer, "origin_stale", OFTInteger ) &&
                            createField( layer, "origin_stale_reason", OFTString ) );
    if ( !ok )
      return paleo::VoidResult::error( QStringLiteral( "sourcesink.sinks_provenance_fields_create_failed" ),
                                       QStringLiteral( "创建 sinks 溯源字段失败" ) );
  }

  OGRFeatureDefnH defn = OGR_L_GetLayerDefn( layer );
  for ( const SinkFeature &k : sinks )
  {
    FeaturePtr feat( OGR_F_Create( defn ) );
    setFieldStringIfPresent( feat.get(), "feature_id", k.id );
    setFieldStringIfPresent( feat.get(), "name", k.name );
    setFieldStringIfPresent( feat.get(), "link_id", k.linkId );
    setFieldStringIfPresent( feat.get(), "note", k.note );
    setFieldStringIfPresent( feat.get(), "fill_hex", k.fillColorHex );
    setFieldStringIfPresent( feat.get(), "stroke_hex", k.strokeColorHex );
    if ( includeProvenance )
    {
      const SinkOriginProvenance &o = k.origin;
      if ( shortFieldNames )
      {
        setFieldStringIfPresent( feat.get(), "orig_kind", sinkOriginKindToString( o.kind ) );
        setFieldStringIfPresent( feat.get(), "orig_asset", o.mapAssetId );
        setFieldStringIfPresent( feat.get(), "orig_ver", o.mapVersionId );
        setFieldStringIfPresent( feat.get(), "orig_fuid", o.featureUid );
        setFieldStringIfPresent( feat.get(), "fac_code", o.faciesCode );
        setFieldStringIfPresent( feat.get(), "fac_name", o.faciesName );
        setFieldIntIfPresent( feat.get(), "orig_stale", o.originStale ? 1 : 0 );
      }
      else
      {
        setFieldStringIfPresent( feat.get(), "origin_kind", sinkOriginKindToString( o.kind ) );
        setFieldStringIfPresent( feat.get(), "origin_asset_id", o.mapAssetId );
        setFieldStringIfPresent( feat.get(), "origin_map_title", o.mapTitle );
        setFieldStringIfPresent( feat.get(), "origin_version_id", o.mapVersionId );
        setFieldStringIfPresent( feat.get(), "origin_feature_uid", o.featureUid );
        setFieldStringIfPresent( feat.get(), "origin_facies_code", o.faciesCode );
        setFieldStringIfPresent( feat.get(), "origin_facies_name", o.faciesName );
        setFieldIntIfPresent( feat.get(), "origin_stale", o.originStale ? 1 : 0 );
        setFieldStringIfPresent( feat.get(), "origin_stale_reason", o.staleReason );
      }
    }

    GeomPtr multi( OGR_G_CreateGeometry( wkbMultiPolygon ) );
    for ( const SinkPolygonPart &part : effectiveSinkParts( k ) )
    {
      OGRGeometryH poly = OGR_G_CreateGeometry( wkbPolygon );
      OGRGeometryH extRing = OGR_G_CreateGeometry( wkbLinearRing );
      for ( const QPointF &pt : closedRing( part.exterior ) )
        OGR_G_AddPoint_2D( extRing, pt.x(), pt.y() );
      OGR_G_AddGeometryDirectly( poly, extRing );
      for ( const QPolygonF &hole : part.holes )
      {
        OGRGeometryH holeRing = OGR_G_CreateGeometry( wkbLinearRing );
        for ( const QPointF &pt : closedRing( hole ) )
          OGR_G_AddPoint_2D( holeRing, pt.x(), pt.y() );
        OGR_G_AddGeometryDirectly( poly, holeRing );
      }
      OGR_G_AddGeometryDirectly( multi.get(), poly );
    }
    OGR_F_SetGeometry( feat.get(), multi.get() );
    if ( OGR_L_CreateFeature( layer, feat.get() ) != OGRERR_NONE )
      return paleo::VoidResult::error( QStringLiteral( "sourcesink.sink_feature_write_failed" ),
                                       QStringLiteral( "写入汇要素失败：%1" ).arg( k.id ) );
  }
  return paleo::VoidResult::ok( {} );
}

bool isSafeDraftIdSegment( const QString &raw )
{
  const QString s = raw.trimmed();
  if ( s.isEmpty() || s != raw || s == QLatin1String( "." ) || s == QLatin1String( ".." ) || QDir::isAbsolutePath( s ) )
    return false;
  for ( const QChar ch : s )
  {
    const ushort code = ch.unicode();
    if ( code < 0x20 || code == 0x7F || ch == QLatin1Char( '/' ) || ch == QLatin1Char( '\\' ) || ch == QLatin1Char( ':' ) )
      return false;
  }
  return true;
}

} // namespace store_detail

using namespace store_detail;

SourceSinkStore::SourceSinkStore( DataCatalog *catalog, const QString &projectDir )
  : m_catalog( catalog ), m_projectDir( projectDir )
{
}


paleo::VoidResult SourceSinkStore::writeGpkg( const QString &gpkgPath, const SystemDocument &doc )
{
  if ( gpkgPath.trimmed().isEmpty() )
    return paleo::VoidResult::error( QStringLiteral( "sourcesink.invalid_path" ),
                                     QStringLiteral( "源汇 GPKG 路径为空" ) );
  const paleo::VoidResult v = validateDocument( doc );
  if ( !v )
    return v;

  ensureGdalRegistered();
  const QFileInfo fi( gpkgPath );
  if ( !QDir().mkpath( fi.absolutePath() ) )
    return paleo::VoidResult::error( QStringLiteral( "sourcesink.mkdir_failed" ),
                                     QStringLiteral( "无法创建目录：%1" ).arg( fi.absolutePath() ) );

  // 原子写：先写唯一临时文件，关闭/刷盘成功后再原子替换目标，旧成果在替换
  // 成功前保持完好（不再先删旧文件再改名）。
  const QString tmpPath = uniqueTmpPath( gpkgPath );
  removeIfExists( tmpPath );

  GDALDriverH drv = GDALGetDriverByName( "GPKG" );
  if ( !drv )
    return paleo::VoidResult::error( QStringLiteral( "sourcesink.missing_gpkg_driver" ),
                                     QStringLiteral( "GDAL 缺少 GPKG 驱动" ) );

  CPLErrorReset();
  DatasetPtr ds( GDALCreate( drv, tmpPath.toUtf8().constData(), 0, 0, 0, GDT_Unknown, nullptr ) );
  if ( !ds )
    return paleo::VoidResult::error(
        QStringLiteral( "sourcesink.gpkg_create_failed" ),
        QStringLiteral( "无法创建源汇 GPKG：%1" ).arg( QString::fromUtf8( CPLGetLastErrorMsg() ) ) );

  SrsPtr srs = makeSrsFromWkt( doc.crsWkt );
  if ( !doc.crsWkt.trimmed().isEmpty() && !srs )
  {
    ds.reset();
    removeIfExists( tmpPath );
    return paleo::VoidResult::error( QStringLiteral( "sourcesink.invalid_crs" ),
                                     QStringLiteral( "源汇文档包含无效的 CRS WKT" ) );
  }

  const paleo::VoidResult sourcesWrite = writeSourcesLayer( ds.get(), srs.get(), doc.sources, "sources" );
  const paleo::VoidResult sinksWrite = sourcesWrite
      ? writeSinksLayer( ds.get(), srs.get(), doc.sinks, "sinks" )
      : paleo::VoidResult::error( sourcesWrite.code(), sourcesWrite.message() );
  if ( !sinksWrite )
  {
    ds.reset();
    removeIfExists( tmpPath );
    return paleo::VoidResult::error( QStringLiteral( "sourcesink.gpkg_layer_write_failed" ), sinksWrite.message() );
  }

  // 元数据表：保存文档标题、格架绑定与 schemaVersion。
  OGRLayerH metaLayer = GDALDatasetCreateLayer( ds.get(), "source_sink_meta", nullptr, wkbNone, nullptr );
  if ( !metaLayer || !createField( metaLayer, "meta_key", OFTString ) || !createField( metaLayer, "meta_val", OFTString ) )
  {
    ds.reset();
    removeIfExists( tmpPath );
    return paleo::VoidResult::error( QStringLiteral( "sourcesink.gpkg_meta_failed" ),
                                     QStringLiteral( "创建 source_sink_meta 表失败" ) );
  }
  const QByteArray metaBytes = QJsonDocument( toJson( doc ) ).toJson( QJsonDocument::Compact );
  FeaturePtr mf( OGR_F_Create( OGR_L_GetLayerDefn( metaLayer ) ) );
  OGR_F_SetFieldString( mf.get(), OGR_F_GetFieldIndex( mf.get(), "meta_key" ), "document_json" );
  OGR_F_SetFieldString( mf.get(), OGR_F_GetFieldIndex( mf.get(), "meta_val" ), metaBytes.constData() );
  if ( OGR_L_CreateFeature( metaLayer, mf.get() ) != OGRERR_NONE )
  {
    ds.reset();
    removeIfExists( tmpPath );
    return paleo::VoidResult::error( QStringLiteral( "sourcesink.gpkg_meta_failed" ),
                                     QStringLiteral( "写入 source_sink_meta 失败" ) );
  }

  const paleo::VoidResult closeResult = closeDataset( ds );
  if ( !closeResult )
  {
    removeIfExists( tmpPath );
    return paleo::VoidResult::error( QStringLiteral( "sourcesink.gpkg_close_failed" ),
                                     QStringLiteral( "关闭源汇 GPKG 失败：%1" ).arg( closeResult.message() ) );
  }
  {
    QFile tmpFile( tmpPath );
    if ( !tmpFile.open( QIODevice::ReadWrite ) || !paleoSyncFile( tmpFile ) )
    {
      removeIfExists( tmpPath );
      return paleo::VoidResult::error( QStringLiteral( "sourcesink.gpkg_sync_failed" ),
                                       QStringLiteral( "源汇 GPKG 刷盘失败：%1" ).arg( tmpPath ) );
    }
  }
  if ( !paleoReplaceFile( tmpPath, gpkgPath ) )
  {
    removeIfExists( tmpPath );
    return paleo::VoidResult::error( QStringLiteral( "sourcesink.gpkg_rename_failed" ),
                                     QStringLiteral( "替换目标 GPKG 失败：%1" ).arg( gpkgPath ) );
  }
  return paleo::VoidResult::ok( {} );
}

paleo::Result<SystemDocument> SourceSinkStore::readGpkg( const QString &gpkgPath )
{
  if ( !QFileInfo::exists( gpkgPath ) )
    return paleo::Result<SystemDocument>::error( QStringLiteral( "sourcesink.gpkg_missing" ),
                                                 QStringLiteral( "源汇 GPKG 不存在：%1" ).arg( gpkgPath ) );

  ensureGdalRegistered();
  CPLErrorReset();
  DatasetPtr ds( GDALOpenEx( gpkgPath.toUtf8().constData(), GDAL_OF_VECTOR | GDAL_OF_READONLY, nullptr, nullptr, nullptr ) );
  if ( !ds )
    return paleo::Result<SystemDocument>::error(
        QStringLiteral( "sourcesink.gpkg_open_failed" ),
        QStringLiteral( "无法打开源汇 GPKG：%1" ).arg( QString::fromUtf8( CPLGetLastErrorMsg() ) ) );

  SystemDocument doc;
  // 先读元数据表恢复绑定/标题/CRS
  if ( OGRLayerH metaLayer = GDALDatasetGetLayerByName( ds.get(), "source_sink_meta" ) )
  {
    OGR_L_ResetReading( metaLayer );
    while ( OGRFeatureH raw = OGR_L_GetNextFeature( metaLayer ) )
    {
      FeaturePtr feat( raw );
      if ( readStringField( feat.get(), "meta_key" ) == QLatin1String( "document_json" ) )
      {
        const QByteArray bytes = readStringField( feat.get(), "meta_val" ).toUtf8();
        QJsonParseError pe;
        const QJsonDocument jdoc = QJsonDocument::fromJson( bytes, &pe );
        if ( pe.error != QJsonParseError::NoError || !jdoc.isObject() )
        {
          return paleo::Result<SystemDocument>::error(
              QStringLiteral( "sourcesink.meta_corrupt" ),
              QStringLiteral( "source_sink_meta 元数据 JSON 损坏：%1" )
                  .arg( pe.error != QJsonParseError::NoError ? pe.errorString()
                                                             : QStringLiteral( "根节点不是 JSON 对象" ) ) );
        }
        const auto metaRes = fromJson( jdoc.object() );
        if ( !metaRes )
        {
          return paleo::Result<SystemDocument>::error(
              metaRes.code(),
              QStringLiteral( "source_sink_meta 元数据校验失败：%1" ).arg( metaRes.message() ) );
        }
        const SystemDocument &metaDoc = metaRes.value();
        doc.schemaVersion = metaDoc.schemaVersion;
        doc.title = metaDoc.title;
        doc.crsWkt = metaDoc.crsWkt;
        doc.binding = metaDoc.binding;
      }
    }
  }

  if ( OGRLayerH srcLayer = GDALDatasetGetLayerByName( ds.get(), "sources" ) )
  {
    if ( doc.crsWkt.isEmpty() )
    {
      if ( OGRSpatialReferenceH srs = OGR_L_GetSpatialRef( srcLayer ) )
      {
        char *wkt = nullptr;
        if ( OSRExportToWkt( srs, &wkt ) == OGRERR_NONE && wkt )
        {
          doc.crsWkt = QString::fromUtf8( wkt );
          CPLFree( wkt );
        }
      }
    }
    OGR_L_ResetReading( srcLayer );
    while ( OGRFeatureH raw = OGR_L_GetNextFeature( srcLayer ) )
    {
      FeaturePtr feat( raw );
      OGRGeometryH geom = OGR_F_GetGeometryRef( feat.get() );
      if ( !geom || wkbFlatten( OGR_G_GetGeometryType( geom ) ) != wkbPoint )
        continue;
      SourceFeature s;
      s.id = readStringField( feat.get(), "feature_id" );
      if ( s.id.isEmpty() )
        s.id = nextSourceId( doc );
      s.name = readStringField( feat.get(), "name" );
      s.point = QPointF( OGR_G_GetX( geom, 0 ), OGR_G_GetY( geom, 0 ) );
      const int azIdx = OGR_F_GetFieldIndex( feat.get(), "azimuthDeg" );
      const double rawAz = azIdx >= 0
                               ? readDoubleField( feat.get(), "azimuthDeg", 0.0 )
                               : readDoubleField( feat.get(), "azimuth_deg", 0.0 );
      s.azimuthDeg = normalizeAzimuthDeg( rawAz );
      s.linkId = readStringField( feat.get(), "link_id" );
      s.note = readStringField( feat.get(), "note" );
      s.colorHex = readStringField( feat.get(), "color_hex" );
      if ( OGR_F_GetFieldIndex( feat.get(), "origin_kind" ) >= 0 )
      {
        const double kNan = std::numeric_limits<double>::quiet_NaN();
        s.origin.kind = originKindFromString( readStringField( feat.get(), "origin_kind" ) );
        s.origin.sectionId = readStringField( feat.get(), "origin_section_id" );
        s.origin.sectionTitle = readStringField( feat.get(), "origin_section_title" );
        s.origin.markerId = readStringField( feat.get(), "origin_marker_id" );
        s.origin.markerLabel = readStringField( feat.get(), "origin_marker_label" );
        s.origin.twtMs = readDoubleField( feat.get(), "origin_twt_ms", kNan );
        s.origin.depthM = readDoubleField( feat.get(), "origin_depth_m", kNan );
        s.origin.horizonName = readStringField( feat.get(), "origin_horizon" );
        s.origin.originStale = readIntField( feat.get(), "origin_stale", 0 ) != 0;
        s.origin.staleReason = readStringField( feat.get(), "origin_stale_reason" );
      }
      doc.sources.append( s );
    }
  }

  if ( OGRLayerH snkLayer = GDALDatasetGetLayerByName( ds.get(), "sinks" ) )
  {
    OGR_L_ResetReading( snkLayer );
    while ( OGRFeatureH raw = OGR_L_GetNextFeature( snkLayer ) )
    {
      FeaturePtr feat( raw );
      OGRGeometryH geom = OGR_F_GetGeometryRef( feat.get() );
      const QVector<SinkPolygonPart> parts = ogrGeometryToSinkParts( geom );
      if ( parts.isEmpty() )
        continue;
      SinkFeature k;
      k.id = readStringField( feat.get(), "feature_id" );
      if ( k.id.isEmpty() )
        k.id = nextSinkId( doc );
      k.name = readStringField( feat.get(), "name" );
      setSinkParts( &k, parts );
      k.linkId = readStringField( feat.get(), "link_id" );
      k.note = readStringField( feat.get(), "note" );
      k.fillColorHex = readStringField( feat.get(), "fill_hex" );
      k.strokeColorHex = readStringField( feat.get(), "stroke_hex" );
      if ( OGR_F_GetFieldIndex( feat.get(), "origin_kind" ) >= 0 ||
           OGR_F_GetFieldIndex( feat.get(), "orig_kind" ) >= 0 )
      {
        k.origin.kind = sinkOriginKindFromString( readFieldAny( feat.get(), "origin_kind", "orig_kind" ) );
        k.origin.mapAssetId = readFieldAny( feat.get(), "origin_asset_id", "orig_asset" );
        k.origin.mapTitle = readStringField( feat.get(), "origin_map_title" );
        k.origin.mapVersionId = readFieldAny( feat.get(), "origin_version_id", "orig_ver" );
        k.origin.featureUid = readFieldAny( feat.get(), "origin_feature_uid", "orig_fuid" );
        k.origin.faciesCode = readFieldAny( feat.get(), "origin_facies_code", "fac_code" );
        k.origin.faciesName = readFieldAny( feat.get(), "origin_facies_name", "fac_name" );
        k.origin.originStale = ( OGR_F_GetFieldIndex( feat.get(), "origin_stale" ) >= 0
                                     ? readIntField( feat.get(), "origin_stale", 0 )
                                     : readIntField( feat.get(), "orig_stale", 0 ) ) != 0;
        k.origin.staleReason = readStringField( feat.get(), "origin_stale_reason" );
      }
      doc.sinks.append( k );
    }
  }

  doc.schemaVersion = kSchemaVersion; // 读 v1/v2 时自动升级到 v3
  return paleo::Result<SystemDocument>::ok( std::move( doc ) );
}

bool SourceSinkStore::needsWorkingCopyUpgrade( const QString &gpkgPath )
{
  if ( !QFileInfo::exists( gpkgPath ) )
    return false;
  ensureGdalRegistered();
  CPLErrorReset();
  DatasetPtr ds( GDALOpenEx( gpkgPath.toUtf8().constData(),
                             GDAL_OF_VECTOR | GDAL_OF_READONLY, nullptr, nullptr, nullptr ) );
  if ( !ds )
    return false;
  OGRLayerH snkLayer = GDALDatasetGetLayerByName( ds.get(), "sinks" );
  if ( !snkLayer )
    return true;
  if ( wkbFlatten( OGR_L_GetGeomType( snkLayer ) ) != wkbMultiPolygon )
    return true;
  if ( OGR_FD_GetFieldIndex( OGR_L_GetLayerDefn( snkLayer ), "origin_asset_id" ) < 0 )
    return true;
  if ( OGRLayerH metaLayer = GDALDatasetGetLayerByName( ds.get(), "source_sink_meta" ) )
  {
    OGR_L_ResetReading( metaLayer );
    while ( OGRFeatureH raw = OGR_L_GetNextFeature( metaLayer ) )
    {
      FeaturePtr feat( raw );
      if ( readStringField( feat.get(), "meta_key" ) == QLatin1String( "document_json" ) )
      {
        const auto jdoc = QJsonDocument::fromJson( readStringField( feat.get(), "meta_val" ).toUtf8() );
        if ( jdoc.isObject() )
        {
          const int sv = jdoc.object().value( QStringLiteral( "schemaVersion" ) ).toInt( 0 );
          if ( sv < kSchemaVersion )
            return true;
        }
      }
    }
  }
  return false;
}

QString SourceSinkStore::workingCopyPath( const QString &draftId ) const {
  if ( m_projectDir.trimmed().isEmpty() || !isSafeDraftIdSegment( draftId ) ) return QString();
  const QString rootPath = QDir::cleanPath( QDir( m_projectDir ).absoluteFilePath( QStringLiteral( "artifacts/working/source_sink" ) ) );
  const QString candidate = QDir::cleanPath( QDir( rootPath ).filePath( QStringLiteral( "%1/%2" ).arg( draftId, payloadFileName() ) ) );
  const QString rootPrefix = rootPath.endsWith( QLatin1Char( '/' ) ) ? rootPath : ( rootPath + QLatin1Char( '/' ) );
  if ( !candidate.startsWith( rootPrefix ) ) return QString();
  const QString canonicalRoot = QFileInfo( rootPath ).canonicalFilePath();
  if ( !canonicalRoot.isEmpty() ) {
    const QString canonicalDraft = QFileInfo( QFileInfo( candidate ).absolutePath() ).canonicalFilePath();
    const QString cPrefix = canonicalRoot.endsWith( QLatin1Char( '/' ) ) ? canonicalRoot : ( canonicalRoot + QLatin1Char( '/' ) );
    if ( !canonicalDraft.isEmpty() && !canonicalDraft.startsWith( cPrefix ) ) return QString();
  }
  return candidate;
}

QStringList SourceSinkStore::assetIds() const
{
  QStringList out;
  if ( m_catalog == nullptr )
    return out;
  for ( const CatalogAsset &a : m_catalog->assets() )
    if ( a.type == assetType() )
      out.append( a.id );
  return out;
}

QString SourceSinkStore::assetIdForUnit( const QString &unitId ) const
{
  if ( m_catalog == nullptr || unitId.trimmed().isEmpty() )
    return QString();
  for ( const CatalogAsset &a : m_catalog->assets() )
  {
    if ( a.type != assetType() )
      continue;
    const CatalogVersion v = m_catalog->currentVersion( a.id );
    if ( v.extra.value( QStringLiteral( "unitId" ) ).toString() == unitId )
      return a.id;
  }
  return QString();
}

paleo::Result<SystemDocument> SourceSinkStore::load( const QString &assetId ) const
{
  if ( m_catalog == nullptr )
    return paleo::Result<SystemDocument>::error( QStringLiteral( "sourcesink.no_catalog" ),
                                                 QStringLiteral( "catalog 未接线" ) );
  const CatalogAsset asset = m_catalog->assetById( assetId );
  if ( asset.id.isEmpty() || asset.type != assetType() )
    return paleo::Result<SystemDocument>::error( QStringLiteral( "sourcesink.asset_not_found" ),
                                                 QStringLiteral( "未找到源汇系统资产：%1" ).arg( assetId ) );
  const CatalogVersion ver = m_catalog->currentVersion( assetId );
  if ( ver.id.isEmpty() )
    return paleo::Result<SystemDocument>::error( QStringLiteral( "sourcesink.version_missing" ),
                                                 QStringLiteral( "源汇系统资产缺少当前版本：%1" ).arg( assetId ) );
  const QString abs = DataCatalog::resolvedVersionPath( m_projectDir, ver );
  if ( abs.isEmpty() )
    return paleo::Result<SystemDocument>::error( QStringLiteral( "sourcesink.invalid_path" ),
                                                 QStringLiteral( "源汇版本路径不合法：%1" ).arg( ver.path ) );

  auto docRes = readGpkg( abs );
  if ( !docRes )
    return docRes;
  SystemDocument doc = docRes.value();

  if ( !doc.binding.isBound() )
    doc.binding = bindingFromCatalogExtra( ver.extra );
  if ( doc.title.isEmpty() )
    doc.title = asset.displayName;

  // 直接绑定两级地震层段的文档不走 SequenceFramework 刷新（否则无手工格架时会误标 stale）。
  if ( doc.binding.isStratigraphicUnit() )
  {
    doc.binding.stale = false;
    doc.binding.staleReason.clear();
  }
  else
  {
    // 对照当前地层格架检测单元改名/删除（保留原 unitPath 供显示并标记 stale）。
    SequenceFramework::FrameworkStore fwStore( m_catalog, m_projectDir );
    SequenceFramework::Framework currentFw;
    QString fwErr;
    const QString currentFwAssetId = fwStore.assetId();
    const QString currentFwVerId = currentFwAssetId.isEmpty()
                                       ? QString()
                                       : m_catalog->currentVersion( currentFwAssetId ).id;
    if ( fwStore.load( &currentFw, &fwErr ) )
      refreshFrameworkBinding( &doc.binding, currentFw, currentFwAssetId, currentFwVerId );
  }

  return paleo::Result<SystemDocument>::ok( std::move( doc ) );
}

paleo::Result<SaveResult> SourceSinkStore::saveVersion( const QString &existingAssetId,
                                                        const SystemDocument &doc,
                                                        const QString &stage,
                                                        const QVariantList &mapExports )
{
  if ( m_catalog == nullptr )
    return paleo::Result<SaveResult>::error( QStringLiteral( "sourcesink.no_catalog" ),
                                             QStringLiteral( "catalog 未接线" ) );
  if ( m_catalog->refusesWrites() )
    return paleo::Result<SaveResult>::error( QStringLiteral( "sourcesink.read_only" ),
                                             QStringLiteral( "工程处于只读状态，拒绝写入源汇系统" ) );
  if ( m_projectDir.isEmpty() )
    return paleo::Result<SaveResult>::error( QStringLiteral( "sourcesink.empty_project_dir" ),
                                             QStringLiteral( "工程目录为空，源汇系统未保存" ) );

  SystemDocument toSave = doc;
  if ( toSave.crsWkt.trimmed().isEmpty() )
    toSave.crsWkt = DataCatalog::localGridCrsWkt();
  if ( toSave.title.trimmed().isEmpty() )
  {
    const QString label = toSave.binding.unitPath.isEmpty() ? toSave.binding.unitId : toSave.binding.unitPath;
    toSave.title = QStringLiteral( "%1 源汇系统" ).arg( label );
  }

  const paleo::VoidResult v = validateDocument( toSave );
  if ( !v )
    return paleo::Result<SaveResult>::error( v.code(), v.message() );

  const QString effectiveStage = stage.trimmed().isEmpty() ? QStringLiteral( "DERIVED" ) : stage.trimmed().toUpper();
  DataCatalog::BatchSave batch( m_catalog );

  QString aid = existingAssetId.trimmed();
  if ( aid.isEmpty() )
    aid = assetIdForUnit( toSave.binding.unitId );

  if ( aid.isEmpty() )
  {
    CatalogAsset asset;
    asset.id = m_catalog->nextAssetId();
    asset.type = assetType();
    asset.format = QStringLiteral( "gpkg" );
    asset.displayName = toSave.title;
    QString aerr;
    if ( !m_catalog->addAsset( asset, &aerr ) )
    {
      batch.abort();
      return paleo::Result<SaveResult>::error( QStringLiteral( "sourcesink.catalog_add_asset" ), aerr );
    }
    aid = asset.id;
  }
  else if ( m_catalog->assetById( aid ).id.isEmpty() )
  {
    batch.abort();
    return paleo::Result<SaveResult>::error( QStringLiteral( "sourcesink.asset_missing" ),
                                             QStringLiteral( "源汇系统资产不存在：%1" ).arg( aid ) );
  }

  const QString vid = m_catalog->nextVersionId();
  const QString rel = DataCatalog::managedPath( effectiveStage, aid, vid, payloadFileName() );
  const QString abs = QDir( m_projectDir ).filePath( rel );
  const paleo::VoidResult w = writeGpkg( abs, toSave );
  if ( !w )
  {
    batch.abort();
    return paleo::Result<SaveResult>::error( w.code(), w.message() );
  }

  const CatalogVersion prev = m_catalog->currentVersion( aid );
  CatalogVersion ver;
  ver.id = vid;
  ver.assetId = aid;
  ver.stage = effectiveStage;
  ver.versionNumber = prev.id.isEmpty() ? 1 : prev.versionNumber + 1;
  ver.managed = true;
  ver.path = rel;
  ver.fileName = payloadFileName();
  ver.sha256 = sha256OfFile( abs );
  if ( !prev.id.isEmpty() )
    ver.parentVersionIds = { prev.id };

  QVariantMap extra = bindingToCatalogExtra( toSave );
  if ( toSave.binding.isStratigraphicUnit() )
    extra.insert( QStringLiteral( "horizon" ), toSave.binding.analysisKey() );
  else if ( !toSave.binding.topHorizon.isEmpty() )
    extra.insert( QStringLiteral( "horizon" ), toSave.binding.topHorizon );
  if ( !mapExports.isEmpty() )
    extra.insert( QStringLiteral( "map_exports" ), mapExports );
  ver.extra = extra;

  QString vErr;
  if ( !m_catalog->addVersion( ver, &vErr ) )
  {
    batch.abort();
    QFile::remove( abs ); // 版本未入库：刚写的受管文件就地清掉
    return paleo::Result<SaveResult>::error( QStringLiteral( "sourcesink.catalog_add_version" ), vErr );
  }

  QString fErr;
  if ( !batch.flush( &fErr ) )
  {
    QFile::remove( abs ); // 批次未落库：不留孤儿受管文件
    return paleo::Result<SaveResult>::error(
        QStringLiteral( "sourcesink.catalog_commit" ),
        fErr.isEmpty() ? QStringLiteral( "源汇系统版本落盘失败" ) : fErr );
  }
  return paleo::Result<SaveResult>::ok( SaveResult{ aid, vid } );
}

} // namespace SourceSink

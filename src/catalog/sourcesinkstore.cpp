// 层：数据
#include "sourcesinkstore.h"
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
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

#include <cmath>
#include <limits>
#include <memory>

namespace SourceSink
{

namespace
{

using paleo::io_detail::ensureGdalRegistered;

struct DatasetDeleter
{
  void operator()( GDALDatasetH ds ) const
  {
    if ( ds )
      GDALClose( ds );
  }
};
using DatasetPtr = std::unique_ptr<void, DatasetDeleter>;

// 显式关闭并检查 GDALClose 结果（DatasetPtr 的 deleter 吞掉关闭错误）。
bool closeDataset( DatasetPtr &ds, QString *error )
{
  if ( !ds )
    return true;
  GDALDatasetH raw = ds.release();
  CPLErrorReset();
  if ( GDALClose( raw ) != CE_None )
  {
    if ( error )
      *error = QString::fromUtf8( CPLGetLastErrorMsg() );
    return false;
  }
  return true;
}

struct SrsDeleter
{
  void operator()( OGRSpatialReferenceH srs ) const
  {
    if ( srs )
      OSRDestroySpatialReference( srs );
  }
};
using SrsPtr = std::unique_ptr<void, SrsDeleter>;

struct FeatureDeleter
{
  void operator()( OGRFeatureH f ) const
  {
    if ( f )
      OGR_F_Destroy( f );
  }
};
using FeaturePtr = std::unique_ptr<void, FeatureDeleter>;

struct GeomDeleter
{
  void operator()( OGRGeometryH g ) const
  {
    if ( g )
      OGR_G_DestroyGeometry( g );
  }
};
using GeomPtr = std::unique_ptr<void, GeomDeleter>;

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
bool commitShpFamily( const QString &tmpShp, const QString &finalShp, QString *error )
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
        if ( error )
          *error = QStringLiteral( "替换 %1 失败" ).arg( dst );
        removeShpFamily( tmpShp );
        return false;
      }
    }
    else
    {
      QFile::remove( dst );
    }
  }
  removeShpFamily( tmpShp );
  return true;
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

bool writeSourcesLayer( GDALDatasetH ds, OGRSpatialReferenceH srs,
                        const QVector<SourceFeature> &sources,
                        const char *layerName, QString *error,
                        bool includeProvenance = true )
{
  OGRLayerH layer = GDALDatasetCreateLayer( ds, layerName, srs, wkbPoint, nullptr );
  if ( !layer )
  {
    if ( error )
      *error = QStringLiteral( "创建 sources 点图层失败：%1" ).arg( QString::fromUtf8( CPLGetLastErrorMsg() ) );
    return false;
  }
  if ( !createField( layer, "feature_id", OFTString ) ||
       !createField( layer, "name", OFTString ) ||
       !createField( layer, "azimuthDeg", OFTReal ) ||
       !createField( layer, "link_id", OFTString ) ||
       !createField( layer, "note", OFTString ) ||
       !createField( layer, "color_hex", OFTString ) )
  {
    if ( error )
      *error = QStringLiteral( "创建 sources 字段失败" );
    return false;
  }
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
    {
      if ( error )
        *error = QStringLiteral( "创建 sources 溯源字段失败" );
      return false;
    }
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
    {
      if ( error )
        *error = QStringLiteral( "写入源要素失败：%1" ).arg( s.id );
      return false;
    }
  }
  return true;
}

bool writeSinksLayer( GDALDatasetH ds, OGRSpatialReferenceH srs,
                      const QVector<SinkFeature> &sinks,
                      const char *layerName, QString *error )
{
  OGRLayerH layer = GDALDatasetCreateLayer( ds, layerName, srs, wkbPolygon, nullptr );
  if ( !layer )
  {
    if ( error )
      *error = QStringLiteral( "创建 sinks 面图层失败：%1" ).arg( QString::fromUtf8( CPLGetLastErrorMsg() ) );
    return false;
  }
  if ( !createField( layer, "feature_id", OFTString ) ||
       !createField( layer, "name", OFTString ) ||
       !createField( layer, "link_id", OFTString ) ||
       !createField( layer, "note", OFTString ) ||
       !createField( layer, "fill_hex", OFTString ) ||
       !createField( layer, "stroke_hex", OFTString ) )
  {
    if ( error )
      *error = QStringLiteral( "创建 sinks 字段失败" );
    return false;
  }

  OGRFeatureDefnH defn = OGR_L_GetLayerDefn( layer );
  for ( const SinkFeature &k : sinks )
  {
    FeaturePtr feat( OGR_F_Create( defn ) );
    OGR_F_SetFieldString( feat.get(), OGR_F_GetFieldIndex( feat.get(), "feature_id" ), k.id.toUtf8().constData() );
    OGR_F_SetFieldString( feat.get(), OGR_F_GetFieldIndex( feat.get(), "name" ), k.name.toUtf8().constData() );
    OGR_F_SetFieldString( feat.get(), OGR_F_GetFieldIndex( feat.get(), "link_id" ), k.linkId.toUtf8().constData() );
    OGR_F_SetFieldString( feat.get(), OGR_F_GetFieldIndex( feat.get(), "note" ), k.note.toUtf8().constData() );
    OGR_F_SetFieldString( feat.get(), OGR_F_GetFieldIndex( feat.get(), "fill_hex" ), k.fillColorHex.toUtf8().constData() );
    OGR_F_SetFieldString( feat.get(), OGR_F_GetFieldIndex( feat.get(), "stroke_hex" ), k.strokeColorHex.toUtf8().constData() );

    const QPolygonF ring = closedRing( k.polygon );
    GeomPtr poly( OGR_G_CreateGeometry( wkbPolygon ) );
    OGRGeometryH lr = OGR_G_CreateGeometry( wkbLinearRing );
    for ( const QPointF &pt : ring )
      OGR_G_AddPoint_2D( lr, pt.x(), pt.y() );
    OGR_G_AddGeometryDirectly( poly.get(), lr );
    for ( const QPolygonF &hole : k.holes )
    {
      const QPolygonF holeRing = closedRing( hole );
      if ( holeRing.size() < 4 )
        continue;
      OGRGeometryH holeLr = OGR_G_CreateGeometry( wkbLinearRing );
      for ( const QPointF &pt : holeRing )
        OGR_G_AddPoint_2D( holeLr, pt.x(), pt.y() );
      OGR_G_AddGeometryDirectly( poly.get(), holeLr );
    }
    OGR_F_SetGeometry( feat.get(), poly.get() );
    if ( OGR_L_CreateFeature( layer, feat.get() ) != OGRERR_NONE )
    {
      if ( error )
        *error = QStringLiteral( "写入汇要素失败：%1" ).arg( k.id );
      return false;
    }
  }
  return true;
}

bool isSafeDraftIdSegment( const QString &raw )
{
  const QString s = raw.trimmed();
  if ( s.isEmpty() || s == QLatin1String( "." ) || s == QLatin1String( ".." ) )
    return false;
  if ( s != raw )
    return false;
  if ( QDir::isAbsolutePath( s ) )
    return false;
  for ( const QChar ch : s )
  {
    const ushort code = ch.unicode();
    if ( code < 0x20 || code == 0x7F )
      return false;
    if ( ch == QLatin1Char( '/' ) || ch == QLatin1Char( '\\' ) || ch == QLatin1Char( ':' ) )
      return false;
  }
  return true;
}

} // namespace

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

  QString layerErr;
  if ( !writeSourcesLayer( ds.get(), srs.get(), doc.sources, "sources", &layerErr ) ||
       !writeSinksLayer( ds.get(), srs.get(), doc.sinks, "sinks", &layerErr ) )
  {
    ds.reset();
    removeIfExists( tmpPath );
    return paleo::VoidResult::error( QStringLiteral( "sourcesink.gpkg_layer_write_failed" ), layerErr );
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

  QString closeErr;
  if ( !closeDataset( ds, &closeErr ) )
  {
    removeIfExists( tmpPath );
    return paleo::VoidResult::error( QStringLiteral( "sourcesink.gpkg_close_failed" ),
                                     QStringLiteral( "关闭源汇 GPKG 失败：%1" ).arg( closeErr ) );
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
      if ( !geom )
        continue;
      const OGRwkbGeometryType flatType = wkbFlatten( OGR_G_GetGeometryType( geom ) );
      QVector<OGRGeometryH> polygons;
      if ( flatType == wkbPolygon )
      {
        polygons.append( geom );
      }
      else if ( flatType == wkbMultiPolygon )
      {
        const int nPolys = OGR_G_GetGeometryCount( geom );
        for ( int p = 0; p < nPolys; ++p )
        {
          if ( OGRGeometryH sub = OGR_G_GetGeometryRef( geom, p ) )
            polygons.append( sub );
        }
      }
      else
      {
        continue;
      }
      const QString baseId = readStringField( feat.get(), "feature_id" );
      const QString baseName = readStringField( feat.get(), "name" );
      const QString baseLinkId = readStringField( feat.get(), "link_id" );
      const QString baseNote = readStringField( feat.get(), "note" );
      const QString baseFill = readStringField( feat.get(), "fill_hex" );
      const QString baseStroke = readStringField( feat.get(), "stroke_hex" );
      for ( int pIdx = 0; pIdx < polygons.size(); ++pIdx )
      {
        OGRGeometryH polyGeom = polygons[pIdx];
        const int nRings = OGR_G_GetGeometryCount( polyGeom );
        if ( nRings <= 0 )
          continue;
        OGRGeometryH outerRing = OGR_G_GetGeometryRef( polyGeom, 0 );
        if ( !outerRing )
          continue;
        SinkFeature k;
        k.id = ( baseId.isEmpty() || pIdx > 0 ) ? nextSinkId( doc ) : baseId;
        k.name = baseName;
        const int nPts = OGR_G_GetPointCount( outerRing );
        for ( int i = 0; i < nPts; ++i )
          k.polygon.append( QPointF( OGR_G_GetX( outerRing, i ), OGR_G_GetY( outerRing, i ) ) );
        k.polygon = closedRing( k.polygon );
        for ( int r = 1; r < nRings; ++r )
        {
          OGRGeometryH innerRing = OGR_G_GetGeometryRef( polyGeom, r );
          if ( !innerRing )
            continue;
          QPolygonF hole;
          const int nHolePts = OGR_G_GetPointCount( innerRing );
          for ( int i = 0; i < nHolePts; ++i )
            hole.append( QPointF( OGR_G_GetX( innerRing, i ), OGR_G_GetY( innerRing, i ) ) );
          hole = closedRing( hole );
          if ( hole.size() >= 4 )
            k.holes.append( std::move( hole ) );
        }
        k.linkId = baseLinkId;
        k.note = baseNote;
        k.fillColorHex = baseFill;
        k.strokeColorHex = baseStroke;
        doc.sinks.append( std::move( k ) );
      }
    }
  }

  return paleo::Result<SystemDocument>::ok( std::move( doc ) );
}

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
    QString layerErr;
    const auto writeShp = [&]( const QString &shpPath, bool sourcesLayer ) {
      const QString tmpShp = uniqueTmpPath( shpPath );
      removeShpFamily( tmpShp );
      DatasetPtr ds( GDALCreate( drv, tmpShp.toUtf8().constData(), 0, 0, 0, GDT_Unknown, nullptr ) );
      const bool wrote = ds && ( sourcesLayer
                                     ? writeSourcesLayer( ds.get(), srs.get(), doc.sources, "sources", &layerErr, false )
                                     : writeSinksLayer( ds.get(), srs.get(), doc.sinks, "sinks", &layerErr ) );
      if ( !wrote )
      {
        ds.reset();
        removeShpFamily( tmpShp );
        return false;
      }
      QString closeErr;
      if ( !closeDataset( ds, &closeErr ) )
      {
        removeShpFamily( tmpShp );
        if ( layerErr.isEmpty() )
          layerErr = closeErr;
        return false;
      }
      return commitShpFamily( tmpShp, shpPath, &layerErr );
    };
    const auto shpFailed = [&]() {
      return paleo::Result<QStringList>::error(
          QStringLiteral( "sourcesink.shp_write_failed" ),
          layerErr.isEmpty() ? QStringLiteral( "写入 Shapefile 失败" ) : layerErr );
    };

    if ( !doc.sources.isEmpty() )
    {
      if ( !writeShp( srcShp, true ) )
        return shpFailed();
      written.append( srcShp );
    }
    if ( !doc.sinks.isEmpty() )
    {
      if ( !writeShp( snkShp, false ) )
        return shpFailed();
      written.append( snkShp );
    }
    if ( written.isEmpty() )
    {
      // 空文档也导出空 sources 层，保证输出可追踪。
      if ( !writeShp( srcShp, true ) )
        return shpFailed();
      written.append( srcShp );
    }
    return paleo::Result<QStringList>::ok( std::move( written ) );
  }

  if ( fmt == QLatin1String( "geojson" ) )
  {
    // GeoJSON 原生支持混合 Point + Polygon FeatureCollection，并保留 azimuthDeg 字段。
    QJsonObject fc;
    fc.insert( QStringLiteral( "type" ), QStringLiteral( "FeatureCollection" ) );
    fc.insert( QStringLiteral( "name" ), doc.title.isEmpty() ? doc.binding.unitPath : doc.title );
    QJsonArray features;

    for ( const SourceFeature &s : doc.sources )
    {
      QJsonObject geom;
      geom.insert( QStringLiteral( "type" ), QStringLiteral( "Point" ) );
      QJsonArray coords;
      coords.append( s.point.x() );
      coords.append( s.point.y() );
      geom.insert( QStringLiteral( "coordinates" ), coords );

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
        if ( !s.origin.sectionId.isEmpty() ) props.insert( QStringLiteral( "originSectionId" ), s.origin.sectionId );
        if ( !s.origin.sectionTitle.isEmpty() ) props.insert( QStringLiteral( "originSectionTitle" ), s.origin.sectionTitle );
        if ( !s.origin.markerId.isEmpty() ) props.insert( QStringLiteral( "originMarkerId" ), s.origin.markerId );
        if ( !s.origin.markerLabel.isEmpty() ) props.insert( QStringLiteral( "originMarkerLabel" ), s.origin.markerLabel );
        if ( std::isfinite( s.origin.twtMs ) ) props.insert( QStringLiteral( "originTwtMs" ), s.origin.twtMs );
        if ( std::isfinite( s.origin.depthM ) ) props.insert( QStringLiteral( "originDepthM" ), s.origin.depthM );
        if ( !s.origin.horizonName.isEmpty() ) props.insert( QStringLiteral( "originHorizon" ), s.origin.horizonName );
        props.insert( QStringLiteral( "originStale" ), s.origin.originStale );
        if ( !s.origin.staleReason.isEmpty() ) props.insert( QStringLiteral( "originStaleReason" ), s.origin.staleReason );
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
      geom.insert( QStringLiteral( "type" ), QStringLiteral( "Polygon" ) );
      QJsonArray ringArr;
      const QPolygonF ring = closedRing( k.polygon );
      for ( const QPointF &pt : ring )
      {
        QJsonArray xy;
        xy.append( pt.x() );
        xy.append( pt.y() );
        ringArr.append( xy );
      }
      QJsonArray rings;
      rings.append( ringArr );
      for ( const QPolygonF &hole : k.holes )
      {
        const QPolygonF holeRing = closedRing( hole );
        if ( holeRing.size() < 4 )
          continue;
        QJsonArray holeArr;
        for ( const QPointF &pt : holeRing )
        {
          QJsonArray xy;
          xy.append( pt.x() );
          xy.append( pt.y() );
          holeArr.append( xy );
        }
        rings.append( holeArr );
      }
      geom.insert( QStringLiteral( "coordinates" ), rings );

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

  return paleo::Result<QStringList>::error(
      QStringLiteral( "sourcesink.unsupported_format" ),
      QStringLiteral( "不支持的矢量导出格式：%1" ).arg( format ) );
}

QString SourceSinkStore::workingCopyPath( const QString &draftId ) const
{
  if ( m_projectDir.trimmed().isEmpty() || !isSafeDraftIdSegment( draftId ) )
    return QString();
  const QString rootPath = QDir::cleanPath(
      QDir( m_projectDir ).absoluteFilePath( QStringLiteral( "artifacts/working/source_sink" ) ) );
  const QString candidate = QDir::cleanPath(
      QDir( rootPath ).filePath( QStringLiteral( "%1/%2" ).arg( draftId, payloadFileName() ) ) );
  const QString rootPrefix = rootPath.endsWith( QLatin1Char( '/' ) )
                                 ? rootPath
                                 : ( rootPath + QLatin1Char( '/' ) );
  if ( !candidate.startsWith( rootPrefix ) )
    return QString();
  const QString canonicalRoot = QFileInfo( rootPath ).canonicalFilePath();
  if ( !canonicalRoot.isEmpty() )
  {
    const QString canonicalDraft = QFileInfo( QFileInfo( candidate ).absolutePath() ).canonicalFilePath();
    if ( !canonicalDraft.isEmpty() )
    {
      const QString cPrefix = canonicalRoot.endsWith( QLatin1Char( '/' ) )
                                  ? canonicalRoot
                                  : ( canonicalRoot + QLatin1Char( '/' ) );
      if ( !canonicalDraft.startsWith( cPrefix ) )
        return QString();
    }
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
  if ( !toSave.binding.topHorizon.isEmpty() )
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

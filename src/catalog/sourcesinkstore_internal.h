// 层：数据
#pragma once

#include "../domain/result.h"
#include "../domain/sourcesink/sourcesinksystem.h"

#include <gdal.h>
#include <ogr_api.h>
#include <ogr_srs_api.h>

#include <QString>
#include <QVector>
#include <memory>

namespace SourceSink::store_detail
{

struct DatasetDeleter
{
  void operator()( GDALDatasetH ds ) const
  {
    if ( ds )
      GDALClose( ds );
  }
};
using DatasetPtr = std::unique_ptr<void, DatasetDeleter>;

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

paleo::VoidResult closeDataset( DatasetPtr &ds );
SrsPtr makeSrsFromWkt( const QString &wkt );
bool createField( OGRLayerH layer, const char *name, OGRFieldType type );
bool removeIfExists( const QString &path );
QString uniqueTmpPath( const QString &path );
void removeShpFamily( const QString &shpPath );
paleo::VoidResult commitShpFamily( const QString &tmpShp, const QString &finalShp );
paleo::VoidResult writeSourcesLayer( GDALDatasetH ds, OGRSpatialReferenceH srs,
                                     const QVector<SourceFeature> &sources,
                                     const char *layerName,
                                     bool includeProvenance = true );
paleo::VoidResult writeSinksLayer( GDALDatasetH ds, OGRSpatialReferenceH srs,
                                   const QVector<SinkFeature> &sinks,
                                   const char *layerName,
                                   bool includeProvenance = true,
                                   bool shortFieldNames = false );

} // namespace SourceSink::store_detail

// 层：数据
#include "areamodelmaps.h"
#include "areamodel.h"
#include "areamodelmaps_internal.h"

#include "../catalog/datacatalog.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSet>

namespace paleo::area_model
{

namespace
{

QString cleanCanonicalOrAbs( const QString &path )
{
  if ( path.isEmpty() )
    return QString();
  const QFileInfo fi( path );
  QString out = QDir::cleanPath( fi.canonicalFilePath().isEmpty() ? fi.absoluteFilePath()
                                                                  : fi.canonicalFilePath() );
#ifdef Q_OS_WIN
  out = out.toCaseFolded();
#endif
  return out;
}

QSet<QString> readRecycledAssetIds( const QString &projectDir )
{
  QSet<QString> out;
  QFile f( QDir( projectDir ).filePath( QStringLiteral( "artifacts/metadata/recycle_bin.json" ) ) );
  if ( !f.open( QIODevice::ReadOnly ) )
    return out;
  constexpr qint64 kMaxRecycleBinJsonBytes = 16 * 1024 * 1024;
  const QByteArray raw = f.read( kMaxRecycleBinJsonBytes + 1 );
  if ( raw.size() > kMaxRecycleBinJsonBytes )
    return out;
  const QJsonObject root = QJsonDocument::fromJson( raw ).object();
  for ( const QJsonValue &v : root.value( QStringLiteral( "removed" ) ).toArray() )
    out.insert( v.toObject().value( QStringLiteral( "assetId" ) ).toString() );
  return out;
}

bool sameMapRecord( const AreaGeologicalMap &a, const AreaGeologicalMap &b )
{
  return a.mapName == b.mapName &&
         a.mapType == b.mapType &&
         a.areaName == b.areaName &&
         a.stratigraphicNames == b.stratigraphicNames &&
         a.imagePath == b.imagePath &&
         a.sourceFile == b.sourceFile &&
         a.sourceLocation == b.sourceLocation &&
         a.coordinateSystem == b.coordinateSystem &&
         a.georeferenceStatus == b.georeferenceStatus &&
         a.georeferenceFile == b.georeferenceFile &&
         a.description == b.description;
}

} // namespace

bool hasMapDatabase( const QString &projectDir )
{
  if ( projectDir.trimmed().isEmpty() )
    return false;
  return QFileInfo::exists( directory( projectDir ) + QStringLiteral( "/data.sqlite" ) );
}

QString toAreaRelativePath( const QString &projectDir, const QString &absPath )
{
  if ( projectDir.trimmed().isEmpty() || absPath.trimmed().isEmpty() )
    return QString();
  const QFileInfo fi( absPath );
  if ( !fi.isAbsolute() )
    return QDir::fromNativeSeparators( QDir::cleanPath( absPath ) );
  const QDir base( directory( projectDir ) );
  return QDir::fromNativeSeparators( base.relativeFilePath( fi.absoluteFilePath() ) );
}

QString resolveAreaRelativePath( const QString &projectDir, const QString &relPath )
{
  if ( relPath.trimmed().isEmpty() )
    return QString();
  const QFileInfo fi( relPath );
  if ( fi.isAbsolute() )
    return QDir::cleanPath( fi.absoluteFilePath() );
  if ( projectDir.trimmed().isEmpty() )
    return QDir::cleanPath( relPath );
  return QDir::cleanPath( QDir( directory( projectDir ) ).filePath( relPath ) );
}

QString catalogAssetIdFromMapSource( const QString &sourceFile )
{
  const QString norm = QDir::fromNativeSeparators( sourceFile.trimmed() );
  if ( norm.isEmpty() )
    return QString();
  const QStringList parts = norm.split( QLatin1Char( '/' ), Qt::SkipEmptyParts );
  for ( int i = 0; i + 3 < parts.size(); ++i )
  {
    const QString stage = parts[i].toLower();
    if ( stage == QLatin1String( "raw" ) ||
         stage == QLatin1String( "derived" ) ||
         stage == QLatin1String( "output" ) )
    {
      const QString candidate = parts[i + 1];
      if ( candidate != QLatin1String( "." ) && candidate != QLatin1String( ".." ) &&
           DataCatalog::isSafePathSegment( candidate ) )
        return candidate;
    }
  }
  return QString();
}

paleo::VoidResult findMaps( const QString &projectDir,
                            const QString &area,
                            const QString &type,
                            const QString &stratum,
                            QVector<AreaGeologicalMap> *result )
{
  if ( result )
    result->clear();
  if ( !hasMapDatabase( projectDir ) )
    return paleo::VoidResult::error( QStringLiteral( "area_model.database_missing" ),
                                     QObject::tr( "当前工程尚未建立数据底座" ) );
  return detail::rawFindMaps( directory( projectDir ), area, type, stratum, result );
}

paleo::VoidResult readMap( const QString &projectDir,
                           long long id,
                           AreaGeologicalMap *result )
{
  if ( !hasMapDatabase( projectDir ) )
    return paleo::VoidResult::error( QStringLiteral( "area_model.database_missing" ),
                                     QObject::tr( "当前工程尚未建立数据底座" ) );
  return detail::rawReadMap( directory( projectDir ), id, result );
}

paleo::VoidResult saveMap( const QString &projectDir,
                           long long *id,
                           const AreaGeologicalMap &value )
{
  if ( !hasMapDatabase( projectDir ) )
    return paleo::VoidResult::error( QStringLiteral( "area_model.database_missing" ),
                                     QObject::tr( "当前工程尚未建立数据底座" ) );
  return detail::rawSaveMap( directory( projectDir ), id, value );
}

paleo::VoidResult syncCatalogMaps( const QString &projectDir,
                                   const QVector<CatalogMapSyncInput> &maps,
                                   int *updatedCount )
{
  if ( updatedCount )
    *updatedCount = 0;
  if ( !hasMapDatabase( projectDir ) || maps.isEmpty() )
    return paleo::VoidResult::ok( {} );

  QVector<AreaGeologicalMap> existing;
  const paleo::VoidResult findResult = findMaps( projectDir, QString(), QString(), QString(), &existing );
  if ( !findResult )
    return findResult;

  QHash<QString, AreaGeologicalMap> byAssetId;
  for ( const AreaGeologicalMap &m : existing )
  {
    const QString aid = catalogAssetIdFromMapSource( m.sourceFile );
    if ( !aid.isEmpty() && !byAssetId.contains( aid ) )
      byAssetId.insert( aid, m );
  }

  int count = 0;
  for ( const CatalogMapSyncInput &in : maps )
  {
    if ( in.assetId.trimmed().isEmpty() || in.absSourceFile.trimmed().isEmpty() ||
         in.absPreviewPng.trimmed().isEmpty() )
      continue;

    AreaGeologicalMap rec;
    const auto found = byAssetId.constFind( in.assetId );
    if ( found != byAssetId.cend() )
      rec = *found;

    rec.mapName = in.mapName.trimmed().isEmpty() ? in.assetId : in.mapName.trimmed();
    rec.mapType = in.mapType.trimmed().isEmpty() ? QStringLiteral( "古地理图" ) : in.mapType.trimmed();
    rec.stratigraphicNames.clear();
    if ( !in.horizon.trimmed().isEmpty() )
      rec.stratigraphicNames.append( in.horizon.trimmed() );
    rec.imagePath = toAreaRelativePath( projectDir, in.absPreviewPng );
    rec.sourceFile = toAreaRelativePath( projectDir, in.absSourceFile );
    rec.sourceLocation = in.layerName.trimmed();
    rec.coordinateSystem = in.coordinateSystem.trimmed();
    if ( !rec.coordinateSystem.isEmpty() )
    {
      rec.georeferenceStatus = 1;
      rec.georeferenceFile = rec.sourceFile;
    }
    else
    {
      rec.georeferenceStatus = 0;
      rec.georeferenceFile.clear();
    }
    rec.description = in.description.trimmed();

    if ( found != byAssetId.cend() && sameMapRecord( *found, rec ) )
      continue;

    long long saveId = found != byAssetId.cend() ? static_cast<long long>( found->mapId ) : 0LL;
    const paleo::VoidResult saveResult = saveMap( projectDir, &saveId, rec );
    if ( !saveResult )
      return saveResult;
    rec.mapId = static_cast<int>( saveId );
    byAssetId.insert( in.assetId, rec );
    ++count;
  }

  if ( updatedCount )
    *updatedCount = count;
  return paleo::VoidResult::ok( {} );
}

paleo::VoidResult listExternalMaps( const DataCatalog *catalog,
                                    const QString &projectDir,
                                    const QString &typeFilter,
                                    const QString &stratumFilter,
                                    QVector<AreaGeologicalMap> *result )
{
  if ( result )
    result->clear();
  QVector<AreaGeologicalMap> candidates;
  const paleo::VoidResult findResult = findMaps( projectDir, QString(), typeFilter.trimmed(), stratumFilter.trimmed(),
                                                 &candidates );
  if ( !findResult )
    return findResult;

  QSet<QString> libraryAssetIds;
  QSet<QString> libraryFiles;
  if ( catalog && catalog->isOpen() )
  {
    const QSet<QString> recycled = readRecycledAssetIds( projectDir );
    for ( const CatalogAsset &asset : catalog->assets() )
    {
      if ( asset.type != QLatin1String( "paleogeographic_map" ) || recycled.contains( asset.id ) )
        continue;
      libraryAssetIds.insert( asset.id );
      for ( const CatalogVersion &v : catalog->versionsForAsset( asset.id ) )
      {
        if ( !v.sourceUri.isEmpty() )
          libraryFiles.insert( cleanCanonicalOrAbs( v.sourceUri ) );
        const QString vAbs = DataCatalog::resolvedVersionPath( projectDir, v );
        if ( !vAbs.isEmpty() )
          libraryFiles.insert( cleanCanonicalOrAbs( vAbs ) );
      }
    }
  }

  for ( const AreaGeologicalMap &m : candidates )
  {
    const QString aid = catalogAssetIdFromMapSource( m.sourceFile );
    if ( !aid.isEmpty() && libraryAssetIds.contains( aid ) )
      continue;
    const QString absSrc = resolveAreaRelativePath( projectDir, m.sourceFile );
    const QString key = cleanCanonicalOrAbs( absSrc );
    if ( !key.isEmpty() && libraryFiles.contains( key ) )
      continue;
    if ( result )
      result->append( m );
  }
  return paleo::VoidResult::ok( {} );
}

} // namespace paleo::area_model

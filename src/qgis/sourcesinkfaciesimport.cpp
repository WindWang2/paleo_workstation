// 层：QGIS 封装
#include "sourcesinkfaciesimport.h"
#include "sourcesinkgeom_internal.h"

#include "../catalog/datacatalog.h"
#include "../domain/faciescatalog.h"
#include "constraintcrs.h"
#include "faciespartitionstate.h"
#include "mappingfeatureidentity.h"
#include "qgiscanvascontroller.h"

#include <QFileInfo>
#include <QSet>
#include <algorithm>
#include <cmath>
#include <limits>
#include <memory>

#include <qgscoordinatereferencesystem.h>
#include <qgscoordinatetransform.h>
#include <qgscurve.h>
#include <qgscurvepolygon.h>
#include <qgsexception.h>
#include <qgsfeature.h>
#include <qgsfeatureiterator.h>
#include <qgsgeometry.h>
#include <qgsmapcanvas.h>
#include <qgspointxy.h>
#include <qgsproject.h>
#include <qgsvectorlayer.h>

namespace SourceSink::qgis_detail
{

QVector<SinkPolygonPart> qgsGeometryToSinkParts( const QgsGeometry &rawGeom )
{
  QVector<SinkPolygonPart> out;
  if ( rawGeom.isNull() || rawGeom.isEmpty() || rawGeom.type() != Qgis::GeometryType::Polygon )
    return out;
  QgsGeometry geom = rawGeom;
  if ( QgsWkbTypes::isCurvedType( geom.wkbType() ) && geom.constGet() )
  {
    std::unique_ptr<QgsAbstractGeometry> seg( geom.constGet()->segmentize() );
    if ( seg )
      geom = QgsGeometry( seg.release() );
  }
  const auto readPoly = []( const QgsPolygonXY &polyXY, SinkPolygonPart *part ) {
    if ( polyXY.isEmpty() )
      return false;
    for ( const QgsPointXY &pt : polyXY.first() )
      part->exterior.append( QPointF( pt.x(), pt.y() ) );
    part->exterior = closedRing( part->exterior );
    if ( part->exterior.size() < 4 )
      return false;
    for ( int r = 1; r < polyXY.size(); ++r )
    {
      QPolygonF hole;
      for ( const QgsPointXY &pt : polyXY[r] )
        hole.append( QPointF( pt.x(), pt.y() ) );
      hole = closedRing( hole );
      if ( hole.size() >= 4 )
        part->holes.append( hole );
    }
    return true;
  };
  if ( QgsWkbTypes::isMultiType( geom.wkbType() ) )
  {
    for ( const QgsPolygonXY &polyXY : geom.asMultiPolygon() )
    {
      SinkPolygonPart part;
      if ( readPoly( polyXY, &part ) )
        out.append( std::move( part ) );
    }
  }
  else
  {
    SinkPolygonPart part;
    if ( readPoly( geom.asPolygon(), &part ) )
      out.append( std::move( part ) );
  }
  return out;
}

QgsGeometry sinkPartsToQgsGeometry( const QVector<SinkPolygonPart> &parts, bool asMulti )
{
  QgsMultiPolygonXY mp;
  mp.reserve( parts.size() );
  for ( const SinkPolygonPart &part : parts )
  {
    const QPolygonF ext = closedRing( part.exterior );
    if ( ext.size() < 4 )
      continue;
    QgsPolygonXY polyXY;
    QgsPolylineXY extLine;
    extLine.reserve( ext.size() );
    for ( const QPointF &p : ext )
      extLine.append( QgsPointXY( p.x(), p.y() ) );
    polyXY.append( extLine );
    for ( const QPolygonF &hole : part.holes )
    {
      const QPolygonF ch = closedRing( hole );
      if ( ch.size() < 4 )
        continue;
      QgsPolylineXY hLine;
      hLine.reserve( ch.size() );
      for ( const QPointF &p : ch )
        hLine.append( QgsPointXY( p.x(), p.y() ) );
      polyXY.append( hLine );
    }
    mp.append( polyXY );
  }
  if ( mp.isEmpty() )
    return QgsGeometry();
  if ( !asMulti && mp.size() == 1 )
    return QgsGeometry::fromPolygonXY( mp.first() );
  return QgsGeometry::fromMultiPolygonXY( mp );
}

static int parseFeatureSuffixNumber( const QString &id, const QString &prefix )
{
  if ( !id.startsWith( prefix ) )
    return 0;
  bool ok = false;
  const int n = id.mid( prefix.size() ).toInt( &ok );
  return ( ok && n > 0 ) ? n : 0;
}

// 补齐空编号或与已有要素重复的编号（分割、复制粘贴都会克隆 feature_id）。
// 仅在活动编辑命令宏内部调用，确保与原编辑操作同一步撤销/重做。
bool stampMissingOrDuplicateIds( QgsVectorLayer *vl, bool isSink,
                                 const QHash<QgsFeatureId, QString> &preIds )
{
  if ( !vl || !vl->isEditable() )
    return false;
  const int idIdx = vl->fields().indexOf( QStringLiteral( "feature_id" ) );
  const int nameIdx = vl->fields().indexOf( QStringLiteral( "name" ) );
  const int azIdx = isSink ? -1 : vl->fields().indexOf( QStringLiteral( "azimuthDeg" ) );
  if ( idIdx < 0 )
    return false;

  const QString prefix = isSink ? QStringLiteral( "snk-" ) : QStringLiteral( "src-" );
  QList<QgsFeature> existingFeats;
  QList<QgsFeature> newFeats;
  int maxNum = 0;

  QgsFeatureIterator it = vl->getFeatures();
  QgsFeature f;
  while ( it.nextFeature( f ) )
  {
    const QString curId = f.attribute( idIdx ).toString().trimmed();
    maxNum = std::max( maxNum, parseFeatureSuffixNumber( curId, prefix ) );
    if ( preIds.contains( f.id() ) )
      existingFeats.append( f );
    else
      newFeats.append( f );
  }
  const auto byFid = []( const QgsFeature &a, const QgsFeature &b ) { return a.id() < b.id(); };
  std::sort( existingFeats.begin(), existingFeats.end(), byFid );
  std::sort( newFeats.begin(), newFeats.end(), byFid );

  QSet<QString> claimed;
  QList<QgsFeature> needsStamp;
  const auto fillDefaultsIfNew = [&]( const QgsFeature &feat, const QString &labelId ) {
    if ( preIds.contains( feat.id() ) )
      return;
    QgsAttributeMap patch;
    if ( nameIdx >= 0 && feat.attribute( nameIdx ).toString().trimmed().isEmpty() )
      patch.insert( nameIdx, isSink ? QObject::tr( "汇 %1" ).arg( labelId )
                                    : QObject::tr( "源 %1" ).arg( labelId ) );
    if ( azIdx >= 0 )
    {
      const QVariant av = feat.attribute( azIdx );
      bool ok = false;
      const double d = av.toDouble( &ok );
      if ( !av.isValid() || av.isNull() || !ok || !std::isfinite( d ) )
        patch.insert( azIdx, 0.0 );
    }
    if ( !patch.isEmpty() )
      vl->changeAttributeValues( feat.id(), patch );
  };
  const auto claimOrQueue = [&]( const QgsFeature &feat ) {
    const QString curId = feat.attribute( idIdx ).toString().trimmed();
    if ( !curId.isEmpty() && !claimed.contains( curId ) )
    {
      claimed.insert( curId );
      fillDefaultsIfNew( feat, curId );
      return;
    }
    needsStamp.append( feat );
  };
  for ( const QgsFeature &ef : existingFeats )
    claimOrQueue( ef );
  for ( const QgsFeature &nf : newFeats )
    claimOrQueue( nf );

  bool changed = false;
  for ( const QgsFeature &feat : needsStamp )
  {
    QString freshId;
    do
    {
      freshId = prefix + QString::number( ++maxNum );
    } while ( claimed.contains( freshId ) );
    claimed.insert( freshId );

    QgsAttributeMap patch;
    patch.insert( idIdx, freshId );
    if ( nameIdx >= 0 && feat.attribute( nameIdx ).toString().trimmed().isEmpty() )
      patch.insert( nameIdx, isSink ? QObject::tr( "汇 %1" ).arg( maxNum )
                                    : QObject::tr( "源 %1" ).arg( maxNum ) );
    if ( azIdx >= 0 )
    {
      const QVariant av = feat.attribute( azIdx );
      bool ok = false;
      const double d = av.toDouble( &ok );
      if ( !av.isValid() || av.isNull() || !ok || !std::isfinite( d ) )
        patch.insert( azIdx, 0.0 );
    }
    if ( vl->changeAttributeValues( feat.id(), patch ) )
      changed = true;
  }
  return changed;
}

namespace
{
QString readStrAttrLocal( const QgsFeature &f, const char *name )
{
  const int idx = f.fields().indexOf( QLatin1String( name ) );
  if ( idx < 0 ) return QString();
  const QVariant v = f.attribute( idx );
  return v.isValid() && !v.isNull() ? v.toString() : QString();
}
double readDoubleAttrLocal( const QgsFeature &f, const char *name, double fallback )
{
  const int idx = f.fields().indexOf( QLatin1String( name ) );
  if ( idx < 0 ) return fallback;
  const QVariant v = f.attribute( idx );
  bool ok = false;
  const double d = v.toDouble( &ok );
  return v.isValid() && !v.isNull() && ok && std::isfinite( d ) ? d : fallback;
}
int readIntAttrLocal( const QgsFeature &f, const char *name, int fallback )
{
  const int idx = f.fields().indexOf( QLatin1String( name ) );
  if ( idx < 0 ) return fallback;
  const QVariant v = f.attribute( idx );
  bool ok = false;
  const int n = v.toInt( &ok );
  return v.isValid() && !v.isNull() && ok ? n : fallback;
}
void setFieldIfPresentLocal( QgsFeature &f, const char *name, const QVariant &val )
{
  const int idx = f.fields().indexOf( QLatin1String( name ) );
  if ( idx >= 0 ) f.setAttribute( idx, val );
}
QVariant optDoubleLocal( double val ) { return std::isfinite( val ) ? QVariant( val ) : QVariant(); }
} // namespace

void applySourceOriginToFeature( QgsFeature &feat, const SourceOriginProvenance &o )
{
  setFieldIfPresentLocal( feat, "origin_kind", originKindToString( o.kind ) );
  setFieldIfPresentLocal( feat, "origin_section_id", o.sectionId );
  setFieldIfPresentLocal( feat, "origin_section_title", o.sectionTitle );
  setFieldIfPresentLocal( feat, "origin_marker_id", o.markerId );
  setFieldIfPresentLocal( feat, "origin_marker_label", o.markerLabel );
  setFieldIfPresentLocal( feat, "origin_twt_ms", optDoubleLocal( o.twtMs ) );
  setFieldIfPresentLocal( feat, "origin_depth_m", optDoubleLocal( o.depthM ) );
  setFieldIfPresentLocal( feat, "origin_horizon", o.horizonName );
  setFieldIfPresentLocal( feat, "origin_stale", o.originStale ? 1 : 0 );
  setFieldIfPresentLocal( feat, "origin_stale_reason", o.staleReason );
}

void applySinkOriginToFeature( QgsFeature &feat, const SinkOriginProvenance &o )
{
  setFieldIfPresentLocal( feat, "origin_kind", sinkOriginKindToString( o.kind ) );
  setFieldIfPresentLocal( feat, "origin_asset_id", o.mapAssetId );
  setFieldIfPresentLocal( feat, "origin_map_title", o.mapTitle );
  setFieldIfPresentLocal( feat, "origin_version_id", o.mapVersionId );
  setFieldIfPresentLocal( feat, "origin_feature_uid", o.featureUid );
  setFieldIfPresentLocal( feat, "origin_facies_code", o.faciesCode );
  setFieldIfPresentLocal( feat, "origin_facies_name", o.faciesName );
  setFieldIfPresentLocal( feat, "origin_stale", o.originStale ? 1 : 0 );
  setFieldIfPresentLocal( feat, "origin_stale_reason", o.staleReason );
}

QgsAttributeMap sourceOriginAttrMap( const QgsFields &fields, const SourceOriginProvenance &o )
{
  QgsAttributeMap map;
  const auto put = [&]( const char *field, const QVariant &val ) {
    const int idx = fields.indexOf( QLatin1String( field ) );
    if ( idx >= 0 ) map.insert( idx, val );
  };
  put( "origin_kind", originKindToString( o.kind ) );
  put( "origin_section_id", o.sectionId );
  put( "origin_section_title", o.sectionTitle );
  put( "origin_marker_id", o.markerId );
  put( "origin_marker_label", o.markerLabel );
  put( "origin_twt_ms", optDoubleLocal( o.twtMs ) );
  put( "origin_depth_m", optDoubleLocal( o.depthM ) );
  put( "origin_horizon", o.horizonName );
  put( "origin_stale", o.originStale ? 1 : 0 );
  put( "origin_stale_reason", o.staleReason );
  return map;
}

QgsAttributeMap sinkOriginAttrMap( const QgsFields &fields, const SinkOriginProvenance &o )
{
  QgsAttributeMap map;
  const auto put = [&]( const char *field, const QVariant &val ) {
    const int idx = fields.indexOf( QLatin1String( field ) );
    if ( idx >= 0 ) map.insert( idx, val );
  };
  put( "origin_kind", sinkOriginKindToString( o.kind ) );
  put( "origin_asset_id", o.mapAssetId );
  put( "origin_map_title", o.mapTitle );
  put( "origin_version_id", o.mapVersionId );
  put( "origin_feature_uid", o.featureUid );
  put( "origin_facies_code", o.faciesCode );
  put( "origin_facies_name", o.faciesName );
  put( "origin_stale", o.originStale ? 1 : 0 );
  put( "origin_stale_reason", o.staleReason );
  return map;
}

SourceOriginProvenance readSourceOriginFromFeature( const QgsFeature &f )
{
  SourceOriginProvenance o;
  if ( f.fields().indexOf( QStringLiteral( "origin_kind" ) ) < 0 ) return o;
  const double kNan = std::numeric_limits<double>::quiet_NaN();
  o.kind = originKindFromString( readStrAttrLocal( f, "origin_kind" ) );
  o.sectionId = readStrAttrLocal( f, "origin_section_id" );
  o.sectionTitle = readStrAttrLocal( f, "origin_section_title" );
  o.markerId = readStrAttrLocal( f, "origin_marker_id" );
  o.markerLabel = readStrAttrLocal( f, "origin_marker_label" );
  o.twtMs = readDoubleAttrLocal( f, "origin_twt_ms", kNan );
  o.depthM = readDoubleAttrLocal( f, "origin_depth_m", kNan );
  o.horizonName = readStrAttrLocal( f, "origin_horizon" );
  o.originStale = readIntAttrLocal( f, "origin_stale", 0 ) != 0;
  o.staleReason = readStrAttrLocal( f, "origin_stale_reason" );
  return o;
}

SinkOriginProvenance readSinkOriginFromFeature( const QgsFeature &f )
{
  SinkOriginProvenance o;
  if ( f.fields().indexOf( QStringLiteral( "origin_kind" ) ) < 0 ) return o;
  o.kind = sinkOriginKindFromString( readStrAttrLocal( f, "origin_kind" ) );
  o.mapAssetId = readStrAttrLocal( f, "origin_asset_id" );
  o.mapTitle = readStrAttrLocal( f, "origin_map_title" );
  o.mapVersionId = readStrAttrLocal( f, "origin_version_id" );
  o.featureUid = readStrAttrLocal( f, "origin_feature_uid" );
  o.faciesCode = readStrAttrLocal( f, "origin_facies_code" );
  o.faciesName = readStrAttrLocal( f, "origin_facies_name" );
  o.originStale = readIntAttrLocal( f, "origin_stale", 0 ) != 0;
  o.staleReason = readStrAttrLocal( f, "origin_stale_reason" );
  return o;
}

} // namespace SourceSink::qgis_detail

namespace SourceSink
{

namespace
{

bool isEligibleFaciesPolygonLayer( QgsVectorLayer *vl )
{
  if ( !vl || !vl->isValid() || vl->geometryType() != Qgis::GeometryType::Polygon )
    return false;
  const QString paleoId = vl->customProperty( QStringLiteral( "paleoLayerId" ) ).toString();
  if ( paleoId.startsWith( QLatin1String( "source_sink." ) ) ||
       paleoId.startsWith( QLatin1String( "boundary." ) ) ||
       paleoId.startsWith( QLatin1String( "range." ) ) )
    return false;
  return true;
}

QgsVectorLayer *resolveFaciesLayer( QgsMapCanvas *canvas, QString *error )
{
  if ( !canvas )
  {
    if ( error )
      *error = QObject::tr( "地图画布未就绪" );
    return nullptr;
  }
  if ( auto *cur = qobject_cast<QgsVectorLayer *>( canvas->currentLayer() );
       isEligibleFaciesPolygonLayer( cur ) && cur->selectedFeatureCount() > 0 )
    return cur;

  QList<QgsVectorLayer *> matches;
  QgsProject *proj = canvas->project() ? canvas->project() : QgsProject::instance();
  const auto checkList = [&]( const QList<QgsMapLayer *> &layers ) {
    for ( QgsMapLayer *l : layers )
    {
      auto *vl = qobject_cast<QgsVectorLayer *>( l );
      if ( isEligibleFaciesPolygonLayer( vl ) && vl->selectedFeatureCount() > 0 && !matches.contains( vl ) )
        matches.append( vl );
    }
  };
  checkList( canvas->layers() );
  if ( matches.isEmpty() && proj )
    checkList( proj->mapLayers().values() );

  if ( matches.size() == 1 )
    return matches.first();
  if ( matches.size() > 1 )
  {
    if ( error )
      *error = QObject::tr( "多个相面图层存在选中要素，请先在图层树激活目标相面图层" );
    return nullptr;
  }
  if ( error )
    *error = QObject::tr( "请先在当前相面图层上选中至少一个相面要素" );
  return nullptr;
}

struct CatalogLayerMatch
{
  QString assetId;
  QString versionId;
  QString mapTitle;
  QVariantList schema;
  QString horizon;
  paleo::strat::UnitSelection unitSelection;
};

CatalogLayerMatch resolveCatalogProvenance( QgsVectorLayer *vl,
                                            const DataCatalog *catalog,
                                            const QString &projectDir )
{
  CatalogLayerMatch out;
  out.mapTitle = vl ? vl->name() : QString();
  if ( !vl || !catalog || !catalog->isOpen() )
    return out;

  const QString layerId = vl->customProperty( QStringLiteral( "paleoLayerId" ) ).toString();
  const QString rawPath = vl->source().section( QLatin1Char( '|' ), 0, 0 );
  const QString canonLayerPath = rawPath.isEmpty() ? QString() : QFileInfo( rawPath ).canonicalFilePath();

  for ( const CatalogAsset &asset : catalog->assets() )
  {
    for ( const CatalogVersion &v : catalog->versionsForAsset( asset.id ) )
    {
      const QString vLayerId = v.extra.value( QStringLiteral( "layer_id" ) ).toString();
      const QString vDraftId = v.extra.value( QStringLiteral( "draft_id" ) ).toString();
      const bool idHit = !layerId.isEmpty() &&
                         ( vLayerId == layerId || vDraftId == layerId ||
                           QStringLiteral( "paleomap." ) + v.id == layerId ||
                           QStringLiteral( "product." ) + v.id == layerId );
      bool pathHit = false;
      if ( !idHit && !canonLayerPath.isEmpty() && !projectDir.isEmpty() )
      {
        const QString vAbs = DataCatalog::resolvedVersionPath( projectDir, v );
        if ( !vAbs.isEmpty() && QFileInfo( vAbs ).canonicalFilePath() == canonLayerPath )
          pathHit = true;
      }
      if ( !idHit && !pathHit )
        continue;

      const CatalogVersion cur = catalog->currentVersion( asset.id );
      const bool curDerivedFromThisRaw =
          !cur.id.isEmpty() &&
          cur.extra.value( QStringLiteral( "source_raw_version_id" ) ).toString() == v.id;
      const CatalogVersion &ref = curDerivedFromThisRaw ? cur : v;
      out.assetId = asset.id;
      out.versionId = ref.id;
      out.mapTitle = ref.extra.value( QStringLiteral( "title" ), asset.displayName ).toString();
      out.schema = ref.extra.value( QStringLiteral( "facies" ) ).toList();
      out.horizon = ref.extra.value( QStringLiteral( "horizon" ) ).toString();
      out.unitSelection = paleo::strat::fromMap( ref.extra.value( QStringLiteral( "unitSelection" ) ).toMap() );
      return out;
    }
  }
  return out;
}

int findFieldCI( const QgsFields &fields, const QStringList &names )
{
  for ( const QString &name : names )
  {
    for ( int i = 0; i < fields.size(); ++i )
    {
      if ( fields.at( i ).name().compare( name, Qt::CaseInsensitive ) == 0 )
        return i;
    }
  }
  return -1;
}

QString readTrimmedAttr( const QgsFeature &f, int idx )
{
  if ( idx < 0 )
    return QString();
  const QVariant v = f.attribute( idx );
  return ( v.isValid() && !v.isNull() ) ? v.toString().trimmed() : QString();
}

QVector<SinkPolygonPart> geometryToParts( const QgsGeometry &rawGeom )
{
  QVector<SinkPolygonPart> out;
  if ( rawGeom.isNull() || rawGeom.isEmpty() || rawGeom.type() != Qgis::GeometryType::Polygon )
    return out;
  QgsGeometry geom = rawGeom;
  if ( QgsWkbTypes::isCurvedType( geom.wkbType() ) && geom.constGet() )
  {
    std::unique_ptr<QgsAbstractGeometry> seg( geom.constGet()->segmentize() );
    if ( seg )
      geom = QgsGeometry( seg.release() );
  }
  const auto readPoly = []( const QgsPolygonXY &polyXY, SinkPolygonPart *part ) {
    if ( polyXY.isEmpty() )
      return false;
    for ( const QgsPointXY &pt : polyXY.first() )
      part->exterior.append( QPointF( pt.x(), pt.y() ) );
    part->exterior = closedRing( part->exterior );
    if ( part->exterior.size() < 4 )
      return false;
    for ( int r = 1; r < polyXY.size(); ++r )
    {
      QPolygonF hole;
      for ( const QgsPointXY &pt : polyXY[r] )
        hole.append( QPointF( pt.x(), pt.y() ) );
      hole = closedRing( hole );
      if ( hole.size() >= 4 )
        part->holes.append( hole );
    }
    return true;
  };
  if ( QgsWkbTypes::isMultiType( geom.wkbType() ) )
  {
    for ( const QgsPolygonXY &polyXY : geom.asMultiPolygon() )
    {
      SinkPolygonPart part;
      if ( readPoly( polyXY, &part ) )
        out.append( std::move( part ) );
    }
  }
  else
  {
    SinkPolygonPart part;
    if ( readPoly( geom.asPolygon(), &part ) )
      out.append( std::move( part ) );
  }
  return out;
}

} // namespace

paleo::Result<QVector<SelectedFaciesSinkSeed>> extractSinksFromSelectedFacies(
    QgisCanvasController *canvasCtl,
    const DataCatalog *catalog,
    const QString &projectDir,
    const QString &localGridCrsWkt )
{
  QString layerErr;
  QgsMapCanvas *canvas = canvasCtl ? canvasCtl->canvasIfCreated() : nullptr;
  QgsVectorLayer *vl = resolveFaciesLayer( canvas, &layerErr );
  if ( !vl )
    return paleo::Result<QVector<SelectedFaciesSinkSeed>>::error(
        QStringLiteral( "sourcesink.no_selected_facies" ), layerErr );

  QgsProject *proj = ( canvas && canvas->project() ) ? canvas->project() : QgsProject::instance();
  const QgsCoordinateReferenceSystem srcCrs = vl->crs();
  const QgsCoordinateReferenceSystem dstCrs =
      localGridCrsWkt.trimmed().isEmpty()
          ? paleo::constraintcrs::storeCrs()
          : QgsCoordinateReferenceSystem::fromWkt( localGridCrsWkt );
  // 与 constraintcrs::transformGeometryToStoreCrs 同口径：来源/目标 CRS 无效
  // 时坐标含义无法核实，必须拒绝写入，不能把原始坐标当局部网格米制值落盘。
  if ( !srcCrs.isValid() || !dstCrs.isValid() )
    return paleo::Result<QVector<SelectedFaciesSinkSeed>>::error(
        QStringLiteral( "sourcesink.crs_transform_failed" ),
        QObject::tr( "无法将相面图层坐标转换到工程网格" ) );
  const bool needXform = !( srcCrs == dstCrs || srcCrs.toWkt() == dstCrs.toWkt() );
  QgsCoordinateTransform xform;
  if ( needXform )
  {
    xform = QgsCoordinateTransform( srcCrs, dstCrs,
                                    proj ? proj->transformContext() : QgsCoordinateTransformContext() );
    if ( !xform.isValid() )
      return paleo::Result<QVector<SelectedFaciesSinkSeed>>::error(
          QStringLiteral( "sourcesink.crs_transform_failed" ),
          QObject::tr( "无法将相面图层坐标转换到工程网格" ) );
  }

  const CatalogLayerMatch match = resolveCatalogProvenance( vl, catalog, projectDir );
  QVariantList schema = FaciesPartitionState::schema( vl );
  if ( schema.isEmpty() )
    schema = match.schema;
  if ( schema.isEmpty() )
    schema = FaciesCatalog::defaults();

  const QgsFields fields = vl->fields();
  const int uidIdx = findFieldCI( fields, { MappingFeatureIdentity::UidField,
                                            QStringLiteral( "feature_uid" ),
                                            QStringLiteral( "feature_id" ), QStringLiteral( "uid" ),
                                            QStringLiteral( "id" ) } );
  const int codeIdx = findFieldCI( fields, { QStringLiteral( "facies_code" ),
                                             QStringLiteral( "facies_cod" ),
                                             QStringLiteral( "code" ) } );
  const int nameIdx = findFieldCI( fields, { QStringLiteral( "microfacies" ), QStringLiteral( "micro_facies" ),
                                             QStringLiteral( "microfacie" ), QStringLiteral( "micro_faci" ),
                                             QStringLiteral( "microfac" ), QStringLiteral( "微相" ),
                                             QStringLiteral( "微相名" ), QStringLiteral( "微相名称" ),
                                             QStringLiteral( "facies_label" ), QStringLiteral( "facies_lab" ),
                                             QStringLiteral( "subfacies" ), QStringLiteral( "sub_facies" ),
                                             QStringLiteral( "亚相" ), QStringLiteral( "facies_name" ),
                                             QStringLiteral( "facies_nam" ), QStringLiteral( "沉积相" ),
                                             QStringLiteral( "facies" ), QStringLiteral( "相名" ),
                                             QStringLiteral( "name" ), QStringLiteral( "名称" ),
                                             QStringLiteral( "岩相" ), QStringLiteral( "unit" ) } );

  QgsFeatureList selected;
  QgsFeatureIterator it = vl->getSelectedFeatures();
  QgsFeature f;
  while ( it.nextFeature( f ) )
    selected.append( f );
  std::sort( selected.begin(), selected.end(),
             []( const QgsFeature &a, const QgsFeature &b ) { return a.id() < b.id(); } );

  QVector<SelectedFaciesSinkSeed> seeds;
  seeds.reserve( selected.size() );
  int idx = 0;
  for ( const QgsFeature &feat : selected )
  {
    ++idx;
    QgsGeometry geom = feat.geometry();
    if ( geom.isNull() || geom.isEmpty() )
      continue;
    if ( needXform )
    {
      try
      {
        if ( geom.transform( xform ) != Qgis::GeometryOperationResult::Success )
          return paleo::Result<QVector<SelectedFaciesSinkSeed>>::error(
              QStringLiteral( "sourcesink.crs_transform_failed" ),
              QObject::tr( "相面要素坐标转换失败" ) );
      }
      catch ( const QgsCsException &ex )
      {
        return paleo::Result<QVector<SelectedFaciesSinkSeed>>::error(
            QStringLiteral( "sourcesink.crs_transform_failed" ), ex.what() );
      }
    }

    const QVector<SinkPolygonPart> parts = qgis_detail::qgsGeometryToSinkParts( geom );
    if ( parts.isEmpty() )
      continue;

    const QString faciesCode = readTrimmedAttr( feat, codeIdx );
    QString faciesName = readTrimmedAttr( feat, nameIdx );
    if ( faciesName.isEmpty() && !faciesCode.isEmpty() )
    {
      bool ok = false;
      const int codeInt = faciesCode.toInt( &ok );
      const QVariantMap entry = ok ? FaciesCatalog::find( schema, codeInt )
                                   : FaciesCatalog::find( schema, faciesCode );
      for ( const char *key : { "microfacies", "name", "subfacies", "facies" } )
      {
        const QString cand = entry.value( QLatin1String( key ) ).toString().trimmed();
        if ( !cand.isEmpty() && !cand.startsWith( QObject::tr( "未归类" ) ) )
        {
          faciesName = cand;
          break;
        }
      }
    }
    if ( faciesName.isEmpty() )
      faciesName = QObject::tr( "相面汇 %1" ).arg( idx );

    QString featureUid = readTrimmedAttr( feat, uidIdx );
    if ( featureUid.isEmpty() )
      featureUid = QString::number( feat.id() );

    SelectedFaciesSinkSeed seed;
    seed.parts = parts;
    seed.name = faciesName;
    seed.origin.kind = SinkOriginKind::PaleogeographicMap;
    seed.origin.mapAssetId = match.assetId.isEmpty() ? vl->id() : match.assetId;
    seed.origin.mapTitle = match.mapTitle.isEmpty() ? vl->name() : match.mapTitle;
    seed.origin.mapVersionId = match.versionId;
    seed.origin.featureUid = featureUid;
    seed.origin.faciesCode = faciesCode;
    seed.origin.faciesName = faciesName;
    seed.sourceHorizon = match.horizon;
    seed.sourceUnit = match.unitSelection;
    seeds.append( std::move( seed ) );
  }

  if ( seeds.isEmpty() )
    return paleo::Result<QVector<SelectedFaciesSinkSeed>>::error(
        QStringLiteral( "sourcesink.empty_selected_facies" ),
        QObject::tr( "选中的相面要素不包含有效多边形几何" ) );
  return paleo::Result<QVector<SelectedFaciesSinkSeed>>::ok( std::move( seeds ) );
}

} // namespace SourceSink

// 层：数据
#include "sourcesinksystem.h"

#include <QJsonArray>
#include <QRegularExpression>
#include <cmath>
#include <limits>

namespace SourceSink
{

namespace
{
constexpr double kEpsilon = 1e-9;

bool pointsNearlyEqual( const QPointF &a, const QPointF &b )
{
  return std::abs( a.x() - b.x() ) <= kEpsilon && std::abs( a.y() - b.y() ) <= kEpsilon;
}

int parseSuffixNumber( const QString &id, const QString &prefix )
{
  if ( !id.startsWith( prefix ) )
    return 0;
  bool ok = false;
  const int n = id.mid( prefix.size() ).toInt( &ok );
  return ( ok && n > 0 ) ? n : 0;
}

QString formatCoord( double v )
{
  return QString::number( v, 'g', 15 );
}

} // namespace

QString originKindToString( OriginKind kind )
{
  switch ( kind )
  {
    case OriginKind::SeismicMarker: return QStringLiteral( "seismic_marker" );
    case OriginKind::Well: return QStringLiteral( "well" );
    case OriginKind::Imported: return QStringLiteral( "imported" );
    case OriginKind::Manual: break;
  }
  return QStringLiteral( "manual" );
}

OriginKind originKindFromString( const QString &text )
{
  const QString k = text.trimmed().toLower();
  if ( k == QLatin1String( "seismic_marker" ) )
    return OriginKind::SeismicMarker;
  if ( k == QLatin1String( "well" ) )
    return OriginKind::Well;
  if ( k == QLatin1String( "imported" ) )
    return OriginKind::Imported;
  return OriginKind::Manual;
}

QString sinkOriginKindToString( SinkOriginKind kind )
{
  switch ( kind )
  {
    case SinkOriginKind::PaleogeographicMap: return QStringLiteral( "paleomap" );
    case SinkOriginKind::ManualDraw: break;
  }
  return QStringLiteral( "manual" );
}

SinkOriginKind sinkOriginKindFromString( const QString &text )
{
  const QString k = text.trimmed().toLower();
  if ( k == QLatin1String( "paleomap" ) || k == QLatin1String( "paleogeographic_map" ) )
    return SinkOriginKind::PaleogeographicMap;
  return SinkOriginKind::ManualDraw;
}

QVector<SinkPolygonPart> effectiveSinkParts( const SinkFeature &sink )
{
  QVector<SinkPolygonPart> out;
  if ( !sink.parts.isEmpty() )
  {
    out.reserve( sink.parts.size() );
    for ( const SinkPolygonPart &p : sink.parts )
    {
      SinkPolygonPart norm;
      norm.exterior = closedRing( p.exterior );
      norm.holes.reserve( p.holes.size() );
      for ( const QPolygonF &h : p.holes )
        norm.holes.append( closedRing( h ) );
      out.append( std::move( norm ) );
    }
    return out;
  }
  if ( !sink.polygon.isEmpty() )
  {
    SinkPolygonPart single;
    single.exterior = closedRing( sink.polygon );
    out.append( std::move( single ) );
  }
  return out;
}

void setSinkParts( SinkFeature *sink, const QVector<SinkPolygonPart> &parts )
{
  if ( !sink )
    return;
  QVector<SinkPolygonPart> norm;
  norm.reserve( parts.size() );
  for ( const SinkPolygonPart &p : parts )
  {
    SinkPolygonPart item;
    item.exterior = closedRing( p.exterior );
    item.holes.reserve( p.holes.size() );
    for ( const QPolygonF &h : p.holes )
    {
      const QPolygonF ch = closedRing( h );
      if ( !ch.isEmpty() )
        item.holes.append( ch );
    }
    if ( !item.exterior.isEmpty() )
      norm.append( std::move( item ) );
  }
  sink->parts = std::move( norm );
  sink->polygon = sink->parts.isEmpty() ? QPolygonF() : sink->parts.first().exterior;
}

bool refreshSinkOrigin( SinkFeature *sink,
                        const QString &currentVersionId,
                        const QString &currentMapTitle,
                        bool assetExists )
{
  if ( !sink || !sink->origin.isPaleogeographicMap() )
    return false;
  const SinkOriginProvenance before = sink->origin;
  if ( !assetExists )
  {
    sink->origin.originStale = true;
    sink->origin.staleReason = QStringLiteral( "asset_missing" );
  }
  else
  {
    if ( !currentMapTitle.trimmed().isEmpty() )
      sink->origin.mapTitle = currentMapTitle.trimmed();
    if ( !currentVersionId.isEmpty() && !sink->origin.mapVersionId.isEmpty() &&
         currentVersionId != sink->origin.mapVersionId )
    {
      sink->origin.originStale = true;
      sink->origin.staleReason = QStringLiteral( "version_updated" );
    }
    else
    {
      sink->origin.originStale = false;
      sink->origin.staleReason.clear();
    }
  }
  return before.mapTitle != sink->origin.mapTitle ||
         before.originStale != sink->origin.originStale ||
         before.staleReason != sink->origin.staleReason;
}

bool refreshSourceOrigin( SourceFeature *src,
                          const QPointF *latestLocalPoint,
                          const QString &latestSectionTitle,
                          const QString &latestMarkerLabel,
                          bool markerExists,
                          double moveEpsilon )
{
  if ( !src || !src->origin.isSeismicMarker() )
    return false;
  const SourceOriginProvenance before = src->origin;
  if ( !markerExists )
  {
    src->origin.originStale = true;
    src->origin.staleReason = QStringLiteral( "marker_deleted" );
  }
  else if ( latestLocalPoint && isValidPoint( *latestLocalPoint ) )
  {
    if ( !latestSectionTitle.trimmed().isEmpty() )
      src->origin.sectionTitle = latestSectionTitle.trimmed();
    if ( !latestMarkerLabel.trimmed().isEmpty() )
      src->origin.markerLabel = latestMarkerLabel.trimmed();
    const double dist = std::hypot( latestLocalPoint->x() - src->point.x(),
                                    latestLocalPoint->y() - src->point.y() );
    if ( dist > moveEpsilon )
    {
      src->origin.originStale = true;
      src->origin.staleReason = QStringLiteral( "marker_moved" );
    }
    else
    {
      src->origin.originStale = false;
      src->origin.staleReason.clear();
    }
  }
  return before.sectionTitle != src->origin.sectionTitle ||
         before.markerLabel != src->origin.markerLabel ||
         before.originStale != src->origin.originStale ||
         before.staleReason != src->origin.staleReason;
}

bool realignSourceToOrigin( SourceFeature *src,
                            const QPointF &latestLocalPoint,
                            const QString &latestSectionTitle,
                            const QString &latestMarkerLabel )
{
  if ( !src || !isValidPoint( latestLocalPoint ) )
    return false;
  src->point = latestLocalPoint;
  if ( !latestSectionTitle.trimmed().isEmpty() )
    src->origin.sectionTitle = latestSectionTitle.trimmed();
  if ( !latestMarkerLabel.trimmed().isEmpty() )
    src->origin.markerLabel = latestMarkerLabel.trimmed();
  src->origin.originStale = false;
  src->origin.staleReason.clear();
  return true;
}

double normalizeAzimuthDeg( double deg )
{
  if ( !std::isfinite( deg ) )
    return std::numeric_limits<double>::quiet_NaN();
  double wrapped = std::fmod( deg, 360.0 );
  if ( wrapped < 0.0 )
    wrapped += 360.0;
  if ( wrapped >= 360.0 || std::abs( wrapped ) < 1e-12 )
    wrapped = 0.0;
  return wrapped;
}

double azimuthFromPoints( const QPointF &origin, const QPointF &target )
{
  if ( !isValidPoint( origin ) || !isValidPoint( target ) )
    return std::numeric_limits<double>::quiet_NaN();
  const double dx = target.x() - origin.x();
  const double dy = target.y() - origin.y();
  if ( std::hypot( dx, dy ) <= kEpsilon )
    return 0.0;
  const double rad = std::atan2( dx, dy );
  return normalizeAzimuthDeg( rad * 180.0 / 3.14159265358979323846 );
}

bool isValidPoint( const QPointF &p )
{
  return std::isfinite( p.x() ) && std::isfinite( p.y() );
}

QPolygonF closedRing( const QPolygonF &poly )
{
  QPolygonF out;
  out.reserve( poly.size() + 1 );
  for ( const QPointF &pt : poly )
  {
    if ( !out.isEmpty() && pointsNearlyEqual( out.last(), pt ) )
      continue;
    out.append( pt );
  }
  if ( out.size() >= 3 && !pointsNearlyEqual( out.first(), out.last() ) )
    out.append( out.first() );
  return out;
}

double polygonSignedArea( const QPolygonF &poly )
{
  const QPolygonF ring = closedRing( poly );
  if ( ring.size() < 4 )
    return 0.0;
  double sum = 0.0;
  for ( int i = 0; i + 1 < ring.size(); ++i )
    sum += ring[i].x() * ring[i + 1].y() - ring[i + 1].x() * ring[i].y();
  return 0.5 * sum;
}

paleo::VoidResult validatePolygon( const QPolygonF &poly )
{
  for ( const QPointF &pt : poly )
  {
    if ( !isValidPoint( pt ) )
      return paleo::VoidResult::error( QStringLiteral( "sourcesink.invalid_polygon" ),
                                       QStringLiteral( "多边形包含非有限坐标" ) );
  }
  const QPolygonF ring = closedRing( poly );
  const int distinctCount = ring.size() >= 2 && pointsNearlyEqual( ring.first(), ring.last() )
                                ? ring.size() - 1
                                : ring.size();
  if ( distinctCount < 3 )
    return paleo::VoidResult::error( QStringLiteral( "sourcesink.invalid_polygon" ),
                                     QStringLiteral( "汇多边形至少需要 3 个不重合顶点" ) );
  if ( std::abs( polygonSignedArea( ring ) ) <= kEpsilon )
    return paleo::VoidResult::error( QStringLiteral( "sourcesink.degenerate_polygon" ),
                                     QStringLiteral( "汇多边形面积为零（顶点共线或退化）" ) );
  return paleo::VoidResult::ok( {} );
}

paleo::VoidResult validateSource( const SourceFeature &src )
{
  if ( src.id.trimmed().isEmpty() )
    return paleo::VoidResult::error( QStringLiteral( "sourcesink.missing_id" ),
                                     QStringLiteral( "源要素缺少 id" ) );
  if ( !isValidPoint( src.point ) )
    return paleo::VoidResult::error( QStringLiteral( "sourcesink.invalid_point" ),
                                     QStringLiteral( "源要素点坐标无效" ) );
  if ( !std::isfinite( src.azimuthDeg ) || src.azimuthDeg < 0.0 || src.azimuthDeg >= 360.0 )
    return paleo::VoidResult::error( QStringLiteral( "sourcesink.invalid_azimuth" ),
                                     QStringLiteral( "源要素方位角必须在 [0, 360) 范围内" ) );
  return paleo::VoidResult::ok( {} );
}

paleo::VoidResult validateSink( const SinkFeature &snk )
{
  if ( snk.id.trimmed().isEmpty() )
    return paleo::VoidResult::error( QStringLiteral( "sourcesink.missing_id" ),
                                     QStringLiteral( "汇要素缺少 id" ) );
  const QVector<SinkPolygonPart> parts = effectiveSinkParts( snk );
  if ( parts.isEmpty() )
    return paleo::VoidResult::error( QStringLiteral( "sourcesink.invalid_polygon" ),
                                     QStringLiteral( "汇多边形不能为空" ) );
  for ( const SinkPolygonPart &part : parts )
  {
    const auto extRes = validatePolygon( part.exterior );
    if ( !extRes )
      return extRes;
    for ( const QPolygonF &hole : part.holes )
    {
      const auto holeRes = validatePolygon( hole );
      if ( !holeRes )
        return paleo::VoidResult::error( holeRes.code(),
                                         QStringLiteral( "汇内环无效：%1" ).arg( holeRes.message() ) );
    }
  }
  return paleo::VoidResult::ok( {} );
}

paleo::VoidResult validateDocument( const SystemDocument &doc )
{
  if ( doc.schemaVersion < 1 )
    return paleo::VoidResult::error( QStringLiteral( "sourcesink.invalid_schema" ),
                                     QStringLiteral( "源汇文档 schemaVersion 无效" ) );
  if ( !doc.binding.isBound() )
    return paleo::VoidResult::error( QStringLiteral( "sourcesink.unbound_unit" ),
                                     QStringLiteral( "源汇文档必须绑定到地层格架单元" ) );
  for ( const SourceFeature &s : doc.sources )
  {
    const auto r = validateSource( s );
    if ( !r )
      return r;
  }
  for ( const SinkFeature &k : doc.sinks )
  {
    const auto r = validateSink( k );
    if ( !r )
      return r;
  }
  return paleo::VoidResult::ok( {} );
}

paleo::Result<FrameworkBinding> bindToFrameworkUnit(
    const SequenceFramework::Framework &fw,
    const QString &frameworkAssetId,
    const QString &frameworkVersionId,
    const QString &unitId )
{
  const SequenceFramework::FrameworkUnit *unit = SequenceFramework::unitById( fw, unitId );
  if ( unit == nullptr )
    return paleo::Result<FrameworkBinding>::error(
        QStringLiteral( "sourcesink.unit_not_found" ),
        QStringLiteral( "未找到地层格架单元：%1" ).arg( unitId ) );
  FrameworkBinding out;
  out.frameworkAssetId = frameworkAssetId;
  out.frameworkVersionId = frameworkVersionId;
  out.unitId = unit->id;
  out.unitPath = SequenceFramework::unitPath( fw, unit->id );
  out.topHorizon = unit->topBoundary;
  out.baseHorizon = unit->baseBoundary;
  return paleo::Result<FrameworkBinding>::ok( out );
}

void refreshFrameworkBinding(
    FrameworkBinding *binding,
    const SequenceFramework::Framework &fw,
    const QString &currentFrameworkAssetId,
    const QString &currentFrameworkVersionId )
{
  if ( binding == nullptr )
    return;
  if ( binding->unitId.isEmpty() )
  {
    binding->stale = true;
    binding->staleReason = QStringLiteral( "unit_missing" );
    return;
  }
  if ( fw.isEmpty() )
  {
    binding->stale = true;
    binding->staleReason = QStringLiteral( "framework_missing" );
    return;
  }
  const SequenceFramework::FrameworkUnit *unit = SequenceFramework::unitById( fw, binding->unitId );
  if ( unit == nullptr )
  {
    binding->stale = true;
    binding->staleReason = QStringLiteral( "unit_missing" );
    return;
  }
  const QString latestPath = SequenceFramework::unitPath( fw, unit->id );
  if ( !binding->unitPath.isEmpty() && latestPath != binding->unitPath )
  {
    binding->stale = true;
    binding->staleReason = QStringLiteral( "unit_renamed" );
    return;
  }
  if ( binding->unitPath.isEmpty() )
    binding->unitPath = latestPath;
  if ( !currentFrameworkAssetId.isEmpty() && !binding->frameworkAssetId.isEmpty() &&
       currentFrameworkAssetId != binding->frameworkAssetId )
  {
    binding->stale = true;
    binding->staleReason = QStringLiteral( "framework_changed" );
    return;
  }
  if ( !currentFrameworkVersionId.isEmpty() && !binding->frameworkVersionId.isEmpty() &&
       currentFrameworkVersionId != binding->frameworkVersionId &&
       ( unit->topBoundary != binding->topHorizon || unit->baseBoundary != binding->baseHorizon ) )
  {
    binding->stale = true;
    binding->staleReason = QStringLiteral( "unit_boundaries_changed" );
    return;
  }
  binding->stale = false;
  binding->staleReason.clear();
}

QString nextSourceId( const SystemDocument &doc )
{
  int maxNum = 0;
  const QString prefix = QStringLiteral( "src-" );
  for ( const SourceFeature &s : doc.sources )
    maxNum = qMax( maxNum, parseSuffixNumber( s.id, prefix ) );
  return prefix + QString::number( maxNum + 1 );
}

QString nextSinkId( const SystemDocument &doc )
{
  int maxNum = 0;
  const QString prefix = QStringLiteral( "snk-" );
  for ( const SinkFeature &k : doc.sinks )
    maxNum = qMax( maxNum, parseSuffixNumber( k.id, prefix ) );
  return prefix + QString::number( maxNum + 1 );
}

QString pointToWkt( const QPointF &p )
{
  if ( !isValidPoint( p ) )
    return QString();
  return QStringLiteral( "POINT (%1 %2)" ).arg( formatCoord( p.x() ), formatCoord( p.y() ) );
}

paleo::Result<QPointF> wktToPoint( const QString &wkt )
{
  static const QRegularExpression re(
      QStringLiteral( R"(^\s*POINT\s*(?:Z|M|ZM)?\s*\(\s*([-+0-9.eE]+)\s+([-+0-9.eE]+)(?:\s+[-+0-9.eE]+)*\s*\)\s*$)" ),
      QRegularExpression::CaseInsensitiveOption );
  const QRegularExpressionMatch m = re.match( wkt );
  if ( !m.hasMatch() )
    return paleo::Result<QPointF>::error( QStringLiteral( "sourcesink.invalid_wkt" ),
                                          QStringLiteral( "无法解析 POINT WKT：%1" ).arg( wkt ) );
  bool okX = false, okY = false;
  const double x = m.captured( 1 ).toDouble( &okX );
  const double y = m.captured( 2 ).toDouble( &okY );
  const QPointF p( x, y );
  if ( !okX || !okY || !isValidPoint( p ) )
    return paleo::Result<QPointF>::error( QStringLiteral( "sourcesink.invalid_point" ),
                                          QStringLiteral( "POINT WKT 坐标无效" ) );
  return paleo::Result<QPointF>::ok( p );
}

namespace {
QString ringToWktCoords( const QPolygonF &ring )
{
  QStringList parts;
  parts.reserve( ring.size() );
  for ( const QPointF &pt : ring )
    parts.append( formatCoord( pt.x() ) + QLatin1Char( ' ' ) + formatCoord( pt.y() ) );
  return parts.join( QStringLiteral( ", " ) );
}

paleo::Result<QPolygonF> parseWktRingCoords( const QString &coords )
{
  const QStringList pairs = coords.split( QLatin1Char( ',' ), Qt::SkipEmptyParts );
  QPolygonF poly;
  poly.reserve( pairs.size() );
  static const QRegularExpression wsRe( QStringLiteral( R"(\s+)" ) );
  for ( const QString &pair : pairs )
  {
    const QStringList toks = pair.trimmed().split( wsRe, Qt::SkipEmptyParts );
    if ( toks.size() < 2 )
      return paleo::Result<QPolygonF>::error( QStringLiteral( "sourcesink.invalid_wkt" ),
                                              QStringLiteral( "POLYGON WKT 顶点坐标不足" ) );
    bool okX = false, okY = false;
    const double x = toks[0].toDouble( &okX );
    const double y = toks[1].toDouble( &okY );
    if ( !okX || !okY || !std::isfinite( x ) || !std::isfinite( y ) )
      return paleo::Result<QPolygonF>::error( QStringLiteral( "sourcesink.invalid_wkt" ),
                                              QStringLiteral( "POLYGON WKT 顶点数值无效" ) );
    poly.append( QPointF( x, y ) );
  }
  const QPolygonF closed = closedRing( poly );
  const auto vr = validatePolygon( closed );
  if ( !vr )
    return paleo::Result<QPolygonF>::error( vr.code(), vr.message(), vr.context() );
  return paleo::Result<QPolygonF>::ok( closed );
}
} // namespace

QString polygonToWkt( const QPolygonF &poly )
{
  return polygonToWkt( poly, {} );
}

QString polygonToWkt( const QPolygonF &outer, const QVector<QPolygonF> &holes )
{
  const QPolygonF outerRing = closedRing( outer );
  if ( outerRing.size() < 4 )
    return QString();
  QStringList ringStrings;
  ringStrings.reserve( 1 + holes.size() );
  ringStrings.append( QStringLiteral( "(%1)" ).arg( ringToWktCoords( outerRing ) ) );
  for ( const QPolygonF &hole : holes )
  {
    const QPolygonF holeRing = closedRing( hole );
    if ( holeRing.size() < 4 )
      continue;
    ringStrings.append( QStringLiteral( "(%1)" ).arg( ringToWktCoords( holeRing ) ) );
  }
  return QStringLiteral( "POLYGON (%1)" ).arg( ringStrings.join( QStringLiteral( ", " ) ) );
}

paleo::Result<QVector<QPolygonF>> wktToPolygonRings( const QString &wkt )
{
  static const QRegularExpression polyRe(
      QStringLiteral( R"(^\s*POLYGON\s*(?:Z|M|ZM)?\s*\((.*)\)\s*$)" ),
      QRegularExpression::CaseInsensitiveOption | QRegularExpression::DotMatchesEverythingOption );
  const QRegularExpressionMatch m = polyRe.match( wkt );
  if ( !m.hasMatch() )
    return paleo::Result<QVector<QPolygonF>>::error(
        QStringLiteral( "sourcesink.invalid_wkt" ),
        QStringLiteral( "无法解析 POLYGON WKT：%1" ).arg( wkt ) );
  const QString body = m.captured( 1 ).trimmed();
  static const QRegularExpression fullRingsRe(
      QStringLiteral( R"(^\s*\([^()]+\)(?:\s*,\s*\([^()]+\))*\s*$)" ) );
  if ( !fullRingsRe.match( body ).hasMatch() )
    return paleo::Result<QVector<QPolygonF>>::error(
        QStringLiteral( "sourcesink.invalid_wkt" ),
        QStringLiteral( "无法解析 POLYGON WKT：%1" ).arg( wkt ) );
  static const QRegularExpression ringRe( QStringLiteral( R"(\(([^()]+)\))" ) );
  QVector<QPolygonF> rings;
  auto it = ringRe.globalMatch( body );
  while ( it.hasNext() )
  {
    const QRegularExpressionMatch rm = it.next();
    const auto parsed = parseWktRingCoords( rm.captured( 1 ) );
    if ( !parsed )
      return paleo::Result<QVector<QPolygonF>>::error( parsed.code(), parsed.message(), parsed.context() );
    rings.append( parsed.value() );
  }
  if ( rings.isEmpty() )
    return paleo::Result<QVector<QPolygonF>>::error(
        QStringLiteral( "sourcesink.invalid_wkt" ),
        QStringLiteral( "无法解析 POLYGON WKT：%1" ).arg( wkt ) );
  return paleo::Result<QVector<QPolygonF>>::ok( std::move( rings ) );
}

paleo::Result<QPolygonF> wktToPolygon( const QString &wkt )
{
  const auto rings = wktToPolygonRings( wkt );
  if ( !rings )
    return paleo::Result<QPolygonF>::error( rings.code(), rings.message(), rings.context() );
  return paleo::Result<QPolygonF>::ok( rings.value().first() );
}

namespace
{
QString formatRingCoords( const QPolygonF &poly )
{
  const QPolygonF ring = closedRing( poly );
  QStringList parts;
  parts.reserve( ring.size() );
  for ( const QPointF &pt : ring )
    parts.append( formatCoord( pt.x() ) + QLatin1Char( ' ' ) + formatCoord( pt.y() ) );
  return parts.join( QStringLiteral( ", " ) );
}

paleo::Result<QPolygonF> parseCoordPairs( const QString &text )
{
  const QStringList pairs = text.split( QLatin1Char( ',' ), Qt::SkipEmptyParts );
  QPolygonF poly;
  poly.reserve( pairs.size() );
  for ( const QString &pair : pairs )
  {
    const QStringList toks = pair.trimmed().split( QRegularExpression( QStringLiteral( R"(\s+)" ) ),
                                                   Qt::SkipEmptyParts );
    if ( toks.size() < 2 )
      return paleo::Result<QPolygonF>::error( QStringLiteral( "sourcesink.invalid_wkt" ),
                                              QStringLiteral( "WKT 顶点坐标不足" ) );
    bool okX = false, okY = false;
    const double x = toks[0].toDouble( &okX );
    const double y = toks[1].toDouble( &okY );
    if ( !okX || !okY || !std::isfinite( x ) || !std::isfinite( y ) )
      return paleo::Result<QPolygonF>::error( QStringLiteral( "sourcesink.invalid_wkt" ),
                                              QStringLiteral( "WKT 顶点数值无效" ) );
    poly.append( QPointF( x, y ) );
  }
  const QPolygonF closed = closedRing( poly );
  const auto vr = validatePolygon( closed );
  if ( !vr )
    return paleo::Result<QPolygonF>::error( vr.code(), vr.message(), vr.context() );
  return paleo::Result<QPolygonF>::ok( closed );
}

paleo::Result<SinkPolygonPart> parsePolygonBody( const QString &body )
{
  static const QRegularExpression ringRe( QStringLiteral( R"(\(([^()]+)\))" ) );
  SinkPolygonPart part;
  auto it = ringRe.globalMatch( body );
  int idx = 0;
  while ( it.hasNext() )
  {
    const auto rm = it.next();
    const auto r = parseCoordPairs( rm.captured( 1 ) );
    if ( !r )
      return paleo::Result<SinkPolygonPart>::error( r.code(), r.message(), r.context() );
    if ( idx == 0 )
      part.exterior = r.value();
    else
      part.holes.append( r.value() );
    ++idx;
  }
  if ( part.exterior.isEmpty() )
    return paleo::Result<SinkPolygonPart>::error( QStringLiteral( "sourcesink.invalid_wkt" ),
                                                  QStringLiteral( "WKT 多边形缺少外环" ) );
  return paleo::Result<SinkPolygonPart>::ok( part );
}

QJsonArray encodeRingJson( const QPolygonF &ring )
{
  QJsonArray arr;
  for ( const QPointF &pt : closedRing( ring ) )
  {
    QJsonArray xy;
    xy.append( pt.x() );
    xy.append( pt.y() );
    arr.append( xy );
  }
  return arr;
}

paleo::Result<QPolygonF> decodeRingJson( const QJsonArray &ringVal )
{
  QPolygonF poly;
  poly.reserve( ringVal.size() );
  for ( const QJsonValue &ptVal : ringVal )
  {
    const QJsonArray xy = ptVal.toArray();
    if ( xy.size() < 2 || !xy[0].isDouble() || !xy[1].isDouble() )
      return paleo::Result<QPolygonF>::error( QStringLiteral( "sourcesink.invalid_json" ),
                                              QStringLiteral( "sink 多边形顶点格式错误" ) );
    poly.append( QPointF( xy[0].toDouble(), xy[1].toDouble() ) );
  }
  return paleo::Result<QPolygonF>::ok( closedRing( poly ) );
}
} // namespace

QString multiPolygonToWkt( const QVector<SinkPolygonPart> &parts )
{
  if ( parts.isEmpty() )
    return QString();
  QStringList polyStrs;
  polyStrs.reserve( parts.size() );
  for ( const SinkPolygonPart &part : parts )
  {
    const QPolygonF ext = closedRing( part.exterior );
    if ( ext.size() < 4 )
      continue;
    QStringList ringStrs;
    ringStrs.append( QStringLiteral( "(%1)" ).arg( formatRingCoords( ext ) ) );
    for ( const QPolygonF &hole : part.holes )
    {
      const QPolygonF ch = closedRing( hole );
      if ( ch.size() >= 4 )
        ringStrs.append( QStringLiteral( "(%1)" ).arg( formatRingCoords( ch ) ) );
    }
    polyStrs.append( QStringLiteral( "(%1)" ).arg( ringStrs.join( QStringLiteral( ", " ) ) ) );
  }
  if ( polyStrs.isEmpty() )
    return QString();
  return QStringLiteral( "MULTIPOLYGON (%1)" ).arg( polyStrs.join( QStringLiteral( ", " ) ) );
}

paleo::Result<QVector<SinkPolygonPart>> wktToMultiPolygon( const QString &wkt )
{
  const QString trimmed = wkt.trimmed();
  static const QRegularExpression polyRe(
      QStringLiteral( R"(^\s*POLYGON\s*(?:Z|M|ZM)?\s*\((.+)\)\s*$)" ),
      QRegularExpression::CaseInsensitiveOption | QRegularExpression::DotMatchesEverythingOption );
  const QRegularExpressionMatch pm = polyRe.match( trimmed );
  if ( pm.hasMatch() )
  {
    const auto pRes = parsePolygonBody( pm.captured( 1 ) );
    if ( !pRes )
      return paleo::Result<QVector<SinkPolygonPart>>::error( pRes.code(), pRes.message(), pRes.context() );
    return paleo::Result<QVector<SinkPolygonPart>>::ok( { pRes.value() } );
  }

  static const QRegularExpression multiRe(
      QStringLiteral( R"(^\s*MULTIPOLYGON\s*(?:Z|M|ZM)?\s*\((.+)\)\s*$)" ),
      QRegularExpression::CaseInsensitiveOption | QRegularExpression::DotMatchesEverythingOption );
  const QRegularExpressionMatch mm = multiRe.match( trimmed );
  if ( !mm.hasMatch() )
    return paleo::Result<QVector<SinkPolygonPart>>::error(
        QStringLiteral( "sourcesink.invalid_wkt" ),
        QStringLiteral( "无法解析 POLYGON/MULTIPOLYGON WKT：%1" ).arg( wkt ) );

  const QString body = mm.captured( 1 );
  QVector<SinkPolygonPart> parts;
  int depth = 0;
  int partStart = -1;
  for ( int i = 0; i < body.size(); ++i )
  {
    if ( body[i] == QLatin1Char( '(' ) )
    {
      if ( depth == 0 )
        partStart = i + 1;
      ++depth;
    }
    else if ( body[i] == QLatin1Char( ')' ) )
    {
      --depth;
      if ( depth < 0 )
        return paleo::Result<QVector<SinkPolygonPart>>::error(
            QStringLiteral( "sourcesink.invalid_wkt" ), QStringLiteral( "MULTIPOLYGON 括号不匹配" ) );
      if ( depth == 0 && partStart >= 0 )
      {
        const auto pRes = parsePolygonBody( body.mid( partStart, i - partStart ) );
        if ( !pRes )
          return paleo::Result<QVector<SinkPolygonPart>>::error(
              pRes.code(), pRes.message(), pRes.context() );
        parts.append( pRes.value() );
        partStart = -1;
      }
    }
  }
  if ( depth != 0 || parts.isEmpty() )
    return paleo::Result<QVector<SinkPolygonPart>>::error(
        QStringLiteral( "sourcesink.invalid_wkt" ), QStringLiteral( "MULTIPOLYGON WKT 为空或括号不匹配" ) );
  return paleo::Result<QVector<SinkPolygonPart>>::ok( std::move( parts ) );
}

QJsonObject toJson( const SystemDocument &doc )
{
  QJsonObject root;
  root.insert( QStringLiteral( "schemaVersion" ), doc.schemaVersion > 0 ? kSchemaVersion : kSchemaVersion );
  root.insert( QStringLiteral( "title" ), doc.title );
  root.insert( QStringLiteral( "crsWkt" ), doc.crsWkt );

  QJsonObject b;
  b.insert( QStringLiteral( "frameworkAssetId" ), doc.binding.frameworkAssetId );
  b.insert( QStringLiteral( "frameworkVersionId" ), doc.binding.frameworkVersionId );
  b.insert( QStringLiteral( "unitId" ), doc.binding.unitId );
  b.insert( QStringLiteral( "unitPath" ), doc.binding.unitPath );
  b.insert( QStringLiteral( "topHorizon" ), doc.binding.topHorizon );
  b.insert( QStringLiteral( "baseHorizon" ), doc.binding.baseHorizon );
  b.insert( QStringLiteral( "stale" ), doc.binding.stale );
  if ( !doc.binding.staleReason.isEmpty() )
    b.insert( QStringLiteral( "staleReason" ), doc.binding.staleReason );
  root.insert( QStringLiteral( "binding" ), b );

  QJsonArray sourcesArr;
  for ( const SourceFeature &s : doc.sources )
  {
    QJsonObject o;
    o.insert( QStringLiteral( "id" ), s.id );
    o.insert( QStringLiteral( "name" ), s.name );
    o.insert( QStringLiteral( "x" ), s.point.x() );
    o.insert( QStringLiteral( "y" ), s.point.y() );
    o.insert( QStringLiteral( "azimuthDeg" ), normalizeAzimuthDeg( s.azimuthDeg ) );
    if ( !s.linkId.isEmpty() ) o.insert( QStringLiteral( "linkId" ), s.linkId );
    if ( !s.note.isEmpty() ) o.insert( QStringLiteral( "note" ), s.note );
    if ( !s.colorHex.isEmpty() ) o.insert( QStringLiteral( "colorHex" ), s.colorHex );
    if ( s.origin.hasOrigin() )
    {
      QJsonObject orig;
      orig.insert( QStringLiteral( "kind" ), originKindToString( s.origin.kind ) );
      if ( !s.origin.sectionId.isEmpty() ) orig.insert( QStringLiteral( "sectionId" ), s.origin.sectionId );
      if ( !s.origin.sectionTitle.isEmpty() ) orig.insert( QStringLiteral( "sectionTitle" ), s.origin.sectionTitle );
      if ( !s.origin.markerId.isEmpty() ) orig.insert( QStringLiteral( "markerId" ), s.origin.markerId );
      if ( !s.origin.markerLabel.isEmpty() ) orig.insert( QStringLiteral( "markerLabel" ), s.origin.markerLabel );
      if ( std::isfinite( s.origin.twtMs ) ) orig.insert( QStringLiteral( "twtMs" ), s.origin.twtMs );
      if ( std::isfinite( s.origin.depthM ) ) orig.insert( QStringLiteral( "depthM" ), s.origin.depthM );
      if ( !s.origin.horizonName.isEmpty() ) orig.insert( QStringLiteral( "horizonName" ), s.origin.horizonName );
      orig.insert( QStringLiteral( "originStale" ), s.origin.originStale );
      if ( !s.origin.staleReason.isEmpty() ) orig.insert( QStringLiteral( "staleReason" ), s.origin.staleReason );
      o.insert( QStringLiteral( "origin" ), orig );
    }
    sourcesArr.append( o );
  }
  root.insert( QStringLiteral( "sources" ), sourcesArr );

  QJsonArray sinksArr;
  for ( const SinkFeature &k : doc.sinks )
  {
    QJsonObject o;
    o.insert( QStringLiteral( "id" ), k.id );
    o.insert( QStringLiteral( "name" ), k.name );
    const QVector<SinkPolygonPart> parts = effectiveSinkParts( k );
    QJsonArray partsArr;
    for ( const SinkPolygonPart &part : parts )
    {
      QJsonObject partObj;
      partObj.insert( QStringLiteral( "exterior" ), encodeRingJson( part.exterior ) );
      if ( !part.holes.isEmpty() )
      {
        QJsonArray holesArr;
        for ( const QPolygonF &hole : part.holes )
          holesArr.append( encodeRingJson( hole ) );
        partObj.insert( QStringLiteral( "holes" ), holesArr );
      }
      partsArr.append( partObj );
    }
    o.insert( QStringLiteral( "parts" ), partsArr );
    const QPolygonF compatRing = parts.isEmpty() ? closedRing( k.polygon ) : parts.first().exterior;
    o.insert( QStringLiteral( "polygon" ), encodeRingJson( compatRing ) );
    if ( !k.linkId.isEmpty() ) o.insert( QStringLiteral( "linkId" ), k.linkId );
    if ( !k.note.isEmpty() ) o.insert( QStringLiteral( "note" ), k.note );
    if ( !k.fillColorHex.isEmpty() ) o.insert( QStringLiteral( "fillColorHex" ), k.fillColorHex );
    if ( !k.strokeColorHex.isEmpty() ) o.insert( QStringLiteral( "strokeColorHex" ), k.strokeColorHex );
    if ( k.origin.isPaleogeographicMap() )
    {
      QJsonObject orig;
      orig.insert( QStringLiteral( "kind" ), sinkOriginKindToString( k.origin.kind ) );
      orig.insert( QStringLiteral( "mapAssetId" ), k.origin.mapAssetId );
      if ( !k.origin.mapTitle.isEmpty() ) orig.insert( QStringLiteral( "mapTitle" ), k.origin.mapTitle );
      if ( !k.origin.mapVersionId.isEmpty() ) orig.insert( QStringLiteral( "mapVersionId" ), k.origin.mapVersionId );
      if ( !k.origin.featureUid.isEmpty() ) orig.insert( QStringLiteral( "featureUid" ), k.origin.featureUid );
      if ( !k.origin.faciesCode.isEmpty() ) orig.insert( QStringLiteral( "faciesCode" ), k.origin.faciesCode );
      if ( !k.origin.faciesName.isEmpty() ) orig.insert( QStringLiteral( "faciesName" ), k.origin.faciesName );
      orig.insert( QStringLiteral( "originStale" ), k.origin.originStale );
      if ( !k.origin.staleReason.isEmpty() ) orig.insert( QStringLiteral( "staleReason" ), k.origin.staleReason );
      o.insert( QStringLiteral( "origin" ), orig );
    }
    sinksArr.append( o );
  }
  root.insert( QStringLiteral( "sinks" ), sinksArr );
  return root;
}

paleo::Result<SystemDocument> fromJson( const QJsonObject &obj )
{
  SystemDocument doc;
  const int sv = obj.value( QStringLiteral( "schemaVersion" ) ).toInt( kSchemaVersion );
  if ( sv < 1 )
    return paleo::Result<SystemDocument>::error( QStringLiteral( "sourcesink.invalid_schema" ),
                                                 QStringLiteral( "源汇 JSON schemaVersion 无效" ) );
  doc.schemaVersion = kSchemaVersion; // 读取 v1/v2 时自动升级到 v3
  doc.title = obj.value( QStringLiteral( "title" ) ).toString();
  doc.crsWkt = obj.value( QStringLiteral( "crsWkt" ) ).toString();

  const QJsonObject b = obj.value( QStringLiteral( "binding" ) ).toObject();
  doc.binding.frameworkAssetId = b.value( QStringLiteral( "frameworkAssetId" ) ).toString();
  doc.binding.frameworkVersionId = b.value( QStringLiteral( "frameworkVersionId" ) ).toString();
  doc.binding.unitId = b.value( QStringLiteral( "unitId" ) ).toString();
  doc.binding.unitPath = b.value( QStringLiteral( "unitPath" ) ).toString();
  doc.binding.topHorizon = b.value( QStringLiteral( "topHorizon" ) ).toString();
  doc.binding.baseHorizon = b.value( QStringLiteral( "baseHorizon" ) ).toString();
  doc.binding.stale = b.value( QStringLiteral( "stale" ) ).toBool( false );
  doc.binding.staleReason = b.value( QStringLiteral( "staleReason" ) ).toString();

  const QJsonValue sourcesVal = obj.value( QStringLiteral( "sources" ) );
  if ( !sourcesVal.isArray() )
    return paleo::Result<SystemDocument>::error( QStringLiteral( "sourcesink.invalid_json" ),
                                                 QStringLiteral( "sources 缺失或不是数组" ) );
  for ( const QJsonValue &val : sourcesVal.toArray() )
  {
    if ( !val.isObject() )
      return paleo::Result<SystemDocument>::error( QStringLiteral( "sourcesink.invalid_json" ),
                                                   QStringLiteral( "sources 数组项不是对象" ) );
    const QJsonObject o = val.toObject();
    SourceFeature s;
    s.id = o.value( QStringLiteral( "id" ) ).toString();
    s.name = o.value( QStringLiteral( "name" ) ).toString();
    s.point = QPointF( o.value( QStringLiteral( "x" ) ).toDouble( std::numeric_limits<double>::quiet_NaN() ),
                       o.value( QStringLiteral( "y" ) ).toDouble( std::numeric_limits<double>::quiet_NaN() ) );
    s.azimuthDeg = normalizeAzimuthDeg( o.value( QStringLiteral( "azimuthDeg" ) ).toDouble( 0.0 ) );
    s.linkId = o.value( QStringLiteral( "linkId" ) ).toString();
    s.note = o.value( QStringLiteral( "note" ) ).toString();
    s.colorHex = o.value( QStringLiteral( "colorHex" ) ).toString();
    const QJsonValue origVal = o.value( QStringLiteral( "origin" ) );
    if ( origVal.isObject() )
    {
      const QJsonObject orig = origVal.toObject();
      s.origin.kind = originKindFromString( orig.value( QStringLiteral( "kind" ) ).toString() );
      s.origin.sectionId = orig.value( QStringLiteral( "sectionId" ) ).toString();
      s.origin.sectionTitle = orig.value( QStringLiteral( "sectionTitle" ) ).toString();
      s.origin.markerId = orig.value( QStringLiteral( "markerId" ) ).toString();
      s.origin.markerLabel = orig.value( QStringLiteral( "markerLabel" ) ).toString();
      if ( orig.contains( QStringLiteral( "twtMs" ) ) && orig.value( QStringLiteral( "twtMs" ) ).isDouble() )
      {
        const double v = orig.value( QStringLiteral( "twtMs" ) ).toDouble();
        if ( std::isfinite( v ) ) s.origin.twtMs = v;
      }
      if ( orig.contains( QStringLiteral( "depthM" ) ) && orig.value( QStringLiteral( "depthM" ) ).isDouble() )
      {
        const double v = orig.value( QStringLiteral( "depthM" ) ).toDouble();
        if ( std::isfinite( v ) ) s.origin.depthM = v;
      }
      s.origin.horizonName = orig.value( QStringLiteral( "horizonName" ) ).toString();
      s.origin.originStale = orig.value( QStringLiteral( "originStale" ) ).toBool( false );
      s.origin.staleReason = orig.value( QStringLiteral( "staleReason" ) ).toString();
    }
    const auto vr = validateSource( s );
    if ( !vr )
      return paleo::Result<SystemDocument>::error( vr.code(), vr.message() );
    doc.sources.append( s );
  }

  const QJsonValue sinksVal = obj.value( QStringLiteral( "sinks" ) );
  if ( !sinksVal.isArray() )
    return paleo::Result<SystemDocument>::error( QStringLiteral( "sourcesink.invalid_json" ),
                                                 QStringLiteral( "sinks 缺失或不是数组" ) );
  for ( const QJsonValue &val : sinksVal.toArray() )
  {
    if ( !val.isObject() )
      return paleo::Result<SystemDocument>::error( QStringLiteral( "sourcesink.invalid_json" ),
                                                   QStringLiteral( "sinks 数组项不是对象" ) );
    const QJsonObject o = val.toObject();
    SinkFeature k;
    k.id = o.value( QStringLiteral( "id" ) ).toString();
    k.name = o.value( QStringLiteral( "name" ) ).toString();
    const auto decodeHoles = []( const QJsonValue &holesVal,
                                 QVector<QPolygonF> *out ) -> paleo::VoidResult {
      if ( holesVal.isUndefined() || holesVal.isNull() )
        return paleo::VoidResult::ok( {} );
      if ( !holesVal.isArray() )
        return paleo::VoidResult::error( QStringLiteral( "sourcesink.invalid_json" ),
                                         QStringLiteral( "sink holes 不是数组" ) );
      for ( const QJsonValue &holeVal : holesVal.toArray() )
      {
        if ( !holeVal.isArray() )
          return paleo::VoidResult::error( QStringLiteral( "sourcesink.invalid_json" ),
                                           QStringLiteral( "sink hole 不是顶点数组" ) );
        const auto holeRes = decodeRingJson( holeVal.toArray() );
        if ( !holeRes )
          return paleo::VoidResult::error( holeRes.code(), holeRes.message() );
        out->append( holeRes.value() );
      }
      return paleo::VoidResult::ok( {} );
    };

    const QJsonValue partsVal = o.value( QStringLiteral( "parts" ) );
    if ( !partsVal.isUndefined() && !partsVal.isNull() )
    {
      if ( !partsVal.isArray() )
        return paleo::Result<SystemDocument>::error( QStringLiteral( "sourcesink.invalid_json" ),
                                                     QStringLiteral( "sink parts 不是数组" ) );
      const QJsonArray partsArr = partsVal.toArray();
      QVector<SinkPolygonPart> parts;
      parts.reserve( partsArr.size() );
      for ( const QJsonValue &partVal : partsArr )
      {
        if ( !partVal.isObject() )
          return paleo::Result<SystemDocument>::error( QStringLiteral( "sourcesink.invalid_json" ),
                                                       QStringLiteral( "sink part 不是对象" ) );
        const QJsonObject partObj = partVal.toObject();
        const QJsonValue extVal = partObj.value( QStringLiteral( "exterior" ) );
        if ( !extVal.isArray() )
          return paleo::Result<SystemDocument>::error( QStringLiteral( "sourcesink.invalid_json" ),
                                                       QStringLiteral( "sink part exterior 不是数组" ) );
        const auto extRes = decodeRingJson( extVal.toArray() );
        if ( !extRes )
          return paleo::Result<SystemDocument>::error( extRes.code(), extRes.message() );
        SinkPolygonPart part;
        part.exterior = extRes.value();
        const auto holesRes = decodeHoles( partObj.value( QStringLiteral( "holes" ) ), &part.holes );
        if ( !holesRes )
          return paleo::Result<SystemDocument>::error( holesRes.code(), holesRes.message() );
        parts.append( std::move( part ) );
      }
      setSinkParts( &k, parts );
    }
    else
    {
      const auto extRes = decodeRingJson( o.value( QStringLiteral( "polygon" ) ).toArray() );
      if ( !extRes )
        return paleo::Result<SystemDocument>::error( extRes.code(), extRes.message() );
      SinkPolygonPart part{ extRes.value(), {} };
      const auto holesRes = decodeHoles( o.value( QStringLiteral( "holes" ) ), &part.holes );
      if ( !holesRes )
        return paleo::Result<SystemDocument>::error( holesRes.code(), holesRes.message() );
      setSinkParts( &k, { std::move( part ) } );
    }
    k.linkId = o.value( QStringLiteral( "linkId" ) ).toString();
    k.note = o.value( QStringLiteral( "note" ) ).toString();
    k.fillColorHex = o.value( QStringLiteral( "fillColorHex" ) ).toString();
    k.strokeColorHex = o.value( QStringLiteral( "strokeColorHex" ) ).toString();
    const QJsonValue origVal = o.value( QStringLiteral( "origin" ) );
    if ( origVal.isObject() )
    {
      const QJsonObject orig = origVal.toObject();
      k.origin.kind = sinkOriginKindFromString( orig.value( QStringLiteral( "kind" ) ).toString() );
      k.origin.mapAssetId = orig.value( QStringLiteral( "mapAssetId" ) ).toString();
      k.origin.mapTitle = orig.value( QStringLiteral( "mapTitle" ) ).toString();
      k.origin.mapVersionId = orig.value( QStringLiteral( "mapVersionId" ) ).toString();
      k.origin.featureUid = orig.value( QStringLiteral( "featureUid" ) ).toString();
      k.origin.faciesCode = orig.value( QStringLiteral( "faciesCode" ) ).toString();
      k.origin.faciesName = orig.value( QStringLiteral( "faciesName" ) ).toString();
      k.origin.originStale = orig.value( QStringLiteral( "originStale" ) ).toBool( false );
      k.origin.staleReason = orig.value( QStringLiteral( "staleReason" ) ).toString();
    }
    const auto vr = validateSink( k );
    if ( !vr )
      return paleo::Result<SystemDocument>::error( vr.code(), vr.message() );
    doc.sinks.append( k );
  }

  return paleo::Result<SystemDocument>::ok( doc );
}

QVariantMap bindingToCatalogExtra( const SystemDocument &doc )
{
  QVariantMap extra;
  extra.insert( QStringLiteral( "schema_version" ), doc.schemaVersion );
  extra.insert( QStringLiteral( "frameworkAssetId" ), doc.binding.frameworkAssetId );
  extra.insert( QStringLiteral( "frameworkVersionId" ), doc.binding.frameworkVersionId );
  extra.insert( QStringLiteral( "unitId" ), doc.binding.unitId );
  extra.insert( QStringLiteral( "unitPath" ), doc.binding.unitPath );
  extra.insert( QStringLiteral( "topHorizon" ), doc.binding.topHorizon );
  extra.insert( QStringLiteral( "baseHorizon" ), doc.binding.baseHorizon );
  extra.insert( QStringLiteral( "stale" ), doc.binding.stale );
  if ( !doc.binding.staleReason.isEmpty() )
    extra.insert( QStringLiteral( "staleReason" ), doc.binding.staleReason );
  extra.insert( QStringLiteral( "source_count" ), doc.sources.size() );
  extra.insert( QStringLiteral( "sink_count" ), doc.sinks.size() );
  if ( !doc.title.isEmpty() )
    extra.insert( QStringLiteral( "title" ), doc.title );
  if ( !doc.crsWkt.isEmpty() )
    extra.insert( QStringLiteral( "crs_wkt" ), doc.crsWkt );
  return extra;
}

FrameworkBinding bindingFromCatalogExtra( const QVariantMap &extra )
{
  FrameworkBinding b;
  b.frameworkAssetId = extra.value( QStringLiteral( "frameworkAssetId" ) ).toString();
  b.frameworkVersionId = extra.value( QStringLiteral( "frameworkVersionId" ) ).toString();
  b.unitId = extra.value( QStringLiteral( "unitId" ) ).toString();
  b.unitPath = extra.value( QStringLiteral( "unitPath" ) ).toString();
  b.topHorizon = extra.value( QStringLiteral( "topHorizon" ) ).toString();
  b.baseHorizon = extra.value( QStringLiteral( "baseHorizon" ) ).toString();
  b.stale = extra.value( QStringLiteral( "stale" ) ).toBool();
  b.staleReason = extra.value( QStringLiteral( "staleReason" ) ).toString();
  return b;
}

} // namespace SourceSink

// 层：数据
#include "stratigraphicunit.h"
#include "horizonhierarchy.h"

#include <QCryptographicHash>
#include <QJsonValue>
#include <QRegularExpression>
#include <QVariantMap>

namespace paleo::strat
{

QString cacheKey( const UnitSelection &selection, const QString &unitFingerprint, const QString &parameterSha256 )
{
  if ( !selection.isValid() )
    return {};
  QString unit = QStringLiteral( "agg:" ) + selection.intervalId;
  if ( selection.isSecondaryInterval() )
    unit += QStringLiteral( "|sec:" ) + selection.secondaryTop + QChar( 0x1e ) + selection.secondaryBottom;
  const QByteArray text = QStringList{ selection.schemeId, selection.revision, unit, unitFingerprint, parameterSha256 }
                            .join( QChar( 0x1f ) )
                            .toUtf8();
  return QString::fromLatin1( QCryptographicHash::hash( text, QCryptographicHash::Sha256 ).toHex() );
}

QString layerToken( const UnitSelection &selection )
{
  if ( !selection.isValid() )
    return {};
  const QString base = QStringLiteral( "agg-" ) + selection.intervalId;
  if ( !selection.isSecondaryInterval() )
    return base;
  const QByteArray secKey = ( selection.secondaryTop + QChar( 0x1f ) + selection.secondaryBottom ).toUtf8();
  const QString hash8 = QString::fromLatin1( QCryptographicHash::hash( secKey, QCryptographicHash::Sha256 ).toHex().left( 8 ) );
  return base + QStringLiteral( "-s2-" ) + hash8;
}

bool isRetiredLayerHorizon( const QString &horizon )
{
  static const QRegularExpression generated( QStringLiteral( R"(^sub-[0-9a-f]{16}$)" ) );
  return generated.match( horizon ).hasMatch();
}

bool isRetiredAnalysisResult( const QVariantMap &metadata )
{
  const auto retiredUnit = []( const QVariantMap &unit ) {
    return !unit.value( QStringLiteral( "subIntervalId" ) ).toString().isEmpty() ||
           unit.value( QStringLiteral( "subIndex" ) ).toInt() > 0;
  };
  if ( retiredUnit( metadata.value( QStringLiteral( "unitSelection" ) ).toMap() ) ||
       retiredUnit( metadata.value( QStringLiteral( "algorithm_parameters" ) ).toMap()
                      .value( QStringLiteral( "unitSelection" ) ).toMap() ) )
    return true;
  const auto sub = metadata.value( QStringLiteral( "subIntervalId" ) ).toString();
  // Older composition versions copied the plain horizon name into subIntervalId.
  if ( !sub.isEmpty() && ( !metadata.value( QStringLiteral( "intervalId" ) ).toString().isEmpty() ||
                           isRetiredLayerHorizon( sub ) ) )
    return true;
  for ( const auto key : { "horizon", "source_horizon", "analysisLayerKey" } )
    if ( isRetiredLayerHorizon( metadata.value( QLatin1String( key ) ).toString() ) )
      return true;
  return false;
}

LabelClassification classifyLabel( const QString &label, const QStringList &orderedBoundaries )
{
  LabelClassification out;
  const QString text = label.trimmed();
  if ( text.isEmpty() )
    return out;
  if ( orderedBoundaries.contains( text ) )
  {
    out.kind = LabelKind::Boundary;
    out.top = text;
    return out;
  }
  static const QRegularExpression re( QStringLiteral( R"(^(.+?)\s*[-–—~]\s*(.+?)$)" ) );
  const auto m = re.match( text );
  if ( !m.hasMatch() )
    return out;
  const int a = orderedBoundaries.indexOf( m.captured( 1 ) );
  const int b = orderedBoundaries.indexOf( m.captured( 2 ) );
  if ( a < 0 || b < 0 )
    return out;
  out.top = m.captured( 1 );
  out.bottom = m.captured( 2 );
  if ( b != a + 1 )
  {
    out.kind = LabelKind::NonAdjacent;
    return out;
  }
  out.kind = LabelKind::Interval;
  return out;
}

QVector<QPair<QString, QString>> adjacentIntervals( const QStringList &orderedBoundaries )
{
  QVector<QPair<QString, QString>> out;
  for ( int i = 0; i + 1 < orderedBoundaries.size(); ++i )
    out.push_back( { orderedBoundaries.at( i ), orderedBoundaries.at( i + 1 ) } );
  return out;
}

QVariantMap toMap( const UnitSelection &selection )
{
  QVariantMap m;
  if ( !selection.isValid() )
    return m;
  m.insert( QStringLiteral( "schemeId" ), selection.schemeId );
  m.insert( QStringLiteral( "revision" ), selection.revision );
  m.insert( QStringLiteral( "intervalId" ), selection.intervalId );
  m.insert( QStringLiteral( "aggregate" ), selection.aggregate );
  if ( !selection.displayName.isEmpty() )
    m.insert( QStringLiteral( "displayName" ), selection.displayName );
  if ( !selection.topBoundary.isEmpty() )
    m.insert( QStringLiteral( "topBoundary" ), selection.topBoundary );
  if ( !selection.bottomBoundary.isEmpty() )
    m.insert( QStringLiteral( "bottomBoundary" ), selection.bottomBoundary );
  if ( selection.isSecondaryInterval() )
  {
    m.insert( QStringLiteral( "secondaryTop" ), selection.secondaryTop );
    m.insert( QStringLiteral( "secondaryBottom" ), selection.secondaryBottom );
  }
  return m;
}

UnitSelection fromMap( const QVariantMap &map )
{
  UnitSelection s;
  for ( const auto name : { "schemeId", "intervalId", "revision", "subIntervalId", "secondaryTop", "secondaryBottom" } )
  {
    const QLatin1String key( name );
    if ( map.contains( key ) && map.value( key ).metaType().id() != QMetaType::QString )
      return {};
  }
  if ( map.contains( QStringLiteral( "aggregate" ) ) &&
       map.value( QStringLiteral( "aggregate" ) ).metaType().id() != QMetaType::Bool )
    return {};
  if ( map.contains( QStringLiteral( "subIndex" ) ) )
  {
    const auto index = QJsonValue::fromVariant( map.value( QStringLiteral( "subIndex" ) ) );
    if ( !index.isDouble() || index.toDouble() != 0 )
      return {};
  }
  s.schemeId = map.value( QStringLiteral( "schemeId" ) ).toString();
  s.revision = map.value( QStringLiteral( "revision" ) ).toString();
  s.intervalId = map.value( QStringLiteral( "intervalId" ) ).toString();
  s.subIntervalId = map.value( QStringLiteral( "subIntervalId" ) ).toString();
  s.aggregate = map.value( QStringLiteral( "aggregate" ), true ).toBool();
  s.subIndex = map.value( QStringLiteral( "subIndex" ) ).toInt();
  s.displayName = map.value( QStringLiteral( "displayName" ) ).toString();
  s.topBoundary = map.value( QStringLiteral( "topBoundary" ) ).toString();
  s.bottomBoundary = map.value( QStringLiteral( "bottomBoundary" ) ).toString();
  s.secondaryTop = map.value( QStringLiteral( "secondaryTop" ) ).toString();
  s.secondaryBottom = map.value( QStringLiteral( "secondaryBottom" ) ).toString();
  if ( !s.isValid() )
    return {};
  return s;
}

QString analysisLayerKey( const UnitSelection &selection, const QString &legacyHorizon )
{
  if ( selection.isValid() )
  {
    const QString tok = layerToken( selection );
    if ( !tok.isEmpty() )
      return tok;
  }
  return legacyHorizon.trimmed();
}

QString unitDisplayPath( const UnitSelection &selection )
{
  if ( !selection.isValid() )
    return {};
  const QString parentLabel = ( !selection.topBoundary.isEmpty() && !selection.bottomBoundary.isEmpty() )
                                  ? ( selection.topBoundary + QStringLiteral( "–" ) + selection.bottomBoundary )
                                  : selection.intervalId;
  if ( !selection.isSecondaryInterval() )
    return !selection.displayName.trimmed().isEmpty() ? selection.displayName.trimmed() : parentLabel;
  if ( selection.displayName.contains( QStringLiteral( " / " ) ) )
    return selection.displayName.trimmed();
  const QString secTop = paleo::horizon::shortHorizonDisplayName( selection.secondaryTop );
  const QString secBot = paleo::horizon::shortHorizonDisplayName( selection.secondaryBottom );
  return parentLabel + QStringLiteral( " / " ) + secTop + QStringLiteral( "–" ) + secBot;
}

} // namespace paleo::strat

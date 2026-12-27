// 层：数据
#include "sourcesinksystem.h"

#include <QJsonObject>

namespace SourceSink
{

QString stratigraphicDisplayPath( const paleo::strat::UnitSelection &unit )
{
  return paleo::strat::unitDisplayPath( unit );
}

paleo::strat::UnitSelection FrameworkBinding::toUnitSelection() const
{
  if ( !isStratigraphicUnit() )
    return {};
  paleo::strat::UnitSelection u;
  u.schemeId = schemeId;
  u.revision = schemeRevision;
  u.intervalId = intervalId;
  u.aggregate = true;
  u.secondaryTop = secondaryTop;
  u.secondaryBottom = secondaryBottom;
  if ( !isSecondaryStratUnit() )
  {
    u.topBoundary = topHorizon;
    u.bottomBoundary = baseHorizon;
  }
  u.displayName = unitPath;
  return u.isValid() ? u : paleo::strat::UnitSelection{};
}

QString FrameworkBinding::analysisKey() const
{
  if ( isStratigraphicUnit() )
  {
    const QString key = paleo::strat::layerToken( toUnitSelection() );
    if ( !key.isEmpty() )
      return key;
    if ( !unitId.isEmpty() )
      return unitId;
  }
  return topHorizon;
}

paleo::Result<FrameworkBinding> bindToStratigraphicUnit(
    const paleo::strat::UnitSelection &unit )
{
  if ( !unit.isValid() )
    return paleo::Result<FrameworkBinding>::error(
        QStringLiteral( "sourcesink.invalid_strat_unit" ),
        QStringLiteral( "所选地震层段无效，无法绑定源汇系统" ) );

  FrameworkBinding out;
  out.unitId = paleo::strat::layerToken( unit );
  out.unitPath = stratigraphicDisplayPath( unit );
  out.schemeId = unit.schemeId;
  out.schemeRevision = unit.revision;
  out.intervalId = unit.intervalId;
  out.secondaryTop = unit.secondaryTop;
  out.secondaryBottom = unit.secondaryBottom;
  out.stratLevel = unit.isSecondaryInterval() ? 2 : 1;
  out.topHorizon = unit.isSecondaryInterval() ? unit.secondaryTop : unit.topBoundary;
  out.baseHorizon = unit.isSecondaryInterval() ? unit.secondaryBottom : unit.bottomBoundary;
  return paleo::Result<FrameworkBinding>::ok( out );
}

QJsonObject encodeBindingJson( const FrameworkBinding &binding )
{
  QJsonObject b;
  b.insert( QStringLiteral( "frameworkAssetId" ), binding.frameworkAssetId );
  b.insert( QStringLiteral( "frameworkVersionId" ), binding.frameworkVersionId );
  b.insert( QStringLiteral( "unitId" ), binding.unitId );
  b.insert( QStringLiteral( "unitPath" ), binding.unitPath );
  b.insert( QStringLiteral( "topHorizon" ), binding.topHorizon );
  b.insert( QStringLiteral( "baseHorizon" ), binding.baseHorizon );
  b.insert( QStringLiteral( "stale" ), binding.stale );
  if ( !binding.staleReason.isEmpty() )
    b.insert( QStringLiteral( "staleReason" ), binding.staleReason );
  if ( !binding.schemeId.isEmpty() )
    b.insert( QStringLiteral( "schemeId" ), binding.schemeId );
  if ( !binding.schemeRevision.isEmpty() )
    b.insert( QStringLiteral( "schemeRevision" ), binding.schemeRevision );
  if ( !binding.intervalId.isEmpty() )
    b.insert( QStringLiteral( "intervalId" ), binding.intervalId );
  if ( !binding.secondaryTop.isEmpty() )
    b.insert( QStringLiteral( "secondaryTop" ), binding.secondaryTop );
  if ( !binding.secondaryBottom.isEmpty() )
    b.insert( QStringLiteral( "secondaryBottom" ), binding.secondaryBottom );
  if ( binding.stratLevel > 0 )
    b.insert( QStringLiteral( "stratLevel" ), binding.stratLevel );
  return b;
}

FrameworkBinding decodeBindingJson( const QJsonObject &b )
{
  FrameworkBinding out;
  out.frameworkAssetId = b.value( QStringLiteral( "frameworkAssetId" ) ).toString();
  out.frameworkVersionId = b.value( QStringLiteral( "frameworkVersionId" ) ).toString();
  out.unitId = b.value( QStringLiteral( "unitId" ) ).toString();
  out.unitPath = b.value( QStringLiteral( "unitPath" ) ).toString();
  out.topHorizon = b.value( QStringLiteral( "topHorizon" ) ).toString();
  out.baseHorizon = b.value( QStringLiteral( "baseHorizon" ) ).toString();
  out.stale = b.value( QStringLiteral( "stale" ) ).toBool( false );
  out.staleReason = b.value( QStringLiteral( "staleReason" ) ).toString();
  out.schemeId = b.value( QStringLiteral( "schemeId" ) ).toString();
  out.schemeRevision = b.value( QStringLiteral( "schemeRevision" ) ).toString();
  out.intervalId = b.value( QStringLiteral( "intervalId" ) ).toString();
  out.secondaryTop = b.value( QStringLiteral( "secondaryTop" ) ).toString();
  out.secondaryBottom = b.value( QStringLiteral( "secondaryBottom" ) ).toString();
  out.stratLevel = b.value( QStringLiteral( "stratLevel" ) ).toInt( 0 );
  if ( out.stratLevel == 0 && out.isStratigraphicUnit() )
    out.stratLevel = out.isSecondaryStratUnit() ? 2 : 1;
  return out;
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
  if ( doc.binding.isStratigraphicUnit() )
  {
    const auto unit = doc.binding.toUnitSelection();
    extra.insert( QStringLiteral( "schemeId" ), doc.binding.schemeId );
    extra.insert( QStringLiteral( "schemeRevision" ), doc.binding.schemeRevision );
    extra.insert( QStringLiteral( "intervalId" ), doc.binding.intervalId );
    if ( !doc.binding.secondaryTop.isEmpty() )
      extra.insert( QStringLiteral( "secondaryTop" ), doc.binding.secondaryTop );
    if ( !doc.binding.secondaryBottom.isEmpty() )
      extra.insert( QStringLiteral( "secondaryBottom" ), doc.binding.secondaryBottom );
    extra.insert( QStringLiteral( "stratLevel" ), doc.binding.isSecondaryStratUnit() ? 2 : 1 );
    extra.insert( QStringLiteral( "horizon" ), doc.binding.analysisKey() );
    if ( unit.isValid() )
      extra.insert( QStringLiteral( "unitSelection" ), paleo::strat::toMap( unit ) );
  }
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
  b.schemeId = extra.value( QStringLiteral( "schemeId" ) ).toString();
  b.schemeRevision = extra.value( QStringLiteral( "schemeRevision" ) ).toString();
  b.intervalId = extra.value( QStringLiteral( "intervalId" ) ).toString();
  b.secondaryTop = extra.value( QStringLiteral( "secondaryTop" ) ).toString();
  b.secondaryBottom = extra.value( QStringLiteral( "secondaryBottom" ) ).toString();
  b.stratLevel = extra.value( QStringLiteral( "stratLevel" ) ).toInt( 0 );
  if ( b.schemeId.isEmpty() && extra.contains( QStringLiteral( "unitSelection" ) ) )
  {
    const auto u = paleo::strat::fromMap( extra.value( QStringLiteral( "unitSelection" ) ).toMap() );
    if ( u.isValid() )
    {
      b.schemeId = u.schemeId;
      b.schemeRevision = u.revision;
      b.intervalId = u.intervalId;
      b.secondaryTop = u.secondaryTop;
      b.secondaryBottom = u.secondaryBottom;
      if ( b.stratLevel == 0 )
        b.stratLevel = u.isSecondaryInterval() ? 2 : 1;
    }
  }
  if ( b.stratLevel == 0 && b.isStratigraphicUnit() )
    b.stratLevel = b.isSecondaryStratUnit() ? 2 : 1;
  return b;
}

} // namespace SourceSink

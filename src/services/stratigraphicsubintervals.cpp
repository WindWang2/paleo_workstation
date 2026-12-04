// 层：数据
#include "stratigraphicsubintervals.h"

#include <algorithm>
#include <limits>

namespace fw = paleo::data::framework;
using paleo::data::StratigraphicScheme;

namespace paleo::strat
{

StratigraphicScheme draftScheme( const QString &schemeId, const QString &name, const QStringList &orderedBoundaries,
                                 const WellTopTable &tops, const QString &depthType )
{
  StratigraphicScheme s;
  s.id = schemeId.toStdString();
  s.name = name.toStdString();
  int order = 0;
  for ( const QString &b : orderedBoundaries )
  {
    paleo::data::StratigraphicBoundary boundary;
    boundary.name = b.toStdString();
    boundary.order = ++order;
    boundary.kind = "horizon";
    boundary.source = "project_boundaries";
    s.boundaries.push_back( boundary );
  }
  fw::deriveUnits( s );
  QList<qlonglong> wells = tops.keys();
  std::sort( wells.begin(), wells.end() );
  for ( std::size_t i = 0; i < s.intervals.size(); ++i )
  {
    const auto &iv = s.intervals[i];
    const QString top = QString::fromStdString( fw::findBoundary( s, iv.top )->name );
    const QString bottom = QString::fromStdString( fw::findBoundary( s, iv.bottom )->name );
    for ( qlonglong w : wells )
    {
      const auto &t = tops.value( w );
      if ( !t.contains( top ) && !t.contains( bottom ) )
        continue; // 该井与此父单元无任何证据，不写出现记录
      paleo::data::WellIntervalOccurrence o;
      o.wellId = w;
      o.interval = iv.id;
      o.depthType = depthType.toStdString();
      o.depthUnit = "m";
      o.top = t.value( top, std::numeric_limits<double>::quiet_NaN() );
      o.bottom = t.value( bottom, std::numeric_limits<double>::quiet_NaN() );
      if ( !t.contains( top ) )
        o.status = "top_missing";
      else if ( !t.contains( bottom ) )
        o.status = "not_penetrated";
      else if ( o.top == o.bottom )
        o.status = "pinched_out";
      s.wellOccurrences.push_back( o );
    }
  }
  return s;
}

QVector<SelectorParent> selectorOptions( const StratigraphicScheme &scheme )
{
  QVector<SelectorParent> out;
  for ( const auto &iv : scheme.intervals )
  {
    if ( iv.status != "valid" )
      continue;
    SelectorParent p;
    p.intervalId = QString::fromStdString( iv.id.value );
    p.label = QString::fromStdString( fw::displayName( scheme, iv.id ) );
    out.push_back( p );
  }
  return out;
}

UnitSelection makeSelection( const StratigraphicScheme &scheme, const QString &intervalId )
{
  UnitSelection sel;
  const paleo::data::IntervalId iid{ intervalId.toStdString() };
  const auto *iv = fw::findInterval( scheme, iid );
  if ( !iv || iv->status != "valid" )
    return sel;
  sel.schemeId = QString::fromStdString( scheme.id );
  sel.revision = QString::fromStdString( scheme.revision.value );
  sel.intervalId = intervalId;
  // 上下界面从方案边界表派生写入，禁止调用方拆分显示名。
  if ( const auto *top = fw::findBoundary( scheme, iv->top ) )
    sel.topBoundary = QString::fromStdString( top->name );
  if ( const auto *bot = fw::findBoundary( scheme, iv->bottom ) )
    sel.bottomBoundary = QString::fromStdString( bot->name );
  sel.aggregate = true;
  sel.displayName = QString::fromStdString( fw::displayName( scheme, iid ) );
  return sel;
}

} // namespace paleo::strat

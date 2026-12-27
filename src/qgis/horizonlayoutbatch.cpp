// 层：QGIS 封装
#include "horizonlayoutbatch.h"
#include "layoutexport.h"
#include "qgislayerservice.h"

#include <QPointer>
#include <QVariant>
#include <QVector>

#include <qgscoordinatetransform.h>
#include <qgsexception.h>
#include <qgslayout.h>
#include <qgslayoutitem.h>
#include <qgslayoutitemlabel.h>
#include <qgslayoutitemmap.h>
#include <qgslayoutundostack.h>
#include <qgsmaplayer.h>
#include <qgsprintlayout.h>
#include <qgsproject.h>
#include <qgsreadwritecontext.h>
#include <qgsrectangle.h>

namespace PaleoHorizonLayoutBatch
{

struct GuardedLayerList
{
  QList<QPointer<QgsMapLayer>> layers;
};

struct GuardedLayout
{
  QPointer<QgsPrintLayout> layout;
};

struct SavedState
{
  QPointer<QgsPrintLayout> layout;
  struct MapState
  {
    QPointer<QgsLayoutItemMap> map;
    QList<QPointer<QgsMapLayer>> layers;
    QgsRectangle extent;
    bool followPreset = false;
  };
  QVector<MapState> states;
  QPointer<QgsLayoutItemLabel> title;
  QString titleBackup;
  bool active = true;
};

namespace
{

QgsRectangle combinedExtent( const QList<QgsMapLayer *> &layers, QgsLayoutItemMap *map )
{
  QgsRectangle extent;
  if ( !map || !map->layout() )
    return extent;
  const QgsCoordinateReferenceSystem mapCrs = map->crs();
  for ( QgsMapLayer *layer : layers )
  {
    if ( !layer )
      continue;
    if ( layer->customProperty( QStringLiteral( "paleoBasemap" ) ).toBool() )
      continue;
    QgsRectangle bounds = layer->extent();
    if ( bounds.isNull() || !bounds.isFinite() )
      continue;
    const QgsCoordinateReferenceSystem layerCrs = layer->crs();
    if ( mapCrs.isValid() && layerCrs != mapCrs )
    {
      if ( !layerCrs.isValid() )
        continue;
      try
      {
        QgsCoordinateTransform xf( layerCrs, mapCrs, map->layout()->project() );
        if ( !xf.isValid() )
          continue;
        bounds = xf.transformBoundingBox( bounds );
      }
      catch ( const QgsCsException & )
      {
        continue;
      }
    }
    if ( bounds.isNull() || !bounds.isFinite() )
      continue;
    if ( extent.isNull() )
      extent = bounds;
    else
      extent.combineExtentWith( bounds );
  }
  return extent;
}

} // namespace

QObject *instantiateLayerObj( QgisLayerService *layers, const QString &layerId )
{
  return layers ? layers->instantiate( layerId ) : nullptr;
}

QObject *layoutHandleObj( const PaleoLayoutExport::LayoutHandle *handle )
{
  return handle ? handle->layout() : nullptr;
}

QgsProject *layoutProject( const QgsPrintLayout *layout )
{
  return layout ? layout->project() : nullptr;
}

QgsProject *layoutProjectObj( const QObject *layout )
{
  return layoutProject( qobject_cast<const QgsPrintLayout *>( layout ) );
}

bool isLayoutBusy( const QgsPrintLayout *layout, const char *propName )
{
  return layout && propName && layout->property( propName ).toBool();
}

bool isLayoutBusyObj( const QObject *layout, const char *propName )
{
  return isLayoutBusy( qobject_cast<const QgsPrintLayout *>( layout ), propName );
}

void setLayoutBusy( QgsPrintLayout *layout, const char *propName, bool busy )
{
  if ( !layout || !propName )
    return;
  layout->setProperty( propName, busy ? QVariant( true ) : QVariant() );
}

void setLayoutBusyObj( QObject *layout, const char *propName, bool busy )
{
  setLayoutBusy( qobject_cast<QgsPrintLayout *>( layout ), propName, busy );
}

std::shared_ptr<GuardedLayout> guardLayout( QgsPrintLayout *layout )
{
  auto out = std::make_shared<GuardedLayout>();
  out->layout = layout;
  return out;
}

std::shared_ptr<GuardedLayout> guardLayoutObj( QObject *layout )
{
  return guardLayout( qobject_cast<QgsPrintLayout *>( layout ) );
}

void setGuardedLayoutBusy( GuardedLayout *guarded, const char *propName, bool busy )
{
  if ( !guarded )
    return;
  setLayoutBusy( guarded->layout, propName, busy );
}

QStringList layerIds( const QList<QgsMapLayer *> &layers )
{
  QStringList ids;
  for ( QgsMapLayer *layer : layers )
    if ( layer )
      ids.append( layer->id() );
  return ids;
}

QStringList layerIdsObj( const QList<QObject *> &layers )
{
  QList<QgsMapLayer *> typed;
  typed.reserve( layers.size() );
  for ( QObject *obj : layers )
    if ( auto *layer = qobject_cast<QgsMapLayer *>( obj ) )
      typed.append( layer );
  return layerIds( typed );
}

QList<QgsMapLayer *> resolveProjectLayers( QgsProject *project, const QStringList &ids )
{
  QList<QgsMapLayer *> out;
  if ( !project )
    return out;
  for ( const QString &id : ids )
    if ( QgsMapLayer *layer = project->mapLayer( id ) )
      out.append( layer );
  return out;
}

QList<QObject *> resolveProjectLayerObjs( QgsProject *project, const QStringList &ids )
{
  QList<QObject *> out;
  for ( QgsMapLayer *layer : resolveProjectLayers( project, ids ) )
    out.append( layer );
  return out;
}

std::shared_ptr<GuardedLayerList> guardLayers( const QList<QgsMapLayer *> &layers )
{
  auto out = std::make_shared<GuardedLayerList>();
  for ( QgsMapLayer *layer : layers )
    out->layers.append( layer );
  return out;
}

std::shared_ptr<GuardedLayerList> guardLayersObj( const QList<QObject *> &layers )
{
  QList<QgsMapLayer *> typed;
  typed.reserve( layers.size() );
  for ( QObject *obj : layers )
    if ( auto *layer = qobject_cast<QgsMapLayer *>( obj ) )
      typed.append( layer );
  return guardLayers( typed );
}

bool hasAliveLayers( const GuardedLayerList *guarded )
{
  if ( !guarded )
    return false;
  for ( const QPointer<QgsMapLayer> &layer : guarded->layers )
    if ( layer )
      return true;
  return false;
}

bool serializeLayoutXml( QgsPrintLayout *layout, QDomDocument &outDoc )
{
  if ( !layout )
    return false;
  QgsReadWriteContext context;
  outDoc.appendChild( layout->writeXml( outDoc, context ) );
  return true;
}

bool serializeLayoutXmlObj( QObject *layout, QDomDocument &outDoc )
{
  return serializeLayoutXml( qobject_cast<QgsPrintLayout *>( layout ), outDoc );
}

std::shared_ptr<SavedState> captureState( QgsPrintLayout *layout )
{
  if ( !layout )
    return nullptr;
  auto state = std::make_shared<SavedState>();
  state->layout = layout;
  // 批处理是版面骨架的原子操作：不进 undo 历史。
  if ( layout->undoStack() )
    layout->undoStack()->blockCommands( true );
  QList<QgsLayoutItemMap *> maps;
  layout->layoutItems( maps );
  for ( QgsLayoutItemMap *map : maps )
  {
    QList<QPointer<QgsMapLayer>> original;
    for ( QgsMapLayer *layer : map->layers() )
      original.append( layer );
    state->states.append( { map, original, map->extent(), map->followVisibilityPreset() } );
  }
  state->title =
      qobject_cast<QgsLayoutItemLabel *>( layout->itemById( QStringLiteral( "title" ) ) );
  state->titleBackup = state->title ? state->title->text() : QString();
  return state;
}

std::shared_ptr<SavedState> captureStateObj( QObject *layout )
{
  return captureState( qobject_cast<QgsPrintLayout *>( layout ) );
}

bool isLayoutAlive( const SavedState *state )
{
  return state && state->layout;
}

bool hasMapItems( const SavedState *state )
{
  return state && !state->states.isEmpty();
}

paleo::Result<ApplyStatus> applyHorizon( SavedState *state, const GuardedLayerList *guarded,
                                         const QString &titleText )
{
  if ( !state || !state->layout )
    return paleo::Result<ApplyStatus>::ok( ApplyStatus::LayoutGone );
  QList<QgsMapLayer *> layers;
  if ( guarded )
    for ( const QPointer<QgsMapLayer> &layer : guarded->layers )
      if ( layer )
        layers.append( layer.data() );
  if ( layers.isEmpty() )
    return paleo::Result<ApplyStatus>::ok( ApplyStatus::NoLayers );
  if ( state->states.isEmpty() )
    return paleo::Result<ApplyStatus>::ok( ApplyStatus::NoMapItems );
  for ( const SavedState::MapState &ms : std::as_const( state->states ) )
  {
    QgsLayoutItemMap *map = ms.map;
    if ( !map )
      continue;
    map->setFollowVisibilityPreset( false ); // 批量出图即快照语义
    map->setLayers( layers );
    try
    {
      const auto extent = combinedExtent( layers, map );
      if ( !extent.isNull() && !extent.isEmpty() )
        map->zoomToExtent( extent ); // preserve the designed page frame for every horizon
    }
    catch ( const QgsCsException &ex )
    {
      return paleo::Result<ApplyStatus>::error(
          QStringLiteral( "layout_snapshot_failed" ), ex.what(),
          QVariantMap{{ QStringLiteral( "operation" ), QStringLiteral( "applyHorizon" ) }} );
    }
  }
  if ( state->title )
    state->title->setText( titleText );
  return paleo::Result<ApplyStatus>::ok( ApplyStatus::Ok );
}

void restoreState( SavedState *state )
{
  if ( !state || !state->active )
    return;
  state->active = false;
  for ( const SavedState::MapState &ms : std::as_const( state->states ) )
  {
    if ( !ms.map )
      continue;
    ms.map->setFollowVisibilityPreset( ms.followPreset );
    QList<QgsMapLayer *> original;
    for ( const QPointer<QgsMapLayer> &layer : ms.layers )
      if ( layer )
        original.append( layer.data() );
    ms.map->setLayers( original );
    ms.map->setExtent( ms.extent );
  }
  if ( state->title )
    state->title->setText( state->titleBackup );
  if ( state->layout && state->layout->undoStack() )
    state->layout->undoStack()->blockCommands( false );
}

} // namespace PaleoHorizonLayoutBatch

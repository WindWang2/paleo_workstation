// 层：QGIS 封装
#pragma once

#include "../domain/result.h"
#include <QDomDocument>
#include <QList>
#include <QString>
#include <QStringList>
#include <memory>

class QObject;
class QgsMapLayer;
class QgsPrintLayout;
class QgsProject;
class QgisLayerService;
namespace PaleoLayoutExport { class LayoutHandle; }

// qgis/horizonlayoutbatch — 批量按层位出图的 QGIS 版面操作封装。
// 将 QgsPrintLayout / QgsLayoutItemMap / QgsLayoutItemLabel / QgsCoordinateTransform /
// QgsReadWriteContext 收口在封装层，使 workflow/horizonbatchexport.cpp 不再直接
// include <qgs*.h>（AGENTS.md 批 2 收敛）。
namespace PaleoHorizonLayoutBatch
{

struct GuardedLayerList;
struct GuardedLayout;
struct SavedState;

QObject *instantiateLayerObj( QgisLayerService *layers, const QString &layerId );
QObject *layoutHandleObj( const PaleoLayoutExport::LayoutHandle *handle );

QgsProject *layoutProject( const QgsPrintLayout *layout );
QgsProject *layoutProjectObj( const QObject *layout );
bool isLayoutBusy( const QgsPrintLayout *layout, const char *propName );
bool isLayoutBusyObj( const QObject *layout, const char *propName );
void setLayoutBusy( QgsPrintLayout *layout, const char *propName, bool busy );
void setLayoutBusyObj( QObject *layout, const char *propName, bool busy );
std::shared_ptr<GuardedLayout> guardLayout( QgsPrintLayout *layout );
std::shared_ptr<GuardedLayout> guardLayoutObj( QObject *layout );
void setGuardedLayoutBusy( GuardedLayout *guarded, const char *propName, bool busy );

QStringList layerIds( const QList<QgsMapLayer *> &layers );
QStringList layerIdsObj( const QList<QObject *> &layers );
QList<QgsMapLayer *> resolveProjectLayers( QgsProject *project, const QStringList &ids );
QList<QObject *> resolveProjectLayerObjs( QgsProject *project, const QStringList &ids );

std::shared_ptr<GuardedLayerList> guardLayers( const QList<QgsMapLayer *> &layers );
std::shared_ptr<GuardedLayerList> guardLayersObj( const QList<QObject *> &layers );
bool hasAliveLayers( const GuardedLayerList *guarded );

bool serializeLayoutXml( QgsPrintLayout *layout, QDomDocument &outDoc );
bool serializeLayoutXmlObj( QObject *layout, QDomDocument &outDoc );

// 保存版面地图项快照与标题文本，并屏蔽 undo 栈；配合 restoreState 幂等还原。
std::shared_ptr<SavedState> captureState( QgsPrintLayout *layout );
std::shared_ptr<SavedState> captureStateObj( QObject *layout );
bool isLayoutAlive( const SavedState *state );
bool hasMapItems( const SavedState *state );

enum class ApplyStatus
{
  Ok,
  LayoutGone,
  NoLayers,
  NoMapItems,
  Error,
};

paleo::Result<ApplyStatus> applyHorizon( SavedState *state, const GuardedLayerList *layers,
                                         const QString &titleText );

void restoreState( SavedState *state );

} // namespace PaleoHorizonLayoutBatch

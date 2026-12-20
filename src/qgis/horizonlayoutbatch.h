// 层：QGIS 封装
#pragma once

#include <QDomDocument>
#include <QList>
#include <QString>
#include <QStringList>
#include <memory>

class QgsMapLayer;
class QgsPrintLayout;
class QgsProject;

// qgis/horizonlayoutbatch — 批量按层位出图的 QGIS 版面操作封装。
// 将 QgsPrintLayout / QgsLayoutItemMap / QgsLayoutItemLabel / QgsCoordinateTransform /
// QgsReadWriteContext 收口在封装层，使 workflow/horizonbatchexport.cpp 不再直接
// include <qgs*.h>（AGENTS.md 批 2 收敛）。
namespace PaleoHorizonLayoutBatch
{

struct GuardedLayerList;
struct GuardedLayout;
struct SavedState;

QgsProject *layoutProject( const QgsPrintLayout *layout );
bool isLayoutBusy( const QgsPrintLayout *layout, const char *propName );
void setLayoutBusy( QgsPrintLayout *layout, const char *propName, bool busy );
std::shared_ptr<GuardedLayout> guardLayout( QgsPrintLayout *layout );
void setGuardedLayoutBusy( GuardedLayout *guarded, const char *propName, bool busy );

QStringList layerIds( const QList<QgsMapLayer *> &layers );
QList<QgsMapLayer *> resolveProjectLayers( QgsProject *project, const QStringList &ids );

std::shared_ptr<GuardedLayerList> guardLayers( const QList<QgsMapLayer *> &layers );
bool hasAliveLayers( const GuardedLayerList *guarded );

bool serializeLayoutXml( QgsPrintLayout *layout, QDomDocument &outDoc );

// 保存版面地图项快照与标题文本，并屏蔽 undo 栈；配合 restoreState 幂等还原。
std::shared_ptr<SavedState> captureState( QgsPrintLayout *layout );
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

ApplyStatus applyHorizon( SavedState *state, const GuardedLayerList *layers,
                          const QString &titleText, QString *error = nullptr );

void restoreState( SavedState *state );

} // namespace PaleoHorizonLayoutBatch

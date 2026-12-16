// 层：功能
#include "workflows.h"
#include "workflows_internal.h"

#include "../catalog/datacatalog.h"
#include "../qgis/qgislayerservice.h"
#include "derivedassets.h"

#include <QObject>
#include <qgsmaplayer.h>

namespace paleo::workflow_detail {

void stampLayerAssetLink( QgisLayerService *layers, const QString &layerId,
                          const QString &assetId )
{
  if ( !layers || layerId.isEmpty() || assetId.isEmpty() )
    return;
  if ( QgsMapLayer *l = layers->layer( layerId ) )
    l->setCustomProperty( QStringLiteral( "paleoAssetId" ), assetId );
}

DerivedAssetRegistrar derivedRegistrarOf( const QObject *wf, QString *error )
{
  DataCatalog *catalog = PaleoWorkflowDerivedCatalog( wf );
  if ( !catalog )
  {
    paleo::workflow_detail::setError( error, QObject::tr( "工作流未绑定数据目录（catalog）——派生产物无法登记到工程" ) );
    return DerivedAssetRegistrar();
  }
  return DerivedAssetRegistrar( catalog, PaleoWorkflowDerivedProjectDir( wf ) );
}

} // namespace paleo::workflow_detail

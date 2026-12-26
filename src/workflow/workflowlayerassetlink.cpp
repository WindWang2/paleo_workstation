// 层：功能
#include "workflows.h"
#include "workflows_internal.h"

#include "../catalog/datacatalog.h"
#include "../qgis/layerassetlink.h"
#include "derivedassets.h"

#include <QObject>

void PaleoWorkflowBindDerivedCatalog( QObject *workflow, DataCatalog *catalog,
                                      const QString &projectDir )
{
  if ( !workflow )
    return;
  // WF-16-F01：三类工作流经 typed setCatalog 同步成员变量、抬升代次并取消在途任务，
  // 避免仅盖动态属性导致成员态分裂与旧工程任务未取消。
  if ( auto *pred = qobject_cast<PredictionWorkflow *>( workflow ) )
  {
    pred->setCatalog( catalog, projectDir );
    return;
  }
  if ( auto *con = qobject_cast<ConstraintWorkflow *>( workflow ) )
  {
    con->setCatalog( catalog, projectDir );
    return;
  }
  if ( auto *comp = qobject_cast<CompositionWorkflow *>( workflow ) )
  {
    comp->setCatalog( catalog, projectDir );
    return;
  }
  paleo::workflow_detail::stampDerivedCatalogBinding(workflow, catalog, projectDir);
}

DataCatalog *PaleoWorkflowDerivedCatalog( const QObject *workflow )
{
  if ( !workflow )
    return nullptr;
  return qobject_cast<DataCatalog *>( workflow->property( paleo::workflow_detail::kCatalogProp ).value<QObject *>() );
}

QString PaleoWorkflowDerivedProjectDir( const QObject *workflow )
{
  if ( !workflow )
    return QString();
  return workflow->property( paleo::workflow_detail::kProjectDirProp ).toString();
}

namespace paleo::workflow_detail {

void stampLayerAssetLink( QgisLayerService *layers, const QString &layerId,
                          const QString &assetId )
{
  paleo::qgis::stampLayerAssetLink(layers, layerId, assetId);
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

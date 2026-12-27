// 层：功能
#include "workflows.h"
#include "workflows_internal.h"

#include "../catalog/datacatalog.h"
#include "../qgis/layerassetlink.h"
#include "derivedassets.h"

#include <QMetaMethod>
#include <QObject>

void PaleoWorkflowBindDerivedCatalog( QObject *workflow, DataCatalog *catalog,
                                      const QString &projectDir )
{
  if ( !workflow )
    return;
  // WF-16-F01 / #1672：paleo_domain_workflow 位于 paleo_domain_mapping_wf 下层，
  // 不得反向引用 PredictionWorkflow / ConstraintWorkflow / CompositionWorkflow 符号；
  // 经元对象分派到三类工作流的 Q_INVOKABLE setCatalog，避免成员态分裂与旧工程任务未取消，
  // 同时保持 Linux/Windows 跨库链接无反向依赖。
  if ( const QMetaObject *mo = workflow->metaObject() )
  {
    const int idx = mo->indexOfMethod( "setCatalog(DataCatalog*,QString)" );
    if ( idx >= 0 && mo->method( idx ).invoke(
            workflow, Qt::DirectConnection,
            Q_ARG( DataCatalog*, catalog ),
            Q_ARG( QString, projectDir ) ) )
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

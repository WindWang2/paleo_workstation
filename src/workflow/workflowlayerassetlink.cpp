// 层：功能
// #1672：本单元只保留 type-erased 绑定读取/盖章助手——typed dispatch
// （PaleoWorkflowBindDerivedCatalog）引用 prediction/constraint/composition
// 三类实现，它们编在 paleo_domain_mapping_wf（paleo_domain_workflow 的下游），
// 故 dispatch 已移至 workflowderivedcatalogbinding.cpp（mapping 层），
// 依赖方向恢复为 mapping_wf -> domain_workflow 单向。
#include "workflows_internal.h"

#include "../catalog/datacatalog.h"
#include "../qgis/layerassetlink.h"
#include "derivedassets.h"

#include <QObject>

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

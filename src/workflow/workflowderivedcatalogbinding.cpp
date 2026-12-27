// 层：功能
// #1672：typed dispatch 归属 mapping 层——prediction/constraint/composition
// 三类 workflow 实现编在 paleo_domain_mapping_wf；若把 dispatch 放在
// paleo_domain_workflow（低层）会形成跨层反向符号引用，as-needed 链接序下
// 下游 test executables 集体 undefined reference。低层只保留 type-erased
// 属性读写助手（workflowlayerassetlink.cpp）。
#include "workflows.h"
#include "workflows_internal.h"

#include "../catalog/datacatalog.h"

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

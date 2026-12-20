// 层：视图
#pragma once

#include "domain/workspace/dataitemref.h"
#include "ui/workspace/datatableview.h"

class PaleoTaskService;
class PreviewDocService;

namespace WellComposite {
class WellCompositePanel;
}

namespace paleo::document {
class DocumentSession;
}

namespace paleo::workspace_shell {

// 单井综合柱状图异步装载器：处理 model_well 与 catalog_asset（LAS / XML / areaModelSourceId）。
void loadWellCompositeItem(WellComposite::WellCompositePanel *panel,
                           const paleo::workspace::DataItemRef &item,
                           PreviewDocService *previewDoc,
                           PaleoTaskService *taskSvc,
                           paleo::document::DocumentSession *docSession);

// 数据与属性表同步载荷装载器：支持 well_head / well_stratification / time_depth 与工作簿。
TableDataPayload loadTablePayload(const paleo::workspace::DataItemRef &item,
                                  PreviewDocService *previewDoc);

} // namespace paleo::workspace_shell

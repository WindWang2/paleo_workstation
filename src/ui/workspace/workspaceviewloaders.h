// 层：视图
#pragma once

#include "domain/paleoexport.h"
#include "domain/workspace/dataitemref.h"
#include "ui/workspace/datatableview.h"
#include "ui/workspace/imagerefview.h"
#include "ui/workspace/officedocumentview.h"

class PaleoTaskService;
class PreviewDocService;

namespace WellComposite {
class WellCompositePanel;
}

namespace paleo::document {
class DocumentSession;
}

namespace paleo::workspace_shell {

struct WellAnchorLocation {
  bool valid = false;
  QString wellId;
  QString wellName;
  double mapX = 0.0;
  double mapY = 0.0;
  QString crs;
};

// 解析井视图绑定的井位实体坐标（供伴生参考点层使用）。
PALEO_DOMAIN_UI_WORKSPACE_EXPORT WellAnchorLocation resolveWellAnchorLocation(
    const paleo::workspace::DataItemRef &item,
    PreviewDocService *previewDoc);

// 单井综合柱状图异步装载器：处理 model_well 与 catalog_asset（LAS / XML / areaModelSourceId）。
PALEO_DOMAIN_UI_WORKSPACE_EXPORT void loadWellCompositeItem(WellComposite::WellCompositePanel *panel,
                           const paleo::workspace::DataItemRef &item,
                           PreviewDocService *previewDoc,
                           PaleoTaskService *taskSvc,
                           paleo::document::DocumentSession *docSession);

// 数据与属性表同步载荷装载器：支持 well_head / well_stratification / time_depth 与工作簿。
PALEO_DOMAIN_UI_WORKSPACE_EXPORT TableDataPayload loadTablePayload(const paleo::workspace::DataItemRef &item,
                                  PreviewDocService *previewDoc);

// 参考图像文件解析器：定位受管/外链 image_reference 资产绝对路径与标题。
PALEO_DOMAIN_UI_WORKSPACE_EXPORT ImageRefPayload resolveImageRef(const paleo::workspace::DataItemRef &item,
                                PreviewDocService *previewDoc);

// Office 文档资产解析器：定位 document / outsource_workbook 绝对路径、指纹与工程目录。
PALEO_DOMAIN_UI_WORKSPACE_EXPORT OfficeDocumentPayload resolveOfficeDocument(const paleo::workspace::DataItemRef &item,
                                            PreviewDocService *previewDoc);

} // namespace paleo::workspace_shell

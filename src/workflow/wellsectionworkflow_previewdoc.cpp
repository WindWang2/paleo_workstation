// 层：功能
#include "wellsectionworkflow.h"

#include "services/previewdoc.h"

// #977：视图只递交预览门面；可写 catalog 仍在 workflow 内取回。
// 独立小 TU 守住 wellsectionworkflow.cpp 的 file-budget 冻结值。
WellSectionWorkflow::WellSectionWorkflow(PreviewDocService *document,
                                         QObject *parent)
    : WellSectionWorkflow(document ? document->catalog() : nullptr, parent)
{
}

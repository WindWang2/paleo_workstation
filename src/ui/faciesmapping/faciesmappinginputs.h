// 层：视图
#pragma once

#include "../../algorithms/faciesmapping/dominantfacies.h"

#include <QString>
#include <vector>

class DataCatalog;
class QgisLayerService;

// 相图合成面板生产入口的井相柱装配（#1084）。
// 从当前工程的地层相（优先）与井段相表，按层位聚合成 WellFaciesColumn；
// 坐标取 catalog 井实体，缺则回落到属性点几何。工作流不伪造井相柱，必须
// 由 UI 入口在提交前填好；无有效柱时返回 false 并给出前置条件提示。
namespace paleo::ui::faciesmapping
{

bool assembleWellColumns(const QString &projectDir, QgisLayerService *layers,
                         DataCatalog *catalog, const QString &horizon,
                         std::vector<::paleo::faciesmapping::WellFaciesColumn> *columns,
                         QString *error = nullptr);

} // namespace paleo::ui::faciesmapping

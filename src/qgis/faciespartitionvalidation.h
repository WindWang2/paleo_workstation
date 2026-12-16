// 层：QGIS 封装
#pragma once

#include "../domain/result.h"

class QgsVectorLayer;

namespace FaciesPartitionEditor {
// 相面覆盖/拓扑/分类完整性校验。实现归 qgis_map：渲染校验与编辑提交共用，
// edit 只下行依赖 map，不让 map 反向依赖编辑工具。
paleo::VoidResult validatePartition(QgsVectorLayer *v);
}

// 层：数据
#pragma once

// services/ — 井曲线文档值类型（LasCurve / LasDoc / LasHeaderInfo / LasIssue /
// WellLogFormat）的服务层门面。PR-3.3：视图层（src/ui）不再直接
// #include "io/lasdoc.h"，统一经本头取得这些纯值类型；解析入口仍在
// io/lasparser.h，数据读取仍经 services/previewdoc.h。
#include "../io/lasdoc.h"

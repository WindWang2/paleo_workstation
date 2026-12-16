// 层：数据
#pragma once

// DataCatalog 读侧聚合入口（模块化 P1）：只读调用方优先包含本头。
// 写操作请改走 datacatalog_write.h。

#include "datacatalog_read.h"
#include "catalogquery.h"
